/**
 * @file membrowser_char_inserter.cpp
 * @brief Okno Char Inserter: tabulka 256 znaků, klik zapíše kód znaku do cíle.
 *
 * Rozvržení shora dolů:
 *   - karta cíle: Target (okno Memory Browseru nebo popisek cíle zpětného
 *     volání), Cursor, Region a vpravo štítek stavu (Read only se zámkem,
 *     nebo Edit is on); bez cíle jen věta, proč cíl chybí;
 *   - lišta záložek kódových tabulek ASCII EU, ASCII JP, KOI8-CS (ui_tabs_bar());
 *   - mřížka 16 x 16 se záhlavími sloupců 0 až F a řádků 0_ až F_ (vlastní
 *     kresba, buňka roste s oknem);
 *   - stavový řádek: vlevo kód znaku pod myší (nebo pod fokusem klávesnice),
 *     vpravo co klik udělá.
 *
 * Kódování záložek:
 *   - ASCII EU -> MB_CHARSET_SHARPMZ_EU_CG1 (kód Sharp MZ ASCII, glyf z CG-ROM)
 *   - ASCII JP -> MB_CHARSET_SHARPMZ_JP_CG1 (totéž, japonská znaková sada)
 *   - KOI8-CS  -> MB_CHARSET_KOI8CS
 *
 * Esc zavře okno (ne pod nabídkou ani dialogem, ui_window_escape_pressed()).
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

#include "membrowser_char_inserter.h"
#include "membrowser_encoding.h"
#include "membrowser_state.h"
#include "membrowser_window.h"

#include "libs/imgui/imgui.h"
#include "i18n.h"
#include "ui-imgui/bootstrap/myimgui.h"

#include <cmath>
#include <cstdio>
#include <cstring>

/**
 * @brief Kam jde kód znaku po kliku do mřížky.
 *
 * Režim přepíná otevírací funkce: membrowser_char_inserter_open() ->
 * CI_TARGET_MB_CURSOR, membrowser_char_inserter_open_for_callback() ->
 * CI_TARGET_CALLBACK.
 */
typedef enum en_CI_TARGET_MODE
{
    CI_TARGET_MB_CURSOR = 0, /**< Zápis na kurzor instance Memory Browseru (membrowser_window_write_byte_at_cursor()). */
    CI_TARGET_CALLBACK = 1   /**< Volání s_target_callback (např. stavba vzoru hledání). */
} en_CI_TARGET_MODE;

/** @brief Režim cíle (en_CI_TARGET_MODE). */
static int s_target_mode = CI_TARGET_MB_CURSOR;

/** @brief Instance Memory Browseru, na jejíž kurzor se zapisuje v režimu CI_TARGET_MB_CURSOR; -1 = žádná. */
static int s_source_instance_idx = 0;

/** @brief Zpětné volání režimu CI_TARGET_CALLBACK; NULL = nenastavené. */
static membrowser_char_emit_cb_t s_target_callback = NULL;
/** @brief Data zpětného volání (vlastní je volající). */
static void *s_target_userdata = NULL;
/** @brief Popisek cíle zpětného volání pro kartu cíle (kopie). */
static char s_target_label[96] = { 0 };

/** @brief Instance Memory Browseru, se kterou zaniká cíl režimu CALLBACK (-1 = žádná). */
static int s_callback_owner_idx = -1;

/**
 * @brief Instance Memory Browseru, jejíž zavření Char Inserter odpojilo (-1 = cíl nezanikl).
 *
 * Nastaví ji membrowser_char_inserter_instance_closed(); dokud je >= 0,
 * klik do mřížky nic nezapíše a karta cíle říká, které okno se zavřelo.
 * Smaže ji nové otevření (membrowser_char_inserter_open(),
 * membrowser_char_inserter_open_for_callback()).
 */
static int s_closed_instance_idx = -1;

/** @brief Index zvolené záložky (0 = ASCII EU, 1 = ASCII JP, 2 = KOI8-CS); jen v paměti po dobu běhu. */
static int s_active_tab = 0;

/** @brief Kódování záložek v pořadí záložek (en_MEMBROWSER_ENCODING). */
static const int CHAR_INSERTER_TAB_ENCODINGS[3] = {
    MB_CHARSET_SHARPMZ_EU_CG1,
    MB_CHARSET_SHARPMZ_JP_CG1,
    MB_CHARSET_KOI8CS
};

/** @brief Popisky záložek (anglicky, překládá _L() při kreslení; N_() je zapíše do katalogu). */
static const char *const CHAR_INSERTER_TAB_LABELS[3] = {
    N_ ( "ASCII EU" ),
    N_ ( "ASCII JP" ),
    N_ ( "KOI8-CS" )
};

/** @brief ID lišty záložek (ui_tabs_request_select() a prohlídka oken). */
#define CI_TABS_ID "ci_tabs"

/** @brief Druh cíle, jak ho zjistí ci_target_query() pro jeden snímek. */
typedef enum
{
    CI_STATE_CLOSED = 0,   /**< Cíl zanikl se zavřeným oknem Memory Browseru. */
    CI_STATE_NO_TARGET,    /**< Režim kurzoru bez platné instance (okno zavřené, bez regionu). */
    CI_STATE_NO_CALLBACK,  /**< Režim zpětného volání bez funkce. */
    CI_STATE_CALLBACK,     /**< Režim zpětného volání s funkcí. */
    CI_STATE_CURSOR        /**< Režim kurzoru s platnou instancí. */
} en_CI_STATE;

/**
 * @brief Cíl Char Inserteru v tomto snímku.
 *
 * Invarianty: `cursor`, `region` a `writable` platí jen u CI_STATE_CURSOR;
 * u CI_STATE_CALLBACK je `writable` true.
 */
typedef struct
{
    en_CI_STATE state;  /**< Druh cíle. */
    char target[96];    /**< Jméno cíle pro kartu (okno, popisek zpětného volání, zavřené okno). */
    uint32_t cursor;    /**< Adresa kurzoru cílové instance (offset v regionu). */
    char region[96];    /**< Jméno regionu cílové instance. */
    bool writable;      /**< Klik do mřížky zapíše (region R/W a Edit zapnutý, nebo zpětné volání). */
} st_CI_TARGET;


extern "C" void membrowser_char_inserter_open ( int source_instance_idx )
{
    s_target_mode = CI_TARGET_MB_CURSOR;
    s_source_instance_idx = source_instance_idx;
    s_target_callback = NULL;
    s_target_userdata = NULL;
    s_callback_owner_idx = -1;
    s_closed_instance_idx = -1;
    if ( g_gui ) g_gui->showMembrowserCharInserter = true;
}


extern "C" void membrowser_char_inserter_open_for_callback (
    membrowser_char_emit_cb_t cb,
    void *userdata,
    const char *label,
    int owner_instance_idx )
{
    if ( !cb ) return;
    s_target_mode = CI_TARGET_CALLBACK;
    s_target_callback = cb;
    s_target_userdata = userdata;
    s_callback_owner_idx = owner_instance_idx;
    s_closed_instance_idx = -1;
    if ( label && label[0] ) {
        std::snprintf ( s_target_label, sizeof ( s_target_label ), "%s", label );
    } else {
        std::snprintf ( s_target_label, sizeof ( s_target_label ), "%s", _ ( "Pattern buffer" ) );
    }
    if ( g_gui ) g_gui->showMembrowserCharInserter = true;
}


extern "C" void membrowser_char_inserter_instance_closed ( int instance_idx )
{
    if ( instance_idx < 0 ) return;
    const bool cursor_target = ( s_target_mode == CI_TARGET_MB_CURSOR
                                 && s_source_instance_idx == instance_idx );
    const bool callback_target = ( s_target_mode == CI_TARGET_CALLBACK
                                   && s_callback_owner_idx == instance_idx );
    if ( !cursor_target && !callback_target ) return;
    s_closed_instance_idx = instance_idx;
    s_source_instance_idx = -1;
    s_target_callback = NULL;
    s_target_userdata = NULL;
    s_callback_owner_idx = -1;
}


extern "C" bool membrowser_char_inserter_is_attached ( void )
{
    if ( s_closed_instance_idx >= 0 ) return false;
    if ( s_target_mode == CI_TARGET_CALLBACK ) return s_target_callback != NULL;
    return s_source_instance_idx >= 0;
}


extern "C" void membrowser_char_inserter_toggle ( void )
{
    if ( !g_gui ) return;
    g_gui->showMembrowserCharInserter = !g_gui->showMembrowserCharInserter;
}


/**
 * @brief Titulek okna Memory Browseru dané instance ("Memory Browser", "Memory Browser #2" až "#5").
 * @param[out] buf  Výstup.
 * @param      size Velikost @p buf.
 * @param      idx  Index instance (0 = hlavní).
 */
static void ci_instance_title ( char *buf, size_t size, int idx )
{
    if ( idx <= 0 ) {
        std::snprintf ( buf, size, "%s", _ ( "Memory Browser" ) );
    } else {
        std::snprintf ( buf, size, "%s #%d", _ ( "Memory Browser" ), idx + 1 );
    }
}


/**
 * @brief Zjistí cíl Char Inserteru pro tento snímek (dotaz na instanci Memory Browseru).
 * @param[out] t Cíl; vždy vyplněný.
 * @pre UI vlákno.
 */
static void ci_target_query ( st_CI_TARGET *t )
{
    std::memset ( t, 0, sizeof ( *t ) );
    if ( s_closed_instance_idx >= 0 ) {
        t->state = CI_STATE_CLOSED;
        ci_instance_title ( t->target, sizeof ( t->target ), s_closed_instance_idx );
        return;
    }
    if ( s_target_mode == CI_TARGET_CALLBACK ) {
        if ( !s_target_callback ) {
            t->state = CI_STATE_NO_CALLBACK;
            return;
        }
        t->state = CI_STATE_CALLBACK;
        std::snprintf ( t->target, sizeof ( t->target ), "%s", s_target_label );
        t->writable = true;
        return;
    }
    int enc = 0;
    bool ok = false;
    if ( s_source_instance_idx >= 0 ) {
        ok = membrowser_window_get_cursor_info ( s_source_instance_idx, &t->cursor, &t->writable, &enc, t->region,
                                                 ( unsigned long ) sizeof ( t->region ) );
    }
    if ( !ok ) {
        t->state = CI_STATE_NO_TARGET;
        t->writable = false;
        return;
    }
    t->state = CI_STATE_CURSOR;
    ci_instance_title ( t->target, sizeof ( t->target ), s_source_instance_idx );
    if ( !t->region[0] ) std::snprintf ( t->region, sizeof ( t->region ), "?" );
}


/**
 * @brief Jedna dvojice karty cíle: jméno malým písmem vedlejší barvou, pod ním hodnota.
 * @param name  Přeložené jméno.
 * @param value Hodnota.
 * @param mono  true = hodnota neproporcionálním písmem.
 * @pre Uvnitř okna; kurzor na místě dvojice.
 * @post Poslední položkou ImGui je skupina dvojice.
 */
static void ci_card_field ( const char *name, const char *value, bool mono )
{
    ImGui::BeginGroup ( );
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    ImGui::PushStyleColor ( ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4 ( ui_col ( UI_COL_TEXT_SECONDARY ) ) );
    ImGui::TextUnformatted ( name );
    ImGui::PopStyleColor ( );
    ImGui::PopFont ( );
    if ( mono ) {
        UiMonoFontScope m;
        ImGui::TextUnformatted ( value );
    } else {
        ImGui::TextUnformatted ( value );
    }
    ImGui::EndGroup ( );
}


/**
 * @brief Štítek stavu karty: ikona a text v barvě stavu, svisle vystředěný na výšku @p h.
 * @param icon  Kód ikony (ICON_LC_*).
 * @param text  Přeložený text.
 * @param col   Barva (token UI_COL_*).
 * @param x     Levý okraj štítku v souřadnicích obrazovky.
 * @param y     Horní okraj oblasti.
 * @param h     Výška oblasti, ve které se štítek vystředí.
 * @post Poslední položkou ImGui je štítek (pro bublinu).
 */
static void ci_card_badge ( const char *icon, const char *text, ImU32 col, float x, float y, float h )
{
    const float is = ui_px ( UI_ICON_SIZE );
    const float gap = ui_px ( UI_ROW_GAP * 0.5f );
    const ImVec2 ts = ImGui::CalcTextSize ( text );
    const float w = is + gap + ts.x;
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    const ImVec2 p ( floorf ( x ), floorf ( y + ( h - is ) * 0.5f ) );
    ImGui::SetCursorScreenPos ( ImVec2 ( p.x, y ) );
    ImGui::Dummy ( ImVec2 ( w, h ) );
    if ( !ui_draw_icon ( dl, p, is, icon, ui_col ( col ) ) ) dl->AddText ( p, ui_col ( col ), "*" );
    dl->AddText ( ImVec2 ( p.x + is + gap, floorf ( y + ( h - ts.y ) * 0.5f ) ), ui_col ( col ), text );
}

/**
 * @brief Šířka štítku stavu karty (ikona, mezera, text).
 * @param text Přeložený text.
 * @return Šířka v pixelech.
 */
static float ci_card_badge_width ( const char *text )
{
    return ui_px ( UI_ICON_SIZE ) + ui_px ( UI_ROW_GAP * 0.5f ) + ImGui::CalcTextSize ( text ).x;
}


/**
 * @brief Karta cíle přes šířku obsahu okna.
 *
 * S cílem: dvojice Target, Cursor (jen režim kurzoru), Region (jen režim
 * kurzoru) a vpravo štítek stavu (Read only se zámkem, Edit is on); štítek,
 * který se vedle dvojic nevejde, přejde na další řádek karty. Bez cíle jedna
 * věta: cíl zanikl (červeně), chybí (jantarově).
 *
 * @param t Cíl tohoto snímku.
 */
static void ci_render_card ( const st_CI_TARGET *t )
{
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    const float pad_x = ui_px ( UI_RECORD_STRIP_PAD_X );
    const float pad_y = ui_px ( UI_ROW_GAP * 0.75f );
    const ImVec2 p0 = ImGui::GetCursorScreenPos ( );
    const float w = ImGui::GetContentRegionAvail ( ).x;
    const float right = p0.x + w - pad_x;

    dl->ChannelsSplit ( 2 );
    dl->ChannelsSetCurrent ( 1 );
    ImGui::SetCursorScreenPos ( ImVec2 ( p0.x + pad_x, p0.y + pad_y ) );
    ImGui::PushTextWrapPos ( right );

    float bottom = 0.0f;
    if ( t->state == CI_STATE_CLOSED || t->state == CI_STATE_NO_TARGET || t->state == CI_STATE_NO_CALLBACK ) {
        ImU32 col = ui_col ( UI_COL_AMBER );
        char msg[192];
        if ( t->state == CI_STATE_CLOSED ) {
            col = ui_col ( UI_COL_RED_TEXT );
            std::snprintf ( msg, sizeof ( msg ), _ ( "Target window closed: %s" ), t->target );
        } else if ( t->state == CI_STATE_NO_TARGET ) {
            std::snprintf ( msg, sizeof ( msg ), "%s", _ ( "No target: open a Memory Browser and right-click in hex/ASCII column" ) );
        } else {
            std::snprintf ( msg, sizeof ( msg ), "%s", _ ( "No target callback set" ) );
        }
        ImGui::PushStyleColor ( ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4 ( col ) );
        ImGui::TextWrapped ( "%s", msg );
        ImGui::PopStyleColor ( );
        if ( t->state == CI_STATE_CLOSED ) ui_test_mark ( "ci.target_closed" );
        else ui_test_mark ( "ci.no_target" );
        bottom = ImGui::GetItemRectMax ( ).y;
    } else {
        const float gap = ui_px ( UI_GROUP_GAP * 1.5f );
        ci_card_field ( _ ( "Target" ), t->target, false );
        ui_test_mark ( "ci.target" );
        float row_top = ImGui::GetItemRectMin ( ).y;
        float row_h = ImGui::GetItemRectSize ( ).y;
        float x_end = ImGui::GetItemRectMax ( ).x;
        if ( t->state == CI_STATE_CURSOR ) {
            char cur[16];
            std::snprintf ( cur, sizeof ( cur ), "0x%04X", ( unsigned ) t->cursor );
            ImGui::SameLine ( 0.0f, gap );
            ci_card_field ( _ ( "Cursor" ), cur, true );
            ImGui::SameLine ( 0.0f, gap );
            ci_card_field ( _ ( "Region" ), t->region, false );
            x_end = ImGui::GetItemRectMax ( ).x;
        }
        bottom = row_top + row_h;
        if ( t->state == CI_STATE_CURSOR ) {
            const char *badge = t->writable ? _ ( "Edit is on" ) : _ ( "Read only" );
            const float bw = ci_card_badge_width ( badge );
            float bx = right - bw;
            float by = row_top;
            if ( bx < x_end + gap ) {
                /* vedle dvojic se nevejde: další řádek karty, zarovnaný vlevo */
                bx = p0.x + pad_x;
                by = bottom + ui_px ( UI_ROW_GAP * 0.5f );
                bottom = by + row_h;
            }
            if ( t->writable ) {
                ci_card_badge ( ICON_LC_PENCIL, badge, UI_COL_GREEN_TEXT, bx, by, row_h );
                ui_tooltip ( _ ( "Clicking a character writes it at the cursor of the Memory Browser and moves the cursor on." ) );
            } else {
                ci_card_badge ( ICON_LC_LOCK, badge, UI_COL_RED_TEXT, bx, by, row_h );
                ui_tooltip ( _ ( "Nothing is written: the region is read-only or Edit is off in the Memory Browser." ) );
            }
            ui_test_mark ( t->writable ? "ci.writable" : "ci.readonly" );
        }
    }
    ImGui::PopTextWrapPos ( );

    const float h = ( bottom - p0.y ) + pad_y;
    dl->ChannelsSetCurrent ( 0 );
    dl->AddRectFilled ( p0, ImVec2 ( p0.x + w, p0.y + h ), ui_col ( UI_COL_CARD ), ui_px ( UI_RADIUS_CARD ) );
    dl->AddRect ( p0, ImVec2 ( p0.x + w, p0.y + h ), ui_col ( UI_COL_BORDER ), ui_px ( UI_RADIUS_CARD ), 0, ui_border_px ( ) );
    dl->ChannelsMerge ( );
    ImGui::SetCursorScreenPos ( p0 );
    ImGui::Dummy ( ImVec2 ( w, h ) );
}


/**
 * @brief Mřížka 16 x 16 se záhlavími sloupců (0 až F) a řádků (0_ až F_).
 *
 * Buňka je čtverec, který roste s oknem (nejméně CI_CELL_MIN, nejvýš
 * CI_CELL_MAX logických px), s mezerou CI_CELL_GAP. Glyf se kreslí
 * základním písmem (má českou diakritiku pro KOI8-CS i glyfy CG-ROM
 * v PUA pro záložky ASCII EU a JP). Buňka pod myší (nebo s fokusem
 * klávesnice) má podklad UI_COL_SELECTED a akcentní obrys. Klik (nebo
 * Enter / mezerník při fokusu) zapíše kód znaku do cíle, je-li zapisovatelný.
 *
 * @param encoding_id  Kódování zvolené záložky.
 * @param write_enabled Cíl přijímá zápis.
 * @param avail_h      Výška, kterou mřížka smí zabrat (bez stavového řádku).
 * @return Kód znaku pod myší nebo s fokusem; -1 = žádný.
 */
static int ci_render_grid ( int encoding_id, bool write_enabled, float avail_h )
{
    const float gap = ui_px ( CI_CELL_GAP );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    const ImVec2 origin = ImGui::GetCursorScreenPos ( );
    const float avail_w = ImGui::GetContentRegionAvail ( ).x;

    /* záhlaví malým neproporcionálním písmem */
    ImGui::PushFont ( ui_font_mono ( ), UI_FONT_SMALL );
    const ImVec2 hdr_ts = ImGui::CalcTextSize ( "F_" );
    ImGui::PopFont ( );
    const float row_hdr_w = hdr_ts.x + ui_px ( UI_ROW_GAP );
    const float col_hdr_h = hdr_ts.y + ui_px ( UI_ROW_GAP * 0.5f );

    float cell_w = ( avail_w - row_hdr_w - 15.0f * gap ) / 16.0f;
    float cell_h = ( avail_h - col_hdr_h - 15.0f * gap ) / 16.0f;
    float cell = floorf ( cell_w < cell_h ? cell_w : cell_h );
    if ( cell < ui_px ( CI_CELL_MIN ) ) cell = floorf ( ui_px ( CI_CELL_MIN ) );
    if ( cell > ui_px ( CI_CELL_MAX ) ) cell = floorf ( ui_px ( CI_CELL_MAX ) );
    const float step = cell + gap;
    const ImVec2 cells0 ( floorf ( origin.x + row_hdr_w ), floorf ( origin.y + col_hdr_h ) );
    const float grid_w = row_hdr_w + 16.0f * cell + 15.0f * gap;
    const float grid_h = col_hdr_h + 16.0f * cell + 15.0f * gap;

    /* záhlaví sloupců a řádků */
    ImGui::PushFont ( ui_font_mono ( ), UI_FONT_SMALL );
    const ImU32 hdr_col = ui_col ( UI_COL_TEXT_SECONDARY );
    for ( int c = 0; c < 16; c++ ) {
        char h[4];
        std::snprintf ( h, sizeof ( h ), "%X", c );
        const float tw = ImGui::CalcTextSize ( h ).x;
        dl->AddText ( ImVec2 ( floorf ( cells0.x + c * step + ( cell - tw ) * 0.5f ), origin.y ), hdr_col, h );
    }
    for ( int r = 0; r < 16; r++ ) {
        char h[4];
        std::snprintf ( h, sizeof ( h ), "%X_", r );
        dl->AddText ( ImVec2 ( origin.x, floorf ( cells0.y + r * step + ( cell - hdr_ts.y ) * 0.5f ) ), hdr_col, h );
    }
    ImGui::PopFont ( );

    int hovered = -1;
    const float radius = ui_px ( 3.0f );
    ImGui::PushID ( "ci_grid" );
    for ( int r = 0; r < 16; r++ ) {
        for ( int c = 0; c < 16; c++ ) {
            const uint8_t b = ( uint8_t ) ( ( r << 4 ) | c );
            const ImVec2 p ( cells0.x + c * step, cells0.y + r * step );
            const ImVec2 q ( p.x + cell, p.y + cell );
            ImGui::SetCursorScreenPos ( p );
            ImGui::PushID ( b );
            const bool clicked = ImGui::InvisibleButton ( "##c", ImVec2 ( cell, cell ) );
            const bool hot = ImGui::IsItemHovered ( ) || ImGui::IsItemFocused ( );
            ImGui::PopID ( );
            if ( b == 0x41 ) ui_test_mark ( "ci.cell_41" );
            if ( hot ) hovered = b;

            dl->AddRectFilled ( p, q, ui_col ( hot ? UI_COL_SELECTED : UI_COL_CARD ), radius );
            dl->AddRect ( p, q, ui_col ( hot ? UI_COL_ACCENT : UI_COL_BORDER ), radius, 0, ui_border_px ( ) );
            const char *glyph = membrowser_encoding_byte_to_utf8 ( b, encoding_id );
            if ( glyph && glyph[0] ) {
                const ImVec2 ts = ImGui::CalcTextSize ( glyph );
                dl->AddText ( ImVec2 ( floorf ( p.x + ( cell - ts.x ) * 0.5f ), floorf ( p.y + ( cell - ts.y ) * 0.5f ) ),
                              ui_col ( UI_COL_TEXT ), glyph );
            }

            if ( clicked && write_enabled ) {
                if ( s_target_mode == CI_TARGET_CALLBACK ) {
                    if ( s_target_callback ) s_target_callback ( b, s_target_userdata );
                } else {
                    membrowser_window_write_byte_at_cursor ( s_source_instance_idx, b );
                }
            }
        }
    }
    ImGui::PopID ( );

    /* plocha mřížky jako jedna položka toku (tlačítka buněk ji jen překrývají) */
    ImGui::SetCursorScreenPos ( origin );
    ImGui::Dummy ( ImVec2 ( grid_w, grid_h ) );
    ui_test_mark ( "ci.grid" );
    return hovered;
}


extern "C" void membrowser_char_inserter_render ( void )
{
    if ( !g_gui || !g_gui->showMembrowserCharInserter ) return;
    bool *p_open = &g_gui->showMembrowserCharInserter;

    const st_UI_WINDOW_SPEC spec = { _ ( "Char Inserter" ), "mb_char_inserter", CI_WIN_W, CI_WIN_H, CI_WIN_MIN_W, CI_WIN_MIN_H,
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

    st_CI_TARGET t;
    ci_target_query ( &t );
    ci_render_card ( &t );

    const char *labels[3];
    for ( int i = 0; i < 3; i++ ) labels[i] = _L ( CHAR_INSERTER_TAB_LABELS[i] );
    s_active_tab = ui_tabs_bar ( CI_TABS_ID, labels, 3 );
    if ( s_active_tab < 0 || s_active_tab > 2 ) s_active_tab = 0;

    const float avail_h = ImGui::GetContentRegionAvail ( ).y - ui_statusline_height ( );
    const int hovered = ci_render_grid ( CHAR_INSERTER_TAB_ENCODINGS[s_active_tab], t.writable, avail_h );

    /* stavový řádek: kód znaku pod myší, vpravo co klik udělá */
    char left[64] = "";
    if ( hovered >= 0 ) {
        const char *glyph = membrowser_encoding_byte_to_utf8 ( ( uint8_t ) hovered, CHAR_INSERTER_TAB_ENCODINGS[s_active_tab] );
        std::snprintf ( left, sizeof ( left ), "0x%02X  '%s'  %d", ( unsigned ) hovered, ( glyph && glyph[0] ) ? glyph : ".", hovered );
    }
    const char *right;
    if ( !t.writable ) right = _ ( "Nothing is written" );
    else if ( t.state == CI_STATE_CALLBACK ) right = _ ( "Click to add the character to the target" );
    else right = _ ( "Click to write at the cursor" );
    /* ui_statusline() leží u spodního okraje obsahu sám */
    ui_statusline ( left, false, right );

    ui_window_end ( );
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
