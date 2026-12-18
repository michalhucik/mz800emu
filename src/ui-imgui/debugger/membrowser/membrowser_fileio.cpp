/**
 * @file membrowser_fileio.cpp
 * @brief Load BIN / Save BIN Memory Browseru - implementace.
 *
 * Použity IGFD (ImGuiFileDialog) - standardní project file chooser,
 * kreslený přes ui_file_dialog_display().
 *
 * Workflow Save (2 kroky):
 *   1. Modál rozsahu (ui_form): Whole region, From, Size; patička Cancel,
 *      Save... (Enter), Esc = Cancel.
 *   2. Souborový dialog - po potvrzení se rozsah bajtů zapíše do .bin.
 *
 * Workflow Load (3 kroky):
 *   1. Souborový dialog - zdrojový soubor (jeho velikost určí výchozí Size).
 *   2. Modál rozsahu: Whole file, To, Size, Source offset; patička Cancel,
 *      Load (Enter), Esc = Cancel.
 *   3. Bajty souboru [src .. src+size] se zapíší do regionu [To .. To+size].
 *
 * Load do regionu jen pro čtení se neotevře vůbec. Load nebere v potaz
 * přepínač Edit (výběr souboru je výslovný souhlas); Save je jen čtení.
 * Dialogy patří instanci, která je otevřela; výsledek a chyby jdou do
 * stavového řádku té instance (membrowser_status). Soubor čtou a zapisují
 * membrowser_fileio_save_bytes(), membrowser_fileio_load_bytes()
 * a membrowser_fileio_file_size(), které volají dialogy i testy.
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
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "membrowser_fileio.h"
#include "membrowser_io.h"
#include "membrowser_status.h"
#include "hex_view_backend.h"

#include "libs/imgui/imgui.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "i18n.h"

#include <glib.h>
#include <glib/gstdio.h> /* g_fopen(), g_stat(): cesta v UTF-8 nezávisle na locale CRT */

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <string>
#include <vector>
#include <sys/stat.h>

extern "C" {
#include "emulator/debugger/dbgapi_regions.h"
}


/** @brief Instance, které patří rozpracovaná operace (Save nebo Load); -1 = žádná. */
static int s_owner = -1;
/** @brief Snímky s vnucenou polohou modálu rozsahu (ui_modal_center_next()). */
static int s_center_frames = 0;


/* --- Save state machine. --- */

/**
 * @brief Fáze Save workflow.
 *
 * IDLE  = žádný save neaktivní.
 * RANGE = otevřený modál rozsahu (From/Size/Whole).
 * IGFD  = souborový dialog běží, rozsah už schválen.
 */
enum class SavePhase { IDLE, RANGE, IGFD };

static SavePhase s_save_phase = SavePhase::IDLE;
static bool s_save_need_open = false;       /**< OpenPopup() se zavolá při příštím kreslení instance. */
static int s_save_region_id = -1;
static uint64_t s_save_region_size = 0;     /**< Velikost regionu (cache). */
static unsigned s_save_from = 0;            /**< Posuv v rámci regionu. */
static unsigned s_save_size = 0;            /**< Počet bajtů k uložení. */
static bool s_save_whole = true;            /**< Zaškrtávátko Whole region. */
static char s_save_region_name[64] = "";    /**< Jméno regionu pro modál. */


/* --- Load state machine. --- */

/**
 * @brief Fáze Load workflow.
 *
 * IDLE  = žádný load neaktivní.
 * IGFD  = souborový dialog běží, čekáme na výběr souboru.
 * RANGE = otevřený modál rozsahu (To/Size/Source offset/Whole file).
 */
enum class LoadPhase { IDLE, IGFD, RANGE };

static LoadPhase s_load_phase = LoadPhase::IDLE;
static bool s_load_need_open = false;       /**< OpenPopup() modálu rozsahu se zavolá při příštím kreslení instance. */
static int s_load_region_id = -1;
static uint64_t s_load_region_size = 0;     /**< Velikost cílového regionu. */
static std::string s_load_file_path;        /**< Vybraný zdrojový soubor. */
static uint64_t s_load_file_size = 0;       /**< Velikost zdrojového souboru v bajtech. */
static unsigned s_load_to = 0;              /**< Posuv v rámci regionu. */
static unsigned s_load_size = 0;            /**< Počet bajtů k načtení. */
static unsigned s_load_src_off = 0;         /**< Posuv v rámci zdrojového souboru. */
static bool s_load_whole = true;            /**< Zaškrtávátko Whole file. */
static char s_load_region_name[64] = "";    /**< Jméno regionu pro modál. */


/**
 * @brief Nastaví výsledek souborové operace ve stavovém řádku instance, která ji spustila.
 * @param owner Instance operace (dialogy předávají s_owner).
 * @param tone  Barva (UI_STATUS_OK úspěch, UI_STATUS_ERROR chyba).
 * @param fmt   Formát printf.
 * @pre Uvnitř kontextu ImGui.
 */
static void set_result ( int owner, en_UI_STATUS tone, const char *fmt, ... )
{
    char buf[MEMBROWSER_STATUS_TEXT_MAX];
    va_list ap;
    va_start ( ap, fmt );
    std::vsnprintf ( buf, sizeof ( buf ), fmt, ap );
    va_end ( ap );
    membrowser_status_set ( owner, MB_STATUS_SRC_FILE, tone, buf );
}


/**
 * @brief Zjistí velikost regionu (výchozí hodnoty modálu).
 * @param region_id Region ID.
 * @return Velikost v bajtech, 0 při chybě (region odpojený apod.).
 */
static uint64_t fetch_region_size ( int region_id )
{
    st_HEX_VIEW_BACKEND be;
    membrowser_io_make_emu_backend ( &be, region_id, false );
    if ( !be.total_size ) return 0;
    return be.total_size ( be.ctx );
}


/**
 * @brief Jméno regionu z výčtu jádra (hlavička modálu).
 * @param region_id ID regionu.
 * @param[out] buf  Buffer; prázdný, když region není ve výčtu.
 * @param buf_size  Velikost bufferu.
 */
static void fetch_region_name ( int region_id, char *buf, size_t buf_size )
{
    buf[0] = '\0';
    int n = 0;
    st_REGION_DESC *r = dbgapi_regions_enumerate_dup ( &n );
    for ( int i = 0; i < n; i++ ) {
        if ( r[i].id == region_id ) std::snprintf ( buf, buf_size, "%s", r[i].name );
    }
    g_free ( r );
}


/**
 * @brief Počet hex číslic hodnoty, nejméně 4 (jako adresy hex pohledu).
 * @param v Hodnota.
 * @return 4 až 8.
 */
static int hex_digits ( uint64_t v )
{
    int n = 1;
    while ( v >= 16u && n < 8 ) {
        v >>= 4;
        n++;
    }
    return ( n < 4 ) ? 4 : n;
}


/**
 * @brief Jméno souboru z cesty (část za posledním oddělovačem).
 * @param path Cesta.
 * @return Ukazatel do @p path.
 */
static const char *path_basename ( const char *path )
{
    const char *p = std::strrchr ( path, '/' );
    const char *q = std::strrchr ( path, '\\' );
    if ( q && ( !p || q > p ) ) p = q;
    return p ? p + 1 : path;
}


/* Doxygen viz membrowser_fileio.h. */
extern "C" uint64_t membrowser_fileio_file_size ( const char *path )
{
    GStatBuf st;
    if ( g_stat ( path, &st ) != 0 ) return 0;
    if ( st.st_size < 0 ) return 0;
    return ( uint64_t ) st.st_size;
}


/**
 * @brief Konfigurace souborového dialogu Memory Browseru (modální, bez skrytých souborů, poslední složka paměti).
 * @param save true = dialog uložení (potvrzení přepsání).
 * @return Konfigurace.
 */
static IGFD::FileDialogConfig dialog_config ( bool save )
{
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton;
    if ( save ) config.flags |= ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config ( BASEUI_FCHOOSER_CAT_DBG_MEMORY, config );
    return config;
}


extern "C" void membrowser_fileio_open_save ( int instance_idx, int region_id )
{
    if ( region_id < 0 ) return;
    const uint64_t size = fetch_region_size ( region_id );
    if ( size == 0 ) return;

    s_owner = instance_idx;
    s_save_region_id = region_id;
    s_save_region_size = size;
    fetch_region_name ( region_id, s_save_region_name, sizeof ( s_save_region_name ) );
    /* výchozí: celý region */
    s_save_whole = true;
    s_save_from = 0;
    s_save_size = ( unsigned ) size;
    s_save_phase = SavePhase::RANGE;
    s_save_need_open = true;
}


extern "C" void membrowser_fileio_open_load ( int instance_idx, int region_id )
{
    if ( region_id < 0 ) return;
    const uint64_t size = fetch_region_size ( region_id );
    if ( size == 0 ) return;
    st_HEX_VIEW_BACKEND be;
    membrowser_io_make_emu_backend ( &be, region_id, true );
    if ( !be.write_bytes ) {
        membrowser_status_set ( instance_idx, MB_STATUS_SRC_FILE, UI_STATUS_ERROR, _( "Region is read-only" ) );
        return;
    }

    s_owner = instance_idx;
    s_load_region_id = region_id;
    s_load_region_size = size;
    fetch_region_name ( region_id, s_load_region_name, sizeof ( s_load_region_name ) );
    s_load_file_path.clear ( );
    s_load_file_size = 0;
    s_load_to = 0;
    s_load_size = 0;
    s_load_src_off = 0;
    s_load_whole = true;
    s_load_phase = LoadPhase::IGFD;
    ImGuiFileDialog::Instance ( )->OpenDialog ( "MembrowserLoadFch", _( "Load .bin into region" ), ".bin,.dat,.*", dialog_config ( false ) );
}


/* Doxygen viz membrowser_fileio.h. */
extern "C" bool membrowser_fileio_save_bytes ( int instance_idx, int region_id, const char *path, uint64_t from, uint64_t size )
{
    st_HEX_VIEW_BACKEND be;
    membrowser_io_make_emu_backend ( &be, region_id, false );

    uint64_t total = be.total_size ( be.ctx );
    if ( from >= total ) {
        set_result ( instance_idx, UI_STATUS_ERROR, "%s", _( "From offset out of range" ) );
        return false;
    }
    if ( from + size > total ) size = total - from;
    if ( size == 0 ) {
        set_result ( instance_idx, UI_STATUS_ERROR, "%s", _( "Nothing to save (size is zero)" ) );
        return false;
    }

    FILE *fp = g_fopen ( path, "wb" );
    if ( !fp ) {
        set_result ( instance_idx, UI_STATUS_ERROR, "%s", _( "Cannot open file for writing" ) );
        return false;
    }

    std::vector<uint8_t> chunk ( 65536 );
    uint64_t off = from;
    const uint64_t end = from + size;
    bool ok = true;
    while ( off < end ) {
        const uint32_t want = ( uint32_t ) ( ( end - off > chunk.size ( ) ) ? chunk.size ( ) : end - off );
        const int got = be.read_bytes ( be.ctx, off, chunk.data ( ), want );
        if ( got <= 0 ) { ok = false; break; }
        const size_t w = std::fwrite ( chunk.data ( ), 1, ( size_t ) got, fp );
        if ( w != ( size_t ) got ) { ok = false; break; }
        off += ( uint64_t ) got;
    }
    if ( std::fclose ( fp ) != 0 ) ok = false; /* data z vyrovnávací paměti CRT jdou na disk až tady */

    if ( !ok ) {
        set_result ( instance_idx, UI_STATUS_ERROR, "%s", _( "Save failed (I/O error)" ) );
        return false;
    }
    set_result ( instance_idx, UI_STATUS_OK, _( "Saved %llu bytes to %s" ), ( unsigned long long ) size, path_basename ( path ) );
    return true;
}


/** @brief Velikost bloku při nahrávání souboru do regionu (bajty). */
#define MEMBROWSER_LOAD_CHUNK ( 1024u * 1024u )


/* Doxygen viz membrowser_fileio.h. */
extern "C" bool membrowser_fileio_load_bytes ( int instance_idx, int region_id, const char *path, uint64_t to, uint64_t size,
                                              uint64_t src_off )
{
    st_HEX_VIEW_BACKEND be;
    membrowser_io_make_emu_backend ( &be, region_id, true );

    uint64_t total = be.total_size ( be.ctx );
    if ( !be.write_bytes ) {
        set_result ( instance_idx, UI_STATUS_ERROR, "%s", _( "Region is read-only" ) );
        return false;
    }
    if ( to >= total ) {
        set_result ( instance_idx, UI_STATUS_ERROR, "%s", _( "To offset out of range" ) );
        return false;
    }
    if ( to + size > total ) size = total - to;
    if ( size == 0 ) {
        set_result ( instance_idx, UI_STATUS_ERROR, "%s", _( "Nothing to load (size is zero)" ) );
        return false;
    }

    FILE *fp = g_fopen ( path, "rb" );
    if ( !fp ) {
        set_result ( instance_idx, UI_STATUS_ERROR, "%s", _( "Cannot open file for reading" ) );
        return false;
    }
    /* posun ve zdroji: _fseeki64 (UCRT) nebo fseeko (POSIX) pro soubory nad 2 GB */
    if ( src_off > 0 ) {
#ifdef _WIN32
        const int sk = _fseeki64 ( fp, ( long long ) src_off, SEEK_SET );
#else
        const int sk = fseeko ( fp, ( off_t ) src_off, SEEK_SET );
#endif
        if ( sk != 0 ) {
            std::fclose ( fp );
            set_result ( instance_idx, UI_STATUS_ERROR, "%s", _( "Cannot seek source file" ) );
            return false;
        }
    }

    /* Zápis jde přes CMDRQ frontu (emu_backend_write) a za běhu emulace
     * čeká každý blok na konec snímku (~20 ms). Velký blok (1 MiB) drží
     * počet submitů nízký: 16 MB ramdisk = 16 zápisů místo 256. */
    std::vector<uint8_t> chunk ( MEMBROWSER_LOAD_CHUNK );
    uint64_t off = to;
    const uint64_t end = to + size;
    bool ok = true;
    bool short_file = false;
    while ( off < end ) {
        const uint32_t want = ( uint32_t ) ( ( end - off > chunk.size ( ) ) ? chunk.size ( ) : end - off );
        const size_t r = std::fread ( chunk.data ( ), 1, want, fp );
        if ( r == 0 ) {
            short_file = true;
            ok = false;
            break;
        }
        const int w = be.write_bytes ( be.ctx, off, chunk.data ( ), ( uint32_t ) r );
        if ( w != ( int ) r ) { ok = false; break; }
        off += ( uint64_t ) r;
    }
    std::fclose ( fp );

    if ( !ok ) {
        set_result ( instance_idx, UI_STATUS_ERROR, "%s",
                     short_file ? _( "Source file ended before requested size" ) : _( "Load failed (write error)" ) );
        return false;
    }
    set_result ( instance_idx, UI_STATUS_OK, _( "Loaded %llu bytes from %s" ), ( unsigned long long ) size, path_basename ( path ) );
    return true;
}


/**
 * @brief Konec operace: dialogy instance zavřené, instance už žádnou operaci nemá.
 */
static void finish_owner_if_idle ( void )
{
    if ( s_save_phase == SavePhase::IDLE && s_load_phase == LoadPhase::IDLE ) s_owner = -1;
}


/**
 * @brief Otevře modál rozsahu (OpenPopup s vnucenou polohou na střed okna) a začne modál.
 * @param name      Jméno modálu ("titulek###id").
 * @param need_open Žádost o otevření; po otevření se vynuluje.
 * @return true = modál je otevřený, volající ho dokreslí a ukončí range_modal_end().
 * @pre Uvnitř okna instance.
 */
static bool range_modal_begin ( const char *name, bool *need_open )
{
    if ( *need_open ) {
        ImGui::OpenPopup ( name );
        *need_open = false;
        s_center_frames = UI_MODAL_RECENTER_FRAMES;
    }
    ui_modal_center_next ( &s_center_frames );
    ImGui::PushStyleVar ( ImGuiStyleVar_WindowPadding, ImVec2 ( ui_px ( UI_WINDOW_PAD ), ui_px ( UI_WINDOW_PAD ) ) );
    if ( !ImGui::BeginPopupModal ( name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings ) ) {
        ImGui::PopStyleVar ( );
        return false;
    }
    ui_layout_push ( );
    return true;
}


/**
 * @brief Zavře modál rozsahu (po Cancel, Esc nebo potvrzení) a ukončí jeho kreslení.
 * @param close true = modál se v tomto snímku zavírá (klávesu zamkne pro okno pod ním).
 * @pre Předcházelo range_modal_begin(), které vrátilo true.
 */
static void range_modal_end ( bool close )
{
    ui_layout_pop ( );
    if ( close ) {
        ui_modal_consume_keys ( );
        ImGui::CloseCurrentPopup ( );
    }
    ImGui::EndPopup ( );
    ImGui::PopStyleVar ( );
}


/**
 * @brief Modál rozsahu Save BIN (krok 1): Region, Whole region, From, Size; patička Cancel, Save....
 *
 * Save... (Enter) otevře souborový dialog; neplatný rozsah zakáže Save...
 * a řekne to v patičce.
 */
static void render_save_range_modal ( void )
{
    if ( s_save_phase != SavePhase::RANGE ) return;
    char name[96];
    std::snprintf ( name, sizeof ( name ), "%s###mb_save_range", _( "Save BIN Range" ) );
    if ( !range_modal_begin ( name, &s_save_need_open ) ) {
        /* modál zavřelo ImGui (okno zmizelo): operace končí */
        s_save_phase = SavePhase::IDLE;
        finish_owner_if_idle ( );
        return;
    }
    bool close = false;
    const int from_digits = hex_digits ( s_save_region_size - 1 );
    const int size_digits = hex_digits ( s_save_region_size );
    const char *labels[3] = { _( "Region" ), _( "From" ), _( "Size" ) };
    const float control_w = ui_px ( 260.0f );
    ImGui::Dummy ( ImVec2 ( ui_px ( ui_form_fit_window_width ( 0.0f, labels, 3, control_w ) - 2.0f * UI_WINDOW_PAD ), 0.0f ) );
    ui_form_set_next_control_need ( control_w );
    if ( ui_form_begin ( "mb_save_form", labels, 3 ) ) {
        char info[160];
        ui_form_row ( labels[0] );
        std::snprintf ( info, sizeof ( info ), "%s, 0x%0*X - 0x%0*llX (%llu B)", s_save_region_name[0] ? s_save_region_name : "?", from_digits,
                        0u, from_digits, ( unsigned long long ) ( s_save_region_size - 1 ), ( unsigned long long ) s_save_region_size );
        ImGui::TextUnformatted ( info );
        ui_form_row_nolabel ( );
        if ( ui_checkbox ( _L ( "Whole region##mb_save_whole" ), &s_save_whole ) && s_save_whole ) {
            s_save_from = 0;
            s_save_size = ( unsigned ) s_save_region_size;
        }
        ui_form_disabled_begin ( s_save_whole );
        ui_form_row ( labels[1] );
        ui_hex_field_prefixed ( "mb_save_from", &s_save_from, from_digits );
        ui_test_mark ( "mb.save_from" );
        ui_form_row ( labels[2] );
        ui_hex_field_prefixed ( "mb_save_size", &s_save_size, size_digits );
        ui_test_mark ( "mb.save_size" );
        std::snprintf ( info, sizeof ( info ), _( "%llu bytes" ), ( unsigned long long ) s_save_size );
        ui_form_hint ( info );
        ui_form_disabled_end ( );
        ui_form_end ( );
    }

    const uint64_t end = ( uint64_t ) s_save_from + s_save_size;
    const bool valid = s_save_size > 0 && s_save_from < s_save_region_size && end <= s_save_region_size;
    char range[128] = "";
    if ( valid ) {
        std::snprintf ( range, sizeof ( range ), _( "Range 0x%0*X - 0x%0*llX" ), from_digits, s_save_from, from_digits,
                        ( unsigned long long ) ( end - 1 ) );
    }
    const char *cancel_lbl = _L ( "Cancel##mb_save_range_cancel" );
    const char *ok_lbl = _L ( "Save...##mb_save_range_ok" );
    const char *buttons[2] = { cancel_lbl, ok_lbl };
    if ( valid ) ui_dialog_footer_begin ( range, buttons, 2 );
    else ui_dialog_footer_begin_error ( _( "Invalid range" ), buttons, 2 );
    if ( ui_dialog_footer_button ( cancel_lbl, UI_BUTTON_DEFAULT ) ) close = true;
    ui_test_mark ( "mb.save_cancel" );
    ImGui::BeginDisabled ( !valid );
    const bool ok = ui_dialog_footer_button ( ok_lbl, UI_BUTTON_PRIMARY );
    ImGui::EndDisabled ( );
    ui_test_mark ( "mb.save_ok" );
    ui_dialog_footer_end ( );
    if ( !close && ImGui::IsKeyPressed ( ImGuiKey_Escape, false ) && !ImGui::IsAnyItemActive ( ) ) close = true;
    if ( ok && valid && !close ) {
        s_save_phase = SavePhase::IGFD;
        ImGuiFileDialog::Instance ( )->OpenDialog ( "MembrowserSaveFch", _( "Save region as .bin" ), ".bin,.dat,.*", dialog_config ( true ) );
        range_modal_end ( true );
        return;
    }
    if ( close ) {
        s_save_phase = SavePhase::IDLE;
        finish_owner_if_idle ( );
    }
    range_modal_end ( close );
}


/**
 * @brief Souborový dialog Save (krok 2): po potvrzení uloží dříve schválený rozsah.
 */
static void render_save_igfd ( void )
{
    if ( s_save_phase != SavePhase::IGFD ) return;
    if ( ui_file_dialog_display ( "MembrowserSaveFch" ) ) {
        if ( ImGuiFileDialog::Instance ( )->IsOk ( ) ) {
            const std::string path = ImGuiFileDialog::Instance ( )->GetFilePathName ( );
            membrowser_fileio_save_bytes ( s_owner, s_save_region_id, path.c_str ( ), s_save_from, s_save_size );
        }
        ImGuiFileDialog::Instance ( )->Close ( );
        s_save_phase = SavePhase::IDLE;
        finish_owner_if_idle ( );
    }
}


/**
 * @brief Souborový dialog Load (krok 1): po výběru souboru zjistí jeho velikost a otevře modál rozsahu.
 */
static void render_load_igfd ( void )
{
    if ( s_load_phase != LoadPhase::IGFD ) return;
    if ( !ui_file_dialog_display ( "MembrowserLoadFch" ) ) return;
    if ( ImGuiFileDialog::Instance ( )->IsOk ( ) ) {
        s_load_file_path = ImGuiFileDialog::Instance ( )->GetFilePathName ( );
        s_load_file_size = membrowser_fileio_file_size ( s_load_file_path.c_str ( ) );
        if ( s_load_file_size == 0 ) {
            set_result ( s_owner, UI_STATUS_ERROR, "%s", _( "Source file is empty or unreadable" ) );
            s_load_phase = LoadPhase::IDLE;
        } else {
            /* výchozí: celý soubor od začátku regionu, nejvýš do konce regionu */
            s_load_whole = true;
            s_load_to = 0;
            s_load_src_off = 0;
            s_load_size = ( unsigned ) ( ( s_load_file_size < s_load_region_size ) ? s_load_file_size : s_load_region_size );
            s_load_phase = LoadPhase::RANGE;
            s_load_need_open = true;
        }
    } else {
        s_load_phase = LoadPhase::IDLE;
    }
    ImGuiFileDialog::Instance ( )->Close ( );
    finish_owner_if_idle ( );
}


/**
 * @brief Modál rozsahu Load BIN (krok 2): soubor, region, Whole file, To, Size, Source offset; patička Cancel, Load.
 *
 * Load (Enter) zapíše bajty do regionu (nevratně, bez undo: tlačítko má
 * barvu nebezpečné akce). Neplatný rozsah Load zakáže a řekne to v patičce.
 */
static void render_load_range_modal ( void )
{
    if ( s_load_phase != LoadPhase::RANGE ) return;
    char name[96];
    std::snprintf ( name, sizeof ( name ), "%s###mb_load_range", _( "Load BIN Range" ) );
    if ( !range_modal_begin ( name, &s_load_need_open ) ) {
        s_load_phase = LoadPhase::IDLE;
        finish_owner_if_idle ( );
        return;
    }
    bool close = false;
    const int reg_digits = hex_digits ( s_load_region_size - 1 );
    const int size_digits = hex_digits ( s_load_region_size );
    const int src_digits = hex_digits ( s_load_file_size );
    const char *labels[6] = { _( "File" ), _( "File size" ), _( "Region" ), _( "To" ), _( "Size" ), _( "Source offset" ) };
    const float control_w = ui_px ( 280.0f );
    ImGui::Dummy ( ImVec2 ( ui_px ( ui_form_fit_window_width ( 0.0f, labels, 6, control_w ) - 2.0f * UI_WINDOW_PAD ), 0.0f ) );
    ui_form_set_next_control_need ( control_w );
    if ( ui_form_begin ( "mb_load_form", labels, 6 ) ) {
        char info[160];
        ui_form_row ( labels[0] );
        ui_path_text ( s_load_file_path.c_str ( ), ui_form_control_width ( ) );
        ui_form_row ( labels[1] );
        std::snprintf ( info, sizeof ( info ), "%llu B (0x%llX)", ( unsigned long long ) s_load_file_size,
                        ( unsigned long long ) s_load_file_size );
        ImGui::TextUnformatted ( info );
        ui_form_row ( labels[2] );
        std::snprintf ( info, sizeof ( info ), "%s, 0x%0*X - 0x%0*llX (%llu B)", s_load_region_name[0] ? s_load_region_name : "?", reg_digits,
                        0u, reg_digits, ( unsigned long long ) ( s_load_region_size - 1 ), ( unsigned long long ) s_load_region_size );
        ImGui::TextUnformatted ( info );
        ui_form_row_nolabel ( );
        if ( ui_checkbox ( _L ( "Whole file##mb_load_whole" ), &s_load_whole ) && s_load_whole ) s_load_src_off = 0;
        ui_form_row ( labels[3] );
        ui_hex_field_prefixed ( "mb_load_to", &s_load_to, reg_digits );
        ui_test_mark ( "mb.load_to" );
        if ( s_load_whole ) {
            /* celý soubor: Size dopočítat, ať se vejde do regionu od To */
            const uint64_t room = ( s_load_to < s_load_region_size ) ? s_load_region_size - s_load_to : 0;
            s_load_size = ( unsigned ) ( ( s_load_file_size < room ) ? s_load_file_size : room );
        }
        ui_form_disabled_begin ( s_load_whole );
        ui_form_row ( labels[4] );
        ui_hex_field_prefixed ( "mb_load_size", &s_load_size, size_digits );
        std::snprintf ( info, sizeof ( info ), _( "%llu bytes" ), ( unsigned long long ) s_load_size );
        ui_form_hint ( info );
        ui_form_row ( labels[5] );
        ui_hex_field_prefixed ( "mb_load_src", &s_load_src_off, src_digits );
        ui_form_disabled_end ( );
        ui_form_end ( );
    }

    const uint64_t reg_end = ( uint64_t ) s_load_to + s_load_size;
    const uint64_t src_end = ( uint64_t ) s_load_src_off + s_load_size;
    const bool valid = s_load_size > 0 && s_load_to < s_load_region_size && reg_end <= s_load_region_size
                       && s_load_src_off < s_load_file_size && src_end <= s_load_file_size;
    char plan[160] = "";
    if ( valid ) {
        std::snprintf ( plan, sizeof ( plan ), _( "File 0x%llX - 0x%llX to region 0x%0*X - 0x%0*llX" ), ( unsigned long long ) s_load_src_off,
                        ( unsigned long long ) ( src_end - 1 ), reg_digits, s_load_to, reg_digits, ( unsigned long long ) ( reg_end - 1 ) );
    }
    const char *cancel_lbl = _L ( "Cancel##mb_load_range_cancel" );
    const char *ok_lbl = _L ( "Load##mb_load_range_ok" );
    const char *buttons[2] = { cancel_lbl, ok_lbl };
    if ( valid ) ui_dialog_footer_begin ( plan, buttons, 2 );
    else ui_dialog_footer_begin_error ( _( "Invalid range (check region/file bounds)" ), buttons, 2 );
    if ( ui_dialog_footer_button ( cancel_lbl, UI_BUTTON_DEFAULT ) ) close = true;
    ui_test_mark ( "mb.load_cancel" );
    ImGui::BeginDisabled ( !valid );
    const bool ok = ui_dialog_footer_button ( ok_lbl, UI_BUTTON_DANGER );
    ImGui::EndDisabled ( );
    ui_test_mark ( "mb.load_ok" );
    ui_dialog_footer_end ( );
    if ( !close && ImGui::IsKeyPressed ( ImGuiKey_Escape, false ) && !ImGui::IsAnyItemActive ( ) ) close = true;
    if ( ok && valid && !close ) {
        membrowser_fileio_load_bytes ( s_owner, s_load_region_id, s_load_file_path.c_str ( ), s_load_to, s_load_size, s_load_src_off );
        close = true;
    }
    if ( close ) {
        s_load_phase = LoadPhase::IDLE;
        finish_owner_if_idle ( );
    }
    range_modal_end ( close );
}


extern "C" void membrowser_fileio_test_set_error ( int instance_idx, bool save, const char *msg )
{
    ( void ) save;
    membrowser_status_set ( instance_idx, MB_STATUS_SRC_FILE, UI_STATUS_ERROR, msg );
}


extern "C" void membrowser_fileio_instance_closed ( int instance_idx )
{
    if ( s_owner != instance_idx ) return;
    if ( s_save_phase == SavePhase::IGFD ) ImGuiFileDialog::Instance ( )->Close ( );
    if ( s_load_phase == LoadPhase::IGFD ) ImGuiFileDialog::Instance ( )->Close ( );
    s_save_phase = SavePhase::IDLE;
    s_load_phase = LoadPhase::IDLE;
    s_save_need_open = false;
    s_load_need_open = false;
    s_owner = -1;
}


extern "C" void membrowser_fileio_render_dialogs ( int instance_idx )
{
    /* dialogy kreslí jen okno instance, která je otevřela (dřív první instance snímku, V176) */
    if ( s_owner < 0 || s_owner != instance_idx ) return;
    render_save_range_modal ( );
    render_save_igfd ( );
    render_load_igfd ( );
    render_load_range_modal ( );
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
