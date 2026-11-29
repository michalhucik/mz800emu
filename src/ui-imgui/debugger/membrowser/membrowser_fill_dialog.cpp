/**
 * @file membrowser_fill_dialog.cpp
 * @brief Fill dialog ImGui modal + undo/redo dispatch - implementace.
 *
 * Pending request flow:
 *   1. Edit > Fill at Cursor... nebo nabídka řádku → request_open(instance,
 *      kind, sub_id, addr, velikost regionu, jméno regionu)
 *   2. Při příštím membrowser_fill_dialog_render téže instance zavolá
 *      ImGui::OpenPopup (modál patří instanci, středí se nad jejím oknem)
 *   3. Modál (ui_form, patička Cancel / Apply) sbírá režim, délku (nejvýš
 *      do konce regionu), vzor, hodnotu, semínko; Enter = Apply, Esc = Cancel
 *   4. Apply → read before → membrowser_fill_apply → zápis se zpětným
 *      čtením (membrowser_hexview_write_verified()) → membrowser_undo_push,
 *      jen když se něco zapsalo → hláška ve stavovém řádku instance
 *      (paměť jen pro čtení = chyba nebo varování, ne "N bytes written")
 *
 * Undo/redo flow:
 *   1. Ctrl+Z → do_undo: pop undo → push redo (= current bytes) → write back
 *   2. Ctrl+Y → do_redo: symetrické (pop redo → push undo → write)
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
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "membrowser_fill_dialog.h"
#include "membrowser_fill.h"
#include "membrowser_undo.h"
/* Edit semantics: po fill / undo / redo označit byte range jako
 * "recently edited" pro vizuální badge v hex view. */
#include "membrowser_edited.h"
#include "membrowser_hexview.h"
#include "membrowser_status.h"

#include "libs/imgui/imgui.h"
#include "i18n.h"

#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cstdlib>
#include <ctime>


/* ------------------------------------------------------------------------- */
/* Žádost a stav modálu. Modál patří instanci, která o něj požádala: kreslí
 * ho jen její okno (nad ním se středí) a výplň jde přes backend jejího
 * regionu. Dřív žádost spotřebovala první kreslená instance snímku a výplň
 * šla do regionu té instance. */

/** @brief Největší délka výplně v bajtech (16 MB, velikost největšího regionu). */
#define MB_FILL_MAX_LEN ( 16u * 1024u * 1024u )

static bool      s_pending_open = false;
static int       s_pending_owner = -1;
static int       s_pending_region_kind = 0;
static int       s_pending_region_sub_id = 0;
static uint64_t  s_pending_start_offset = 0;
static uint64_t  s_pending_region_size = 0;
static char      s_pending_region_name[64] = "";

/* Stav modálu (drží se mezi frame dokud uživatel modal nezavře). */
static bool      s_dialog_active = false;
static int       s_dialog_owner = -1;          /**< Instance, která modál kreslí; -1 = žádná. */
static int       s_dialog_region_kind = 0;
static int       s_dialog_region_sub_id = 0;
static uint64_t  s_dialog_start_offset = 0;
static uint64_t  s_dialog_region_size = 0;     /**< Velikost regionu (strop délky do konce regionu). */
static char      s_dialog_region_name[64] = "";
static int       s_dialog_mode = MB_FILL_MODE_ZERO;
static unsigned  s_dialog_length = 16;
static int       s_dialog_increment_start = 0;
static unsigned  s_dialog_random_seed = 0;
static char      s_dialog_pattern_input[256] = "";
static char      s_dialog_error[160] = "";     /**< Chyba vzoru v patičce modálu; prázdná = žádná. */
static int       s_dialog_center_frames = 0;   /**< Snímky s vnucenou polohou modálu (ui_modal_center_next()). */

/* Jména módů výplně do katalogu překladů (membrowser_fill_mode_name() v C
 * modulu bez i18n vrací tytéž anglické texty; pořadí podle en_MB_FILL_MODE). */
static const char *const k_fill_mode_msgids[MB_FILL_MODE__COUNT] = {
    N_( "Zeros (0x00)" ), N_( "Ones (0xFF)" ), N_( "Ramp (00 01 02 ...)" ),
    N_( "Random" ), N_( "Pattern (hex)" ), N_( "Increment from value" )
};

/**
 * @brief Nastaví hlášku výplně, undo nebo redo ve stavovém řádku instance (printf-style).
 *
 * Hláška platí MEMBROWSER_STATUS_MESSAGE_SECONDS (V175: dřív zůstala do
 * konce běhu) a nahradí starší hlášku instance (i chybu editace hex
 * pohledu); patří jen instanci, ve které akce proběhla (dřív byla společná
 * všem instancím).
 *
 * @param instance_idx Index instance; mimo rozsah = hláška se zahodí.
 * @param tone         Barva hlášky (UI_STATUS_OK, UI_STATUS_WARN, UI_STATUS_ERROR).
 * @param fmt          Formát printf.
 * @pre Uvnitř kontextu ImGui (čas hlášky).
 */
static void set_status ( int instance_idx, en_UI_STATUS tone, const char *fmt, ... )
{
    char buf[MEMBROWSER_STATUS_TEXT_MAX];
    va_list ap;
    va_start ( ap, fmt );
    std::vsnprintf ( buf, sizeof ( buf ), fmt, ap );
    va_end ( ap );
    membrowser_status_set ( instance_idx, MB_STATUS_SRC_FILL, tone, buf );
}


extern "C" void membrowser_fill_dialog_request_open ( int instance_idx, int region_kind, int region_sub_id,
                                                       uint64_t start_offset, uint64_t region_size, const char *region_name )
{
    s_pending_open = true;
    s_pending_owner = instance_idx;
    s_pending_region_kind = region_kind;
    s_pending_region_sub_id = region_sub_id;
    s_pending_start_offset = start_offset;
    s_pending_region_size = region_size;
    std::snprintf ( s_pending_region_name, sizeof ( s_pending_region_name ), "%s", region_name ? region_name : "" );
}


extern "C" void membrowser_fill_dialog_instance_closed ( int instance_idx )
{
    if ( s_pending_owner == instance_idx ) s_pending_open = false;
    if ( s_dialog_owner == instance_idx ) {
        /* modál zavřené instance se už nekreslí; ImGui ho zavře sám, stav se uvolní */
        s_dialog_active = false;
        s_dialog_owner = -1;
    }
}


/**
 * @brief Počet hex číslic adresy regionu dané velikosti (jako hex pohled).
 * @param total Velikost regionu.
 * @return 4, 6 nebo 8.
 */
static int fill_addr_digits ( uint64_t total )
{
    if ( total <= 0x10000ULL ) return 4;
    if ( total <= 0x1000000ULL ) return 6;
    return 8;
}


/**
 * @brief Vykoná samotnou fill operaci - čtení před zápisem, apply, zápis se zpětným čtením, undo snapshot.
 *
 * Hláška ve stavovém řádku instance: "Fill: N bytes written" (OK), při
 * bajtech, které paměť nepřijala (ROM a podobně v regionu Logical Z80,
 * membrowser_hexview_write_verified()), varování "N of M bytes written",
 * a když se nezměnil žádný bajt, chyba bez úrovně undo a bez značek
 * upravených bajtů.
 *
 * @param be            Backend regionu (read_bytes a write_bytes).
 * @param region_kind   Druh regionu (klíč undo a značek).
 * @param region_sub_id Podčíslo regionu.
 * @param offset        Začátek výplně v regionu.
 * @param length        Délka výplně v bajtech.
 * @param params        Režim a hodnoty výplně.
 * @param instance_idx  Instance (hláška, značky upravených bajtů).
 * @return 0 OK (i částečný zápis), jinak chybový kód: -1 bez backendu, -2 bez zápisu (jen pro čtení),
 *         -3 nulová délka, -4 paměť, -5 krátké čtení, -6 neplatné parametry, -7 chyba zápisu,
 *         -8 paměť nepřijala žádný bajt.
 * @pre UI vlákno, uvnitř kontextu ImGui (čas hlášky).
 */
static int do_apply_fill ( const st_HEX_VIEW_BACKEND *be,
                            int region_kind, int region_sub_id,
                            uint64_t offset, uint32_t length,
                            const st_MB_FILL_PARAMS *params,
                            int instance_idx )
{
    if ( !be || !be->read_bytes ) {
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Fill failed: no backend" ) );
        return -1;
    }
    if ( !be->write_bytes ) {
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Fill failed: region is read-only or Edit toggle is OFF" ) );
        return -2;
    }
    if ( length == 0 ) {
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Fill failed: length is zero" ) );
        return -3;
    }

    uint8_t *before = ( uint8_t * ) std::malloc ( length );
    uint8_t *after = ( uint8_t * ) std::malloc ( length );
    if ( !before || !after ) {
        std::free ( before );
        std::free ( after );
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Fill failed: out of memory" ) );
        return -4;
    }

    int got = be->read_bytes ( be->ctx, offset, before, length );
    if ( got < 0 || ( uint32_t ) got != length ) {
        std::free ( before );
        std::free ( after );
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Fill failed: read before write returned short" ) );
        return -5;
    }

    int frv = membrowser_fill_apply ( params, after, length );
    if ( frv != 0 ) {
        std::free ( before );
        std::free ( after );
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Fill failed: invalid parameters" ) );
        return -6;
    }

    uint8_t *now = ( uint8_t * ) std::malloc ( length );
    if ( !now ) {
        std::free ( before );
        std::free ( after );
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Fill failed: out of memory" ) );
        return -4;
    }

    /* Zápis se zpětným čtením: region Logical Z80 píše přes sběrnici a ROM
     * (nebo nepřipojená adresa) bajty zahodí, jádro přesto vrátí počet
     * odeslaných bajtů. Dřív výplň do ROM hlásila "N bytes written", podtrhla
     * bajty a přidala úroveň undo, ačkoli se nic nezměnilo (S6 Z3). */
    uint32_t rejected = 0;
    uint64_t first_rejected = offset;
    int wrv = membrowser_hexview_write_verified ( be, offset, after, before, length, now, &rejected, &first_rejected );
    bool changed = false;
    for ( uint32_t i = 0; i < length && !changed; i++ ) changed = ( now[i] != before[i] );

    if ( wrv < 0 ) {
        std::free ( before );
        std::free ( after );
        std::free ( now );
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Fill failed: backend write returned error" ) );
        return -7;
    }

    const uint64_t total = be->total_size ? be->total_size ( be->ctx ) : 0;
    if ( rejected > 0 && !changed ) {
        /* nic se nezměnilo: bez undo a bez značek upravených bajtů */
        std::free ( before );
        std::free ( after );
        std::free ( now );
        set_status ( instance_idx, UI_STATUS_ERROR, _( "Fill failed: 0x%0*X is read-only memory, nothing written" ),
                     fill_addr_digits ( total ), ( unsigned ) first_rejected );
        return -8;
    }

    /* Undo push - po zápisu, jen když se něco zapsalo. Pokud selže (too large),
     * pokračujeme, ale uživatel se dozví, že undo nebude k dispozici. */
    int upr = membrowser_undo_push ( region_kind, region_sub_id,
                                      offset, before, length );

    /* V1.5+: po úspěšném fill označit range jako recently edited s
     * originals=before (pre-fill hodnoty pro session-original tracking),
     * pak check_unmark s obsahem po zápisu (bajty, které mají původní
     * hodnotu - shodou okolností, nebo je paměť nepřijala - badge nemají). */
    if ( instance_idx >= 0 ) {
        membrowser_edited_mark_range ( instance_idx, region_kind, region_sub_id,
                                        ( uint32_t ) offset, length, before );
        membrowser_edited_check_unmark_range ( instance_idx, region_kind,
                                                region_sub_id,
                                                ( uint32_t ) offset, length,
                                                now );
    }

    std::free ( before );
    std::free ( after );
    std::free ( now );

    if ( rejected > 0 ) {
        set_status ( instance_idx, UI_STATUS_WARN, _( "Fill: %u of %u bytes written, %u bytes are read-only memory" ),
                     ( unsigned ) ( length - rejected ), ( unsigned ) length, ( unsigned ) rejected );
    } else if ( upr != 0 ) {
        set_status ( instance_idx, UI_STATUS_WARN, _( "Fill: %u bytes written (undo unavailable - too large)" ),
                     ( unsigned ) length );
    } else {
        set_status ( instance_idx, UI_STATUS_OK, _( "Fill: %u bytes written, undo level available" ),
                     ( unsigned ) length );
    }
    return 0;
}


/**
 * @brief Provede výplň podle voleb modálu (po Apply nebo Enter).
 *
 * Vzor se ověří; chyba vzoru zůstane v patičce a modál se nezavře.
 *
 * @param be           Backend regionu instance.
 * @param instance_idx Instance (hláška, značky upravených bajtů).
 * @return true = modál se má zavřít (výplň proběhla nebo selhala jinak než chybou vzoru).
 */
static bool fill_dialog_apply ( const st_HEX_VIEW_BACKEND *be, int instance_idx )
{
    st_MB_FILL_PARAMS p;
    std::memset ( &p, 0, sizeof ( p ) );
    p.mode = s_dialog_mode;
    p.fixed_value = ( uint8_t ) ( s_dialog_increment_start & 0xFF );
    p.random_seed = s_dialog_random_seed;
    if ( s_dialog_mode == MB_FILL_MODE_PATTERN ) {
        const int prv = membrowser_fill_parse_pattern ( s_dialog_pattern_input, p.pattern, MB_FILL_PATTERN_MAX_BYTES, &p.pattern_len );
        if ( prv == -1 ) {
            std::snprintf ( s_dialog_error, sizeof ( s_dialog_error ), "%s", _( "Fill failed: pattern syntax error" ) );
            return false;
        }
        if ( prv == -2 ) {
            std::snprintf ( s_dialog_error, sizeof ( s_dialog_error ), "%s", _( "Fill failed: pattern too long (max 64 bytes)" ) );
            return false;
        }
        if ( p.pattern_len == 0 ) {
            std::snprintf ( s_dialog_error, sizeof ( s_dialog_error ), "%s", _( "Fill failed: pattern is empty" ) );
            return false;
        }
    }
    ( void ) do_apply_fill ( be, s_dialog_region_kind, s_dialog_region_sub_id, s_dialog_start_offset, ( uint32_t ) s_dialog_length, &p,
                             instance_idx );
    return true;
}


extern "C" void membrowser_fill_dialog_render ( const st_HEX_VIEW_BACKEND *be, int instance_idx )
{
    /* žádost otevírá jen instance, která o ni požádala */
    if ( s_pending_open && s_pending_owner == instance_idx ) {
        s_dialog_active = true;
        s_dialog_owner = instance_idx;
        s_dialog_region_kind = s_pending_region_kind;
        s_dialog_region_sub_id = s_pending_region_sub_id;
        s_dialog_start_offset = s_pending_start_offset;
        s_dialog_region_size = s_pending_region_size;
        std::snprintf ( s_dialog_region_name, sizeof ( s_dialog_region_name ), "%s", s_pending_region_name );
        /* rozumné výchozí hodnoty při každém otevření */
        s_dialog_mode = MB_FILL_MODE_ZERO;
        s_dialog_length = 16;
        s_dialog_increment_start = 0;
        s_dialog_random_seed = ( unsigned ) std::time ( NULL );
        s_dialog_pattern_input[0] = '\0';
        s_dialog_error[0] = '\0';
        s_pending_open = false;
        s_dialog_center_frames = UI_MODAL_RECENTER_FRAMES;
        ImGui::OpenPopup ( "###mb_fill_dialog" );
    }
    if ( !s_dialog_active || s_dialog_owner != instance_idx ) return;

    /* délka nejvýš do konce regionu a nejvýš 16 MB (dřív větší délka tiše oříznutá na 16 MB a výplň za koncem regionu selhala) */
    uint64_t room = ( s_dialog_region_size > s_dialog_start_offset ) ? s_dialog_region_size - s_dialog_start_offset : 1u;
    if ( room > MB_FILL_MAX_LEN ) room = MB_FILL_MAX_LEN;
    const unsigned max_len = ( unsigned ) room;
    if ( s_dialog_length < 1 ) s_dialog_length = 1;
    if ( s_dialog_length > max_len ) s_dialog_length = max_len;

    char title[96];
    std::snprintf ( title, sizeof ( title ), "%s###mb_fill_dialog", _( "Fill Memory" ) );
    ui_modal_center_next ( &s_dialog_center_frames );
    ImGui::PushStyleVar ( ImGuiStyleVar_WindowPadding, ImVec2 ( ui_px ( UI_WINDOW_PAD ), ui_px ( UI_WINDOW_PAD ) ) );
    if ( !ImGui::BeginPopupModal ( title, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings ) ) {
        ImGui::PopStyleVar ( );
        /* modál zavřel někdo jiný (ImGui): stav uvolnit */
        s_dialog_active = false;
        s_dialog_owner = -1;
        return;
    }
    ui_layout_push ( );
    bool close = false;

    const char *mode_names[MB_FILL_MODE__COUNT];
    for ( int i = 0; i < MB_FILL_MODE__COUNT; i++ ) mode_names[i] = _( k_fill_mode_msgids[i] );
    const char *labels[5] = { _( "Region" ), _( "Start" ), _( "Mode" ), _( "Length" ), _( "Start value" ) };
    const char *extra_label = labels[4];
    if ( s_dialog_mode == MB_FILL_MODE_RANDOM ) extra_label = _( "Random seed" );
    else if ( s_dialog_mode == MB_FILL_MODE_PATTERN ) extra_label = _( "Pattern (hex)" );
    const char *form_labels[5] = { labels[0], labels[1], labels[2], labels[3], extra_label };
    const float mode_w = ui_combo_fit_width ( mode_names, MB_FILL_MODE__COUNT );
    const float control_w = ( mode_w > ui_px ( 240.0f ) ) ? mode_w : ui_px ( 240.0f );
    ImGui::Dummy ( ImVec2 ( ui_px ( ui_form_fit_window_width ( 0.0f, form_labels, 5, control_w ) - 2.0f * UI_WINDOW_PAD ), 0.0f ) );
    ui_form_set_next_control_need ( control_w );
    if ( ui_form_begin ( "mb_fill_form", form_labels, 5 ) ) {
        ui_form_row ( labels[0] );
        ImGui::TextUnformatted ( s_dialog_region_name[0] ? s_dialog_region_name : "?" );
        ui_form_row ( labels[1] );
        {
            char start[32];
            std::snprintf ( start, sizeof ( start ), "0x%0*llX", fill_addr_digits ( s_dialog_region_size ),
                            ( unsigned long long ) s_dialog_start_offset );
            UiMonoFontScope mono;
            ImGui::TextUnformatted ( start );
        }
        ui_form_row ( labels[2] );
        int mode = s_dialog_mode;
        if ( ui_combo ( "##mb_fill_mode", &mode, mode_names, MB_FILL_MODE__COUNT ) ) {
            s_dialog_mode = mode;
            s_dialog_error[0] = '\0';
        }
        ui_test_mark ( "mb.fill_mode" );
        ui_form_row ( labels[3] );
        ui_dec_field ( "mb_fill_len", &s_dialog_length, max_len );
        ui_test_mark ( "mb.fill_len" );
        char hint[96];
        std::snprintf ( hint, sizeof ( hint ), _( "1 to %u bytes (to the end of the region, at most 16 MB)" ), max_len );
        ui_form_hint ( hint );
        if ( s_dialog_mode == MB_FILL_MODE_INCREMENT ) {
            ui_form_row ( extra_label );
            ui_stepper_int ( "##mb_fill_start", &s_dialog_increment_start, 0, 255, 1, NULL );
        } else if ( s_dialog_mode == MB_FILL_MODE_RANDOM ) {
            ui_form_row ( extra_label );
            ui_dec_field ( "mb_fill_seed", &s_dialog_random_seed, 0xFFFFFFFFu );
        } else if ( s_dialog_mode == MB_FILL_MODE_PATTERN ) {
            ui_form_row ( extra_label );
            {
                UiMonoFontScope mono;
                if ( ImGui::InputText ( "##mb_fill_pattern", s_dialog_pattern_input, sizeof ( s_dialog_pattern_input ) ) ) {
                    s_dialog_error[0] = '\0';
                }
            }
            ui_form_hint ( _( "Example: \"AA BB CC\" or \"DEADBEEF\" - max 64 bytes" ) );
        }
        ui_form_end ( );
    }

    const char *cancel_lbl = _L ( "Cancel##mb_fill_cancel" );
    const char *ok_lbl = _L ( "Apply##mb_fill_apply" );
    const char *buttons[2] = { cancel_lbl, ok_lbl };
    ui_dialog_footer_begin_error ( s_dialog_error, buttons, 2 );
    if ( ui_dialog_footer_button ( cancel_lbl, UI_BUTTON_DEFAULT ) ) close = true;
    ui_test_mark ( "mb.fill_cancel" );
    const bool ok = ui_dialog_footer_button ( ok_lbl, UI_BUTTON_PRIMARY );
    ui_test_mark ( "mb.fill_ok" );
    ui_dialog_footer_end ( );
    if ( ok && !close && fill_dialog_apply ( be, instance_idx ) ) close = true;
    if ( !close && ImGui::IsKeyPressed ( ImGuiKey_Escape, false ) && !ImGui::IsAnyItemActive ( ) ) close = true;
    ui_layout_pop ( );
    if ( close ) {
        /* Enter nebo Esc, které modál vyřídily, nedostane okno pod ním (Esc by vypnul Edit nebo zavřel okno) */
        ui_modal_consume_keys ( );
        s_dialog_active = false;
        s_dialog_owner = -1;
        ImGui::CloseCurrentPopup ( );
    }
    ImGui::EndPopup ( );
    ImGui::PopStyleVar ( );
}


extern "C" bool membrowser_fill_dialog_do_undo ( const st_HEX_VIEW_BACKEND *be,
                                                  int region_kind,
                                                  int region_sub_id,
                                                  int instance_idx )
{
    if ( !be || !be->write_bytes ) {
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Undo failed: region is read-only or Edit toggle is OFF" ) );
        return false;
    }
    st_MB_UNDO_ENTRY e;
    std::memset ( &e, 0, sizeof ( e ) );
    int pr = membrowser_undo_pop ( region_kind, region_sub_id, &e );
    if ( pr != 0 || e.bytes == NULL || e.len == 0 ) {
        set_status ( instance_idx, UI_STATUS_WARN, "%s", _( "Undo: nothing to undo" ) );
        return false;
    }

    /* Snapshot "current bytes" pro redo - read před write. */
    uint8_t *cur = ( uint8_t * ) std::malloc ( e.len );
    if ( cur ) {
        int rg = be->read_bytes ( be->ctx, e.offset, cur, e.len );
        if ( rg == ( int ) e.len ) {
            membrowser_redo_push ( region_kind, region_sub_id,
                                    e.offset, cur, e.len );
        }
        std::free ( cur );
    }

    /* Write undo bytes zpět. */
    int wr = be->write_bytes ( be->ctx, e.offset, e.bytes, e.len );

    if ( wr >= 0 && instance_idx >= 0 ) {
        /* V1.5+: Po úspěšném undo bytes v regionu == e.bytes (= post-undo
         * current state). Voláme check_unmark_range s těmito hodnotami -
         * pokud byte se vrátil na session-original (= stored original_byte
         * v edited entry), badge zmizí. Pokud byte stále liší od originálu
         * (= víc undo levels), badge zůstává.
         *
         * NEVOLÁME mark_range jako dříve - undo nemá důvod přidávat nové
         * marky pro byty, které nikdy nebyly editované (= entry neexistuje
         * → badge nepřibyde). Stávající entries zůstávají s jejich
         * uloženým original_byte. */
        membrowser_edited_check_unmark_range ( instance_idx, region_kind,
                                                region_sub_id,
                                                ( uint32_t ) e.offset, e.len,
                                                e.bytes );
    }

    membrowser_undo_free_entry ( &e );

    if ( wr < 0 ) {
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Undo failed: backend write returned error" ) );
        return false;
    }
    set_status ( instance_idx, UI_STATUS_OK, "%s", _( "Undo: applied" ) );
    return true;
}


extern "C" bool membrowser_fill_dialog_do_redo ( const st_HEX_VIEW_BACKEND *be,
                                                  int region_kind,
                                                  int region_sub_id,
                                                  int instance_idx )
{
    if ( !be || !be->write_bytes ) {
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Redo failed: region is read-only or Edit toggle is OFF" ) );
        return false;
    }
    st_MB_UNDO_ENTRY e;
    std::memset ( &e, 0, sizeof ( e ) );
    int pr = membrowser_redo_pop ( region_kind, region_sub_id, &e );
    if ( pr != 0 || e.bytes == NULL || e.len == 0 ) {
        set_status ( instance_idx, UI_STATUS_WARN, "%s", _( "Redo: nothing to redo" ) );
        return false;
    }

    /* Snapshot "current" (= pre-redo) pro nový undo level + pro mark_range
     * originals (= "pre-redo" hodnoty, typicky session-original po předchozím
     * undo-to-original). */
    uint8_t *pre = ( uint8_t * ) std::malloc ( e.len );
    bool pre_ok = false;
    if ( pre ) {
        int rg = be->read_bytes ( be->ctx, e.offset, pre, e.len );
        if ( rg == ( int ) e.len ) {
            pre_ok = true;
            membrowser_undo_push ( region_kind, region_sub_id,
                                    e.offset, pre, e.len );
        }
    }

    int wr = be->write_bytes ( be->ctx, e.offset, e.bytes, e.len );

    if ( wr >= 0 && instance_idx >= 0 ) {
        /* V1.5+: po redo bytes == e.bytes (post-redo state, typicky
         * "post-edit" hodnoty z doby PŘED undo). Mark range s originals=pre
         * (= pre-redo hodnoty); pokud entry už existuje, original_byte z
         * předchozí mark v session zůstává. Pro nově přidané entries
         * (případ "undo-to-original-unmark + nový redo") se uloží pre-redo
         * jako fallback original.
         *
         * Pak check_unmark s e.bytes - kdyby post-redo náhodou odpovídal
         * uloženému originalu (rare), badge se odebere. */
        membrowser_edited_mark_range ( instance_idx, region_kind, region_sub_id,
                                        ( uint32_t ) e.offset, e.len,
                                        pre_ok ? pre : NULL );
        membrowser_edited_check_unmark_range ( instance_idx, region_kind,
                                                region_sub_id,
                                                ( uint32_t ) e.offset, e.len,
                                                e.bytes );
    }

    std::free ( pre );
    membrowser_undo_free_entry ( &e );

    if ( wr < 0 ) {
        set_status ( instance_idx, UI_STATUS_ERROR, "%s", _( "Redo failed: backend write returned error" ) );
        return false;
    }
    set_status ( instance_idx, UI_STATUS_OK, "%s", _( "Redo: applied" ) );
    return true;
}


extern "C" const char *membrowser_fill_dialog_last_status ( int instance_idx )
{
    return membrowser_status_get_from ( instance_idx, MB_STATUS_SRC_FILL );
}


extern "C" void membrowser_fill_dialog_clear_status ( int instance_idx )
{
    membrowser_status_clear ( instance_idx, MB_STATUS_SRC_FILL );
}


#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
