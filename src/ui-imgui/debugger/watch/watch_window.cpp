/**
 * @file   watch_window.cpp
 * @brief  Okno "Watch": sledování hodnot na adresách a hodnot výrazů.
 *
 * Rozvržení shora dolů (vzor tabulkového nástroje, ui_table_tool.h):
 * - nabídková lišta: "File" (Save, Save As..., Load..., Clear All...) a "View" (Highlight changes, Clear Snapshot);
 * - nástrojová lišta: Add (okénko přidání), filtr s počtem, Snapshot, vpravo počet vybraných a Delete;
 * - tabulka: výběr, úchop pro změnu pořadí, Name, Address (adresa nebo výraz), Type, Value, Delta (jen se
 *   snímkem), smazání řádku; bez řádků prázdný stav;
 * - stavový řádek: snímek a výsledek poslední souborové akce vlevo, počet řádků vpravo.
 *
 * Kontextová nabídka řádku (pravý klik mimo buňku Value): Rename, Delete,
 * Copy expression. Kontextová nabídka buňky Value: formát zobrazení
 * a Reset min/max (maže minimum, maximum i počet změn).
 *
 * Výběr drží stálá ID řádků (st_WATCH_ROW.id), přežije tedy změnu pořadí
 * i mazání jiných řádků.
 *
 * @par Vlákna
 * Jen UI vlákno. Hodnoty se čtou z paměti emulátoru každý snímek bez zámku
 * (watch_read_int(), watch_read_bytes(), bez vedlejších účinků); souběh
 * s emulačním vláknem je přijatý kompromis jako u okna I/O Ports. Zrcadlo
 * pro MCP (watch_emu_cache) má vlastní zámek.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3), viz hlavička v breakpoints.h.
 */

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include <set>
#include <string>
#include <vector>

#include "libs/igfd/ImGuiFileDialog.h"
#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

#include "watch_window.h"

extern "C" {
#include "emulator/debugger/watch.h"
#include "emulator/debugger/watch_cache.h"     /* paměť změn, minimum a maximum, snímek */
#include "emulator/debugger/watch_emu_cache.h" /* zrcadlo pro MCP */
#include "emulator/debugger/symbols/sym_db.h"  /* jméno symbolu, které je zároveň hex číslem */
#include "mzarch/mzarch.h"                   /* g_mzarch_main.reset_count */
#include "ui-imgui/mcp_activity/owner_badge.h"
}

/** @brief Výchozí šířka okna v logických px. */
#define WATCH_WIN_W 760.0f
/** @brief Výchozí výška okna v logických px. */
#define WATCH_WIN_H 440.0f
/** @brief Nejmenší šířka okna v logických px. */
#define WATCH_WIN_MIN_W 480.0f
/** @brief Nejmenší výška okna v logických px. */
#define WATCH_WIN_MIN_H 240.0f
/** @brief Šířka pole filtru v logických px. */
#define WATCH_FILTER_W 320.0f
/** @brief Šířka okénka přidání v logických px. */
#define WATCH_ADD_POPUP_W 460.0f
/** @brief Výchozí šířka sloupce Address v logických px. */
#define WATCH_COL_ADDR_W 110.0f
/** @brief Výchozí šířka sloupce Type v logických px. */
#define WATCH_COL_TYPE_W 80.0f
/** @brief Výchozí šířka sloupce Delta v logických px. */
#define WATCH_COL_DELTA_W 90.0f
/** @brief Největší délka textu hodnoty a bubliny buňky Value. */
#define WATCH_VALUE_TEXT_MAX 512
/** @brief Největší délka bubliny buňky Value (úplný výpis bajtů a statistika). */
#define WATCH_VALUE_TIP_MAX 2400

namespace {

/**
 * @brief Stav okna Watch mezi snímky.
 *
 * Invarianty: `editing_id` je -1, když se žádné jméno neupravuje;
 * `pending_*_id` jsou -1 (resp. 0 u `pending_focus_id`), když nic nečeká.
 */
struct WatchUiState {
    char addr_input[128] = "";           /**< pole Address okénka přidání */
    char expr_input[256] = "";           /**< pole Expression okénka přidání */
    char name_input[64] = "";            /**< pole Name okénka přidání */
    char add_error[160] = "";            /**< chyba okénka přidání (přeložená) */
    int add_mode = WATCH_MODE_ADDRESS;   /**< zvolený režim (en_WATCH_MODE) */
    int add_type = WATCH_TYPE_U8;        /**< zvolený typ (en_WATCH_TYPE) */
    int add_length = 8;                  /**< délka pro ascii, mzascii a bytes */
    int add_bit_index = 0;               /**< číslo bitu pro typ bit */
    bool open_add_popup = false;         /**< v tomto snímku otevřít okénko přidání */

    int editing_id = -1;             /**< ID řádku s upravovaným jménem */
    char edit_buf[64] = "";          /**< text upravovaného jména */
    bool edit_focus_pending = false; /**< dát fokus do pole úpravy */

    std::set<int> selected; /**< ID vybraných řádků */
    char filter[128] = "";  /**< text filtru */

    int pending_rename_id = -1; /**< řádek, u kterého začít přejmenování (z kontextové nabídky) */
    int pending_delete_id = -1; /**< řádek ke smazání bez dotazu */
    int pending_focus_id = 0;   /**< řádek, na který se má tabulka posunout (z MCP Activity); 0 = žádný */

    bool confirm_bulk_delete = false; /**< modál "Delete Selected Watches?" */
    bool confirm_clear_all = false;   /**< modál "Clear All Watches?" */
    bool confirm_load = false;        /**< modál "Replace Watches?" */
    std::string pending_load_path;    /**< soubor čekající na potvrzení nahrazení */

    char status_msg[512] = "";  /**< výsledek poslední souborové akce (přeložený) */
    bool status_error = false;  /**< výsledek je chyba */

    bool highlight_changes = true; /**< zvýrazňovat změny hodnot (ukládá se do konfigurace) */
    int highlight_fade_ms = 500;   /**< doba dojezdu zvýraznění v ms (z konfigurace) */
};

} /* namespace */

/** @brief Stav okna. */
static WatchUiState g_wu;

/**
 * @brief Nastaví výsledek poslední akce pro stavový řádek.
 * @param error true = hláška je chyba (kreslí se červeně).
 * @param fmt   Formát printf (přeložený).
 */
static void watch_status(bool error, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void watch_status(bool error, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_wu.status_msg, sizeof(g_wu.status_msg), fmt, ap);
    va_end(ap);
    g_wu.status_error = error;
}

/**
 * @brief Wrapper okolo backend `watch_cache_prune_stale` - vytahne
 *        live ID array z aktualniho storage stavu.
 */
static void watch_ui_prune_stale_cache ( void )
{
    size_t n = watch_count ( );
    if ( n == 0 ) {
        watch_cache_prune_stale ( NULL, 0 );
        /* V1.D.2.C: zároveň prune dispatch-side mirror. */
        watch_emu_cache_prune_stale ( NULL, 0 );
        return;
    };
    std::vector<int> live;
    live.reserve ( n );
    for ( size_t i = 0; i < n; i++ ) {
        const st_WATCH_ROW *r = watch_get ( i );
        if ( r ) live.push_back ( r->id );
    };
    watch_cache_prune_stale ( live.data ( ), live.size ( ) );
    /* V1.D.2.C: dispatch-side mirror se synchronizuje stejným seznamem. */
    watch_emu_cache_prune_stale ( live.data ( ), live.size ( ) );
}

static const char *watch_type_label ( en_WATCH_TYPE t );

/**
 * @brief Projde řádek filtrem?
 *
 * Hledá se ve jménu, v textu výrazu, v popisku typu a u řádku s adresou
 * v zápisech `0x1234` a `1234h`.
 *
 * @param r Řádek; NULL = ne.
 * @return true = shoda, nebo prázdný filtr.
 */
static bool watch_filter_match(const st_WATCH_ROW *r)
{
    if (!g_wu.filter[0]) return true;
    if (!r) return false;
    if (r->name && ui_filter_match(g_wu.filter, r->name)) return true;
    if (r->expr_text && ui_filter_match(g_wu.filter, r->expr_text)) return true;
    if (ui_filter_match(g_wu.filter, watch_type_label(r->type))) return true;
    if (r->mode == WATCH_MODE_ADDRESS) {
        char abuf[16];
        snprintf(abuf, sizeof(abuf), "0x%04X", r->addr);
        if (ui_filter_match(g_wu.filter, abuf)) return true;
        snprintf(abuf, sizeof(abuf), "%04Xh", r->addr);
        if (ui_filter_match(g_wu.filter, abuf)) return true;
    }
    return false;
}

/* ========================================================================= */
/*  Type / fmt label helpers                                                 */
/* ========================================================================= */


/**
 * @brief Vrátí display label pro `en_WATCH_TYPE`.
 *
 * Pouziva se v Type dropdown + Type sloupci tabulky.
 */
static const char *watch_type_label ( en_WATCH_TYPE t ) {
    switch ( t ) {
        case WATCH_TYPE_U8:      return "u8";
        case WATCH_TYPE_I8:      return "i8";
        case WATCH_TYPE_U16LE:   return "u16le";
        case WATCH_TYPE_U16BE:   return "u16be";
        case WATCH_TYPE_I16LE:   return "i16le";
        case WATCH_TYPE_I16BE:   return "i16be";
        case WATCH_TYPE_U32LE:   return "u32le";
        case WATCH_TYPE_U32BE:   return "u32be";
        case WATCH_TYPE_I32LE:   return "i32le";
        case WATCH_TYPE_I32BE:   return "i32be";
        case WATCH_TYPE_BIT:     return "bit";
        case WATCH_TYPE_ASCII:   return "ascii";
        case WATCH_TYPE_MZASCII: return "mzascii";
        case WATCH_TYPE_BYTES:   return "bytes";
    };
    return "?";
}


/**
 * @brief Vrátí display label pro `en_WATCH_FMT`.
 */
static const char *watch_fmt_label ( en_WATCH_FMT f ) {
    switch ( f ) {
        case WATCH_FMT_DEC:  return "dec";
        case WATCH_FMT_HEX:  return "hex";
        case WATCH_FMT_BIN:  return "bin";
        case WATCH_FMT_CHAR: return "char";
    };
    return "?";
}


/**
 * @brief Pole všech typů v UI pořadí (pro dropdown iteraci).
 */
static const en_WATCH_TYPE g_all_types[] = {
    WATCH_TYPE_U8,
    WATCH_TYPE_I8,
    WATCH_TYPE_U16LE,
    WATCH_TYPE_U16BE,
    WATCH_TYPE_I16LE,
    WATCH_TYPE_I16BE,
    WATCH_TYPE_U32LE,
    WATCH_TYPE_U32BE,
    WATCH_TYPE_I32LE,
    WATCH_TYPE_I32BE,
    WATCH_TYPE_BIT,
    WATCH_TYPE_ASCII,
    WATCH_TYPE_MZASCII,
    WATCH_TYPE_BYTES,
};

static const en_WATCH_FMT g_all_fmts[] = {
    WATCH_FMT_DEC,
    WATCH_FMT_HEX,
    WATCH_FMT_BIN,
    WATCH_FMT_CHAR,
};

/**
 * @brief Kratší label pro Addr/Expr sloupec u řádků v EXPR módu.
 *
 * Použito v tooltipu vedle plného expr textu.
 */
static const char *watch_mode_short_label ( en_WATCH_MODE m ) {
    switch ( m ) {
        case WATCH_MODE_ADDRESS:     return "addr";
        case WATCH_MODE_EXPR_SCALAR: return "expr scalar";
        case WATCH_MODE_EXPR_DEREF:  return "expr deref";
    };
    return "?";
}


static const en_WATCH_MODE g_all_modes[] = {
    WATCH_MODE_ADDRESS,
    WATCH_MODE_EXPR_SCALAR,
    WATCH_MODE_EXPR_DEREF,
};


/**
 * @brief Najde index řádku podle stabilního ID (Phase D helper).
 *
 * @param id  Stabilní ID (st_WATCH_ROW.id).
 * @return Index 0..count-1, nebo -1 pokud nenalezeno.
 */
static int watch_find_index_by_id ( int id )
{
    if ( id < 0 ) return -1;
    size_t n = watch_count ( );
    for ( size_t i = 0; i < n; i++ ) {
        const st_WATCH_ROW *r = watch_get ( i );
        if ( r && r->id == id ) return (int) i;
    };
    return -1;
}

/*  Cache update + color fade (Phase E.1) + min/max (Phase E.3)              */
/* ========================================================================= */


/**
 * @brief Cti aktualní hodnotu radku + uloz do backend cache.
 *
 * Wrapper okolo watch_cache_update - cte int nebo bytes podle typu a
 * predaje backend modulu (jednotne API pro UI + testy).
 *
 * @param r        Pointer na radek (NULL = no-op).
 * @param out_int  Vystup - precterá int hodnota (jen pro int typy).
 * @param out_buf  Vystup - precterá data (pro string/bytes typy).
 * @param out_len  Vystup - pocet bajtu.
 */
static void watch_ui_cache_update ( const st_WATCH_ROW *r,
                                     uint64_t *out_int,
                                     uint8_t *out_buf,
                                     size_t *out_len )
{
    if ( out_int ) *out_int = 0;
    if ( out_len ) *out_len = 0;
    if ( !r ) return;

    int frame_no = ImGui::GetFrameCount ( );
    bool is_int_type = ( watch_type_has_format ( r->type ) ||
                          r->type == WATCH_TYPE_BIT );

    if ( is_int_type ) {
        uint64_t v = watch_read_int ( r );
        if ( out_int ) *out_int = v;
        watch_cache_update ( r->id, r->type, r->mode, v, NULL, 0, frame_no );
    } else {
        uint8_t buf[ WATCH_LENGTH_MAX_BYTES ];
        size_t got = 0;
        watch_read_bytes ( r, buf, sizeof ( buf ), &got );
        if ( out_buf && out_len ) {
            size_t to_copy = ( got > WATCH_LENGTH_MAX_BYTES )
                              ? WATCH_LENGTH_MAX_BYTES : got;
            memcpy ( out_buf, buf, to_copy );
            *out_len = to_copy;
        };
        watch_cache_update ( r->id, r->type, r->mode, 0, buf, got, frame_no );
    };

    /* V1.D.2.C: publikuj aktuální stav do dispatch-side mirroru, aby
     * MCP Resource `emulator://watch/snapshot/{name}` mohl číst snap +
     * delta + min/max + change_count z dispatch vlákna. Publikujeme jen
     * pojmenované řádky (= anonymní nelze lookup-ovat URI parametrem).
     *
     * 1-frame stale je akceptovatelné per scope (= UI vlákno publish,
     * dispatch vlákno read). Race-free díky GMutex v zrcadle. */
    if ( r->name && r->name[0] ) {
        const st_WATCH_CACHE_VIEW *v = watch_cache_get ( r->id );
        const st_WATCH_VALUE_SNAP *snap = watch_snapshot_get ( r->id );
        watch_emu_cache_publish ( r->id, v, r->name, snap, (int) r->type );
    };
}

/* ================================================================
 * Okénko přidání
 * ================================================================ */

/** @brief Vyprázdní pole okénka přidání a vrátí volby na výchozí. */
static void watch_add_reset(void)
{
    g_wu.addr_input[0] = '\0';
    g_wu.expr_input[0] = '\0';
    g_wu.name_input[0] = '\0';
    g_wu.add_error[0] = '\0';
    g_wu.add_mode = WATCH_MODE_ADDRESS;
    g_wu.add_type = WATCH_TYPE_U8;
    g_wu.add_length = 8;
    g_wu.add_bit_index = 0;
}

/** @brief Požadavek na otevření okénka přidání s výchozími hodnotami. */
static void watch_request_add(void)
{
    watch_add_reset();
    g_wu.open_add_popup = true;
}

/**
 * @brief Jsou všechny znaky úseku šestnáctkové číslice?
 * @param s   Začátek úseku.
 * @param len Délka úseku v bajtech.
 * @return true = úsek je neprázdný a obsahuje jen 0-9, a-f, A-F.
 */
static bool watch_is_hex_run(const char *s, size_t len)
{
    if (len == 0) return false;
    for (size_t i = 0; i < len; i++) {
        if (!g_ascii_isxdigit(s[i])) return false;
    }
    return true;
}

/**
 * @brief Přečte šestnáctkové číslo úseku do 16 bitů.
 * @param s        Začátek úseku (jen hex číslice, viz watch_is_hex_run()).
 * @param len      Délka úseku.
 * @param[out] out Hodnota (jen při úspěchu).
 * @return true = hodnota je nejvýš 0xFFFF.
 */
static bool watch_hex_run_value(const char *s, size_t len, uint16_t *out)
{
    unsigned long v = 0;
    for (size_t i = 0; i < len; i++) {
        v = (v << 4) | (unsigned long)g_ascii_xdigit_value(s[i]);
        if (v > 0xFFFFul) return false;
    }
    *out = (uint16_t)v;
    return true;
}

/**
 * @brief Přečte adresu z pole Address okénka přidání; číslo bez předpony je šestnáctkové.
 *
 * Stejně jako rychlé přidání v okně Breakpoints čte pole číslo bez předpony
 * šestnáctkově ("1300" = 0x1300). Přijímá:
 * - "0x1300" a "0X1300", "1300h" a "0C080h" (přípona h nebo H), "$1300", "#1300";
 * - "1300", "c080" (jen hex číslice);
 * - jméno symbolu (watch_parse_address(), sym_db_lookup_by_name()).
 * Text začínající písmenem, který je zároveň hex číslem ("beef", "ADDh"),
 * znamená symbol toho jména, když existuje; jinak číslo. Mezery okolo se
 * ignorují. Desítkový zápis pole nemá: jádrový parser
 * (watch_parse_address()) zná desítkové číslo jen bez předpony a to tu
 * znamená hex.
 *
 * @param input    Text pole (UTF-8); NULL = chyba.
 * @param[out] out Adresa (jen při úspěchu).
 * @return true = adresa 0x0000 až 0xFFFF; false = prázdné, mimo rozsah, neznámý symbol nebo neplatný zápis.
 */
static bool watch_ui_parse_address(const char *input, uint16_t *out)
{
    if (!input || !out) return false;
    while (*input == ' ' || *input == '\t') input++;
    size_t len = strlen(input);
    while (len > 0 && (input[len - 1] == ' ' || input[len - 1] == '\t')) len--;
    if (len == 0) return false;

    /* předpona $ nebo # (jen číslo) */
    if (input[0] == '$' || input[0] == '#') return watch_is_hex_run(input + 1, len - 1) && watch_hex_run_value(input + 1, len - 1, out);
    /* předpona 0x */
    if (len > 2 && input[0] == '0' && (input[1] == 'x' || input[1] == 'X'))
        return watch_is_hex_run(input + 2, len - 2) && watch_hex_run_value(input + 2, len - 2, out);

    /* přípona h nebo jen hex číslice; text od písmene smí být jméno symbolu */
    size_t body = len;
    if (len > 1 && (input[len - 1] == 'h' || input[len - 1] == 'H')) body = len - 1;
    if (watch_is_hex_run(input, body)) {
        if (!g_ascii_isdigit(input[0])) {
            char name[128];
            if (len < sizeof(name)) {
                memcpy(name, input, len);
                name[len] = '\0';
                const st_SYMBOL *sym = sym_db_lookup_by_name(name);
                if (sym && sym->addr <= 0xFFFFu) {
                    *out = (uint16_t)sym->addr;
                    return true;
                }
            }
        }
        return watch_hex_run_value(input, body, out);
    }
    /* jméno symbolu (číslo bez písmen už je výš přečtené jako hex) */
    return watch_parse_address(input, out);
}

/**
 * @brief Přidá řádek podle okénka přidání.
 *
 * Adresu čte watch_ui_parse_address() (číslo bez předpony je hex). Adresa,
 * která nejde rozebrat (číslo ani známý symbol), a prázdný výraz
 * nastaví chybu okénka. Výraz s chybou syntaxe se přidá a chybu ukazuje
 * buňka Value.
 *
 * @return true = řádek byl přidán.
 */
static bool watch_add_submit(void)
{
    const en_WATCH_MODE mode = (en_WATCH_MODE)g_wu.add_mode;
    const en_WATCH_TYPE type = (en_WATCH_TYPE)g_wu.add_type;
    const char *name_arg = g_wu.name_input[0] ? g_wu.name_input : NULL;
    int idx = -1;
    g_wu.add_error[0] = '\0';
    if (mode == WATCH_MODE_ADDRESS) {
        uint16_t parsed_addr = 0;
        if (!watch_ui_parse_address(g_wu.addr_input, &parsed_addr)) {
            snprintf(g_wu.add_error, sizeof(g_wu.add_error), "%s", _("Cannot parse address (unknown symbol or invalid format)."));
            return false;
        }
        idx = watch_add(name_arg, parsed_addr, -1);
        if (idx >= 0) watch_set_type(idx, type);
    } else {
        if (!g_wu.expr_input[0]) {
            snprintf(g_wu.add_error, sizeof(g_wu.add_error), "%s", _("Expression cannot be empty."));
            return false;
        }
        idx = watch_add_expr(name_arg, g_wu.expr_input, mode, type);
    }
    if (idx < 0) return false;
    if (watch_type_has_length(type)) watch_set_length(idx, (uint16_t)g_wu.add_length);
    if (type == WATCH_TYPE_BIT) watch_set_bit_index(idx, (uint8_t)g_wu.add_bit_index);
    return true;
}

/**
 * @brief Okénko přidání řádku: Mode, Address nebo Expression, Name, Type, Length (řetězcové typy), Bit (typ bit).
 *
 * Okénko je modální (bez titulku, nadpis kreslí formulář) a stojí uprostřed
 * okna Watch. Obyčejný popup zavíral ImGui sám: první klik na Add do okna
 * bez fokusu systému popup otevřel a fokus systému, který dorazí o snímek
 * později, vedl na FocusWindow(okno Watch), které zavírá popupy nad oknem
 * (ClosePopupsOverWindow()). Modál FocusWindow() s příznakem
 * ImGuiFocusRequestFlags_UnlessBelowModal nezavře.
 *
 * Enter v poli adresy, výrazu nebo jména (nebo tlačítko Add) přidá; Esc
 * a Cancel okénko zavřou bez přidání. Klávesu, která okénko zavřela,
 * okénko zamkne do konce snímku (ui_modal_consume_keys()).
 *
 * @pre Uvnitř okna Watch.
 */
static void watch_render_add_popup(void)
{
    if (g_wu.open_add_popup) {
        ImGui::OpenPopup("###watch_add_popup");
        g_wu.open_add_popup = false;
    }
    const ImVec2 win_center(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x * 0.5f, ImGui::GetWindowPos().y + ImGui::GetWindowSize().y * 0.5f);
    ImGui::SetNextWindowSize(ImVec2(ui_px(WATCH_ADD_POPUP_W), 0.0f));
    ImGui::SetNextWindowPos(win_center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (ImGui::BeginPopupModal("###watch_add_popup", NULL, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize)) {
        const en_WATCH_MODE cur_mode = (en_WATCH_MODE)g_wu.add_mode;
        const en_WATCH_TYPE cur_type = (en_WATCH_TYPE)g_wu.add_type;
        const bool is_addr = (cur_mode == WATCH_MODE_ADDRESS);
        const char *labels[] = {_("Mode"), _("Address"), _("Expression"), _("Name"), _("Type"), _("Length"), _("Bit")};
        bool submit = false;

        ui_form_section(_("Add watch entry"));
        if (ui_form_begin("watch_add_form", labels, (int)(sizeof(labels) / sizeof(labels[0])))) {
            ui_form_row(_("Mode"));
            const char *modes[] = {_("Address"), _("Expression (scalar)"), _("Expression (pointer deref)")};
            int mode_idx = 0;
            for (int i = 0; i < (int)(sizeof(g_all_modes) / sizeof(g_all_modes[0])); i++)
                if (g_all_modes[i] == cur_mode) mode_idx = i;
            if (ui_combo("##watch_add_mode", &mode_idx, modes, (int)(sizeof(modes) / sizeof(modes[0])))) g_wu.add_mode = (int)g_all_modes[mode_idx];

            ui_form_row(is_addr ? _("Address") : _("Expression"));
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            {
                UiMonoFontScope mono;
                if (is_addr) {
                    if (ImGui::InputText("##watch_add_addr", g_wu.addr_input, sizeof(g_wu.addr_input), ImGuiInputTextFlags_EnterReturnsTrue))
                        submit = true;
                } else {
                    if (ImGui::InputText("##watch_add_expr", g_wu.expr_input, sizeof(g_wu.expr_input), ImGuiInputTextFlags_EnterReturnsTrue))
                        submit = true;
                }
            }
            ui_form_hint(is_addr ? _("Hex, e.g. C080, 0xC080, $C080, 0C080h, or a symbol name") : _("(e.g. [HL], {0x4000}, $framecnt, 0xC080+1, port[0xCE])"));

            ui_form_row(_("Name"));
            if (ImGui::InputTextWithHint("##watch_add_name", _("(optional)"), g_wu.name_input, sizeof(g_wu.name_input),
                                         ImGuiInputTextFlags_EnterReturnsTrue))
                submit = true;

            ui_form_row(_("Type"));
            const char *types[sizeof(g_all_types) / sizeof(g_all_types[0])];
            const int type_count = (int)(sizeof(g_all_types) / sizeof(g_all_types[0]));
            int type_idx = 0;
            for (int i = 0; i < type_count; i++) {
                types[i] = watch_type_label(g_all_types[i]);
                if (g_all_types[i] == cur_type) type_idx = i;
            }
            ImGui::SetNextItemWidth(ui_combo_fit_width(types, type_count));
            if (ui_combo("##watch_add_type", &type_idx, types, type_count)) {
                g_wu.add_type = (int)g_all_types[type_idx];
                if (watch_type_has_length(g_all_types[type_idx]) && g_wu.add_length < 1) g_wu.add_length = 8;
            }

            if (watch_type_has_length(cur_type)) {
                ui_form_row(_("Length"));
                const int maxl = (int)watch_type_max_length(cur_type);
                if (g_wu.add_length < 1) g_wu.add_length = 1;
                if (g_wu.add_length > maxl) g_wu.add_length = maxl;
                char range[32];
                snprintf(range, sizeof(range), "1..%d", maxl);
                ui_stepper_int_ex("##watch_add_length", &g_wu.add_length, 1, maxl, 1, 8, 0.0f, range);
            }
            if (cur_type == WATCH_TYPE_BIT) {
                ui_form_row(_("Bit"));
                if (g_wu.add_bit_index < 0) g_wu.add_bit_index = 0;
                if (g_wu.add_bit_index > 7) g_wu.add_bit_index = 7;
                ui_stepper_int("##watch_add_bit", &g_wu.add_bit_index, 0, 7, 1, "0..7");
            }
            ui_form_end();
        }

        const char *cancel_lbl = _L("Cancel##watch_add_cancel");
        const char *add_lbl = _L("Add##watch_add_ok");
        const char *buttons[2] = {cancel_lbl, add_lbl};
        ui_dialog_footer_begin_error(g_wu.add_error, buttons, 2);
        bool cancel = ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT);
        if (ui_dialog_footer_button(add_lbl, UI_BUTTON_PRIMARY)) submit = true;
        ui_dialog_footer_end();
        /* modál se sám klávesou Esc nezavírá (obyčejný popup ano) */
        if (!submit && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) cancel = true;

        if (cancel) {
            watch_add_reset();
            ui_modal_consume_keys();
            ImGui::CloseCurrentPopup();
        } else if (submit && watch_add_submit()) {
            watch_add_reset();
            ui_modal_consume_keys();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

/* ================================================================
 * Buňky Value a Delta
 * ================================================================ */

/**
 * @brief Barva hodnoty řádku: krátce po změně barva směru změny, která plynule přechází do barvy textu.
 *
 * Nahoru zelená, dolů červená, změna řetězce jantarová (tokeny
 * UI_COL_GREEN_TEXT, UI_COL_RED_TEXT, UI_COL_AMBER). Doba dojezdu je
 * z konfigurace (watch_cfg_get_highlight_fade_ms()) a přepočítává se na
 * snímky podle současné snímkové frekvence okna.
 *
 * @param r Řádek; NULL = barva textu.
 * @return Barva (ImU32) pro text hodnoty.
 */
static ImU32 watch_value_color(const st_WATCH_ROW *r)
{
    if (!r || !g_wu.highlight_changes) return UI_COL_TEXT;
    const st_WATCH_CACHE_VIEW *c = watch_cache_get(r->id);
    if (!c || !c->valid || c->delta_dir == WATCH_DELTA_NONE) return UI_COL_TEXT;

    int frames_passed = ImGui::GetFrameCount() - c->last_change_frame;
    if (frames_passed < 0) frames_passed = 0;
    int fade_ms = watch_cfg_get_highlight_fade_ms();
    if (fade_ms < 1) fade_ms = g_wu.highlight_fade_ms;
    if (fade_ms < 1) fade_ms = 500;
    float fps = ImGui::GetIO().Framerate;
    if (fps < 1.0f) fps = 60.0f;
    int fade_frames = (int)((float)fade_ms * fps / 1000.0f);
    if (fade_frames < 1) fade_frames = 1;
    if (frames_passed >= fade_frames) return UI_COL_TEXT;

    const float t = (float)frames_passed / (float)fade_frames;
    const ImU32 hi_token = (c->delta_dir == WATCH_DELTA_UP) ? UI_COL_GREEN_TEXT : (c->delta_dir == WATCH_DELTA_DOWN ? UI_COL_RED_TEXT : UI_COL_AMBER);
    const ImVec4 hi = ImGui::ColorConvertU32ToFloat4(hi_token);
    const ImVec4 def = ImGui::ColorConvertU32ToFloat4(UI_COL_TEXT);
    return ImGui::ColorConvertFloat4ToU32(ImLerp(hi, def, t));
}

/**
 * @brief Vykreslí buňku Value: živá hodnota podle typu řádku, bublina s minimem, maximem a počtem změn.
 *
 * Chyba rozboru výrazu se píše červeně místo hodnoty. Skalární výraz
 * s řetězcovým typem hodnotu nemá. Před kreslením se hodnota přečte
 * a zapíše do paměti změn (watch_ui_cache_update()). Zkrácený výpis bajtů
 * má úplný výpis v bublině.
 *
 * @param r Řádek; nesmí být NULL.
 * @post Poslední položkou ImGui je buňka (lze navázat kontextovou nabídkou).
 */
static void watch_render_value(const st_WATCH_ROW *r)
{
    const char *err = watch_get_expr_error(r);
    if (err) {
        char ebuf[320];
        snprintf(ebuf, sizeof(ebuf), _("!parse: %s"), err);
        ui_tool_cell_text("##value", ebuf, UI_COL_RED_TEXT, false, false, NULL);
        ui_tooltip(ebuf);
        return;
    }
    if (r->mode == WATCH_MODE_EXPR_SCALAR && !watch_type_has_format(r->type) && r->type != WATCH_TYPE_BIT) {
        ui_tool_cell_text("##value", _("(N/A for scalar expr)"), UI_COL_TEXT_SECONDARY, false, false, NULL);
        return;
    }

    uint64_t cached_int = 0;
    uint8_t cached_buf[WATCH_LENGTH_MAX_BYTES];
    size_t cached_len = 0;
    watch_ui_cache_update(r, &cached_int, cached_buf, &cached_len);

    char vbuf[WATCH_VALUE_TEXT_MAX];
    char tip[WATCH_VALUE_TIP_MAX];
    tip[0] = '\0';
    switch (r->type) {
        case WATCH_TYPE_ASCII:
        case WATCH_TYPE_MZASCII: {
            char text[WATCH_VALUE_TEXT_MAX - 4];
            watch_format_ascii(cached_buf, cached_len, text, sizeof(text), r->type == WATCH_TYPE_MZASCII);
            snprintf(vbuf, sizeof(vbuf), "\"%s\"", text);
            break;
        }
        case WATCH_TYPE_BYTES:
            if (watch_format_bytes(cached_buf, cached_len, vbuf, sizeof(vbuf), 16)) {
                /* zkrácený výpis: úplný do bubliny */
                watch_format_bytes(cached_buf, cached_len, tip, 2048, 0);
                g_strlcat(tip, "\n", sizeof(tip));
            }
            break;
        default: watch_format_int(r, cached_int, vbuf, sizeof(vbuf)); break;
    }
    ui_tool_cell_text("##value", vbuf, watch_value_color(r), true, false, NULL);

    const st_WATCH_CACHE_VIEW *c = watch_cache_get(r->id);
    if (c && c->valid) {
        const size_t used = strlen(tip);
        if (c->min_max_valid) {
            char mn[64], mx[64];
            watch_format_int(r, (uint64_t)c->min_int, mn, sizeof(mn));
            watch_format_int(r, (uint64_t)c->max_int, mx, sizeof(mx));
            snprintf(tip + used, sizeof(tip) - used, "%s %s\n%s %s\n%s %llu", _("Min:"), mn, _("Max:"), mx, _("Changes:"),
                     (unsigned long long)c->change_count);
        } else {
            snprintf(tip + used, sizeof(tip) - used, "%s %llu\n%s", _("Changes:"), (unsigned long long)c->change_count,
                     _("(Min/Max not tracked for string types)"));
        }
    }
    ui_tooltip(tip);
}

/**
 * @brief Vykreslí buňku Delta: rozdíl proti snímku hodnot.
 *
 * Řádek přidaný po snímku má "(new)", řádek se změněným typem
 * "(type changed)". Číselné typy ukazují rozdíl se znaménkem ve formátu
 * řádku (znakový formát jako hex), shoda je "="; řetězcové typy "="
 * nebo "changed". Přírůstek zeleně, úbytek červeně, změna řetězce jantarově.
 *
 * @param r Řádek; nesmí být NULL.
 */
static void watch_render_delta(const st_WATCH_ROW *r)
{
    const st_WATCH_VALUE_SNAP *snap = watch_snapshot_get(r->id);
    if (!snap) {
        ui_tool_cell_text("##delta", _("(new)"), UI_COL_TEXT_SECONDARY, false, false, NULL);
        return;
    }
    if (snap->type != r->type) {
        ui_tool_cell_text("##delta", _("(type changed)"), UI_COL_TEXT_SECONDARY, false, false, NULL);
        return;
    }
    if (!watch_type_has_format(r->type) && r->type != WATCH_TYPE_BIT) {
        uint8_t buf[WATCH_LENGTH_MAX_BYTES];
        size_t got = 0;
        watch_read_bytes(r, buf, sizeof(buf), &got);
        const bool same = (got == snap->len) && (got == 0 || memcmp(buf, snap->bytes, got) == 0);
        if (same) ui_tool_cell_text("##delta", "=", UI_COL_TEXT_SECONDARY, true, false, NULL);
        else ui_tool_cell_text("##delta", _("changed"), UI_COL_AMBER, false, false, NULL);
        return;
    }

    const uint64_t cur = watch_read_int(r);
    if (cur == snap->value_int) {
        ui_tool_cell_text("##delta", "=", UI_COL_TEXT_SECONDARY, true, false, NULL);
        return;
    }
    const int64_t diff = watch_cache_value_to_signed(r->type, cur) - watch_cache_value_to_signed(r->type, snap->value_int);
    const uint64_t mag = (diff < 0) ? (uint64_t)(-diff) : (uint64_t)diff;
    const char *sign = (diff < 0) ? "-" : "+";
    char vbuf[96];
    en_WATCH_FMT fmt = r->fmt;
    if (fmt == WATCH_FMT_CHAR) fmt = WATCH_FMT_HEX; /* rozdíl jako znak nedává smysl */
    if (fmt == WATCH_FMT_HEX) {
        snprintf(vbuf, sizeof(vbuf), "%s0x%llX", sign, (unsigned long long)mag);
    } else if (fmt == WATCH_FMT_BIN) {
        char bits[72];
        int p = 0;
        for (int b = 63; b >= 0; b--)
            if (p > 0 || ((mag >> b) & 1) || b == 0) bits[p++] = ((mag >> b) & 1) ? '1' : '0';
        bits[p] = '\0';
        snprintf(vbuf, sizeof(vbuf), "%s0b%s", sign, bits);
    } else {
        snprintf(vbuf, sizeof(vbuf), "%s%llu", sign, (unsigned long long)mag);
    }
    ui_tool_cell_text("##delta", vbuf, (diff > 0) ? UI_COL_GREEN_TEXT : UI_COL_RED_TEXT, true, false, NULL);
}

/* ================================================================
 * Akce
 * ================================================================ */

/**
 * @brief Začne přejmenování řádku.
 * @param r Řádek; NULL = nic.
 */
static void watch_begin_rename(const st_WATCH_ROW *r)
{
    if (!r) return;
    g_wu.editing_id = r->id;
    snprintf(g_wu.edit_buf, sizeof(g_wu.edit_buf), "%s", r->name ? r->name : "");
    g_wu.edit_focus_pending = true;
}

/**
 * @brief Smaže řádek podle stálého ID a uklidí po něm stav okna.
 * @param id ID řádku; neexistující = nic.
 */
static void watch_delete_by_id(int id)
{
    const int idx = watch_find_index_by_id(id);
    if (idx < 0) return;
    if (g_wu.editing_id == id) g_wu.editing_id = -1;
    g_wu.selected.erase(id);
    watch_remove(idx);
}

/** @brief Smaže všechny vybrané řádky. */
static void watch_delete_selected(void)
{
    const std::vector<int> to_del(g_wu.selected.begin(), g_wu.selected.end());
    for (int id : to_del) watch_delete_by_id(id);
    g_wu.selected.clear();
}

/** @brief Požadavek na smazání vybraných: jeden řádek hned, víc řádků s dotazem. */
static void watch_request_delete_selected(void)
{
    if (g_wu.selected.empty()) return;
    if (g_wu.selected.size() > 1) g_wu.confirm_bulk_delete = true;
    else watch_delete_selected();
}

/**
 * @brief Uloží řádky do souboru a výsledek napíše do stavového řádku.
 * @param path Cesta; NULL = výchozí soubor podle stroje.
 */
static void watch_action_save(const char *path)
{
    if (watch_save_to_filepath(path)) {
        char *def = path ? NULL : watch_default_filepath();
        watch_status(false, _("Saved to %s"), path ? path : (def ? def : _("(default)")));
        if (def) g_free(def);
    } else {
        watch_status(true, "%s", _("Save failed (I/O error)"));
    }
}

/**
 * @brief Otevře souborový dialog okna.
 * @param key       Klíč dialogu (WatchSaveDialog, WatchLoadDialog).
 * @param title     Přeložený titulek.
 * @param overwrite true = dialog ukládání (s dotazem na přepsání).
 */
static void watch_open_file_dialog(const char *key, const char *title, bool overwrite)
{
    IGFD::FileDialogConfig config;
    char *def = watch_default_filepath();
    config.path = def ? def : ".";
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles;
    if (overwrite) config.flags |= ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_LISTS, config);
    ImGuiFileDialog::Instance()->OpenDialog(key, title, ".watch,.*", config);
    if (def) g_free(def);
}

/**
 * @brief Uloží současné hodnoty všech řádků (i skrytých filtrem) jako snímek; tabulka pak ukazuje sloupec Delta.
 * @param total Počet řádků.
 */
static void watch_action_snapshot(size_t total)
{
    watch_snapshot_begin(ImGui::GetFrameCount());
    for (size_t i = 0; i < total; i++) {
        const st_WATCH_ROW *rr = watch_get(i);
        if (!rr) continue;
        if (watch_type_has_format(rr->type) || rr->type == WATCH_TYPE_BIT) {
            watch_snapshot_put(rr->id, rr->type, watch_read_int(rr), NULL, 0);
        } else {
            uint8_t buf[WATCH_LENGTH_MAX_BYTES];
            size_t got = 0;
            watch_read_bytes(rr, buf, sizeof(buf), &got);
            watch_snapshot_put(rr->id, rr->type, 0, buf, got);
        }
    }
    /* stavový řádek ukazuje snímek sám */
    g_wu.status_msg[0] = '\0';
}

/* ================================================================
 * Části okna
 * ================================================================ */

/**
 * @brief Nabídková lišta okna: "File" a "View".
 * @param total Počet řádků.
 */
static void watch_render_menubar(size_t total)
{
    if (!ui_tool_menubar_begin()) return;
    if (ImGui::BeginMenu(_L("File##watch_menu_file"))) {
        if (ImGui::MenuItem(_L("Save##watch_save"))) watch_action_save(NULL);
        ui_tooltip(_("Save to default per-arch .watch file."));
        if (ImGui::MenuItem(_L("Save As...##watch_saveas"))) watch_open_file_dialog("WatchSaveDialog", _("Save Watches As..."), true);
        ui_tooltip(_("Save watches to a chosen file."));
        if (ImGui::MenuItem(_L("Load...##watch_loadfrom"))) watch_open_file_dialog("WatchLoadDialog", _("Load Watches From..."), false);
        ui_tooltip(_("Replace current watches with file content."));
        ImGui::Separator();
        if (ImGui::MenuItem(_L("Clear All...##watch_clrall"), NULL, false, total > 0)) g_wu.confirm_clear_all = true;
        ui_tooltip(_("Remove all watch entries (with confirmation)."));
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(_L("View##watch_menu_view"))) {
        if (ImGui::MenuItem(_L("Highlight changes##watch_hl"), NULL, g_wu.highlight_changes)) {
            g_wu.highlight_changes = !g_wu.highlight_changes;
            watch_cfg_set_highlight_changes(g_wu.highlight_changes);
        }
        ui_tooltip(_("Briefly color value cells when they change. Green=up, Red=down, Yellow=string changed."));
        if (ImGui::MenuItem(_L("Clear Snapshot##watch_snapclr"), NULL, false, watch_snapshot_active())) {
            watch_snapshot_clear();
            g_wu.status_msg[0] = '\0';
        }
        ui_tooltip(_("Clear snapshot baseline (Delta column hides)."));
        ImGui::EndMenu();
    }
    ui_tool_menubar_end();
}

/**
 * @brief Nástrojová lišta: Add, filtr, Snapshot, vpravo počet vybraných a Delete.
 * @param visible Počet řádků, které prošly filtrem.
 * @param total   Počet všech řádků.
 */
static void watch_render_toolbar(size_t visible, size_t total)
{
    ui_toolbar_begin("watch_toolbar");
    if (ui_toolbar_button(_L("Add##watch_add_btn"), ICON_LC_PLUS, true, _("Add a new watch entry."))) watch_request_add();
    ui_test_mark("watch.add");
    ui_filter_field("watch_filter", g_wu.filter, sizeof(g_wu.filter), _("Filter by name, expression, address..."), visible, total, WATCH_FILTER_W);
    ui_tooltip(_("Filter matches watch name, expression text, hex address or type label (case-insensitive substring)."));
    if (ui_toolbar_button(_L("Snapshot##watch_snap"), ICON_LC_CAMERA, total > 0,
                          _("Capture current values as baseline. Adds Delta column showing change since snapshot.")))
        watch_action_snapshot(total);

    ui_toolbar_right();
    char sel[64];
    snprintf(sel, sizeof(sel), _("%zu selected"), g_wu.selected.size());
    ui_toolbar_text(sel);
    if (ui_toolbar_button(_L("Delete##watch_delsel"), ICON_LC_TRASH_2, !g_wu.selected.empty(), _("Delete selected watches (confirm if more than one).")))
        watch_request_delete_selected();
    ui_toolbar_end();
}

/**
 * @brief Vykreslí řádek tabulky.
 * @param i           Index řádku v úložišti.
 * @param snap_active true = tabulka má sloupec Delta.
 */
static void watch_render_row(size_t i, bool snap_active)
{
    const st_WATCH_ROW *r = watch_get(i);
    if (!r || !watch_filter_match(r)) return;
    const int row_id = r->id;
    bool selected = g_wu.selected.count(row_id) > 0;
    bool open_ctx = false;
    bool dbl = false;

    ImGui::PushID(row_id);
    ui_tool_table_row(selected);
    if (ui_checkbox("##watch_sel", &selected)) {
        if (selected) g_wu.selected.insert(row_id);
        else g_wu.selected.erase(row_id);
    }

    /* úchop: zdroj i cíl tahu; nese index řádku platný v tomto snímku */
    ImGui::TableSetColumnIndex(1);
    {
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x, h = ui_px(UI_TOOL_ROW_H);
        ImGui::InvisibleButton("##watch_drag", ImVec2(w > 1.0f ? w : 1.0f, h));
        const ImU32 col = ui_col(ImGui::IsItemHovered() || ImGui::IsItemActive() ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY);
        const float is = ui_px(UI_ICON_SIZE);
        if (!ui_draw_icon(ImGui::GetWindowDrawList(), ImVec2(floorf(pos.x + (w - is) * 0.5f), floorf(pos.y + (h - is) * 0.5f)), is, ICON_LC_GRIP_VERTICAL, col))
            ImGui::GetWindowDrawList()->AddText(ImVec2(pos.x, floorf(pos.y + (h - ImGui::GetFontSize()) * 0.5f)), col, "::");
        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
            int src_idx = (int)i;
            ImGui::SetDragDropPayload("WATCH_ROW_IDX", &src_idx, sizeof(src_idx));
            ImGui::TextUnformatted((r->name && r->name[0]) ? r->name : _("(anon)"));
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("WATCH_ROW_IDX");
            if (payload && payload->DataSize == (int)sizeof(int)) {
                const int src_idx = *(const int *)payload->Data;
                if (src_idx != (int)i && src_idx >= 0) watch_move(src_idx, (int)i);
            }
            ImGui::EndDragDropTarget();
        }
        ui_tooltip(_("Drag to reorder this watch row."));
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) open_ctx = true;
    }

    /* jméno: značka původu a text; dvojklik nebo nabídka začne přejmenování */
    ImGui::TableSetColumnIndex(2);
    if (g_wu.editing_id == row_id) {
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (g_wu.edit_focus_pending) {
            ImGui::SetKeyboardFocusHere();
            g_wu.edit_focus_pending = false;
        }
        const bool done = ImGui::InputText("##watch_edit_name", g_wu.edit_buf, sizeof(g_wu.edit_buf),
                                           ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        /* Enter a ztráta fokusu po změně ukládají; Esc (fokus v poli) a odchod beze změny ne */
        if (done || ImGui::IsItemDeactivatedAfterEdit()) {
            if (!ImGui::IsKeyPressed(ImGuiKey_Escape, false)) watch_rename((int)i, g_wu.edit_buf);
            g_wu.editing_id = -1;
        } else if (ImGui::IsItemDeactivated()) {
            g_wu.editing_id = -1;
        }
    } else {
        owner_badge_render_cell(r->cmd_origin);
        ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP * 0.5f));
        const bool anon = !(r->name && r->name[0]);
        ui_tool_cell_text("##name", anon ? _("(anon)") : r->name, anon ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT, false, false, &dbl);
        ui_tooltip(_("Double-click to rename. Right-click for context menu."));
        if (dbl) watch_begin_rename(r);
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) open_ctx = true;
    }

    /* adresa, nebo text výrazu (celý v bublině spolu s režimem a vyhodnocenou adresou) */
    ImGui::TableSetColumnIndex(3);
    if (r->mode == WATCH_MODE_ADDRESS) {
        ui_tool_cell_hex("##addr", r->addr, 4, NULL);
    } else {
        const char *full = r->expr_text ? r->expr_text : "";
        ui_tool_cell_text("##addr", full, UI_COL_TEXT, true, false, NULL);
        char tip[512];
        if (r->mode == WATCH_MODE_EXPR_DEREF && !watch_get_expr_error(r))
            snprintf(tip, sizeof(tip), "[%s]\n%s\n-> 0x%04X", watch_mode_short_label(r->mode), full, (unsigned)watch_eval_expr_as_addr(r));
        else snprintf(tip, sizeof(tip), "[%s]\n%s", watch_mode_short_label(r->mode), full);
        ui_tooltip(tip);
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) open_ctx = true;

    ImGui::TableSetColumnIndex(4);
    {
        char tbuf[32];
        if (r->type == WATCH_TYPE_BIT) snprintf(tbuf, sizeof(tbuf), "bit.%u", (unsigned)r->bit_index);
        else if (watch_type_has_length(r->type)) snprintf(tbuf, sizeof(tbuf), "%s[%u]", watch_type_label(r->type), (unsigned)r->length);
        else snprintf(tbuf, sizeof(tbuf), "%s", watch_type_label(r->type));
        ui_tool_cell_text("##type", tbuf, UI_COL_TEXT_SECONDARY, true, false, NULL);
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) open_ctx = true;
    }

    /* hodnota a její nabídka: formát zobrazení (jen číselné typy) a Reset min/max */
    ImGui::TableSetColumnIndex(5);
    watch_render_value(r);
    if (ImGui::BeginPopupContextItem("###watch_value_ctx")) {
        if (watch_type_has_format(r->type)) {
            ImGui::TextDisabled("%s", _("Display format"));
            ImGui::Separator();
            for (size_t fi = 0; fi < sizeof(g_all_fmts) / sizeof(g_all_fmts[0]); fi++) {
                const en_WATCH_FMT f = g_all_fmts[fi];
                if (ImGui::MenuItem(watch_fmt_label(f), NULL, f == r->fmt)) watch_set_fmt((int)i, f);
            }
            ImGui::Separator();
        }
        if (ImGui::MenuItem(_L("Reset min/max##watch_ctx_resetmm"))) watch_cache_reset_one(row_id);
        ui_tooltip(_("Clear min/max tracking and changes count for this row."));
        ImGui::EndPopup();
    }

    int col = 6;
    if (snap_active) {
        ImGui::TableSetColumnIndex(col++);
        watch_render_delta(r);
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) open_ctx = true;
    }

    ImGui::TableSetColumnIndex(col);
    if (ui_tool_icon_button("##watch_del", ICON_LC_X, "x", _("Delete this watch (no confirm)."))) g_wu.pending_delete_id = row_id;

    /* nabídka řádku */
    if (open_ctx) ImGui::OpenPopup("###watch_row_ctx");
    if (ImGui::BeginPopup("###watch_row_ctx")) {
        if (ImGui::MenuItem(_L("Rename##watch_ctx_rename"))) g_wu.pending_rename_id = row_id;
        if (ImGui::MenuItem(_L("Delete##watch_ctx_del"))) g_wu.pending_delete_id = row_id;
        ImGui::Separator();
        if (ImGui::MenuItem(_L("Copy expression##watch_ctx_copy"))) {
            if (r->mode == WATCH_MODE_ADDRESS) {
                char abuf[16];
                snprintf(abuf, sizeof(abuf), "0x%04X", r->addr);
                ImGui::SetClipboardText(abuf);
            } else if (r->expr_text) {
                ImGui::SetClipboardText(r->expr_text);
            }
        }
        ui_tooltip(_("Copy address (hex) or expression text to clipboard."));
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

/**
 * @brief Tabulka řádků, nebo prázdný stav.
 * @param visible          Počet řádků, které prošly filtrem.
 * @param visible_selected Počet vybraných mezi nimi.
 * @param total            Počet všech řádků.
 * @param focus_id         ID řádku, na který se má tabulka posunout; 0 = žádný.
 */
static void watch_render_body(size_t visible, size_t visible_selected, size_t total, int focus_id)
{
    if (total == 0) {
        if (ui_empty_state(ICON_LC_EYE, _("No watches yet"), _("Add an address or an expression to see its value while the program runs."),
                           _L("Add Watch##watch_empty_add")))
            watch_request_add();
        return;
    }
    if (visible == 0) {
        if (ui_empty_state_ex(ICON_LC_SEARCH, _("No rows match the filter."), NULL, _L("Clear Filter##watch_empty_clear"), NULL)) g_wu.filter[0] = '\0';
        return;
    }
    const bool snap_active = watch_snapshot_active();
    if (!ui_tool_table_begin("###watch_tbl", snap_active ? 8 : 7, ImGuiTableFlags_None)) return;
    ImGui::TableSetupColumn("##col_sel", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, ui_px(UI_CHECKBOX_SIZE));
    ImGui::TableSetupColumn("##col_drag", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, ui_px(UI_ICON_SIZE));
    ImGui::TableSetupColumn(_("Name"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn(_("Address"), ImGuiTableColumnFlags_WidthFixed, ui_px(WATCH_COL_ADDR_W));
    ImGui::TableSetupColumn(_("Type"), ImGuiTableColumnFlags_WidthFixed, ui_px(WATCH_COL_TYPE_W));
    ImGui::TableSetupColumn(_("Value"), ImGuiTableColumnFlags_WidthStretch, 1.4f);
    if (snap_active) ImGui::TableSetupColumn(_("Delta"), ImGuiTableColumnFlags_WidthFixed, ui_px(WATCH_COL_DELTA_W));
    ImGui::TableSetupColumn("##col_del", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, ui_px(UI_CONTROL_H));
    ui_tool_table_headers();
    ImGui::TableSetColumnIndex(0);
    const int sel_all = ui_select_all_header("##watch_selall", visible_selected, visible);
    if (sel_all >= 0) {
        /* jen zobrazené řádky (jako dřív): výběr skrytých filtrem se nemění */
        for (size_t i = 0; i < total; i++) {
            const st_WATCH_ROW *v = watch_get(i);
            if (!v || !watch_filter_match(v)) continue;
            if (sel_all) g_wu.selected.insert(v->id);
            else g_wu.selected.erase(v->id);
        }
    }
    for (size_t i = 0; i < total; i++) {
        watch_render_row(i, snap_active);
        if (focus_id > 0) {
            const st_WATCH_ROW *rr = watch_get(i);
            if (rr && rr->id == focus_id) {
                ImGui::SetScrollHereY(0.5f);
                focus_id = 0;
            }
        }
    }
    ui_tool_table_end();
}

/**
 * @brief Stavový řádek: snímek a výsledek poslední akce vlevo, počet řádků vpravo.
 * @param visible Počet řádků, které prošly filtrem.
 * @param total   Počet všech řádků.
 */
static void watch_render_statusline(size_t visible, size_t total)
{
    char left[768];
    left[0] = '\0';
    if (watch_snapshot_active()) {
        int delta = ImGui::GetFrameCount() - watch_snapshot_frame();
        if (delta < 0) delta = 0;
        snprintf(left, sizeof(left), _("Snapshot @ frame %d  (\xCE\x94 %d frames)"), watch_snapshot_frame(), delta);
    } else if (total > 0) {
        snprintf(left, sizeof(left), "%s", _("No snapshot"));
    }
    if (g_wu.status_msg[0]) {
        if (left[0]) g_strlcat(left, "  |  ", sizeof(left));
        g_strlcat(left, g_wu.status_msg, sizeof(left));
    }
    char right[96];
    right[0] = '\0';
    if (total > 0) {
        if (g_wu.filter[0]) snprintf(right, sizeof(right), _("%zu / %zu rows"), visible, total);
        else snprintf(right, sizeof(right), _("%zu rows"), total);
    }
    ui_statusline(left, g_wu.status_error && g_wu.status_msg[0], right);
}

/** @brief Potvrzovací modály okna (smazání vybraných, smazání všech, nahrazení ze souboru). */
static void watch_render_modals(void)
{
    char text[1024];
    snprintf(text, sizeof(text), _("Delete %zu selected watch(es)?"), g_wu.selected.size());
    if (ui_confirm_modal("watch_confirm_bulkdel", &g_wu.confirm_bulk_delete, _("Delete Selected Watches?"), text, _L("Delete##watch_bulkdel_ok"),
                         true) == 1)
        watch_delete_selected();

    if (ui_confirm_modal("watch_confirm_clrall", &g_wu.confirm_clear_all, _("Clear All Watches?"),
                         _("Remove all watch entries? This cannot be undone."), _L("Clear##watch_clrall_ok"), true) == 1) {
        watch_clear_storage();
        g_wu.editing_id = -1;
        g_wu.selected.clear();
        watch_status(false, "%s", _("All watches cleared"));
    }

    snprintf(text, sizeof(text), _("Loading from:\n%s\n\nReplace all current watches?"), g_wu.pending_load_path.c_str());
    const int load = ui_confirm_modal("watch_confirm_load", &g_wu.confirm_load, _("Replace Watches?"), text, _L("Replace##watch_load_ok"), true);
    if (load == 1) {
        if (watch_load_from_filepath(g_wu.pending_load_path.c_str())) watch_status(false, _("Loaded from %s"), g_wu.pending_load_path.c_str());
        else watch_status(true, "%s", _("Load failed (parse/I/O error)"));
        g_wu.editing_id = -1;
        g_wu.selected.clear();
    }
    if (load >= 0) g_wu.pending_load_path.clear();
}

/** @brief Souborové dialogy okna: uložení hned, načtení až po potvrzení v modálu. */
static void watch_render_file_dialogs(void)
{
    ImGuiFileDialog *fd = ImGuiFileDialog::Instance();
    if (ui_file_dialog_display("WatchSaveDialog")) {
        if (fd->IsOk()) watch_action_save(fd->GetFilePathName().c_str());
        fd->Close();
    }
    if (ui_file_dialog_display("WatchLoadDialog")) {
        if (fd->IsOk()) {
            g_wu.pending_load_path = fd->GetFilePathName();
            g_wu.confirm_load = true;
        }
        fd->Close();
    }
}

/**
 * @brief Vykreslí okno Watch.
 *
 * Při prvním volání převezme nastavení zvýraznění z konfigurace. Každý
 * snímek uklidí paměť změn po smazaných řádcích a po resetu stroje
 * (g_mzarch_main.reset_count, čteno bez zámku; zpoždění o snímek nevadí)
 * ji celou vynuluje.
 *
 * @param p_open Příznak otevření okna; křížek ho nastaví na false. NULL nebo false = nic se nekreslí.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void watch_window_render(bool *p_open)
{
    if (!p_open || !*p_open) return;

    static bool s_cfg_synced = false;
    if (!s_cfg_synced) {
        g_wu.highlight_changes = watch_cfg_get_highlight_changes();
        g_wu.highlight_fade_ms = watch_cfg_get_highlight_fade_ms();
        if (g_wu.highlight_fade_ms < 1) g_wu.highlight_fade_ms = 500;
        s_cfg_synced = true;
    }
    watch_ui_prune_stale_cache();

    static unsigned s_last_reset_count = 0;
    static bool s_reset_count_initialized = false;
    if (!s_reset_count_initialized) {
        s_last_reset_count = g_mzarch_main.reset_count;
        s_reset_count_initialized = true;
    } else if (g_mzarch_main.reset_count != s_last_reset_count) {
        s_last_reset_count = g_mzarch_main.reset_count;
        watch_cache_reset_all();
    }

    const st_UI_WINDOW_SPEC spec = {_("Watch###watch_panel"), "watch_panel", WATCH_WIN_W, WATCH_WIN_H, WATCH_WIN_MIN_W, WATCH_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_TOOL};
    if (!ui_window_begin(&spec, p_open)) {
        ui_window_end();
        return;
    }

    /* požadavek z MCP Activity: zrušit filtr, vybrat řádek a posunout se na něj; spotřebuje se i bez řádků */
    const int focus_id = g_wu.pending_focus_id;
    g_wu.pending_focus_id = 0;
    if (focus_id > 0) {
        g_wu.filter[0] = '\0';
        if (watch_find_index_by_id(focus_id) >= 0) {
            g_wu.selected.clear();
            g_wu.selected.insert(focus_id);
        }
    }

    const size_t total = watch_count();
    size_t visible = 0, visible_selected = 0;
    for (size_t i = 0; i < total; i++) {
        const st_WATCH_ROW *v = watch_get(i);
        if (!v || !watch_filter_match(v)) continue;
        visible++;
        if (g_wu.selected.count(v->id) > 0) visible_selected++;
    }

    /* klávesa Delete = tlačítko Delete; ne při psaní do pole a ne pod otevřeným popupem */
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && ImGui::GetActiveID() == 0 && !ImGui::GetIO().WantTextInput &&
        ImGui::IsKeyPressed(ImGuiKey_Delete, false))
        watch_request_delete_selected();

    watch_render_menubar(total);
    watch_render_toolbar(visible, total);
    watch_render_add_popup();

    if (ImGui::BeginChild("##watch_body", ImVec2(0.0f, -ui_statusline_height()))) watch_render_body(visible, visible_selected, total, focus_id);
    ImGui::EndChild();
    watch_render_statusline(visible, total);

    /* odložené akce z řádků: přejmenování z nabídky a smazání řádku */
    if (g_wu.pending_rename_id >= 0) {
        const int idx = watch_find_index_by_id(g_wu.pending_rename_id);
        if (idx >= 0) watch_begin_rename(watch_get((size_t)idx));
        g_wu.pending_rename_id = -1;
    }
    if (g_wu.pending_delete_id >= 0) {
        watch_delete_by_id(g_wu.pending_delete_id);
        g_wu.pending_delete_id = -1;
    }

    watch_render_modals();
    watch_render_file_dialogs();
    ui_window_end();
}

/** @brief Přepne viditelnost okna Watch. */
void watch_window_show_hide(void)
{
    g_gui->showWatchWindow = !g_gui->showWatchWindow;
}

/**
 * @brief Otevře okno Watch a posune ho na řádek s daným ID (dvojklik v okně MCP Activity).
 *
 * Filtr se zruší a řádek se vybere při příštím vykreslení okna. ID, které
 * neodpovídá žádnému řádku (řádek mezitím zanikl), okno jen otevře.
 *
 * @param watch_id Stálé ID řádku (st_WATCH_ROW.id, od 1); <= 0 = nic.
 */
extern "C" void watch_window_focus_id(int watch_id)
{
    if (watch_id <= 0) return;
    g_gui->showWatchWindow = true;
    g_wu.pending_focus_id = watch_id;
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
