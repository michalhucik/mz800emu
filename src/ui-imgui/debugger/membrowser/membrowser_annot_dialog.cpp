/**
 * @file membrowser_annot_dialog.cpp
 * @brief Annotation dialog + auto-load/save - implementace.
 *
 * Modál "Add Annotation" / "Edit Annotation" (ui_form: adresa, text, barva
 * štítku; patička Delete, Cancel, Save) patří instanci, která o něj
 * požádala. Bublinu poznámky nad bajtem kreslí hex pohled sám.
 *
 * Persist file: relative path "membrowser_annotations.txt" v current
 * working directory. Auto-load při startu, auto-save při shutdown, Save
 * a Delete ukládají hned.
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
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "membrowser_annot_dialog.h"
#include "membrowser_annotations.h"
#include "membrowser_status.h"

#include "libs/imgui/imgui.h"
#include "i18n.h"

#include <cstdio>
#include <cstring>
#include <cstdint>


/* Žádost a stav modálu. Modál patří instanci, která o něj požádala (kreslí
 * ho jen její okno, středí se nad ním). */
static bool      s_pending_open = false;
static int       s_pending_owner = -1;
static int       s_pending_region_kind = 0;
static int       s_pending_region_sub_id = 0;
static uint32_t  s_pending_addr = 0;

/* Stav modálu. */
static int       s_dialog_owner = -1;          /**< Instance, která modál kreslí; -1 = žádná. */
static int       s_dialog_region_kind = 0;
static int       s_dialog_region_sub_id = 0;
static uint32_t  s_dialog_addr = 0;
static bool      s_dialog_exists = false;      /**< Poznámka na adrese už byla při otevření (Delete povolené). */
static char      s_dialog_text[MB_ANNOT_TEXT_MAX] = "";
static float     s_dialog_color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
static int       s_dialog_center_frames = 0;   /**< Snímky s vnucenou polohou modálu (ui_modal_center_next()). */
static bool      s_dialog_focus_text = false;  /**< Příští snímek dá fokus do pole textu. */

/* Persist filename - relative k CWD. */
static const char *s_persist_filename = "membrowser_annotations.txt";


/**
 * @brief Konverze RGBA8 (0xRRGGBBAA) -> ImGui float[4] (0..1 per channel).
 */
static void rgba_u32_to_f4 ( uint32_t rgba, float out[4] )
{
    out[0] = ( ( rgba >> 24 ) & 0xFF ) / 255.0f;
    out[1] = ( ( rgba >> 16 ) & 0xFF ) / 255.0f;
    out[2] = ( ( rgba >>  8 ) & 0xFF ) / 255.0f;
    out[3] = ( ( rgba >>  0 ) & 0xFF ) / 255.0f;
}


/**
 * @brief Konverze ImGui float[4] -> RGBA8 (0xRRGGBBAA).
 */
static uint32_t rgba_f4_to_u32 ( const float in[4] )
{
    auto clamp = [] ( float v ) -> uint32_t {
        if ( v < 0.0f ) v = 0.0f;
        if ( v > 1.0f ) v = 1.0f;
        return ( uint32_t ) ( v * 255.0f + 0.5f );
    };
    return ( clamp ( in[0] ) << 24 )
         | ( clamp ( in[1] ) << 16 )
         | ( clamp ( in[2] ) <<  8 )
         | ( clamp ( in[3] ) <<  0 );
}


extern "C" void membrowser_annot_dialog_request_open ( int instance_idx, int region_kind, int region_sub_id, uint32_t addr )
{
    s_pending_open = true;
    s_pending_owner = instance_idx;
    s_pending_region_kind = region_kind;
    s_pending_region_sub_id = region_sub_id;
    s_pending_addr = addr;
}


extern "C" void membrowser_annot_dialog_instance_closed ( int instance_idx )
{
    if ( s_pending_owner == instance_idx ) s_pending_open = false;
    if ( s_dialog_owner == instance_idx ) s_dialog_owner = -1;
}


/**
 * @brief Uloží soubor poznámek; chybu zápisu (plný disk) ohlásí ve stavovém řádku okna.
 * @param instance_idx Instance okna.
 */
static void annot_save ( int instance_idx )
{
    if ( membrowser_annotations_save_to_file ( s_persist_filename ) == 0 ) return;
    membrowser_status_set ( instance_idx, MB_STATUS_SRC_FILE, UI_STATUS_ERROR, _ ( "Save failed (I/O error)" ) );
}


extern "C" void membrowser_annot_dialog_delete_at ( int instance_idx, int region_kind, int region_sub_id, uint32_t addr )
{
    membrowser_annotations_remove ( region_kind, region_sub_id, addr );
    /* hned do souboru jako Save a Delete v modálu (dřív smazání z nabídky čekalo na konec programu) */
    annot_save ( instance_idx );
}


extern "C" void membrowser_annot_dialog_render ( int instance_idx, int addr_digits )
{
    if ( s_pending_open && s_pending_owner == instance_idx ) {
        s_dialog_owner = instance_idx;
        s_dialog_region_kind = s_pending_region_kind;
        s_dialog_region_sub_id = s_pending_region_sub_id;
        s_dialog_addr = s_pending_addr;

        /* existující poznámka: předvyplnit text a barvu */
        const st_MB_ANNOTATION *ex = membrowser_annotations_find ( s_dialog_region_kind, s_dialog_region_sub_id, s_dialog_addr );
        s_dialog_exists = ( ex != NULL );
        if ( ex ) {
            std::snprintf ( s_dialog_text, sizeof ( s_dialog_text ), "%s", ex->text );
            rgba_u32_to_f4 ( ex->color_rgba, s_dialog_color );
        } else {
            s_dialog_text[0] = '\0';
            /* výchozí štítek jantarový (token "pozor"), dobře vidět */
            const ImVec4 c = ImGui::ColorConvertU32ToFloat4 ( UI_COL_AMBER );
            s_dialog_color[0] = c.x;
            s_dialog_color[1] = c.y;
            s_dialog_color[2] = c.z;
            s_dialog_color[3] = 1.0f;
        }
        s_pending_open = false;
        s_dialog_center_frames = UI_MODAL_RECENTER_FRAMES;
        s_dialog_focus_text = true;
        ImGui::OpenPopup ( "###mb_annot_dialog" );
    }
    if ( s_dialog_owner != instance_idx ) return;

    char title[96];
    std::snprintf ( title, sizeof ( title ), "%s###mb_annot_dialog", s_dialog_exists ? _( "Edit Annotation" ) : _( "Add Annotation" ) );
    ui_modal_center_next ( &s_dialog_center_frames );
    ImGui::PushStyleVar ( ImGuiStyleVar_WindowPadding, ImVec2 ( ui_px ( UI_WINDOW_PAD ), ui_px ( UI_WINDOW_PAD ) ) );
    if ( !ImGui::BeginPopupModal ( title, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings ) ) {
        ImGui::PopStyleVar ( );
        s_dialog_owner = -1;
        return;
    }
    ui_layout_push ( );
    bool close = false;

    const char *labels[3] = { _( "Address" ), _( "Text" ), _( "Color tag" ) };
    const float control_w = ui_px ( 320.0f );
    ImGui::Dummy ( ImVec2 ( ui_px ( ui_form_fit_window_width ( 0.0f, labels, 3, control_w ) - 2.0f * UI_WINDOW_PAD ), 0.0f ) );
    ui_form_set_next_control_need ( control_w );
    if ( ui_form_begin ( "mb_annot_form", labels, 3 ) ) {
        ui_form_row ( labels[0] );
        {
            char addr[32];
            std::snprintf ( addr, sizeof ( addr ), "0x%0*X", ( addr_digits > 0 ) ? addr_digits : 4, ( unsigned ) s_dialog_addr );
            UiMonoFontScope mono;
            ImGui::TextUnformatted ( addr );
        }
        ui_form_row ( labels[1] );
        if ( s_dialog_focus_text ) {
            ImGui::SetKeyboardFocusHere ( );
            s_dialog_focus_text = false;
        }
        ImGui::InputTextMultiline ( "##mb_annot_text", s_dialog_text, sizeof ( s_dialog_text ),
                                    ImVec2 ( ui_form_control_width ( ), ui_px ( 3.0f * UI_CONTROL_H ) ) );
        ui_test_mark ( "mb.annot_text" );
        ui_form_hint ( _( "Shown in a tooltip over the byte and in the status line when the cursor is on it." ) );
        ui_form_row ( labels[2] );
        ImGui::ColorEdit4 ( "##mb_annot_color", s_dialog_color, ImGuiColorEditFlags_NoInputs );
        ui_form_end ( );
    }

    const char *del_lbl = _L ( "Delete##mb_annot_delete" );
    const char *cancel_lbl = _L ( "Cancel##mb_annot_cancel" );
    const char *save_lbl = _L ( "Save##mb_annot_save" );
    const char *buttons[3] = { del_lbl, cancel_lbl, save_lbl };
    ui_dialog_footer_begin ( NULL, buttons, 3 );
    /* Delete jen u existující poznámky (dřív aktivní i u nové, V180) */
    ImGui::BeginDisabled ( !s_dialog_exists );
    const bool del = ui_dialog_footer_button ( del_lbl, UI_BUTTON_DEFAULT );
    ImGui::EndDisabled ( );
    ui_test_mark ( "mb.annot_delete" );
    if ( ui_dialog_footer_button ( cancel_lbl, UI_BUTTON_DEFAULT ) ) close = true;
    ui_test_mark ( "mb.annot_cancel" );
    const bool save = ui_dialog_footer_button ( save_lbl, UI_BUTTON_PRIMARY );
    ui_test_mark ( "mb.annot_save" );
    ui_dialog_footer_end ( );

    if ( save && !close ) {
        membrowser_annotations_set ( s_dialog_region_kind, s_dialog_region_sub_id, s_dialog_addr, s_dialog_text,
                                     rgba_f4_to_u32 ( s_dialog_color ) );
        /* hned do souboru, ať poznámka přežije pád */
        annot_save ( instance_idx );
        close = true;
    } else if ( del && !close ) {
        membrowser_annot_dialog_delete_at ( instance_idx, s_dialog_region_kind, s_dialog_region_sub_id, s_dialog_addr );
        close = true;
    }
    if ( !close && ImGui::IsKeyPressed ( ImGuiKey_Escape, false ) && !ImGui::IsAnyItemActive ( ) ) close = true;
    ui_layout_pop ( );
    if ( close ) {
        ui_modal_consume_keys ( );
        s_dialog_owner = -1;
        ImGui::CloseCurrentPopup ( );
    }
    ImGui::EndPopup ( );
    ImGui::PopStyleVar ( );
}


extern "C" void membrowser_annot_dialog_load_on_startup ( void )
{
    membrowser_annotations_load_from_file ( s_persist_filename );
}


extern "C" void membrowser_annot_dialog_save_on_shutdown ( void )
{
    membrowser_annotations_save_to_file ( s_persist_filename );
}


#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
