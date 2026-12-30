/**
 * @file membrowser_regions.cpp
 * @brief V2 Regions tree - implementace levého sidebaru s hierarchií regionů.
 *
 * Iteruje per-frame snapshot z dbgapi a buduje strom skupin po druzích
 * (REGION_KIND_*). Skupiny bez položek (např. PCG na MZ-800) se nezobrazují
 * - dbgapi pro daný arch tyto regiony vůbec neenumeruje, takže náš filtr
 * vychází automaticky správně.
 *
 * Disconnected regiony (r->connected == 0) jsou stále vidět - jen se vykreslí
 * jako TextDisabled bez možnosti aktivace. To je rozdíl oproti V0 dropdown
 * který je úplně skrýval. UI tak ukazuje uživateli, že platforma podporuje
 * danou periferii, ale není připojená (= jasné info kde hledat config).
 *
 * Pořadí skupin v stromu odpovídá frekvenci použití pro debugging:
 *   1. Logical Z80 (= co Z80 reálně vidí v current banking - default)
 *   2. User RAM (= 64 KB fyzická DRAM)
 *   3. Monitor ROM (lower / upper)
 *   4. CG-ROM
 *   5. VRAM (Physical planes / 700 char / 700 attr)
 *   6. CG-RAM (700 mode)
 *   7. PCG (MZ-1500)
 *   8. Memext (RAM banks / FLASH banks)
 *   9. Ramdisk STD
 *  10. Ramdisk PEZIK 68 / E8
 *  11. PROHIBITED shadow (jen pokud aktivní)
 *
 * Klik na leaf = stejná akce jako kombo regionu v liště okna
 * (membrowser_state_select_region()): klíč regionu, kurzor na začátek,
 * persist save. Strom se kreslí do levého panelu okna s nadpisem REGIONS
 * (ui_group_panel_*); vybraný list má akcentní pruh.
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

#include "membrowser_regions.h"
#include "membrowser_state.h"
#include "membrowser_io.h"

#include "libs/imgui/imgui.h"
#include "i18n.h"

#include "libs/imgui/imgui_internal.h"

#include <cmath>
#include <cstdio>
#include <cstring>

extern "C" {
#include "emulator/debugger/dbgapi_regions.h"
}


/* Velikost ID bufferu pro ImGui tree nodes a leafs - prefix mb_rt_ +
 * dostatečně pro kind+sub_id zápis. */
#define MB_REGIONS_ID_BUFLEN 48


/* ---------- Helpers ----------------------------------------------------- */


/**
 * @brief Zjistí, zda snapshot obsahuje alespoň jeden region daného druhu.
 *
 * Pro vykreslení skupinového TreeNode má smysl jen pokud aspoň jedna
 * položka existuje. Skupiny bez položek (= arch je nemá enumerated)
 * úplně skryjeme.
 *
 * @param snap Snapshot regionů.
 * @param kind Hledaný en_REGION_KIND.
 * @return true pokud existuje alespoň jedna položka tohoto druhu.
 */
static bool snapshot_has_kind ( const st_MEMBROWSER_REGION_SNAPSHOT *snap,
                                 int kind )
{
    for ( int i = 0; i < snap->count; i++ ) {
        if ( ( int ) snap->items[i].kind == kind ) return true;
    }
    return false;
}


/**
 * @brief Vrátí pointer na descriptor regionu (kind, sub_id) nebo NULL.
 *
 * @param snap   Snapshot.
 * @param kind   en_REGION_KIND.
 * @param sub_id Disambiguator.
 * @return Pointer na descriptor v poli snap->items, nebo NULL pokud nenalezen.
 */
static const st_REGION_DESC *find_desc ( const st_MEMBROWSER_REGION_SNAPSHOT *snap,
                                          int kind, int sub_id )
{
    for ( int i = 0; i < snap->count; i++ ) {
        if ( ( int ) snap->items[i].kind == kind
                && snap->items[i].sub_id == sub_id ) {
            return &snap->items[i];
        }
    }
    return NULL;
}


/**
 * @brief Vykreslí list stromu pro jeden region.
 *
 * Vybraný list (klíč instance odpovídá regionu) má plochu UI_COL_SELECTED
 * a akcentní pruh u levé hrany panelu, pod ukazatelem plochu UI_COL_RAISED.
 * Nepřipojený region je zašedlý text s bublinou a nejde vybrat. Klik
 * přepne region instance (membrowser_state_select_region()).
 *
 * @param st     Memory Browser state (pro current_key compare a aktivaci).
 * @param r      Descriptor regionu.
 * @param label  Lokalizovaný label pro zobrazení.
 * @param id_str ImGui ID suffix (kvůli unikátnímu PushID per leaf).
 */
static void render_leaf ( st_MEMBROWSER_STATE *st,
                           const st_REGION_DESC *r,
                           const char *label,
                           const char *id_str )
{
    bool selected = ( st->current_key.kind == ( int ) r->kind
                       && st->current_key.sub_id == r->sub_id );

    if ( !r->connected ) {
        ImGui::PushStyleColor ( ImGuiCol_Text, ui_col ( UI_COL_TEXT_DISABLED ) );
        ImGui::TextUnformatted ( label );
        ImGui::PopStyleColor ( );
        ui_tooltip ( _( "Not connected" ) );
        return;
    }

    ImGui::PushID ( id_str );
    ImGui::PushStyleColor ( ImGuiCol_Header, ui_col ( UI_COL_SELECTED ) );
    ImGui::PushStyleColor ( ImGuiCol_HeaderHovered, ui_col ( UI_COL_RAISED ) );
    ImGui::PushStyleColor ( ImGuiCol_HeaderActive, ui_col ( UI_COL_PRESSED ) );
    if ( ImGui::Selectable ( label, selected, ImGuiSelectableFlags_SpanAvailWidth ) ) {
        membrowser_state_select_region ( st, r->id, ( int ) r->kind, r->sub_id );
    }
    ImGui::PopStyleColor ( 3 );
    if ( selected ) {
        /* akcentní pruh u levé hrany panelu (jako vybraná skupina ui_group_list()) */
        ImGuiWindow *w = ImGui::GetCurrentWindow ( );
        const ImVec2 mn = ImGui::GetItemRectMin ( );
        const ImVec2 mx = ImGui::GetItemRectMax ( );
        w->DrawList->AddRectFilled ( ImVec2 ( w->Pos.x, mn.y ), ImVec2 ( w->Pos.x + ui_px ( UI_ACCENT_LINE_W ), mx.y ),
                                     ui_col ( UI_COL_ACCENT ) );
        ImGui::SetItemDefaultFocus ( );
    }
    if ( selected ) ui_test_mark ( "mb.region_sel" );
    if ( r->kind == REGION_KIND_RAM ) ui_test_mark ( "mb.region_ram" );
    ImGui::PopID ( );
}


/**
 * @brief Vykreslí jednoduchou skupinu s jedním leaf (= single-region kind).
 *
 * Použité pro skupiny LOGICAL/RAM/CGROM/CGRAM_700 atd. kde je jen 1 položka.
 * Pokud snapshot daný kind nemá, skupinu úplně vynechá.
 *
 * @param st     Memory Browser state.
 * @param snap   Snapshot.
 * @param kind   en_REGION_KIND.
 * @param label  Lokalizovaný label leaf nodu (label samotného regionu).
 */
static void render_single_kind ( st_MEMBROWSER_STATE *st,
                                  const st_MEMBROWSER_REGION_SNAPSHOT *snap,
                                  int kind,
                                  const char *label )
{
    const st_REGION_DESC *r = find_desc ( snap, kind, 0 );
    if ( !r ) return;

    char id_buf[MB_REGIONS_ID_BUFLEN];
    std::snprintf ( id_buf, sizeof ( id_buf ), "mb_rt_k%d", kind );
    render_leaf ( st, r, label, id_buf );
}


/**
 * @brief Vykreslí ROM skupinu (lower + upper) jako TreeNode s 2 leafs.
 *
 * Skupinu zobrazí jen pokud aspoň jeden ze dvou ROM regionů existuje.
 * Default open = false (= méně visual noise při startu).
 */
static void render_rom_group ( st_MEMBROWSER_STATE *st,
                                const st_MEMBROWSER_REGION_SNAPSHOT *snap )
{
    bool has_low = snapshot_has_kind ( snap, REGION_KIND_ROM_LOWER );
    bool has_up = snapshot_has_kind ( snap, REGION_KIND_ROM_UPPER );
    if ( !has_low && !has_up ) return;

    if ( ImGui::TreeNodeEx ( _L ( "Monitor ROM###mb_rt_rom_group" ),
                              ImGuiTreeNodeFlags_SpanAvailWidth ) ) {
        if ( has_low ) {
            const st_REGION_DESC *r = find_desc ( snap, REGION_KIND_ROM_LOWER, 0 );
            if ( r ) render_leaf ( st, r, _( "lower (4 KB)" ), "mb_rt_rom_low" );
        }
        if ( has_up ) {
            const st_REGION_DESC *r = find_desc ( snap, REGION_KIND_ROM_UPPER, 0 );
            if ( r ) render_leaf ( st, r, _( "upper (8 KB)" ), "mb_rt_rom_up" );
        }
        ImGui::TreePop ( );
    }
}


/**
 * @brief Vykreslí VRAM skupinu (planes + 700 char/attr) jako TreeNode.
 *
 * Sub-skupina "Physical Planes" pro plane I-IV. Plane III/IV jsou
 * v dbgapi vždy enumerované (EXVRAM pole je vždy alokované) - tag
 * "[exVRAM]" v labelu je informativní per V2 brief, ale v default
 * MZ-800 emu se ošetří přes connected flag pokud bude doplněn.
 *
 * VRAM 700 char/attr se ukazuje jen pokud snapshot obsahuje (= MZ-800
 * v 700 compat módu, MZ-700 native, MZ-1500). Na MZ-800 v native módu
 * dbgapi tyto regiony neenumeruje (jsou pod planes).
 */
static void render_vram_group ( st_MEMBROWSER_STATE *st,
                                 const st_MEMBROWSER_REGION_SNAPSHOT *snap )
{
    bool has_plane = snapshot_has_kind ( snap, REGION_KIND_VRAM_PHYS_PLANE );
    bool has_char = snapshot_has_kind ( snap, REGION_KIND_VRAM_700_CHAR );
    bool has_attr = snapshot_has_kind ( snap, REGION_KIND_VRAM_700_ATTR );
    if ( !has_plane && !has_char && !has_attr ) return;

    if ( ImGui::TreeNodeEx ( _L ( "VRAM###mb_rt_vram_group" ),
                              ImGuiTreeNodeFlags_SpanAvailWidth
                              | ImGuiTreeNodeFlags_DefaultOpen ) ) {

        if ( has_plane ) {
            if ( ImGui::TreeNodeEx ( _L ( "Physical Planes###mb_rt_vram_planes" ),
                                      ImGuiTreeNodeFlags_SpanAvailWidth
                                      | ImGuiTreeNodeFlags_DefaultOpen ) ) {
                /* jména v katalogu překladů (dřív Plane I a II chyběly, V178) */
                static const char *plane_labels[4] = {
                    N_( "Plane I (8 KB)" ),
                    N_( "Plane II (8 KB)" ),
                    N_( "Plane III (8 KB) [exVRAM]" ),
                    N_( "Plane IV (8 KB) [exVRAM]" )
                };
                for ( int p = 0; p < 4; p++ ) {
                    const st_REGION_DESC *r =
                        find_desc ( snap, REGION_KIND_VRAM_PHYS_PLANE, p );
                    if ( !r ) continue;
                    char id_buf[MB_REGIONS_ID_BUFLEN];
                    std::snprintf ( id_buf, sizeof ( id_buf ),
                                    "mb_rt_vram_plane_%d", p );
                    render_leaf ( st, r, _( plane_labels[p] ), id_buf );
                }
                ImGui::TreePop ( );
            }
        }

        if ( has_char ) {
            const st_REGION_DESC *r =
                find_desc ( snap, REGION_KIND_VRAM_700_CHAR, 0 );
            if ( r ) render_leaf ( st, r, _( "VRAM 700 char (2 KB)" ),
                                    "mb_rt_vram_700_char" );
        }
        if ( has_attr ) {
            const st_REGION_DESC *r =
                find_desc ( snap, REGION_KIND_VRAM_700_ATTR, 0 );
            if ( r ) render_leaf ( st, r, _( "VRAM 700 attr (2 KB)" ),
                                    "mb_rt_vram_700_attr" );
        }

        ImGui::TreePop ( );
    }
}


/**
 * @brief Vykreslí PCG skupinu (MZ-1500) - 3 banky po 8 KB.
 */
static void render_pcg_group ( st_MEMBROWSER_STATE *st,
                                const st_MEMBROWSER_REGION_SNAPSHOT *snap )
{
    if ( !snapshot_has_kind ( snap, REGION_KIND_PCG_1500 ) ) return;

    if ( ImGui::TreeNodeEx ( _L ( "PCG###mb_rt_pcg_group" ),
                              ImGuiTreeNodeFlags_SpanAvailWidth ) ) {
        for ( int b = 0; b < 3; b++ ) {
            const st_REGION_DESC *r = find_desc ( snap, REGION_KIND_PCG_1500, b );
            if ( !r ) continue;
            char label[32];
            std::snprintf ( label, sizeof ( label ),
                            _( "Bank %d (8 KB)" ), b + 1 );
            char id_buf[MB_REGIONS_ID_BUFLEN];
            std::snprintf ( id_buf, sizeof ( id_buf ), "mb_rt_pcg_%d", b );
            render_leaf ( st, r, label, id_buf );
        }
        ImGui::TreePop ( );
    }
}


/**
 * @brief Vykreslí Memext skupinu (RAM banks + FLASH banks).
 *
 * Per-bank enumerace dbgapi vrací jen banky které jsou v g_memext.map[]
 * mapované jako alokované; PEHU má menší set než Luftner. Banky řadíme
 * podle sub_id (raw bank index).
 *
 * FLASH banky jsou read-only - to už označuje r->writable. UI sub-label
 * v stromu nepřidává "[R-only]" - status bar po výběru ukáže "R/O".
 */
static void render_memext_group ( st_MEMBROWSER_STATE *st,
                                   const st_MEMBROWSER_REGION_SNAPSHOT *snap )
{
    bool has_ram = snapshot_has_kind ( snap, REGION_KIND_MEMEXT_RAM );
    bool has_flash = snapshot_has_kind ( snap, REGION_KIND_MEMEXT_FLASH );
    if ( !has_ram && !has_flash ) return;

    if ( ImGui::TreeNodeEx ( _L ( "Memext###mb_rt_memext_group" ),
                              ImGuiTreeNodeFlags_SpanAvailWidth ) ) {

        if ( has_ram ) {
            if ( ImGui::TreeNodeEx ( _L ( "RAM banks###mb_rt_memext_ram" ),
                                      ImGuiTreeNodeFlags_SpanAvailWidth ) ) {
                for ( int i = 0; i < snap->count; i++ ) {
                    const st_REGION_DESC *r = &snap->items[i];
                    if ( ( int ) r->kind != REGION_KIND_MEMEXT_RAM ) continue;
                    char label[64];
                    std::snprintf ( label, sizeof ( label ),
                                    _( "Bank 0x%02X (4 KB)" ),
                                    ( unsigned ) r->sub_id );
                    char id_buf[MB_REGIONS_ID_BUFLEN];
                    std::snprintf ( id_buf, sizeof ( id_buf ),
                                    "mb_rt_memext_ram_%d", r->sub_id );
                    render_leaf ( st, r, label, id_buf );
                }
                ImGui::TreePop ( );
            }
        }
        if ( has_flash ) {
            if ( ImGui::TreeNodeEx ( _L ( "FLASH banks###mb_rt_memext_flash" ),
                                      ImGuiTreeNodeFlags_SpanAvailWidth ) ) {
                for ( int i = 0; i < snap->count; i++ ) {
                    const st_REGION_DESC *r = &snap->items[i];
                    if ( ( int ) r->kind != REGION_KIND_MEMEXT_FLASH ) continue;
                    char label[64];
                    std::snprintf ( label, sizeof ( label ),
                                    _( "Bank 0x%02X (4 KB) [R/O]" ),
                                    ( unsigned ) r->sub_id );
                    char id_buf[MB_REGIONS_ID_BUFLEN];
                    std::snprintf ( id_buf, sizeof ( id_buf ),
                                    "mb_rt_memext_flash_%d", r->sub_id );
                    render_leaf ( st, r, label, id_buf );
                }
                ImGui::TreePop ( );
            }
        }

        ImGui::TreePop ( );
    }
}


/**
 * @brief Vykreslí Ramdisk STD skupinu.
 *
 * Banky po 64 KB; počet závisí na velikosti aktivního média (ramdisk_std_active()) (64 / 256 / 512 / 1M / 16M).
 * Dbgapi enumeruje aktivní set (1..256). Pro velký set (256 banks) je
 * tree node levný (žádné per-bank decode hex view), takže bez clipperu.
 */
static void render_ramdisk_std_group ( st_MEMBROWSER_STATE *st,
                                        const st_MEMBROWSER_REGION_SNAPSHOT *snap )
{
    if ( !snapshot_has_kind ( snap, REGION_KIND_RAMDISK_STD ) ) return;

    if ( ImGui::TreeNodeEx ( _L ( "Ramdisk STD###mb_rt_rd_std" ),
                              ImGuiTreeNodeFlags_SpanAvailWidth ) ) {
        for ( int i = 0; i < snap->count; i++ ) {
            const st_REGION_DESC *r = &snap->items[i];
            if ( ( int ) r->kind != REGION_KIND_RAMDISK_STD ) continue;
            char label[64];
            std::snprintf ( label, sizeof ( label ),
                            _( "Bank 0x%02X (64 KB)" ),
                            ( unsigned ) r->sub_id );
            char id_buf[MB_REGIONS_ID_BUFLEN];
            std::snprintf ( id_buf, sizeof ( id_buf ),
                            "mb_rt_rd_std_%d", r->sub_id );
            render_leaf ( st, r, label, id_buf );
        }
        ImGui::TreePop ( );
    }
}


/**
 * @brief Vykreslí Ramdisk PEZIK skupinu (instance 68 nebo E8).
 *
 * V dbgapi je PEZIK kódovaný jako sub_id = pezik_instance * 8 + bank_idx.
 * Instance 0 = port 0x68 (sub_id 0..7), instance 1 = port 0xE8 (sub_id 8..15).
 *
 * @param st       Memory Browser state.
 * @param snap     Snapshot.
 * @param instance 0 (68) nebo 1 (E8).
 * @param label    Lokalizovaný label skupiny ("Ramdisk PEZIK 68" / "PEZIK E8").
 * @param id_str   ImGui ID suffix skupiny.
 */
static void render_ramdisk_pezik_instance ( st_MEMBROWSER_STATE *st,
                                             const st_MEMBROWSER_REGION_SNAPSHOT *snap,
                                             int instance,
                                             const char *label,
                                             const char *id_str )
{
    /* Zjisti zda instance má aspoň jednu bank v snapshotu. */
    bool has_any = false;
    for ( int i = 0; i < snap->count; i++ ) {
        const st_REGION_DESC *r = &snap->items[i];
        if ( ( int ) r->kind != REGION_KIND_RAMDISK_PEZIK ) continue;
        if ( ( r->sub_id / 8 ) == instance ) { has_any = true; break; }
    }
    if ( !has_any ) return;

    char id_buf[MB_REGIONS_ID_BUFLEN];
    std::snprintf ( id_buf, sizeof ( id_buf ), "%s###%s", label, id_str );
    if ( ImGui::TreeNodeEx ( id_buf, ImGuiTreeNodeFlags_SpanAvailWidth ) ) {
        for ( int b = 0; b < 8; b++ ) {
            int sub = instance * 8 + b;
            const st_REGION_DESC *r =
                find_desc ( snap, REGION_KIND_RAMDISK_PEZIK, sub );
            if ( !r ) continue;
            char lbl[64];
            std::snprintf ( lbl, sizeof ( lbl ),
                            _( "Bank %d (64 KB)" ), b );
            char leaf_id[MB_REGIONS_ID_BUFLEN];
            std::snprintf ( leaf_id, sizeof ( leaf_id ),
                            "mb_rt_pezik_%d", sub );
            render_leaf ( st, r, lbl, leaf_id );
        }
        ImGui::TreePop ( );
    }
}


/* ---------- Public API ------------------------------------------------- */


/**
 * @brief Vykreslí skupinu paměti zařízení devbus (REGION_KIND_DEVICE).
 *
 * Leaf za každý region připojeného zařízení, popisek = jméno regionu
 * z deskriptoru zařízení (anglický msgid, přeložený _()). Bez takového
 * regionu se skupina nevykreslí.
 *
 * @param st   Memory Browser state.
 * @param snap Snapshot.
 */
static void render_named_regions ( st_MEMBROWSER_STATE *st,
                                    const st_MEMBROWSER_REGION_SNAPSHOT *snap,
                                    en_REGION_KIND kind, const char *label )
{
    if ( !snapshot_has_kind ( snap, kind ) ) return;
    if ( ImGui::TreeNodeEx ( label,
                              ImGuiTreeNodeFlags_SpanAvailWidth ) ) {
        for ( int i = 0; i < snap->count; i++ ) {
            const st_REGION_DESC *r = &snap->items[i];
            if ( r->kind != kind ) continue;
            char id_buf[MB_REGIONS_ID_BUFLEN];
            std::snprintf ( id_buf, sizeof ( id_buf ), "mb_rt_dev%d", r->sub_id );
            render_leaf ( st, r, _( r->name ), id_buf );
        }
        ImGui::TreePop ( );
    }
}


extern "C" void membrowser_regions_render_tree ( st_MEMBROWSER_STATE *st,
                                                  const st_MEMBROWSER_REGION_SNAPSHOT *snap )
{
    if ( !st || !snap ) return;

    /* Skupina 1: Logical Z80 - vždy první, default selected. */
    render_single_kind ( st, snap, REGION_KIND_LOGICAL,
                          _( "Logical Z80 (current)" ) );

    /* Skupina 2: User RAM (64 KB). */
    render_single_kind ( st, snap, REGION_KIND_RAM, _( "User RAM (64 KB)" ) );

    /* Skupina 3: Monitor ROM lower/upper. */
    render_rom_group ( st, snap );

    /* Skupina 4: CG-ROM (single leaf). */
    render_single_kind ( st, snap, REGION_KIND_CGROM, _( "CG-ROM (4 KB)" ) );

    /* Skupina 5: VRAM (planes + 700 char/attr). */
    render_vram_group ( st, snap );

    /* Skupina 6: CG-RAM (jen 700 mode / MZ-700). */
    render_single_kind ( st, snap, REGION_KIND_CGRAM_700,
                          _( "CG-RAM (4 KB) [700 mode]" ) );

    /* Skupina 7: PCG (MZ-1500). */
    render_pcg_group ( st, snap );

    /* Skupina 8: Memext (RAM + FLASH banks). */
    render_memext_group ( st, snap );

    /* Skupina 9: Ramdisk STD. */
    render_ramdisk_std_group ( st, snap );

    /* Skupina 10+11: Ramdisk PEZIK 68 / E8 (oddělené skupiny pro lepší
     * UX - každá instance má vlastní port a vlastních 8 banks). */
    render_ramdisk_pezik_instance ( st, snap, 0,
                                     _( "Ramdisk PEZIK 0x68" ),
                                     "mb_rt_pezik_68" );
    render_ramdisk_pezik_instance ( st, snap, 1,
                                     _( "Ramdisk PEZIK 0xE8" ),
                                     "mb_rt_pezik_e8" );
    render_named_regions ( st, snap, REGION_KIND_RRD_CHIP, "RRD 1.1###mb_rt_rrd" );

    /* Skupina 12: PROHIBITED shadow (single leaf, jen pokud arch má). */
    render_single_kind ( st, snap, REGION_KIND_PROHIBITED_SHADOW,
                          _( "Prohibited shadow" ) );

    /* Skupina 13: paměť připojených zařízení devbus (jen MZ-700; bez
     * připojeného zařízení se skupina nezobrazí). */
    render_named_regions ( st, snap, REGION_KIND_DEVICE, _L ( "Expansion devices###mb_rt_devices" ) );
}


extern "C" int membrowser_regions_compute_optimal_panel_width ( void )
{
    /* Spočti max(CalcTextSize) z typických (= delších po lokalizaci) labelů
     * tree skupin a leafs. Reservation: indent (~28 px per nest) + arrow
     * (~16 px) + scrollbar (~14 px) + border (4 px) = ~62 px overhead nad
     * širším labelem. */
    const char *candidates[] = {
        _( "Logical Z80 (current)" ),
        _( "User RAM (64 KB)" ),
        _( "Monitor ROM" ),
        _( "lower (4 KB)" ),
        _( "upper (8 KB)" ),
        _( "CG-ROM (4 KB)" ),
        _( "VRAM" ),
        _( "Physical Planes" ),
        _( "Plane III (8 KB) [exVRAM]" ),
        _( "Plane IV (8 KB) [exVRAM]" ),
        _( "VRAM 700 char (2 KB)" ),
        _( "VRAM 700 attr (2 KB)" ),
        _( "CG-RAM (4 KB) [700 mode]" ),
        _( "PCG" ),
        _( "Memext" ),
        _( "RAM banks" ),
        _( "FLASH banks" ),
        _( "Bank 0xFF (4 KB) [R/O]" ),
        _( "Bank 0xFF (64 KB)" ),
        _( "Ramdisk STD" ),
        _( "Ramdisk PEZIK 0x68" ),
        _( "Ramdisk PEZIK 0xE8" ),
        _( "Prohibited shadow" ),
    };
    /* měří se písmem stromu (membrowser_regions_render_tree()) */
    ImGui::PushFont ( NULL, UI_GROUP_NAME_FONT );
    const float indent = ImGui::GetStyle ( ).IndentSpacing;
    float max_w = 0.0f;
    for ( size_t i = 0; i < sizeof ( candidates ) / sizeof ( candidates[0] ); i++ ) {
        ImVec2 sz = ImGui::CalcTextSize ( candidates[i] );
        /* Plane III/IV a banky leží o dvě úrovně stromu hlouběji */
        float adjusted = sz.x + indent;
        if ( std::strstr ( candidates[i], "Plane III" )
                || std::strstr ( candidates[i], "Plane IV" )
                || std::strstr ( candidates[i], "Bank 0x" ) ) {
            adjusted += 2.0f * indent;
        }
        if ( adjusted > max_w ) max_w = adjusted;
    }
    ImGui::PopFont ( );

    /* okraje panelu (UI_GROUP_PAD_X z obou stran) a svislý posuvník; výsledek v logických px */
    const float need = max_w + 2.0f * ui_px ( UI_GROUP_PAD_X ) + ImGui::GetStyle ( ).ScrollbarSize;
    const float scale = ( ui_scale_get ( ) > 0.0f ) ? ui_scale_get ( ) : 1.0f;
    int w = ( int ) ceilf ( need / scale );
    if ( w < MB_REGIONS_PANEL_MIN_W ) w = MB_REGIONS_PANEL_MIN_W;
    if ( w > MB_REGIONS_PANEL_MAX_W ) w = MB_REGIONS_PANEL_MAX_W;
    return w;
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
