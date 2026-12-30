/**
 * @file membrowser_window.cpp
 * @brief Memory Browser - okno (pět instancí: hlavní a #2 až #5).
 *
 * Rozvržení shora dolů (krok 11c přestavby UI, řádek nabídky krok S19):
 *   - řádek nabídky: File (Load BIN..., Save BIN...), Edit (Edit Mode, Clear
 *     Edited Marks, Fill at Cursor..., Undo, Redo, zmrazení bajtu, poznámka,
 *     Insert Character...) a View (Encoding >, Bytes per Row >, ASCII Column,
 *     PC Row, SP Row, Origin Labels, panely, Search); vpravo ploché prvky:
 *     předchozí a další stránka, "Page N of M" a přepínače panelů Regions
 *     a Layers (v úzkém okně zmizí text stránky, pak popisky přepínačů);
 *   - jedna lišta: výběr regionu (kombo skupin a podle skupiny kombo banky
 *     nebo zařízení), Go to (hex a desítkově), Edit, Search;
 *   - volitelný panel hledání;
 *   - tělo: vlevo strom regionů, uprostřed hex pohled (membrowser_hexview),
 *     vpravo panel vrstev; mezi nimi táhla šířky;
 *   - stavový řádek.
 *
 * Každá instance má vlastní st_MEMBROWSER_STATE a vlastní snapshot regionů;
 * sdílené mezi instancemi jsou zmrazené bajty, undo (podle regionu),
 * poznámky a snímky vrstvy Snapshot. Hlavní instance žije i po zavření okna,
 * #2 až #5 se zavřením okna smažou.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "membrowser_window.h"
#include "membrowser_state.h"
#include "membrowser_io.h"
#include "membrowser_encoding.h"
#include "membrowser_hexview.h"
#include "membrowser_fileio.h"
#include "membrowser_layers.h"
#include "membrowser_regions.h"
#include "membrowser_search.h"
#include "membrowser_char_inserter.h"
#include "membrowser_diff_window.h"
#include "membrowser_fill_dialog.h"
#include "membrowser_annot_dialog.h"
/* Edit semantics: recently-edited storage - clear na region switch. */
#include "membrowser_edited.h"
#include "membrowser_undo.h"
#include "membrowser_annotations.h"
#include "membrowser_status.h"
#include "hex_view_backend.h"

#include "libs/imgui/imgui.h"
/* V4.1+: ImGui::GetActiveID() je internal API - potřebné pro Pattern
 * Builder sync logiku (detekce kdy ASCII field má focus, abychom ho
 * nepřepisovali per-frame z search_pattern). */
#include "libs/imgui/imgui_internal.h"
#include "i18n.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"
#include "ui-imgui/uikit/ui_shortcut.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cfloat>
#include <new>     /* std::nothrow */

/* Zmrazení bajtu z nabídky Edit (přidání a odebrání vykoná emu vlákno). */
#include "ui-imgui/debugger/dbgapi_helpers.h"

extern "C" {
/* Direct include kvůli st_REGION_DESC + REGION_KIND_* konstantám pro
 * dropdown / fallback logic. Nikde v tomto souboru se NEVOLAJÍ funkce
 * dbgapi_regions_read/write/enumerate přímo - vše chodí přes
 * membrowser_io_*. */
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/debugger/freeze/freeze.h"

/* V3 multi-view: cfgroot_register_new_module pro 5 instancí + legacy
 * fallback sekce. Registrace probíhá uvnitř
 * membrowser_window_register_persistence_all (volaná z debugger.c). */
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"

/* PC/SP markers - direct cpu access pattern (proven by bpt_window,
 * bm_window, debugger_window). Single-thread UI read, no mutex. */
#include "mzarch/mzarch.h"

/* V0-leftovers F4: --memory-browser CLI flag - sdlapp_option_present. */
#include "libs/sdlapp/sdlapp_options.h"

/* V2: banking status row rozšířený - PROHIBITED/SCRW640/DMD detekce
 * per MZ-800 (GDG DMD + memory banking flagy). Pro MZ-700/MZ-1500 jen
 * PROHIBITED flag (700 mode + MZ-700 standalone). */
#include "emulator/hw-generic/memory/memory.h"
#if MZARCH == 800
#include "mzarch/mz800/gdg/mz800_gdg.h"
#include "mzarch/mz800/memory/mz800_memory.h"
#elif MZARCH == 700
#include "mzarch/mz700/memory/mz700_memory.h"
#endif
}


/**
 * @brief Interní reprezentace MembrowserView instance.
 *
 * V3 multi-view: 5 nezávislých instancí (main + #2..#5). Každá drží
 * vlastní st_MEMBROWSER_STATE + per-frame snapshot regionů. Sdílí pouze
 * globální freeze subsystém (= cheat-engine freeze bytes je shared mezi
 * instancemi záměrně - hex view kteréhokoliv okna vidí stejné frozen
 * adresy).
 *
 * window_id (např. "main", "2".."5") je použito v ###StableID konstrukci -
 * statický string z @c SLOT_WINDOW_ID pole, instance ho jen drží.
 */
struct MembrowserView
{
    int instance_idx;                 /**< 0=main, 1..4=#2..#5. */
    const char *window_id;            /**< Statický string ("main", "2", ...). */
    char win_id[16];                  /**< Stabilní ID okna "mb_<id>" (bez "###"); klíč záznamu v souboru rozvržení. */
    st_MEMBROWSER_STATE state;

    /* Snapshot regionů obnovovaný každý snímek; vlastní kopie instance
     * (uvolní ji membrowser_view_destroy). */
    st_MEMBROWSER_REGION_SNAPSHOT regions;

    /** Text pole vzoru hledání typu Bytes (z hex vzoru přes kódování
     *  sloupce ASCII); vlastní na instanci (dřív jeden pro všechny, V181). */
    char search_ascii[1024];
    /** ID textového pole search_ascii z minulého snímku (0 = ještě nekresleno). */
    ImGuiID search_ascii_id;

    /** Šířka okna v px, kterou potřebuje lišta nástrojů po tlačítko Search včetně okrajů okna (render_toolbar()); 0 = neměřeno. */
    float toolbar_need_px;
    /** Šířka okna v px, kterou potřebuje řádek nabídky s pravou skupinou v nejužší podobě (render_menubar()); 0 = neměřeno. */
    float menubar_need_px;
    /** Šířka okna v px, kterou potřebuje první řada otevřeného panelu hledání po Find All se zavíracím tlačítkem
     *  (render_search_panel()); 0 = panel zavřený nebo neměřeno. */
    float search_need_px;
    /** Šířka v px otevřených panelů Regions a Layers s táhly v šířkách, které si žádají (render_main_layout()); 0 = žádný. */
    float panels_need_px;
    /** Nejmenší šířka okna v logických px spočtená na konci minulého snímku (view_update_min_width()); 0 = ještě nespočtena,
     *  platí MB_WIN_MIN_W. */
    float min_w_logical;
    /** Potřebná šířka okna v px z minulého snímku; minimum se mění, až když se dva snímky po sobě shodnou. */
    float min_need_prev_px;
    /** Měřítko UI, při kterém se šířky naposledy měřily; 0 = ještě neměřeno. Po změně měřítka se šířky v px zahodí. */
    float min_scale;
    /** Číslo snímku ImGui, ve kterém se okno instance naposledy kreslilo (-1 = ještě nikdy); po přestávce se minimum měří znovu. */
    int last_frame;
    /** Šířka, o kterou okno samo vyrostlo kvůli vyššímu minimu (view_fit_width_to_min()), pro návrat po zavření panelu. */
    st_UI_WINDOW_GROWTH grow;
    /** Změřené minimum (min_w_logical) při minulém volání view_fit_width_to_min(); 0 = žádné (okno se právě otevřelo). */
    float grow_prev_min;
    /** Měřítko UI při minulém volání view_fit_width_to_min(); po změně se záznam růstu zahodí. */
    float grow_scale;
    /** Otevřené panely a hledání při minulém volání (bit 0 Regions, 1 Layers, 2 hledání). */
    unsigned grow_panels;
    /** Číslo snímku, ve kterém se naposledy zavřel panel nebo hledání (-1000 = dávno); pokles minima do MB_GROW_RELEASE_FRAMES vrátí šířku. */
    int grow_release_frame;
};

/**
 * @brief Počet snímků po zavření panelu nebo hledání, během kterých pokles změřeného minima vrátí šířku okna.
 *
 * Minimum se mění až po dvou shodných měřeních (view_update_min_width()),
 * tedy pár snímků po zavření; jiné poklesy minima (přepnutí na 32 bajtů na
 * řádek, jiný region) šířku nevracejí.
 */
#define MB_GROW_RELEASE_FRAMES 30

/* Stabilní window_id stringy per slot - drží lifetime po dobu programu,
 * pointer se předává do membrowser_view_create. */
static const char *const SLOT_WINDOW_ID[MB_INSTANCE_COUNT] = {
    "main", "2", "3", "4", "5"
};

/* Pole 5 instancí; index 0 = main, 1..4 = #2..#5. NULL = ještě nevytvořeno
 * (lazy create při prvním renderu pro odpovídající flag = true).
 *
 * Main: lazy v membrowser_window_render() při g_gui->showMemoryBrowserWindow.
 * #2..#5: lazy v render_one_slot() při g_gui->showMemoryBrowserWindowExtra[i]. */
static MembrowserView *s_views[MB_INSTANCE_COUNT] = {
    nullptr, nullptr, nullptr, nullptr, nullptr
};

/* Fokus hlavní instance vyžádaný membrowser_window_show_at() (aplikuje se
 * v membrowser_window_render před Begin). */
static bool s_main_focus_pending = false;

/** @brief [test] Počet řádků tabulky výsledků hledání nakreslených v posledním snímku (ořez clipperem). */
static int s_test_result_rows = 0;

/** @brief [test] Žádosti membrowser_window_test_request() podle instance (vykoná je kreslení instance). */
static en_MB_TEST_REQUEST s_test_req[MB_INSTANCE_COUNT] = {
    MB_TEST_REQ_NONE, MB_TEST_REQ_NONE, MB_TEST_REQ_NONE, MB_TEST_REQ_NONE, MB_TEST_REQ_NONE
};


/* ---- Pomocné rendery -------------------------------------------------- */


/* Najde aktuální region size (helper pro toolbar a status). */
static uint64_t find_current_region_size ( const MembrowserView *v )
{
    for ( int i = 0; i < v->regions.count; i++ ) {
        if ( v->regions.items[i].id == v->state.current_region_id ) {
            return ( uint64_t ) v->regions.items[i].size;
        }
    }
    return 0;
}


/* Najde writable flag aktuálního regionu. */
static bool find_current_region_writable ( const MembrowserView *v )
{
    for ( int i = 0; i < v->regions.count; i++ ) {
        if ( v->regions.items[i].id == v->state.current_region_id ) {
            return v->regions.items[i].writable != 0;
        }
    }
    return false;
}


/* ---- Snímkový kontext, nabídky a lišta (krok 11c) -------------------------- */


/**
 * @brief Kontext jednoho kreslení instance: vybraný region, zápis, backend a údaje pro hex pohled.
 *
 * Sestaví ho mb_frame_build() po dohledání regionu, před nabídkami a lištou,
 * takže nabídky, lišta, hex pohled, modály a klávesy pracují ve snímku se
 * stejným regionem a backendem. Platí jen ve snímku, ve kterém vznikl (ID
 * regionu platí jen pro jeden výčet regionů).
 *
 * Invarianty: can_edit implikuje hw_writable; total == 0, právě když region
 * je NULL nebo prázdný.
 */
struct MbFrame
{
    const st_REGION_DESC *region;        /**< Vybraný region ve snapshotu instance; NULL = žádný. */
    uint64_t total;                      /**< Velikost regionu v bajtech; 0 = bez regionu. */
    bool hw_writable;                    /**< Do regionu jde zapisovat (st_REGION_DESC.writable). */
    bool can_edit;                       /**< hw_writable a zapnutý Edit: okno smí zapisovat. */
    int addr_digits;                     /**< Počet hex číslic adresy v regionu (4, 6 nebo 8). */
    st_HEX_VIEW_BACKEND be;              /**< Backend regionu; zápis (write_bytes) jen při can_edit. */
    st_MEMBROWSER_HEXVIEW_EXTRAS extras; /**< Region pro vrstvy, nabídku řádku, undo a modály. */
};


/**
 * @brief Počet hex číslic adresy regionu dané velikosti (jako hex pohled).
 * @param total Velikost regionu v bajtech.
 * @return 4 do 64 KB, 6 do 16 MB, jinak 8.
 */
static int mb_addr_digits ( uint64_t total )
{
    if ( total <= 0x10000ULL ) return 4;
    if ( total <= 0x1000000ULL ) return 6;
    return 8;
}


/**
 * @brief Sestaví snímkový kontext instance (viz MbFrame).
 *
 * V regionu jen pro čtení (nebo bez regionu) vypne Edit, jako to dřív dělalo
 * tlačítko Edit v liště.
 *
 * @param v Instance; nesmí být NULL.
 * @param[out] f Kontext; nesmí být NULL.
 * @pre v->state.current_region_id je dohledané pro snapshot tohoto snímku.
 * @post f->be je backend regionu (bez regionu nulový); v->state.edit_enabled je false, když region nejde zapisovat.
 */
static void mb_frame_build ( MembrowserView *v, MbFrame *f )
{
    st_MEMBROWSER_STATE *st = &v->state;
    std::memset ( f, 0, sizeof ( *f ) );
    for ( int i = 0; i < v->regions.count; i++ ) {
        if ( v->regions.items[i].id == st->current_region_id ) {
            f->region = &v->regions.items[i];
            break;
        }
    }
    f->total = f->region ? ( uint64_t ) f->region->size : 0;
    f->hw_writable = f->region && f->region->writable != 0;
    if ( !f->hw_writable ) st->edit_enabled = false;
    f->can_edit = f->hw_writable && st->edit_enabled;
    f->addr_digits = mb_addr_digits ( f->total );
    if ( st->current_region_id >= 0 ) {
        membrowser_io_make_emu_backend ( &f->be, st->current_region_id, f->can_edit );
    }
    f->extras.region_id = st->current_region_id;
    f->extras.region_kind = st->current_key.kind;
    f->extras.sub_id = st->current_key.sub_id;
    f->extras.logical_base = f->region ? f->region->logical_base : 0xFFFFFFFFu;
    f->extras.region_name = f->region ? f->region->name : NULL;
}


/**
 * @brief Bublina posledního prvku i u zakázaného prvku (položka nabídky), zalomená jako ui_tooltip().
 *
 * ui_tooltip() bublinu zakázaného prvku neukáže; zakázaná položka nabídky ale
 * má říct, proč je zakázaná. Zkratky ukazuje podle platformy
 * (ui_shortcut_text()).
 *
 * @param text Přeložený text; NULL nebo prázdný = nic.
 * @pre Uvnitř okna, hned po prvku.
 */
static void mb_tooltip ( const char *text )
{
    if ( !text || !*text ) return;
    if ( !ImGui::IsItemHovered ( ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled ) ) return;
    /* písmo a zalamování se vyjmou před EndTooltip() (UiTooltipScope) */
    if ( UiTooltipScope tip{} ) {
        ImGui::TextUnformatted ( ui_shortcut_text ( text ).c_str ( ) );
    }
}


/**
 * @brief Mezera mezi skupinami lišty (UI_TOOLBAR_GROUP_GAP): prázdný prvek lišty nulové šířky.
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
static void mb_toolbar_gap ( void )
{
    ui_toolbar_item ( );
    ImGui::Dummy ( ImVec2 ( 0.0f, 0.0f ) );
}


/**
 * @brief Kombo banky regionů jednoho druhu v liště: text "Bank" a seznam připojených bank.
 *
 * Pro Memext (RAM, FLASH), Ramdisk STD a Ramdisk PEZIK. Banka se ukazuje
 * jako sub_id - @p sub_min (PEZIK 0xE8 má sub_id 8 až 15 a banky 0 až 7).
 *
 * @param v       Instance; nesmí být NULL.
 * @param id      ID komba ("##mb_memext_bank").
 * @param kind    Druh regionu, jehož banky kombo nabízí.
 * @param sub_min Nejmenší sub_id banky.
 * @param sub_max Největší sub_id banky.
 * @param tooltip Přeložená bublina komba.
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 * @post Výběr banky přepne region instance (membrowser_state_select_region()).
 */
static void render_bank_combo ( MembrowserView *v, const char *id, int kind, int sub_min, int sub_max, const char *tooltip )
{
    st_MEMBROWSER_STATE *st = &v->state;
    const st_MEMBROWSER_REGION_SNAPSHOT *snap = &v->regions;
    ui_toolbar_text ( _( "Bank" ) );
    ui_toolbar_item ( );
    char cur[16];
    std::snprintf ( cur, sizeof ( cur ), "0x%02X", ( unsigned ) ( st->current_key.sub_id - sub_min ) & 0xFFu );
    const char *widest[1] = { "0xFF" };
    ImGui::SetNextItemWidth ( ui_combo_fit_width ( widest, 1 ) );
    if ( ui_combo_begin ( id, cur ) ) {
        for ( int i = 0; i < snap->count; i++ ) {
            const st_REGION_DESC *r = &snap->items[i];
            if ( !r->connected || ( int ) r->kind != kind ) continue;
            if ( r->sub_id < sub_min || r->sub_id > sub_max ) continue;
            char opt[16];
            std::snprintf ( opt, sizeof ( opt ), "0x%02X", ( unsigned ) ( r->sub_id - sub_min ) & 0xFFu );
            const bool sel = ( r->sub_id == st->current_key.sub_id );
            ImGui::PushID ( r->sub_id );
            if ( ImGui::Selectable ( opt, sel ) ) membrowser_state_select_region ( st, r->id, kind, r->sub_id );
            if ( sel ) ImGui::SetItemDefaultFocus ( );
            ImGui::PopID ( );
        }
        ui_combo_end ( );
    }
    ui_tooltip ( tooltip );
}


/**
 * @brief Výběr regionu v liště: kombo skupin a podle skupiny kombo typu a banky (Memext), banky (Ramdisk) nebo zařízení.
 *
 * Kombo skupin nabízí jen skupiny, které mají v posledním výčtu připojený
 * region; jeho šířka je podle nejdelšího jména všech skupin, takže se lišta
 * při přepnutí regionu neposouvá. Skupina s bankami při výběru přepne na
 * první připojenou banku.
 *
 * @param v Instance; nesmí být NULL.
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
static void render_region_controls ( MembrowserView *v )
{
    st_MEMBROWSER_STATE *st = &v->state;
    const st_MEMBROWSER_REGION_SNAPSHOT *snap = &v->regions;

    const en_MEMBROWSER_REGION_GROUP cur_group = membrowser_region_kind_to_group ( st->current_key.kind, st->current_key.sub_id );
    bool group_available[MB_RG__COUNT] = { false };
    for ( int i = 0; i < snap->count; i++ ) {
        const st_REGION_DESC *r = &snap->items[i];
        if ( !r->connected ) continue;
        const en_MEMBROWSER_REGION_GROUP g = membrowser_region_kind_to_group ( ( int ) r->kind, r->sub_id );
        if ( g >= 0 && g < MB_RG__COUNT ) group_available[g] = true;
    }

    const char *names[MB_RG__COUNT];
    for ( int g = 0; g < MB_RG__COUNT; g++ ) names[g] = _( membrowser_group_label_en ( ( en_MEMBROWSER_REGION_GROUP ) g ) );
    ui_toolbar_item ( );
    ImGui::SetNextItemWidth ( ui_combo_fit_width ( names, MB_RG__COUNT ) );
    if ( ui_combo_begin ( "##mb_region_group_combo", _( membrowser_group_label_en ( cur_group ) ) ) ) {
        for ( int g = 0; g < MB_RG__COUNT; g++ ) {
            if ( !group_available[g] ) continue;
            const en_MEMBROWSER_REGION_GROUP new_g = ( en_MEMBROWSER_REGION_GROUP ) g;
            const bool selected = ( ( int ) cur_group == g );
            ImGui::PushID ( g );
            if ( ImGui::Selectable ( names[g], selected ) ) {
                /* skupina bez banky: kanonický region; skupina s bankami: první připojený region skupiny */
                int new_kind = REGION_KIND_LOGICAL;
                int new_sub = 0;
                bool found = false;
                if ( membrowser_group_has_subcontrols ( new_g ) ) {
                    for ( int i = 0; i < snap->count && !found; i++ ) {
                        const st_REGION_DESC *r = &snap->items[i];
                        if ( r->connected && membrowser_region_kind_to_group ( ( int ) r->kind, r->sub_id ) == new_g ) {
                            new_kind = ( int ) r->kind;
                            new_sub = r->sub_id;
                            found = true;
                        }
                    }
                }
                if ( !found ) membrowser_group_to_region ( new_g, 0, 0, &new_kind, &new_sub );
                const int new_id = membrowser_io_find_region ( snap, new_kind, new_sub );
                if ( new_id >= 0 ) membrowser_state_select_region ( st, new_id, new_kind, new_sub );
            }
            if ( selected ) ImGui::SetItemDefaultFocus ( );
            ImGui::PopID ( );
        }
        ui_combo_end ( );
    }
    ui_test_mark ( "mb.region_combo" );
    ui_tooltip ( _( "Select memory region category" ) );

    if ( cur_group == MB_RG_MEMEXT ) {
        /* typ RAM / FLASH: jen typy s připojenou bankou */
        bool type_avail[2] = { false, false };
        for ( int i = 0; i < snap->count; i++ ) {
            const st_REGION_DESC *r = &snap->items[i];
            if ( !r->connected ) continue;
            if ( r->kind == REGION_KIND_MEMEXT_RAM ) type_avail[0] = true;
            if ( r->kind == REGION_KIND_MEMEXT_FLASH ) type_avail[1] = true;
        }
        const int cur_type = ( st->current_key.kind == REGION_KIND_MEMEXT_FLASH ) ? 1 : 0;
        const char *type_labels[2] = { "RAM", "FLASH" };
        ui_toolbar_item ( );
        ImGui::SetNextItemWidth ( ui_combo_fit_width ( type_labels, 2 ) );
        if ( ui_combo_begin ( "##mb_memext_type", type_labels[cur_type] ) ) {
            for ( int t = 0; t < 2; t++ ) {
                if ( !type_avail[t] ) continue;
                const bool sel = ( t == cur_type );
                if ( ImGui::Selectable ( type_labels[t], sel ) ) {
                    const int wanted_kind = ( t == 1 ) ? REGION_KIND_MEMEXT_FLASH : REGION_KIND_MEMEXT_RAM;
                    for ( int i = 0; i < snap->count; i++ ) {
                        const st_REGION_DESC *r = &snap->items[i];
                        if ( r->connected && ( int ) r->kind == wanted_kind ) {
                            membrowser_state_select_region ( st, r->id, wanted_kind, r->sub_id );
                            break;
                        }
                    }
                }
                if ( sel ) ImGui::SetItemDefaultFocus ( );
            }
            ui_combo_end ( );
        }
        ui_tooltip ( _( "Memext memory type" ) );
        render_bank_combo ( v, "##mb_memext_bank", st->current_key.kind, 0, 0xFF, _( "Memext bank index" ) );
    } else if ( cur_group == MB_RG_RAMDISK_STD ) {
        render_bank_combo ( v, "##mb_ramdisk_bank", REGION_KIND_RAMDISK_STD, 0, 0xFF, _( "Ramdisk STD bank index" ) );
    } else if ( cur_group == MB_RG_RAMDISK_PEZIK_68 ) {
        render_bank_combo ( v, "##mb_pezik_bank", REGION_KIND_RAMDISK_PEZIK, 0, 7, _( "Ramdisk PEZIK port 0x68 bank index" ) );
    } else if ( cur_group == MB_RG_RAMDISK_PEZIK_E8 ) {
        render_bank_combo ( v, "##mb_pezik_bank", REGION_KIND_RAMDISK_PEZIK, 8, 15, _( "Ramdisk PEZIK port 0xE8 bank index" ) );
    } else if ( cur_group == MB_RG_DEVICE || cur_group == MB_RG_RRD ) {
        const en_REGION_KIND kind = cur_group == MB_RG_RRD ? REGION_KIND_RRD_CHIP : REGION_KIND_DEVICE;
        const st_REGION_DESC *cur = NULL;
        const char *dev_names[32];
        int dev_n = 0;
        for ( int i = 0; i < snap->count; i++ ) {
            const st_REGION_DESC *r = &snap->items[i];
            if ( r->kind != kind ) continue;
            if ( r->sub_id == st->current_key.sub_id ) cur = r;
            if ( r->connected && dev_n < 32 ) dev_names[dev_n++] = _( r->name );
        }
        ui_toolbar_item ( );
        ImGui::SetNextItemWidth ( ui_combo_fit_width ( dev_names, dev_n ) );
        if ( ui_combo_begin ( "##mb_device_region", cur ? _( cur->name ) : "?" ) ) {
            for ( int i = 0; i < snap->count; i++ ) {
                const st_REGION_DESC *r = &snap->items[i];
                if ( !r->connected || r->kind != kind ) continue;
                const bool sel = ( r->sub_id == st->current_key.sub_id );
                ImGui::PushID ( r->sub_id );
                if ( ImGui::Selectable ( _( r->name ), sel ) ) membrowser_state_select_region ( st, r->id, kind, r->sub_id );
                if ( sel ) ImGui::SetItemDefaultFocus ( );
                ImGui::PopID ( );
            }
            ui_combo_end ( );
        }
        ui_tooltip ( cur_group == MB_RG_RRD ? _( "Physical RRD chip (read-only)" )
                                           : _( "Memory of a connected expansion device" ) );
    }
}


/**
 * @brief Lišta okna: region, Go to, Edit, Search (poslední prvek).
 *
 * Go to je dvojice polí jedné hodnoty (hex s předponou 0x a desítkově,
 * ui_hexdec_field(); parser polí adres desítkový zápis s předponou nezná,
 * proto desítkové pole zůstává). Hodnota je vždy v regionu (pole ji ořízne);
 * kurzor se přesune až Enter v kterémkoli z polí nebo tlačítko Go. Edit je
 * přepínač se stavem tvarem (zakázaný v regionu jen pro čtení), Search
 * otevře panel hledání a dá fokus do pole vzoru. Stránky a přepínače panelů
 * jsou od kroku S19 v řádku nabídky (render_menubar_right()).
 *
 * @param v Instance; nesmí být NULL.
 * @param f Snímkový kontext; nesmí být NULL.
 * @pre Uvnitř okna instance, pod nabídkovou lištou.
 * @post v->toolbar_need_px je šířka okna, při které se lišta vejde celá.
 */
static void render_toolbar ( MembrowserView *v, const MbFrame *f )
{
    st_MEMBROWSER_STATE *st = &v->state;
    ui_toolbar_begin ( "mb_toolbar" );

    render_region_controls ( v );
    mb_toolbar_gap ( );

    /* Go to: Enter se pozná před kreslením polí (pole ho samo zpracuje a přestane být aktivní) */
    ui_toolbar_text ( _( "Go to" ) );
    ui_toolbar_item ( );
    const unsigned goto_max = ( f->total > 0 ) ? ( unsigned ) ( f->total - 1 ) : 0u;
    if ( st->goto_addr > goto_max ) st->goto_addr = goto_max;
    ImGui::PushID ( "mb_goto" );
    const ImGuiID hex_id = ImGui::GetID ( "##hex" );
    const ImGuiID dec_id = ImGui::GetID ( "##dec" );
    ImGui::PopID ( );
    const ImGuiID active = ImGui::GetActiveID ( );
    bool go = ( active == hex_id || active == dec_id )
              && ( ImGui::IsKeyPressed ( ImGuiKey_Enter, false ) || ImGui::IsKeyPressed ( ImGuiKey_KeypadEnter, false ) );
    ImGui::BeginDisabled ( f->total == 0 );
    unsigned goto_val = st->goto_addr;
    ui_hexdec_field ( "mb_goto", &goto_val, goto_max );
    st->goto_addr = goto_val;
    ImGui::EndDisabled ( );
    ui_test_mark ( "mb.goto" );
    ui_tooltip ( _( "Address in the region, hex on the left, decimal on the right. Enter or Go moves the cursor there." ) );
    /* textová pole lišty: hex pohled jim nebere znaky (ASCII editace) */
    membrowser_hexview_register_toolbar_input ( hex_id );
    membrowser_hexview_register_toolbar_input ( dec_id );
    ui_toolbar_item ( );
    ImGui::BeginDisabled ( f->total == 0 );
    if ( ui_tool_icon_button ( "##mb_goto_go", ICON_LC_CORNER_DOWN_LEFT, ">", _( "Go to the address (Enter)" ) ) ) go = true;
    ImGui::EndDisabled ( );
    ui_test_mark ( "mb.goto_go" );
    if ( go && f->total > 0 ) {
        st->cursor_addr = st->goto_addr;
        st->edit_nibble = 0;
        membrowser_state_save_to_persisted ( st );
    }

    mb_toolbar_gap ( );
    ImGui::BeginDisabled ( !f->hw_writable );
    bool edit = st->edit_enabled;
    if ( ui_toolbar_toggle ( _L ( "Edit##mb_edit_toggle" ), ICON_LC_PENCIL, &edit,
                             f->hw_writable ? _( "Toggle edit mode (off by default for safety, F2 shortcut)" )
                                            : _( "Region is read-only" ) ) ) {
        st->edit_enabled = edit;
        st->edit_nibble = 0;
    }
    ImGui::EndDisabled ( );
    ui_test_mark ( "mb.edit_toggle" );

    bool search = st->search_panel_open;
    if ( ui_toolbar_toggle ( _L ( "Search##mb_search_btn" ), ICON_LC_SEARCH, &search,
                             _( "Show or hide the search panel (Ctrl+F)" ) ) ) {
        st->search_panel_open = search;
        if ( search ) st->search_focus_pending = true;
    }
    ui_test_mark ( "mb.search_btn" );

    /* Search je poslední prvek lišty: šířka, kterou lišta potřebuje, pro minimální šířku okna */
    {
        const ImGuiWindow *window = ImGui::GetCurrentWindow ( );
        if ( !window->SkipItems ) v->toolbar_need_px = ceilf ( ImGui::GetItemRectMax ( ).x - window->Pos.x + window->WindowPadding.x );
    }

    ui_toolbar_end ( );
}


/**
 * @brief Pravá skupina řádku nabídky: předchozí a další stránka, text "Page N of M" a přepínače panelů Regions a Layers.
 *
 * Ploché prvky ui_menubar_*() zarovnané k pravému okraji (krok S19; dřív
 * pravá skupina lišty nástrojů). Stránka má 16 řádků jako PgUp a PgDn.
 * V úzkém okně nejdřív zmizí text stránky (údaj je pak druhým řádkem
 * bubliny šipek), potom popisky přepínačů (zůstanou ikony, popisek je
 * v bublině).
 *
 * @param v Instance; nesmí být NULL.
 * @param f Snímkový kontext; nesmí být NULL.
 * @pre Uvnitř nabídkové lišty okna, po nabídkách.
 * @post v->menubar_need_px je šířka okna, při které se skupina v nejužší podobě vejde vedle nabídek.
 */
static void render_menubar_right ( MembrowserView *v, const MbFrame *f )
{
    st_MEMBROWSER_STATE *st = &v->state;
    ui_menubar_right_begin ( "mb_menubar_right" );

    int bpr = st->bytes_per_row;
    if ( bpr != 8 && bpr != 16 && bpr != 32 ) bpr = 16;
    const uint64_t page_bytes = ( uint64_t ) bpr * 16ULL;
    const uint64_t total_pages = ( f->total + page_bytes - 1ULL ) / page_bytes;
    const uint64_t cur_page = ( uint64_t ) st->cursor_addr / page_bytes;

    /* text stránky a jeho nejširší podoba ("8" na každou číslici), ať prvky za ním stojí */
    char page[64] = "", widest[64] = "";
    if ( f->total > 0 ) {
        char nines[24];
        const int nd = std::snprintf ( nines, sizeof ( nines ), "%llu", ( unsigned long long ) total_pages );
        for ( int i = 0; i < nd && i < ( int ) sizeof ( nines ) - 1; i++ ) nines[i] = '8';
        const unsigned long long widest_n = std::strtoull ( nines, NULL, 10 );
        std::snprintf ( page, sizeof ( page ), _( "Page %llu of %llu" ), ( unsigned long long ) ( cur_page + 1ULL ),
                        ( unsigned long long ) total_pages );
        std::snprintf ( widest, sizeof ( widest ), _( "Page %llu of %llu" ), widest_n, widest_n );
    }
    /* bez textu v řádku nabídky nese údaj o stránce bublina šipek */
    const bool page_in_tip = page[0] && ui_menubar_right_level ( ) >= UI_MENUBAR_LEVEL_NO_TEXT;
    char tip_prev[160], tip_next[160];
    if ( page_in_tip ) {
        std::snprintf ( tip_prev, sizeof ( tip_prev ), "%s\n%s", _( "Previous page (PgUp)" ), page );
        std::snprintf ( tip_next, sizeof ( tip_next ), "%s\n%s", _( "Next page (PgDn)" ), page );
    } else {
        std::snprintf ( tip_prev, sizeof ( tip_prev ), "%s", _( "Previous page (PgUp)" ) );
        std::snprintf ( tip_next, sizeof ( tip_next ), "%s", _( "Next page (PgDn)" ) );
    }

    if ( ui_menubar_icon_button ( "##mb_page_prev", ICON_LC_CHEVRON_UP, "<", f->total > 0 && cur_page > 0, tip_prev ) && cur_page > 0 ) {
        st->cursor_addr = ( uint32_t ) ( ( cur_page - 1ULL ) * page_bytes );
        st->edit_nibble = 0;
        membrowser_state_save_to_persisted ( st );
    }
    ui_test_mark ( "mb.page_prev" );
    if ( ui_menubar_icon_button ( "##mb_page_next", ICON_LC_CHEVRON_DOWN, ">", f->total > 0 && cur_page + 1ULL < total_pages, tip_next )
         && cur_page + 1ULL < total_pages ) {
        st->cursor_addr = ( uint32_t ) ( ( cur_page + 1ULL ) * page_bytes );
        st->edit_nibble = 0;
        membrowser_state_save_to_persisted ( st );
    }
    ui_test_mark ( "mb.page_next" );
    if ( page[0] ) {
        ui_menubar_text ( page, widest );
        /* značka jen s kresleným textem (jinak by nesla obdélník šipky) */
        if ( ui_menubar_right_level ( ) == UI_MENUBAR_LEVEL_FULL ) ui_test_mark ( "mb.page_text" );
    }

    bool regions = st->regions_panel_open;
    if ( ui_menubar_toggle ( _L ( "Regions##mb_regions_toggle" ), ICON_LC_PANEL_LEFT, &regions,
                             _( "Toggle Regions sidebar (hierarchical region tree)" ) ) ) {
        st->regions_panel_open = regions;
        membrowser_state_save_to_persisted ( st );
    }
    ui_test_mark ( "mb.regions_toggle" );
    bool layers = st->layers_panel_open;
    if ( ui_menubar_toggle ( _L ( "Layers##mb_layers_toggle" ), ICON_LC_LAYERS, &layers,
                             _( "Toggle Layers side panel (color overlays, snapshot, freeze)" ) ) ) {
        st->layers_panel_open = layers;
        membrowser_state_save_to_persisted ( st );
    }
    ui_test_mark ( "mb.layers_toggle" );

    v->menubar_need_px = ui_menubar_right_end ( );
}


/**
 * @brief Nabídka File: Load BIN..., Save BIN....
 *
 * Load BIN... je zakázané v regionu jen pro čtení (dřív povolené, chyba až po
 * výběru souboru a rozsahu).
 *
 * @param v Instance.
 * @param f Snímkový kontext.
 * @pre Uvnitř nabídkové lišty okna.
 */
static void render_menu_file ( MembrowserView *v, const MbFrame *f )
{
    st_MEMBROWSER_STATE *st = &v->state;
    const bool open = ImGui::BeginMenu ( _L ( "File##mb_menu_file" ) );
    ui_test_mark ( "mb.menu_file" );
    if ( !open ) return;
    if ( ImGui::MenuItem ( _L ( "Load BIN...##mb_load_bin" ), NULL, false, f->total > 0 && f->hw_writable ) ) {
        membrowser_fileio_open_load ( st->instance_idx, st->current_region_id );
    }
    ui_test_mark ( "mb.file_load" );
    mb_tooltip ( f->hw_writable ? _( "Load .bin file into current region" ) : _( "Region is read-only" ) );
    if ( ImGui::MenuItem ( _L ( "Save BIN...##mb_save_bin" ), NULL, false, f->total > 0 ) ) {
        membrowser_fileio_open_save ( st->instance_idx, st->current_region_id );
    }
    ui_test_mark ( "mb.file_save" );
    mb_tooltip ( _( "Save current region content into .bin file" ) );
    ImGui::EndMenu ( );
}


/**
 * @brief Nabídka Edit: Edit Mode, Clear Edited Marks, Fill at Cursor..., Undo, Redo, Freeze, poznámka, Insert Character....
 *
 * Akce pracují s bajtem pod kurzorem (stejné jako nabídka řádku hex pohledu,
 * která kurzor přesune na bajt pod pravým klikem). Zápis do paměti (Fill,
 * Undo, Redo, Insert Character) je povolený jen se zapnutým Edit; zakázaná
 * položka v bublině řekne proč.
 *
 * @param v Instance.
 * @param f Snímkový kontext.
 * @pre Uvnitř nabídkové lišty okna.
 */
static void render_menu_edit ( MembrowserView *v, MbFrame *f )
{
    st_MEMBROWSER_STATE *st = &v->state;
    const bool open = ImGui::BeginMenu ( _L ( "Edit##mb_menu_edit" ) );
    ui_test_mark ( "mb.menu_edit" );
    if ( !open ) return;
    const int kind = st->current_key.kind;
    const int sub = st->current_key.sub_id;
    const uint32_t cur = st->cursor_addr;
    const char *why_not = !f->hw_writable ? _( "Region is read-only" ) : _( "Turn on Edit Mode (F2) to write into the region." );

    bool edit = st->edit_enabled;
    if ( ImGui::MenuItem ( _L ( "Edit Mode##mb_edit_mode" ), "F2", &edit, f->hw_writable ) ) {
        st->edit_enabled = edit;
        st->edit_nibble = 0;
    }
    ui_test_mark ( "mb.edit_mode" );
    mb_tooltip ( f->hw_writable ? _( "Toggle edit mode (off by default for safety, F2 shortcut)" ) : _( "Region is read-only" ) );
    const int edited_n = membrowser_edited_count_for_instance ( st->instance_idx );
    if ( ImGui::MenuItem ( _L ( "Clear Edited Marks##mb_edit_clear" ), NULL, false, edited_n > 0 ) ) {
        membrowser_edited_clear_for_instance ( st->instance_idx );
    }
    char tip[160];
    std::snprintf ( tip, sizeof ( tip ), _( "Clear recently-edited byte highlights (%d)" ), edited_n );
    mb_tooltip ( tip );
    ImGui::Separator ( );

    if ( ImGui::MenuItem ( _L ( "Fill at Cursor...##mb_edit_fill" ), NULL, false, f->can_edit && f->total > 0 ) ) {
        membrowser_fill_dialog_request_open ( st->instance_idx, kind, sub, ( uint64_t ) cur, f->total, f->region ? f->region->name : "" );
    }
    ui_test_mark ( "mb.edit_fill" );
    mb_tooltip ( f->can_edit ? _( "Fill a range from the cursor with zeros, a value, a pattern or random bytes." ) : why_not );
    int undo_n = 0, redo_n = 0;
    membrowser_undo_stats ( kind, sub, &undo_n, &redo_n );
    char text[80];
    char label[96];
    std::snprintf ( text, sizeof ( text ), _( "Undo (%d levels)" ), undo_n );
    std::snprintf ( label, sizeof ( label ), "%s###mb_edit_undo", text );
    if ( ImGui::MenuItem ( label, ui_shortcut_text ( "Ctrl+Z" ).c_str ( ), false, f->can_edit && undo_n > 0 ) ) {
        membrowser_fill_dialog_do_undo ( &f->be, kind, sub, st->instance_idx );
    }
    ui_test_mark ( "mb.edit_undo" );
    if ( !f->can_edit ) mb_tooltip ( why_not );
    std::snprintf ( text, sizeof ( text ), _( "Redo (%d levels)" ), redo_n );
    std::snprintf ( label, sizeof ( label ), "%s###mb_edit_redo", text );
    if ( ImGui::MenuItem ( label, ui_shortcut_text ( "Ctrl+Y" ).c_str ( ), false, f->can_edit && redo_n > 0 ) ) {
        membrowser_fill_dialog_do_redo ( &f->be, kind, sub, st->instance_idx );
    }
    ui_test_mark ( "mb.edit_redo" );
    if ( !f->can_edit ) mb_tooltip ( why_not );
    ImGui::Separator ( );

    uint8_t val = 0;
    const bool have_val = f->be.read_bytes && f->total > 0 && f->be.read_bytes ( f->be.ctx, ( uint64_t ) cur, &val, 1 ) == 1;
    if ( freeze_is_frozen ( kind, sub, cur, NULL ) ) {
        if ( ImGui::MenuItem ( _L ( "Unfreeze Byte##mb_edit_unfreeze" ) ) ) ( void ) dbg_ui_freeze_remove ( kind, sub, cur );
    } else {
        std::snprintf ( label, sizeof ( label ), _( "Freeze Byte (= 0x%02X)###mb_edit_freeze" ), ( unsigned ) val );
        if ( ImGui::MenuItem ( label, NULL, false, have_val && freeze_region_supported ( kind ) ) ) ( void ) dbg_ui_freeze_add ( kind, sub, cur, val );
    }
    /* CG-ROM Freeze nepodporuje (freeze_region_supported()). */
    mb_tooltip ( freeze_region_supported ( kind ) ? _( "Keep the byte at the cursor at this value (the emulator writes it back every frame)." )
                                                  : _( "Freeze does not support the CG-ROM." ) );
    const st_MB_ANNOTATION *annot = membrowser_annotations_find ( kind, sub, cur );
    if ( ImGui::MenuItem ( annot ? _L ( "Edit Annotation...##mb_edit_annot" ) : _L ( "Add Annotation...##mb_edit_annot" ), NULL, false,
                           f->total > 0 ) ) {
        membrowser_annot_dialog_request_open ( st->instance_idx, kind, sub, cur );
    }
    ui_test_mark ( "mb.edit_annot" );
    if ( annot ) {
        if ( ImGui::MenuItem ( _L ( "Delete Annotation##mb_edit_annot_del" ) ) )
            membrowser_annot_dialog_delete_at ( st->instance_idx, kind, sub, cur );
        ui_test_mark ( "mb.edit_annot_del" );
    }
    ImGui::Separator ( );
    if ( ImGui::MenuItem ( _L ( "Insert Character...##mb_edit_charins" ), NULL, false, f->can_edit ) ) {
        membrowser_char_inserter_open ( st->instance_idx );
    }
    mb_tooltip ( f->can_edit ? _( "Open the Char Inserter: a click on a character writes it at the cursor." ) : why_not );
    ImGui::EndMenu ( );
}


/**
 * @brief Nabídka View: Encoding >, Bytes per Row >, ASCII Column, PC Row, SP Row, Origin Labels, panely, Search.
 *
 * PC Row, SP Row a Origin Labels mají smysl jen v regionu Logical Z80; jinde
 * jsou zakázané (dřív skryté).
 *
 * @param v Instance.
 * @pre Uvnitř nabídkové lišty okna.
 */
static void render_menu_view ( MembrowserView *v )
{
    st_MEMBROWSER_STATE *st = &v->state;
    const bool open = ImGui::BeginMenu ( _L ( "View##mb_menu_view" ) );
    ui_test_mark ( "mb.menu_view" );
    if ( !open ) return;
    bool changed = false;

    const bool enc_open = ImGui::BeginMenu ( _L ( "Encoding##mb_view_enc" ) );
    ui_test_mark ( "mb.view_enc" );
    if ( enc_open ) {
        for ( int i = 0; i < ( int ) MEMBROWSER_ENC__COUNT; i++ ) {
            ImGui::PushID ( i );
            if ( ImGui::MenuItem ( membrowser_encoding_label ( i ), NULL, st->current_encoding == i ) && st->current_encoding != i ) {
                st->current_encoding = i;
                st->edit_nibble = 0;
                changed = true;
                /* nové dekódování ve sloupci ASCII: stránková cache čtení se zahodí */
                membrowser_io_cache_invalidate_all ( );
            }
            ImGui::PopID ( );
        }
        ImGui::EndMenu ( );
    }
    mb_tooltip ( _( "ASCII column encoding" ) );

    const bool bpr_open = ImGui::BeginMenu ( _L ( "Bytes per Row##mb_view_bpr" ) );
    ui_test_mark ( "mb.view_bpr" );
    if ( bpr_open ) {
        static const int options[3] = { 8, 16, 32 };
        static const char *const marks[3] = { "mb.view_bpr_8", "mb.view_bpr_16", "mb.view_bpr_32" };
        for ( int i = 0; i < 3; i++ ) {
            char opt[8];
            std::snprintf ( opt, sizeof ( opt ), "%d", options[i] );
            if ( ImGui::MenuItem ( opt, NULL, st->bytes_per_row == options[i] ) && st->bytes_per_row != options[i] ) {
                st->bytes_per_row = options[i];
                st->edit_nibble = 0;
                changed = true;
            }
            ui_test_mark ( marks[i] );
        }
        ImGui::EndMenu ( );
    }
    mb_tooltip ( _( "Bytes per row (8/16/32)" ) );

    if ( ImGui::MenuItem ( _L ( "ASCII Column##mb_view_ascii" ), NULL, &st->ascii_column_visible ) ) changed = true;
    ui_test_mark ( "mb.view_ascii" );
    mb_tooltip ( _( "Show or hide ASCII decoded column" ) );
    const bool logical = ( st->current_key.kind == REGION_KIND_LOGICAL );
    const char *only_logical = _( "Only in the Logical Z80 region." );
    if ( ImGui::MenuItem ( _L ( "PC Row##mb_view_pc" ), NULL, &st->show_pc_marker, logical ) ) changed = true;
    mb_tooltip ( logical ? _( "Highlight row containing Z80 PC" ) : only_logical );
    if ( ImGui::MenuItem ( _L ( "SP Row##mb_view_sp" ), NULL, &st->show_sp_marker, logical ) ) changed = true;
    mb_tooltip ( logical ? _( "Highlight row containing Z80 SP" ) : only_logical );
    if ( ImGui::MenuItem ( _L ( "Origin Labels##mb_view_origin" ), NULL, &st->show_origin_labels, logical ) ) changed = true;
    mb_tooltip ( logical ? _( "Show per-row physical origin label (banking-aware)" ) : only_logical );
    ImGui::Separator ( );

    if ( ImGui::MenuItem ( _L ( "Regions Panel##mb_view_regions" ), NULL, &st->regions_panel_open ) ) changed = true;
    ui_test_mark ( "mb.view_regions" );
    mb_tooltip ( _( "Toggle Regions sidebar (hierarchical region tree)" ) );
    if ( ImGui::MenuItem ( _L ( "Layers Panel##mb_view_layers" ), NULL, &st->layers_panel_open ) ) changed = true;
    ui_test_mark ( "mb.view_layers" );
    mb_tooltip ( _( "Toggle Layers side panel (color overlays, snapshot, freeze)" ) );
    ImGui::Separator ( );
    bool search = st->search_panel_open;
    if ( ImGui::MenuItem ( _L ( "Search##mb_view_search" ), ui_shortcut_text ( "Ctrl+F" ).c_str ( ), &search ) ) {
        st->search_panel_open = search;
        if ( search ) st->search_focus_pending = true;
    }
    ui_test_mark ( "mb.view_search" );
    ImGui::EndMenu ( );
    if ( changed ) membrowser_state_save_to_persisted ( st );
}


/**
 * @brief Nabídková lišta okna: File, Edit, View a vpravo stránky a přepínače panelů (render_menubar_right()).
 * @param v Instance.
 * @param f Snímkový kontext.
 * @pre Uvnitř okna otevřeného s ImGuiWindowFlags_MenuBar.
 */
static void render_menubar ( MembrowserView *v, MbFrame *f )
{
    if ( !ui_tool_menubar_begin ( ) ) return;
    render_menu_file ( v, f );
    render_menu_edit ( v, f );
    render_menu_view ( v );
    render_menubar_right ( v, f );
    ui_tool_menubar_end ( );
}


/* ---- V4 Search panel - inline pod toolbar ------------------------------ */


/**
 * @brief Přeložené jméno typu vzoru hledání pro kombo typu a historii vzorů.
 *
 * Indexované en_MEMBROWSER_SEARCH_TYPE. Starší typy Byte sequence a ASCII
 * zůstávají (uložená volba), slovo "legacy" z jmen zmizelo (V181).
 *
 * @param t Typ vzoru.
 * @return Přeložené jméno; "?" pro neznámý typ.
 */
static const char *search_type_label ( int t )
{
    switch ( t ) {
    case MEMBROWSER_SEARCH_BYTES:      return _( "Bytes (HEX + ASCII)" );
    case MEMBROWSER_SEARCH_BYTE_SEQ:   return _( "Byte sequence (hex)" );
    case MEMBROWSER_SEARCH_ASCII:      return _( "ASCII (current encoding)" );
    case MEMBROWSER_SEARCH_WORD_LE:    return _( "Word LE (16-bit)" );
    case MEMBROWSER_SEARCH_WORD_BE:    return _( "Word BE (16-bit)" );
    case MEMBROWSER_SEARCH_MASKED:     return _( "Masked (AA ?? BB)" );
    case MEMBROWSER_SEARCH_REGEX:      return _( "Regex (POSIX ERE)" );
    case MEMBROWSER_SEARCH_EXPRESSION: return _( "Expression (per byte)" );
    default:                           return "?";
    }
}


/**
 * @brief Labely pro scope dropdown.
 */
static const char *search_scope_label ( int s )
{
    switch ( s ) {
    case MEMBROWSER_SCOPE_CURRENT:     return _( "Current region" );
    case MEMBROWSER_SCOPE_ALL_REGIONS: return _( "All regions (current arch)" );
    default:                           return "?";
    }
}


/**
 * @brief Pomocná konverze 1 bajtu -> 2 hex znaky (pro preview).
 */
static void byte_to_hex2 ( uint8_t b, char *out )
{
    static const char digits[] = "0123456789ABCDEF";
    out[0] = digits[( b >> 4 ) & 0x0F];
    out[1] = digits[b & 0x0F];
}


/**
 * @brief Spustí new search - validuje + push do history + delegate na engine.
 */
static void start_new_search ( MembrowserView *v, int mode )
{
    st_MEMBROWSER_STATE *st = &v->state;
    /* Push do history (i pri prazdnem patternu engine sám vrátí error). */
    membrowser_search_history_push ( st, st->search_pattern, st->search_type );
    /* Engine setup + první step nedělá tady - step se volá per frame v
     * membrowser_view_render. Nové hledání ruší výběr v tabulce výsledků. */
    st->search_result_sel = -1;
    membrowser_search_start ( st, &v->regions, mode );
    membrowser_state_save_to_persisted ( st );
}



/* V4.1+: Pattern Builder helpery pro dual HEX+ASCII synced fields.
 *
 * regen_ascii_from_hex: parsuje search_pattern hex string, per byte vola
 * membrowser_encoding_byte_to_utf8(b, encoding) a appende UTF-8 glyph do
 * out bufferu. Pro chars bez UTF-8 mapping (= 0 z encoding) appende ".".
 *
 * rebuild_hex_from_ascii: walkuje UTF-8 codepointy v ascii str, per codepoint
 * vola membrowser_encoding_utf8_to_byte(utf8, encoding) -> uint8_t. Skládá
 * byte buffer + format do hex stringu " %02X". Chars které utf8_to_byte
 * vrátí false silent skipuje (analogicky původnímu ASCII compile chování). */
static void render_search_pattern_regen_ascii (
        const char *hex_str, int encoding_id, char *out, size_t out_size )
{
    if ( !out || out_size == 0 ) return;
    out[0] = '\0';

    uint8_t bytes[MB_SEARCH_MAX_PATTERN_BYTES];
    int n = membrowser_search_decode_hex_bytes ( hex_str, bytes,
                                                   MB_SEARCH_MAX_PATTERN_BYTES );
    if ( n <= 0 ) return;

    size_t pos = 0;
    for ( int i = 0; i < n; i++ ) {
        const char *g = membrowser_encoding_byte_to_utf8 ( bytes[i], encoding_id );
        if ( !g || !g[0] ) g = ".";
        size_t glen = std::strlen ( g );
        if ( pos + glen + 1 > out_size ) break;
        std::memcpy ( out + pos, g, glen );
        pos += glen;
    }
    out[pos] = '\0';
}


/* Vrátí počet bajtů UTF-8 sekvence začínající @p first_byte (1..4). */
static int utf8_seq_len ( unsigned char first_byte )
{
    if ( first_byte < 0x80 ) return 1;
    if ( ( first_byte & 0xE0 ) == 0xC0 ) return 2;
    if ( ( first_byte & 0xF0 ) == 0xE0 ) return 3;
    if ( ( first_byte & 0xF8 ) == 0xF0 ) return 4;
    return 1;  /* invalid lead byte - advance 1, encoding_lib selže. */
}


static void render_search_pattern_rebuild_hex (
        const char *ascii_str, int encoding_id, char *out, size_t out_size )
{
    if ( !out || out_size == 0 ) return;
    out[0] = '\0';
    if ( !ascii_str ) return;

    uint8_t bytes[MB_SEARCH_MAX_PATTERN_BYTES];
    int n = 0;

    const char *p = ascii_str;
    while ( *p && n < MB_SEARCH_MAX_PATTERN_BYTES ) {
        int seq = utf8_seq_len ( ( unsigned char ) *p );
        char tmp[5] = { 0 };
        int copy = seq;
        if ( copy > 4 ) copy = 4;
        std::memcpy ( tmp, p, ( size_t ) copy );
        tmp[copy] = '\0';

        uint8_t b = 0;
        if ( membrowser_encoding_utf8_to_byte ( tmp, encoding_id, &b ) ) {
            bytes[n++] = b;
        }
        /* Silent skip chars co encoding nedokáže zakódovat - user vidí
         * v HEX fieldu co se reálně zachytilo. */
        p += seq;
    }

    membrowser_search_encode_hex_bytes ( bytes, n, out, out_size );
}


/**
 * @brief Zpětné volání Char Inserteru pro Pattern Builder: připojí bajt do hex vzoru hledání instance.
 *
 * Char Inserter drží identitu instance (index v @p userdata), ne ukazatel na
 * její stav: instance #2 až #5 se zavřením okna smažou a ukazatel by mířil
 * do uvolněné paměti (V186). Instance se dohledá v s_views; neexistuje-li,
 * volání nic neudělá.
 *
 * @param b        Bajt z mřížky Char Inserteru.
 * @param userdata Index instance (0..MB_INSTANCE_COUNT-1) přetypovaný přes intptr_t.
 * @pre Jen UI vlákno.
 * @post Vzor hledání instance je o " XX" delší, pokud se do bufferu vejde.
 */
static void render_search_pattern_byte_emit_cb ( uint8_t b, void *userdata )
{
    const int idx = ( int ) ( intptr_t ) userdata;
    if ( idx < 0 || idx >= MB_INSTANCE_COUNT || !s_views[idx] ) return;
    st_MEMBROWSER_STATE *st = &s_views[idx]->state;
    size_t cur = std::strlen ( st->search_pattern );
    /* Need: " XX" (3 char) + NUL pokud cur > 0; "XX" + NUL pokud cur == 0.
     * Pokud nestačí, ignoruj (= max pattern reached). */
    size_t need = ( cur > 0 ) ? 4u : 3u;
    if ( cur + need > sizeof ( st->search_pattern ) ) return;
    const char *sep = ( cur > 0 ) ? " " : "";
    std::snprintf ( st->search_pattern + cur,
                     sizeof ( st->search_pattern ) - cur,
                     "%s%02X", sep, ( unsigned ) b );
}


/**
 * @brief Zpětné volání textových polí hledání (ImGuiInputTextFlags_CallbackHistory): nic nemění.
 *
 * Pole s tímto příznakem vlastní klávesy šipka nahoru a dolů, takže je
 * navigace klávesnicí ImGui nepřesune na jiný prvek (dřív šipka v poli HEX
 * pole opustila). Historii vzorů pole šipkami nemění.
 *
 * @param data Data zpětného volání ImGui.
 * @return 0.
 */
static int search_field_keep_arrows ( ImGuiInputTextCallbackData *data )
{
    ( void ) data;
    return 0;
}


/**
 * @brief Text lišty barvou tokenu (UI_FONT_SMALL), svisle na středu výšky prvků; stav hledání.
 * @param text  Text; NULL nebo prázdný = nic.
 * @param token Token barvy (UI_COL_*).
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
static void mb_toolbar_text_col ( const char *text, ImU32 token )
{
    if ( !text || !*text ) return;
    ui_toolbar_item ( );
    const float h = ui_px ( UI_CONTROL_H );
    const ImVec2 pos = ImGui::GetCursorScreenPos ( );
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    const ImVec2 ts = ImGui::CalcTextSize ( text, NULL, false );
    ImGui::GetWindowDrawList ( )->AddText ( ImVec2 ( pos.x, floorf ( pos.y + ( h - ts.y ) * 0.5f ) ), ui_col ( token ), text );
    ImGui::PopFont ( );
    ImGui::Dummy ( ImVec2 ( ceilf ( ts.x ), h ) );
}


/**
 * @brief Textové pole vzoru hledání v liště: neproporcionální písmo, šipky nahoru a dolů zůstanou v poli, Enter hledá.
 *
 * Pole se zaregistruje hex pohledu (znaky psané do pole se nezapíšou do paměti).
 *
 * @param id       ID pole.
 * @param buf      Buffer textu.
 * @param buf_size Velikost bufferu.
 * @param width    Šířka v logických px.
 * @param flags    Další příznaky ImGuiInputTextFlags (filtr znaků).
 * @param focus    Je-li true a ukazuje na true, pole dostane fokus klávesnice a hodnota se vynuluje (Ctrl+F); smí být NULL.
 * @param[out] edited true, když se text v tomto snímku změnil; smí být NULL.
 * @return true = Enter v poli.
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
static bool search_field ( const char *id, char *buf, size_t buf_size, float width, ImGuiInputTextFlags flags, bool *focus,
                           bool *edited )
{
    ui_toolbar_item ( );
    ImGui::SetNextItemWidth ( ui_px ( width ) );
    if ( focus && *focus ) {
        ImGui::SetKeyboardFocusHere ( );
        *focus = false;
    }
    bool enter;
    {
        UiMonoFontScope mono;
        enter = ImGui::InputText ( id, buf, buf_size,
                                   flags | ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory,
                                   search_field_keep_arrows );
    }
    if ( edited ) *edited = ImGui::IsItemEdited ( );
    membrowser_hexview_register_toolbar_input ( ImGui::GetItemID ( ) );
    return enter;
}


/**
 * @brief Tabulka výsledků hledání (Find All) pod panelem hledání: Address, Region, Preview (hex).
 *
 * Nejvýš čtyři řádky na výšku, zbytek roluje; kreslí jen viditelné řádky
 * (ImGuiListClipper, dřív všech až 256 každý snímek). Klik na řádek přepne
 * region a přesune kurzor na výsledek; řádek zůstane vybraný.
 *
 * @param v Instance.
 * @pre Uvnitř okna instance, pod lištou panelu hledání.
 */
static void render_results_table ( MembrowserView *v )
{
    st_MEMBROWSER_STATE *st = &v->state;
    const int count = st->search_results_count;
    if ( !st->search_results_visible || count <= 0 ) return;
    uint64_t max_addr = 0;
    for ( int i = 0; i < count; i++ ) {
        if ( st->search_results[i].addr > max_addr ) max_addr = st->search_results[i].addr;
    }
    const int digits = mb_addr_digits ( max_addr + 1 );
    const float row_h = ui_px ( UI_TOOL_ROW_H );
    /* nejvýš čtyři řádky na výšku: hex pohled pod tabulkou zůstane použitelný i při výchozí výšce okna */
    const int shown = ( count < 4 ) ? count : 4;
    if ( ImGui::BeginChild ( "##mb_search_results", ImVec2 ( 0.0f, row_h * ( float ) ( shown + 1 ) + ui_px ( UI_ROW_GAP ) ) ) ) {
        if ( ui_tool_table_begin ( "##mb_search_results_tbl", 3, ImGuiTableFlags_None ) ) {
            float addr_w;
            {
                UiMonoFontScope mono;
                char sample[16];
                std::snprintf ( sample, sizeof ( sample ), "0x%0*X", digits, 0u );
                addr_w = ceilf ( ImGui::CalcTextSize ( sample ).x ) + 2.0f * ui_px ( UI_TOOL_CELL_PAD_X );
            }
            ImGui::TableSetupColumn ( _L ( "Address##mb_res_addr" ), ImGuiTableColumnFlags_WidthFixed, addr_w );
            ImGui::TableSetupColumn ( _L ( "Region##mb_res_region" ), ImGuiTableColumnFlags_WidthFixed, ui_px ( 160.0f ) );
            ImGui::TableSetupColumn ( _L ( "Preview (hex)##mb_res_prev" ), ImGuiTableColumnFlags_WidthStretch );
            ui_tool_table_headers ( );
            s_test_result_rows = 0;
            ImGuiListClipper clip;
            clip.Begin ( count, row_h );
            while ( clip.Step ( ) ) {
                for ( int i = clip.DisplayStart; i < clip.DisplayEnd; i++ ) {
                    const st_MB_SEARCH_HIT *hit = &st->search_results[i];
                    s_test_result_rows++;
                    const bool sel = ( i == st->search_result_sel );
                    ui_tool_table_row ( sel );
                    ImGui::PushID ( i );
                    const ImVec2 pos = ImGui::GetCursorScreenPos ( );
                    ImGui::PushStyleColor ( ImGuiCol_Header, ImVec4 ( 0.0f, 0.0f, 0.0f, 0.0f ) );
                    if ( ImGui::Selectable ( "##hit", sel, UI_TOOL_ROW_SELECTABLE_FLAGS | ImGuiSelectableFlags_AllowOverlap,
                                             ImVec2 ( 0.0f, row_h ) ) ) {
                        /* jiný region výsledku (hledání ve všech regionech): přepnout, pak kurzor na výsledek */
                        if ( hit->region_kind != st->current_key.kind || hit->region_sub_id != st->current_key.sub_id ) {
                            membrowser_state_select_region ( st, membrowser_io_find_region ( &v->regions, hit->region_kind,
                                                                                             hit->region_sub_id ),
                                                             hit->region_kind, hit->region_sub_id );
                        }
                        st->cursor_addr = ( uint32_t ) hit->addr;
                        st->edit_nibble = 0;
                        st->last_match_addr = ( uint32_t ) hit->addr;
                        st->last_match_valid = true;
                        st->search_result_sel = i;
                        membrowser_state_save_to_persisted ( st );
                    }
                    ImGui::PopStyleColor ( );
                    if ( i == 0 ) ui_test_mark ( "mb.search_result0" );
                    else if ( i == 1 ) ui_test_mark ( "mb.search_result1" );
                    ImGui::SetCursorScreenPos ( pos );
                    ui_tool_cell_static_hex ( ( unsigned ) hit->addr, digits, UI_COL_TEXT );
                    ImGui::TableSetColumnIndex ( 1 );
                    const char *rn = "?";
                    for ( int j = 0; j < v->regions.count; j++ ) {
                        if ( v->regions.items[j].id == hit->region_id ) {
                            rn = v->regions.items[j].name;
                            break;
                        }
                    }
                    ui_tool_cell_static ( rn, UI_COL_TEXT_SECONDARY, false, false );
                    ImGui::TableSetColumnIndex ( 2 );
                    char prev[64];
                    int n = hit->preview_len;
                    if ( n > 16 ) n = 16;
                    int off = 0;
                    for ( int b = 0; b < n && off + 4 < ( int ) sizeof ( prev ); b++ ) {
                        byte_to_hex2 ( hit->preview[b], prev + off );
                        off += 2;
                        if ( b + 1 < n ) prev[off++] = ' ';
                    }
                    prev[off] = '\0';
                    ui_tool_cell_static ( prev, UI_COL_TEXT_SECONDARY, true, false );
                    ImGui::PopID ( );
                }
            }
            ui_tool_table_end ( );
        }
    }
    ImGui::EndChild ( );
}


/**
 * @brief Panel hledání pod lištou okna: řada vzoru a tlačítek, řada voleb a stavu, tabulka výsledků.
 *
 * Řada 1: typ vzoru, pole vzoru (u typu Bytes pole HEX a textu svázaná přes
 * kódování sloupce ASCII a tlačítko vložení znaku Char Inserterem),
 * historie vzorů, Find Next (Enter, F3), Previous (Shift+F3), Find All,
 * za běhu Cancel; vpravo zavření panelu (Esc). Řada 2: rozsah hledání,
 * Match Case, stav (průběh, chyba, zrušeno, poslední shoda); vpravo počet
 * výsledků a Clear Results. Pole textu má každá instance vlastní (dřív
 * jedno pro všechny instance, V181).
 *
 * @param v Instance.
 * @param f Snímkový kontext (počet číslic adresy shody).
 * @pre Uvnitř okna instance, pod lištou.
 */
static void render_search_panel ( MembrowserView *v, const MbFrame *f )
{
    st_MEMBROWSER_STATE *st = &v->state;
    if ( !st->search_panel_open ) {
        v->search_need_px = 0.0f;
        return;
    }
    bool do_next = false;

    ui_toolbar_begin ( "mb_search_bar" );
    const char *types[MEMBROWSER_SEARCH__COUNT];
    for ( int i = 0; i < ( int ) MEMBROWSER_SEARCH__COUNT; i++ ) types[i] = search_type_label ( i );
    ui_toolbar_item ( );
    ImGui::SetNextItemWidth ( ui_combo_fit_width ( types, MEMBROWSER_SEARCH__COUNT ) );
    if ( ui_combo_begin ( "##mb_search_type", search_type_label ( st->search_type ) ) ) {
        for ( int i = 0; i < ( int ) MEMBROWSER_SEARCH__COUNT; i++ ) {
            if ( ImGui::Selectable ( types[i], st->search_type == i ) ) {
                st->search_type = i;
                membrowser_state_save_to_persisted ( st );
            }
        }
        ui_combo_end ( );
    }
    ui_test_mark ( "mb.search_type" );
    ui_tooltip ( _( "What the pattern means: bytes in hex and text, a 16-bit word, bytes with wildcards (AA ?? BB), a regular expression or an "
                    "expression evaluated for every byte." ) );

    if ( st->search_type == MEMBROWSER_SEARCH_BYTES ) {
        /* pole HEX drží vzor (search_pattern); pole textu se z něj kreslí znovu, jen když do něj uživatel nepíše */
        do_next |= search_field ( "##mb_search_hex", st->search_pattern, sizeof ( st->search_pattern ), 160.0f,
                                  ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase, &st->search_focus_pending,
                                  NULL );
        ui_test_mark ( "mb.search_hex" );
        ui_tooltip ( _( "HEX bytes: AA BB CC (spaces optional)" ) );
        const bool ascii_active = ( v->search_ascii_id != 0 && ImGui::GetActiveID ( ) == v->search_ascii_id );
        if ( !ascii_active ) {
            render_search_pattern_regen_ascii ( st->search_pattern, st->current_encoding, v->search_ascii, sizeof ( v->search_ascii ) );
        }
        bool ascii_edited = false;
        do_next |= search_field ( "##mb_search_ascii", v->search_ascii, sizeof ( v->search_ascii ), 160.0f, 0, NULL, &ascii_edited );
        v->search_ascii_id = ImGui::GetItemID ( );
        ui_test_mark ( "mb.search_ascii" );
        ui_tooltip ( _( "Text in the encoding of the ASCII column. Typing updates the HEX field; special characters come from the "
                        "Char Inserter (+)." ) );
        if ( ascii_edited ) {
            render_search_pattern_rebuild_hex ( v->search_ascii, st->current_encoding, st->search_pattern, sizeof ( st->search_pattern ) );
        }
        ui_toolbar_item ( );
        if ( ui_tool_icon_button ( "##mb_search_insert_char", ICON_LC_PLUS, "+",
                                   _( "Insert special character via Char Inserter (palette of MZ/KOI8 glyphs)" ) ) ) {
            membrowser_char_inserter_open_for_callback ( render_search_pattern_byte_emit_cb, ( void * ) ( intptr_t ) v->instance_idx,
                                                         _( "Search pattern" ), v->instance_idx );
        }
        ui_test_mark ( "mb.search_insert_char" );
    } else {
        do_next |= search_field ( "##mb_search_pattern", st->search_pattern, sizeof ( st->search_pattern ), 240.0f, 0,
                                  &st->search_focus_pending, NULL );
        ui_test_mark ( "mb.search_pattern" );
    }

    /* historie vzorů (nejvýš MB_SEARCH_HISTORY_SIZE, jen v paměti) */
    ui_toolbar_item ( );
    ImGui::BeginDisabled ( st->search_history_count == 0 );
    if ( ui_tool_icon_button ( "##mb_search_hist_btn", ICON_LC_HISTORY, "H", _( "Recent patterns" ) ) ) {
        ImGui::OpenPopup ( "##mb_search_hist_popup" );
    }
    ImGui::EndDisabled ( );
    ui_test_mark ( "mb.search_history" );
    if ( ImGui::BeginPopup ( "##mb_search_hist_popup" ) ) {
        for ( int i = 0; i < st->search_history_count; i++ ) {
            char item_buf[MB_SEARCH_PATTERN_SIZE + 96];
            std::snprintf ( item_buf, sizeof ( item_buf ), "[%s] %s##mb_hist_%d", search_type_label ( st->search_history_types[i] ),
                            st->search_history[i], i );
            if ( ImGui::Selectable ( item_buf ) ) {
                std::snprintf ( st->search_pattern, sizeof ( st->search_pattern ), "%s", st->search_history[i] );
                st->search_type = st->search_history_types[i];
                membrowser_state_save_to_persisted ( st );
            }
        }
        ImGui::EndPopup ( );
    }

    mb_toolbar_gap ( );
    if ( ui_toolbar_button ( _L ( "Find Next##mb_search_next" ), ICON_LC_ARROW_DOWN, true,
                             _( "Find the next match after the cursor (Enter in the pattern, F3)." ) ) ) {
        do_next = true;
    }
    ui_test_mark ( "mb.search_next" );
    const bool do_prev = ui_toolbar_button ( _L ( "Previous##mb_search_prev" ), ICON_LC_ARROW_UP, true,
                                             _( "Find the previous match before the cursor (Shift+F3)." ) );
    ui_test_mark ( "mb.search_prev" );
    const bool do_all = ui_toolbar_button ( _L ( "Find All##mb_search_all" ), ICON_LC_LIST, true,
                                            _( "List all matches in the table below (at most 256)." ) );
    ui_test_mark ( "mb.search_all" );
    /* šířka řady po Find All a zavírací tlačítko vpravo pro minimální šířku okna (S19); Cancel běžícího hledání se
     * nepočítá, okno by se při každém hledání roztáhlo a zůstalo širší */
    {
        const ImGuiWindow *window = ImGui::GetCurrentWindow ( );
        if ( !window->SkipItems ) {
            v->search_need_px = ceilf ( ImGui::GetItemRectMax ( ).x - window->Pos.x + ui_px ( UI_TOOLBAR_GROUP_GAP ) + ui_px ( UI_CONTROL_H )
                                        + window->WindowPadding.x );
        }
    }
    if ( st->search_state == MEMBROWSER_SEARCH_STATE_RUNNING ) {
        if ( ui_toolbar_button ( _L ( "Cancel##mb_search_cancel" ), ICON_LC_CIRCLE_X, true, _( "Stop the running search (Esc)." ) ) ) {
            membrowser_search_cancel ( st );
        }
        ui_test_mark ( "mb.search_cancel" );
    }
    ui_toolbar_right ( );
    ui_toolbar_item ( );
    if ( ui_tool_icon_button ( "##mb_search_close", ICON_LC_X, "x", _( "Close the search panel (Esc)." ) ) ) {
        st->search_panel_open = false;
    }
    ui_test_mark ( "mb.search_close" );
    ui_toolbar_end ( );

    /* řada 2: rozsah, velikost písmen, stav; vpravo počet výsledků */
    ui_toolbar_begin ( "mb_search_opts" );
    ui_toolbar_text ( _( "Scope" ) );
    const char *scopes[MEMBROWSER_SCOPE__COUNT];
    for ( int i = 0; i < ( int ) MEMBROWSER_SCOPE__COUNT; i++ ) scopes[i] = search_scope_label ( i );
    ui_toolbar_item ( );
    ImGui::SetNextItemWidth ( ui_combo_fit_width ( scopes, MEMBROWSER_SCOPE__COUNT ) );
    int scope = st->search_scope;
    if ( ui_combo ( "##mb_search_scope", &scope, scopes, MEMBROWSER_SCOPE__COUNT ) ) {
        st->search_scope = scope;
        membrowser_state_save_to_persisted ( st );
    }
    ui_test_mark ( "mb.search_scope" );
    ui_toolbar_item ( );
    if ( ui_checkbox ( _L ( "Match Case##mb_search_case" ), &st->search_case_sensitive ) ) membrowser_state_save_to_persisted ( st );
    ui_test_mark ( "mb.search_case" );
    ui_tooltip ( _( "Upper and lower case letters differ (text and regular expression patterns)." ) );

    mb_toolbar_gap ( );
    char status[160];
    if ( st->search_state == MEMBROWSER_SEARCH_STATE_RUNNING ) {
        double frac = 0.0;
        if ( st->search_total_bytes > 0 ) frac = ( double ) st->search_total_scanned / ( double ) st->search_total_bytes;
        if ( frac > 1.0 ) frac = 1.0;
        std::snprintf ( status, sizeof ( status ), _( "Searching: %.0f %%" ), frac * 100.0 );
        mb_toolbar_text_col ( status, UI_COL_AMBER );
    } else if ( st->search_state == MEMBROWSER_SEARCH_STATE_ERROR ) {
        std::snprintf ( status, sizeof ( status ), _( "Error: %s" ), st->search_error );
        mb_toolbar_text_col ( status, UI_COL_RED_TEXT );
    } else if ( st->search_state == MEMBROWSER_SEARCH_STATE_CANCELED ) {
        mb_toolbar_text_col ( _( "Canceled" ), UI_COL_TEXT_SECONDARY );
    } else if ( st->last_match_valid ) {
        std::snprintf ( status, sizeof ( status ), _( "Match at 0x%0*X" ), f->addr_digits, ( unsigned ) st->last_match_addr );
        mb_toolbar_text_col ( status, UI_COL_TEXT_SECONDARY );
    }
    ui_test_mark ( "mb.search_status" );

    if ( st->search_results_visible && st->search_results_count > 0 ) {
        ui_toolbar_right ( );
        std::snprintf ( status, sizeof ( status ), _( "Hits: %d" ), st->search_results_count );
        ui_toolbar_text ( status );
        if ( ui_toolbar_button ( _L ( "Clear Results##mb_search_results_clear" ), ICON_LC_TRASH_2, true,
                                 _( "Remove the list of matches." ) ) ) {
            st->search_results_count = 0;
            st->search_results_visible = 0;
            st->search_result_sel = -1;
        }
        ui_test_mark ( "mb.search_clear" );
    }
    ui_toolbar_end ( );

    if ( do_next ) start_new_search ( v, MEMBROWSER_SEARCH_MODE_NEXT );
    else if ( do_prev ) start_new_search ( v, MEMBROWSER_SEARCH_MODE_PREV );
    else if ( do_all ) start_new_search ( v, MEMBROWSER_SEARCH_MODE_ALL );

    render_results_table ( v );
}


/* ---- Stavový řádek -------------------------------------------------------- */


/** @brief Největší počet úseků jednoho řádku stavového řádku. */
#define MB_SL_SEGS 12
/** @brief Mezera mezi úseky stavového řádku v logických px. */
#define MB_SL_SEG_GAP 12.0f
/** @brief Strana vzorku barvy poznámky ve stavovém řádku v logických px. */
#define MB_SL_SWATCH 8.0f

/**
 * @brief Úsek stavového řádku: text, barva, písmo a bublina.
 *
 * Invariant: text je ukončený nulou; prázdný úsek se nekreslí.
 */
struct MbSlSeg
{
    char text[MEMBROWSER_STATUS_TEXT_MAX]; /**< Text úseku. */
    ImU32 col_token;                       /**< Token barvy textu (UI_COL_*). */
    bool mono;                             /**< true = neproporcionální písmo (čísla, adresy). */
    const char *tip;                       /**< Přeložená bublina (platí po dobu kreslení); NULL = jen u zkráceného úseku celý text. */
    const char *mark;                      /**< Značka ui_test_mark() (řetězcový literál); NULL = bez značky. */
    uint32_t swatch;                       /**< Barva vzorku před textem (0xRRGGBBAA jako poznámka); 0 = bez vzorku. */
};

/**
 * @brief Jeden řádek stavového řádku: úseky vlevo (zkracují se) a vpravo (zarovnané k pravému okraji).
 *
 * Invariant: 0 <= n_left <= n <= MB_SL_SEGS; úseky 0 až n_left - 1 jsou vlevo.
 */
struct MbSlRow
{
    MbSlSeg seg[MB_SL_SEGS]; /**< Úseky v pořadí kreslení. */
    int n;                   /**< Počet úseků. */
    int n_left;              /**< Počet úseků vlevo. */
};


/** @brief [test] Naposledy kreslený stavový řádek (kterékoli instance) měl úsek zkrácený výpustkou nebo vynechaný. */
static bool s_test_sl_truncated = false;
/** @brief [test] Text úseku režimu naposledy sestaveného stavového řádku; prázdný = úsek nebyl. */
static char s_test_sl_mode[32] = "";

/** @brief Značky hlášky ve stavovém řádku podle instance (řetězcové literály pro ui_test_mark()). */
static const char *const SL_MSG_MARK[MB_INSTANCE_COUNT] = {
    "mb.status_msg0", "mb.status_msg1", "mb.status_msg2", "mb.status_msg3", "mb.status_msg4"
};


/**
 * @brief Přidá úsek do řádku stavového řádku.
 * @param row  Řádek.
 * @param col  Token barvy textu.
 * @param mono true = neproporcionální písmo.
 * @param tip  Bublina; NULL = žádná.
 * @param mark Značka ui_test_mark(); NULL = žádná.
 * @param fmt  Formát printf textu.
 * @return Přidaný úsek (pro doplnění vzorku), nebo NULL, když je řádek plný.
 */
static MbSlSeg *sl_add ( MbSlRow *row, ImU32 col, bool mono, const char *tip, const char *mark, const char *fmt, ... )
{
    if ( row->n >= MB_SL_SEGS ) return NULL;
    MbSlSeg *s = &row->seg[row->n++];
    va_list ap;
    va_start ( ap, fmt );
    std::vsnprintf ( s->text, sizeof ( s->text ), fmt, ap );
    va_end ( ap );
    s->col_token = col;
    s->mono = mono;
    s->tip = tip;
    s->mark = mark;
    s->swatch = 0;
    return s;
}


/**
 * @brief Sestaví obsah stavového řádku instance (jeden nebo dva řádky).
 *
 * Řádek 1 vlevo: velikost regionu, R/W nebo R/O, mapped, Z80 base, u Ramdisku
 * PEZIK port a banka, kurzor s hodnotou a znakem, při Edit režim HEX / ASCII;
 * vpravo bankování (MZ-800: PROHIBITED, SCRW640, HICOLOR, VBANK, režim
 * a DMD; MZ-700: PROHIBITED). Řádek 2 jen podle stavu: hláška instance
 * (výplň, undo, chyba zápisu, soubor), poznámka bajtu pod kurzorem, varování
 * KOI8-CS. Adresy mají tolik číslic jako hex pohled. Barvy z tokenů.
 *
 * @param v  Instance.
 * @param f  Snímkový kontext.
 * @param[out] r1 Řádek 1.
 * @param[out] r2 Řádek 2.
 * @return Počet řádků (1 nebo 2).
 * @pre Uvnitř kontextu ImGui (čas hlášky).
 */
static int sl_build ( MembrowserView *v, const MbFrame *f, MbSlRow *r1, MbSlRow *r2 )
{
    st_MEMBROWSER_STATE *st = &v->state;
    r1->n = r1->n_left = 0;
    r2->n = r2->n_left = 0;

    if ( f->region ) {
        const st_REGION_DESC *r = f->region;
        sl_add ( r1, UI_COL_TEXT_SECONDARY, true, NULL, NULL, _( "%u B" ), ( unsigned ) r->size );
        sl_add ( r1, UI_COL_TEXT_SECONDARY, true, NULL, NULL, "%s", r->writable ? _( "R/W" ) : _( "R/O" ) );
        sl_add ( r1, UI_COL_TEXT_SECONDARY, true, NULL, NULL, "%s", r->mapped_now ? _( "mapped" ) : _( "not mapped" ) );
        if ( r->logical_base != 0xFFFFFFFF ) {
            sl_add ( r1, UI_COL_TEXT_SECONDARY, true, NULL, NULL, _( "Z80 base 0x%04X" ), ( unsigned ) r->logical_base );
        }
        if ( st->current_key.kind == REGION_KIND_RAMDISK_PEZIK ) {
            sl_add ( r1, UI_COL_TEXT_SECONDARY, false, NULL, NULL, _( "PEZIK port %s, bank %d, byte order native" ),
                     ( st->current_key.sub_id / 8 == 0 ) ? "0x68" : "0xE8", st->current_key.sub_id % 8 );
        }
        uint8_t b = 0;
        static char enc_tip[160];
        std::snprintf ( enc_tip, sizeof ( enc_tip ), "%s: %s", _( "ASCII column encoding" ),
                        membrowser_encoding_label ( st->current_encoding ) );
        if ( f->be.read_bytes && f->be.read_bytes ( f->be.ctx, ( uint64_t ) st->cursor_addr, &b, 1 ) == 1 ) {
            sl_add ( r1, UI_COL_TEXT, true, enc_tip, "mb.status_cursor", _( "Cursor 0x%0*X = 0x%02X '%s'" ), f->addr_digits,
                     ( unsigned ) st->cursor_addr, ( unsigned ) b, membrowser_encoding_byte_to_utf8 ( b, st->current_encoding ) );
        } else {
            sl_add ( r1, UI_COL_TEXT, true, NULL, "mb.status_cursor", _( "Cursor 0x%0*X (no data)" ), f->addr_digits,
                     ( unsigned ) st->cursor_addr );
        }
        if ( st->edit_enabled ) {
            sl_add ( r1, UI_COL_RED_TEXT, false, _( "Edit Mode is on: hex digits or characters write into the region." ),
                     "mb.status_edit", _( "Mode: %s (Tab to switch)" ),
                     ( st->edit_mode == MEMBROWSER_EDIT_ASCII ) ? _( "ASCII" ) : _( "HEX" ) );
        }
    } else {
        sl_add ( r1, UI_COL_RED_TEXT, false, NULL, NULL, "%s", _( "Region disconnected - falling back to Logical" ) );
    }
    r1->n_left = r1->n;

#if MZARCH == 800
    if ( MEMORY_MZ800_MAP_TEST_PROHIBITED ) {
        sl_add ( r1, UI_COL_RED_TEXT, false, _( "Prohibited mode active (OUT E5) - 0xE000-0xFFFF reads return shadow 0x1A" ), NULL, "%s",
                 _( "[PROHIBITED]" ) );
    }
    if ( GDG_MZ800_DMD_TEST_SCRW640 ) {
        sl_add ( r1, UI_COL_AMBER, false, _( "640px wide screen mode active (DMD bit 2) - VRAM II mapped to 0xA000-0xBFFF" ), NULL, "%s",
                 _( "[SCRW640]" ) );
    }
    if ( GDG_MZ800_DMD_TEST_HICOLOR ) {
        sl_add ( r1, UI_COL_AMBER, false, _( "16-color mode active (DMD bit 1) - 4-plane VRAM addressing" ), NULL, "%s", _( "[HICOLOR]" ) );
    }
    if ( GDG_MZ800_DMD_TEST_VBANK ) {
        sl_add ( r1, UI_COL_GREEN_TEXT, false, _( "Display bank toggled (DMD bit 5)" ), NULL, "%s", _( "[VBANK]" ) );
    }
    const char *dmd_tip = _( "Display Mode Descriptor - GDG register, bit 3 = MZ-700 compat mode" );
    /* jméno režimu bez slova "mode" (S19): je to jméno stroje, nepřekládá se; význam říká bublina */
    const MbSlSeg *mode = sl_add ( r1, UI_COL_TEXT_SECONDARY, false, dmd_tip, "mb.status_mode", "%s",
                                   GDG_MZ800_DMD_TEST_MZ700 ? "MZ-700" : "MZ-800" );
    if ( mode ) std::snprintf ( s_test_sl_mode, sizeof ( s_test_sl_mode ), "%.*s", (int) sizeof ( s_test_sl_mode ) - 1, mode->text );
    sl_add ( r1, UI_COL_TEXT_SECONDARY, true, dmd_tip, "mb.status_dmd", _( "DMD 0x%02X" ), ( unsigned ) ( g_gdg.regDMD & 0x0F ) );
#elif MZARCH == 700
    if ( MEMORY_MZ700_MAP_TEST_PROHIBITED ) {
        sl_add ( r1, UI_COL_RED_TEXT, false, _( "Prohibited mode active (OUT E5) - 0xE000-0xFFFF reads return shadow 0xFF" ), NULL, "%s",
                 _( "[PROHIBITED]" ) );
    }
#endif

    /* řádek 2: hláška instance, poznámka bajtu pod kurzorem, varování KOI8-CS */
    en_UI_STATUS tone = UI_STATUS_IDLE;
    const char *msg = membrowser_status_get ( st->instance_idx, NULL, &tone );
    if ( msg ) {
        ImU32 col = UI_COL_TEXT_SECONDARY;
        if ( tone == UI_STATUS_OK ) col = UI_COL_GREEN_TEXT;
        else if ( tone == UI_STATUS_WARN ) col = UI_COL_AMBER;
        else if ( tone == UI_STATUS_ERROR || tone == UI_STATUS_REC ) col = UI_COL_RED_TEXT;
        sl_add ( r2, col, false, NULL, SL_MSG_MARK[st->instance_idx], "%s", msg );
    }
    const st_MB_ANNOTATION *annot = membrowser_annotations_find ( st->current_key.kind, st->current_key.sub_id, st->cursor_addr );
    if ( annot ) {
        MbSlSeg *s = sl_add ( r2, UI_COL_TEXT, false, NULL, "mb.status_annot", _( "Annotation: %s" ), annot->text );
        if ( s ) s->swatch = annot->color_rgba ? annot->color_rgba : 0x000000FFu;
    }
    if ( membrowser_encoding_koi8cs_table_missing ( ) ) {
        sl_add ( r2, UI_COL_AMBER, false, NULL, NULL, _( "KOI8-CS table not loaded - showing identity mapping%s" ),
                 ( st->current_encoding == MB_CHARSET_KOI8CS ) ? _( " (current encoding affected)" ) : "" );
    }
    r2->n_left = r2->n;
    return ( r2->n > 0 ) ? 2 : 1;
}


/**
 * @brief Výška stavového řádku s daným počtem řádků včetně mezery nad ním (jako ui_statusline_height()).
 * @param rows Počet řádků (1 nebo 2).
 * @return Výška v pixelech.
 */
static float sl_height ( int rows )
{
    return ( float ) rows * ui_px ( UI_STATUSLINE_H ) + ui_px ( UI_ROW_GAP * 0.5f );
}


/**
 * @brief Šířka úseku stavového řádku (vzorek a text) v jeho písmu.
 * @param s Úsek.
 * @return Šířka v pixelech.
 * @pre Uvnitř snímku ImGui.
 */
static float sl_seg_width ( const MbSlSeg *s )
{
    ImGui::PushFont ( s->mono ? ui_font_mono ( ) : NULL, UI_FONT_SMALL );
    float w = ceilf ( ImGui::CalcTextSize ( s->text, NULL, false ).x );
    ImGui::PopFont ( );
    if ( s->swatch ) w += ui_px ( MB_SL_SWATCH ) + ui_px ( UI_STATUSLINE_LED_GAP );
    return w;
}


/**
 * @brief Nakreslí úsek stavového řádku na pozici; zkrátí ho výpustkou na šířku @p max_w.
 *
 * Úsek je položka ImGui (ImGui::Dummy()), takže nese značku a bublinu;
 * u zkráceného úseku bez vlastní bubliny je v bublině celý text.
 *
 * @param s     Úsek.
 * @param x     Levý okraj v px obrazovky.
 * @param y     Horní okraj řádku pod linkou.
 * @param h     Výška řádku pod linkou.
 * @param max_w Největší šířka.
 * @pre Uvnitř okna.
 */
static void sl_seg_draw ( const MbSlSeg *s, float x, float y, float h, float max_w )
{
    const float full_w = sl_seg_width ( s );
    const float w = ( full_w < max_w ) ? full_w : max_w;
    if ( w <= 0.0f ) return;
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    float tx = x;
    if ( s->swatch ) {
        const float d = ui_px ( MB_SL_SWATCH );
        const ImVec2 p ( x, floorf ( y + ( h - d ) * 0.5f ) );
        const uint32_t c = s->swatch;
        dl->AddRectFilled ( p, ImVec2 ( p.x + d, p.y + d ),
                            IM_COL32 ( ( c >> 24 ) & 0xFF, ( c >> 16 ) & 0xFF, ( c >> 8 ) & 0xFF, c & 0xFF ) );
        tx += d + ui_px ( UI_STATUSLINE_LED_GAP );
    }
    ImGui::PushFont ( s->mono ? ui_font_mono ( ) : NULL, UI_FONT_SMALL );
    const ImVec2 ts = ImGui::CalcTextSize ( s->text, NULL, false );
    const float ty = floorf ( y + ( h - ImGui::GetFontSize ( ) ) * 0.5f );
    ImGui::PushStyleColor ( ImGuiCol_Text, ui_col ( s->col_token ) );
    ImGui::RenderTextEllipsis ( dl, ImVec2 ( tx, ty ), ImVec2 ( x + w, ty + ImGui::GetFontSize ( ) ), x + w, s->text, NULL, &ts );
    ImGui::PopStyleColor ( );
    ImGui::PopFont ( );
    ImGui::SetCursorScreenPos ( ImVec2 ( x, y ) );
    ImGui::Dummy ( ImVec2 ( w, h ) );
    if ( s->mark ) ui_test_mark ( s->mark );
    if ( s->tip ) mb_tooltip ( s->tip );
    else if ( full_w > max_w ) mb_tooltip ( s->text );
}


/**
 * @brief Nakreslí jeden řádek stavového řádku: úseky vlevo, které se nevejdou před pravé, se zkrátí.
 * @param row Řádek.
 * @param x0  Levý okraj obsahu.
 * @param y   Horní okraj řádku pod linkou.
 * @param w   Šířka obsahu.
 * @param h   Výška řádku pod linkou.
 * @pre Uvnitř okna.
 */
static void sl_row_draw ( const MbSlRow *row, float x0, float y, float w, float h )
{
    const float gap = ui_px ( MB_SL_SEG_GAP );
    float right_w = 0.0f;
    for ( int i = row->n_left; i < row->n; i++ ) right_w += sl_seg_width ( &row->seg[i] ) + ( i > row->n_left ? gap : 0.0f );
    float rx = x0 + w - right_w;
    const float left_end = ( row->n > row->n_left ) ? rx - ui_px ( UI_STATUSLINE_GAP ) : x0 + w;
    float x = x0;
    for ( int i = 0; i < row->n_left; i++ ) {
        if ( x >= left_end ) {
            /* úsek se nevešel vůbec */
            s_test_sl_truncated = true;
            break;
        }
        const float sw = sl_seg_width ( &row->seg[i] );
        if ( sw > left_end - x ) s_test_sl_truncated = true;
        sl_seg_draw ( &row->seg[i], x, y, h, left_end - x );
        x += sw + gap;
    }
    if ( rx < x0 ) rx = x0;
    for ( int i = row->n_left; i < row->n; i++ ) {
        const float sw = sl_seg_width ( &row->seg[i] );
        if ( sw > x0 + w - rx ) s_test_sl_truncated = true;
        sl_seg_draw ( &row->seg[i], rx, y, h, x0 + w - rx );
        rx += sw + gap;
    }
}


/**
 * @brief Stavový řádek instance u spodního okraje okna: linka a jeden nebo dva řádky úseků (sl_build()).
 *
 * @param v    Instance.
 * @param f    Snímkový kontext.
 * @param rows Počet řádků, pro které tělo okna nechalo místo (sl_height()); víc se nekreslí.
 * @pre Uvnitř okna, pod tělem.
 */
static void render_statusline ( MembrowserView *v, const MbFrame *f, int rows )
{
    MbSlRow r1, r2;
    const int need = sl_build ( v, f, &r1, &r2 );
    if ( need < rows ) rows = need;
    ImGuiWindow *window = ImGui::GetCurrentWindow ( );
    if ( window->SkipItems ) return;
    const float h = ui_px ( UI_STATUSLINE_H );
    const float w = floorf ( ImGui::GetContentRegionAvail ( ).x );
    const float bottom = window->DC.CursorPos.y + ImGui::GetContentRegionAvail ( ).y;
    ImVec2 pos ( window->DC.CursorPos.x, floorf ( bottom - h * ( float ) rows ) );
    if ( pos.y < window->DC.CursorPos.y ) pos.y = window->DC.CursorPos.y;
    window->DrawList->AddRectFilled ( pos, ImVec2 ( pos.x + w, pos.y + ui_border_px ( ) ), ui_col ( UI_COL_BORDER ) );
    const float row_h = h - ui_border_px ( );
    s_test_sl_truncated = false;
    sl_row_draw ( &r1, pos.x, pos.y + ui_border_px ( ), w, row_h );
    if ( rows > 1 ) sl_row_draw ( &r2, pos.x, pos.y + h + ui_border_px ( ), w, row_h );
    ImGui::SetCursorScreenPos ( ImVec2 ( pos.x, pos.y + h * ( float ) rows ) );
    ImGui::Dummy ( ImVec2 ( 0.0f, 0.0f ) );
}


/* ---- Tělo okna: strom regionů | hex pohled | vrstvy ---------------------- */


/** @brief Šířka táhla mezi panely těla v logických px. */
#define MB_SPLITTER_W 4.0f
/** @brief Nejmenší šířka hex pohledu v logických px (panely se zúží, hex pohled ne). */
#define MB_HEX_MIN_W 240.0f


/**
 * @brief Táhlo šířky mezi panely těla: svislý pruh, tažení myší vrací posun.
 *
 * Pod ukazatelem a při tažení má barvu akcentu a kurzor myši ResizeEW.
 * Bez ukazatele kreslí uprostřed linku UI_COL_BORDER (@p line), nebo nic
 * (panel regionů má dělicí linku sám).
 *
 * @param id     ID táhla.
 * @param height Výška v pixelech.
 * @param line   true = linka uprostřed táhla i v klidu.
 * @return Vodorovný posun myši v px v tomto snímku (jen při tažení), jinak 0.
 * @pre Uvnitř okna; táhlo leží na řádku mezi panely (ImGui::SameLine()).
 */
static float render_vsplitter ( const char *id, float height, bool line )
{
    const float w = ui_px ( MB_SPLITTER_W );
    const ImVec2 p0 = ImGui::GetCursorScreenPos ( );
    ImGui::InvisibleButton ( id, ImVec2 ( w, height ) );
    const bool hov = ImGui::IsItemHovered ( );
    const bool act = ImGui::IsItemActive ( );
    if ( hov || act ) ImGui::SetMouseCursor ( ImGuiMouseCursor_ResizeEW );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    if ( hov || act ) {
        dl->AddRectFilled ( p0, ImVec2 ( p0.x + w, p0.y + height ), ui_col ( UI_COL_ACCENT ) );
    } else if ( line ) {
        const float x = floorf ( p0.x + w * 0.5f );
        dl->AddRectFilled ( ImVec2 ( x, p0.y ), ImVec2 ( x + ui_border_px ( ), p0.y + height ), ui_col ( UI_COL_BORDER ) );
    }
    return act ? ImGui::GetIO ( ).MouseDelta.x : 0.0f;
}


/**
 * @brief Tělo okna: vlevo strom regionů, uprostřed hex pohled, vpravo panel vrstev; mezi nimi táhla šířky.
 *
 * Panely jsou volitelné (st->regions_panel_open, st->layers_panel_open).
 * Šířky panelů jsou v logických px (platí i po změně měřítka UI, dřív
 * skutečné px, V183); 0 = výchozí šířka podle textů. Hex pohled dostane
 * zbytek, nejméně MB_HEX_MIN_W; nevejdou-li se panely, zúží se poměrně
 * (nejvýš na své minimum). Šířku, kterou panely žádají, ukládá do
 * self->panels_need_px; okno podle ní zvětší své minimum, takže zúžení
 * nastane jen přechodně nebo když okno narazí na pracovní plochu.
 *
 * @param self   Instance.
 * @param be     Backend regionu.
 * @param pcsp   Značky PC a SP.
 * @param extras Kontext regionu pro hex pohled.
 * @param avail  Výška těla v px.
 * @pre Uvnitř okna instance, nad stavovým řádkem.
 */
static void render_main_layout ( MembrowserView *self,
                                  st_HEX_VIEW_BACKEND *be,
                                  const st_MEMBROWSER_PCSP_INFO *pcsp,
                                  const st_MEMBROWSER_HEXVIEW_EXTRAS *extras,
                                  float avail )
{
    st_MEMBROWSER_STATE *st = &self->state;
    const float scale = ( ui_scale_get ( ) > 0.0f ) ? ui_scale_get ( ) : 1.0f;
    const bool show_regions = st->regions_panel_open;
    const bool show_layers = st->layers_panel_open;

    if ( show_regions && st->regions_panel_width <= 0 ) {
        st->regions_panel_width = membrowser_regions_compute_optimal_panel_width ( );
        membrowser_state_save_to_persisted ( st );
    }
    if ( show_layers && st->layers_panel_width <= 0 ) {
        st->layers_panel_width = membrowser_layers_compute_optimal_panel_width ( );
        membrowser_state_save_to_persisted ( st );
    }

    ImGui::PushStyleVar ( ImGuiStyleVar_WindowPadding, ImVec2 ( 0.0f, 0.0f ) );
    const bool body = ImGui::BeginChild ( "##mb_body", ImVec2 ( 0.0f, avail ), ImGuiChildFlags_None,
                                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );
    ImGui::PopStyleVar ( );
    if ( !body ) {
        ImGui::EndChild ( );
        return;
    }
    const float avail_w = ImGui::GetContentRegionAvail ( ).x;
    const float height = ImGui::GetContentRegionAvail ( ).y;
    const float split_w = ui_px ( MB_SPLITTER_W );

    auto clampf = [] ( float v, float lo, float hi ) { return v < lo ? lo : ( v > hi ? hi : v ); };
    float regions_w = show_regions ? clampf ( ui_px ( ( float ) st->regions_panel_width ), ui_px ( MB_REGIONS_PANEL_MIN_W ),
                                              ui_px ( MB_REGIONS_PANEL_MAX_W ) ) : 0.0f;
    float layers_w = show_layers ? clampf ( ui_px ( ( float ) st->layers_panel_width ), ui_px ( MB_LAYERS_PANEL_MIN_W ),
                                            ui_px ( MB_LAYERS_PANEL_MAX_W ) ) : 0.0f;
    const float split_total = ( show_regions ? split_w : 0.0f ) + ( show_layers ? split_w : 0.0f );
    /* co panely chtějí, než se případně zúží: okno podle toho zvětší své minimum (view_update_min_width()) */
    self->panels_need_px = regions_w + layers_w + split_total;
    float budget = avail_w - ui_px ( MB_HEX_MIN_W ) - split_total;
    if ( budget < 0.0f ) budget = 0.0f;
    if ( regions_w + layers_w > budget && regions_w + layers_w > 0.0f ) {
        const float k = budget / ( regions_w + layers_w );
        if ( show_regions ) regions_w = ImMax ( floorf ( regions_w * k ), ui_px ( MB_REGIONS_PANEL_MIN_W ) );
        if ( show_layers ) layers_w = ImMax ( floorf ( layers_w * k ), ui_px ( MB_LAYERS_PANEL_MIN_W ) );
    }
    float hex_w = avail_w - regions_w - layers_w - split_total;
    if ( hex_w < ui_px ( MB_HEX_MIN_W ) ) hex_w = ui_px ( MB_HEX_MIN_W );

    if ( show_regions ) {
        if ( ui_group_panel_begin ( "##mb_regions_panel", regions_w / scale ) ) {
            ui_group_panel_caption ( _( "Regions" ) );
            ImGui::PushFont ( NULL, UI_GROUP_NAME_FONT );
            ImGui::PushStyleVar ( ImGuiStyleVar_ItemSpacing, ImVec2 ( ui_px ( UI_ROW_GAP * 0.5f ), ui_px ( UI_ROW_GAP * 0.5f ) ) );
            ImGui::Indent ( ui_px ( UI_GROUP_PAD_X ) );
            membrowser_regions_render_tree ( st, &self->regions );
            ImGui::Unindent ( ui_px ( UI_GROUP_PAD_X ) );
            ImGui::PopStyleVar ( );
            ImGui::PopFont ( );
        }
        ui_group_panel_end ( );
        ImGui::SameLine ( 0.0f, 0.0f );
        const float dx = render_vsplitter ( "##mb_split_regions", height, false );
        if ( dx != 0.0f ) {
            int nw = ( int ) ( ( regions_w + dx ) / scale );
            nw = ( int ) clampf ( ( float ) nw, MB_REGIONS_PANEL_MIN_W, MB_REGIONS_PANEL_MAX_W );
            if ( nw != st->regions_panel_width ) {
                st->regions_panel_width = nw;
                membrowser_state_save_to_persisted ( st );
            }
        }
        ImGui::SameLine ( 0.0f, 0.0f );
    }

    if ( ImGui::BeginChild ( "##mb_hex_main", ImVec2 ( hex_w, 0.0f ), ImGuiChildFlags_None ) ) {
        membrowser_hexview_render_ex ( st, be, ImGui::GetContentRegionAvail ( ).y, pcsp, extras );
    }
    ImGui::EndChild ( );

    if ( show_layers ) {
        ImGui::SameLine ( 0.0f, 0.0f );
        const float dx = render_vsplitter ( "##mb_split_layers", height, true );
        if ( dx != 0.0f ) {
            /* táhlo vlevo od panelu: tažení doprava panel zužuje */
            int nw = ( int ) ( ( layers_w - dx ) / scale );
            nw = ( int ) clampf ( ( float ) nw, MB_LAYERS_PANEL_MIN_W, MB_LAYERS_PANEL_MAX_W );
            if ( nw != st->layers_panel_width ) {
                st->layers_panel_width = nw;
                membrowser_state_save_to_persisted ( st );
            }
        }
        ImGui::SameLine ( 0.0f, 0.0f );
        ImGui::PushStyleVar ( ImGuiStyleVar_WindowPadding, ImVec2 ( ui_px ( UI_GROUP_PAD_X ), ui_px ( UI_ROW_GAP ) ) );
        const bool open = ImGui::BeginChild ( "##mb_layers_panel", ImVec2 ( layers_w, 0.0f ), ImGuiChildFlags_AlwaysUseWindowPadding );
        ImGui::PopStyleVar ( );
        if ( open ) membrowser_layers_render_panel ( st, st->current_region_id );
        ImGui::EndChild ( );
    }
    ImGui::EndChild ( );
}


/**
 * @brief Klávesová navigace kurzoru a zkratky hledání okna (volat z okna, jen pokud má focus).
 *
 * Navigace funguje nezávisle na edit režimu - šipky, PgUp, PgDn, Home a End
 * posouvají cursor, ale jen když nemá fokus textové pole (HEX:, DEC:, vzor
 * hledání): tam patří klávesy poli (V173). Ctrl+F otevře panel hledání
 * a dá fokus do pole vzoru. Navigační klávesy a v editaci Tab si okno
 * přivlastní (SetKeyOwner()): navigace ImGui by jimi jinak zároveň přešla na
 * prvek lišty a Enter by ho pak stiskl. V nabídkové liště (po stisku Alt)
 * patří klávesy jí a kurzor stojí. Edit klávesy (0-9, A-F, ASCII chars) jsou
 * dispatchované v hexview_handle_edit_input. Tab přepíná HEX/ASCII mode
 * (v edit dispatch); Esc obsluhuje jen handle_escape(). F3 a Shift+F3
 * hledají dál a zpět (jen s otevřeným panelem hledání). Tady NEřešíme
 * edit data klávesy. Nabídka, roleta komba nebo modál otevřené z okna mají
 * klávesy samy (V174): test fokusu je bez hierarchie popupů.
 *
 * @param v           Instance; nesmí být NULL.
 * @pre Uvnitř okna instance (mezi ui_window_begin a ui_window_end).
 * @post Kurzor, panel hledání a stav hledání odpovídají stisknutým klávesám.
 */
static void handle_navigation_keys ( MembrowserView *v )
{
    st_MEMBROWSER_STATE *st = &v->state;
    if ( !ImGui::IsWindowFocused ( ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy ) ) return;

    /* Textové pole s fokusem (aktivní InputText) bere šipky a Home/End
     * samo; kurzor hex pohledu se jimi nesmí posunout. */
    const bool text_field_active = ImGui::GetInputTextState ( ImGui::GetActiveID ( ) ) != nullptr;

    /* Najdi total size aktuálního regionu. */
    uint64_t total = 0;
    for ( int i = 0; i < v->regions.count; i++ ) {
        if ( v->regions.items[i].id == st->current_region_id ) {
            total = v->regions.items[i].size;
            break;
        }
    }
    if ( total == 0 ) return;

    int bpr = st->bytes_per_row;
    uint32_t cur = st->cursor_addr;

    /* Navigace kurzoru jen bez aktivního textového pole; zkratky hledání
     * níže platí i z pole. V nabídkové vrstvě navigace (po stisku samotného
     * Alt) patří šipky nabídkové liště. */
    if ( !text_field_active && GImGui->NavLayer == ImGuiNavLayer_Main ) {
        static const ImGuiKey k_nav[] = { ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow,
                                          ImGuiKey_PageUp, ImGuiKey_PageDown, ImGuiKey_Home, ImGuiKey_End };
        const ImGuiID keys_owner = ImGui::GetID ( "mb_nav_keys" );
        for ( ImGuiKey k : k_nav ) ImGui::SetKeyOwner ( k, keys_owner );
        if ( st->edit_enabled ) ImGui::SetKeyOwner ( ImGuiKey_Tab, keys_owner );
        if ( ImGui::IsKeyPressed ( ImGuiKey_LeftArrow ) && cur > 0 ) cur--;
        if ( ImGui::IsKeyPressed ( ImGuiKey_RightArrow ) && cur + 1 < total ) cur++;
        if ( ImGui::IsKeyPressed ( ImGuiKey_UpArrow ) ) {
            if ( cur >= ( uint32_t ) bpr ) cur -= bpr;
        }
        if ( ImGui::IsKeyPressed ( ImGuiKey_DownArrow ) ) {
            if ( cur + ( uint32_t ) bpr < total ) cur += bpr;
        }
        if ( ImGui::IsKeyPressed ( ImGuiKey_PageUp ) ) {
            uint32_t step = ( uint32_t ) bpr * 16;
            cur = ( cur > step ) ? cur - step : 0;
        }
        if ( ImGui::IsKeyPressed ( ImGuiKey_PageDown ) ) {
            uint32_t step = ( uint32_t ) bpr * 16;
            if ( ( uint64_t ) cur + step < total ) cur += step;
            else cur = ( uint32_t ) ( total - 1 );
        }
        if ( ImGui::IsKeyPressed ( ImGuiKey_Home ) ) cur = 0;
        if ( ImGui::IsKeyPressed ( ImGuiKey_End ) ) cur = ( uint32_t ) ( total - 1 );
    }

    if ( cur != st->cursor_addr ) {
        st->cursor_addr = cur;
        /* V0-leftovers F2: reset hex edit_nibble při navigaci, jinak
         * by uživatel po šipce psal do low nibble nového bytu. */
        st->edit_nibble = 0;
        membrowser_state_save_to_persisted ( st );
    }

    /* Ctrl+F = open search panel a fokus do pole vzoru (příští snímek). */
    if ( ImGui::IsKeyPressed ( ImGuiKey_F ) && ImGui::GetIO ( ).KeyCtrl ) {
        st->search_panel_open = true;
        st->search_focus_pending = true;
    }

    /* V4: F3 = Find Next, Shift+F3 = Find Prev. Dispatch jen pokud panel
     * je open (jinak je shortcut bez kontextu zavádějící). Engine sám
     * zvalidi prázdný pattern. */
    if ( st->search_panel_open && ImGui::IsKeyPressed ( ImGuiKey_F3 ) ) {
        int mode = ImGui::GetIO ( ).KeyShift
                       ? MEMBROWSER_SEARCH_MODE_PREV
                       : MEMBROWSER_SEARCH_MODE_NEXT;
        /* Push do history + start search. */
        membrowser_search_history_push ( st, st->search_pattern,
                                          st->search_type );
        membrowser_search_start ( st, &v->regions, mode );
        membrowser_state_save_to_persisted ( st );
    }
}


/**
 * @brief Jediná obsluha Esc okna: jeden stisk udělá jeden krok.
 *
 * Pořadí: běžící hledání se zruší; jinak se zavře panel hledání; jinak se
 * vypne Edit; jinak se zavře okno. Dřív Esc obsluhovala dvě místa ve
 * stejném snímku (jedno Esc zavřelo hledání a zároveň vypnulo Edit) a okno
 * Esc nezavřelo nikdy (V174, V202). Stisk posuzuje ui_window_escape_pressed():
 * Esc, který zavřel nabídku, roletu nebo modál, nebo Esc v textovém poli
 * (vrací text pole) oknu nepatří.
 *
 * @param v      Instance.
 * @param p_open Příznak otevření okna (zavření okna); smí být NULL.
 * @return true = Esc vypnul Edit (volající ho předá hex pohledu); false = jinak.
 * @pre Uvnitř okna instance; Esc v tomto snímku patří oknu.
 */
static bool handle_escape ( MembrowserView *v, bool *p_open )
{
    st_MEMBROWSER_STATE *st = &v->state;
    if ( st->search_panel_open && st->search_state == MEMBROWSER_SEARCH_STATE_RUNNING ) {
        membrowser_search_cancel ( st );
        return false;
    }
    if ( st->search_panel_open ) {
        st->search_panel_open = false;
        return false;
    }
    if ( st->edit_enabled ) return true;
    if ( p_open ) *p_open = false;
    return false;
}


/* ---- Public API ------------------------------------------------------- */


/* Pomocný resolver: window_id string -> instance_idx (0..MB_INSTANCE_COUNT-1).
 * Vrací 0 (= MAIN) pro neznámé ID jako safety fallback. */
static int resolve_instance_idx_from_window_id ( const char *window_id )
{
    if ( !window_id ) return MB_INSTANCE_MAIN;
    for ( int i = 0; i < MB_INSTANCE_COUNT; i++ ) {
        if ( std::strcmp ( window_id, SLOT_WINDOW_ID[i] ) == 0 ) return i;
    }
    return MB_INSTANCE_MAIN;
}


extern "C" MembrowserView *membrowser_view_create ( const char *window_id )
{
    if ( !window_id ) window_id = "main";

    int idx = resolve_instance_idx_from_window_id ( window_id );

    MembrowserView *v = new ( std::nothrow ) MembrowserView ( );
    if ( !v ) return nullptr;

    v->instance_idx = idx;
    v->window_id = SLOT_WINDOW_ID[idx];  /* Lifetime-stable string. */

    /* Stabilní ID okna; titulek se skládá až při kreslení (překlad),
     * viz membrowser_view_render(). */
    std::snprintf ( v->win_id, sizeof ( v->win_id ), "mb_%s", v->window_id );

    /* Default state s konkrétním instance_idx. */
    v->state = membrowser_state_default ( idx );

    /* Aplikuj persisted hodnoty pro tuto instanci. */
    membrowser_state_apply_persisted ( &v->state );

    v->regions.count = 0;
    v->regions.items = nullptr;
    v->regions.generation = 0;

    v->toolbar_need_px = 0.0f;
    v->menubar_need_px = 0.0f;
    v->search_need_px = 0.0f;
    v->panels_need_px = 0.0f;
    v->min_w_logical = 0.0f;
    v->min_need_prev_px = 0.0f;
    v->min_scale = 0.0f;
    v->last_frame = -1;
    ui_window_growth_forget ( &v->grow );
    v->grow_prev_min = 0.0f;
    v->grow_scale = 0.0f;
    v->grow_panels = 0u;
    v->grow_release_frame = -1000;

    return v;
}


extern "C" void membrowser_view_destroy ( MembrowserView *self )
{
    if ( !self ) return;

    /* Save aktuální state do persist slotu této instance. */
    membrowser_state_save_to_persisted ( &self->state );

    /* Char Inserter navázaný na tuto instanci se odpojí (V186); dialogy
     * a modály instance (soubory, Fill, poznámka) se zahodí. */
    membrowser_char_inserter_instance_closed ( self->instance_idx );
    membrowser_fileio_instance_closed ( self->instance_idx );
    membrowser_fill_dialog_instance_closed ( self->instance_idx );
    membrowser_annot_dialog_instance_closed ( self->instance_idx );
    membrowser_status_clear ( self->instance_idx, MB_STATUS_SRC_NONE );

    /* Snapshot regionů patří instanci (V170). */
    membrowser_io_snapshot_release ( &self->regions );

    delete self;
}


static void view_apply_test_request ( MembrowserView *v, MbFrame *f );


/**
 * @brief Dohledá region instance pro tento snímek a hlídá přepnutí regionu.
 *
 * ID regionu se dohledá z uloženého klíče (kind, sub_id); odpojený region
 * spadne na Logical Z80. Přepnutí regionu nebo banky smaže značky upravených
 * bajtů instance ("nový region = nová relace"); Edit zůstává.
 *
 * @param v Instance; nesmí být NULL.
 * @pre v->regions je obnovený pro tento snímek.
 * @post v->state.current_region_id je ID ve snapshotu, nebo -1 (žádný region).
 */
static void view_resolve_region ( MembrowserView *v )
{
    st_MEMBROWSER_STATE *st = &v->state;
    int new_id = membrowser_io_find_region ( &v->regions, st->current_key.kind, st->current_key.sub_id );
    if ( new_id < 0 ) {
        new_id = membrowser_io_find_region ( &v->regions, REGION_KIND_LOGICAL, 0 );
        if ( new_id >= 0 ) {
            st->current_key.kind = REGION_KIND_LOGICAL;
            st->current_key.sub_id = 0;
        }
    }
    st->current_region_id = new_id;

    if ( st->last_region_kind < 0 ) {
        /* první kreslení instance: jen zapamatovat */
        st->last_region_kind = st->current_key.kind;
        st->last_region_sub_id = st->current_key.sub_id;
    } else if ( st->last_region_kind != st->current_key.kind || st->last_region_sub_id != st->current_key.sub_id ) {
        membrowser_edited_clear_for_instance ( st->instance_idx );
        st->last_region_kind = st->current_key.kind;
        st->last_region_sub_id = st->current_key.sub_id;
    }
}


/**
 * @brief Spočte nejmenší šířku okna instance pro příští snímek z toho, co okno v tomto snímku potřebovalo.
 *
 * Největší z: celý řádek výpisu při nejvýš 16 bajtech na řádek (adresa,
 * bajty, sloupec ASCII, posuvník; st->hex_content_w) vedle otevřených
 * panelů Regions a Layers v jejich šířkách, s okraji okna; lišta nástrojů
 * po tlačítko Search; řádek nabídky s pravou skupinou v nejužší podobě;
 * první řada otevřeného panelu hledání. Okno na minimu se tedy po otevření
 * panelu nebo hledání samo rozšíří, aby výpis ani tlačítka hledání nebyly
 * oříznuté; roste doleva a po zavření se vrací (view_fit_width_to_min()).
 * Při 32 bajtech na řádek výpis ani
 * panely minimum neurčují (okno by se při přepnutí roztáhlo skoro na
 * dvojnásobek); výpis se pak vedle panelů zúží nejvýš na MB_HEX_MIN_W.
 * Šířky závisejí na jazyku, měřítku a regionu (komba bank), proto se měří
 * a nejsou konstantou; hodnota se ukládá v logických px, aby platila i po
 * změně měřítka. Minimum se změní, až když se potřebná šířka shodne ve dvou
 * snímcích po sobě; po změně měřítka UI se šířky v px zahodí a měří znovu.
 *
 * @param v Instance; nesmí být NULL.
 * @pre Uvnitř okna instance, po nakreslení řádku nabídky, lišty a těla.
 * @post v->min_w_logical > 0, jakmile je aspoň jedna šířka změřená; okno, které je užší, ImGui příští snímek rozšíří.
 */
static void view_update_min_width ( MembrowserView *v )
{
    const ImGuiWindow *window = ImGui::GetCurrentWindow ( );
    const float scale = ( ui_scale_get ( ) > 0.0f ) ? ui_scale_get ( ) : 1.0f;
    if ( scale != v->min_scale ) {
        /* jiné měřítko než při posledním měření: šířky v px neplatí (výpis si navíc drží poslední ustálenou hodnotu),
         * měří se znovu; minimum v logických px zatím zůstává */
        v->min_scale = scale;
        v->state.hex_content_w = 0.0f;
        v->toolbar_need_px = 0.0f;
        v->menubar_need_px = 0.0f;
        v->search_need_px = 0.0f;
        v->panels_need_px = 0.0f;
        v->min_need_prev_px = 0.0f;
        return;
    }
    float need = 0.0f;
    if ( v->state.bytes_per_row <= 16 && v->state.hex_content_w > 0.0f ) {
        need = v->state.hex_content_w + v->panels_need_px + 2.0f * window->WindowPadding.x;
    }
    if ( v->toolbar_need_px > need ) need = v->toolbar_need_px;
    if ( v->menubar_need_px > need ) need = v->menubar_need_px;
    if ( v->search_need_px > need ) need = v->search_need_px;
    /* jen ustálená hodnota (stejná ve dvou snímcích po sobě): sloupce výpisu se po změně počtu bajtů na řádek, sloupce
     * ASCII nebo měřítka přizpůsobí o snímek později a přechodná šířka by okno roztáhla natrvalo */
    if ( need > 0.0f && need == v->min_need_prev_px ) v->min_w_logical = ceilf ( need / scale );
    v->min_need_prev_px = need;
}


/**
 * @brief Před ImGui::Begin() přizpůsobí šířku a polohu okna změně změřeného minima: roste doleva, po zavření panelu se vrátí.
 *
 * Vyšší minimum (otevřený panel Regions nebo Layers, hledání, delší lišta)
 * by ImGui splnilo rozšířením okna doprava a přepínače v řádku nabídky
 * (zarovnané vpravo) by odjely zpod ukazatele myši. Tady se okno rozšíří
 * na nové minimum samo a posune doleva o přírůstek, takže pravý okraj
 * zůstane na místě; levý okraj nevyjede z pracovní plochy monitoru (okno
 * se posune jen tolik, aby v ní bylo). Přírůstek si okno zapamatuje
 * (ui_window_growth_note()). Klesne-li minimum do MB_GROW_RELEASE_FRAMES
 * snímků po zavření panelu nebo hledání, okno se vrátí na šířku před
 * růstem (nejvýš na nové minimum), pravý okraj opět zůstane; jen když
 * uživatel šířku od růstu nezměnil (ui_window_growth_take_back()). Na
 * jedno zavření připadá jeden takový pokles; jiné poklesy minima (32 bajtů
 * na řádek, skrytý sloupec ASCII, jiný region) šířku nevracejí.
 * Nic se neděje před prvním měřením minima po otevření okna (okno se
 * v prvních snímcích rozšíří doprava jako dřív), u sbaleného okna a po
 * změně měřítka UI (záznam se zahodí).
 *
 * @param v Instance; nesmí být NULL.
 * @param name Jméno okna pro ImGui (ui_window_compose_name()).
 * @pre UI vlákno, uvnitř snímku, před ui_window_begin() okna instance;
 *      v->min_w_logical je minimum z minulého snímku.
 * @post Okno, které se rozšířilo nebo vrátilo, má nový rozměr a polohu
 *       už v tomto snímku (ImGui::SetWindowSize() a SetWindowPos() před Begin()).
 */
static void view_fit_width_to_min ( MembrowserView *v, const char *name )
{
    const int frame = ImGui::GetFrameCount ( );
    const unsigned panels = ( v->state.regions_panel_open ? 1u : 0u ) | ( v->state.layers_panel_open ? 2u : 0u )
                            | ( v->state.search_panel_open ? 4u : 0u );
    if ( v->grow_panels & ~panels ) v->grow_release_frame = frame; /* panel nebo hledání se zavřel */
    v->grow_panels = panels;

    const float measured = v->min_w_logical;
    const float prev = v->grow_prev_min;
    v->grow_prev_min = measured;
    const float scale = ( ui_scale_get ( ) > 0.0f ) ? ui_scale_get ( ) : 1.0f;
    if ( scale != v->grow_scale ) {
        v->grow_scale = scale;
        ui_window_growth_forget ( &v->grow );
        return;
    }
    ImGuiWindow *w = ImGui::FindWindowByName ( name );
    if ( !w || w->Collapsed || measured <= 0.0f || prev <= 0.0f ) return;

    /* pracovní plocha monitoru okna (jako strop v ui_window_begin()) */
    ImGuiViewport *vp = w->Viewport ? w->Viewport : ImGui::GetMainViewport ( );
    const ImGuiPlatformMonitor *mon = ImGui::GetViewportPlatformMonitor ( vp );
    ImVec2 work_pos = mon ? mon->WorkPos : ImVec2 ( 0.0f, 0.0f );
    ImVec2 work_size = mon ? mon->WorkSize : ImVec2 ( 0.0f, 0.0f );
    if ( work_size.x <= 0.0f || work_size.y <= 0.0f ) {
        work_pos = ImGui::GetMainViewport ( )->WorkPos;
        work_size = ImGui::GetMainViewport ( )->WorkSize;
    }
    float min_px = ui_px ( measured );
    if ( work_size.x > 0.0f && min_px > work_size.x ) min_px = work_size.x;
    const float cur = w->SizeFull.x;

    if ( measured > prev + 0.5f ) {
        if ( cur < min_px - 0.5f ) {
            float x = w->Pos.x + cur - min_px;
            if ( x < work_pos.x ) x = work_pos.x;
            ui_window_growth_note ( &v->grow, cur, min_px );
            ImGui::SetWindowSize ( w, ImVec2 ( min_px, w->SizeFull.y ) );
            ImGui::SetWindowPos ( w, ImVec2 ( x, w->Pos.y ) );
        }
    } else if ( measured < prev - 0.5f && frame - v->grow_release_frame <= MB_GROW_RELEASE_FRAMES ) {
        /* jeden pokles minima na jedno zavření: další pokles (skrytý sloupec ASCII) už šířku nevrací */
        v->grow_release_frame = -1000;
        const float target = ui_window_growth_take_back ( &v->grow, cur, min_px );
        if ( target < cur - 0.5f ) {
            ImGui::SetWindowSize ( w, ImVec2 ( target, w->SizeFull.y ) );
            ImGui::SetWindowPos ( w, ImVec2 ( w->Pos.x + cur - target, w->Pos.y ) );
        }
    }
}


extern "C" void membrowser_view_render ( MembrowserView *self, bool *p_open )
{
    if ( !self ) return;

    /* Titulek: hlavní instance bez čísla, další "#2" až "#5". ID okna
     * (mb_<id>) na titulku ani na jazyku nezávisí. */
    char title[96];
    if ( self->instance_idx == MB_INSTANCE_MAIN ) {
        std::snprintf ( title, sizeof ( title ), "%s", _( "Memory Browser" ) );
    } else {
        std::snprintf ( title, sizeof ( title ), "%s #%s", _( "Memory Browser" ), self->window_id );
    }

    /* Výchozí velikost jen pro okno bez záznamu v souboru rozvržení
     * (ImGuiCond_FirstUseEver); uložená velikost se respektuje u všech instancí.
     * Nejmenší šířka je změřená v minulém snímku (view_update_min_width()),
     * před prvním měřením MB_WIN_MIN_W; uložená větší šířka se tím nemění. */
    const int frame = ImGui::GetFrameCount ( );
    if ( frame != self->last_frame + 1 ) {
        /* okno se v minulém snímku nekreslilo (bylo zavřené): minimum z doby před zavřením neplatí (stav instance se
         * mohl změnit), měří se znovu */
        self->min_w_logical = 0.0f;
        self->min_need_prev_px = 0.0f;
    }
    self->last_frame = frame;
    {
        /* vyšší minimum: okno roste doleva; po zavření panelu nebo hledání se šířka vrátí */
        char name[ UI_WINDOW_NAME_MAX ];
        ui_window_compose_name ( name, ( int ) sizeof ( name ), title, self->win_id );
        view_fit_width_to_min ( self, name );
    }
    const float min_w = ( self->min_w_logical > 0.0f ) ? self->min_w_logical : MB_WIN_MIN_W;
    const st_UI_WINDOW_SPEC win_spec = { title, self->win_id, MB_WIN_W, MB_WIN_H, min_w, MB_WIN_MIN_H,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_TOOL };
    if ( !ui_window_begin ( &win_spec, p_open ) ) {
        ui_window_end ( );
        return;
    }

    /* Esc patří oknu? Zjistit před kreslením prvků (aktivní textové pole
     * a nabídka nebo roleta zavřená tímto Esc se posuzují ze stavu minulého
     * snímku, V174). */
    const bool esc_pressed = ui_window_escape_pressed ( );

    /* Snapshot regionů každý snímek (bankování mění ID), region instance, kontext snímku. */
    membrowser_io_refresh_regions ( &self->regions );
    view_resolve_region ( self );
    MbFrame f;
    mb_frame_build ( self, &f );
    view_apply_test_request ( self, &f );

    /* Esc: hledání, Edit, okno (jeden krok na stisk); F2, Esc a Tab hex
     * pohledu na úrovni okna (ne z vnořeného okna hex pohledu) */
    const bool esc_edit = esc_pressed && handle_escape ( self, p_open );
    membrowser_hexview_handle_global_shortcuts ( &self->state, f.hw_writable, esc_edit );
    f.can_edit = f.hw_writable && self->state.edit_enabled;
    if ( self->state.current_region_id >= 0 ) membrowser_io_make_emu_backend ( &f.be, self->state.current_region_id, f.can_edit );

    render_menubar ( self, &f );
    render_toolbar ( self, &f );

    /* Hledání běží po dávkách 256 KB na snímek (asi 15 MB/s při 60 snímcích). */
    if ( self->state.search_state == MEMBROWSER_SEARCH_STATE_RUNNING ) {
        membrowser_search_step ( &self->state, &self->regions, 256u * 1024u );
    }
    render_search_panel ( self, &f );

    /* Souborové dialogy Load BIN / Save BIN (stav si řídí samy). */
    membrowser_fileio_render_dialogs ( self->state.instance_idx );

    /* Místo pro stavový řádek: jeden řádek, druhý jen s hláškou, poznámkou nebo varováním. */
    int sl_rows = 1;
    {
        MbSlRow r1, r2;
        sl_rows = sl_build ( self, &f, &r1, &r2 );
    }
    float avail = ImGui::GetContentRegionAvail ( ).y - sl_height ( sl_rows );
    if ( avail < ui_px ( 46.0f ) ) avail = ui_px ( 46.0f );

    if ( self->state.current_region_id >= 0 ) {
        /* Značky PC a SP jen v regionu Logical Z80 (jinde jsou adresy fyzické). */
        st_MEMBROWSER_PCSP_INFO pcsp;
        pcsp.pc_sp_valid = ( self->state.current_key.kind == REGION_KIND_LOGICAL );
        pcsp.show_pc = self->state.show_pc_marker;
        pcsp.show_sp = self->state.show_sp_marker;
        pcsp.pc = g_mzarch_main.cpu ? g_mzarch_main.cpu->pc : 0;
        pcsp.sp = g_mzarch_main.cpu ? g_mzarch_main.cpu->sp : 0;

        render_main_layout ( self, &f.be, &pcsp, &f.extras, avail );

        /* Modály Fill a poznámky mimo vnořené okno hex pohledu. Ctrl+Z a
         * Ctrl+Y jen s fokusem okna bez hierarchie popupů (při otevřeném
         * modálu nepatří paměti, V174) a bez aktivního prvku (Ctrl+Z
         * v textovém poli patří poli). */
        membrowser_fill_dialog_render ( &f.be, self->state.instance_idx );
        membrowser_annot_dialog_render ( self->state.instance_idx, f.addr_digits );
        if ( ImGui::IsWindowFocused ( ImGuiFocusedFlags_ChildWindows | ImGuiFocusedFlags_NoPopupHierarchy )
             && !ImGui::IsAnyItemActive ( ) && ImGui::GetIO ( ).KeyCtrl ) {
            if ( ImGui::IsKeyPressed ( ImGuiKey_Z, false ) ) {
                membrowser_fill_dialog_do_undo ( &f.be, self->state.current_key.kind, self->state.current_key.sub_id,
                                                 self->state.instance_idx );
            } else if ( ImGui::IsKeyPressed ( ImGuiKey_Y, false ) ) {
                membrowser_fill_dialog_do_redo ( &f.be, self->state.current_key.kind, self->state.current_key.sub_id,
                                                 self->state.instance_idx );
            }
        }
    } else {
        ImGui::TextDisabled ( "%s", _( "No region available" ) );
    }

    handle_navigation_keys ( self );

    render_statusline ( self, &f, sl_rows );

    view_update_min_width ( self );

    ui_window_end ( );
}




extern "C" void membrowser_window_render ( bool *p_open )
{
    if ( !s_views[MB_INSTANCE_MAIN] ) {
        s_views[MB_INSTANCE_MAIN] = membrowser_view_create (
            SLOT_WINDOW_ID[MB_INSTANCE_MAIN] );
        if ( !s_views[MB_INSTANCE_MAIN] ) return;
    }
    /* Skok z jiného okna (membrowser_window_show_at): zaostřit. */
    if ( s_main_focus_pending ) {
        ImGui::SetNextWindowFocus ( );
        s_main_focus_pending = false;
    }
    membrowser_view_render ( s_views[MB_INSTANCE_MAIN], p_open );
}


/* Render jednoho sekundárního slotu (1..4 = #2..#5). Lazy-create při
 * otevření, lazy-destroy při zavření (save state do persist před delete). */
static void render_secondary_slot ( int slot_idx )
{
    if ( slot_idx <= MB_INSTANCE_MAIN || slot_idx >= MB_INSTANCE_COUNT ) return;

    /* g_gui->showMemoryBrowserWindowExtra je indexované 0..3 pro sloty 1..4. */
    int gui_idx = slot_idx - 1;
    bool *p_open = &g_gui->showMemoryBrowserWindowExtra[gui_idx];

    if ( !*p_open ) {
        /* Okno zavřené - pokud existuje instance, uvolnit (save inside). */
        if ( s_views[slot_idx] ) {
            membrowser_view_destroy ( s_views[slot_idx] );
            s_views[slot_idx] = nullptr;
        }
        return;
    }

    /* Lazy create. */
    if ( !s_views[slot_idx] ) {
        s_views[slot_idx] = membrowser_view_create ( SLOT_WINDOW_ID[slot_idx] );
        if ( !s_views[slot_idx] ) {
            /* Alokace selhala - tichý fallback: vypni flag. */
            *p_open = false;
            return;
        }
    }

    membrowser_view_render ( s_views[slot_idx], p_open );
}


extern "C" void membrowser_window_render_all_secondary ( void )
{
    if ( !g_gui ) return;
    for ( int i = 1; i < MB_INSTANCE_COUNT; i++ ) {
        render_secondary_slot ( i );
    }
}


extern "C" void membrowser_window_show_hide ( void )
{
    g_gui->showMemoryBrowserWindow = !g_gui->showMemoryBrowserWindow;
}


/* Stabilní jména sekcí cfgmain modulu per slot. Musí žít po dobu programu,
 * cfgroot_register_new_module si pointer drží. */
static const char *const SLOT_CFG_SECTION[MB_INSTANCE_COUNT] = {
    "MEMBROWSER_WINDOW_MAIN",
    "MEMBROWSER_WINDOW_2",
    "MEMBROWSER_WINDOW_3",
    "MEMBROWSER_WINDOW_4",
    "MEMBROWSER_WINDOW_5"
};


extern "C" void membrowser_window_register_persistence_all ( void *cfgroot_void )
{
    if ( !cfgroot_void ) return;
    st_CFGROOT *cfgroot = ( st_CFGROOT * ) cfgroot_void;

    /* Detekce, jestli legacy sekce [MEMBROWSER_WINDOW] byla v INI nahlížena
     * pred registraci sekce MAIN. cfgfile API neumoznuje primy lookup na
     * "existuje sekce v souboru"; spoléháme na to, že hodnota
     * encoding v legacy slotu po cfgmodule_parse bude jiná než default 0
     * v případě, že INI obsahuje nějakou non-zero hodnotu. Pro robustnejsi
     * detekci by bylo treba rozsireni cfgfile API; pro V3 stačí scratch
     * register + apply_legacy_fallback ktery zkopiruje legacy -> MAIN
     * vždy pokud MAIN ma defaultni stav (= encoding=0 + cursor=0 + ...).
     *
     * Strategie: REGISTROVAT legacy první (= naplní scratch slot z INI),
     * pak MAIN sekci (= naplni MAIN slot z INI, pripadne defaultem).
     * apply_legacy_fallback_if_needed pak heuristikou zkontroluje, jestli
     * MAIN slot vypadá "panenský" (= encoding=0, region_kind=0, cursor=0,
     * layers vsechny 0) a pokud ano A legacy slot ma neco non-zero,
     * překopíruje legacy -> MAIN. Pokud uživatel V0/V1/V2 INI měl všechno
     * defaultní, kopírovat netřeba. */

    /* 1) Legacy sekce [MEMBROWSER_WINDOW] -> scratch slot. */
    CFGMOD *legacy_mod = cfgroot_register_new_module ( cfgroot,
                                                         ( char * ) "MEMBROWSER_WINDOW" );
    if ( legacy_mod ) {
        cfgmodule_set_registration_owner ( legacy_mod, CFGOWNER_UI ); /* sekce UI: háčky volá jen vlákno UI */
        membrowser_state_register_persistence ( legacy_mod, MB_INSTANCE_COUNT );
        /* Note: MB_INSTANCE_COUNT = MB_INSTANCE_LEGACY uvnitř state.cpp. */
        cfgmodule_parse ( legacy_mod );
        cfgmodule_propagate ( legacy_mod );
    }

    /* 2) Per-instance sekce. */
    bool main_had_nontrivial = false;
    for ( int i = 0; i < MB_INSTANCE_COUNT; i++ ) {
        CFGMOD *mod = cfgroot_register_new_module ( cfgroot,
                                                     ( char * ) SLOT_CFG_SECTION[i] );
        if ( !mod ) continue;
        cfgmodule_set_registration_owner ( mod, CFGOWNER_UI );
        membrowser_state_register_persistence ( mod, i );
        cfgmodule_parse ( mod );
        cfgmodule_propagate ( mod );

        /* Heuristic pro detekci, ze MAIN sekce byla v INI (= mela explicitne
         * non-default hodnotu encoding, region_kind, cursor_addr nebo
         * bytes_per_row jiny nez 32). Pokud ne, je MAIN "panenský" a stojí
         * za to zkusit legacy fallback.
         *
         * NOTE: Toto je conservative heuristika. V edge case kdy uživatel
         * měl V3 INI s explicit defaults, fallback se neaktivuje ani by
         * neměl mít efekt (= legacy slot byl by stejně 0). */
        if ( i == MB_INSTANCE_MAIN ) {
            st_MEMBROWSER_STATE tmp = membrowser_state_default ( MB_INSTANCE_MAIN );
            membrowser_state_apply_persisted ( &tmp );
            if ( tmp.cursor_addr != 0 || tmp.current_encoding != 0
                    || tmp.current_key.kind != REGION_KIND_LOGICAL
                    || tmp.current_key.sub_id != 0
                    || tmp.bytes_per_row != 32
                    || tmp.layers_panel_open ) {
                main_had_nontrivial = true;
            }
        }
    }

    /* 3) Legacy fallback - jen pokud MAIN vypadá panenský. */
    membrowser_state_apply_legacy_fallback_if_needed ( main_had_nontrivial );

    /* 4) Okno Memory Diff: sekce [MEMORY_DIFF_WINDOW] (přepínač Only changed rows). */
    CFGMOD *diff_mod = cfgroot_register_new_module ( cfgroot, ( char * ) "MEMORY_DIFF_WINDOW" );
    if ( diff_mod ) {
        cfgmodule_set_registration_owner ( diff_mod, CFGOWNER_UI );
        membrowser_diff_window_register_persistence ( diff_mod );
        cfgmodule_parse ( diff_mod );
        cfgmodule_propagate ( diff_mod );
    }

    /* V6: load annotations z perzistentního souboru (relative cesta v CWD).
     * Save se volá explicitně z view_destroy + při každém Save v dialogu. */
    membrowser_annot_dialog_load_on_startup ( );
}


extern "C" void membrowser_window_register_persistence ( void *cmod )
{
    /* DEPRECATED: zachováno pro backward-compat. Registruje jen MAIN slot.
     * Pro V3 multi-view použij membrowser_window_register_persistence_all. */
    membrowser_state_register_persistence ( cmod, MB_INSTANCE_MAIN );
}


extern "C" void membrowser_window_apply_persisted ( void )
{
    /* V0-leftovers F4: --memory-browser FLAG - pokud přítomen, vynutí
     * hlavní okno otevřené při startu. Sekundární okna #2..#5 se neaktivují
     * automaticky - uživatel je otevírá z menu Debugger explicit.
     * Pattern shodný s event_viewer_window_apply_persisted. */
    if ( !g_gui ) return;
    if ( sdlapp_option_present ( "--memory-browser" ) ) {
        g_gui->showMemoryBrowserWindow = true;
    }
}


/* === Char Inserter podporné API ===========================================
 *
 * Char Inserter okno (samostatný modul membrowser_char_inserter.cpp)
 * potřebuje:
 *   - per-frame informace o cursor pos / writable / encoding zdrojové
 *     MB instance (pro status řádek a tooltip badge),
 *   - cestu jak zapsat byte na cursor pos s identickou semantikou jako
 *     interní ASCII typing (undo push + edited mark + advance cursor).
 *
 * Implementace tady, protože MembrowserView struct a static s_views jsou
 * private TU-local (= v tomto souboru). Vystavujeme jen 2 stabilní C-API
 * funkce, char inserter NESmí znát internal strukturu instance. */

/**
 * @brief Zajistí, že ID regionů ve snapshotu instance platí pro poslední výčet, než ho přečte kód mimo její kreslení.
 *
 * Snapshot instance plní jen membrowser_view_render(). Snapshot je vlastní
 * kopie instance (V170), čtení je tedy bezpečné vždy; ID regionů ale platí
 * jen v rámci jednoho výčtu a backend je čte proti poslednímu výčtu modulu,
 * který mezitím mohl udělat refresh jiné instance nebo editor PCG (hlavní
 * okno Memory Browseru je zavřené, ale jeho instance žije dál a ptá se jí
 * Char Inserter). Zastaralý snapshot se tu obnoví a ID současného regionu
 * se znovu dohledá podle klíče (kind, sub_id).
 *
 * @param v Instance; nesmí být NULL.
 * @pre Jen UI vlákno, mimo kreslení jiné instance Memory Browseru.
 * @post v->regions je současný snapshot; v->state.current_region_id je buď
 *       ID v něm, nebo -1 (region není připojený).
 */
static void view_regions_revalidate ( MembrowserView *v )
{
    if ( !membrowser_io_snapshot_revalidate ( &v->regions ) ) return;
    v->state.current_region_id = membrowser_io_find_region ( &v->regions, v->state.current_key.kind,
                                                              v->state.current_key.sub_id );
}


extern "C" bool membrowser_window_get_cursor_info ( int instance_idx,
                                                     uint32_t *cursor_addr_out,
                                                     bool *writable_out,
                                                     int *encoding_id_out,
                                                     char *region_name_buf,
                                                     unsigned long region_name_buf_sz )
{
    if ( instance_idx < 0 || instance_idx >= MB_INSTANCE_COUNT ) return false;
    MembrowserView *v = s_views[instance_idx];
    if ( !v ) return false;
    view_regions_revalidate ( v );
    if ( v->state.current_region_id < 0 ) return false;

    if ( cursor_addr_out ) *cursor_addr_out = v->state.cursor_addr;
    if ( encoding_id_out ) *encoding_id_out = v->state.current_encoding;

    bool hw_w = find_current_region_writable ( v );
    if ( writable_out ) *writable_out = hw_w && v->state.edit_enabled;

    if ( region_name_buf && region_name_buf_sz > 0 ) {
        region_name_buf[0] = '\0';
        for ( int i = 0; i < v->regions.count; i++ ) {
            if ( v->regions.items[i].id == v->state.current_region_id ) {
                std::snprintf ( region_name_buf,
                                ( size_t ) region_name_buf_sz,
                                "%s", v->regions.items[i].name );
                break;
            }
        }
    }
    return true;
}


extern "C" bool membrowser_window_write_byte_at_cursor ( int instance_idx,
                                                          uint8_t byte )
{
    if ( instance_idx < 0 || instance_idx >= MB_INSTANCE_COUNT ) return false;
    MembrowserView *v = s_views[instance_idx];
    if ( !v ) return false;
    view_regions_revalidate ( v );
    if ( v->state.current_region_id < 0 ) return false;
    if ( !v->state.edit_enabled ) return false;
    if ( !find_current_region_writable ( v ) ) return false;

    uint64_t total = find_current_region_size ( v );
    if ( total == 0 ) return false;
    uint64_t pos = ( uint64_t ) v->state.cursor_addr;
    if ( pos >= total ) return false;

    st_HEX_VIEW_BACKEND be;
    membrowser_io_make_emu_backend ( &be, v->state.current_region_id, true );
    if ( !be.read_bytes || !be.write_bytes ) return false;

    uint8_t old_byte = 0;
    if ( be.read_bytes ( be.ctx, pos, &old_byte, 1 ) != 1 ) return false;

    if ( byte != old_byte ) {
        /* zápis se zpětným čtením jako psaní v hex pohledu: ROM v regionu
         * Logical Z80 bajt zahodí, pak bez undo, značky i posunu kurzoru */
        uint8_t now_byte = byte;
        uint32_t rejected = 0;
        if ( membrowser_hexview_write_verified ( &be, pos, &byte, &old_byte, 1, &now_byte, &rejected, NULL ) != 1 ) return false;
        if ( rejected ) {
            membrowser_hexview_set_readonly_error ( v->state.instance_idx, pos, total );
            return false;
        }
        /* Per-byte undo push + recently edited mark (identicky s hexview
         * ASCII / HEX typing dispatch). region_kind/sub_id z current_key.
         * V1.5+: mark s original=old_byte + check_unmark s hodnotou po zápisu
         * (= session original detection po vložení znaku z palety). */
        membrowser_undo_push ( v->state.current_key.kind,
                                v->state.current_key.sub_id,
                                pos, &old_byte, 1 );
        membrowser_edited_mark ( v->state.instance_idx,
                                  v->state.current_key.kind,
                                  v->state.current_key.sub_id,
                                  ( uint32_t ) pos, old_byte );
        membrowser_edited_check_unmark ( v->state.instance_idx,
                                          v->state.current_key.kind,
                                          v->state.current_key.sub_id,
                                          ( uint32_t ) pos, now_byte );
    }

    /* Posun cursor na další byte (stejně jako ASCII typing). */
    if ( pos + 1 < total ) {
        v->state.cursor_addr = ( uint32_t ) ( pos + 1 );
    }
    return true;
}


extern "C" void membrowser_window_show_at ( int region_kind, int sub_id, uint32_t offset )
{
    if ( !s_views[MB_INSTANCE_MAIN] ) {
        s_views[MB_INSTANCE_MAIN] = membrowser_view_create (
            SLOT_WINDOW_ID[MB_INSTANCE_MAIN] );
        if ( !s_views[MB_INSTANCE_MAIN] ) return;
    }
    st_MEMBROWSER_STATE *st = &s_views[MB_INSTANCE_MAIN]->state;
    /* ID regionu se dohledá z (kind, sub_id) v příštím membrowser_view_render. */
    st->current_key.kind = region_kind;
    st->current_key.sub_id = sub_id;
    st->cursor_addr = offset;
    st->edit_nibble = 0;
    membrowser_state_save_to_persisted ( st );
    s_main_focus_pending = true;
    if ( g_gui ) g_gui->showMemoryBrowserWindow = true;
}


extern "C" void membrowser_window_test_request ( int instance_idx, en_MB_TEST_REQUEST req )
{
    if ( instance_idx < 0 || instance_idx >= MB_INSTANCE_COUNT ) return;
    s_test_req[instance_idx] = req;
}


/**
 * @brief [test] Vykoná žádost membrowser_window_test_request() instance (z jejího kreslení).
 * @param v Instance.
 * @param f Snímkový kontext (region, backend).
 * @pre Uvnitř okna instance, po mb_frame_build().
 */
static void view_apply_test_request ( MembrowserView *v, MbFrame *f )
{
    const en_MB_TEST_REQUEST req = s_test_req[v->instance_idx];
    if ( req == MB_TEST_REQ_NONE ) return;
    s_test_req[v->instance_idx] = MB_TEST_REQ_NONE;
    st_MEMBROWSER_STATE *st = &v->state;
    switch ( req ) {
        case MB_TEST_REQ_PANELS:
            st->regions_panel_open = true;
            st->layers_panel_open = true;
            st->search_panel_open = true;
            st->search_type = MEMBROWSER_SEARCH_BYTES;
            std::snprintf ( st->search_pattern, sizeof ( st->search_pattern ), "C3" );
            st->search_results_count = 0;
            for ( int i = 0; i < 12 && f->total > 0; i++ ) {
                st_MB_SEARCH_HIT *h = &st->search_results[st->search_results_count++];
                std::memset ( h, 0, sizeof ( *h ) );
                h->region_id = st->current_region_id;
                h->region_kind = st->current_key.kind;
                h->region_sub_id = st->current_key.sub_id;
                h->addr = ( ( uint64_t ) 0x1203 + ( uint64_t ) i * 0x37u ) % f->total;
                h->preview_len = 8;
                if ( f->be.read_bytes ) ( void ) f->be.read_bytes ( f->be.ctx, h->addr, h->preview, 8 );
            }
            st->search_results_visible = 1;
            st->search_result_sel = 1;
            st->last_match_valid = true;
            st->last_match_addr = ( uint32_t ) st->search_results[0].addr;
            break;
        case MB_TEST_REQ_FILL:
            if ( !f->hw_writable ) break;
            st->edit_enabled = true;
            f->can_edit = true;
            membrowser_fill_dialog_request_open ( st->instance_idx, st->current_key.kind, st->current_key.sub_id, st->cursor_addr, f->total,
                                                  f->region ? f->region->name : "" );
            break;
        case MB_TEST_REQ_SAVE:
            membrowser_fileio_open_save ( st->instance_idx, st->current_region_id );
            break;
        case MB_TEST_REQ_ANNOT:
            membrowser_annot_dialog_request_open ( st->instance_idx, st->current_key.kind, st->current_key.sub_id, st->cursor_addr );
            break;
        case MB_TEST_REQ_RESET:
            st->regions_panel_open = false;
            st->layers_panel_open = false;
            st->search_panel_open = false;
            st->search_results_count = 0;
            st->search_results_visible = 0;
            st->search_result_sel = -1;
            st->last_match_valid = false;
            st->edit_enabled = false;
            f->can_edit = false;
            break;
        default:
            break;
    }
}


extern "C" int membrowser_window_test_result_rows ( void )
{
    return s_test_result_rows;
}


extern "C" bool membrowser_window_test_status_truncated ( void )
{
    return s_test_sl_truncated;
}


extern "C" const char *membrowser_window_test_status_mode ( void )
{
    return s_test_sl_mode[0] ? s_test_sl_mode : NULL;
}


extern "C" st_MEMBROWSER_STATE *membrowser_window_test_state ( int instance_idx )
{
    if ( instance_idx < 0 || instance_idx >= MB_INSTANCE_COUNT || !s_views[instance_idx] ) return NULL;
    return &s_views[instance_idx]->state;
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
