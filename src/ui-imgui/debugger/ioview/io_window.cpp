/**
 * @file   io_window.cpp
 * @brief  Okno I/O Ports: přehled portů podle zařízení (Overview) a historie přístupů na porty (History).
 *
 * Rozvržení shora dolů:
 *   - nabídková lišta: View (History Capacity, Heat Thresholds..., Reset
 *     Activity);
 *   - záložky Overview a History;
 *   - jedna řada nástrojů záložky;
 *   - tělo záložky;
 *   - stavový řádek: vlevo stav sledování (na záložce History chyba filtru),
 *     vpravo počet událostí historie a její kapacita.
 *
 * Záložka Overview: vlevo seznam zařízení s počty portů ("All" a sekce
 * katalogu, které mají na dané sestavě aspoň jeden port), vpravo tabulka
 * portů vybraného zařízení se sloupci Address | Name | Value | Bits | R/W |
 * Activity | Rec. V pohledu "All" dělí porty řádky s nadpisy sekcí. Port
 * s rozpisem bitů se rozbalí klikem na adresu; rozpis jsou další řádky
 * tabulky. Tabulka se skládá jednou za snímek do seznamu řádků stejné
 * výšky a kreslí se jen viditelné (ImGuiListClipper).
 *
 * Záložka History: tabulka událostí ringu historie (Frame | Line | Px | CPU
 * Cycle | PC | Type | Port | Address | Value | Description) a pod ní
 * panel s detailem vybrané události, oddělený tažnou lištou. Kreslí se jen
 * viditelné řádky nad seznamem událostí, které prošly filtrem; seznam se
 * doplňuje o přírůstek ringu a celý se přepočítá jen při změně filtru
 * (st_IO_HIST_VIEW). Výraz filtru se rozebírá jen při změně textu.
 *
 * Identita události: výběr, kontextová nabídka řádku i seznam řádků drží
 * pořadová čísla (io_window_logic.h), ne indexy v ringu; ty se po zaplnění
 * ringu s každou událostí posouvají. Výběr navíc drží kopii události
 * a zaniká, když se událost na jeho místě liší.
 *
 * Sledování: čítače aktivity a historii plní emu vlákno jen tehdy, když
 * o to žádá aspoň jeden klient (io_activity_tracking_set_client()); okno
 * je klientem, dokud je otevřené a zapnutý přepínač Track.
 *
 * Vlákna: okno kreslí UI vlákno. Stav čipů (port->read_value()), čítače
 * aktivity a ring historie čte přímo bez zámku; souběžný zápis emu vlákna
 * může na jeden snímek ukázat starší hodnotu. Masku zaznamenávaných portů
 * (g_io_history_record_enabled[]) zapisuje přímo (zápis bajtu). Ostatní
 * změny stavu jádra (nulování čítačů, kapacita, vyprázdnění historie,
 * přepočet zpětných volání) jdou příkazy fronty dbgapi.
 *
 * @par Licence:
 * GPL-3.0-or-later.
 */

#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <vector>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "i18n.h"
#include "ui-imgui/bootstrap/myimgui.h"

#include "io_window.h"
#include "io_window_logic.h"
#include "io_catalog_msgids.h"
#include "ui-imgui/debugger/breakpoints/bpt_edit_panel.h"
#include "ui-imgui/debugger/eventview/event_viewer_logic.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/debugger_state.h"
#include "ui-imgui/debugger/memmap/memmap_window.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

extern "C"
{
#include "emulator/debugger/io_catalog.h"
#include "emulator/debugger/io_activity.h"
#include "emulator/debugger/io_history.h"
#include "emulator/debugger/io_history_filter.h"
#include "emulator/debugger/debugger.h"
#include "emulator/debugger/symbols/sym_db.h"
#include "emulator/debugger/bookmarks/bookmarks.h"
/* g_gdg: číslo současného snímku pro stáří hodnoty z mezipaměti. */
#if MZARCH == 800
#include "emulator/mzarch/mz800/gdg/mz800_gdg.h"
#elif MZARCH == 1500
#include "emulator/mzarch/mz1500/gdg/mz1500_gdg.h"
#elif MZARCH == 700
#include "emulator/mzarch/mz700/gdg/mz700_gdg.h"
#endif
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"
}

/* ================================================================
 * Rozměry v logických pixelech (na pixely převádí ui_px())
 * ================================================================ */

/** @brief Výchozí šířka okna. */
#define IO_WIN_W 980.0f
/** @brief Výchozí výška okna. */
#define IO_WIN_H 580.0f
/** @brief Nejmenší šířka okna. */
#define IO_WIN_MIN_W 760.0f
/** @brief Nejmenší výška okna. */
#define IO_WIN_MIN_H 360.0f
/** @brief Šířka levého seznamu zařízení. */
#define IO_DEVICES_W 220.0f
/** @brief Nejmenší šířka dialogu prahů aktivity (delší popisky ho rozšíří). */
#define IO_HEAT_DIALOG_W 320.0f
/** @brief Šířka pole filtru v liště (lišta ho smí zúžit). */
#define IO_FILTER_W 300.0f
/** @brief Mezera mezi rozbalovací šipkou a adresou portu a mezi značkou a textem typu události. */
#define IO_ICON_GAP 4.0f
/** @brief Odsazení řádků rozpisu bitů od levé hrany tabulky. */
#define IO_DETAIL_INDENT 36.0f
/** @brief Mezera mezi značkou bitu a jeho významem v rozpisu bitů. */
#define IO_DETAIL_GAP 16.0f
/** @brief Velikost písma řádků rozpisu bitů a nadpisů sekcí. */
#define IO_DETAIL_FONT 13.0f
/** @brief Výška tažné lišty mezi tabulkou historie a panelem detailu. */
#define IO_SPLITTER_H 4.0f
/** @brief Nejmenší výška panelu detailu události. */
#define IO_DETAIL_MIN_H 60
/** @brief Největší výška panelu detailu události. */
#define IO_DETAIL_MAX_H 400
/** @brief Výchozí výška panelu detailu události. */
#define IO_DETAIL_DEFAULT_H 160
/** @brief Nejmenší výška tabulky historie nad panelem detailu. */
#define IO_HIST_TABLE_MIN_H 84.0f
/** @brief Průhlednost červeného podkladu řádku portu nad prahem "horký" (0 až 255). */
#define IO_HOT_BG_ALPHA 44
/** @brief Jak dlouho zůstane zvýrazněný řádek portu, na který skočilo jiné okno, v sekundách. */
#define IO_JUMP_HIGHLIGHT_S 1.5
/** @brief Stáří hodnoty z mezipaměti (ve snímcích emulace), od kterého se kreslí zašedle (asi 10 s při 50 Hz). */
#define IO_CACHE_STALE_FRAMES 500u

/** @brief ID lišty záložek okna (pro ui_tabs_request_select()). */
#define IO_TABS_ID "io_tabs"

/** @brief Záložky okna; hodnota je index záložky v liště. */
enum en_IO_TAB {
    IO_TAB_OVERVIEW = 0, /**< přehled portů */
    IO_TAB_HISTORY,      /**< historie přístupů */
    IO_TAB_COUNT
};

/**
 * @brief Převede adresu položky katalogu portů na adresu, pod kterou je port v čítačích aktivity.
 *
 * Čítače aktivity se indexují celou šestnáctibitovou adresou sběrnice při
 * IN / OUT (obsah BC).
 *
 * - Osmibitový port (adresa do 0xFF): vrací ji beze změny; horní bajt
 *   sběrnice je libovolný a čítače se sčítají přes všech 256 hodnot
 *   (funkce io_activity_*_8bit()).
 * - MMIO 0xE000 až 0xE008 (zrcadlo MZ-700): čítače vede paměťový háček pod
 *   adresou paměti, vrací ji beze změny.
 * - Rodina 0xCF<RR> (zápis Sharp: port 0xCF, registr RR): adresa sběrnice
 *   je (RR << 8) | 0xCF, bajty se prohodí.
 *
 * @param catalog_addr Adresa položky katalogu (port->addr).
 * @return Adresa pro čítače aktivity a pro filtr historie port16.
 */
static inline uint16_t io_catalog_to_bus_addr ( uint16_t catalog_addr )
{
    if ( catalog_addr <= 0xFF ) return catalog_addr;
    if ( catalog_addr >= 0xE000 && catalog_addr <= 0xE008 ) return catalog_addr;
    const uint8_t lo = (uint8_t) ( catalog_addr >> 8 );
    const uint8_t hi = (uint8_t) ( catalog_addr & 0xFF );
    return (uint16_t) ( ( (uint16_t) hi << 8 ) | lo );
}


/* ========================================================================= */
/*  Sekce katalogu (zařízení) a stav okna                                    */
/* ========================================================================= */

namespace {

/**
 * @brief Sekce katalogu portů = zařízení v levém seznamu.
 *
 * Port patří do první sekce, jejíž `match_prefix` je začátkem jeho jména
 * v katalogu. Pořadí pole je pořadí v seznamu zařízení a v pohledu "All".
 */
struct SectionGroup {
    const char *id;           /**< stálé ID (ID prvků ImGui, testy) */
    const char *display;      /**< anglický název, klíč překladu (N_()) */
    const char *match_prefix; /**< začátek jména portu v katalogu */
};


/**
 * @brief Sekce v pořadí zobrazení (zhruba podle adres).
 *
 * Poznámky k jednotlivým sekcím:
 * - "memext": samostatná karta rozšíření paměti s jediným portem 0xE7,
 *   není to banking (porty 0xE0 až 0xE6 jsou v sekci "memory"); viz
 *   mz800-knowledge public/reference/agent/hw/23-memext.md.
 * - "psg_1500": MZ-1500 má dva čipy SN76489; položky mají v katalogu
 *   prefix "PSG stereo -", na ostatních sestavách je sekce prázdná.
 * - "voice": konektor hlasové karty MZ-1M08, jen MZ-1500.
 * - "mmio": 9 položek 0xE000 až 0xE008 (PPI, CTC a GDG mapované do
 *   paměti); na MZ-800 a MZ-1500 zrcadlo režimu MZ-700, na MZ-700 jediný
 *   přístup.
 * - "devices": volitelná zařízení devbus (jen připojená), položky mají
 *   prefix "Device - " (devdoc/devbus.md).
 */
static const SectionGroup g_sections[] = {
    { "gdg",       N_("GDG video"),                 "GDG -" },
    { "ppi8255",   N_("8255 PPI"),                  "8255 PPI -" },
    { "ctc8253",   N_("8253 CTC"),                  "8253 CTC -" },
    { "fdc",       N_("FDC (standard)"),            "FDC -" },
    { "fdc1",      N_("FDC1 (secondary)"),          "FDC1 -" },
    { "memory",    N_("Memory banking"),            "Memory bank -" },
    { "memext",    N_("Memory expansion (MemExt)"), "Memory ext -" },
    { "psg",       N_("PSG sound"),                 "PSG -" },
    { "psg_1500",  N_("PSG (stereo SN76489 x2)"),   "PSG stereo -" },
    { "voice",     N_("Voice card (MZ-1M08)"),      "Voice card -" },
    { "joystick",  N_("Joystick"),                  "JOY" },
    { "pioz80",    N_("Z80 PIO"),                   "Z80 PIO -" },
#if MZARCH == 700
    { "mmio",      N_("Mem-mapped IO"),             "MMIO -" },
#else
    { "mmio",      N_("MZ-700 mem-mapped IO"),      "MMIO -" },
#endif
    { "cmthack",   N_("CMT loader hack"),           "CMT hack -" },
    { "unicard",   N_("Unicard (SD/FAT storage)"),  "Unicard -" },
    { "ramdisk",   N_("Ramdisk (Pezik / Std)"),     "Ramdisk -" },
    { "ide8",      N_("IDE8 (8-bit ATA)"),          "IDE8 -" },
    { "qdisk",     N_("QDISK (Z80 SIO)"),           "QDISK -" },
    { "devices",   N_("Expansion devices"),         "Device -" },
};
/** @brief Počet sekcí v g_sections. */
static const int g_sections_count = (int) ( sizeof ( g_sections ) / sizeof ( g_sections[0] ) );

/** @brief Index zbytkové sekce "Other" pro porty, jejichž jméno neodpovídá žádné sekci (běžně je prázdná). */
#define IO_SECTION_OTHER g_sections_count
/** @brief Počet sekcí včetně zbytkové. */
#define IO_SECTION_SLOTS ( g_sections_count + 1 )
/** @brief Kapacita polí indexovaných sekcí. */
#define IO_UI_MAX_SECTIONS 32
static_assert ( sizeof ( g_sections ) / sizeof ( g_sections[0] ) + 1 <= IO_UI_MAX_SECTIONS,
                "per-section arrays are too small for g_sections" );
/** @brief Hodnota výběru zařízení pro pohled "All". */
#define IO_DEVICE_ALL ( -1 )


/**
 * @brief Stav okna I/O Ports.
 *
 * Do konfigurace ([IO_PORTS_PANEL]) se ukládá `auto_follow`,
 * `cfg_tracking_active`, `detail_panel_height` a oba prahy aktivity; pro
 * obsluhu konfigurace jsou to typy int. Ostatní žije do konce běhu.
 *
 * Invarianty: `device` je IO_DEVICE_ALL nebo index sekce 0 až
 * IO_SECTION_OTHER; `selected_seq` je EVW_SEQ_NONE, nebo pořadové číslo
 * události, jejíž kopie je v `selected_event`; totéž platí pro `ctx_seq`
 * a `ctx_event`; `detail_panel_height` je v IO_DETAIL_MIN_H až
 * IO_DETAIL_MAX_H.
 */
struct IoUiState {
    /* --- Overview --- */
    char filter[128] = "";                 /**< filtr portů (podřetězec ve jménu, adrese nebo směru) */
    int  device = IO_DEVICE_ALL;           /**< zařízení vybrané v levém seznamu */
    std::vector<unsigned char> expanded;   /**< rozbalený rozpis bitů, indexováno položkou katalogu */
    int  jump_port = -1;                   /**< adresa portu, na který se má Overview posunout; -1 = žádná */
    int  filter_clear_frames = 0;          /**< počet snímků, po které se filtr po vykreslení pole ještě maže (skok na skrytý port) */
    int  jump_highlight_cat = -1;          /**< položka katalogu zvýrazněná po skoku; -1 = žádná */
    double jump_highlight_until = 0.0;     /**< čas ImGui, do kdy zvýraznění po skoku trvá */

    /* --- sledování --- */
    int  tracking_enable = 1;              /**< přepínač Track */
    int  cfg_tracking_active = 1;          /**< volba Track pro konfiguraci (uplatní se při otevření okna) */
    bool was_open_last_frame = false;      /**< okno se v minulém snímku kreslilo (hrana otevření) */

    /* --- History --- */
    char history_filter[128] = "";         /**< výraz filtru historie (io_history_filter.h) */
    char history_filter_parsed[128] = "";  /**< text, ze kterého je rozebraný současný filtr */
    bool hf_valid = false;                 /**< filtr byl aspoň jednou rozebrán */
    bool hf_ok = true;                     /**< poslední rozbor uspěl */
    bool hf_uses_name = false;             /**< filtr porovnává jméno portu */
    char hf_err[80] = "";                  /**< chyba posledního rozboru */
    unsigned hf_gen = 0;                   /**< číslo rozboru (změna = přepočítat seznam řádků) */
    int  auto_follow = 1;                  /**< přepínač Follow (int kvůli konfiguraci) */
    uint64_t selected_seq = EVW_SEQ_NONE;  /**< vybraná událost */
    st_IO_HISTORY_EVENT selected_event = {}; /**< kopie vybrané události */
    uint64_t ctx_seq = EVW_SEQ_NONE;       /**< událost, pro kterou je otevřená kontextová nabídka řádku */
    st_IO_HISTORY_EVENT ctx_event = {};    /**< kopie události kontextové nabídky */
    bool ctx_request = false;              /**< žádost o otevření kontextové nabídky řádku (pravý klik v tomto snímku) */
    int  detail_panel_height = IO_DETAIL_DEFAULT_H; /**< výška panelu detailu v logických px */
    bool pc_popup_open = false;            /**< žádost o otevření nabídky tlačítka PC */
    uint16_t pc_popup_addr = 0;            /**< adresa PC pro nabídku tlačítka PC */

    /* --- nabídka View a dotazy --- */
    int  heat_text_active_threshold = 1;   /**< práh (přístupy za sekundu), od kterého má řádek portu zelený text */
    int  heat_bg_hot_threshold = 10000;    /**< práh, od kterého má řádek portu červený podklad */
    bool heat_popup_request = false;       /**< žádost o otevření formuláře prahů */
    bool confirm_clear = false;            /**< otevřený dotaz před vyprázdněním historie */
    bool confirm_capacity = false;         /**< otevřený dotaz před změnou kapacity */
    int  pending_capacity = 0;             /**< kapacita čekající na potvrzení */
    bool focus_pending = false;            /**< okno se má vynést do popředí (skok z jiného okna) */
};

}  /* anonymous namespace */


/** @brief Stav okna. */
static IoUiState g_io_ui;

/** @brief Záložka zvolená v naposledy kresleném snímku okna. */
static int s_active_tab = IO_TAB_OVERVIEW;


extern "C" void io_window_heat_thresholds ( int *text_active, int *bg_hot )
{
    if ( text_active ) *text_active = g_io_ui.heat_text_active_threshold;
    if ( bg_hot ) *bg_hot = g_io_ui.heat_bg_hot_threshold;
}


extern "C" void io_window_request_show_port ( uint16_t addr )
{
    g_gui->showIoWindow = true;
    g_io_ui.jump_port = (int) addr;
    g_io_ui.focus_pending = true;
    ui_tabs_request_select ( IO_TABS_ID, IO_TAB_OVERVIEW );
}


/* ========================================================================= */
/*  Pomocné funkce                                                           */
/* ========================================================================= */

/**
 * @brief Maska MZ_AVAIL_* sestavy, pro kterou je binárka přeložená.
 * @return Maska pro porovnání s st_IO_PORT_DESC::available_for_mzarch.
 */
static unsigned io_window_current_arch_mask ( void )
{
#if MZARCH == 800
    return MZ_AVAIL_800;
#elif MZARCH == 1500
    return MZ_AVAIL_1500;
#elif MZARCH == 700
    return MZ_AVAIL_700;
#else
    return MZ_AVAIL_ALL;
#endif
}


/**
 * @brief Text směru portu.
 * @param dir Směr.
 * @return "R", "W", "R/W" nebo "?".
 */
static const char *io_window_dir_str ( en_IO_PORT_DIR dir )
{
    switch ( dir ) {
        case IO_PORT_DIR_R:  return "R";
        case IO_PORT_DIR_W:  return "W";
        case IO_PORT_DIR_RW: return "R/W";
        default: return "?";
    }
}


/**
 * @brief Je položka katalogu port, který se na této sestavě ukazuje?
 *
 * @param i   Index položky katalogu.
 * @param[out] out Položka; smí být NULL.
 * @return true = položka je přítomná (připojené zařízení), má jméno a platí pro sestavu binárky.
 */
static bool io_port_listed ( size_t i, const st_IO_PORT_DESC **out )
{
    if ( !io_catalog_present ( i ) ) return false;
    const st_IO_PORT_DESC *p = io_catalog_at ( i );
    if ( !p || !p->name ) return false;
    if ( p->available_for_mzarch != 0 && ( p->available_for_mzarch & io_window_current_arch_mask ( ) ) == 0 ) return false;
    if ( out ) *out = p;
    return true;
}


/**
 * @brief Sekce, do které port patří.
 * @param port Port; nesmí být NULL a musí mít jméno.
 * @return Index sekce v g_sections, nebo IO_SECTION_OTHER, když jméno neodpovídá žádné.
 */
static int io_port_section ( const st_IO_PORT_DESC *port )
{
    for ( int s = 0; s < g_sections_count; s++ ) {
        const size_t pl = strlen ( g_sections[s].match_prefix );
        if ( strncmp ( port->name, g_sections[s].match_prefix, pl ) == 0 ) return s;
    }
    return IO_SECTION_OTHER;
}


/**
 * @brief Přeložený název sekce.
 * @param section Index sekce 0 až IO_SECTION_OTHER.
 * @return Název (paměť katalogu překladů nebo literál).
 */
static const char *io_section_name ( int section )
{
    if ( section < 0 || section >= g_sections_count ) return _("Other");
    return _( g_sections[section].display );
}


/**
 * @brief Je položka katalogu portem namapovaným do paměti (MMIO 0xE000 až 0xE008)?
 * @param addr Adresa položky katalogu.
 * @return true = přístup jde přes paměť, ne přes IORQ.
 */
static bool io_addr_is_mmio ( uint16_t addr )
{
    return addr >= 0xE000 && addr <= 0xE008;
}


/**
 * @brief Je položka katalogu z rodiny 0xCF<RR> (registry GDG volené horním bajtem adresy)?
 * @param addr Adresa položky katalogu.
 * @return true = 0xCF01 až 0xCF07.
 */
static bool io_addr_is_cf_family ( uint16_t addr )
{
    return addr >= 0xCF01 && addr <= 0xCF07;
}


/**
 * @brief Projde port filtrem záložky Overview?
 *
 * Filtr je podřetězec bez ohledu na velikost písmen; hledá se ve jméně
 * portu, v adrese zapsané hex čtyřmi i dvěma číslicemi a ve směru
 * (R, W, R/W). Stačí jedna shoda.
 *
 * @param port   Port.
 * @param filter Text filtru; NULL nebo prázdný = projde vše.
 * @return true = port se ukazuje.
 */
static bool io_filter_match ( const st_IO_PORT_DESC *port, const char *filter )
{
    if ( !filter || !filter[0] ) return true;
    if ( ui_filter_match ( filter, port->name ) ) return true;
    char hex[8];
    snprintf ( hex, sizeof ( hex ), "%04X", (unsigned) port->addr );
    if ( ui_filter_match ( filter, hex ) ) return true;
    snprintf ( hex, sizeof ( hex ), "%02X", (unsigned) ( port->addr & 0xFF ) );
    if ( ui_filter_match ( filter, hex ) ) return true;
    return ui_filter_match ( filter, io_window_dir_str ( port->direction ) );
}


/**
 * @brief Číslice adresy portu tak, jak se zapisuje: 0xCF<RR> a MMIO čtyřmi číslicemi, ostatní dvěma.
 * @param addr     Adresa položky katalogu.
 * @param[out] out Číslice bez předpony.
 * @param out_size Velikost bufferu (aspoň 5).
 */
static void io_format_addr_digits ( uint16_t addr, char *out, size_t out_size )
{
    if ( io_addr_is_cf_family ( addr ) || io_addr_is_mmio ( addr ) ) snprintf ( out, out_size, "%04X", (unsigned) addr );
    else snprintf ( out, out_size, "%02X", (unsigned) ( addr & 0xFF ) );
}


/**
 * @brief Počet přístupů na port za sekundu ve směru, který položka katalogu popisuje.
 *
 * Čítače jsou zvlášť pro čtení a zápis: položka R bere čtení, W zápisy,
 * R/W součet obou. Osmibitový port se sčítá přes všech 256 hodnot horního
 * bajtu adresy.
 *
 * @param port Port.
 * @return Přístupy za poslední sekundu.
 */
static uint32_t io_port_hits_per_sec ( const st_IO_PORT_DESC *port )
{
    const bool is8 = ( port->addr <= 0xFF );
    const uint16_t bus = io_catalog_to_bus_addr ( port->addr );
    if ( port->direction == IO_PORT_DIR_RW ) {
        if ( is8 ) {
            return io_activity_get_hits_per_sec_8bit ( (uint8_t) port->addr, true )
                   + io_activity_get_hits_per_sec_8bit ( (uint8_t) port->addr, false );
        }
        return io_activity_get_hits_per_sec ( bus, true ) + io_activity_get_hits_per_sec ( bus, false );
    }
    const bool dir_in = ( port->direction == IO_PORT_DIR_R );
    return is8 ? io_activity_get_hits_per_sec_8bit ( (uint8_t) port->addr, dir_in ) : io_activity_get_hits_per_sec ( bus, dir_in );
}


/**
 * @brief Požádá emu vlákno o změnu kapacity ringu historie.
 *
 * Ring realokuje emu vlákno (dbg_ui_io_history_set_capacity()); přímé
 * volání z UI vlákna by souběžně se zápisem události mohlo zapisovat do
 * uvolněné paměti.
 *
 * @param requested Požadovaná kapacita.
 * @post Při úspěchu drží g_io_history_cfg_capacity skutečnou (oříznutou)
 *       kapacitu a historie je prázdná; při neúspěchu (příkaz se
 *       neprovedl včas) se nic nezměnilo.
 */
static void io_window_request_history_capacity ( int requested )
{
    (void) dbg_ui_io_history_set_capacity ( (uint32_t) requested, NULL );
}


/**
 * @brief Šířka sloupce, do které se vejde záhlaví i vzorek obsahu.
 *
 * @param header Přeložené jméno sloupce (kreslí se verzálkami písmem UI_FONT_SMALL).
 * @param sample Nejširší očekávaný obsah; NULL = jen záhlaví.
 * @param mono   true = obsah je neproporcionálním písmem.
 * @return Šířka v pixelech.
 * @pre Uvnitř snímku ImGui, základní písmo.
 */
static float io_column_width ( const char *header, const char *sample, bool mono )
{
    char upper[96];
    ui_text_upper ( upper, sizeof ( upper ), header ? header : "" );
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    float w = ceilf ( ImGui::CalcTextSize ( upper ).x );
    ImGui::PopFont ( );
    if ( sample ) {
        ImFont *font = mono ? ui_font_mono ( ) : NULL;
        if ( font ) ImGui::PushFont ( font, 0.0f );
        const float sw = ceilf ( ImGui::CalcTextSize ( sample ).x );
        if ( font ) ImGui::PopFont ( );
        if ( sw > w ) w = sw;
    }
    return w;
}


/**
 * @brief Nastaví sloupec tabulky: přeložené záhlaví se stálým ID.
 *
 * @param header Přeložené jméno sloupce.
 * @param id     Stálé ID sloupce (bez "##").
 * @param flags  Příznaky sloupce.
 * @param width  Šířka v pixelech (pevný sloupec) nebo váha (pružný).
 * @pre Po otevření tabulky, před záhlavím.
 */
static void io_setup_column ( const char *header, const char *id, ImGuiTableColumnFlags flags, float width )
{
    char name[128];
    snprintf ( name, sizeof ( name ), "%s##%s", header, id );
    ImGui::TableSetupColumn ( name, flags, width );
}


/**
 * @brief Bublina naposledy kresleného prvku, i když je zakázaný.
 *
 * ui_tooltip() se nad zakázaným prvkem neukáže; tady se text ukáže a zalomí
 * stejně.
 *
 * @param text Přeložený text.
 * @pre Hned po prvku (po ImGui::EndDisabled()).
 */
static void io_tooltip_disabled ( const char *text )
{
    if ( !text || !*text ) return;
    if ( !ImGui::IsItemHovered ( ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled ) ) return;
    ui_tooltip_show ( text );
}


/**
 * @brief Uplatní přepínač Track: přihlásí nebo odhlásí okno jako klienta sledování.
 *
 * Při změně výsledného příznaku sledování (g_io_window_tracking_active)
 * požádá emu vlákno o přepočet zpětných volání procesoru
 * (dbg_ui_debugger_state_recompute()); bez něj by čítače aktivity
 * a historie zůstaly prázdné. Volá se jednou za snímek okna, příkaz odejde
 * jen na hraně.
 *
 * @post g_io_ui.cfg_tracking_active odpovídá přepínači.
 */
static void io_tracking_apply ( void )
{
    if ( io_activity_tracking_set_client ( IO_TRACKING_CLIENT_IO_WINDOW, g_io_ui.tracking_enable != 0 ) ) {
        dbg_ui_debugger_state_recompute ( );
    }
    g_io_ui.cfg_tracking_active = g_io_ui.tracking_enable;
}


/**
 * @brief Přepínač Track v nástrojové liště.
 * @param mark Jméno značky pro testy (ui_test_mark()).
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
static void io_toolbar_track ( const char *mark )
{
    bool track = ( g_io_ui.tracking_enable != 0 );
    if ( ui_toolbar_toggle ( _L("Track##io_track"), ICON_LC_ACTIVITY, &track,
                             _("Count port activity and record the history while this window is open. Turn off to reduce overhead.") ) ) {
        g_io_ui.tracking_enable = track ? 1 : 0;
    }
    ui_test_mark ( mark );
}


/* ========================================================================= */
/*  Overview: model tabulky                                                  */
/* ========================================================================= */

/** @brief Druh řádku tabulky Overview. */
enum en_IO_OV_ROW {
    IO_OV_SECTION = 0, /**< nadpis sekce (jen v pohledu "All") */
    IO_OV_PORT,        /**< port */
    IO_OV_BIT,         /**< řádek rozpisu bitů: jedno pole bitů */
    IO_OV_DECODE,      /**< řádek rozpisu bitů: text dekodéru hodnoty */
    IO_OV_NOBITS       /**< řádek rozpisu bitů: port nemá co ukázat */
};

/**
 * @brief Jeden řádek tabulky Overview.
 *
 * Invarianty: u IO_OV_SECTION platí `section`, u ostatních `cat`; `line` je
 * index pole bitů (IO_OV_BIT).
 */
struct st_IO_OV_ROW {
    unsigned char kind; /**< en_IO_OV_ROW */
    short section;      /**< index sekce */
    int cat;            /**< index položky katalogu */
    short line;         /**< index pole bitů */
};

/**
 * @brief Hodnota portu přečtená v tomto snímku a její zvýraznění.
 *
 * Invarianty: `have == false` znamená, že `value` nemá význam; `cached`
 * a `stale` platí jen s `have`; `listed_frame` je číslo snímku ImGui, ve
 * kterém byl port naposledy v seznamu řádků.
 */
struct st_IO_LIVE {
    uint8_t value;       /**< hodnota */
    bool have;           /**< hodnota je známá */
    bool cached;         /**< hodnota je z mezipaměti posledního přístupu (port nemá zrcadlo) */
    bool stale;          /**< hodnota z mezipaměti je starší než IO_CACHE_STALE_FRAMES */
    uint32_t age;        /**< stáří hodnoty z mezipaměti ve snímcích emulace */
    bool changed;        /**< hodnota je právě zvýrazněná jako změněná */
    uint8_t mask;        /**< bity změněné při poslední změně (jen při `changed`) */
    int listed_frame;    /**< snímek ImGui posledního zařazení do seznamu řádků */
    st_UI_CHANGE chg;    /**< paměť zvýraznění změny */
    float tag_w;         /**< šířka nejširší značky bitu rozpisu v pixelech (jen u rozbaleného portu) */
};

/**
 * @brief Model záložky Overview sestavený jednou za snímek.
 *
 * Invarianty: `rows` obsahuje jen porty vybraného zařízení, které prošly
 * filtrem; `sec_total[s]` je počet portů sekce na této sestavě bez ohledu
 * na filtr, `sec_match[s]` počet těch, které filtrem prošly; `total`
 * a `match` jsou jejich součty; `live` má velikost katalogu.
 */
struct st_IO_OV_MODEL {
    std::vector<st_IO_OV_ROW> rows;       /**< řádky tabulky shora dolů */
    std::vector<st_IO_LIVE> live;         /**< hodnoty portů, indexováno položkou katalogu */
    size_t sec_total[IO_UI_MAX_SECTIONS]; /**< porty sekce na sestavě */
    size_t sec_match[IO_UI_MAX_SECTIONS]; /**< porty sekce, které prošly filtrem */
    size_t total;                         /**< porty na sestavě */
    size_t match;                         /**< porty, které prošly filtrem */
    int jump_row;                         /**< řádek, na který se má tabulka posunout; -1 = žádný */
};

static st_IO_OV_MODEL s_ov = {};

/** @brief Číslo snímku ImGui, ve kterém se okno naposledy kreslilo (ui_change_frame_gap()). */
static int s_change_frame = -1;

/**
 * @brief [test] Počet řádků portů nakreslených v posledním snímku záložky Overview se zeleným textem aktivity
 *        a s červeným podkladem; nuluje je io_render_overview_tab().
 */
static int s_test_rows_active = 0, s_test_rows_hot = 0;

/** @brief [test] Počet zařízení (bez řádku "All"), která seznam Device nakreslil v posledním snímku záložky Overview. */
static int s_test_devices_shown = 0;


/**
 * @brief Přečte současnou hodnotu portu: ze zrcadla čipu, jinak z mezipaměti posledního přístupu.
 *
 * Port bez zrcadla (read_value == NULL) bere poslední hodnotu, kterou
 * zachytily čítače aktivity: položka R hodnotu posledního čtení, ostatní
 * hodnotu posledního zápisu a teprve když žádná není, posledního čtení.
 *
 * @param port      Port.
 * @param[out] live Výsledek: value, have, cached, stale, age. Ostatní pole nemění.
 *
 * Vedlejší efekty: čte stav čipu a mezipaměť aktivity bez zámku.
 */
static void io_port_read_live ( const st_IO_PORT_DESC *port, st_IO_LIVE *live )
{
    live->value = 0;
    live->have = false;
    live->cached = false;
    live->stale = false;
    live->age = 0;
    if ( port->read_value ) {
        live->value = port->read_value ( );
        live->have = true;
        return;
    }
    const uint32_t cur_frame = (uint32_t) g_gdg.total_elapsed.screens;
    const bool is8 = ( port->addr <= 0xFF );
    const uint16_t bus = io_catalog_to_bus_addr ( port->addr );
    const bool prefer_in = ( port->direction == IO_PORT_DIR_R );
    uint8_t v = 0;
    uint32_t age = 0;
    bool got = is8 ? io_activity_get_last_value_8bit ( (uint8_t) port->addr, prefer_in, cur_frame, &v, &age )
                   : io_activity_get_last_value ( bus, prefer_in, cur_frame, &v, &age );
    if ( !got && !prefer_in ) {
        got = is8 ? io_activity_get_last_value_8bit ( (uint8_t) port->addr, true, cur_frame, &v, &age )
                  : io_activity_get_last_value ( bus, true, cur_frame, &v, &age );
    }
    if ( !got ) return;
    live->value = v;
    live->have = true;
    live->cached = true;
    live->age = age;
    live->stale = ( age >= IO_CACHE_STALE_FRAMES );
}


/**
 * @brief Má port rozpis bitů nebo dekodér hodnoty (dá se rozbalit)?
 * @param port Port.
 * @return true = řádek portu má rozbalovací šipku.
 */
static bool io_port_has_details ( const st_IO_PORT_DESC *port )
{
    return ( port->bits && port->bit_count > 0 ) || ( port->decode != NULL );
}


/**
 * @brief Značka jednoho pole bitů rozpisu: číslo bitu (rozsah bitů) a jeho hodnota.
 *
 * Jeden bit: "bit 3 [1]". Pole více bitů: "bits 1..0 [10] = 2 (0x2)".
 *
 * @param bit      Popis pole bitů.
 * @param value    Hodnota portu.
 * @param[out] out Text značky.
 * @param out_size Velikost bufferu.
 */
static void io_ov_format_bit_tag ( const st_IO_BIT_DESC *bit, uint8_t value, char *out, size_t out_size )
{
    if ( bit->bit_count == 1 ) {
        snprintf ( out, out_size, "bit %u [%c]", (unsigned) bit->bit_index, ( ( value >> bit->bit_index ) & 1 ) ? '1' : '0' );
        return;
    }
    const unsigned mask = ( 1u << bit->bit_count ) - 1u;
    const unsigned field = ( value >> bit->bit_index ) & mask;
    const unsigned msb = bit->bit_index + bit->bit_count - 1u;
    char bin[16];
    int n = 0;
    for ( int b = (int) bit->bit_count - 1; b >= 0 && n < (int) sizeof ( bin ) - 1; b-- ) bin[n++] = ( ( field >> b ) & 1 ) ? '1' : '0';
    bin[n] = '\0';
    snprintf ( out, out_size, "bits %u..%u [%s] = %u (0x%X)", (unsigned) bit->bit_index, msb, bin, field, field );
}


/**
 * @brief Maska bitů portu, které pokrývá jedno pole rozpisu.
 * @param bit Popis pole bitů.
 * @return Maska v rámci osmi bitů hodnoty.
 */
static uint8_t io_ov_bit_mask ( const st_IO_BIT_DESC *bit )
{
    const unsigned mask = ( ( 1u << bit->bit_count ) - 1u ) << bit->bit_index;
    return (uint8_t) ( mask & 0xFFu );
}


/**
 * @brief Přidá do modelu řádky jednoho portu: port a při rozbalení jeho rozpis bitů.
 *
 * Přečte hodnotu portu, zaznamená ji do paměti zvýraznění změny a pro
 * rozbalený port spočítá šířku sloupce značek bitů.
 *
 * @param cat  Index položky katalogu.
 * @param port Port.
 */
static void io_ov_add_port ( int cat, const st_IO_PORT_DESC *port )
{
    const int frame = ImGui::GetFrameCount ( );
    st_IO_LIVE &live = s_ov.live[(size_t) cat];
    /* port, který v minulém snímku v seznamu nebyl, začíná bez historie změn */
    if ( live.listed_frame != frame - 1 && live.listed_frame != frame ) memset ( &live.chg, 0, sizeof ( live.chg ) );
    live.listed_frame = frame;
    io_port_read_live ( port, &live );
    /* neznámá hodnota je pro sledování změn zvláštní stav mimo rozsah bajtu */
    live.changed = ui_change_update ( &live.chg, live.have ? (uint64_t) live.value : UINT64_C(0x100) );
    live.mask = (uint8_t) ( ui_change_mask ( &live.chg, live.chg.last, live.chg.prev ) & 0xFFu );

    st_IO_OV_ROW row = { IO_OV_PORT, 0, cat, 0 };
    s_ov.rows.push_back ( row );
    if ( g_io_ui.jump_port >= 0 && s_ov.jump_row < 0 && port->addr == (uint16_t) g_io_ui.jump_port ) {
        s_ov.jump_row = (int) s_ov.rows.size ( ) - 1;
        g_io_ui.jump_highlight_cat = cat;
        g_io_ui.jump_highlight_until = ImGui::GetTime ( ) + IO_JUMP_HIGHLIGHT_S;
    }
    if ( !io_port_has_details ( port ) || !g_io_ui.expanded[(size_t) cat] ) return;

    const uint8_t value = live.have ? live.value : 0;
    float tag_w = 0.0f;
    size_t lines = 0;
    ImFont *mono = ui_font_mono ( );
    ImGui::PushFont ( mono, IO_DETAIL_FONT );
    for ( size_t i = 0; port->bits && i < port->bit_count; i++ ) {
        char tag[64];
        io_ov_format_bit_tag ( &port->bits[i], value, tag, sizeof ( tag ) );
        const float w = ImGui::CalcTextSize ( tag ).x;
        if ( w > tag_w ) tag_w = w;
        row.kind = IO_OV_BIT;
        row.line = (short) i;
        s_ov.rows.push_back ( row );
        lines++;
    }
    if ( port->decode && port->decode ( value ) ) {
        const float w = ImGui::CalcTextSize ( "decoded" ).x;
        if ( w > tag_w ) tag_w = w;
        row.kind = IO_OV_DECODE;
        row.line = 0;
        s_ov.rows.push_back ( row );
        lines++;
    }
    ImGui::PopFont ( );
    if ( lines == 0 ) {
        row.kind = IO_OV_NOBITS;
        row.line = 0;
        s_ov.rows.push_back ( row );
    }
    live.tag_w = ceilf ( tag_w );
}


/**
 * @brief Sestaví model záložky Overview pro tento snímek.
 *
 * Spočítá porty podle sekcí, ověří výběr zařízení (zařízení, které po
 * změně konfigurace zmizelo, nahradí "All"), vyřídí žádost o skok na port
 * (vybere jeho zařízení a zruší filtr, který by port skryl) a sestaví
 * řádky tabulky.
 *
 * Vedlejší efekty: čte stav čipů portů vybraného zařízení; může změnit
 * g_io_ui.device, g_io_ui.filter a g_io_ui.jump_port.
 *
 * @post s_ov odpovídá katalogu, filtru a výběru zařízení v okamžiku volání.
 */
static void io_ov_build ( void )
{
    const size_t n_cat = io_catalog_count ( );
    if ( s_ov.live.size ( ) != n_cat ) {
        st_IO_LIVE blank = {};
        blank.listed_frame = -1;
        s_ov.live.assign ( n_cat, blank );
    }
    if ( g_io_ui.expanded.size ( ) != n_cat ) g_io_ui.expanded.resize ( n_cat, 0 );
    if ( ui_change_frame_gap ( &s_change_frame ) ) {
        for ( st_IO_LIVE &l : s_ov.live ) {
            memset ( &l.chg, 0, sizeof ( l.chg ) );
            l.listed_frame = -1;
        }
    }

    /* skok na port: vybrat jeho zařízení; filtr, který by port skryl, zrušit */
    if ( g_io_ui.jump_port >= 0 ) {
        bool found = false;
        for ( size_t i = 0; i < n_cat && !found; i++ ) {
            const st_IO_PORT_DESC *p = NULL;
            if ( !io_port_listed ( i, &p ) || p->addr != (uint16_t) g_io_ui.jump_port ) continue;
            found = true;
            g_io_ui.device = io_port_section ( p );
            if ( !io_filter_match ( p, g_io_ui.filter ) ) {
                g_io_ui.filter[0] = '\0';
                /* rozepsané pole filtru by text vrátilo ze své kopie: ukončit úpravu a smazat text ještě po vykreslení pole
                 * (pole při ukončení úpravy zapíše rozepsaný text zpět) */
                ImGui::ClearActiveID ( );
                g_io_ui.filter_clear_frames = 2;
            }
        }
        if ( !found ) g_io_ui.jump_port = -1; /* port v katalogu této sestavy není: zůstává jen otevřená záložka */
    }

    for ( int s = 0; s < IO_SECTION_SLOTS; s++ ) {
        s_ov.sec_total[s] = 0;
        s_ov.sec_match[s] = 0;
    }
    s_ov.total = 0;
    s_ov.match = 0;
    for ( size_t i = 0; i < n_cat; i++ ) {
        const st_IO_PORT_DESC *p = NULL;
        if ( !io_port_listed ( i, &p ) ) continue;
        const int s = io_port_section ( p );
        s_ov.sec_total[s]++;
        s_ov.total++;
        if ( io_filter_match ( p, g_io_ui.filter ) ) {
            s_ov.sec_match[s]++;
            s_ov.match++;
        }
    }
    /* vybrané zařízení už na sestavě není (odpojený řadič, RAM disk) */
    if ( g_io_ui.device != IO_DEVICE_ALL
         && ( g_io_ui.device < 0 || g_io_ui.device >= IO_SECTION_SLOTS || s_ov.sec_total[g_io_ui.device] == 0 ) ) {
        g_io_ui.device = IO_DEVICE_ALL;
    }

    s_ov.rows.clear ( );
    s_ov.jump_row = -1;
    for ( int s = 0; s < IO_SECTION_SLOTS; s++ ) {
        if ( g_io_ui.device != IO_DEVICE_ALL && g_io_ui.device != s ) continue;
        if ( s_ov.sec_match[s] == 0 ) continue;
        if ( g_io_ui.device == IO_DEVICE_ALL ) {
            const st_IO_OV_ROW row = { IO_OV_SECTION, (short) s, -1, 0 };
            s_ov.rows.push_back ( row );
        }
        for ( size_t i = 0; i < n_cat; i++ ) {
            const st_IO_PORT_DESC *p = NULL;
            if ( !io_port_listed ( i, &p ) ) continue;
            if ( io_port_section ( p ) != s ) continue;
            if ( !io_filter_match ( p, g_io_ui.filter ) ) continue;
            io_ov_add_port ( (int) i, p );
        }
    }
}


/* ========================================================================= */
/*  Overview: kreslení                                                       */
/* ========================================================================= */

/**
 * @brief Začne kreslení přes celou šířku řádku tabulky (přes hranice sloupců).
 *
 * Přepne seznam kreslení do vrstvy pozadí tabulky, jejíž ořez je celá
 * tabulka pod zamrzlým záhlavím; text nakreslený mezi touto funkcí
 * a io_row_span_end() tedy nepřekryje záhlaví ani ho neořízne sloupec.
 *
 * Plochu řádku pod jeho horní linkou vyplní barvou @p fill_token, aby text
 * nekřížily svislé linky mezi sloupci (kreslí se ve vrstvě pod touto).
 *
 * @param[out] min   Levý horní roh řádku.
 * @param[out] max   Pravý dolní roh řádku.
 * @param fill_token Token barvy plochy řádku (UI_COL_*).
 * @return true = tabulka existuje a volající MUSÍ zavolat io_row_span_end().
 * @pre Hned po ui_tool_table_row().
 */
static bool io_row_span_begin ( ImVec2 *min, ImVec2 *max, unsigned fill_token )
{
    ImGuiTable *table = ImGui::GetCurrentTable ( );
    if ( !table ) return false;
    *min = ImVec2 ( table->WorkRect.Min.x, table->RowPosY1 );
    *max = ImVec2 ( table->WorkRect.Max.x, table->RowPosY1 + ui_px ( UI_TOOL_ROW_H ) );
    ImGui::TablePushBackgroundChannel ( );
    ImGui::GetWindowDrawList ( )->AddRectFilled ( ImVec2 ( min->x, min->y + ui_border_px ( ) ), *max, ui_col ( fill_token ) );
    return true;
}


/**
 * @brief Ukončí kreslení přes celou šířku řádku.
 * @pre io_row_span_begin() vrátila true.
 */
static void io_row_span_end ( void )
{
    ImGui::TablePopBackgroundChannel ( );
}


/**
 * @brief Řádek s nadpisem sekce v pohledu "All": název sekce a počet jejích portů, které prošly filtrem.
 * @param section Index sekce.
 * @pre Uvnitř otevřené tabulky Overview.
 */
static void io_ov_section_row ( int section )
{
    ui_tool_table_row ( false );
    ImVec2 min, max;
    if ( !io_row_span_begin ( &min, &max, UI_COL_RAISED ) ) return;
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    const float pad = ui_px ( UI_TOOL_CELL_PAD_X );
    const char *name = io_section_name ( section );
    ImFont *bold = ui_font_bold ( );
    ImGui::PushFont ( bold, IO_DETAIL_FONT );
    const ImVec2 ns = ImGui::CalcTextSize ( name );
    dl->AddText ( ImVec2 ( min.x + pad, floorf ( min.y + ( max.y - min.y - ns.y ) * 0.5f ) ), ui_col ( UI_COL_TEXT ), name );
    ImGui::PopFont ( );
    char count[24];
    snprintf ( count, sizeof ( count ), "%zu", s_ov.sec_match[section] );
    ImGui::PushFont ( ui_font_mono ( ), UI_FONT_SMALL );
    const ImVec2 cs = ImGui::CalcTextSize ( count );
    dl->AddText ( ImVec2 ( min.x + pad + ns.x + ui_px ( UI_ROW_GAP ), floorf ( min.y + ( max.y - min.y - cs.y ) * 0.5f ) ),
                  ui_col ( UI_COL_TEXT_SECONDARY ), count );
    ImGui::PopFont ( );
    io_row_span_end ( );
}


/**
 * @brief Řádek rozpisu bitů rozbaleného portu: značka bitu neproporcionálně a význam, ve dvou sloupcích.
 *
 * Značka pole, jehož bity se právě změnily, je jantarová. Řádky téhož
 * portu mají význam na společné levé hraně (st_IO_LIVE::tag_w).
 *
 * @param row Řádek modelu druhu IO_OV_BIT, IO_OV_DECODE nebo IO_OV_NOBITS.
 * @pre Uvnitř otevřené tabulky Overview.
 */
static void io_ov_detail_row ( const st_IO_OV_ROW &row )
{
    ui_tool_table_row ( false );
    const st_IO_PORT_DESC *port = io_catalog_at ( (size_t) row.cat );
    if ( !port ) return;
    const st_IO_LIVE &live = s_ov.live[(size_t) row.cat];
    const uint8_t value = live.have ? live.value : 0;

    char tag[64] = "";
    char meaning[256] = "";
    bool tag_changed = false;
    if ( row.kind == IO_OV_BIT && port->bits && (size_t) row.line < port->bit_count ) {
        const st_IO_BIT_DESC *bit = &port->bits[row.line];
        io_ov_format_bit_tag ( bit, value, tag, sizeof ( tag ) );
        const char *label = bit->label ? bit->label : "";
        /* popis bitu je anglický text katalogu jádra; překládá se až tady (io_catalog_msgids.h) */
        const char *descr = io_catalog_tr ( bit->description );
        /* katalog značí nepojmenovaný bit pomlčkou: jméno se pak nevypisuje */
        if ( strcmp ( label, "-" ) == 0 && descr[0] ) label = "";
        if ( label[0] && descr[0] ) snprintf ( meaning, sizeof ( meaning ), "%s - %s", label, descr );
        else snprintf ( meaning, sizeof ( meaning ), "%s%s", label, descr );
        tag_changed = live.changed && ( live.mask & io_ov_bit_mask ( bit ) ) != 0;
    } else if ( row.kind == IO_OV_DECODE && port->decode ) {
        snprintf ( tag, sizeof ( tag ), "decoded" );
        const char *txt = port->decode ( value );
        snprintf ( meaning, sizeof ( meaning ), "%s", txt ? txt : "" );
        tag_changed = live.changed;
    } else {
        snprintf ( meaning, sizeof ( meaning ), "%s", _("(no bit-level decode available)") );
    }

    ImVec2 min, max;
    if ( !io_row_span_begin ( &min, &max, UI_COL_CARD ) ) return;
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    float x = min.x + ui_px ( IO_DETAIL_INDENT );
    if ( tag[0] ) {
        ImGui::PushFont ( ui_font_mono ( ), IO_DETAIL_FONT );
        const float th = ImGui::GetFontSize ( );
        dl->AddText ( ImVec2 ( x, floorf ( min.y + ( max.y - min.y - th ) * 0.5f ) ),
                      ui_col ( tag_changed ? UI_COL_AMBER : UI_COL_TEXT_SECONDARY ), tag );
        ImGui::PopFont ( );
        x += live.tag_w + ui_px ( IO_DETAIL_GAP );
    }
    ImGui::PushFont ( NULL, IO_DETAIL_FONT );
    const float mh = ImGui::GetFontSize ( );
    dl->AddText ( ImVec2 ( x, floorf ( min.y + ( max.y - min.y - mh ) * 0.5f ) ),
                  ui_col ( tag[0] ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY ), meaning );
    ImGui::PopFont ( );
    io_row_span_end ( );
}


/**
 * @brief Kontextová nabídka buňky adresy portu.
 *
 * Položky: "Add IORQ R BP" a "Add IORQ W BP" (u MMIO "Add MEM R BP"
 * a "Add MEM W BP"), "Reset activity counter", "Show in History tab"
 * a u portů mapování paměti "Show in Memory Map".
 *
 * Vedlejší efekty: otevírá editor breakpointu, posílá příkaz nulování
 * čítače, přepisuje filtr historie a přepíná záložku, otevírá okno Memory
 * Map.
 *
 * @param port  Port řádku.
 * @param first true = první vykreslený řádek portu (značky pro testy).
 * @pre Uvnitř otevřeného popupu.
 */
static void io_ov_port_menu ( const st_IO_PORT_DESC *port, bool first )
{
    /* porty MMIO se čtou a zapisují přes paměť: breakpoint na přístup do paměti, ne na IORQ */
    if ( !io_addr_is_mmio ( port->addr ) ) {
        if ( ImGui::MenuItem ( _L("Add IORQ R BP##ioctx") ) ) bpt_edit_panel_open_new_iorq ( port->addr, false );
        if ( ImGui::MenuItem ( _L("Add IORQ W BP##ioctx") ) ) bpt_edit_panel_open_new_iorq ( port->addr, true );
        if ( first ) ui_test_mark ( "io.ctx_bp_w" );
    } else {
        if ( ImGui::MenuItem ( _L("Add MEM R BP##ioctx") ) ) bpt_edit_panel_open_new_mem ( port->addr, false );
        if ( ImGui::MenuItem ( _L("Add MEM W BP##ioctx") ) ) bpt_edit_panel_open_new_mem ( port->addr, true );
        if ( first ) ui_test_mark ( "io.ctx_bp_w" );
    }
    ImGui::Separator ( );
    if ( ImGui::MenuItem ( _L("Reset activity counter##ioctx") ) ) {
        /* čítače nuluje emu vlákno; osmibitový port přes všech 256 hodnot horního bajtu adresy */
        if ( port->addr <= 0xFF ) (void) dbg_ui_io_activity_reset_port ( port->addr, true );
        else (void) dbg_ui_io_activity_reset_port ( io_catalog_to_bus_addr ( port->addr ), false );
    }
    if ( ImGui::MenuItem ( _L("Show in History tab##ioctx") ) ) {
        /* filtr historie: MMIO podle adresy paměti, rodina 0xCF<RR> celou adresou sběrnice, ostatní dolním bajtem */
        if ( io_addr_is_mmio ( port->addr ) ) {
            snprintf ( g_io_ui.history_filter, sizeof ( g_io_ui.history_filter ), "addr:%04X", (unsigned) port->addr );
        } else if ( io_addr_is_cf_family ( port->addr ) ) {
            snprintf ( g_io_ui.history_filter, sizeof ( g_io_ui.history_filter ), "port16:%04X",
                       (unsigned) io_catalog_to_bus_addr ( port->addr ) );
        } else {
            snprintf ( g_io_ui.history_filter, sizeof ( g_io_ui.history_filter ), "port:%02X", (unsigned) ( port->addr & 0xFF ) );
        }
        ui_tabs_request_select ( IO_TABS_ID, IO_TAB_HISTORY );
    }
    if ( first ) ui_test_mark ( "io.ctx_hist" );
    if ( port->cross_target == IO_CROSS_MEMORY_MAP ) {
        ImGui::Separator ( );
        if ( ImGui::MenuItem ( _L("Show in Memory Map##ioctx") ) ) {
            g_gui->showMemoryMapWindow = true;
            memmap_window_request_focus ( );
        }
    }
}


/**
 * @brief Buňka tabulky s hex bajtem: předpona "0x" vedlejší barvou a dvě číslice danou barvou.
 *
 * @param id        Řetězec pro ID buňky.
 * @param value     Hodnota.
 * @param col_token Token barvy číslic.
 * @pre Uvnitř buňky otevřené tabulky nástroje.
 * @post Poslední položkou ImGui je buňka (lze navázat bublinou).
 */
static void io_cell_hex_byte ( const char *id, unsigned value, unsigned col_token )
{
    const ImVec2 pos = ImGui::GetCursorScreenPos ( );
    (void) ui_tool_cell_text ( id, NULL, UI_COL_TEXT, true, false, NULL );
    char num[8];
    snprintf ( num, sizeof ( num ), "%02X", value & 0xFFu );
    UiMonoFontScope mono;
    const float fs = ImGui::GetFontSize ( );
    const float y = floorf ( pos.y + ( ui_px ( UI_TOOL_ROW_H ) - fs ) * 0.5f );
    const float prefix_w = ImGui::CalcTextSize ( "0x", NULL, false ).x;
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    dl->AddText ( ImVec2 ( pos.x, y ), ui_col ( col_token == UI_COL_TEXT_DISABLED ? UI_COL_TEXT_DISABLED : UI_COL_TEXT_SECONDARY ), "0x" );
    dl->AddText ( ImVec2 ( pos.x + prefix_w, y ), ui_col ( col_token ), num );
}


/**
 * @brief Řádek portu tabulky Overview.
 *
 * Sloupce: Address (klik rozbalí rozpis bitů, pravý klik otevře nabídku),
 * Name, Value, Bits, R/W, Activity, Rec. Port s aktivitou nad prahem má
 * zelený text, nad prahem "horký" navíc červený podklad; změněná hodnota
 * a její bity jsou jantarové. Při vypnutém sledování (g_io_window_tracking_active
 * == 0) ukazuje sloupec Activity "--" a řádek barvy aktivity nemá.
 *
 * Vedlejší efekty: mění g_io_ui.expanded, masku zaznamenávaných portů
 * g_io_history_record_enabled[] (přímý zápis bajtu, který emu vlákno čte)
 * a přes nabídku totéž co io_ov_port_menu().
 *
 * @param cat   Index položky katalogu.
 * @param first true = první vykreslený řádek portu (značky pro testy).
 * @pre Uvnitř otevřené tabulky Overview; s_ov.live[cat] je z tohoto snímku.
 */
static void io_ov_port_row ( int cat, bool first )
{
    const st_IO_PORT_DESC *port = io_catalog_at ( (size_t) cat );
    if ( !port ) {
        ui_tool_table_row ( false );
        return;
    }
    const st_IO_LIVE &live = s_ov.live[(size_t) cat];
    const bool tracking = ( g_io_window_tracking_active != 0 );
    const uint32_t hps = io_port_hits_per_sec ( port );
    uint32_t active_from = (uint32_t) g_io_ui.heat_text_active_threshold;
    if ( active_from == 0 ) active_from = 1;
    /* bez sledování čítače stojí na posledních hodnotách: sloupec Activity ukazuje "--" a řádek barvy aktivity nemá */
    const bool active = tracking && hps >= active_from;
    const bool hot = tracking && hps >= (uint32_t) g_io_ui.heat_bg_hot_threshold;
    if ( active ) s_test_rows_active++;
    if ( hot ) s_test_rows_hot++;
    const bool jumped = ( g_io_ui.jump_highlight_cat == cat && ImGui::GetTime ( ) < g_io_ui.jump_highlight_until );
    const unsigned text_col = active ? UI_COL_GREEN_TEXT : UI_COL_TEXT;
    const float row_h = ui_px ( UI_TOOL_ROW_H );

    ui_tool_table_row ( jumped );
    if ( hot && !jumped ) {
        ImGui::TableSetBgColor ( ImGuiTableBgTarget_RowBg0,
                                 ( ui_col ( UI_COL_RED ) & ~IM_COL32_A_MASK ) | ( (ImU32) IO_HOT_BG_ALPHA << IM_COL32_A_SHIFT ) );
    }
    ImGui::PushID ( cat );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );

    /* Address: položka přes buňku nese rozbalení a kontextovou nabídku */
    {
        const bool has_details = io_port_has_details ( port );
        const bool open = has_details && g_io_ui.expanded[(size_t) cat];
        const ImVec2 pos = ImGui::GetCursorScreenPos ( );
        ImGui::PushStyleColor ( ImGuiCol_Header, ImVec4 ( 0.0f, 0.0f, 0.0f, 0.0f ) );
        if ( ImGui::Selectable ( "##addr", false, ImGuiSelectableFlags_AllowOverlap, ImVec2 ( 0.0f, row_h ) ) && has_details ) {
            g_io_ui.expanded[(size_t) cat] = open ? 0 : 1;
        }
        ImGui::PopStyleColor ( );
        if ( first ) ui_test_mark ( "io.port_first" );
        if ( io_addr_is_cf_family ( port->addr ) ) {
            ui_tooltip ( _("16-bit CRTC family port. Bus addr is 0x<RR>CF (Z80 OUT (C),A pattern with B=register index, C=0xCF). "
                           "MZ notation 0xCF<RR> is human-readable display.") );
        }
        if ( ImGui::BeginPopupContextItem ( "##iorq_ctx" ) ) {
            io_ov_port_menu ( port, first );
            ImGui::EndPopup ( );
        }
        const float is = ui_px ( UI_ICON_SIZE );
        if ( has_details ) {
            const ImVec2 ip ( pos.x, floorf ( pos.y + ( row_h - is ) * 0.5f ) );
            if ( !ui_draw_icon ( dl, ip, is, open ? ICON_LC_CHEVRON_DOWN : ICON_LC_CHEVRON_RIGHT, ui_col ( UI_COL_TEXT_SECONDARY ) ) ) {
                dl->AddText ( ip, ui_col ( UI_COL_TEXT_SECONDARY ), open ? "-" : "+" );
            }
        }
        char digits[8];
        io_format_addr_digits ( port->addr, digits, sizeof ( digits ) );
        UiMonoFontScope mono;
        const float fs = ImGui::GetFontSize ( );
        const float tx = pos.x + is + ui_px ( IO_ICON_GAP );
        const float ty = floorf ( pos.y + ( row_h - fs ) * 0.5f );
        dl->AddText ( ImVec2 ( tx, ty ), ui_col ( UI_COL_TEXT_SECONDARY ), "0x" );
        dl->AddText ( ImVec2 ( tx + ImGui::CalcTextSize ( "0x", NULL, false ).x, ty ), ui_col ( text_col ), digits );
    }

    /* Name */
    ImGui::TableSetColumnIndex ( 1 );
    (void) ui_tool_cell_text ( "##name", port->name, text_col, false, false, NULL );
    /* dlouhý název portu je anglický text katalogu jádra; překládá se až tady (io_catalog_msgids.h) */
    if ( port->long_name && port->long_name[0] ) ui_tooltip ( io_catalog_tr ( port->long_name ) );

    /* Value */
    ImGui::TableSetColumnIndex ( 2 );
    if ( live.have ) {
        const unsigned col = live.stale ? UI_COL_TEXT_DISABLED : ( live.changed ? UI_COL_AMBER : text_col );
        io_cell_hex_byte ( "##value", live.value, col );
        if ( live.cached ) {
            char tip[96];
            snprintf ( tip, sizeof ( tip ), _("Last cached value %u frames ago"), (unsigned) live.age );
            ui_tooltip ( tip );
        }
    } else {
        (void) ui_tool_cell_text ( "##value", "??", UI_COL_TEXT_DISABLED, true, false, NULL );
        ui_tooltip ( _("No data captured (port has no mirror and no IORQ event yet)") );
    }

    /* Bits */
    ImGui::TableSetColumnIndex ( 3 );
    if ( live.have ) {
        ImGui::SetCursorPosY ( ImGui::GetCursorPosY ( ) + floorf ( ( row_h - ImGui::GetFontSize ( ) ) * 0.5f ) );
        if ( live.stale ) ImGui::PushStyleVar ( ImGuiStyleVar_Alpha, ImGui::GetStyle ( ).Alpha * 0.5f );
        ui_bit_cells ( live.value, 8, NULL, live.changed ? (uint64_t) live.mask : 0 );
        if ( live.stale ) ImGui::PopStyleVar ( );
    } else {
        (void) ui_tool_cell_text ( "##bits", "--------", UI_COL_TEXT_DISABLED, true, false, NULL );
    }

    /* R/W */
    ImGui::TableSetColumnIndex ( 4 );
    (void) ui_tool_cell_text ( "##dir", io_window_dir_str ( port->direction ), active ? UI_COL_GREEN_TEXT : UI_COL_TEXT_SECONDARY, false,
                               false, NULL );

    /* Activity */
    ImGui::TableSetColumnIndex ( 5 );
    if ( tracking ) {
        char act[24];
        snprintf ( act, sizeof ( act ), "%u/s", (unsigned) hps );
        (void) ui_tool_cell_text ( "##act", act, active ? UI_COL_GREEN_TEXT : UI_COL_TEXT_SECONDARY, true, true, NULL );
        ui_tooltip ( _("Hits per second over last 1s window (50 buckets)") );
    } else {
        (void) ui_tool_cell_text ( "##act", "--", UI_COL_TEXT_DISABLED, true, true, NULL );
        ui_tooltip ( _("Tracking disabled (panel closed or toggled off)") );
    }

    /* Rec: zaznamenávat přístupy na port do historie; index masky je dolní bajt adresy */
    ImGui::TableSetColumnIndex ( 6 );
    if ( io_addr_is_mmio ( port->addr ) ) {
        bool always = true;
        ImGui::BeginDisabled ( true );
        (void) ui_checkbox ( "##io_rec", &always );
        ImGui::EndDisabled ( );
        io_tooltip_disabled ( _("MMIO events (0xE000-0xE008) are always recorded (per-port filter applies to 8-bit IORQ space only)") );
    } else {
        const uint8_t lb = (uint8_t) ( port->addr & 0xFF );
        bool rec = ( g_io_history_record_enabled[lb] != 0 );
        if ( ui_checkbox ( "##io_rec", &rec ) ) {
            /* zápis jednoho bajtu, emu vlákno ho čte při každém přístupu na port */
            g_io_history_record_enabled[lb] = rec ? 1u : 0u;
        }
        if ( first ) ui_test_mark ( "io.rec_first" );
        ui_tooltip ( _("Record IORQ events for this port into History ring buffer. Uncheck to skip high-frequency ports and preserve "
                       "ring capacity for events of interest.") );
    }
    ImGui::PopID ( );
}


/**
 * @brief Tabulka portů záložky Overview (pravá část těla).
 *
 * Kreslí jen viditelné řádky modelu s_ov (ImGuiListClipper; všechny řádky
 * mají výšku UI_TOOL_ROW_H) a vyřídí posun na port po skoku z jiného okna.
 *
 * @pre s_ov.rows není prázdný.
 */
static void io_ov_render_table ( void )
{
    if ( !ui_tool_table_begin ( "##io_ports", 7, ImGuiTableFlags_None ) ) return;
    const float addr_w = ui_px ( UI_ICON_SIZE ) + ui_px ( IO_ICON_GAP ) + io_column_width ( _("Address"), "0xCF01", true );
    const float bits_w = ceilf ( ui_px ( UI_BIT_CELL ) * 8.0f + ui_px ( UI_BIT_CELL_GAP ) * 7.0f );
    const float bits_head = io_column_width ( _("Bits"), NULL, false );
    io_setup_column ( _("Address"), "io_col_addr", ImGuiTableColumnFlags_WidthFixed, addr_w );
    io_setup_column ( _("Name"), "io_col_name", ImGuiTableColumnFlags_WidthStretch, 1.0f );
    io_setup_column ( _("Value"), "io_col_value", ImGuiTableColumnFlags_WidthFixed, io_column_width ( _("Value"), "0x00", true ) );
    io_setup_column ( _("Bits"), "io_col_bits", ImGuiTableColumnFlags_WidthFixed, bits_w > bits_head ? bits_w : bits_head );
    io_setup_column ( "R/W", "io_col_dir", ImGuiTableColumnFlags_WidthFixed, io_column_width ( "R/W", "R/W", false ) );
    io_setup_column ( _("Activity"), "io_col_act", ImGuiTableColumnFlags_WidthFixed, io_column_width ( _("Activity"), "000000/s", true ) );
    io_setup_column ( _("Rec"), "io_col_rec", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize,
                      fmaxf ( ui_px ( UI_CONTROL_H ), io_column_width ( _("Rec"), NULL, false ) ) );
    ui_tool_table_headers ( );

    const float row_h = ui_px ( UI_TOOL_ROW_H );
    ImGuiListClipper clip;
    clip.Begin ( (int) s_ov.rows.size ( ), row_h );
    bool first = true;
    while ( clip.Step ( ) ) {
        for ( int r = clip.DisplayStart; r < clip.DisplayEnd; r++ ) {
            const st_IO_OV_ROW &row = s_ov.rows[(size_t) r];
            if ( row.kind == IO_OV_SECTION ) {
                io_ov_section_row ( row.section );
            } else if ( row.kind == IO_OV_PORT ) {
                io_ov_port_row ( row.cat, first );
                first = false;
            } else {
                io_ov_detail_row ( row );
            }
        }
    }
    if ( s_ov.jump_row >= 0 ) {
        /* řádek doprostřed plochy pod zamrzlým záhlavím */
        float y = ( (float) s_ov.jump_row + 0.5f ) * row_h - ( ImGui::GetWindowHeight ( ) - row_h ) * 0.5f;
        if ( y < 0.0f ) y = 0.0f;
        ImGui::SetScrollY ( y );
        g_io_ui.jump_port = -1;
    }
    ui_tool_table_end ( );
}


/**
 * @brief Záložka Overview: lišta, seznam zařízení a tabulka portů.
 *
 * Lišta: filtr s počtem "zobrazeno / celkem", přepínač Track, vpravo Reset
 * Activity. Seznam zařízení: "All" a sekce, které mají na sestavě aspoň
 * jeden port; počet u zařízení je počet portů, které prošly filtrem.
 * S neprázdným filtrem seznam ukazuje jen zařízení s aspoň jednou shodou;
 * vybrané zařízení v něm zůstává i s počtem 0, aby výběr neskákal.
 *
 * Vedlejší efekty: sestaví model s_ov (io_ov_build()), mění filtr, výběr
 * zařízení a přepínač Track, posílá příkaz nulování čítačů aktivity.
 */
static void io_render_overview_tab ( void )
{
    io_ov_build ( );
    s_test_rows_active = 0;
    s_test_rows_hot = 0;

    ui_toolbar_begin ( "io_ov_toolbar" );
    (void) ui_filter_field ( "io_filter", g_io_ui.filter, (int) sizeof ( g_io_ui.filter ), _("Filter by name, address or direction"),
                             s_ov.match, s_ov.total, IO_FILTER_W );
    ui_test_mark ( "io.filter" );
    ui_tooltip ( _("Filter visible ports (case-insensitive substring match on name, address hex, or direction r/w/rw).") );
    io_toolbar_track ( "io.track" );
    ui_toolbar_right ( );
    if ( ui_toolbar_button ( _L("Reset Activity##io_reset_act"), ICON_LC_ROTATE_CCW, true, _("Clear the activity counters of all ports.") ) ) {
        /* čítače plní emu vlákno, nuluje je tedy ono */
        (void) dbg_ui_io_activity_reset_all ( );
    }
    ui_test_mark ( "io.reset" );
    ui_toolbar_end ( );
    if ( g_io_ui.filter_clear_frames > 0 ) {
        /* skok na port zrušil filtr, který port skrýval (io_ov_build()) */
        g_io_ui.filter[0] = '\0';
        g_io_ui.filter_clear_frames--;
    }

    static const char *const dev_marks[] = { "io.dev0", "io.dev1", "io.dev2", "io.dev3" };
    if ( ui_group_panel_begin ( "##io_devices", IO_DEVICES_W ) ) {
        ui_group_panel_caption ( _("Device") );
        if ( ui_group_panel_row ( "##dev_all", _("All"), s_ov.match, g_io_ui.device == IO_DEVICE_ALL, 0, NULL, NULL ) ) {
            g_io_ui.device = IO_DEVICE_ALL;
        }
        ui_test_mark ( "io.dev_all" );
        int shown = 0;
        const bool filtered = ( g_io_ui.filter[0] != '\0' );
        for ( int s = 0; s < IO_SECTION_SLOTS; s++ ) {
            if ( s_ov.sec_total[s] == 0 ) continue;
            /* s filtrem jen zařízení se shodou; vybrané zůstává i s počtem 0, aby výběr neskákal */
            if ( filtered &&s_ov.sec_match[s] == 0 && g_io_ui.device != s ) continue;
            char row_id[32];
            snprintf ( row_id, sizeof ( row_id ), "##dev_%s", s < g_sections_count ? g_sections[s].id : "other" );
            if ( ui_group_panel_row ( row_id, io_section_name ( s ), s_ov.sec_match[s], g_io_ui.device == s, 0, NULL, NULL ) ) {
                g_io_ui.device = s;
            }
            if ( shown < (int) ( sizeof ( dev_marks ) / sizeof ( dev_marks[0] ) ) ) ui_test_mark ( dev_marks[shown] );
            shown++;
        }
        s_test_devices_shown = shown;
    }
    ui_group_panel_end ( );

    ImGui::SameLine ( 0.0f, 0.0f );
    if ( ImGui::BeginChild ( "##io_ports_pane", ImVec2 ( 0.0f, 0.0f ) ) ) {
        if ( s_ov.rows.empty ( ) ) {
            /* bez řádků je tabulka jen tehdy, když porty skryl filtr (katalog sestavy prázdný není) */
            if ( g_io_ui.filter[0] ) {
                const char *title = ( g_io_ui.device == IO_DEVICE_ALL || s_ov.match == 0 ) ? _("No ports match the filter.")
                                                                                             : _("No ports of this device match the filter.");
                if ( ui_empty_state_ex ( ICON_LC_SEARCH, title, NULL, _L("Clear Filter##io_empty_clear"), NULL ) ) g_io_ui.filter[0] = '\0';
                ui_test_mark ( "io.empty_action" );
            }
            g_io_ui.jump_port = -1;
        } else {
            io_ov_render_table ( );
        }
    }
    ImGui::EndChild ( );
}


/* ========================================================================= */
/*  History: jména a popisy událostí                                         */
/* ========================================================================= */

/**
 * @brief Najde port name v katalogu (io_catalog_at(), včetně připojených zařízení devbus) dle adresy, směru a typu události.
 *
 * Pro multi-entry (= 0xCE má R i W entry) vybírá podle is_in:
 *   is_in==true  -> hledá direction == R nebo RW
 *   is_in==false -> hledá direction == W nebo RW
 *
 * Match strategy:
 *   - is_mem==true  (MR/MW pro 0xE000-0xE008) -> full 16-bit addr match
 *     (catalog drží MMIO entries s addr = 0xE000..0xE008). 8-bit fallback
 *     by spadnul na IORQ entries se stejným low byte (= 0x01 -> CMT hack
 *     misidentifikace), proto pro MMIO events fallback NEDĚLÁME.
 *   - is_mem==false (IORQ IN/OUT) -> existující strategie:
 *     16-bit GDG family 0xCF<RR> match na full addr, ostatní 8-bit match
 *     na low byte (high byte = junk z B registru BC IORQ instrukce).
 *
 * @param port   16-bit IORQ / MMIO adresa.
 * @param is_in  true = IN / MR (CPU read), false = OUT / MW.
 * @param is_mem true = memory-mapped event (MR/MW pro 0xE000-0xE008),
 *               false = IORQ event.
 * @return Pointer na statický name string nebo NULL.
 */
static const char* io_history_lookup_port_name ( uint16_t port, bool is_in,
                                                  bool is_mem )
{
    /* MMIO event = full 16-bit match na catalog MMIO entries (0xE000-0xE008).
     * Žádný 8-bit fallback - sdílí low byte s IORQ entries (0x01, 0x02 = CMT
     * hack), takže by sváděl na špatnou identifikaci. */
    if ( is_mem ) {
        const st_IO_PORT_DESC *fallback = NULL;
        for ( size_t i = 0, n_cat = io_catalog_count ( ); i < n_cat; i++ ) {
            if ( !io_catalog_present ( i ) ) continue;
            const st_IO_PORT_DESC *p = io_catalog_at ( i );
            if ( !p->name ) continue;
            if ( p->addr != port ) continue;

            bool dir_ok = is_in
                ? ( p->direction == IO_PORT_DIR_R
                    || p->direction == IO_PORT_DIR_RW )
                : ( p->direction == IO_PORT_DIR_W
                    || p->direction == IO_PORT_DIR_RW );
            if ( dir_ok ) return p->name;
            if ( !fallback ) fallback = p;
        }
        return fallback ? fallback->name : NULL;
    }

    /* IORQ event = 16-bit GDG family 0xCF<RR> nebo 8-bit low match. */
    bool need_16bit = ( ( port & 0xFF ) == 0xCF && ( port >> 8 ) >= 0x01
                        && ( port >> 8 ) <= 0x07 );
    /* MZ notace 0xCF01..0xCF07 v katalogu */
    uint16_t key16 = need_16bit
        ? (uint16_t) ( 0xCF00 | ( port >> 8 ) )
        : 0;
    uint16_t key8 = (uint16_t) ( port & 0xFF );

    const st_IO_PORT_DESC *fallback = NULL;
    for ( size_t i = 0, n_cat = io_catalog_count ( ); i < n_cat; i++ ) {
        if ( !io_catalog_present ( i ) ) continue;
        const st_IO_PORT_DESC *p = io_catalog_at ( i );
        if ( !p->name ) continue;

        bool match = false;
        if ( need_16bit ) {
            if ( p->addr == key16 ) match = true;
        } else {
            /* 8-bit IO porty mají addr <= 0xFF; přeskoč 16-bit entries
             * (= MMIO 0xE000+ a GDG 0xCF<RR>). */
            if ( p->addr <= 0xFF && p->addr == key8 ) match = true;
        }
        if ( !match ) continue;

        /* Direction filter dle is_in */
        bool dir_ok = false;
        if ( is_in ) {
            dir_ok = ( p->direction == IO_PORT_DIR_R
                       || p->direction == IO_PORT_DIR_RW );
        } else {
            dir_ok = ( p->direction == IO_PORT_DIR_W
                       || p->direction == IO_PORT_DIR_RW );
        }
        if ( dir_ok ) return p->name;
        if ( !fallback ) fallback = p;
    }
    return fallback ? fallback->name : NULL;
}


/**
 * @brief Smart description event radku v History tabu (fix #8).
 *
 * Vraci kratky lidsky citelny popis udalosti pro nejdulezitejsi porty
 * (banking E0-E7, GDG DMD/BCOL/palette, PPI) s value-decoded informaci
 * kde to dava smysl. Pro porty bez explicitniho dekoderu se vraci NULL
 * (= UI fallback na port->name).
 *
 * Stratiegie: explicit lookup per port low byte. Pro porty bez spec
 * descriptor vraci NULL. Pouzity staticky buffer (= thread unsafe, jen
 * UI vlakno).
 *
 * @param port    Bus addr (full 16-bit z e->port).
 * @param value   IORQ / MMIO value.
 * @param is_in   true = IN / MR (CPU read), false = OUT / MW.
 * @param is_mem  true = MMIO event (0xE000-0xE008) - full addr decode,
 *                false = IORQ event - decode na low byte.
 * @return Pointer na statiky buffer s popisem nebo NULL.
 */
static const char* io_history_describe ( uint16_t port, uint8_t value,
                                          bool is_in, bool is_mem )
{
    static char buf[ 96 ];

    /* MMIO event = full 16-bit decode (0xE000-0xE008 mirror PIO/CTC/GDG).
     * Pro vsechny ostatni MMIO addresy vraci NULL -> fallback na catalog. */
    if ( is_mem ) {
        switch ( port ) {
            case 0xE000:
                return is_in ? "MMIO PPI Port A read" : "MMIO PPI Port A write";
            case 0xE001:
                return is_in ? "MMIO PPI Port B read" : "MMIO PPI Port B write";
            case 0xE002:
                return is_in ? "MMIO PPI Port C read" : "MMIO PPI Port C write";
            case 0xE003:
                return is_in ? NULL : "MMIO PPI Control word";
            case 0xE004:
                return "MMIO CTC counter 0 (audio)";
            case 0xE005:
                return "MMIO CTC counter 1 (HSYNC div)";
            case 0xE006:
                return "MMIO CTC counter 2 (50Hz INT)";
            case 0xE007:
                return is_in ? NULL : "MMIO CTC control";
            case 0xE008:
                if ( is_in ) {
                    return "MMIO GDG Status (HBLN/TEMPO/JOY)";
                }
                /* OUT 0xE008 NENI DMD! Zapis na 0xE008 jde do gdg_write_byte
                 * case 0x08 (mz800_gdg.c), kde se z hodnoty bere jen bit 0 a
                 * ridi se jim CTC0 GATE0 (ctc8253_gate(0, value & 1)). DMD
                 * registr je naopak IORQ port 0xCE. Drivejsi dekodovani jako
                 * "GDG DMD: 320x200x16" bylo chybne (napr. XOR a; LD (0E008h),a
                 * = GATE0 off, ne zadny videorezim). */
                snprintf ( buf, sizeof ( buf ),
                           "MMIO CTC0 GATE0 = %u (audio gate)",
                           (unsigned)( value & 0x01 ) );
                return buf;
            default:
                return NULL;
        }
    }

    uint8_t low = (uint8_t)( port & 0xFF );

    /* 16-bit GDG family 0xCF<RR> - rozlisovat per RR. */
    if ( low == 0xCF ) {
        unsigned rr = (unsigned)( port >> 8 );
        switch ( rr ) {
            case 0x01:
                snprintf ( buf, sizeof ( buf ), "GDG SOF0 = %u", value );
                return buf;
            case 0x02:
                snprintf ( buf, sizeof ( buf ),
                           "GDG SOF1 = %u (high 2 bits)",
                           (unsigned)( value & 0x03 ) );
                return buf;
            case 0x03:
                snprintf ( buf, sizeof ( buf ), "GDG SW = %u", value );
                return buf;
            case 0x04:
                snprintf ( buf, sizeof ( buf ), "GDG SSA = %u", value );
                return buf;
            case 0x05:
                snprintf ( buf, sizeof ( buf ), "GDG SEA = %u", value );
                return buf;
            case 0x06:
                snprintf ( buf, sizeof ( buf ), "GDG BCOL = %u",
                           (unsigned)( value & 0x0F ) );
                return buf;
            case 0x07:
                return "GDG CKSW (superimpose)";
            default:
                return NULL;
        }
    }

    switch ( low ) {
        /* === GDG === */
        case 0xCC:
            return is_in ? NULL : "GDG WF (write format)";
        case 0xCD:
            return is_in ? NULL : "GDG RF (read format)";
        case 0xCE: {
            if ( is_in ) {
                return "GDG Status (VBLN/HBLN/VSY/HSY)";
            }
            /* DMD value decoded (společný popis s katalogem portů a Event Viewerem) */
            snprintf ( buf, sizeof ( buf ), "GDG DMD: %s", io_catalog_dmd_mode_name ( (uint8_t) value ) );
            return buf;
        }
        /* === Memory banking === (E0-E4 dispatchuji na addr, value irrelevant) */
        case 0xE0:
            return is_in
                ? "MEM: map CGROM/VRAM at 0x1000"
                : "MEM: unmap ROM 0000 + ROM 1000";
        case 0xE1:
            return is_in
                ? "MEM: unmap CGROM/VRAM at 0x1000"
                : "MEM: unmap ROM E000";
        case 0xE2:
            return is_in ? NULL : "MEM: map ROM 0000";
        case 0xE3:
            return is_in ? NULL : "MEM: map ROM E000";
        case 0xE4:
            return is_in ? NULL : "MEM: reset to default mapping";
        case 0xE6:
            if ( !is_in ) {
                snprintf ( buf, sizeof ( buf ), "MEM: PEHU bank %u", value );
                return buf;
            }
            return NULL;
        case 0xE7:
            if ( !is_in ) {
                snprintf ( buf, sizeof ( buf ),
                           "MEM: MEMEXT bank %u", value );
                return buf;
            }
            return NULL;
        /* === GDG palette / JOY === */
        case 0xF0:
            if ( is_in ) return "JOY0 read";
            snprintf ( buf, sizeof ( buf ),
                       "GDG Palette write (value=0x%02X)", value );
            return buf;
        case 0xF1:
            return is_in ? "JOY1 read" : "GDG palette/colour group";
        /* === PSG === */
        case 0xF2:
            return is_in ? NULL : "PSG SN76489 write";
        case 0xF3:
            return is_in ? NULL : "PSG stereo left write";
        case 0xF9:
            return is_in ? NULL : "PSG stereo right write";
        /* === SIO QD (F4-F7) === */
        case 0xF4: case 0xF5: case 0xF6: case 0xF7:
            return "Z80 SIO (Quick Disk)";
        /* === PPI 8255 === */
        case 0xD0:
            return is_in
                ? "PPI Port A (keyboard col read)"
                : "PPI Port A (keyboard col select)";
        case 0xD1:
            return is_in
                ? "PPI Port B (keyboard row read)"
                : "PPI Port B write";
        case 0xD2:
            return is_in
                ? "PPI Port C (CMT/INT in)"
                : "PPI Port C (CMT/INT out)";
        case 0xD3:
            return is_in ? NULL : "PPI Control word";
        /* === CTC 8253 === */
        case 0xD4:
            return "CTC counter 0 (audio)";
        case 0xD5:
            return "CTC counter 1 (HSYNC div)";
        case 0xD6:
            return "CTC counter 2 (50Hz INT)";
        case 0xD7:
            return is_in ? NULL : "CTC control";
        /* === FDC === */
        case 0xD8:
            return is_in ? "FDC status" : "FDC command";
        case 0xD9:
            return "FDC track";
        case 0xDA:
            return "FDC sector";
        case 0xDB:
            return "FDC data";
        /* 0xDC-0xDF jsou externi Sharp logika, ne WD279x chip. Write-only. */
        case 0xDC:
            return is_in ? NULL : "FDC motor / drive select";
        case 0xDD:
            return is_in ? NULL : "FDC side";
        case 0xDE:
            return is_in ? NULL : "FDC density";
        case 0xDF:
            return is_in ? NULL : "FDC HD Patch EINT";
        /* === FDC1 (sekundarni, 0x58-0x5F) === */
        case 0x58:
            return is_in ? "FDC1 status" : "FDC1 command";
        case 0x59:
            return "FDC1 track";
        case 0x5A:
            return "FDC1 sector";
        case 0x5B:
            return "FDC1 data";
        /* 0x5C-0x5F jsou externi Sharp logika, ne WD279x chip. Write-only. */
        case 0x5C:
            return is_in ? NULL : "FDC1 motor / drive select";
        case 0x5D:
            return is_in ? NULL : "FDC1 side";
        case 0x5E:
            return is_in ? NULL : "FDC1 density";
        case 0x5F:
            return is_in ? NULL : "FDC1 HD Patch EINT";
        /* === Z80 PIO === */
        case 0xFC:
            return "Z80 PIO Port A control";
        case 0xFD:
            return "Z80 PIO Port B control";
        case 0xFE:
            return "Z80 PIO Port A data";
        case 0xFF:
            return "Z80 PIO Port B data";
        default:
            return NULL;
    }
}


/* ========================================================================= */
/*  History: ring, filtr a seznam viditelných událostí                       */
/* ========================================================================= */

/**
 * @brief Seznam událostí historie, které prošly filtrem.
 *
 * Tabulka History i počet v poli filtru berou řádky odsud; ring se kvůli
 * nim neprochází. Seznam se každý snímek záložky jen doplní o nové události
 * a zepředu zkrátí o ty, které z ringu vypadly. Celý se přepočítá, když se
 * změní filtr nebo když pořadová čísla začnou znovu (vyprázdnění ringu,
 * změna kapacity).
 *
 * Invarianty: `rows` je vzestupný seznam seq událostí ringu, které filtrem
 * prošly; `done_seq` je první seq, které ještě filtrem neprošlo.
 */
struct st_IO_HIST_VIEW {
    st_EVW_SEQ_LIST rows; /**< viditelné události */
    bool valid;           /**< seznam odpovídá současnému číslování a filtru `filter_gen` */
    uint64_t done_seq;    /**< seq, po které je ring zpracovaný */
    unsigned filter_gen;  /**< g_io_ui.hf_gen při sestavení */
};

/** @brief Obraz ringu historie z tohoto snímku okna. */
static st_IOW_RING_SNAP s_snap = { NULL, 0, 0, 0, false };
/** @brief Poloha ringu historie v pořadových číslech. */
static st_IOW_RING_POS s_pos = {};
/** @brief Seznam viditelných událostí historie. */
static st_IO_HIST_VIEW s_hview = {};

/**
 * @brief Rozebraný filtr historie (jeden na proces; vzniká při prvním použití, ruší ho atexit).
 */
static st_IO_HISTORY_FILTER *s_io_history_filter = NULL;


/**
 * @brief Zruší filtr historie při ukončení programu (zaregistrováno přes atexit()).
 */
static void io_window_history_filter_cleanup ( void )
{
    if ( s_io_history_filter ) {
        io_history_filter_free ( s_io_history_filter );
        s_io_history_filter = NULL;
    }
}


/**
 * @brief Rozebere výraz filtru historie, pokud se jeho text od posledního rozboru změnil.
 *
 * Text mění pole filtru, položky kontextové nabídky řádku i "Show in
 * History tab"; proto se neporovnává příznak změny, ale text sám.
 *
 * @post g_io_ui.hf_ok, hf_err a hf_uses_name odpovídají textu
 *       g_io_ui.history_filter; při změně textu se zvýší g_io_ui.hf_gen.
 */
static void io_hist_reparse_if_changed ( void )
{
    if ( !s_io_history_filter ) {
        s_io_history_filter = io_history_filter_new ( );
        atexit ( io_window_history_filter_cleanup );
    }
    if ( g_io_ui.hf_valid && strcmp ( g_io_ui.history_filter, g_io_ui.history_filter_parsed ) == 0 ) return;
    snprintf ( g_io_ui.history_filter_parsed, sizeof ( g_io_ui.history_filter_parsed ), "%s", g_io_ui.history_filter );
    g_io_ui.hf_err[0] = '\0';
    g_io_ui.hf_ok = ( s_io_history_filter != NULL )
                    && io_history_filter_parse ( g_io_ui.history_filter, s_io_history_filter, g_io_ui.hf_err, sizeof ( g_io_ui.hf_err ) );
    g_io_ui.hf_uses_name = g_io_ui.hf_ok && io_history_filter_uses_name ( s_io_history_filter );
    g_io_ui.hf_valid = true;
    g_io_ui.hf_gen++;
}


/**
 * @brief Událost historie podle pořadového čísla.
 *
 * @param seq Pořadové číslo podle s_pos.
 * @return Událost v ringu (paměť vlastní ring), nebo NULL, když už v ringu není.
 * @pre s_snap a s_pos jsou z tohoto snímku (io_hist_ring_update()).
 */
static const st_IO_HISTORY_EVENT *io_hist_event_by_seq ( uint64_t seq )
{
    const int64_t idx = evw_seq_to_index ( seq, s_pos.end_seq, s_pos.count );
    return ( idx < 0 ) ? NULL : iow_ring_snap_event ( &s_snap, (size_t) idx );
}


/**
 * @brief Přečte stav ringu historie a ověří výběr.
 *
 * Volá se jednou za snímek okna na obou záložkách (jinak by se po delším
 * pobytu na záložce Overview nedalo navázat číslování). Výběr zanikne, když
 * číslování začalo znovu, když vybraná událost z ringu vypadla, nebo když
 * na jejím místě leží jiná událost.
 *
 * @post s_snap a s_pos odpovídají ringu v okamžiku volání.
 *
 * Vedlejší efekty: čte ring bez zámku (viz hlavička souboru).
 */
static void io_hist_ring_update ( void )
{
    s_snap = iow_ring_snap_read ( &g_io_history );
    if ( iow_ring_pos_update ( &s_pos, &s_snap ) ) {
        g_io_ui.selected_seq = EVW_SEQ_NONE;
        g_io_ui.ctx_seq = EVW_SEQ_NONE;
        s_hview.valid = false;
        return;
    }
    if ( g_io_ui.selected_seq != EVW_SEQ_NONE
         && !iow_event_same ( io_hist_event_by_seq ( g_io_ui.selected_seq ), &g_io_ui.selected_event ) ) {
        g_io_ui.selected_seq = EVW_SEQ_NONE;
    }
}


/* io_history_lookup_port_name() je definovaná výše; filtr se jménem ji volá pro každou novou událost. */

/**
 * @brief Doplní (nebo přepočítá) seznam viditelných událostí historie.
 *
 * Volá se jednou za snímek záložky History před kreslením.
 *
 * @pre io_hist_ring_update() už v tomto snímku proběhla.
 * @post s_hview odpovídá obrazu s_snap a filtru g_io_ui.history_filter.
 */
static void io_hist_view_update ( void )
{
    io_hist_reparse_if_changed ( );
    st_IO_HIST_VIEW &v = s_hview;
    const uint64_t first_seq = s_pos.end_seq - s_pos.count;
    uint64_t from;
    if ( !v.valid || v.filter_gen != g_io_ui.hf_gen || v.done_seq > s_pos.end_seq ) {
        v.rows.clear ( );
        v.valid = true;
        v.filter_gen = g_io_ui.hf_gen;
        from = first_seq;
    } else {
        (void) v.rows.trim ( first_seq );
        from = ( v.done_seq > first_seq ) ? v.done_seq : first_seq;
    }
    if ( g_io_ui.hf_ok ) {
        for ( uint64_t seq = from; seq < s_pos.end_seq; seq++ ) {
            const st_IO_HISTORY_EVENT *e = iow_ring_snap_event ( &s_snap, (size_t) ( seq - first_seq ) );
            if ( !e ) continue;
            const char *pname = NULL;
            if ( g_io_ui.hf_uses_name ) {
                pname = io_history_lookup_port_name ( e->port, ( e->flags & IO_HISTORY_FLAG_READ ) != 0,
                                                      ( e->flags & IO_HISTORY_FLAG_MEMORY ) != 0 );
            }
            if ( io_history_filter_match ( s_io_history_filter, e, pname ) ) v.rows.push ( seq );
        }
    }
    v.done_seq = s_pos.end_seq;
}


/**
 * @brief Nahradí výraz filtru historie jedním tokenem.
 * @param token Token jazyka filtru (např. "port:CE").
 */
static void io_hist_filter_set ( const char *token )
{
    snprintf ( g_io_ui.history_filter, sizeof ( g_io_ui.history_filter ), "%s", token );
}


/**
 * @brief Připojí token na konec výrazu filtru historie.
 *
 * Prázdný výraz se nahradí samotným tokenem, jinak se před token vloží
 * oddělovač. Když se výsledek do bufferu nevejde, výraz se nezmění
 * (uživatel vidí, že se filtr nezměnil, a může ho napsat ručně).
 *
 * @param sep   Oddělovač mezi dosavadním výrazem a tokenem (" " = AND, " | " = OR).
 * @param token Token jazyka filtru.
 */
static void io_hist_filter_append ( const char *sep, const char *token )
{
    const size_t cur = strlen ( g_io_ui.history_filter );
    const size_t need = cur + ( cur > 0 ? strlen ( sep ) : 0 ) + strlen ( token ) + 1;
    if ( need > sizeof ( g_io_ui.history_filter ) ) return;
    snprintf ( g_io_ui.history_filter + cur, sizeof ( g_io_ui.history_filter ) - cur, "%s%s", cur > 0 ? sep : "", token );
}


/* ========================================================================= */
/*  History: kreslení                                                        */
/* ========================================================================= */

/**
 * @brief Token barvy textu události podle jejího typu.
 *
 * IN zelená, OUT jantarová, MR modrá, MW červená (tokeny textových barev).
 * Typ nese i text a šipka směru ve sloupci Type, barva je jen pomůcka.
 *
 * @param is_mem  true = přístup do paměti (MR, MW), false = IORQ (IN, OUT).
 * @param is_read true = čtení (IN, MR).
 * @return Token UI_COL_*.
 */
static unsigned io_hist_type_color ( bool is_mem, bool is_read )
{
    if ( is_mem ) return is_read ? UI_COL_ACCENT_TEXT : UI_COL_RED_TEXT;
    return is_read ? UI_COL_GREEN_TEXT : UI_COL_AMBER;
}


/**
 * @brief Text typu události.
 * @param is_mem  true = přístup do paměti.
 * @param is_read true = čtení.
 * @return "IN", "OUT", "MR" nebo "MW" (slova jazyka filtru, nepřekládají se).
 */
static const char *io_hist_type_str ( bool is_mem, bool is_read )
{
    if ( is_mem ) return is_read ? "MR" : "MW";
    return is_read ? "IN" : "OUT";
}


/**
 * @brief Adresa portu události v zápisu katalogu.
 *
 * Událost IORQ nese celou adresu sběrnice; rodina 0xCF<RR> se zapisuje
 * jako 0xCF<RR> (čtyři číslice), ostatní porty dolním bajtem. Událost MMIO
 * nese adresu paměti.
 *
 * @param e           Událost.
 * @param[out] digits Počet hex číslic zápisu (2 nebo 4).
 * @return Adresa položky katalogu.
 */
static uint16_t io_hist_catalog_addr ( const st_IO_HISTORY_EVENT *e, int *digits )
{
    if ( e->flags & IO_HISTORY_FLAG_MEMORY ) {
        *digits = 4;
        return e->port;
    }
    const uint8_t low = (uint8_t) ( e->port & 0xFF );
    const uint8_t high = (uint8_t) ( e->port >> 8 );
    if ( low == 0xCF && high >= 0x01 && high <= 0x07 ) {
        *digits = 4;
        return (uint16_t) ( 0xCF00u | high );
    }
    *digits = 2;
    return low;
}


/**
 * @brief Text buňky řádku historie, svisle vystředěný na výšku řádku.
 *
 * @param text      Text.
 * @param col_token Token barvy (UI_COL_*).
 * @param mono      true = neproporcionálním písmem.
 * @param right     true = zarovnat k pravé hraně buňky.
 * @post Poslední položkou ImGui je text buňky.
 */
static void io_cell ( const char *text, unsigned col_token, bool mono, bool right )
{
    ImFont *font = mono ? ui_font_mono ( ) : NULL;
    if ( font ) ImGui::PushFont ( font, 0.0f );
    if ( right ) {
        const float w = ImGui::CalcTextSize ( text ).x;
        const float avail = ImGui::GetContentRegionAvail ( ).x;
        if ( avail > w ) ImGui::SetCursorPosX ( ImGui::GetCursorPosX ( ) + avail - w );
    }
    ImGui::AlignTextToFramePadding ( );
    ImGui::PushStyleColor ( ImGuiCol_Text, ui_col ( col_token ) );
    ImGui::TextUnformatted ( text );
    ImGui::PopStyleColor ( );
    if ( font ) ImGui::PopFont ( );
}


/**
 * @brief Buňka řádku historie s hex číslem: předpona "0x" vedlejší barvou a číslice danou barvou.
 *
 * @param value     Hodnota.
 * @param digits    Počet číslic.
 * @param col_token Token barvy číslic.
 */
static void io_cell_hex ( unsigned value, int digits, unsigned col_token )
{
    char num[16];
    snprintf ( num, sizeof ( num ), "%0*X", digits, value );
    io_cell ( "0x", UI_COL_TEXT_SECONDARY, true, false );
    ImGui::SameLine ( 0.0f, 0.0f );
    io_cell ( num, col_token, true, false );
}


/**
 * @brief Tokeny jazyka filtru odvozené z jedné události (pro kontextovou nabídku řádku).
 *
 * Invariant: u události MMIO (`is_mem`) jsou `port` a `port16` prázdné,
 * u události IORQ je prázdné `addr`.
 */
struct st_IO_HIST_TOKENS {
    bool is_mem;     /**< událost MMIO */
    char port[16];   /**< "port:CE" (dolní bajt adresy) */
    char port16[20]; /**< "port16:12CE" (celá adresa sběrnice) */
    char addr[16];   /**< "addr:E008" */
    char pc[16];     /**< "pc:4042" */
    char type[8];    /**< "in", "out", "mr" nebo "mw" */
    char value[16];  /**< "value:42" */
    char cycle[24];  /**< "cycle:123456" */
};


/**
 * @brief Sestaví tokeny filtru pro událost.
 * @param e      Událost.
 * @param[out] t Tokeny.
 */
static void io_hist_tokens ( const st_IO_HISTORY_EVENT *e, st_IO_HIST_TOKENS *t )
{
    const bool is_read = ( e->flags & IO_HISTORY_FLAG_READ ) != 0;
    memset ( t, 0, sizeof ( *t ) );
    t->is_mem = ( e->flags & IO_HISTORY_FLAG_MEMORY ) != 0;
    if ( t->is_mem ) {
        snprintf ( t->addr, sizeof ( t->addr ), "addr:%04X", (unsigned) e->port );
        snprintf ( t->type, sizeof ( t->type ), "%s", is_read ? "mr" : "mw" );
    } else {
        snprintf ( t->port, sizeof ( t->port ), "port:%02X", (unsigned) ( e->port & 0xFFu ) );
        snprintf ( t->port16, sizeof ( t->port16 ), "port16:%04X", (unsigned) e->port );
        snprintf ( t->type, sizeof ( t->type ), "%s", is_read ? "in" : "out" );
    }
    snprintf ( t->pc, sizeof ( t->pc ), "pc:%04X", (unsigned) e->pc );
    snprintf ( t->value, sizeof ( t->value ), "value:%02X", (unsigned) e->value );
    snprintf ( t->cycle, sizeof ( t->cycle ), "cycle:%u", (unsigned) e->cpu_cycle );
}


/**
 * @brief Položka nabídky, jejíž popisek je token filtru (nepřekládá se), s volitelnou předponou.
 *
 * @param prefix Text před tokenem ("" nebo "AND ", "OR "); slova jazyka filtru.
 * @param neg    true = token s negací ("!token").
 * @param token  Token.
 * @param id     Stálé ID položky (jedinečné v podnabídce).
 * @param[out] out      Token včetně negace, jak se má vložit do filtru.
 * @param      out_size Velikost bufferu @p out.
 * @return true = položka byla zvolena.
 * @pre Uvnitř otevřené nabídky.
 */
static bool io_hctx_item ( const char *prefix, bool neg, const char *token, const char *id, char *out, size_t out_size )
{
    snprintf ( out, out_size, "%s%s", neg ? "!" : "", token );
    char label[96];
    snprintf ( label, sizeof ( label ), "%s%s###%s%s", prefix, out, id, neg ? "_n" : "" );
    return ImGui::MenuItem ( label );
}


/**
 * @brief Obsah kontextové nabídky řádku historie.
 *
 * Podnabídky s tokeny odvozenými z události:
 * - "Set Filter": nahradí výraz filtru (IORQ 12 položek: port, port16, pc,
 *   typ, value, cycle a jejich negace; MMIO 10: addr místo port a port16);
 * - "Add AND" a "Add OR": připojí token mezerou, resp. " | " (IORQ 8
 *   položek: port, port16, pc, cycle a negace; MMIO 6: addr, pc, cycle);
 * - "Add Group": uzavře dosavadní výraz do závorek a připojí token spojkou
 *   "&" nebo "|" (8 položek: port nebo addr a pc, obojí s negací, pro AND
 *   i OR);
 * a položka "Show Port in Overview" (skok na port v záložce Overview).
 * U události MMIO se tokeny port: a port16: nenabízejí v žádné podnabídce.
 *
 * Vedlejší efekty: přepisuje g_io_ui.history_filter; skok mění záložku,
 * výběr zařízení a případně filtr záložky Overview.
 *
 * @param e Událost řádku; nesmí být NULL.
 * @pre Uvnitř otevřeného popupu.
 */
static void io_hist_row_menu ( const st_IO_HISTORY_EVENT *e )
{
    st_IO_HIST_TOKENS t;
    io_hist_tokens ( e, &t );
    char tok[48];
    /* tokeny, které identifikují místo přístupu: u IORQ port a port16, u MMIO addr */
    const char *where[2] = { t.is_mem ? t.addr : t.port, t.is_mem ? NULL : t.port16 };

    const bool set_open = ImGui::BeginMenu ( _L("Set Filter##io_hctx_set") );
    if ( !set_open ) ui_test_mark ( "io.hctx_set" );
    if ( set_open ) {
        const char *list[6] = { where[0], where[1], t.pc, t.type, t.value, t.cycle };
        bool first = true;
        for ( int i = 0; i < 6; i++ ) {
            if ( !list[i] ) continue;
            char id[24];
            snprintf ( id, sizeof ( id ), "io_sf_%d", i );
            for ( int neg = 0; neg < 2; neg++ ) {
                if ( io_hctx_item ( "", neg != 0, list[i], id, tok, sizeof ( tok ) ) ) io_hist_filter_set ( tok );
                if ( first ) ui_test_mark ( "io.hctx_set_first" );
                first = false;
            }
        }
        ImGui::EndMenu ( );
    }

    for ( int op = 0; op < 2; op++ ) {
        const bool is_or = ( op == 1 );
        if ( !ImGui::BeginMenu ( is_or ? _L("Add OR##io_hctx_or") : _L("Add AND##io_hctx_and") ) ) {
            if ( !is_or ) ui_test_mark ( "io.hctx_and" );
            continue;
        }
        const char *list[4] = { where[0], where[1], t.pc, t.cycle };
        bool first = true;
        for ( int i = 0; i < 4; i++ ) {
            if ( !list[i] ) continue;
            char id[24];
            snprintf ( id, sizeof ( id ), "io_a%d_%d", op, i );
            for ( int neg = 0; neg < 2; neg++ ) {
                if ( io_hctx_item ( "", neg != 0, list[i], id, tok, sizeof ( tok ) ) ) io_hist_filter_append ( is_or ? " | " : " ", tok );
                if ( first && !is_or ) ui_test_mark ( "io.hctx_and_first" );
                first = false;
            }
        }
        ImGui::EndMenu ( );
    }

    if ( ImGui::BeginMenu ( _L("Add Group##io_hctx_group") ) ) {
        /* operátor & váže těsněji než |: skupina uzavře dosavadní výraz do závorek a teprve pak připojí token */
        const char *tip_and = _("Wraps the current filter in parentheses, then appends ' & token'. Use to AND-narrow an OR chain "
                                "(parser precedence: & binds tighter than |).");
        const char *tip_or = _("Wraps the current filter in parentheses, then appends ' | token'. Use when the current filter is "
                               "itself an AND chain that should be OR-extended as a whole.");
        const char *list[2] = { where[0], t.pc };
        for ( int i = 0; i < 2; i++ ) {
            for ( int op = 0; op < 2; op++ ) {
                const bool is_or = ( op == 1 );
                char id[24];
                snprintf ( id, sizeof ( id ), "io_g%d_%d", op, i );
                for ( int neg = 0; neg < 2; neg++ ) {
                    if ( io_hctx_item ( is_or ? "OR " : "AND ", neg != 0, list[i], id, tok, sizeof ( tok ) ) ) {
                        (void) io_history_filter_string_group_wrap ( g_io_ui.history_filter, sizeof ( g_io_ui.history_filter ),
                                                                     is_or ? IOFILT_GROUP_OR : IOFILT_GROUP_AND, tok );
                    }
                    ui_tooltip ( is_or ? tip_or : tip_and );
                }
            }
        }
        ImGui::EndMenu ( );
    }

    ImGui::Separator ( );
    if ( ImGui::MenuItem ( _L("Show Port in Overview##io_hctx_show") ) ) {
        int digits = 2;
        io_window_request_show_port ( io_hist_catalog_addr ( e, &digits ) );
    }
    ui_test_mark ( "io.hctx_show" );
}


/**
 * @brief Kontextová nabídka řádku historie, kreslená mimo řádek.
 *
 * Nabídka patří události (g_io_ui.ctx_seq a její kopie), ne řádku: zůstane
 * otevřená, i když řádek za běžící emulace odroluje. Když událost mezitím
 * z ringu vypadne, nabídka to řekne místo položek.
 *
 * @pre V těle záložky History, po tabulce, každý snímek na stejné úrovni zásobníku ID.
 */
static void io_hist_row_context ( void )
{
    if ( g_io_ui.ctx_request ) {
        ImGui::OpenPopup ( "##io_hist_ctx" );
        g_io_ui.ctx_request = false;
    }
    if ( !ImGui::BeginPopup ( "##io_hist_ctx" ) ) return;
    const st_IO_HISTORY_EVENT *e = io_hist_event_by_seq ( g_io_ui.ctx_seq );
    if ( e && iow_event_same ( e, &g_io_ui.ctx_event ) ) {
        io_hist_row_menu ( &g_io_ui.ctx_event );
    } else {
        ImGui::TextDisabled ( "%s", _("The event is no longer in the history.") );
    }
    ImGui::EndPopup ( );
}


/**
 * @brief Vykreslí jeden řádek tabulky History.
 *
 * Položka přes celý řádek nese výběr (klik) a kontextovou nabídku (pravý
 * klik kdekoli na řádku; řádek také vybere). Každý výběr řádku vypne
 * Follow, aby vybraný řádek neodjel. Text
 * řádku má barvu podle typu události; typ navíc nese text a šipka směru
 * (čtení doleva, zápis doprava).
 *
 * @param e     Událost; nesmí být NULL.
 * @param seq   Pořadové číslo události (ID řádku a identita výběru).
 * @param mark_pending Vstup i výstup: true = značka prvního celého viditelného řádku (pro testy) ještě nebyla
 *                     v tomto snímku položena; řádek, který ji položí, nastaví false. Nesmí být NULL.
 *
 * Vedlejší efekty: mění výběr, přepínač Follow a žádost o kontextovou nabídku.
 * @pre Uvnitř otevřené tabulky History.
 */
static void io_hist_row ( const st_IO_HISTORY_EVENT *e, uint64_t seq, bool *mark_pending )
{
    const bool selected = ( g_io_ui.selected_seq == seq );
    ui_tool_table_row ( selected );
    const float row_h = ui_px ( UI_TOOL_ROW_H );
    ImGui::PushID ( (const void *) (uintptr_t) seq );

    const ImVec2 pos = ImGui::GetCursorScreenPos ( );
    ImGui::PushStyleColor ( ImGuiCol_Header, ImVec4 ( 0.0f, 0.0f, 0.0f, 0.0f ) );
    if ( ImGui::Selectable ( "##row", selected, UI_TOOL_ROW_SELECTABLE_FLAGS | ImGuiSelectableFlags_AllowOverlap,
                             ImVec2 ( 0.0f, row_h ) ) ) {
        g_io_ui.selected_seq = seq;
        g_io_ui.selected_event = *e;
        g_io_ui.auto_follow = 0;
    }
    ImGui::PopStyleColor ( );
    /* značka pro testy: první řádek, který není zčásti schovaný pod zamrzlým záhlavím */
    if ( *mark_pending && ImGui::GetItemRectMin ( ).y >= ImGui::GetCurrentWindow ( )->ClipRect.Min.y ) {
        ui_test_mark ( "io.row0" );
        *mark_pending = false;
    }
    if ( ImGui::IsItemHovered ( ) && ImGui::IsMouseReleased ( ImGuiMouseButton_Right ) ) {
        /* nabídku kreslí io_hist_row_context() mimo řádek: vydrží, i když řádek odroluje */
        g_io_ui.selected_seq = seq;
        g_io_ui.selected_event = *e;
        g_io_ui.auto_follow = 0;
        g_io_ui.ctx_seq = seq;
        g_io_ui.ctx_event = *e;
        g_io_ui.ctx_request = true;
    }
    ImGui::SetCursorScreenPos ( pos );

    const bool is_read = ( e->flags & IO_HISTORY_FLAG_READ ) != 0;
    const bool is_mem = ( e->flags & IO_HISTORY_FLAG_MEMORY ) != 0;
    const unsigned col = io_hist_type_color ( is_mem, is_read );
    char num[32];

    snprintf ( num, sizeof ( num ), "%u", (unsigned) e->frame );
    io_cell ( num, col, true, true );

    ImGui::TableNextColumn ( );
    snprintf ( num, sizeof ( num ), "%u", (unsigned) e->scanline );
    io_cell ( num, col, true, true );

    ImGui::TableNextColumn ( );
    snprintf ( num, sizeof ( num ), "%u", (unsigned) e->px );
    io_cell ( num, col, true, true );

    ImGui::TableNextColumn ( );
    snprintf ( num, sizeof ( num ), "%u", (unsigned) e->cpu_cycle );
    io_cell ( num, col, true, true );

    ImGui::TableNextColumn ( );
    io_cell_hex ( e->pc, 4, col );

    /* Type: šipka směru a text */
    ImGui::TableNextColumn ( );
    {
        const float is = ui_px ( UI_ICON_SIZE );
        const ImVec2 p = ImGui::GetCursorScreenPos ( );
        (void) ui_draw_icon ( ImGui::GetWindowDrawList ( ), ImVec2 ( p.x, floorf ( p.y + ( row_h - is ) * 0.5f ) ), is,
                              is_read ? ICON_LC_ARROW_LEFT : ICON_LC_ARROW_RIGHT, ui_col ( col ) );
        ImGui::SetCursorPosX ( ImGui::GetCursorPosX ( ) + is + ui_px ( IO_ICON_GAP ) );
        io_cell ( io_hist_type_str ( is_mem, is_read ), col, false, false );
    }

    /* Port (IORQ) a Address (MMIO): vyplněný je vždy jen jeden sloupec */
    int digits = 2;
    const uint16_t caddr = io_hist_catalog_addr ( e, &digits );
    ImGui::TableNextColumn ( );
    if ( is_mem ) io_cell ( "-", UI_COL_TEXT_DISABLED, true, false );
    else io_cell_hex ( caddr, digits, col );
    ImGui::TableNextColumn ( );
    if ( is_mem ) io_cell_hex ( caddr, digits, col );
    else io_cell ( "-", UI_COL_TEXT_DISABLED, true, false );

    ImGui::TableNextColumn ( );
    io_cell_hex ( e->value, 2, col );

    /* Description: popis podle portu a hodnoty, jinak jméno z katalogu */
    ImGui::TableNextColumn ( );
    const char *descr = io_history_describe ( e->port, e->value, is_read, is_mem );
    if ( !descr ) descr = io_history_lookup_port_name ( e->port, is_read, is_mem );
    io_cell ( descr ? descr : "", col, false, false );

    ImGui::PopID ( );
}


/**
 * @brief Tabulka History.
 *
 * Kreslí jen viditelné řádky seznamu s_hview (ImGuiListClipper) a drží
 * tabulku na konci podle přepínače Follow (ui_follow_apply()).
 *
 * @pre s_hview.rows není prázdný.
 */
static void io_hist_render_table ( void )
{
    const st_EVW_SEQ_LIST &rows = s_hview.rows;
    if ( !ui_tool_table_begin ( "##io_hist", 10, ImGuiTableFlags_None ) ) return;
    const float type_w = ui_px ( UI_ICON_SIZE ) + ui_px ( IO_ICON_GAP ) + io_column_width ( _("Type"), "OUT", false );
    io_setup_column ( _("Frame"), "io_hcol_frame", ImGuiTableColumnFlags_WidthFixed, io_column_width ( _("Frame"), "00000000", true ) );
    io_setup_column ( _("Line"), "io_hcol_line", ImGuiTableColumnFlags_WidthFixed, io_column_width ( _("Line"), "000", true ) );
    io_setup_column ( _("Px"), "io_hcol_px", ImGuiTableColumnFlags_WidthFixed, io_column_width ( _("Px"), "0000", true ) );
    io_setup_column ( _("CPU Cycle"), "io_hcol_cycle", ImGuiTableColumnFlags_WidthFixed, io_column_width ( _("CPU Cycle"), "0000000000", true ) );
    io_setup_column ( _("PC"), "io_hcol_pc", ImGuiTableColumnFlags_WidthFixed, io_column_width ( _("PC"), "0x0000", true ) );
    io_setup_column ( _("Type"), "io_hcol_type", ImGuiTableColumnFlags_WidthFixed, type_w );
    io_setup_column ( _("Port"), "io_hcol_port", ImGuiTableColumnFlags_WidthFixed, io_column_width ( _("Port"), "0xCF00", true ) );
    io_setup_column ( _("Address"), "io_hcol_addr", ImGuiTableColumnFlags_WidthFixed, io_column_width ( _("Address"), "0xE000", true ) );
    io_setup_column ( _("Value"), "io_hcol_value", ImGuiTableColumnFlags_WidthFixed, io_column_width ( _("Value"), "0x00", true ) );
    io_setup_column ( _("Description"), "io_hcol_descr", ImGuiTableColumnFlags_WidthStretch, 1.0f );
    ui_tool_table_headers ( );

    const float row_h = ui_px ( UI_TOOL_ROW_H );
    ImGuiListClipper clip;
    clip.Begin ( (int) rows.size ( ), row_h );
    bool mark_pending = true;
    while ( clip.Step ( ) ) {
        for ( int r = clip.DisplayStart; r < clip.DisplayEnd; r++ ) {
            const uint64_t seq = rows.at ( (size_t) r );
            const st_IO_HISTORY_EVENT *e = io_hist_event_by_seq ( seq );
            if ( !e ) {
                /* událost mezitím vypadla z ringu: prázdný řádek drží výšku seznamu */
                ui_tool_table_row ( false );
                continue;
            }
            io_hist_row ( e, seq, &mark_pending );
        }
    }
    bool follow = ( g_io_ui.auto_follow != 0 );
    ui_follow_apply ( &follow );
    g_io_ui.auto_follow = follow ? 1 : 0;
    ui_tool_table_end ( );
}


/**
 * @brief Nabídka tlačítka PC v panelu detailu (pravý klik).
 *
 * Položky: podnabídka "Focus to..." s pěti okny disassembleru, "Add to
 * bookmarks" (záložka se jménem symbolu na adrese, jinak s adresou; otevře
 * okno Bookmarks) a "Add breakpoint" (breakpoint na provedení adresy; na
 * adrese, kde už breakpoint je, vznikne další, stejně jako z disassembleru).
 *
 * @pre V panelu detailu, mimo tabulky "jméno hodnota" (stejná úroveň zásobníku ID každý snímek).
 */
static void io_hist_pc_popup ( void )
{
    if ( g_io_ui.pc_popup_open ) {
        ImGui::OpenPopup ( "io_pc_popup" );
        g_io_ui.pc_popup_open = false;
    }
    if ( !ImGui::BeginPopup ( "io_pc_popup" ) ) return;
    const uint16_t addr = g_io_ui.pc_popup_addr;
    if ( ImGui::BeginMenu ( _L("Focus to...") ) ) {
        for ( int slot = 0; slot < 5; slot++ ) {
            char name[48], label[80];
            snprintf ( name, sizeof ( name ), _("Disassembly #%d"), slot + 1 );
            snprintf ( label, sizeof ( label ), "%s###io_pc_show_%d", name, slot );
            if ( ImGui::MenuItem ( label ) ) dbg_disasm_show_in_slot ( slot, addr );
        }
        ImGui::EndMenu ( );
    }
    ImGui::Separator ( );
    if ( ImGui::MenuItem ( _L("Add to bookmarks") ) ) {
        /* vstup pro bookmarks_add(): jméno symbolu, jinak adresa v jeho zápisu "#XXXX" */
        const st_SYMBOL *sym = sym_db_lookup_by_addr ( addr, 0 );
        char input[64];
        if ( sym && sym->name && sym->name[0] ) snprintf ( input, sizeof ( input ), "%s", sym->name );
        else snprintf ( input, sizeof ( input ), "#%04X", (unsigned) addr );
        bookmarks_add ( input, "" );
        g_gui->showBookmarksWindow = true;
    }
    if ( ImGui::MenuItem ( _L("Add breakpoint") ) ) {
        dbg_ui_bp_add ( addr, NULL );
        dbg_refresh_request ( );
    }
    ImGui::EndPopup ( );
}


/**
 * @brief Panel detailu vybrané události.
 *
 * Dvě tabulky "jméno hodnota" vedle sebe (kdy: Frame, Line, Px, CPU cycle;
 * co: PC, Type, Port nebo Address, Value) a pod nimi řádek Description.
 * Hodnota PC je tlačítko: klik ukáže adresu v prvním okně disassembleru,
 * pravý klik otevře nabídku io_hist_pc_popup().
 *
 * @param e Vybraná událost (kopie); NULL = nic není vybráno.
 * @pre Uvnitř vnořeného okna panelu detailu.
 */
static void io_hist_render_detail ( const st_IO_HISTORY_EVENT *e )
{
    if ( !e ) {
        (void) ui_empty_state ( NULL, _("No event selected"), _("Click a row to see details"), NULL );
        return;
    }
    const bool is_read = ( e->flags & IO_HISTORY_FLAG_READ ) != 0;
    const bool is_mem = ( e->flags & IO_HISTORY_FLAG_MEMORY ) != 0;
    char num[32];

    if ( ImGui::BeginTable ( "##io_det_cols", 2, ImGuiTableFlags_SizingStretchSame ) ) {
        ImGui::TableNextRow ( );
        ImGui::TableSetColumnIndex ( 0 );
        if ( ui_kv_table_begin ( "io_det_when" ) ) {
            ui_kv_row ( _("Frame") );
            snprintf ( num, sizeof ( num ), "%u", (unsigned) e->frame );
            ui_kv_text ( num, false, NULL, 0 );
            ui_kv_row ( _("Line") );
            snprintf ( num, sizeof ( num ), "%u", (unsigned) e->scanline );
            ui_kv_text ( num, false, NULL, 0 );
            ui_kv_row ( _("Px") );
            snprintf ( num, sizeof ( num ), "%u", (unsigned) e->px );
            ui_kv_text ( num, false, NULL, 0 );
            ui_kv_row ( _("CPU Cycle") );
            snprintf ( num, sizeof ( num ), "%u", (unsigned) e->cpu_cycle );
            ui_kv_text ( num, false, NULL, 0 );
            ui_kv_table_end ( );
        }
        ImGui::TableSetColumnIndex ( 1 );
        if ( ui_kv_table_begin ( "io_det_what" ) ) {
            ui_kv_row ( _("PC") );
            {
                UiMonoFontScope mono;
                char pc_btn[24];
                snprintf ( pc_btn, sizeof ( pc_btn ), "0x%04X###io_pc_btn", (unsigned) e->pc );
                if ( ImGui::SmallButton ( pc_btn ) ) dbg_disasm_show_in_slot ( 0, e->pc );
            }
            ui_test_mark ( "io.pc_btn" );
            if ( ImGui::IsItemClicked ( ImGuiMouseButton_Right ) ) {
                g_io_ui.pc_popup_open = true;
                g_io_ui.pc_popup_addr = e->pc;
            }
            ui_tooltip ( _("Focus to primary disassembly. Right-click for additional actions.") );
            ui_kv_row ( _("Type") );
            ui_kv_text ( io_hist_type_str ( is_mem, is_read ), false, NULL, 0 );
            int digits = 2;
            const uint16_t caddr = io_hist_catalog_addr ( e, &digits );
            ui_kv_row ( is_mem ? _("Address") : _("Port") );
            ui_hex_text ( caddr, digits, false );
            ui_kv_row ( _("Value") );
            ui_hex_text ( e->value, 2, false );
            ui_kv_table_end ( );
        }
        ImGui::EndTable ( );
    }
    if ( ui_kv_table_begin ( "io_det_descr" ) ) {
        const char *descr = io_history_describe ( e->port, e->value, is_read, is_mem );
        if ( !descr ) descr = io_history_lookup_port_name ( e->port, is_read, is_mem );
        ui_kv_row ( _("Description") );
        if ( descr ) {
            /* popis je text, ne číslo: základním písmem */
            ImGui::TextUnformatted ( descr );
        } else {
            ui_kv_text ( _("(unknown)"), true, NULL, 0 );
        }
        ui_kv_table_end ( );
    }
    io_hist_pc_popup ( );
}


/**
 * @brief Nápověda syntaxe filtru historie (obsah popupu značky nápovědy).
 *
 * Řádky jsou zarovnané mezerami, proto se kreslí neproporcionálním písmem.
 *
 * @pre Uvnitř otevřeného popupu.
 */
static void io_hist_render_filter_help ( void )
{
    UiMonoFontScope mono;
    ImGui::TextUnformatted (
            _( "Filter syntax (boolean expression):\n"
               "Atoms (leaf tokens):\n"
               "  port:CE       low byte match (8-bit IORQ, ignores random B reg)\n"
               "  port:C0-CF    low byte range\n"
               "  port16:00CE   full 16-bit match (explicit BC pattern)\n"
               "  port16:CF00-CF0F  16-bit range\n"
               "  pc:4042 / pc:4000-40FF          PC match / range\n"
               "  value:42 / value:00-7F          value match / range\n"
               "  frame:>100 / frame:<100 / frame:50-150\n"
               "  cycle:>1000000 / cycle:1000-2000\n"
               "  addr:E008 / addr:E000-E008      MMIO address match / range\n"
               "  in / out      IORQ direction\n"
               "  mr / mw       MMIO direction\n"
               "  text          name substring (case-insensitive)\n"
               "Operators (high to low precedence):\n"
               "  ( )           grouping\n"
               "  !             NOT (over leaf or parenthesized expression)\n"
               "  space & AND   AND (AND keyword is uppercase only)\n"
               "  | OR          OR  (OR keyword is uppercase only)\n"
               "Examples:\n"
               "  port:CE pc:4042            both must match\n"
               "  port:CE | port:CF          either port\n"
               "  (port:CE pc:42) | port:CF  group OR group\n"
               "  !(in | out)                neither IN nor OUT" ) );
}


/**
 * @brief Tažná lišta mezi tabulkou historie a panelem detailu.
 *
 * Tah svisle mění g_io_ui.detail_panel_height (logické px, IO_DETAIL_MIN_H
 * až IO_DETAIL_MAX_H). Pohyb myši se převádí z pixelů na logické px a jeho
 * zlomek se drží mezi snímky, aby lišta při měřítku nad 1 nezaostávala.
 */
static void io_hist_splitter ( void )
{
    static float s_drag_rest = 0.0f;
    const float h = ui_px ( IO_SPLITTER_H );
    const ImVec2 pos = ImGui::GetCursorScreenPos ( );
    const float w = ImGui::GetContentRegionAvail ( ).x;
    ImGui::InvisibleButton ( "##io_hist_splitter", ImVec2 ( w > 1.0f ? w : 1.0f, h ) );
    const bool active = ImGui::IsItemActive ( );
    const bool hovered = ImGui::IsItemHovered ( );
    if ( active ) {
        const float scale = ui_px ( 1.0f );
        s_drag_rest -= ImGui::GetIO ( ).MouseDelta.y / ( scale > 0.0f ? scale : 1.0f );
        const int step = (int) s_drag_rest;
        s_drag_rest -= (float) step;
        int nh = g_io_ui.detail_panel_height + step;
        if ( nh < IO_DETAIL_MIN_H ) nh = IO_DETAIL_MIN_H;
        if ( nh > IO_DETAIL_MAX_H ) nh = IO_DETAIL_MAX_H;
        g_io_ui.detail_panel_height = nh;
    } else {
        s_drag_rest = 0.0f;
    }
    if ( hovered || active ) ImGui::SetMouseCursor ( ImGuiMouseCursor_ResizeNS );
    const float ly = floorf ( pos.y + h * 0.5f );
    ImGui::GetWindowDrawList ( )->AddLine ( ImVec2 ( pos.x, ly ), ImVec2 ( pos.x + w, ly ),
                                            ui_col ( ( hovered || active ) ? UI_COL_ACCENT : UI_COL_BORDER ), ui_border_px ( ) );
}


/**
 * @brief Záložka History: lišta, tabulka událostí a panel detailu.
 *
 * Lišta: filtr výrazem s počtem "zobrazeno / celkem" (při chybě syntaxe
 * s červeným rámečkem), značka nápovědy syntaxe, přepínač Track, vpravo
 * přepínač Follow a Clear (s dotazem).
 *
 * Vedlejší efekty: doplní seznam viditelných událostí
 * (io_hist_view_update()), mění filtr, výběr, přepínače Track a Follow
 * a výšku panelu detailu.
 */
static void io_render_history_tab ( void )
{
    io_hist_view_update ( );

    ui_toolbar_begin ( "io_hist_toolbar" );
    /* počet v poli má místo pro celou historii: lišta neposkočí, když počet událostí přejde přes řád */
    ui_filter_set_next_capacity ( s_snap.capacity );
    (void) ui_filter_field_ex ( "io_hist_filter", g_io_ui.history_filter, (int) sizeof ( g_io_ui.history_filter ),
                                _("port:CE pc:4042 (! for negate)"), s_hview.rows.size ( ), s_snap.count, IO_FILTER_W, ICON_LC_FUNNEL,
                                !g_io_ui.hf_ok );
    ui_test_mark ( "io.hist_filter" );
    ui_toolbar_item ( );
    if ( ui_tool_icon_button ( "##io_hist_help", ICON_LC_CIRCLE_HELP, "?", _("Filter syntax help") ) ) {
        ImGui::OpenPopup ( "##io_hist_help_popup" );
    }
    ui_test_mark ( "io.hist_help" );
    if ( ImGui::BeginPopup ( "##io_hist_help_popup" ) ) {
        io_hist_render_filter_help ( );
        ImGui::EndPopup ( );
    }
    io_toolbar_track ( "io.hist_track" );
    ui_toolbar_right ( );
    {
        bool follow = ( g_io_ui.auto_follow != 0 );
        (void) ui_follow_toggle ( &follow );
        g_io_ui.auto_follow = follow ? 1 : 0;
        ui_test_mark ( "io.follow" );
    }
    if ( ui_toolbar_button ( _L("Clear##io_hist_purge"), ICON_LC_TRASH_2, s_snap.count > 0, _("Discard all recorded I/O events.") ) ) {
        g_io_ui.confirm_clear = true;
    }
    ui_test_mark ( "io.clear" );
    ui_toolbar_end ( );

    /* tabulka vyplní plochu nad tažnou lištou a panelem detailu; malé okno panel zkrátí, tabulka si drží nejmenší výšku */
    int dh = g_io_ui.detail_panel_height;
    if ( dh < IO_DETAIL_MIN_H ) dh = IO_DETAIL_MIN_H;
    if ( dh > IO_DETAIL_MAX_H ) dh = IO_DETAIL_MAX_H;
    const float gap = ImGui::GetStyle ( ).ItemSpacing.y;
    const float split_h = ui_px ( IO_SPLITTER_H );
    const float avail = ImGui::GetContentRegionAvail ( ).y;
    float detail_h = ui_px ( (float) dh );
    float table_h = avail - detail_h - split_h - 2.0f * gap;
    if ( table_h < ui_px ( IO_HIST_TABLE_MIN_H ) ) {
        table_h = ui_px ( IO_HIST_TABLE_MIN_H );
        detail_h = avail - table_h - split_h - 2.0f * gap;
        if ( detail_h < 1.0f ) detail_h = 1.0f;
    }

    if ( ImGui::BeginChild ( "##io_hist_table_pane", ImVec2 ( 0.0f, table_h ) ) ) {
        if ( s_snap.count == 0 ) {
            if ( g_io_ui.tracking_enable == 0 ) {
                if ( ui_empty_state_ex ( ICON_LC_CIRCLE_OFF, _("Tracking is off"), _("Port accesses are recorded only while Track is on."),
                                         _L("Start Tracking##io_hist_empty_track"), ICON_LC_PLAY ) ) {
                    g_io_ui.tracking_enable = 1;
                }
            } else {
                (void) ui_empty_state ( ICON_LC_ACTIVITY, _("No I/O events yet"),
                                        _("Port accesses appear here as the emulated machine runs. A paused emulation records nothing."), NULL );
            }
            ui_test_mark ( "io.empty_action" );
        } else if ( s_hview.rows.size ( ) == 0 ) {
            /* neplatný výraz nepropustí nic: říct to jinak než u filtru, který jen nic nenašel */
            const bool pressed = !g_io_ui.hf_ok
                ? ui_empty_state_ex ( ICON_LC_FUNNEL_X, _("The filter expression is not valid."), g_io_ui.hf_err,
                                      _L("Clear Filter##io_empty_clear"), NULL )
                : ui_empty_state_ex ( ICON_LC_SEARCH, _("No rows match the filter."), NULL, _L("Clear Filter##io_empty_clear"), NULL );
            if ( pressed ) g_io_ui.history_filter[0] = '\0';
            ui_test_mark ( "io.empty_action" );
        } else {
            io_hist_render_table ( );
        }
        io_hist_row_context ( );
    }
    ImGui::EndChild ( );

    io_hist_splitter ( );

    if ( ImGui::BeginChild ( "##io_hist_sel_detail", ImVec2 ( 0.0f, detail_h ), ImGuiChildFlags_None, ImGuiWindowFlags_NoSavedSettings ) ) {
        io_hist_render_detail ( g_io_ui.selected_seq != EVW_SEQ_NONE ? &g_io_ui.selected_event : NULL );
    }
    ImGui::EndChild ( );
}


/* ========================================================================= */
/*  Okno                                                                     */
/* ========================================================================= */

/** @brief Volby kapacity historie v nabídce View. */
static const int s_capacity_options[] = { 1000, 5000, 10000, 25000, 50000 };


/**
 * @brief Změní kapacitu historie; nad neprázdnou historií se nejdřív zeptá.
 *
 * Změna kapacity ring realokuje a zahodí zaznamenané události.
 *
 * @param capacity Nová kapacita.
 */
static void io_capacity_request ( int capacity )
{
    if ( (unsigned) capacity == g_io_history_cfg_capacity ) return;
    if ( s_snap.count > 0 ) {
        g_io_ui.pending_capacity = capacity;
        g_io_ui.confirm_capacity = true;
    } else {
        io_window_request_history_capacity ( capacity );
    }
}


/**
 * @brief Nabídková lišta okna: View > History Capacity, Heat Thresholds..., Reset Activity.
 *
 * Vedlejší efekty: žádost o změnu kapacity (s dotazem), žádost o otevření
 * formuláře prahů, příkaz nulování čítačů aktivity.
 */
static void io_render_menubar ( void )
{
    if ( !ui_tool_menubar_begin ( ) ) return;
    const bool view_open = ImGui::BeginMenu ( _L("View##io_menu_view") );
    if ( !view_open ) ui_test_mark ( "io.menu_view" );
    if ( view_open ) {
        const bool cap_open = ImGui::BeginMenu ( _L("History Capacity##io_menu_cap") );
        if ( !cap_open ) ui_test_mark ( "io.view_cap" );
        if ( cap_open ) {
            for ( size_t i = 0; i < sizeof ( s_capacity_options ) / sizeof ( s_capacity_options[0] ); i++ ) {
                char label[48];
                snprintf ( label, sizeof ( label ), "%d###io_cap_%d", s_capacity_options[i], s_capacity_options[i] );
                if ( ImGui::MenuItem ( label, NULL, (unsigned) s_capacity_options[i] == g_io_history_cfg_capacity ) ) {
                    io_capacity_request ( s_capacity_options[i] );
                }
                if ( i == 0 ) ui_test_mark ( "io.cap_first" );
            }
            ImGui::EndMenu ( );
        }
        if ( ImGui::MenuItem ( _L("Heat Thresholds...##io_menu_heat") ) ) g_io_ui.heat_popup_request = true;
        ui_test_mark ( "io.view_heat" );
        ui_tooltip ( _("Configure activity heat coloring thresholds.") );
        ImGui::Separator ( );
        if ( ImGui::MenuItem ( _L("Reset Activity##io_reset_act") ) ) (void) dbg_ui_io_activity_reset_all ( );
        ui_tooltip ( _("Clear the activity counters of all ports.") );
        ImGui::EndMenu ( );
    }
    ui_tool_menubar_end ( );
}


/**
 * @brief Formulář prahů obarvení aktivity (dialog položky View > Heat Thresholds...).
 *
 * Dva prahy v přístupech za sekundu: od prvního má řádek portu zelený text,
 * od druhého červený podklad. Hodnoty platí hned (tabulka se pod dialogem
 * překresluje); "Reset to defaults" vrátí výchozí 1 a 10000, "Close", Enter
 * i Esc dialog zavřou. Dialog se otevírá uprostřed okna systému, ve kterém
 * okno I/O Ports leží.
 *
 * @pre V okně na úrovni okna, každý snímek na stejné úrovni zásobníku ID.
 */
static void io_render_heat_modal ( void )
{
    char name[160];
    snprintf ( name, sizeof ( name ), "%s###io_heat_modal", _("Heat Thresholds") );
    if ( g_io_ui.heat_popup_request ) {
        ImGui::OpenPopup ( name );
        g_io_ui.heat_popup_request = false;
    }
    ImGui::SetNextWindowPos ( ImGui::GetWindowViewport ( )->GetCenter ( ), ImGuiCond_Appearing, ImVec2 ( 0.5f, 0.5f ) );
    ImGui::PushStyleVar ( ImGuiStyleVar_WindowPadding, ImVec2 ( ui_px ( UI_WINDOW_PAD ), ui_px ( UI_WINDOW_PAD ) ) );
    if ( !ImGui::BeginPopupModal ( name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings ) ) {
        ImGui::PopStyleVar ( );
        return;
    }
    ui_layout_push ( );
    bool close = false;
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    ImGui::PushStyleColor ( ImGuiCol_Text, ui_col ( UI_COL_TEXT_SECONDARY ) );
    ImGui::TextUnformatted ( _("Heat coloring thresholds (hits/s):") );
    ImGui::PopStyleColor ( );
    ImGui::PopFont ( );
    const char *labels[2] = { _("Green text from"), _("Red background from") };
    const float control_w = ui_stepper_width ( ui_stepper_field_width ( 1, 10000000 ), NULL );
    /* dialog má šířku podle obsahu: neviditelná položka mu dá šířku, při které se popisky nezalomí */
    ImGui::Dummy ( ImVec2 ( ui_px ( ui_form_fit_window_width ( IO_HEAT_DIALOG_W, labels, 2, control_w ) - 2.0f * UI_WINDOW_PAD ), 0.0f ) );
    ui_form_set_next_control_need ( control_w );
    if ( ui_form_begin ( "io_heat_form", labels, 2 ) ) {
        ui_form_row ( labels[0] );
        (void) ui_stepper_int ( "##io_heat_text", &g_io_ui.heat_text_active_threshold, 1, 1000000, 10, NULL );
        ui_tooltip ( _("Minimum hits/s to color row text green. Default 1.") );
        ui_form_row ( labels[1] );
        (void) ui_stepper_int ( "##io_heat_bg", &g_io_ui.heat_bg_hot_threshold, 1, 10000000, 1000, NULL );
        ui_tooltip ( _("Minimum hits/s for red row background tint (bottleneck warn). Default 10000.") );
        ui_form_end ( );
    }
    const char *reset_lbl = _L("Reset to defaults##io_heat_reset");
    const char *close_lbl = _L("Close##io_heat_close");
    const char *buttons[2] = { reset_lbl, close_lbl };
    ui_dialog_footer_begin ( NULL, buttons, 2 );
    if ( ui_dialog_footer_button ( reset_lbl, UI_BUTTON_DEFAULT ) ) {
        g_io_ui.heat_text_active_threshold = 1;
        g_io_ui.heat_bg_hot_threshold = 10000;
    }
    ui_test_mark ( "io.heat_reset" );
    if ( ui_dialog_footer_button ( close_lbl, UI_BUTTON_PRIMARY ) ) close = true;
    ui_dialog_footer_end ( );
    if ( ImGui::IsKeyPressed ( ImGuiKey_Escape, false ) && !ImGui::IsAnyItemActive ( ) ) close = true;
    ui_layout_pop ( );
    if ( close ) {
        /* Enter nebo Esc, které modál vyřídily, nesmí v tomto snímku dostat nikdo další */
        ui_modal_consume_keys ( );
        ImGui::CloseCurrentPopup ( );
    }
    ImGui::EndPopup ( );
    ImGui::PopStyleVar ( );
}


/**
 * @brief Stavový řádek: vlevo stav sledování (na záložce History chyba filtru), vpravo počet událostí historie a kapacita.
 * @param tab Zvolená záložka (en_IO_TAB).
 */
static void io_render_statusline ( int tab )
{
    char right[128];
    snprintf ( right, sizeof ( right ), _("History: %zu events, capacity %zu"), s_snap.count, s_snap.capacity );
    if ( tab == IO_TAB_HISTORY && g_io_ui.hf_valid && !g_io_ui.hf_ok ) {
        char left[200];
        snprintf ( left, sizeof ( left ), "%s: %s", _("Filter error"), g_io_ui.hf_err[0] ? g_io_ui.hf_err : "?" );
        ui_statusline_tone ( left, UI_STATUS_ERROR, right );
    } else if ( g_io_ui.tracking_enable != 0 ) {
        ui_statusline_tone ( _("Tracking"), UI_STATUS_OK, right );
    } else {
        ui_statusline_tone ( _("Not tracking"), UI_STATUS_WARN, right );
    }
}


/**
 * @brief Dotazy před zahozením historie: vyprázdnění a změna kapacity.
 *
 * @pre V okně, každý snímek na stejné úrovni zásobníku ID.
 *
 * Vedlejší efekty: po potvrzení posílá emu vláknu příkaz vyprázdnění nebo
 * změny kapacity; výběr se ruší jen když se ring opravdu vyprázdnil.
 */
static void io_render_modals ( void )
{
    char text[256];
    snprintf ( text, sizeof ( text ), _("Discard all %zu recorded I/O events?"), s_snap.count );
    if ( ui_confirm_modal ( "io_confirm_clear", &g_io_ui.confirm_clear, _("Clear I/O History?"), text, _L("Clear##io_confirm_clear_yes"),
                            true ) == 1 ) {
        if ( dbg_ui_io_history_clear ( ) ) g_io_ui.selected_seq = EVW_SEQ_NONE;
    }
    snprintf ( text, sizeof ( text ), _("Change the history capacity to %d events?\nThe %zu recorded events will be discarded."),
               g_io_ui.pending_capacity, s_snap.count );
    if ( ui_confirm_modal ( "io_confirm_capacity", &g_io_ui.confirm_capacity, _("Change History Capacity?"), text,
                            _L("Change##io_confirm_capacity_yes"), true ) == 1 ) {
        io_window_request_history_capacity ( g_io_ui.pending_capacity );
    }
}


void io_window_render ( bool *p_open )
{
    if ( !p_open || !*p_open ) {
        /* Zavřené okno nesleduje: příznak sledování padne, až když ho nedrží ani okno Bus Map.
         * Změnu příznaku musí následovat přepočet zpětných volání procesoru na emu vlákně. */
        if ( io_activity_tracking_set_client ( IO_TRACKING_CLIENT_IO_WINDOW, false ) ) {
            dbg_ui_debugger_state_recompute ( );
        }
        g_io_ui.was_open_last_frame = false;
        return;
    }

    /* Při otevření platí volba Track z konfigurace (sleduje se jen při otevřeném okně). Hrana otevření se vyřizuje
     * před otevřením okna ImGui: okno, které se zrovna nekreslí (celé oříznuté), by ji jinak hlásilo každý snímek. */
    const bool opened_now = !g_io_ui.was_open_last_frame;
    if ( opened_now ) g_io_ui.tracking_enable = g_io_ui.cfg_tracking_active;
    g_io_ui.was_open_last_frame = true;
    io_tracking_apply ( );

    /* Při otevření a při skoku z jiného okna se okno vynese nad ostatní. */
    if ( opened_now || g_io_ui.focus_pending ) ImGui::SetNextWindowFocus ( );

    const st_UI_WINDOW_SPEC spec = { _("I/O Ports###io_main"), "io_main", IO_WIN_W, IO_WIN_H, IO_WIN_MIN_W, IO_WIN_MIN_H,
                                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar, UI_WINDOW_PLACE_PORTRAIT,
                                     UI_WINDOW_KIND_TOOL };
    if ( !ui_window_begin ( &spec, p_open ) ) {
        ui_window_end ( );
        return;
    }

    /* Žádost o fokus z jiného okna: okno nástroje má vlastní okno systému, které je třeba zvednout. */
    if ( g_io_ui.focus_pending ) {
        ImGuiViewport *vp = ImGui::GetWindowViewport ( );
        ImGuiViewport *main_vp = ImGui::GetMainViewport ( );
        ImGuiPlatformIO &pio = ImGui::GetPlatformIO ( );
        if ( vp && vp != main_vp && vp->PlatformWindowCreated && pio.Platform_SetWindowFocus ) pio.Platform_SetWindowFocus ( vp );
        g_io_ui.focus_pending = false;
    }

    io_hist_ring_update ( );
    io_render_menubar ( );

    const char *tab_labels[IO_TAB_COUNT] = { _L("Overview##io_tab_ov"), _L("History##io_tab_hist") };
    const int tab = ui_tabs_bar ( IO_TABS_ID, tab_labels, IO_TAB_COUNT );
    s_active_tab = tab;

    if ( ImGui::BeginChild ( "##io_body", ImVec2 ( 0.0f, -ui_statusline_height ( ) ) ) ) {
        if ( tab == IO_TAB_HISTORY ) io_render_history_tab ( );
        else io_render_overview_tab ( );
    }
    ImGui::EndChild ( );

    /* přepínač Track se mohl změnit v liště: uplatnit ještě v tomto snímku */
    io_tracking_apply ( );
    io_render_statusline ( tab );
    io_render_modals ( );
    io_render_heat_modal ( );

    ui_window_end ( );
}


void io_window_show_hide ( void )
{
    g_gui->showIoWindow = !g_gui->showIoWindow;
}


/* ========================================================================= */
/*  Rozhraní pro testy (tests/ui/test_d9c_ioports.cpp)                       */
/* ========================================================================= */

extern "C" void io_window_test_reset ( void )
{
    g_io_ui = IoUiState ( );
    s_ov = st_IO_OV_MODEL ( );
    s_change_frame = -1;
    s_snap = st_IOW_RING_SNAP ( );
    s_pos = st_IOW_RING_POS ( );
    s_hview = st_IO_HIST_VIEW ( );
    s_active_tab = IO_TAB_OVERVIEW;
    ui_tabs_request_select ( IO_TABS_ID, IO_TAB_OVERVIEW );
}

extern "C" void io_window_test_select_tab ( int tab )
{
    ui_tabs_request_select ( IO_TABS_ID, tab );
}

extern "C" void io_window_test_set_history_filter ( const char *expr )
{
    snprintf ( g_io_ui.history_filter, sizeof ( g_io_ui.history_filter ), "%s", expr ? expr : "" );
}

extern "C" int io_window_test_tab ( void )
{
    return s_active_tab;
}

extern "C" const char *io_window_test_device ( void )
{
    if ( g_io_ui.device == IO_DEVICE_ALL ) return "all";
    if ( g_io_ui.device >= 0 && g_io_ui.device < g_sections_count ) return g_sections[g_io_ui.device].id;
    return "other";
}

extern "C" size_t io_window_test_overview_rows ( void )
{
    return s_ov.rows.size ( );
}

extern "C" size_t io_window_test_overview_ports ( size_t *total )
{
    if ( total ) *total = s_ov.total;
    return s_ov.match;
}

extern "C" bool io_window_test_expanded ( uint16_t addr )
{
    for ( size_t i = 0, n = io_catalog_count ( ); i < n && i < g_io_ui.expanded.size ( ); i++ ) {
        const st_IO_PORT_DESC *p = NULL;
        if ( io_port_listed ( i, &p ) && p->addr == addr && g_io_ui.expanded[i] ) return true;
    }
    return false;
}

extern "C" const char *io_window_test_overview_filter ( void )
{
    return g_io_ui.filter;
}

extern "C" const char *io_window_test_history_filter ( void )
{
    return g_io_ui.history_filter;
}

extern "C" size_t io_window_test_history_shown ( void )
{
    return s_hview.rows.size ( );
}

extern "C" long long io_window_test_selected_cycle ( void )
{
    return ( g_io_ui.selected_seq != EVW_SEQ_NONE ) ? (long long) g_io_ui.selected_event.cpu_cycle : -1;
}

extern "C" bool io_window_test_follow ( void )
{
    return g_io_ui.auto_follow != 0;
}

extern "C" bool io_window_test_tracking ( void )
{
    return g_io_ui.tracking_enable != 0;
}

extern "C" int io_window_test_devices_shown ( void )
{
    return s_test_devices_shown;
}

extern "C" int io_window_test_heat_rows ( int *hot )
{
    if ( hot ) *hot = s_test_rows_hot;
    return s_test_rows_active;
}


/* ========================================================================= */
/*  Konfigurace                                                              */
/* ========================================================================= */

extern "C" void io_window_register_persistence ( void *cmod_void )
{
    if ( !cmod_void ) return;

    st_CFGMODULE *cmod = (st_CFGMODULE *) cmod_void;
    st_CFGELEMENT *elm;

    /* Kapacitu historie (history_capacity) a masku zaznamenávaných portů (record_mask) registruje jádro
     * (io_history_register_persistence()); okno je jen čte. */

    /* Přepínač Follow záložky History. */
    elm = cfgmodule_register_new_element ( cmod, (char *) "history_auto_follow", CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( elm, (void *) &g_io_ui.auto_follow, (void *) &g_io_ui.auto_follow );

    /* Přepínač Track; uplatní se při otevření okna (sleduje se jen při otevřeném okně). */
    elm = cfgmodule_register_new_element ( cmod, (char *) "tracking_active", CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( elm, (void *) &g_io_ui.cfg_tracking_active, (void *) &g_io_ui.cfg_tracking_active );

    /* Výška panelu detailu události v logických px. */
    elm = cfgmodule_register_new_element ( cmod, (char *) "detail_panel_height", CFGENTYPE_UNSIGNED, IO_DETAIL_DEFAULT_H,
                                           IO_DETAIL_MIN_H, IO_DETAIL_MAX_H );
    cfgelement_set_handlers ( elm, (void *) &g_io_ui.detail_panel_height, (void *) &g_io_ui.detail_panel_height );

    /* Prahy obarvení aktivity v přístupech za sekundu: zelený text a červený podklad řádku portu. */
    elm = cfgmodule_register_new_element ( cmod, (char *) "heat_text_active", CFGENTYPE_UNSIGNED, 1, 1, 1000000 );
    cfgelement_set_handlers ( elm, (void *) &g_io_ui.heat_text_active_threshold, (void *) &g_io_ui.heat_text_active_threshold );

    elm = cfgmodule_register_new_element ( cmod, (char *) "heat_bg_hot", CFGENTYPE_UNSIGNED, 10000, 1, 10000000 );
    cfgelement_set_handlers ( elm, (void *) &g_io_ui.heat_bg_hot_threshold, (void *) &g_io_ui.heat_bg_hot_threshold );
}


#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
