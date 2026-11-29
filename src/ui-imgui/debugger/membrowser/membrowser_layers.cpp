/**
 * @file membrowser_layers.cpp
 * @brief Implementace V1 Layers - sidebar panel + per-byte color resolver.
 *
 * Mapping (region_kind, offset) -> mhmap cell:
 *   - LOGICAL: jako 16-bit CPU adresa -> g_mhmap.bus[addr] přímo + případný
 *     mhmap_resolve_mem pokud chceme fyzické counters (V1: stačí bus mapa)
 *   - RAM: g_mhmap.ram[offset]
 *   - ROM_LOWER (MZ-800): g_mhmap.rom_lower[offset]
 *   - ROM_UPPER (MZ-800): g_mhmap.rom_upper[offset]
 *   - CGROM (MZ-800): g_mhmap.rom_cg[offset]
 *   - ROM (MZ-1500/700): g_mhmap.rom[offset]
 *   - CGROM (MZ-1500/700): g_mhmap.cgrom[offset]
 *   - VRAM/PCG/Memext/Ramdisk: V1 částečné - pro Memext_RAM mapuje na
 *     g_mhmap.memext[sub_id*0x1000 + offset], jinak return NULL (= layer pass)
 *
 * Counter heatmap normalizace: per-region max R+W+X+S napříč všemi cells
 * v dané mhmap pole. Pro V1 jednoduchá heuristika - max přes celou bus
 * mapu (= globální max). Pro V2 možno refinovat per-region.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "membrowser_layers.h"
#include "membrowser_snapshot.h"

#include "libs/imgui/imgui.h"
#include "i18n.h"

#include <cstdio>
#include <cstring>
#include <cmath>

extern "C" {
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/debugger/debugger.h"
#include "emulator/debugger/freeze/freeze.h"
#if ( MZARCH == 800 ) || ( MZARCH == 1500 ) || ( MZARCH == 700 )
#include "emulator/debugger/mhmap.h"
#endif
}


/* Helper: true pokud MH/CDL recording je aktivní (mhmap_mode != OFF + případně
 * debugger window podmínka pro WITH_WINDOW mode). Tooltip pro CDL/Heatmap
 * checkboxy reflektuje tento stav. */
static bool layers_mhmap_recording_active ( void )
{
    return TEST_DEBUGGER_MHMAP_ACTIVE;
}


/* ============================================================================
 *  Color konstanty - ImU32 RGBA (= IM_COL32 little-endian).
 * ============================================================================
 */

/* Tmavě fialová - frozen byte (Mesen2 style). */
static const ImU32 c_bg_frozen        = IM_COL32 ( 90, 30, 120, 180 );

/* Magenta - snapshot Δ. */
static const ImU32 c_bg_snapshot_delta = IM_COL32 ( 200, 50, 180, 140 );

/* Světle modrá - CDL Code (X). */
static const ImU32 c_bg_cdl_x         = IM_COL32 ( 60, 110, 200, 110 );

/* Světle zelená - CDL Data Read. */
static const ImU32 c_bg_cdl_r         = IM_COL32 ( 60, 180, 90, 100 );

/* Světle červená - CDL Data Write. */
static const ImU32 c_bg_cdl_w         = IM_COL32 ( 200, 70, 70, 100 );


/* ============================================================================
 *  Helper: mapping (region_kind, offset) -> mhmap cell pointer
 * ============================================================================
 *
 * Vrací NULL pokud kind nemá v mhmap odpovídající pole (např. VRAM
 * mode-specific - V1 neimplementováno, PROHIBITED, Ramdisk).
 */
#if ( MZARCH == 800 ) || ( MZARCH == 1500 ) || ( MZARCH == 700 )
static const st_MHMAP_CELL *resolve_mhmap_cell ( int region_kind, int sub_id,
                                                  uint32_t offset )
{
    switch ( region_kind ) {
        case REGION_KIND_LOGICAL:
            if ( offset < 0x10000u ) return &g_mhmap.bus[offset];
            return NULL;
        case REGION_KIND_RAM:
            if ( offset < 0x10000u ) return &g_mhmap.ram[offset];
            return NULL;
#if MZARCH == 800
        case REGION_KIND_ROM_LOWER:
            if ( offset < MHMAP_SIZE_ROM_LOWER ) return &g_mhmap.rom_lower[offset];
            return NULL;
        case REGION_KIND_ROM_UPPER:
            if ( offset < MHMAP_SIZE_ROM_UPPER ) return &g_mhmap.rom_upper[offset];
            return NULL;
        case REGION_KIND_CGROM:
            /* MZ-800 native CGROM = rom_cg pole (4 KB). */
            if ( offset < MHMAP_SIZE_ROM_CG ) return &g_mhmap.rom_cg[offset];
            return NULL;
        case REGION_KIND_CGRAM_700:
            /* MZ-800 v MZ-700 compat: vram700_cg pole. */
            if ( offset < MHMAP_SIZE_VRAM700_CG ) return &g_mhmap.vram700_cg[offset];
            return NULL;
        case REGION_KIND_VRAM_700_CHAR:
            /* MZ-800 v MZ-700 compat: vram700 pole (char + attr 4 KB).
             * UI region je 2 KB char na D000-D7FF -> offset 0..0x7FF. */
            if ( offset < 0x800u ) return &g_mhmap.vram700[offset];
            return NULL;
        case REGION_KIND_VRAM_700_ATTR:
            /* Attr je 0x800-0xFFF v fyzickém vram700 (za 2 KB char). */
            if ( offset < 0x800u ) return &g_mhmap.vram700[0x800u + offset];
            return NULL;
#elif MZARCH == 1500
        case REGION_KIND_ROM_LOWER:
            /* MZ-1500 má jednu rom[16K], offset = lower 4 KB. */
            if ( offset < 0x1000u ) return &g_mhmap.rom[offset];
            return NULL;
        case REGION_KIND_ROM_UPPER:
            /* Upper = poslední 8 KB rom[]. */
            if ( offset < 0x2000u ) return &g_mhmap.rom[0x2000u + offset];
            return NULL;
        case REGION_KIND_CGROM:
            if ( offset < MHMAP_SIZE_CGROM ) return &g_mhmap.cgrom[offset];
            return NULL;
        case REGION_KIND_VRAM_700_CHAR:
            /* Znaková 2 KB = vram[0x000-0x7FF], atributová 2 KB = vram[0x800-0xFFF]. */
            if ( offset < 0x800u ) return &g_mhmap.vram[offset];
            return NULL;
        case REGION_KIND_VRAM_700_ATTR:
            if ( offset < 0x800u ) return &g_mhmap.vram[0x800u + offset];
            return NULL;
        case REGION_KIND_PCG_1500: {
            const st_MHMAP_CELL *base = NULL;
            switch ( sub_id ) {
                case 0: base = g_mhmap.pcg_1; break;
                case 1: base = g_mhmap.pcg_2; break;
                case 2: base = g_mhmap.pcg_3; break;
                default: return NULL;
            }
            if ( offset < MHMAP_SIZE_PCG_BANK ) return &base[offset];
            return NULL;
        }
#elif MZARCH == 700
        case REGION_KIND_ROM_LOWER:
            if ( offset < 0x1000u ) return &g_mhmap.rom[offset];
            return NULL;
        case REGION_KIND_ROM_UPPER:
            if ( offset < 0x2000u ) return &g_mhmap.rom[0x2000u + offset];
            return NULL;
        case REGION_KIND_CGROM:
            if ( offset < MHMAP_SIZE_CGROM ) return &g_mhmap.cgrom[offset];
            return NULL;
        case REGION_KIND_VRAM_700_CHAR:
            /* Znaková 2 KB = vram[0x000-0x7FF], atributová 2 KB = vram[0x800-0xFFF]. */
            if ( offset < 0x800u ) return &g_mhmap.vram[offset];
            return NULL;
        case REGION_KIND_VRAM_700_ATTR:
            if ( offset < 0x800u ) return &g_mhmap.vram[0x800u + offset];
            return NULL;
#endif
        case REGION_KIND_MEMEXT_RAM:
        case REGION_KIND_MEMEXT_FLASH: {
            /* Memext g_mhmap.memext je 512 KB linear; sub_id = raw bank (0..0xFF),
             * každá bank 4 KB. Offset uvnitř banky 0..0xFFF. */
            unsigned bank_off = ( unsigned ) sub_id * 0x1000u + offset;
            if ( bank_off < MHMAP_SIZE_MEMEXT ) return &g_mhmap.memext[bank_off];
            return NULL;
        }
        /* REGION_KIND_VRAM_PHYS_PLANE, RAMDISK_*, PROHIBITED_SHADOW:
         * V1 nepokrývá - layer pass (no color). V2 doplnit. */
        default:
            return NULL;
    }
}
#endif


/* ============================================================================
 *  Heatmap normalizace - per-frame globální max přes g_mhmap.bus
 * ============================================================================
 *
 * Pro V1 jednoduché - bere global max R+W+X+S z bus mapy. Pro Logical
 * region je to přirozený maximum. Pro non-Logical (RAM, ROM, ...) může
 * být max v jiném poli vyšší - výsledný heatmap pak bude "slabší" než
 * by mohl být. Akceptovatelné pro V1.
 */
#if ( MZARCH == 800 ) || ( MZARCH == 1500 ) || ( MZARCH == 700 )
static uint32_t s_heatmap_max_cache = 0;
static int      s_heatmap_max_frame = -1;

static uint32_t get_heatmap_max ( void )
{
    /* Per-frame cache - recompute jen jednou per frame. ImGui frame count
     * je dostupný přes GetFrameCount. */
    int cur_frame = ImGui::GetFrameCount ( );
    if ( s_heatmap_max_frame == cur_frame ) return s_heatmap_max_cache;

    uint32_t mx = 0;
    for ( unsigned i = 0; i < MHMAP_SIZE_BUS; i++ ) {
        const st_MHMAP_CELL *c = &g_mhmap.bus[i];
        uint32_t total = c->r + c->w + c->x + c->s;
        if ( total > mx ) mx = total;
    }
    s_heatmap_max_cache = mx;
    s_heatmap_max_frame = cur_frame;
    return mx;
}
#endif


/* ============================================================================
 *  Public API
 * ============================================================================
 */

extern "C" bool membrowser_layers_any_color_active ( const st_MEMBROWSER_STATE *st )
{
    if ( !st ) return false;
    return st->layer_cdl_x || st->layer_cdl_r || st->layer_cdl_w
           || st->layer_heatmap || st->layer_snapshot_delta || st->layer_frozen;
}


extern "C" uint32_t membrowser_layers_compute_byte_bg (
        const st_MEMBROWSER_STATE *st,
        int region_id,
        int region_kind, int sub_id,
        uint32_t offset,
        uint32_t logical_base )
{
    ( void ) logical_base;

    if ( !st ) return 0;

    /* 1. Frozen - priorita nejvyšší. */
    if ( st->layer_frozen ) {
        if ( freeze_is_frozen ( region_kind, sub_id, offset, NULL ) ) {
            return c_bg_frozen;
        }
    }

    /* 2. Snapshot Δ - per region_id. */
    if ( st->layer_snapshot_delta ) {
        uint8_t snap_byte = 0;
        if ( membrowser_snapshot_byte ( region_id, offset, &snap_byte ) ) {
            uint8_t cur_byte = 0;
            int got = dbgapi_regions_read ( region_id, offset, &cur_byte, 1 );
            if ( got == 1 && cur_byte != snap_byte ) {
                return c_bg_snapshot_delta;
            }
        }
    }

#if ( MZARCH == 800 ) || ( MZARCH == 1500 ) || ( MZARCH == 700 )
    /* CDL/Heatmap - vyžaduje mhmap cell. */
    const st_MHMAP_CELL *cell = NULL;
    if ( st->layer_cdl_x || st->layer_cdl_r || st->layer_cdl_w || st->layer_heatmap ) {
        cell = resolve_mhmap_cell ( region_kind, sub_id, offset );
    }
    if ( cell ) {
        /* 3. CDL X (execute). */
        if ( st->layer_cdl_x && cell->x > 0 ) return c_bg_cdl_x;
        /* 4. CDL R (data read). */
        if ( st->layer_cdl_r && cell->r > 0 ) return c_bg_cdl_r;
        /* 5. CDL W (data write). */
        if ( st->layer_cdl_w && ( cell->w > 0 || cell->s > 0 ) ) return c_bg_cdl_w;
        /* 6. Heatmap - gradient cool (blue) -> hot (red) podle log normalizace. */
        if ( st->layer_heatmap ) {
            uint32_t total = cell->r + cell->w + cell->x + cell->s;
            if ( total > 0 ) {
                uint32_t mx = get_heatmap_max ( );
                if ( mx > 0 ) {
                    float t = std::log ( ( float ) total + 1.0f )
                              / std::log ( ( float ) mx + 1.0f );
                    if ( t < 0.0f ) t = 0.0f;
                    if ( t > 1.0f ) t = 1.0f;
                    /* Cool -> hot blend. */
                    int r = ( int ) ( 50.0f + t * 180.0f );
                    int g = ( int ) ( 80.0f + ( 1.0f - t ) * 80.0f );
                    int b = ( int ) ( 180.0f * ( 1.0f - t ) + 30.0f );
                    return IM_COL32 ( r, g, b, 110 );
                }
            }
        }
    }
#else
    ( void ) region_id;
    ( void ) region_kind;
    ( void ) sub_id;
    ( void ) offset;
#endif

    return 0;
}


/* ============================================================================
 *  Panel vrstev (krok 11c)
 * ============================================================================
 */

/** @brief Strana vzorku barvy vrstvy v logických px. */
#define LAYER_SWATCH 12.0f
/** @brief Chladný konec přechodu vrstvy Heatmap (málo přístupů), stejný vzorec jako membrowser_layers_compute_byte_bg(). */
#define LAYER_HEAT_COOL IM_COL32 ( 50, 160, 210, 255 )
/** @brief Horký konec přechodu vrstvy Heatmap (nejvíc přístupů). */
#define LAYER_HEAT_HOT IM_COL32 ( 230, 80, 30, 255 )


/**
 * @brief Nadpis skupiny panelu vrstev: verzálky, UI_FONT_SMALL, vedlejší barva.
 * @param caption Přeložený nadpis.
 * @pre Uvnitř panelu vrstev.
 */
static void layers_caption ( const char *caption )
{
    char upper[128];
    ui_text_upper ( upper, sizeof ( upper ), caption );
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    ImGui::PushStyleColor ( ImGuiCol_Text, ui_col ( UI_COL_TEXT_SECONDARY ) );
    ImGui::TextUnformatted ( upper );
    ImGui::PopStyleColor ( );
    ImGui::PopFont ( );
}


/**
 * @brief Malý text panelu vrstev (UI_FONT_SMALL, vedlejší barva).
 * @param text Text.
 * @pre Uvnitř panelu vrstev.
 */
static void layers_note ( const char *text )
{
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    ImGui::PushStyleColor ( ImGuiCol_Text, ui_col ( UI_COL_TEXT_SECONDARY ) );
    ImGui::TextUnformatted ( text );
    ImGui::PopStyleColor ( );
    ImGui::PopFont ( );
}


/**
 * @brief Vzorek barvy vrstvy před zaškrtávátkem (legenda: jakou barvou vrstva bajty podbarví).
 *
 * Čtverec barvy vrstvy bez průhlednosti, svisle na středu výšky prvku
 * (UI_CONTROL_H). Za vzorkem se zaškrtávátko klade přes ImGui::SameLine().
 *
 * @param col Barva vrstvy; 0 = přechod vrstvy Heatmap (chladná -> horká); 1 = bez barvy (jen místo).
 * @pre Uvnitř panelu vrstev.
 * @post Kurzor je za vzorkem na stejném řádku.
 */
static void layer_swatch ( ImU32 col )
{
    const float h = ui_px ( UI_CONTROL_H );
    const float d = floorf ( ui_px ( LAYER_SWATCH ) );
    const ImVec2 p = ImGui::GetCursorScreenPos ( );
    const ImVec2 a ( p.x, floorf ( p.y + ( h - d ) * 0.5f ) );
    const ImVec2 b ( a.x + d, a.y + d );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    if ( col == 0 ) {
        dl->AddRectFilledMultiColor ( a, b, LAYER_HEAT_COOL, LAYER_HEAT_HOT, LAYER_HEAT_HOT, LAYER_HEAT_COOL );
    } else if ( col != 1 ) {
        dl->AddRectFilled ( a, b, col | IM_COL32_A_MASK );
    }
    ImGui::Dummy ( ImVec2 ( d, h ) );
    ImGui::SameLine ( 0.0f, ui_px ( UI_ROW_GAP ) );
}


/**
 * @brief Řádek vrstvy: vzorek barvy, zaškrtávátko s popiskem a bublina.
 * @param col     Barva vrstvy (viz layer_swatch()).
 * @param label   Popisek (tvar z _L()).
 * @param value   Stav vrstvy.
 * @param tip     Přeložená bublina.
 * @param mark    Značka ui_test_mark(); NULL = bez značky.
 * @return true = uživatel stav změnil.
 * @pre Uvnitř panelu vrstev.
 */
static bool layer_row ( ImU32 col, const char *label, bool *value, const char *tip, const char *mark )
{
    layer_swatch ( col );
    const bool changed = ui_checkbox ( label, value );
    if ( mark ) ui_test_mark ( mark );
    ui_tooltip ( tip );
    return changed;
}


extern "C" void membrowser_layers_render_panel ( st_MEMBROWSER_STATE *st,
                                                  int current_region_id )
{
    if ( !st || !st->layers_panel_open ) return;
    ui_layout_push ( );
    /* řádky vrstev těsněji pod sebou (výška prvku zůstává UI_CONTROL_H) */
    ImGui::PushStyleVar ( ImGuiStyleVar_ItemSpacing, ImVec2 ( ui_px ( UI_ROW_GAP ), ui_px ( UI_ROW_GAP * 0.25f ) ) );
    bool changed = false;
    const char *needs_rec = _( "Requires MH/CDL recording active (enable in Memory Heatmap window)." );
    char tip[512];

    layers_caption ( _( "Layers" ) );
    /* stav záznamu přístupů: bez něj vrstvy CDL a Heatmap nic neukážou */
    ImGui::AlignTextToFramePadding ( );
    ui_led ( TEST_DEBUGGER_MHMAP_ACTIVE ? UI_STATUS_OK : UI_STATUS_IDLE );
    ImGui::SameLine ( 0.0f, ui_px ( UI_ROW_GAP ) );
    ImGui::TextUnformatted ( TEST_DEBUGGER_MHMAP_ACTIVE ? _( "Recording" ) : _( "Not recording" ) );
    ui_tooltip ( _( "Memory Heatmap / CDL recording state. Enable in Memory Heatmap window (Debugger -> Memory Heatmap). "
                    "Without recording, CDL X/R/W and Heatmap layers stay invisible." ) );
    ui_test_mark ( "mb.layers_rec" );

    std::snprintf ( tip, sizeof ( tip ), "%s\n%s", _( "Highlight bytes executed as instructions" ), needs_rec );
    changed |= layer_row ( c_bg_cdl_x, _L ( "Code (X)##mb_layer_cdl_x" ), &st->layer_cdl_x, tip, "mb.layer_x" );
    std::snprintf ( tip, sizeof ( tip ), "%s\n%s", _( "Highlight bytes read as data" ), needs_rec );
    changed |= layer_row ( c_bg_cdl_r, _L ( "Data read (R)##mb_layer_cdl_r" ), &st->layer_cdl_r, tip, NULL );
    std::snprintf ( tip, sizeof ( tip ), "%s\n%s", _( "Highlight bytes written by CPU" ), needs_rec );
    changed |= layer_row ( c_bg_cdl_w, _L ( "Data write (W)##mb_layer_cdl_w" ), &st->layer_cdl_w, tip, NULL );
    std::snprintf ( tip, sizeof ( tip ), "%s\n%s", _( "Color by access count (cool -> hot)" ), needs_rec );
    changed |= layer_row ( 0, _L ( "Heatmap##mb_layer_heatmap" ), &st->layer_heatmap, tip, NULL );
    changed |= layer_row ( c_bg_snapshot_delta, _L ( "Snapshot changes##mb_layer_delta" ), &st->layer_snapshot_delta,
                           _( "Highlight bytes changed since snapshot" ), NULL );
    changed |= layer_row ( 1, _L ( "Symbols##mb_layer_symbols" ), &st->layer_symbols,
                           _( "Show symbol labels in ASCII column (Logical region only)" ), NULL );

    ui_gap ( UI_GROUP_GAP );
    layers_caption ( _( "Snapshot" ) );
    const bool has_snap = membrowser_snapshot_has ( current_region_id );
    char info[64];
    if ( has_snap ) {
        std::snprintf ( info, sizeof ( info ), _( "Snapshot: %u B" ), ( unsigned ) membrowser_snapshot_size ( current_region_id ) );
        layers_note ( info );
    } else {
        layers_note ( _( "No snapshot" ) );
    }
    ImGui::BeginDisabled ( current_region_id < 0 );
    if ( ui_button ( _L ( "Take Snapshot##mb_snap_take" ), UI_BUTTON_DEFAULT ) ) membrowser_snapshot_take ( current_region_id );
    ImGui::EndDisabled ( );
    ui_test_mark ( "mb.snap_take" );
    ui_tooltip ( _( "Capture current region content as snapshot baseline" ) );
    ImGui::SameLine ( 0.0f, ui_px ( UI_ROW_GAP ) );
    ImGui::BeginDisabled ( !has_snap );
    if ( ui_button ( _L ( "Clear##mb_snap_reset" ), UI_BUTTON_DEFAULT ) ) membrowser_snapshot_reset ( current_region_id );
    ImGui::EndDisabled ( );
    ui_test_mark ( "mb.snap_clear" );
    ui_tooltip ( _( "Discard snapshot for current region" ) );

    ui_gap ( UI_GROUP_GAP );
    layers_caption ( _( "Frozen Bytes" ) );
    changed |= layer_row ( c_bg_frozen, _L ( "Show frozen bytes##mb_layer_frozen" ), &st->layer_frozen,
                           _( "Highlight frozen bytes (cheat engine style)" ), NULL );
    std::snprintf ( info, sizeof ( info ), _( "Frozen: %u" ), ( unsigned ) freeze_count ( ) );
    layers_note ( info );

    ImGui::PopStyleVar ( );
    ui_layout_pop ( );
    if ( changed ) membrowser_state_save_to_persisted ( st );
}


extern "C" int membrowser_layers_compute_optimal_panel_width ( void )
{
    /* Šířka z nejdelšího textu panelu (přeložené texty jsou v jiných jazycích
     * delší) a místa pro vzorek, zaškrtávátko a okraje; výsledek v logických px. */
    static const char *labels[] = {
        N_( "Code (X)" ),
        N_( "Data read (R)" ),
        N_( "Data write (W)" ),
        N_( "Heatmap" ),
        N_( "Snapshot changes" ),
        N_( "Symbols" ),
        N_( "Show frozen bytes" ),
        N_( "Not recording" ),
    };
    float max_w = 0.0f;
    for ( size_t i = 0; i < sizeof ( labels ) / sizeof ( labels[0] ); i++ ) {
        const float w = ImGui::CalcTextSize ( _( labels[i] ) ).x;
        if ( w > max_w ) max_w = w;
    }
    /* dvě tlačítka snímku vedle sebe */
    const float buttons = ui_button_icon_fit_width ( _( "Take Snapshot" ), NULL ) + ui_button_icon_fit_width ( _( "Clear" ), NULL )
                          + ui_px ( UI_ROW_GAP );
    float need = max_w + ui_px ( LAYER_SWATCH ) + ui_px ( UI_CHECKBOX_SIZE ) + 2.0f * ui_px ( UI_ROW_GAP );
    if ( buttons > need ) need = buttons;
    /* okraje panelu a svislý posuvník */
    need += 2.0f * ImGui::GetStyle ( ).WindowPadding.x + ImGui::GetStyle ( ).ScrollbarSize;
    const float scale = ( ui_scale_get ( ) > 0.0f ) ? ui_scale_get ( ) : 1.0f;
    int width = ( int ) ceilf ( need / scale );
    if ( width < MB_LAYERS_PANEL_MIN_W ) width = MB_LAYERS_PANEL_MIN_W;
    if ( width > MB_LAYERS_PANEL_MAX_W ) width = MB_LAYERS_PANEL_MAX_W;
    return width;
}


#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
