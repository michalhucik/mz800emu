/**
 * @file   event_viewer_window.cpp
 * @brief  Okno Events: záznam událostí emulovaného stroje (ring z eventlog.c) jako tabulka a jako obraz rastru.
 *
 * Rozvržení shora dolů:
 *   - nabídková lišta: File (Export..., Import..., Clear...) a View (Color
 *     Rows, Group By, Heatmap, Show Only Bookmarked, Clear All Bookmarks...);
 *   - jedna řada nástrojů: kontrolka a kombo režimu záznamu, filtr výrazem
 *     s počtem "zobrazeno / celkem", nápověda syntaxe, nabídka Presets,
 *     vpravo počet záložek událostí, skok na předchozí a další záložku
 *     a přepínač Follow;
 *   - záložky Log, Strip, Triggers a Recording;
 *   - stavový řádek: vlevo výsledek exportu a importu nebo chyba filtru,
 *     vpravo počty a maska kategorií.
 *
 * Záložka Log: volitelný histogram a tabulka sloupců Pxclk | Frame | Line |
 * Px | PC | hvězda | Category | Sub | Detail, nebo skupiny podle snímku,
 * kategorie či PC. Kreslí se jen viditelné řádky (ImGuiListClipper) nad
 * seznamem viditelných událostí, který se doplňuje o přírůstek ringu
 * a celý přepočítává jen při změně filtru (st_EVW_VIEW).
 *
 * Záložka Strip: obraz rastru X = sloupec, Y = řádek (VIDEO_SCREEN_WIDTH x
 * VIDEO_SCREEN_HEIGHT) s bodem za každou událost současného (volitelně
 * i předchozího) snímku; barva podle kategorie, velikost podle druhu.
 * Bublina, výběr klikem, dvojklik = pauza a disassembler, kontextová
 * nabídka.
 *
 * Záložka Triggers: spouštěče "Pause on match" a "Auto-mark on match"
 * (filtr vyhodnocuje emu vlákno v eventlog_trigger.c). Záložka Recording:
 * režim, kapacita ringu a kategorie, které se zaznamenávají.
 *
 * Identita události: výběr, cíl posunu a seznamy řádků drží pořadová čísla
 * (event_viewer_logic.h), ne indexy v ringu; ty se po zaplnění ringu
 * s každou událostí posouvají. Záložky událostí (hvězda) mají klíč
 * (snímek, pixelový takt) a žijí jen do konce běhu programu.
 *
 * Vlákna: okno kreslí UI vlákno. Ring čte přímo bez zámku (eventlog.c
 * zámek nemá): souběžný zápis emu vlákna může na jeden snímek ukázat
 * sousední událost. Změny stavu jádra (režim, kapacita, vyprázdnění, maska,
 * import, spouštěče) jdou příkazy fronty dbgapi; výjimkou je export, který
 * čte ring přímo z UI vlákna.
 *
 * Životní cyklus: hranu otevření a zavření okna hlásí
 * eventlog_notify_window_open(), která v režimu "While window is open"
 * spouští a zastavuje záznam.
 *
 * @par Licence:
 * GPL-3.0-or-later.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "main.h"
#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "i18n.h"
#include <glib/gstdio.h> /* g_fopen(): cesta v UTF-8 nezávisle na locale CRT */

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/ioview/io_window.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_shortcut.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

#include "debugger/trace/eventlog.h"
#include "debugger/trace/tlog_common.h"  /* tlog_common_get_screens_total() = thread-safe accessor pro g_gdg. */
#include "debugger/trace/marklog.h"  /* MARKLOG_INVALID_ID - zobrazení ID markeru auto-mark triggeru. */
#include "debugger/trace/eventlog_trigger.h"  /* Stav triggerů Pause / Auto-mark on match (emu vlákno). */
#include "debugger/eventlog_filter.h"
#include "debugger/eventlog_decoder.h"  /* eventlog_decode_detail() - Vlna 3 Commit 21. */
#include "debugger/debugger.h"
#include "gdg/video.h"   /* VIDEO_SCREEN_WIDTH per-arch (= total pxclk/scanline). */
#include "emulator/emulator.h" /* EMULATOR_TEST_PAUSED makro - detekce pause stavu pro scanline cursor. */

#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"
#include "emulator/cfgmain.h"

#include "event_viewer_logic.h"
#include "event_viewer_window.h"
#include "emulator/debugger/dbgapi_ui.h"

/**
 * @brief Limit (ms) čekání příkazů Event Vieweru na vyzvednutí emu vláknem.
 *
 * Resize a vyprázdnění ringu jdou přes CMDRQ frontu; v pauze se vykonají
 * hned, za běhu na konci snímku. Při překročení se příkaz neprovede.
 */
#define EVW_CMD_TIMEOUT_MS 1000

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdint>
#include <cmath>
#include <vector>
#include <unordered_map>
#include <algorithm>  /* std::sort - pořadí skupin Group By. */

/* ===========================================================================
 *  Rozměry okna a prvků v logických px (na pixely převádí ui_px())
 * =========================================================================== */

/** @brief Výchozí šířka okna. */
#define EVW_WIN_W 980.0f
/** @brief Výchozí výška okna. */
#define EVW_WIN_H 560.0f
/** @brief Nejmenší šířka okna: lišta se zúženým filtrem a přepínačem Follow jako ikonou se do ní ještě vejde. */
#define EVW_WIN_MIN_W 760.0f
/** @brief Nejmenší výška okna. */
#define EVW_WIN_MIN_H 360.0f
/** @brief Šířka pole filtru v liště (lišta ho smí zúžit až na UI_FILTER_MIN_W). */
#define EVW_FILTER_W 330.0f
/** @brief Šířka pole cesty v modálech Export a Import. */
#define EVW_MODAL_PATH_W 440.0f
/** @brief Šířka pole jména v modálu Save preset. */
#define EVW_MODAL_NAME_W 320.0f
/** @brief Strana barevného čtverečku kategorie v tabulce Log. */
#define EVW_CAT_SQUARE 10.0f
/** @brief Šířka pole kapacity na záložce Recording. */
#define EVW_CAPACITY_W 110.0f
/** @brief Šířka posuvníku Zoom v liště záložky Strip (drážka i pole hodnoty). */
#define EVW_ZOOM_W 130.0f
/** @brief Počet sloupců zaškrtávátek kategorií na záložce Recording. */
#define EVW_CATEGORY_COLUMNS 5

/** @brief ID lišty záložek okna (cíl ui_tabs_request_select()). */
#define EVW_TABS_ID "evw_tabs"

/** @brief Záložky okna v pořadí lišty. */
enum en_EVW_TAB {
    EVW_TAB_LOG = 0,   /**< Tabulka nebo skupiny událostí. */
    EVW_TAB_STRIP,     /**< Obraz rastru s body událostí. */
    EVW_TAB_TRIGGERS,  /**< Spouštěče Pause on match a Auto-mark on match. */
    EVW_TAB_RECORDING, /**< Režim, kapacita a zaznamenávané kategorie. */
    EVW_TAB_COUNT      /**< Počet záložek. */
};

/* ===========================================================================
 *  Konstanty
 * =========================================================================== */

/**
 * @brief Maximální délka filter expression bufferu v UI (ImGui InputText).
 *
 * Záměrně shodné s @c EVENTLOG_FILTER_MAX_EXPR_LEN, aby parser dostal
 * jakýkoliv obsah InputTextu bez ořezání.
 */
#define EVW_FILTER_BUF_LEN   ( EVENTLOG_FILTER_MAX_EXPR_LEN )

/**
 * @brief Počet binů per-frame heatmapy v Log tabu (Vlna 4 Commit 28).
 *
 * Heatmapa rozděluje pxclk osu aktuálního snímku (0..@c VIDEO_SCREEN_WIDTH *
 * @c VIDEO_SCREEN_HEIGHT - 1) na @c EVW_HEATMAP_BIN_COUNT stejně širokých
 * binů. 64 binů je kompromis mezi rozlišením (= dostatečně jemný histogram
 * aby šly odlišit early/mid/late frame fáze) a vizuální čitelností (= bary
 * mají rozumnou šířku i v úzkém okně).
 *
 * Pro MZ-800 PAL (= @c VIDEO_SCREEN_WIDTH=1136, @c VIDEO_SCREEN_HEIGHT=312)
 * vychází jeden bin na ~5538 pxclk = ~5 scanline.
 */
#define EVW_HEATMAP_BIN_COUNT 64

/**
 * @brief Pixelová výška heatmap regionu nad Log tabulkou.
 *
 * Hodnota držena jako @c float aby šla přímo do @c ImVec2() bez konverze.
 * Hodnota je v logických px (použití přes ui_px()); 70 px při měřítku 1,75 =
 * dostatečně velké pro vizuálně čitelné bary, ale nezabírá příliš
 * prostoru nad tabulkou.
 */
#define EVW_HEATMAP_HEIGHT_PX 40.0f

/* ===========================================================================
 *  Heatmap bin struct (Vlna 4 Commit 28)
 * =========================================================================== */

/**
 * @brief Jeden bin per-frame heatmapy nad Log tabulkou.
 *
 * Lifecycle: file-static pole @c s_heatmap o @c EVW_HEATMAP_BIN_COUNT
 * prvcích. Při @c heatmap_enabled se vynuluje a naplní průchodem seznamu
 * viditelných událostí, a to jen když se seznam změnil
 * (evw_render_log_heatmap()).
 *
 * @field total    Součet všech eventů v binu (= výška sloupce).
 * @field per_cat  Histogram per kategorie (= stack chart segments).
 *                 Index 0..EVENTLOG_CAT_COUNT-1 viz @ref en_EVENTLOG_CATEGORY.
 */
typedef struct st_EVW_HEATMAP_BIN {
    uint32_t total;
    uint32_t per_cat[EVENTLOG_CAT_COUNT];
} st_EVW_HEATMAP_BIN;

/* ===========================================================================
 *  Group by enum (Vlna 4 Commit 27)
 * =========================================================================== */

/**
 * @brief Režim seskupování řádků v Log tabu.
 *
 * Nabídka View > Group By přepíná mezi chronologickým výpisem
 * (= výchozí) a třemi pohledy po skupinách. Skupiny udržuje
 * evw_groups_update() nad seznamem viditelných událostí (po masce
 * kategorií, filtru a volbě Show Only Bookmarked).
 *
 * Hodnoty se persistují v cfg klíči @c [EVENT_VIEWER_WINDOW] @c group_by
 * jako uint (= shoda s @c CFGENTYPE_UNSIGNED).
 */
enum en_EVW_GROUP_BY {
    EVW_GROUP_NONE     = 0, /**< Chronologický výpis (= výchozí, beze změny vůči Vlně 1). */
    EVW_GROUP_FRAME    = 1, /**< Skupiny per @c screens_total. */
    EVW_GROUP_CATEGORY = 2, /**< Skupiny per @c category. */
    EVW_GROUP_PC       = 3, /**< Skupiny per @c pc hodnota. */
    EVW_GROUP_COUNT          /**< Sentinel (= počet platných hodnot). */
};

/* ===========================================================================
 *  Stav okna (jen UI vlákno)
 * =========================================================================== */

/** @brief Délka bufferu zprávy stavového řádku: přeložený text + cesta souboru (512 B) + rezerva. */
#define EVW_STATUS_LEN 640

/**
 * @brief Stav okna Events.
 *
 * Výchozí hodnoty nastavuje event_viewer_window_register_persistence();
 * hodnoty z konfigurace (pole cfg_*) se do živých polí přenesou při prvním
 * vykreslení okna.
 *
 * Invarianty: `selected_seq` a `want_scroll_seq` jsou pořadová čísla podle
 * s_ring (event_viewer_logic.h) nebo EVW_SEQ_NONE; při změně segmentu ringu
 * se ruší. `group_by` je hodnota en_EVW_GROUP_BY. `filter_handle` odpovídá
 * textu `filter_text`, kromě snímku, ve kterém je `filter_dirty`.
 */
typedef struct st_EVW_STATE {
    char filter_text[EVW_FILTER_BUF_LEN]; /**< text filtru (pole v liště) */
    st_EVENTLOG_FILTER *filter_handle;    /**< rozebraný filtr z filter_text; NULL při nedostatku paměti */
    bool filter_dirty;                    /**< text se změnil, filtr se má rozebrat znovu */
    unsigned filter_gen;                  /**< číslo rozboru filtru; změna = seznam viditelných řádků neplatí */

    char *cfg_filter_text;    /**< text filtru z konfigurace (paměť vlastní cfgmodule) */
    unsigned cfg_window_open; /**< klíč window_open */

    bool follow_tail;         /**< přepínač Follow: tabulka Log drží konec */
    unsigned cfg_follow_tail; /**< klíč follow_tail */

    uint64_t selected_seq;    /**< vybraná událost tabulky Log; EVW_SEQ_NONE = žádná */
    uint64_t want_scroll_seq; /**< událost, na kterou má tabulka Log posunout; EVW_SEQ_NONE = nic */

    bool show_only_bookmarked; /**< View > Show Only Bookmarked (jen do konce běhu programu) */

    bool row_coloring;         /**< View > Color Rows: podklad řádku barvou kategorie */
    unsigned cfg_row_coloring; /**< klíč row_coloring */

    int group_by;          /**< View > Group By (en_EVW_GROUP_BY) */
    unsigned cfg_group_by; /**< klíč group_by */

    bool heatmap_enabled;         /**< View > Heatmap: histogram nad tabulkou */
    unsigned cfg_heatmap_enabled; /**< klíč heatmap */

    bool open_export;             /**< žádost o otevření modálu Export events */
    bool open_import;             /**< žádost o otevření modálu Import events */
    bool confirm_import;          /**< otevřený dotaz Confirm import */
    bool confirm_clear_ring;      /**< otevřený dotaz před vyprázdněním ringu */
    bool confirm_capacity;        /**< otevřený dotaz před změnou kapacity */
    bool confirm_clear_bookmarks; /**< otevřený dotaz před smazáním záložek událostí */

    int pending_capacity; /**< rozepsaná kapacita na záložce Recording; < 0 = ještě nepřevzatá z jádra */

    char status[EVW_STATUS_LEN]; /**< zpráva stavového řádku (výsledek exportu, importu, příkazu); "" = žádná */
    en_UI_STATUS status_tone;    /**< barva zprávy: UI_STATUS_OK úspěch, UI_STATUS_ERROR chyba */
} st_EVW_STATE;

static st_EVW_STATE s_state = {};

/**
 * @brief Čeká žádost o fokus okna z jiného okna (event_viewer_window_request_focus())?
 *
 * Uplatní se v event_viewer_window_render() před otevřením okna.
 */
static bool s_focus_pending = false;

/**
 * @brief Stav otevření okna v minulém snímku (hrana otevření a zavření).
 *
 * Při změně se volá eventlog_notify_window_open(), aby jádro v režimu
 * "While window is open" spustilo nebo zastavilo záznam.
 */
static bool s_prev_open = false;

/**
 * @brief Už se hodnota window_open z INI uplatnila na okno (jednou za běh programu)?
 *
 * Nastaví ji první volání event_viewer_window_render(). To přichází
 * z bloku debugger_is_initialized() v main_window.cpp, tedy po načtení
 * INI (ui_debugger_cfg_init() při startu na vlákně UI). Je to jediné
 * místo, kde aplikace hodnotu z INI na okno uplatní. Jen vlákno UI.
 */
static bool s_persisted_applied = false;

/**
 * @brief Převzalo už okno hodnoty z konfigurace a nastavilo filtru šíři řádku?
 *
 * Filtr dekóduje `sline:` a `px:` z pixelového taktu ve snímku dělením
 * šíří řádku včetně zatemnění (VIDEO_SCREEN_WIDTH, konstanta překladu);
 * stačí ji nastavit jednou.
 */
static bool s_screen_width_initialized = false;

/** @brief Poloha ringu v pořadových číslech okna, přepočítaná na začátku každého snímku okna. */
static st_EVW_RING_POS s_ring = {};

/** @brief Číslo změny záložek událostí; mění se při každém přidání a smazání (seznam viditelných řádků s volbou Show Only Bookmarked pak neplatí). */
static unsigned s_bookmark_gen = 0;

/* ===========================================================================
 *  Strip tab - state + default colors (Vlna 2 Commit 10)
 * =========================================================================== */

/**
 * @brief UI state pro Strip tab (= 2D canvas).
 *
 * Pole jsou držena v file-static instanci @c s_strip_state. Lifecycle:
 *   - Init v @ref evw_init_strip_state_once() při prvním renderu Strip
 *     tabu (lazy init aby cfg propagate měla šanci proběhnout dřív, ale
 *     fakticky se Strip state z cfg zatím nečte - persistence per-kategorie
 *     barev je follow-up).
 *   - Mutace přes toolbar (mode combo, zoom slider, ColorEdit3 callbacky).
 *
 * @field fit_to_window     Pokud @c true, canvas se škáluje na velikost
 *                          dostupného content regionu se zachováním
 *                          aspect ratio. Pokud @c false, 1 logický px =
 *                          1 fyzický px (= 1:1 mode, scrollbars přes
 *                          ChildWindow).
 * @field zoom              Multiplier nad "fit" nebo "1:1" base scale.
 *                          Range 0.5 .. 4.0, default 1.0.
 * @field category_colors   Per-kategorie ImU32 color (24 hodnot,
 *                          @ref en_EVENTLOG_CATEGORY index). Default
 *                          z @c s_default_category_colors. Mutace přes
 *                          Colors collapsible sekci v toolbaru.
 * @field initialized       One-shot flag pro lazy init (= aby se
 *                          @c category_colors neresetoval každý render).
 * @field show_colors       Toggle Colors collapsible sekce v Strip
 *                          toolbaru (default @c false = collapsed).
 * @field show_previous_frame Toggle "Show previous frame" v Strip
 *                          toolbaru (Commit 12). Default @c false.
 *                          Pokud @c true, render iteruje body z obou
 *                          screens_total (current + current-1)
 *                          a previous se kreslí s alpha/2 (= "ghost"
 *                          overlay). Persistováno v cfg klíči
 *                          @c [EVENT_VIEWER_WINDOW] strip_show_prev.
 * @field cfg_show_previous_frame Cfg-vlastněný uint pro klíč
 *                          @c strip_show_prev. Lifecycle stejný jako
 *                          @c cfg_follow_tail - hodnotu kopíruje
 *                          @c evw_init_strip_state_once() do
 *                          @c show_previous_frame.
 * @field show_grid         Toggle "Grid" v Strip toolbaru. Default
 *                          @c false. Při ON render kreslí jemnou mřížku
 *                          v logical Strip souřadnicích: sekundární
 *                          čáry každých 64 px / 32 sline, primární
 *                          (zvýrazněné) každých 256 px / 128 sline.
 *                          Persistováno v cfg klíči @c strip_grid.
 * @field cfg_show_grid     Cfg-vlastněný uint pro klíč @c strip_grid.
 * @field show_legend       Toggle "Legend" v Strip toolbaru. Default
 *                          @c false. Při ON Strip tab renderuje
 *                          collapsible sekci "Legend" s barevnými
 *                          body + názvy aktivních kategorií
 *                          (dle @c g_eventlog_active_mask).
 *                          Persistováno v cfg klíči @c strip_legend.
 * @field cfg_show_legend   Cfg-vlastněný uint pro klíč @c strip_legend.
 * @field selected_idx      Index vybraného bodu v ringu, platný jen
 *                          v jednom snímku (@c -1 = nic). Mezi snímky
 *                          drží výběr evw_render_strip_tab_stable()
 *                          v pořadových číslech.
 * @field hovered_idx       Index bodu pod ukazatelem myši v tomto snímku.
 * @field popup_idx         Index bodu, pro který je otevřená kontextová
 *                          nabídka; mezi snímky jako @c selected_idx.
 */
typedef struct st_EVW_STRIP_STATE {
    bool     fit_to_window;
    float    zoom;
    ImU32    category_colors[EVENTLOG_CAT_COUNT];
    bool     initialized;
    bool     show_colors;
    int64_t  selected_idx;
    int64_t  hovered_idx;
    int64_t  popup_idx;
    bool     show_previous_frame;
    unsigned cfg_show_previous_frame;
    bool     show_grid;
    unsigned cfg_show_grid;
    bool     show_legend;
    unsigned cfg_show_legend;
} st_EVW_STRIP_STATE;

static st_EVW_STRIP_STATE s_strip_state = {};

/**
 * @brief Cache jednoho vykresleného bodu pro hit-test.
 *
 * Naplní se během render loopu Strip tabu (= zápis při každém
 * @c AddCircleFilled). Po render loopu se vector použije pro lineární
 * scan kandidátů pod kurzorem.
 *
 * @field event_idx   Index eventu v ringu (= @c eventlog_get_event idx).
 * @field screen_x    Absolutní X souřadnice středu bodu v ImGui screen
 *                    space (= po násobení scale + @c canvas_origin.x).
 * @field screen_y    Absolutní Y souřadnice středu bodu.
 * @field radius      Poloměr bodu v screen pixelech (= výsledek
 *                    @c evw_subtype_radius pro danou kategorii).
 * @field from_prev_frame  Flag, zda event pochází z předchozího framu
 *                    (Commit 12 "Show previous frame" toggle). Použito
 *                    v tooltipu pro indikátor "(previous frame)" a pro
 *                    debug pouze - hit-test prioritu nemění.
 */
typedef struct st_EVW_STRIP_DRAWN {
    size_t event_idx;
    float  screen_x;
    float  screen_y;
    float  radius;
    bool   from_prev_frame;
} st_EVW_STRIP_DRAWN;

/**
 * @brief Per-frame draw cache pro hit-test ve Strip tabu.
 *
 * Lifecycle: @c clear() na začátku @c evw_render_strip_tab(),
 * @c push_back() při každém vykresleném bodu, lineární scan po render
 * loopu pro určení hover/click cíle. Vector je file-static aby se
 * znovu nealokovala kapacita každý frame (= amortizovaná O(1) reuse).
 *
 * @note Pro N < 10000 (typicky <2000 visible events/frame) je lineární
 *       scan akceptovatelný (<0.5 ms). Grid binning optimalizace je
 *       follow-up pokud profiling ukáže potřebu.
 */
static std::vector<st_EVW_STRIP_DRAWN> s_strip_drawn;

/* ===========================================================================
 *  Bookmarky (Vlna 2 Commit 14)
 * =========================================================================== */

/**
 * @brief Klíč bookmarku - dvojice (frame number, pxclk uvnitř framu).
 *
 * Klíč je pevný napříč ring overflow - dokud event fyzicky existuje v
 * ringu, hit-test podle @c (screens_total, pxclk_in_screen) ho najde.
 * Po overflow (= ring přepsal event) bookmark přežije, jen
 * @c evw_bookmark_find_event_idx() vrátí @c -1 (= žádný match v ringu).
 *
 * Lifecycle: in-session only (Commit 14). Cfg persistence
 * (@c [EVENT_VIEWER_BOOKMARKS] sekce) je follow-up commit - bookmarky
 * se ztrácí po zavření emu.
 *
 * @field screens_total      Frame number eventu (= @c st_EVENTLOG_EVENT
 *                           field @c screens_total). Unikátní per frame.
 * @field pxclk_in_screen    Pxclk pozice uvnitř framu (0..SCREEN_TICKS-1).
 *                           Unikátní per frame, dohromady s
 *                           @c screens_total tvoří globálně unique klíč.
 */
typedef struct st_EVW_BOOKMARK {
    uint32_t screens_total;
    uint32_t pxclk_in_screen;
} st_EVW_BOOKMARK;

/**
 * @brief Storage pro bookmarky - dynamic array.
 *
 * Pattern stejný jako @c s_strip_drawn (= file-static vector, reuse
 * kapacity, žádná external API). Typicky <100 bookmarků per session,
 * lineární scan stačí.
 *
 * Lifetime: po dobu běhu procesu. Mutace pouze přes API funkce
 * @c evw_bookmark_toggle / @c evw_bookmark_clear_all.
 */
static std::vector<st_EVW_BOOKMARK> s_bookmarks;


/**
 * @brief Vrátí počet aktuálně registrovaných bookmarků.
 *
 * @return Počet bookmarků v @c s_bookmarks (= @c size()).
 */
static size_t evw_bookmark_count ( void )
{
    return s_bookmarks.size ( );
}


/**
 * @brief Test zda dvojice (frame, pxclk) je registrovaná jako bookmark.
 *
 * Lineární scan @c s_bookmarks. Komplexita O(N), N = počet bookmarků
 * (typicky <100, akceptovatelné).
 *
 * @param screens         Frame number eventu.
 * @param pxclk           Pxclk pozice uvnitř framu.
 * @return @c true pokud klíč existuje, jinak @c false.
 */
static bool evw_bookmark_contains ( uint32_t screens, uint32_t pxclk )
{
    for ( const auto &b : s_bookmarks ) {
        if ( b.screens_total == screens && b.pxclk_in_screen == pxclk ) {
            return true;
        }
    }
    return false;
}


/**
 * @brief Toggle bookmark pro daný klíč.
 *
 * Pokud klíč @c (screens, pxclk) existuje v @c s_bookmarks, odstraní
 * ho (= remove bookmark). Jinak přidá nový (= add bookmark).
 *
 * Side effect: mutace @c s_bookmarks vectoru a zvýšení @c s_bookmark_gen.
 *
 * @param screens   Frame number eventu.
 * @param pxclk     Pxclk pozice uvnitř framu.
 */
static void evw_bookmark_toggle ( uint32_t screens, uint32_t pxclk )
{
    for ( auto it = s_bookmarks.begin ( ); it != s_bookmarks.end ( ); ++it ) {
        if ( it->screens_total == screens && it->pxclk_in_screen == pxclk ) {
            s_bookmarks.erase ( it );
            s_bookmark_gen++;
            return;
        }
    }
    st_EVW_BOOKMARK nb;
    nb.screens_total   = screens;
    nb.pxclk_in_screen = pxclk;
    s_bookmarks.push_back ( nb );
    s_bookmark_gen++;
}


/**
 * @brief Smaže všechny bookmarky.
 *
 * Side effect: vyprázdní @c s_bookmarks (= @c clear()) a zvýší
 * @c s_bookmark_gen. Kapacita vectoru se neuvolňuje - další push_back
 * paměť využije znovu.
 */
static void evw_bookmark_clear_all ( void )
{
    s_bookmarks.clear ( );
    s_bookmark_gen++;
}


/**
 * @brief Default Mesen-inspired color scheme per kategorie.
 *
 * Index = @ref en_EVENTLOG_CATEGORY hodnota (0..23). Hodnoty jsou
 * @c ImU32 v ABGR layoutu (= @c IM_COL32 makro). Mapování dle README
 * Vlny 2 (Mesen-inspired):
 *   - CPU red / orange (interrupt activity)
 *   - IORQ cyan / blue
 *   - MMIO gray / brown
 *   - GDG green family (mode/banking/scroll/colors/video)
 *   - PIO/CTC purple family
 *   - PSG magenta
 *   - FDC amber
 *   - BP_FIRE / USER_MARK bright white (velké body, viditelné na pozadí)
 *
 * Při změně default hodnot zachovat index alignment s
 * @c en_EVENTLOG_CATEGORY (= kompilační chyba pokud se nový bod přidá
 * na střed enumu místo na konec).
 */
static const ImU32 s_default_category_colors[EVENTLOG_CAT_COUNT] = {
    IM_COL32 ( 255,  68,  68, 255 ), /* EVENTLOG_CAT_CPU_INT       = 0  red */
    IM_COL32 ( 255, 136,   0, 255 ), /* EVENTLOG_CAT_CPU_PIN_EDGE  = 1  orange */
    IM_COL32 ( 255,  68,  68, 255 ), /* EVENTLOG_CAT_IRQ_ACK_IM2   = 2  red */
    IM_COL32 (  68, 170, 255, 255 ), /* EVENTLOG_CAT_IORQ_IN       = 3  cyan */
    IM_COL32 (  68, 136, 255, 255 ), /* EVENTLOG_CAT_IORQ_OUT      = 4  blue */
    IM_COL32 ( 136, 136, 136, 255 ), /* EVENTLOG_CAT_MMIO_R        = 5  gray */
    IM_COL32 ( 170, 136, 136, 255 ), /* EVENTLOG_CAT_MMIO_W        = 6  brown-gray */
    IM_COL32 (  68, 255,  68, 255 ), /* EVENTLOG_CAT_GDG_MODE      = 7  green */
    IM_COL32 (  34, 200,  34, 255 ), /* EVENTLOG_CAT_GDG_BANKING   = 8  dark green */
    IM_COL32 ( 136, 255,  68, 255 ), /* EVENTLOG_CAT_GDG_HWSCROLL  = 9  lime */
    IM_COL32 ( 255, 255,  68, 255 ), /* EVENTLOG_CAT_GDG_COLORS    = 10 yellow */
    IM_COL32 (  34, 102,  34, 255 ), /* EVENTLOG_CAT_GDG_VIDEO     = 11 dark green */
    IM_COL32 ( 136, 136, 255, 255 ), /* EVENTLOG_CAT_PIO8255       = 12 light purple */
    IM_COL32 ( 170, 136, 255, 255 ), /* EVENTLOG_CAT_CTC8253       = 13 lavender */
    IM_COL32 ( 136, 100, 255, 255 ), /* EVENTLOG_CAT_PIOZ80        = 14 violet */
    IM_COL32 ( 255,  68, 255, 255 ), /* EVENTLOG_CAT_PSG           = 15 magenta */
    IM_COL32 ( 255, 170,   0, 255 ), /* EVENTLOG_CAT_FDC           = 16 amber */
    IM_COL32 ( 136, 136,  68, 255 ), /* EVENTLOG_CAT_MEMEXT        = 17 olive */
    IM_COL32 ( 255, 255, 255, 255 ), /* EVENTLOG_CAT_BP_FIRE       = 18 white (big) */
    IM_COL32 ( 255, 255, 255, 255 ), /* EVENTLOG_CAT_USER_MARK     = 19 white (huge) */
    IM_COL32 ( 220, 220, 220, 255 ), /* EVENTLOG_CAT_CPU_CTRL      = 20 light gray */
    IM_COL32 ( 255, 200,  68, 255 ), /* EVENTLOG_CAT_GDG_WFRF      = 21 amber-yellow */
    IM_COL32 ( 200, 136,   0, 255 ), /* EVENTLOG_CAT_QD            = 22 dark amber */
    IM_COL32 ( 136, 136,  68, 255 ), /* EVENTLOG_CAT_RD            = 23 olive */
    IM_COL32 ( 255, 255, 255, 255 ), /* EVENTLOG_CAT_SYS           = 24 white (lifecycle) */
};

/* ===========================================================================
 *  Helpers - decoder / formatter
 * =========================================================================== */

/**
 * @brief Dekóduje @c pxclk_in_screen na (scanline, px column).
 *
 * Filter modul drží šíři screenu interně (set přes
 * @c eventlog_filter_set_screen_width). Pro UI tabulku potřebujeme
 * stejné dekódování - duplikujeme dělení tady, ne přes filter API
 * (filter API nemá public getter na width).
 *
 * Width = celý pxclk per scanline VČETNĚ blanking (@c VIDEO_SCREEN_WIDTH).
 * Pro MZ-800 PAL: 80 (Hsync) + 106 (back porch) + 928 (display) + 22
 * (front porch) = 1136 pxclk/scanline. Decoded sline 0..311.
 *
 * @param pxclk_in_screen  Vstupní pozice v aktuálním snímku.
 * @param[out] sline       Scanline 0..VIDEO_SCREEN_HEIGHT-1.
 * @param[out] px          Pixel column 0..VIDEO_SCREEN_WIDTH-1.
 */
static void evw_decode_raster ( uint32_t pxclk_in_screen,
                                 uint32_t *sline, uint32_t *px )
{
    const uint32_t width = (uint32_t) VIDEO_SCREEN_WIDTH;
    *sline = pxclk_in_screen / width;
    *px    = pxclk_in_screen % width;
}


/**
 * @brief Zformátuje krátký subtype label per kategorie (Sub sloupec).
 *
 * Vlna 3 Commit 22: dispatch na @c eventlog_decode_subtype_short() v
 * pure-C decoderu (viz @c debugger/eventlog_decoder.h). UI wrapper
 * zachovaný jen pro kompatibilitu s call-sites z Vlny 1/2 v tomto
 * souboru - logika kompletně v decoder modulu (= testovatelná z
 * @c tests/debugger/test_eventlog_decoder.c).
 *
 * Výstup je vždy max 8 viditelných znaků; pro kategorie bez smysluplného
 * subtype vrací @c "-".
 *
 * @param category  @ref en_EVENTLOG_CATEGORY hodnota.
 * @param subtype   Per-kategorie subtype hodnota.
 * @param buf       Output buffer.
 * @param buf_len   Velikost output bufferu (doporučeno >= 16 B).
 */
static void evw_format_subtype ( uint8_t category, uint8_t subtype,
                                  char *buf, size_t buf_len )
{
    eventlog_decode_subtype_short ( category, subtype, buf, buf_len );
}


/**
 * @brief Zformátuje plný popis (kategorie, subtype) pro hover tooltip.
 *
 * Vlna 3 Commit 22: thin wrapper nad
 * @c eventlog_decode_subtype_full(). Volá se z Log tabu při hover nad
 * Sub buňkou a ze Strip tooltipu jako čitelnější varianta zkratky.
 *
 * @param category  @ref en_EVENTLOG_CATEGORY hodnota.
 * @param subtype   Per-kategorie subtype hodnota.
 * @param buf       Output buffer.
 * @param buf_len   Velikost output bufferu (doporučeno >= 64 B).
 */
static void evw_format_subtype_full ( uint8_t category, uint8_t subtype,
                                       char *buf, size_t buf_len )
{
    eventlog_decode_subtype_full ( category, subtype, buf, buf_len );
}


/**
 * @brief Zformátuje Detail sloupec per kategorie (rich decoder, Vlna 3).
 *
 * Thin wrapper nad @c eventlog_decode_detail() z @c debugger/eventlog_decoder.h.
 * Decoder modul je pure C bez ImGui dependencies (= testovatelný z
 * @c test_eventlog_decoder.c).
 *
 * Per-kategorie formát výstupu viz @c eventlog_decoder.h hlavička.
 *
 * @param e        Pointer na event z ringu.
 * @param buf      Output buffer.
 * @param buf_len  Velikost bufferu (doporučeno 128 B).
 */
static void evw_format_detail ( const st_EVENTLOG_EVENT *e,
                                 char *buf, size_t buf_len )
{
    eventlog_decode_detail ( e, buf, buf_len );
}


/**
 * @brief Provede reparse @c s_state.filter_text -> @c s_state.filter_handle.
 *
 * Volá se při @c s_state.filter_dirty == @c true. Předchozí handle se
 * uvolní. Při OOM ponechá handle @c NULL (= @c eventlog_filter_match
 * vrátí @c false pro všechny eventy, UI to logicky interpretuje jako
 * "match všeho NEbude" - ale stejné chování pro syntax error
 * zachovává handle s error stringem, kdy match také vrací @c false).
 *
 * Zvýší @c s_state.filter_gen: seznam viditelných událostí se při příštím
 * evw_view_update() přepočítá celý.
 */
static void evw_reparse_filter ( void )
{
    if ( s_state.filter_handle ) {
        eventlog_filter_free ( s_state.filter_handle );
        s_state.filter_handle = NULL;
    }
    s_state.filter_handle = eventlog_filter_parse ( s_state.filter_text );
    s_state.filter_dirty = false;
    s_state.filter_gen++;
}

/* ===========================================================================
 *  Seznam viditelných událostí
 * =========================================================================== */

/**
 * @brief Událost podle pořadového čísla.
 *
 * @param seq Pořadové číslo podle s_ring.
 * @return Událost v ringu (paměť vlastní ring), nebo NULL, když už v ringu není.
 * @pre s_ring odpovídá tomuto snímku (evw_view_update()).
 */
static const st_EVENTLOG_EVENT *evw_event_by_seq ( uint64_t seq )
{
    const int64_t idx = evw_seq_to_index ( seq, s_ring.end_seq, s_ring.count );
    return ( idx < 0 ) ? NULL : eventlog_get_event ( (size_t) idx );
}


/**
 * @brief Seznam událostí, které projdou maskou kategorií, filtrem a volbou Show Only Bookmarked.
 *
 * Tabulka Log, skupiny, histogram i počty berou řádky odsud; ring se kvůli
 * nim neprochází. Seznam se každý snímek jen doplní o nové události
 * a zepředu zkrátí o ty, které z ringu vypadly. Celý se přepočítá, když se
 * změní filtr, maska, volba záložek (nebo záložky při zapnuté volbě) nebo
 * segment ringu. Filtr s časovou podmínkou (before, after, near) závisí na
 * okolních událostech, proto se s ním seznam přepočítá při každém
 * přírůstku ringu.
 *
 * Invarianty: `rows` je vzestupný seznam seq událostí ringu; `gen` se
 * změní při každé změně obsahu `rows`, `rebuild_gen` při každém úplném
 * přepočtu; `appended` je počet položek přidaných od posledního úplného
 * přepočtu.
 */
typedef struct st_EVW_VIEW {
    st_EVW_SEQ_LIST rows;     /**< viditelné události */
    bool valid;               /**< seznam byl aspoň jednou sestaven */
    uint64_t done_seq;        /**< seq, po které je ring zpracovaný (první nezpracované) */
    unsigned filter_gen;      /**< s_state.filter_gen při sestavení */
    uint64_t mask;            /**< maska kategorií při sestavení */
    bool only_bookmarked;     /**< volba Show Only Bookmarked při sestavení */
    unsigned bookmark_gen;    /**< s_bookmark_gen při sestavení */
    unsigned gen;             /**< číslo změny obsahu */
    unsigned rebuild_gen;     /**< číslo úplného přepočtu */
    uint64_t appended;        /**< počet položek přidaných od posledního úplného přepočtu */
} st_EVW_VIEW;

static st_EVW_VIEW s_view = {};


/**
 * @brief Projde událost maskou kategorií, filtrem a volbou Show Only Bookmarked?
 *
 * @param e   Událost; nesmí být NULL.
 * @param ctx Kontext filtru (rozsah ringu pro časové podmínky).
 * @return true = událost se v okně ukazuje.
 */
static bool evw_event_visible ( const st_EVENTLOG_EVENT *e, const st_EVENTLOG_FILTER_CTX *ctx )
{
    /* kategorie mimo masku (i neznámá z importovaného souboru) se neukazuje */
    if ( e->category >= 64 ) return false;
    if ( !( g_eventlog_active_mask & ( UINT64_C(1) << e->category ) ) ) return false;
    if ( !eventlog_filter_match_ctx ( s_state.filter_handle, e, ctx ) ) return false;
    if ( s_state.show_only_bookmarked
         && !evw_bookmark_contains ( e->screens_total, e->pxclk_in_screen ) ) {
        return false;
    }
    return true;
}


/**
 * @brief Přečte stav ringu a doplní (nebo přepočítá) seznam viditelných událostí.
 *
 * Volá se jednou za snímek okna před kreslením. Při změně segmentu ringu
 * zruší výběr a cíl posunu; výběr zruší i tehdy, když vybraná událost
 * z ringu vypadla.
 *
 * @post s_ring a s_view odpovídají stavu ringu přečtenému na začátku volání.
 *
 * Vedlejší efekty: čte ring bez zámku (viz hlavička souboru).
 */
static void evw_view_update ( void )
{
    if ( s_state.filter_dirty ) evw_reparse_filter ( );

    const bool renumbered = evw_ring_pos_update ( &s_ring, g_eventlog.segment, g_eventlog.next_seq,
                                                  eventlog_get_count ( ) );
    const uint64_t first_seq = s_ring.end_seq - s_ring.count;
    if ( renumbered ) {
        s_state.selected_seq = EVW_SEQ_NONE;
        s_state.want_scroll_seq = EVW_SEQ_NONE;
    } else if ( s_state.selected_seq != EVW_SEQ_NONE && s_state.selected_seq < first_seq ) {
        /* vybraná událost z ringu vypadla */
        s_state.selected_seq = EVW_SEQ_NONE;
    }

    st_EVW_VIEW &v = s_view;
    const uint64_t mask = g_eventlog_active_mask;
    bool rebuild = !v.valid || renumbered
                   || v.filter_gen != s_state.filter_gen
                   || v.mask != mask
                   || v.only_bookmarked != s_state.show_only_bookmarked
                   || ( s_state.show_only_bookmarked && v.bookmark_gen != s_bookmark_gen )
                   || v.done_seq > s_ring.end_seq;
    if ( !rebuild && v.done_seq != s_ring.end_seq
         && eventlog_filter_has_temporal ( s_state.filter_handle ) ) {
        /* časová podmínka: nová událost může změnit shodu starších */
        rebuild = true;
    }

    st_EVENTLOG_FILTER_CTX ctx;
    ctx.events = NULL; /* NULL = filtr čte okolní události přes eventlog_get_event() */
    ctx.count  = s_ring.count;

    uint64_t from;
    bool changed = false;
    if ( rebuild ) {
        v.rows.clear ( );
        v.rebuild_gen++;
        v.appended = 0;
        v.valid = true;
        v.filter_gen = s_state.filter_gen;
        v.mask = mask;
        v.only_bookmarked = s_state.show_only_bookmarked;
        v.bookmark_gen = s_bookmark_gen;
        from = first_seq;
        changed = true;
    } else {
        if ( v.rows.trim ( first_seq ) > 0 ) changed = true;
        from = ( v.done_seq > first_seq ) ? v.done_seq : first_seq;
    }

    for ( uint64_t seq = from; seq < s_ring.end_seq; seq++ ) {
        const st_EVENTLOG_EVENT *e = eventlog_get_event ( (size_t) ( seq - first_seq ) );
        if ( !e ) continue;
        if ( !evw_event_visible ( e, &ctx ) ) continue;
        v.rows.push ( seq );
        v.appended++;
        changed = true;
    }
    v.done_seq = s_ring.end_seq;
    if ( changed ) v.gen++;
}


/**
 * @brief Najde v ringu nejnovější událost s daným klíčem (snímek, pixelový takt ve snímku).
 *
 * Lineární průchod od konce ringu; volá se jen na stisk (skok na poslední
 * shodu spouštěče).
 *
 * @param screens Číslo snímku.
 * @param pxclk   Pixelový takt ve snímku.
 * @return Pořadové číslo události, nebo EVW_SEQ_NONE, když v ringu není.
 */
static uint64_t evw_find_seq_by_key ( uint32_t screens, uint32_t pxclk )
{
    for ( size_t i = s_ring.count; i > 0; i-- ) {
        const st_EVENTLOG_EVENT *e = eventlog_get_event ( i - 1 );
        if ( !e ) continue;
        if ( e->screens_total == screens && e->pxclk_in_screen == pxclk ) {
            return evw_index_to_seq ( i - 1, s_ring.end_seq, s_ring.count );
        }
    }
    return EVW_SEQ_NONE;
}


/**
 * @brief Vybere událost, požádá tabulku Log o posun na ni a přepne na záložku Log.
 *
 * Vypne Follow, aby tabulka na události zůstala.
 *
 * @param seq Pořadové číslo události; EVW_SEQ_NONE = nic.
 */
static void evw_show_in_log ( uint64_t seq )
{
    if ( seq == EVW_SEQ_NONE ) return;
    s_state.selected_seq = seq;
    s_state.want_scroll_seq = seq;
    s_state.follow_tail = false;
    ui_tabs_request_select ( EVW_TABS_ID, EVW_TAB_LOG );
}


/**
 * @brief Skočí na předchozí nebo další událost se záložkou mezi viditelnými řádky.
 *
 * Hledá od vybrané události (bez výběru od začátku, resp. od konce
 * seznamu). Událost skrytou filtrem přeskočí, protože by na ni tabulka
 * neměla kam posunout.
 *
 * @param direction +1 = další (novější), -1 = předchozí (starší).
 * @return true = záložka nalezena a vybrána.
 */
static bool evw_bookmark_jump ( int direction )
{
    if ( s_bookmarks.empty ( ) || ( direction != +1 && direction != -1 ) ) return false;
    const st_EVW_SEQ_LIST &rows = s_view.rows;
    const size_t n = rows.size ( );
    if ( n == 0 ) return false;

    /* pozice, od které se hledá: první řádek za (před) vybranou událostí */
    int64_t pos;
    if ( s_state.selected_seq == EVW_SEQ_NONE ) {
        pos = ( direction == +1 ) ? 0 : (int64_t) n - 1;
    } else {
        const size_t lb = rows.lower_bound ( s_state.selected_seq );
        if ( direction == +1 ) {
            pos = (int64_t) lb + ( ( lb < n && rows.at ( lb ) == s_state.selected_seq ) ? 1 : 0 );
        } else {
            pos = (int64_t) lb - 1;
        }
    }
    for ( ; pos >= 0 && pos < (int64_t) n; pos += direction ) {
        const uint64_t seq = rows.at ( (size_t) pos );
        const st_EVENTLOG_EVENT *e = evw_event_by_seq ( seq );
        if ( !e ) continue;
        if ( evw_bookmark_contains ( e->screens_total, e->pxclk_in_screen ) ) {
            evw_show_in_log ( seq );
            return true;
        }
    }
    return false;
}


/* ===========================================================================
 *  Zpráva stavového řádku, pauza a schránka
 * =========================================================================== */

/**
 * @brief Nastaví zprávu stavového řádku.
 * @param tone Barva: UI_STATUS_OK = úspěch, UI_STATUS_ERROR = chyba.
 * @param text Hotový (přeložený) text; NULL = zprávu smaže.
 */
static void evw_set_status ( en_UI_STATUS tone, const char *text )
{
    snprintf ( s_state.status, sizeof ( s_state.status ), "%s", text ? text : "" );
    s_state.status_tone = tone;
}


/**
 * @brief Pozastaví emulaci a volitelně ukáže PC události v disassembleru.
 *
 * Vypne Follow: uživatel si vybral konkrétní řádek a tabulka mu nemá
 * ujet na konec.
 *
 * @param e            Událost; NULL = nic.
 * @param focus_disasm true = ukázat e->pc v disassembleru 0.
 *
 * Vedlejší efekty: synchronní příkaz pauzy (dbg_ui_pause()); když se
 * neprovede, stav pauzy se srovná v dalším snímku.
 * @pre UI vlákno.
 */
static void evw_click_pause ( const st_EVENTLOG_EVENT *e, bool focus_disasm )
{
    if ( !e ) return;
    dbg_ui_pause ( );
    if ( focus_disasm ) {
        dbg_disasm_show_in_slot ( 0, e->pc );
    }
    s_state.follow_tail = false;
}


/**
 * @brief Zkopíruje do schránky jeden řádek textu s údaji události.
 *
 * Tvar: `frame=N pxclk=N sline=N px=N pc=0xXXXX cat=jméno sub=N popis`
 * (pxclk = celkový čítač pixelových taktů, stejně jako sloupec Pxclk).
 *
 * @param e Událost; NULL = nic.
 */
static void evw_copy_event ( const st_EVENTLOG_EVENT *e )
{
    if ( !e ) return;
    const char *cat_name = eventlog_filter_cat_to_name ( e->category );
    if ( !cat_name ) cat_name = "?";
    char detail[128];
    evw_format_detail ( e, detail, sizeof ( detail ) );
    uint32_t sline = 0, px = 0;
    evw_decode_raster ( e->pxclk_in_screen, &sline, &px );
    char dump[256];
    snprintf ( dump, sizeof ( dump ),
               "frame=%u pxclk=%llu sline=%u px=%u pc=0x%04X "
               "cat=%s sub=%u %s",
               (unsigned) e->screens_total,
               (unsigned long long) e->pxclk_total,
               (unsigned) sline, (unsigned) px,
               (unsigned) e->pc, cat_name,
               (unsigned) e->subtype, detail );
    ImGui::SetClipboardText ( dump );
}


/**
 * @brief Bublina se zalomeným textem u ukazatele myši (pro místa, kde poslední položka ImGui není ta, ke které text patří).
 *        Zkratky ukazuje podle platformy (ui_shortcut_text()).
 * @param text Přeložený text; NULL nebo prázdný = nic.
 */
static void evw_tooltip_text ( const char *text )
{
    if ( !text || !*text ) return;
    /* písmo a zalamování se vyjmou před EndTooltip() (UiTooltipScope) */
    if ( UiTooltipScope tip{} ) {
        ImGui::TextUnformatted ( ui_shortcut_text ( text ).c_str ( ) );
    }
}


/* ===========================================================================
 *  Triggery Pause on match (Commit 19) a Auto-mark on match (Commit 20)
 *
 *  Stav, který čtou callbacky v eventlog_record() na emu vlákně (filtr,
 *  jméno markeru, ID markeru, gate, počítadla shod), vlastní
 *  eventlog_trigger.c a mění ho jen emu vlákno. Okno si drží jen editační
 *  buffery a chybovou zprávu parse pro zobrazení; každou změnu naparsuje
 *  do NOVÉHO filtru a předá ho příkazem fronty dbgapi
 *  (dbg_ui_eventlog_trigger_set), který starý filtr uvolní až po jeho
 *  vrácení emu vláknem. Počítadla shod zobrazuje z
 *  eventlog_trigger_get_status() a maže příkazem.
 * =========================================================================== */

/**
 * @brief Délka bufferu pro kopii chybové zprávy parse filtru triggeru
 *        (včetně NUL); delší zpráva se zkrátí.
 */
#define EVW_TRIGGER_ERR_LEN 256

/**
 * @brief Naparsuje výraz triggeru a výsledek předá emu vláknu.
 *
 * Výraz se parsuje vždy (kvůli zobrazení chyby syntaxe i u vypnutého
 * triggeru). Trigger se zapne jen při (@p enabled && neprázdný výraz &&
 * neprázdné jméno u AUTOMARK && eventlog_trigger_filter_is_armable()) -
 * prázdný výraz by byl "match all" (pauza / marker na každou událost),
 * temporální filtr callback vyhodnotit neumí. Jinak se filtr uvolní a
 * trigger se vypne, pokud je zapnutý; vypnutý trigger se příkazem
 * neobtěžuje (psaní do textboxu vypnutého triggeru tak frontu nezatěžuje).
 *
 * @param kind     Druh triggeru.
 * @param enabled  Stav checkboxu.
 * @param expr     Text výrazu (UI buffer).
 * @param name     AUTOMARK: text jména (UI buffer); PAUSE: @c NULL.
 * @param[out] err_out Kopie chybové zprávy parse, "" = bez chyby.
 * @param err_len  Velikost @p err_out (> 0).
 *
 * Vedlejší efekty: synchronní příkaz fronty dbgapi (blokuje UI vlákno
 * do vyzvednutí, nejvýš DBG_UI_EVENTLOG_CMD_TIMEOUT_MS). Při neprovedení
 * příkazu zůstane stav triggeru beze změny (zobrazení to ukáže přes
 * eventlog_trigger_get_status()) a nový filtr helper uvolní.
 *
 * @pre Volat z UI vlákna.
 */
static void evw_trigger_apply ( en_EVENTLOG_TRIGGER_KIND kind, bool enabled,
                                const char *expr, const char *name,
                                char *err_out, size_t err_len )
{
    err_out[0] = '\0';

    st_EVENTLOG_FILTER *f = NULL;
    if ( expr[0] != '\0' ) {
        f = eventlog_filter_parse ( expr );
        const char *err = eventlog_filter_get_error ( f );
        if ( err ) snprintf ( err_out, err_len, "%s", err );
    }

    bool want = enabled
                && f != NULL
                && expr[0] != '\0'
                && ( name == NULL || name[0] != '\0' )
                && eventlog_trigger_filter_is_armable ( f );
    if ( want ) {
        /* Helper vlastnictví f převezme v každém případě. */
        (void) dbg_ui_eventlog_trigger_set ( (uint32_t) kind, f, name );
        return;
    }

    eventlog_filter_free ( f );
    st_EVENTLOG_TRIGGER_STATUS st;
    eventlog_trigger_get_status ( kind, &st );
    if ( st.armed ) {
        (void) dbg_ui_eventlog_trigger_set ( (uint32_t) kind, NULL, NULL );
    }
}


/**
 * @brief Editační stav pause-on-match triggeru v okně Events.
 *
 * Patří jen UI vláknu. Filtr, gate a údaje o poslední shodě vlastní
 * eventlog_trigger.c (viz začátek sekce).
 *
 * @field enabled  Stav checkboxu "Pause on match".
 * @field expr     ImGui buffer výrazu filtru, NUL-terminated, max
 *                 @c EVW_FILTER_BUF_LEN.
 * @field dirty    Uživatel změnil checkbox nebo text - v tomto snímku
 *                 proběhne @ref evw_trigger_apply().
 * @field error    Kopie chybové zprávy posledního parse ("" = bez chyby).
 */
typedef struct st_EVW_PAUSE_TRIGGER {
    bool enabled;
    char expr[EVW_FILTER_BUF_LEN];
    bool dirty;
    char error[EVW_TRIGGER_ERR_LEN];
} st_EVW_PAUSE_TRIGGER;

static st_EVW_PAUSE_TRIGGER s_pause_trigger = {};


/**
 * @brief Velikost UI bufferu jména markeru auto-mark triggeru (včetně NUL).
 *
 * Stejná jako EVENTLOG_TRIGGER_NAME_MAX (= MARKLOG_NAME_MAX), aby uživatel
 * viděl jméno 1:1 tak, jak ho marklog zaregistruje.
 */
#define EVW_AUTOMARK_NAME_BUF_LEN EVENTLOG_TRIGGER_NAME_MAX

/**
 * @brief Editační stav auto-mark on match triggeru v okně Events.
 *
 * Patří jen UI vláknu. Filtr, kopii jména, ID markeru, gate a počítadla
 * vlastní eventlog_trigger.c (viz začátek sekce). Callback při shodě
 * zapíše marker (marklog_record -> synthetic USER_MARK v ringu + zápis
 * do markerlog, pokud běží recording).
 *
 * Use cases:
 *  - name "psg_writes" + expr "cat:psg" - každý PSG write je marker
 *    (= Strip canvas ukáže pozice PSG writes v rámci snímku).
 *  - name "bord_change" + expr "cat:gdg_colors sub:bord" - tracking
 *    BORDER writes (= debug raster effects).
 *  - name "isr_call" + expr "cat:cpu_int sym:isr_main" - specific
 *    ISR dispatch.
 *
 * @field enabled  Stav checkboxu "Auto-mark on match".
 * @field name     ImGui buffer jména markeru, max
 *                 @c EVW_AUTOMARK_NAME_BUF_LEN. Prázdné = trigger se
 *                 nezapne. Emu vlákno pracuje s vlastní kopií.
 * @field expr     ImGui buffer výrazu filtru, max @c EVW_FILTER_BUF_LEN.
 * @field dirty    Změna checkboxu, jména nebo výrazu - v tomto snímku
 *                 proběhne @ref evw_trigger_apply().
 * @field error    Kopie chybové zprávy posledního parse ("" = bez chyby).
 */
typedef struct st_EVW_AUTOMARK_TRIGGER {
    bool enabled;
    char name[EVW_AUTOMARK_NAME_BUF_LEN];
    char expr[EVW_FILTER_BUF_LEN];
    bool dirty;
    char error[EVW_TRIGGER_ERR_LEN];
} st_EVW_AUTOMARK_TRIGGER;

static st_EVW_AUTOMARK_TRIGGER s_automark_trigger = {};


/**
 * @brief Vykreslí stav spouštěče: kontrolka a text.
 *
 * Pořadí: "(empty)" pro prázdný výraz (u Auto-mark i prázdné jméno),
 * "[Syntax error]" s textem chyby, "[Armed]", když je spouštěč podle jádra
 * skutečně zapnutý, jinak "[OK]" (výraz platný, spouštěč vypnutý:
 * zaškrtávátko, časová podmínka ve výrazu nebo neprovedený příkaz).
 *
 * @param empty Výraz (nebo jméno) je prázdný.
 * @param err   Kopie chybové zprávy rozboru ("" = bez chyby).
 * @param armed Spouštěč je zapnutý (eventlog_trigger_get_status()).
 * @pre Uvnitř řádku formuláře.
 */
static void evw_trigger_render_status ( bool empty, const char *err, bool armed )
{
    en_UI_STATUS led = UI_STATUS_IDLE;
    ImU32 col = UI_COL_TEXT_SECONDARY;
    const char *text = _("[OK]");
    if ( empty ) {
        text = _("(empty)");
        col = UI_COL_TEXT_DISABLED;
    } else if ( err[0] != '\0' ) {
        led = UI_STATUS_ERROR;
        col = UI_COL_RED_TEXT;
        text = _("[Syntax error]");
    } else if ( armed ) {
        led = UI_STATUS_OK;
        col = UI_COL_GREEN_TEXT;
        text = _("[Armed]");
    }
    ImGui::AlignTextToFramePadding ( );
    ui_led ( led );
    ImGui::SameLine ( 0.0f, ui_px ( UI_ROW_GAP ) );
    ImGui::PushStyleColor ( ImGuiCol_Text, ui_col ( col ) );
    ImGui::TextUnformatted ( text );
    if ( !empty && err[0] != '\0' ) {
        ImGui::SameLine ( 0.0f, ui_px ( UI_ROW_GAP ) );
        ImGui::TextUnformatted ( err );
    }
    ImGui::PopStyleColor ( );
}


/**
 * @brief Je některý ze spouštěčů zapnutý? (značka u jména záložky Triggers)
 * @return true = Pause on match nebo Auto-mark on match je podle jádra zapnutý.
 */
static bool evw_any_trigger_armed ( void )
{
    st_EVENTLOG_TRIGGER_STATUS st;
    eventlog_trigger_get_status ( EVENTLOG_TRIGGER_PAUSE, &st );
    if ( st.armed ) return true;
    eventlog_trigger_get_status ( EVENTLOG_TRIGGER_AUTOMARK, &st );
    return st.armed;
}


/**
 * @brief Oddíl "Pause on match" záložky Triggers.
 *
 * Řádky: Enabled, Expression, Status, Last match (údaj, skok do tabulky
 * Log a Clear). Při shodě emu vlákno zaznamená polohu a pozastaví emulaci
 * (eventlog_trigger.c).
 *
 * Vedlejší efekty: změna zaškrtávátka nebo textu rozebere nový filtr
 * a pošle ho emu vláknu (evw_trigger_apply()); "Show in Log" vybere
 * událost poslední shody a přepne na záložku Log; "Clear" maže údaj
 * o shodě příkazem fronty dbgapi.
 *
 * @pre Uvnitř otevřeného formuláře.
 */
static void evw_render_pause_trigger ( void )
{
    ui_form_section ( _("Pause on match") );

    ui_form_row ( _("Enabled") );
    bool en = s_pause_trigger.enabled;
    if ( ui_checkbox ( _L("Pause the emulation when a recorded event matches##evw_pause_match_en"), &en ) ) {
        s_pause_trigger.enabled = en;
        s_pause_trigger.dirty = true;
    }
    ui_test_mark ( "evw.pause_enable" );

    ui_form_row ( _("Expression") );
    {
        UiMonoFontScope mono;
        if ( ImGui::InputTextWithHint ( "##evw_pause_match_expr",
                                         _("cat:gdg_colors sym:isr_*"),
                                         s_pause_trigger.expr,
                                         sizeof ( s_pause_trigger.expr ) ) ) {
            s_pause_trigger.dirty = true;
        }
    }
    ui_test_mark ( "evw.pause_expr" );

    if ( s_pause_trigger.dirty ) {
        s_pause_trigger.dirty = false;
        evw_trigger_apply ( EVENTLOG_TRIGGER_PAUSE, s_pause_trigger.enabled,
                            s_pause_trigger.expr, NULL,
                            s_pause_trigger.error, sizeof ( s_pause_trigger.error ) );
    }

    st_EVENTLOG_TRIGGER_STATUS st;
    eventlog_trigger_get_status ( EVENTLOG_TRIGGER_PAUSE, &st );

    ui_form_row ( _("Status") );
    evw_trigger_render_status ( s_pause_trigger.expr[0] == '\0', s_pause_trigger.error, st.armed );

    ui_form_row ( _("Last match") );
    ImGui::AlignTextToFramePadding ( );
    if ( st.has_match ) {
        UiMonoFontScope mono;
        ImGui::Text ( "frame=%u pxclk=%u", st.last_match_frame, st.last_match_pxclk );
    } else {
        ImGui::TextDisabled ( "%s", _("(none)") );
    }
    ImGui::BeginDisabled ( !st.has_match );
    ImGui::SameLine ( 0.0f, ui_px ( UI_GROUP_GAP ) );
    if ( ui_button ( _L("Show in Log##evw_pause_lastmatch"), UI_BUTTON_DEFAULT ) ) {
        /* index z okamžiku shody přetečení ringu zneplatní; událost se hledá podle klíče */
        const uint64_t seq = evw_find_seq_by_key ( st.last_match_frame, st.last_match_pxclk );
        if ( seq != EVW_SEQ_NONE ) {
            evw_show_in_log ( seq );
        } else {
            evw_set_status ( UI_STATUS_ERROR, _("The matched event is no longer in the ring.") );
        }
    }
    ui_tooltip ( _("Click to scroll Log tab to last matched event.") );
    ImGui::SameLine ( 0.0f, ui_px ( UI_ROW_GAP ) );
    if ( ui_button ( _L("Clear##evw_pause_clear"), UI_BUTTON_DEFAULT ) ) {
        (void) dbg_ui_eventlog_trigger_clear_matches ( (uint32_t) EVENTLOG_TRIGGER_PAUSE );
    }
    ImGui::EndDisabled ( );
}


/**
 * @brief Oddíl "Auto-mark on match" záložky Triggers.
 *
 * Řádky: Enabled, Name, Expression, Status, Marker (ID a počet zápisů,
 * Clear). Při shodě emu vlákno zapíše marker daného jména (událost
 * kategorie user_mark v ringu a zápis do záznamu markerů, pokud běží).
 *
 * Vedlejší efekty: změna zaškrtávátka, jména nebo výrazu rozebere nový
 * filtr a pošle ho spolu se jménem emu vláknu (evw_trigger_apply()); změna
 * jména zneplatní ID markeru. "Clear" vynuluje počítadla příkazem fronty
 * dbgapi (ID markeru zůstává).
 *
 * @pre Uvnitř otevřeného formuláře.
 */
static void evw_render_automark_trigger ( void )
{
    ui_form_section ( _("Auto-mark on match") );

    ui_form_row ( _("Enabled") );
    bool en = s_automark_trigger.enabled;
    if ( ui_checkbox ( _L("Write a marker when a recorded event matches##evw_automark_en"), &en ) ) {
        s_automark_trigger.enabled = en;
        s_automark_trigger.dirty = true;
    }

    ui_form_row ( _("Name") );
    if ( ImGui::InputTextWithHint ( "##evw_automark_name",
                                     _("psg_writes"),
                                     s_automark_trigger.name,
                                     sizeof ( s_automark_trigger.name ) ) ) {
        s_automark_trigger.dirty = true;
    }

    ui_form_row ( _("Expression") );
    {
        UiMonoFontScope mono;
        if ( ImGui::InputTextWithHint ( "##evw_automark_expr",
                                         _("cat:psg"),
                                         s_automark_trigger.expr,
                                         sizeof ( s_automark_trigger.expr ) ) ) {
            s_automark_trigger.dirty = true;
        }
    }

    if ( s_automark_trigger.dirty ) {
        s_automark_trigger.dirty = false;
        evw_trigger_apply ( EVENTLOG_TRIGGER_AUTOMARK, s_automark_trigger.enabled,
                            s_automark_trigger.expr, s_automark_trigger.name,
                            s_automark_trigger.error,
                            sizeof ( s_automark_trigger.error ) );
    }

    st_EVENTLOG_TRIGGER_STATUS st;
    eventlog_trigger_get_status ( EVENTLOG_TRIGGER_AUTOMARK, &st );

    ui_form_row ( _("Status") );
    evw_trigger_render_status ( s_automark_trigger.expr[0] == '\0'
                                || s_automark_trigger.name[0] == '\0',
                                s_automark_trigger.error, st.armed );

    ui_form_row ( _("Marker") );
    ImGui::AlignTextToFramePadding ( );
    if ( st.marker_id != MARKLOG_INVALID_ID ) {
        ImGui::Text ( _("Marker ID: %u  (%llu fires)"),
                      (unsigned) st.marker_id,
                      (unsigned long long) st.total_marks );
    } else if ( s_automark_trigger.enabled
                && s_automark_trigger.name[0] != '\0'
                && s_automark_trigger.expr[0] != '\0' ) {
        ImGui::TextDisabled ( "%s", _("(not yet fired)") );
    } else {
        ImGui::TextDisabled ( "%s", _("(none)") );
    }
    ImGui::BeginDisabled ( !st.has_match );
    ImGui::SameLine ( 0.0f, ui_px ( UI_GROUP_GAP ) );
    if ( ui_button ( _L("Clear##evw_automark_clear"), UI_BUTTON_DEFAULT ) ) {
        (void) dbg_ui_eventlog_trigger_clear_matches ( (uint32_t) EVENTLOG_TRIGGER_AUTOMARK );
    }
    ImGui::EndDisabled ( );
}


/**
 * @brief Tělo záložky Triggers: formulář se dvěma oddíly.
 */
static void evw_render_triggers_tab ( void )
{
    const char *labels[] = { _("Enabled"), _("Expression"), _("Status"), _("Last match"), _("Name"), _("Marker") };
    if ( !ui_form_begin ( "evw_triggers", labels, (int) ( sizeof ( labels ) / sizeof ( labels[0] ) ) ) ) return;
    evw_render_pause_trigger ( );
    evw_render_automark_trigger ( );
    ui_form_end ( );
}

/* ===========================================================================
 *  Quick filter presets
 * =========================================================================== */

/**
 * @brief Quick filter preset.
 *
 * Toolbar tlačítko @c label při kliku přepíše @c s_state.filter_text
 * na @c expr a invaliduje filter cache.
 */
typedef struct st_EVW_QUICK_PRESET {
    const char *label;
    const char *expr;
} st_EVW_QUICK_PRESET;

/**
 * @brief Předdefinované quick filter buttony toolbaru.
 *
 * "Hide noise" filtr v Commit 7 vypíná jen @c gdg_video kategorii
 * (= časté HBLN/VS/HS edge eventy). Dokumentační poznámka: další noisy
 * subtypes (např. časté CTC reload writes) přidá Commit 20 jakmile budou
 * subtypes pojmenované.
 */
static const st_EVW_QUICK_PRESET k_quick_presets[] = {
    /* HW Events groups - zobrazení per-typ HW aktivity. */
    { N_("Only IRQ"),       "cat:cpu_int,cpu_pin_edge,irq_ack_im2" },
    { N_("Only banking"),   "cat:gdg_banking,memext" },
    { N_("Only video"),     "cat:gdg_mode,gdg_hwscroll,gdg_colors,gdg_video,gdg_wfrf" },
    { N_("Only PSG"),       "cat:psg" },
    { N_("Only FDC"),       "cat:fdc" },
    { N_("Only memory"),    "cat:mmio_r,mmio_w" },
    { N_("Only SYS"),       "cat:sys" },
    /* Code scope - filtruje podle PC range nebo debugger markerů. */
    { N_("Only marks/BPs"), "cat:user_mark,bp_fire" },
    { N_("ISR scope (PC 0038-00FF)"), "pc:38-FF" },
    /* Hide / reset. */
    { N_("Hide noise"),     "!cat:gdg_video" },
    { N_("Clear filter"),   "" },
};


/**
 * @brief Aplikuje quick preset = zkopíruje @c expr do filter bufferu
 *        a invaliduje parsed handle.
 */
static void evw_apply_quick_preset ( const char *expr )
{
    if ( !expr ) return;
    g_strlcpy ( s_state.filter_text, expr, sizeof ( s_state.filter_text ) );
    s_state.filter_dirty = true;
}

/* ===========================================================================
 *  Saved filter presets (Vlna 2 Commit 15)
 * =========================================================================== */

/**
 * @brief Maximální délka jména saved presetu (= INI klíč buffer).
 */
#define EVW_SAVED_PRESET_NAME_LEN     64u

/**
 * @brief Max počet uložených presetů per session (= max 32 cfg slotů).
 *
 * Limit prevention memory bloat. UI tlačítko "Save current as..." je
 * disabled pokud již @c s_saved_presets dosáhly tohoto limitu.
 */
#define EVW_SAVED_PRESET_MAX_COUNT    32u

/**
 * @brief User-defined saved filter preset.
 *
 * Drží name + filter expression string. Vektor @c s_saved_presets je
 * SSOT v runtime. Cfg persistence funguje přes fixní 32 slotů
 * @c preset_NN_name + @c preset_NN_expr v sekci @c [EVENT_LOG_FILTERS],
 * serializace probíhá při mutaci (Save / Delete) a před cfg save.
 *
 * @field name  User-friendly jméno (max 63 chars + NUL). Prázdné = slot
 *              nepoužitý (filter pro cfg propagation).
 * @field expr  Filter expression buffer (stejná velikost jako
 *              @c filter_text - lze ho do/z něj kopírovat 1:1).
 */
typedef struct st_EVW_SAVED_PRESET {
    char name[EVW_SAVED_PRESET_NAME_LEN];
    char expr[EVW_FILTER_BUF_LEN];
} st_EVW_SAVED_PRESET;

/** @brief Runtime SSOT vektor saved presetů (= user library). */
static std::vector<st_EVW_SAVED_PRESET> s_saved_presets;

/**
 * @brief Cfg-vlastněné string buffery pro perzistované sloty.
 *
 * Velikost @ref EVW_SAVED_PRESET_MAX_COUNT * 2 = 64 pointerů (name +
 * expr per slot). Lifecycle stejný jako @c s_state.cfg_filter_text -
 * cfgmodule vlastní paměť, my jen čteme po propagate a píšeme přes
 * @c cfgelement_set_value_text() před save.
 */
static char *s_cfg_saved_preset_name[EVW_SAVED_PRESET_MAX_COUNT] = { 0 };
static char *s_cfg_saved_preset_expr[EVW_SAVED_PRESET_MAX_COUNT] = { 0 };

/**
 * @brief Index aktuálně načteného presetu v combo preview (= -1 žádný).
 *
 * Mutuje se při kliku na položku v combo + při Save (= nový vybraný) +
 * při Delete (= reset na -1). Klik na Quick filter combo nebo manuální
 * edit filter textboxu hodnotu NEresetuje (= preview může lhát po
 * manuální editaci, což je akceptovatelné - user vidí name jako "co
 * naposledy načetl").
 */
static int s_saved_preset_active = -1;

/**
 * @brief Jednorázové flagy pro popupy "Save as" / "Delete" / "Replace".
 */
static bool s_saved_open_save_popup    = false;
static bool s_saved_open_delete_popup  = false;
static bool s_saved_open_replace_popup = false;

/**
 * @brief Buffer pro InputText "Preset name" v Save popupu.
 */
static char s_saved_name_buf[EVW_SAVED_PRESET_NAME_LEN] = { 0 };

/**
 * @brief Index slotu k nahrazení (Save popup zjistí, že name již
 *        existuje, otevře Replace confirm popup a uloží sem idx).
 */
static int s_saved_replace_idx = -1;

/**
 * @brief Najde index presetu podle jména (= case-sensitive equal).
 *
 * @param name Hledané jméno (nesmí být @c NULL).
 * @return Index v @c s_saved_presets nebo @c -1 pokud nenalezeno.
 */
static int evw_saved_preset_find ( const char *name )
{
    if ( !name ) return -1;
    for ( size_t i = 0; i < s_saved_presets.size ( ); i++ ) {
        if ( strcmp ( s_saved_presets[i].name, name ) == 0 ) {
            return (int) i;
        }
    }
    return -1;
}


/**
 * @brief Přidá nový preset nebo nahradí existující se shodným jménem.
 *
 * Validation:
 *   - Empty / NULL @c name = no-op (caller má validovat).
 *   - Name > 63 chars = truncate.
 *   - Existing name = nahradí @c expr (= editace presetu).
 *   - Capacity full (@ref EVW_SAVED_PRESET_MAX_COUNT) = no-op pokud
 *     name neexistuje.
 *
 * Side effects:
 *   - Mutace @c s_saved_presets.
 *   - Po mutaci volá @c event_viewer_window_sync_filters_to_cfg() aby
 *     cfg buffer odpovídal stavu (= další save se uloží správně).
 *
 * @param name Jméno (max 63 chars, bude truncated).
 * @param expr Filter expression (může být prázdný = match all).
 * @return Index přidaného / nahrazeného presetu nebo @c -1 při chybě.
 */
static int evw_saved_preset_add ( const char *name, const char *expr )
{
    if ( !name || !name[0] ) return -1;
    if ( !expr ) expr = "";

    int existing = evw_saved_preset_find ( name );
    if ( existing >= 0 ) {
        g_strlcpy ( s_saved_presets[existing].expr, expr,
                    sizeof ( s_saved_presets[existing].expr ) );
        event_viewer_window_sync_filters_to_cfg ( );
        return existing;
    }

    if ( s_saved_presets.size ( ) >= EVW_SAVED_PRESET_MAX_COUNT ) {
        return -1;
    }

    st_EVW_SAVED_PRESET p;
    memset ( &p, 0, sizeof ( p ) );
    g_strlcpy ( p.name, name, sizeof ( p.name ) );
    g_strlcpy ( p.expr, expr, sizeof ( p.expr ) );
    s_saved_presets.push_back ( p );
    event_viewer_window_sync_filters_to_cfg ( );
    return (int) ( s_saved_presets.size ( ) - 1 );
}


/**
 * @brief Odstraní preset na daném indexu.
 *
 * Side effects:
 *   - Mutace @c s_saved_presets (erase).
 *   - Pokud @c s_saved_preset_active ukazoval na tento nebo vyšší
 *     index, posune se zpět (= reset na @c -1 pokud byl active mazaný).
 *   - Sync cfg.
 *
 * @param idx Index (out of range = no-op).
 */
static void evw_saved_preset_remove ( int idx )
{
    if ( idx < 0 || (size_t) idx >= s_saved_presets.size ( ) ) return;
    s_saved_presets.erase ( s_saved_presets.begin ( ) + idx );

    if ( s_saved_preset_active == idx ) {
        s_saved_preset_active = -1;
    } else if ( s_saved_preset_active > idx ) {
        s_saved_preset_active--;
    }
    event_viewer_window_sync_filters_to_cfg ( );
}


/* ===========================================================================
 *  Nabídka Presets
 * =========================================================================== */

/**
 * @brief Obsah nabídky Presets: rychlé filtry, uložené filtry, uložení a smazání.
 *
 * Položka rychlého nebo uloženého filtru přepíše text filtru (uložený se
 * navíc označí jako zvolený); bublina položky ukazuje její výraz.
 * "Save Current As..." otevře modál Save preset (zakázané při 32 uložených
 * filtrech), "Delete Selected..." dotaz na smazání zvoleného filtru.
 *
 * @pre Uvnitř otevřeného popupu.
 */
static void evw_render_presets_menu ( void )
{
    ImGui::TextDisabled ( "%s", _("Quick filters") );
    const int n = (int) ( sizeof ( k_quick_presets ) / sizeof ( k_quick_presets[0] ) );
    for ( int i = 0; i < n; i++ ) {
        /* popisek se překládá samostatně a ID se k němu připojí až potom */
        char id[160];
        snprintf ( id, sizeof ( id ), "%s##evw_qf_item_%d", _( k_quick_presets[i].label ), i );
        if ( ImGui::MenuItem ( id ) ) {
            evw_apply_quick_preset ( k_quick_presets[i].expr );
        }
        if ( i == 0 ) ui_test_mark ( "evw.preset_q0" );
        const char *e = k_quick_presets[i].expr;
        ui_tooltip ( ( e && *e ) ? e : _("(empty - clears filter)") );
    }

    ImGui::Separator ( );
    ImGui::TextDisabled ( "%s", _("Saved filters") );
    const int saved = (int) s_saved_presets.size ( );
    if ( saved == 0 ) {
        ImGui::TextDisabled ( "%s", _("(none - use Save Current As...)") );
    }
    for ( int i = 0; i < saved; i++ ) {
        /* 128 = jméno nejvýš EVW_SAVED_PRESET_NAME_LEN (64) + "##evw_saved_item_" (17) + číslo (10) + rezerva */
        char id[128];
        snprintf ( id, sizeof ( id ), "%s##evw_saved_item_%d", s_saved_presets[(size_t) i].name, i );
        if ( ImGui::MenuItem ( id, NULL, i == s_saved_preset_active ) ) {
            g_strlcpy ( s_state.filter_text, s_saved_presets[(size_t) i].expr, sizeof ( s_state.filter_text ) );
            s_state.filter_dirty = true;
            s_saved_preset_active = i;
        }
        const char *e = s_saved_presets[(size_t) i].expr;
        ui_tooltip ( ( e && *e ) ? e : _("(empty - matches all events)") );
    }

    ImGui::Separator ( );
    const bool full = ( s_saved_presets.size ( ) >= EVW_SAVED_PRESET_MAX_COUNT );
    if ( ImGui::MenuItem ( _L("Save Current As...##evw_saved_save_btn"), NULL, false, !full ) ) {
        s_saved_name_buf[0] = '\0';
        s_saved_open_save_popup = true;
    }
    if ( ImGui::IsItemHovered ( ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled ) ) {
        evw_tooltip_text ( full ? _("Maximum 32 presets - delete one to make space.")
                                : _("Save current filter expression as a named preset.") );
    }
    if ( ImGui::MenuItem ( _L("Delete Selected...##evw_saved_del_btn"), NULL, false, s_saved_preset_active >= 0 ) ) {
        s_saved_open_delete_popup = true;
    }
    ui_tooltip ( _("Delete the currently selected preset.") );
}


/* ===========================================================================
 *  Režim záznamu a příkazy jádru
 * =========================================================================== */

/**
 * @brief Kombo režimu záznamu (Off, While window is open, Always).
 *
 * Totéž kombo je v liště okna i na záložce Recording. Změnu vykoná emu
 * vlákno přes dbg_ui_eventlog_set_mode() (zápis g_eventlog_config.mode
 * a eventlog_recompute_active()); při neprovedení příkazu zůstane režim
 * beze změny a kombo dál ukazuje původní hodnotu.
 *
 * @param id Řetězec pro ID komba (v liště a na záložce různý).
 * @pre Uvnitř okna; šířku určuje ImGui::SetNextItemWidth() nebo formulář.
 */
static void evw_render_mode_combo ( const char *id )
{
    const char *items[3] = { _("Off"), _("While window is open"), _("Always") };
    int current = (int) g_eventlog_config.mode;
    if ( current < 0 || current > 2 ) current = 0;
    if ( ui_combo ( id, &current, items, 3 ) ) {
        if ( !dbg_ui_eventlog_set_mode ( (uint32_t) current, NULL ) ) {
            evw_set_status ( UI_STATUS_ERROR, _("The emulator did not respond in time; the recording mode is unchanged.") );
        }
    }
}


/**
 * @brief Šířka komba režimu záznamu podle nejdelší položky.
 * @return Šířka v pixelech.
 * @pre Uvnitř snímku ImGui.
 */
static float evw_mode_combo_width ( void )
{
    const char *items[3] = { _("Off"), _("While window is open"), _("Always") };
    return ui_combo_fit_width ( items, 3 );
}


/**
 * @brief Vyprázdní ring událostí (příkaz DBGAPI_CMD_EVENTLOG_CLEAR, vykoná emu vlákno).
 *
 * Vedlejší efekty: synchronní příkaz fronty dbgapi (čeká nejvýš
 * EVW_CMD_TIMEOUT_MS na vyzvednutí); výsledek jde do stavového řádku. Při
 * úspěchu smaže i záložky událostí (evw_bookmark_clear_all()): patřily
 * událostem, které v ringu už nejsou, a počet u hvězdy v liště by jinak
 * dál ukazoval jejich počet. Když jádro nestihne odpovědět, ring ani
 * záložky se nemění.
 */
static void evw_ring_clear ( void )
{
    if ( dbgapi_ui_submit_cmd_sync ( &g_dbgapi_cmdrq_queue, DBGAPI_CMD_EVENTLOG_CLEAR,
                                     NULL, NULL, EVW_CMD_TIMEOUT_MS ) ) {
        evw_bookmark_clear_all ( );
        evw_set_status ( UI_STATUS_OK, _("The event ring was cleared.") );
    } else {
        evw_set_status ( UI_STATUS_ERROR, _("The emulator did not respond in time; the event ring was not cleared.") );
    }
}


/**
 * @brief Změní kapacitu ringu na s_state.pending_capacity (příkaz DBGAPI_CMD_EVENTLOG_SET_CAPACITY).
 *
 * Změnu vykoná emu vlákno (uvolnění a nová alokace ringu, do kterého
 * samo zapisuje); zahodí zaznamenané události.
 *
 * Vedlejší efekty: synchronní příkaz fronty dbgapi; při úspěchu se
 * g_eventlog_config.capacity a rozepsaná hodnota srovnají se skutečnou
 * kapacitou a smažou se záložky událostí (zahozené události už v ringu
 * nejsou, viz evw_ring_clear()).
 */
static void evw_ring_set_capacity ( void )
{
    st_DBGAPI_EVENTLOG_CAPACITY_PARAM cp;
    cp.capacity = (uint32_t) s_state.pending_capacity;
    cp.capacity_after = 0;
    if ( dbgapi_ui_submit_cmd_sync ( &g_dbgapi_cmdrq_queue, DBGAPI_CMD_EVENTLOG_SET_CAPACITY,
                                     &cp, NULL, EVW_CMD_TIMEOUT_MS ) ) {
        evw_bookmark_clear_all ( );
        g_eventlog_config.capacity = cp.capacity_after;
        s_state.pending_capacity = (int) cp.capacity_after;
        char msg[160];
        snprintf ( msg, sizeof ( msg ), _("The ring capacity is %u events."), (unsigned) cp.capacity_after );
        evw_set_status ( UI_STATUS_OK, msg );
    } else {
        evw_set_status ( UI_STATUS_ERROR, _("The emulator did not respond in time; the capacity is unchanged.") );
    }
}


/**
 * @brief Pošle jádru novou masku zaznamenávaných kategorií.
 *
 * Masku zapíše emu vlákno (dbg_ui_eventlog_set_mask(): g_eventlog_active_mask
 * i g_eventlog_config.categories_mask). Okno ji počítá z masky přečtené
 * v tomto snímku a posílá celou; změnu masky přes MCP mezi čtením
 * a provedením příkazu proto přepíše (okno nejvýš jeden snímek).
 *
 * @param mask Nová maska (bit = hodnota en_EVENTLOG_CATEGORY).
 */
static void evw_set_category_mask ( uint64_t mask )
{
    if ( !dbg_ui_eventlog_set_mask ( mask ) ) {
        evw_set_status ( UI_STATUS_ERROR, _("The emulator did not respond in time; the recorded categories are unchanged.") );
    }
}


/** @brief Maska se všemi známými kategoriemi (bity 0 až EVENTLOG_CAT_COUNT - 1). */
#define EVW_ALL_CATEGORIES ( ( UINT64_C(1) << EVENTLOG_CAT_COUNT ) - 1u )


/* ===========================================================================
 *  Modály
 * =========================================================================== */

/** @brief Cesta v modálu Export events (ručně psaná cesta se bere vůči pracovnímu adresáři). */
static char s_export_path[ 512 ] = "eventlog_dump.evlog";

/** @brief Cesta v modálu Import events. */
static char s_import_path[ 512 ] = "eventlog_dump.evlog";

/** @brief Počet záznamů v hlavičce souboru zvoleného k importu (pro dotaz Confirm import). */
static size_t s_pending_import_record_count = 0;

/** @brief Chybová hláška v patičce modálu Import events ("" = žádná). */
static char s_import_error[ 160 ] = "";

/** @brief Klíč souborového dialogu exportu (ImGuiFileDialog). */
#define EVW_FD_EXPORT "EvwExportDialog"
/** @brief Klíč souborového dialogu importu (ImGuiFileDialog). */
#define EVW_FD_IMPORT "EvwImportDialog"


/**
 * @brief Otevře vlastní modál okna (obal ImGui::BeginPopupModal()).
 *
 * Modál se otevírá uprostřed okna systému, ve kterém okno Events leží,
 * s okrajem obsahu UI_WINDOW_PAD a rozestupy ui_layout_push().
 *
 * @param id      Stabilní ID modálu bez "###".
 * @param title   Přeložený titulek.
 * @param request Žádost o otevření; po otevření se vynuluje. Nesmí být NULL.
 * @return true = modál je otevřený a volající MUSÍ zavolat evw_modal_end();
 *         false = zavřený, evw_modal_end() se volat nesmí.
 * @pre Uvnitř okna Events na úrovni okna (ne v liště ani v těle záložky),
 *      každý snímek na stejné úrovni zásobníku ID.
 */
static bool evw_modal_begin ( const char *id, const char *title, bool *request )
{
    char name[192];
    snprintf ( name, sizeof ( name ), "%s###%s", title, id );
    if ( *request ) {
        ImGui::OpenPopup ( name );
        *request = false;
    }
    const ImVec2 center = ImGui::GetWindowViewport ( )->GetCenter ( );
    ImGui::SetNextWindowPos ( center, ImGuiCond_Appearing, ImVec2 ( 0.5f, 0.5f ) );
    ImGui::PushStyleVar ( ImGuiStyleVar_WindowPadding, ImVec2 ( ui_px ( UI_WINDOW_PAD ), ui_px ( UI_WINDOW_PAD ) ) );
    if ( !ImGui::BeginPopupModal ( name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings ) ) {
        ImGui::PopStyleVar ( );
        return false;
    }
    ui_layout_push ( );
    return true;
}


/**
 * @brief Uzavře modál otevřený evw_modal_begin().
 * @param close true = modál se má zavřít.
 */
static void evw_modal_end ( bool close )
{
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
 * @brief Žádá uživatel zavření modálu klávesou Esc?
 * @return true = Esc byl právě stisknut, žádný prvek není rozepsaný a souborový dialog není otevřený.
 */
static bool evw_modal_escape ( void )
{
    return ImGui::IsKeyPressed ( ImGuiKey_Escape, false ) && !ImGui::IsAnyItemActive ( )
           && !ImGuiFileDialog::Instance ( )->IsOpened ( );
}


/**
 * @brief Otevře souborový dialog pro cestu exportu nebo importu.
 * @param key  Klíč dialogu (EVW_FD_EXPORT nebo EVW_FD_IMPORT).
 * @param save true = dialog ukládání (s dotazem na přepsání existujícího souboru).
 */
static void evw_open_file_dialog ( const char *key, bool save )
{
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles;
    if ( save ) config.flags |= ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config ( BASEUI_FCHOOSER_CAT_DBG_EXPORT, config );
    ImGuiFileDialog::Instance ( )->OpenDialog ( key, save ? _("Export Events To...") : _("Import Events From..."),
                                               ".evlog,.*", config );
}


/**
 * @brief Vykreslí souborový dialog otevřený z modálu a zvolenou cestu zapíše do pole cesty.
 *
 * Volá se uvnitř modálu, ze kterého byl dialog otevřen (dialog je jeho
 * vnořený modál).
 *
 * @param key      Klíč dialogu.
 * @param path     Buffer cesty, do kterého se zvolený soubor zapíše.
 * @param path_len Velikost bufferu.
 */
static void evw_file_dialog_display ( const char *key, char *path, size_t path_len )
{
    ImGuiFileDialog *fd = ImGuiFileDialog::Instance ( );
    if ( !ui_file_dialog_display ( key ) ) return;
    if ( fd->IsOk ( ) ) {
        g_strlcpy ( path, fd->GetFilePathName ( ).c_str ( ), path_len );
    }
    fd->Close ( );
}


/**
 * @brief Počet záznamů v hlavičce souboru exportu (pro dotaz před importem).
 *
 * Otevře soubor a přečte hlavičku; plný import provede až
 * dbg_ui_eventlog_import_file() (emu vlákno) po potvrzení.
 *
 * @param path Cesta souboru (UTF-8, otevře se g_fopen()).
 * @return Počet záznamů; 0 při jakékoli chybě (soubor nejde otevřít, jiný
 *         formát, jiná verze nebo velikost záznamu) i u prázdného exportu.
 */
static size_t evw_peek_import_record_count ( const char *path )
{
    if ( path == NULL || path[0] == '\0' ) return 0;
    FILE *fp = g_fopen ( path, "rb" );
    if ( fp == NULL ) return 0;
    st_EVENTLOG_EXPORT_HEADER hdr;
    size_t rc = fread ( &hdr, sizeof ( hdr ), 1, fp );
    fclose ( fp );
    if ( rc != 1 ) return 0;
    if ( memcmp ( hdr.magic, EVENTLOG_EXPORT_MAGIC, EVENTLOG_EXPORT_MAGIC_LEN ) != 0 ) return 0;
    if ( hdr.version != EVENTLOG_EXPORT_VERSION ) return 0;
    if ( hdr.record_size != (uint32_t) sizeof ( st_EVENTLOG_EVENT ) ) return 0;
    return (size_t) hdr.record_count;
}


/**
 * @brief Modál "Export events": cesta (pole a Browse...), počet událostí, Cancel a Save.
 *
 * Save zapíše ring do souboru voláním eventlog_export_to_file() přímo
 * z UI vlákna (čtení ringu bez zámku, souběžně se zápisy emu vlákna)
 * a výsledek ohlásí ve stavovém řádku. Existující soubor se přepíše;
 * dotaz na přepsání klade jen souborový dialog.
 */
static void evw_modal_export ( void )
{
    if ( !evw_modal_begin ( "evw_export_popup", _("Export events"), &s_state.open_export ) ) return;
    bool close = false;

    ImGui::TextUnformatted ( _("Export the in-memory event ring to a binary file.") );
    ui_labeled_begin ( _("File path"), EVW_MODAL_PATH_W );
    bool browse = false;
    ui_path_field ( "##evw_export_path", s_export_path, sizeof ( s_export_path ), NULL, &browse );
    ui_labeled_end ( );
    if ( browse ) evw_open_file_dialog ( EVW_FD_EXPORT, true );
    evw_file_dialog_display ( EVW_FD_EXPORT, s_export_path, sizeof ( s_export_path ) );

    ImGui::Text ( "%s %zu", _("Events to write:"), eventlog_get_count ( ) );

    const char *cancel_lbl = _L("Cancel##evw_export_cancel");
    const char *save_lbl = _L("Save##evw_export_save");
    const char *buttons[2] = { cancel_lbl, save_lbl };
    ui_dialog_footer_begin ( NULL, buttons, 2 );
    if ( ui_dialog_footer_button ( cancel_lbl, UI_BUTTON_DEFAULT ) ) close = true;
    ImGui::BeginDisabled ( s_export_path[0] == '\0' );
    const bool save = ui_dialog_footer_button ( save_lbl, UI_BUTTON_PRIMARY );
    ImGui::EndDisabled ( );
    ui_dialog_footer_end ( );

    if ( save ) {
        const size_t count = eventlog_get_count ( );
        const int rc = eventlog_export_to_file ( s_export_path );
        char msg[ EVW_STATUS_LEN ];
        if ( rc == 0 ) {
            snprintf ( msg, sizeof ( msg ), _("Exported %zu events to %s"), count, s_export_path );
            evw_set_status ( UI_STATUS_OK, msg );
        } else {
            snprintf ( msg, sizeof ( msg ), _("Export FAILED: %s"), s_export_path );
            evw_set_status ( UI_STATUS_ERROR, msg );
        }
        close = true;
    }
    if ( evw_modal_escape ( ) ) close = true;
    evw_modal_end ( close );
}


/**
 * @brief Modál "Import events": cesta (pole a Browse...), Cancel a Load.
 *
 * Load přečte hlavičku souboru: neplatný soubor ohlásí v patičce modálu
 * (modál zůstane otevřený, aby šla cesta opravit), platný modál zavře
 * a otevře dotaz Confirm import.
 */
static void evw_modal_import ( void )
{
    const bool opening = s_state.open_import;
    if ( !evw_modal_begin ( "evw_import_popup", _("Import events"), &s_state.open_import ) ) return;
    if ( opening ) s_import_error[0] = '\0';
    bool close = false;

    ImGui::TextUnformatted ( _("Replace the in-memory event ring with a previously exported file.") );
    ui_labeled_begin ( _("File path"), EVW_MODAL_PATH_W );
    bool browse = false;
    if ( ui_path_field ( "##evw_import_path", s_import_path, sizeof ( s_import_path ), NULL, &browse ) ) {
        s_import_error[0] = '\0';
    }
    ui_labeled_end ( );
    if ( browse ) {
        s_import_error[0] = '\0';
        evw_open_file_dialog ( EVW_FD_IMPORT, false );
    }
    evw_file_dialog_display ( EVW_FD_IMPORT, s_import_path, sizeof ( s_import_path ) );

    const char *cancel_lbl = _L("Cancel##evw_import_cancel");
    const char *load_lbl = _L("Load##evw_import_load");
    const char *buttons[2] = { cancel_lbl, load_lbl };
    ui_dialog_footer_begin_error ( s_import_error, buttons, 2 );
    if ( ui_dialog_footer_button ( cancel_lbl, UI_BUTTON_DEFAULT ) ) close = true;
    ImGui::BeginDisabled ( s_import_path[0] == '\0' );
    const bool load = ui_dialog_footer_button ( load_lbl, UI_BUTTON_PRIMARY );
    ImGui::EndDisabled ( );
    ui_dialog_footer_end ( );

    if ( load ) {
        s_pending_import_record_count = evw_peek_import_record_count ( s_import_path );
        if ( s_pending_import_record_count == 0 ) {
            snprintf ( s_import_error, sizeof ( s_import_error ), "%s", _("Import FAILED: invalid file or header") );
        } else {
            s_state.confirm_import = true;
            close = true;
        }
    }
    if ( evw_modal_escape ( ) ) close = true;
    evw_modal_end ( close );
}


/**
 * @brief Modál "Save preset": jméno uloženého filtru, Cancel a Save.
 *
 * Prázdné jméno Save zakáže; prázdný výraz jen varuje. Existující jméno
 * modál zavře a otevře dotaz Replace preset. Enter v poli jména ukládá.
 */
static void evw_modal_save_preset ( void )
{
    const bool opening = s_saved_open_save_popup;
    if ( !evw_modal_begin ( "evw_saved_save_popup", _("Save preset"), &s_saved_open_save_popup ) ) return;
    bool close = false;
    bool submit = false;

    ui_labeled_begin ( _("Preset name:"), EVW_MODAL_NAME_W );
    /* fokus do pole jen při otevření: při každém snímku by tlačítka nedostala klik */
    if ( opening ) ImGui::SetKeyboardFocusHere ( );
    if ( ImGui::InputText ( "##evw_saved_save_input", s_saved_name_buf, sizeof ( s_saved_name_buf ),
                            ImGuiInputTextFlags_EnterReturnsTrue ) ) {
        submit = true;
    }
    ui_labeled_end ( );

    const bool name_empty = ( s_saved_name_buf[0] == '\0' );
    const bool expr_empty = ( s_state.filter_text[0] == '\0' );
    if ( expr_empty ) {
        ImGui::PushStyleColor ( ImGuiCol_Text, ui_col ( UI_COL_AMBER ) );
        ImGui::TextUnformatted ( _("Warning: saving an empty filter (matches all events).") );
        ImGui::PopStyleColor ( );
    }
    ImGui::PushTextWrapPos ( ImGui::GetCursorPosX ( ) + ui_px ( EVW_MODAL_NAME_W ) );
    ImGui::Text ( "%s %s", _("Expression:"), expr_empty ? _("(empty)") : s_state.filter_text );
    ImGui::PopTextWrapPos ( );

    const char *cancel_lbl = _L("Cancel##evw_saved_save_cancel");
    const char *save_lbl = _L("Save##evw_saved_save_ok");
    const char *buttons[2] = { cancel_lbl, save_lbl };
    ui_dialog_footer_begin_error ( name_empty ? _("Name cannot be empty.") : NULL, buttons, 2 );
    if ( ui_dialog_footer_button ( cancel_lbl, UI_BUTTON_DEFAULT ) ) close = true;
    ImGui::BeginDisabled ( name_empty );
    if ( ui_dialog_footer_button ( save_lbl, UI_BUTTON_PRIMARY ) ) submit = true;
    ImGui::EndDisabled ( );
    ui_dialog_footer_end ( );

    if ( submit && !name_empty ) {
        const int existing = evw_saved_preset_find ( s_saved_name_buf );
        if ( existing >= 0 ) {
            /* jméno už existuje: zeptat se na nahrazení */
            s_saved_replace_idx = existing;
            s_saved_open_replace_popup = true;
        } else {
            const int new_idx = evw_saved_preset_add ( s_saved_name_buf, s_state.filter_text );
            if ( new_idx >= 0 ) s_saved_preset_active = new_idx;
        }
        close = true;
    }
    if ( evw_modal_escape ( ) ) close = true;
    evw_modal_end ( close );
}


/**
 * @brief Vykreslí všechny modály okna: Export, Import, Save preset a potvrzovací dotazy.
 *
 * Dotazy (ui_confirm_modal()): Confirm import, Replace preset, Delete
 * preset, smazání záložek událostí, vyprázdnění ringu a změna kapacity.
 * Esc a Cancel ruší, červené tlačítko Enter nestiskne. Dotazy na vyprázdnění ringu a změnu
 * kapacity řeknou, že zmizí i záložky událostí, když nějaké jsou.
 *
 * Dotazy se kreslí PŘED modály Import a Save preset, které je otevírají:
 * dotaz se tak otevře až v příštím snímku. V témže snímku by ho potvrdil
 * tentýž stisk klávesy Enter, kterým uživatel potvrdil modál.
 *
 * @pre Uvnitř okna Events na úrovni okna, každý snímek.
 */
static void evw_render_modals ( void )
{
    char text[ 768 ];

    /* Confirm import */
    snprintf ( text, sizeof ( text ), "%s\n%s %zu\n%s %zu",
               _("Replace the current ring with the file contents?"),
               _("Current ring:"), eventlog_get_count ( ),
               _("File records:"), s_pending_import_record_count );
    if ( ui_confirm_modal ( "evw_import_confirm", &s_state.confirm_import, _("Confirm import"), text,
                            _L("Replace##evw_import_replace"), true ) == 1 ) {
        /* Import (případná nová alokace ringu a čtení do něj) vykoná emu vlákno, které do ringu samo zapisuje. */
        uint32_t count_after = 0;
        const bool ok = dbg_ui_eventlog_import_file ( s_import_path, NULL, &count_after );
        char msg[ EVW_STATUS_LEN ];
        if ( ok ) {
            snprintf ( msg, sizeof ( msg ), _("Imported %u events from %s"), (unsigned) count_after, s_import_path );
            evw_set_status ( UI_STATUS_OK, msg );
        } else {
            snprintf ( msg, sizeof ( msg ), _("Import FAILED: %s"), s_import_path );
            evw_set_status ( UI_STATUS_ERROR, msg );
        }
    }

    /* Replace preset */
    {
        const char *existing_name =
            ( s_saved_replace_idx >= 0 && (size_t) s_saved_replace_idx < s_saved_presets.size ( ) )
            ? s_saved_presets[(size_t) s_saved_replace_idx].name : "?";
        snprintf ( text, sizeof ( text ), _("Preset '%s' already exists. Replace?"), existing_name );
        const int r = ui_confirm_modal ( "evw_saved_replace_popup", &s_saved_open_replace_popup, _("Replace preset"), text,
                                         _L("Replace##evw_saved_repl_ok"), true );
        if ( r == 1 ) {
            const int new_idx = evw_saved_preset_add ( s_saved_name_buf, s_state.filter_text );
            if ( new_idx >= 0 ) s_saved_preset_active = new_idx;
        }
        if ( r != -1 ) s_saved_replace_idx = -1;
    }

    /* Delete preset */
    {
        const char *active_name =
            ( s_saved_preset_active >= 0 && (size_t) s_saved_preset_active < s_saved_presets.size ( ) )
            ? s_saved_presets[(size_t) s_saved_preset_active].name : "?";
        snprintf ( text, sizeof ( text ), _("Delete preset '%s'?"), active_name );
        if ( ui_confirm_modal ( "evw_saved_delete_popup", &s_saved_open_delete_popup, _("Delete preset"), text,
                                _L("Delete##evw_saved_del_ok"), true ) == 1 ) {
            evw_saved_preset_remove ( s_saved_preset_active );
        }
    }

    /* záložky událostí */
    snprintf ( text, sizeof ( text ), _("Remove %zu bookmarks?"), evw_bookmark_count ( ) );
    if ( ui_confirm_modal ( "evw_bm_clear_confirm", &s_state.confirm_clear_bookmarks, _("Clear All Bookmarks?"), text,
                            _L("Clear All##evw_bm_clear_yes"), true ) == 1 ) {
        evw_bookmark_clear_all ( );
    }

    /* vyprázdnění ringu */
    snprintf ( text, sizeof ( text ), _("Remove all %zu recorded events?"), eventlog_get_count ( ) );
    if ( evw_bookmark_count ( ) > 0 ) {
        const size_t used = strlen ( text );
        snprintf ( text + used, sizeof ( text ) - used, "\n%s", _("Their bookmarks are removed too.") );
    }
    if ( ui_confirm_modal ( "evw_clear_confirm", &s_state.confirm_clear_ring, _("Clear the Event Ring?"), text,
                            _L("Clear##evw_clear_yes"), true ) == 1 ) {
        evw_ring_clear ( );
    }

    /* změna kapacity */
    snprintf ( text, sizeof ( text ), _("Change the ring capacity to %d events?\nThis discards the %zu recorded events."),
               s_state.pending_capacity, eventlog_get_count ( ) );
    if ( evw_bookmark_count ( ) > 0 ) {
        const size_t used = strlen ( text );
        snprintf ( text + used, sizeof ( text ) - used, "\n%s", _("Their bookmarks are removed too.") );
    }
    if ( ui_confirm_modal ( "evw_capacity_confirm", &s_state.confirm_capacity, _("Change the Ring Capacity?"), text,
                            _L("Apply##evw_cap_apply_yes"), true ) == 1 ) {
        evw_ring_set_capacity ( );
    }

    evw_modal_export ( );
    evw_modal_import ( );
    evw_modal_save_preset ( );
}


/* ===========================================================================
 *  Nabídková lišta, nástrojová lišta a stavový řádek
 * =========================================================================== */

/**
 * @brief Nastaví režim skupin tabulky Log.
 *
 * Jiný režim než None vypne Follow: skupiny nemají konec, na kterém by
 * tabulka držela.
 *
 * @param group_by Hodnota en_EVW_GROUP_BY.
 */
static void evw_set_group_by ( int group_by )
{
    if ( group_by < 0 || group_by >= (int) EVW_GROUP_COUNT ) group_by = EVW_GROUP_NONE;
    s_state.group_by = group_by;
    s_state.cfg_group_by = (unsigned) group_by;
    if ( group_by != EVW_GROUP_NONE ) s_state.follow_tail = false;
}


/**
 * @brief Nabídková lišta okna: File a View.
 *
 * File: Export..., Import..., Clear... (s dotazem; zakázané nad prázdným
 * ringem). View: Color Rows, Group By (None, Frame, Category, PC),
 * Heatmap, Show Only Bookmarked, Clear All Bookmarks... (s dotazem).
 *
 * Vedlejší efekty: mění volby zobrazení v s_state (a jejich zrcadla pro
 * konfiguraci) a nastavuje žádosti o otevření modálů.
 */
static void evw_render_menubar ( void )
{
    if ( !ui_tool_menubar_begin ( ) ) return;

    const bool file_open = ImGui::BeginMenu ( _L("File##evw_menu_file") );
    if ( !file_open ) ui_test_mark ( "evw.menu_file" );
    if ( file_open ) {
        if ( ImGui::MenuItem ( _L("Export...##evw_export_btn") ) ) s_state.open_export = true;
        ui_test_mark ( "evw.file_export" );
        if ( ImGui::MenuItem ( _L("Import...##evw_import_btn") ) ) s_state.open_import = true;
        ui_test_mark ( "evw.file_import" );
        ImGui::Separator ( );
        if ( ImGui::MenuItem ( _L("Clear...##evw_clear"), NULL, false, s_ring.count > 0 ) ) s_state.confirm_clear_ring = true;
        ui_test_mark ( "evw.file_clear" );
        ImGui::EndMenu ( );
    }

    const bool view_open = ImGui::BeginMenu ( _L("View##evw_menu_view") );
    if ( !view_open ) ui_test_mark ( "evw.menu_view" );
    if ( view_open ) {
        if ( ImGui::MenuItem ( _L("Color Rows###evw_row_color"), NULL, s_state.row_coloring ) ) {
            s_state.row_coloring = !s_state.row_coloring;
            s_state.cfg_row_coloring = s_state.row_coloring ? 1u : 0u;
        }
        ui_tooltip ( _("Tint Log table rows by event category color (shared with Strip tab).") );

        const bool group_open = ImGui::BeginMenu ( _L("Group By###evw_group_by") );
        if ( !group_open ) ui_test_mark ( "evw.view_group" );
        if ( group_open ) {
            const char *group_labels[EVW_GROUP_COUNT] = { N_("None"), N_("Frame"), N_("Category"), N_("PC") };
            for ( int i = 0; i < (int) EVW_GROUP_COUNT; i++ ) {
                /* ID položky nezávislé na překladu popisku */
                char item_id[96];
                snprintf ( item_id, sizeof ( item_id ), "%s###evw_grp_item_%d", _( group_labels[i] ), i );
                if ( ImGui::MenuItem ( item_id, NULL, i == s_state.group_by ) ) evw_set_group_by ( i );
                if ( i == EVW_GROUP_CATEGORY ) ui_test_mark ( "evw.group_cat" );
            }
            ImGui::EndMenu ( );
        }

        if ( ImGui::MenuItem ( _L("Heatmap###evw_heatmap"), NULL, s_state.heatmap_enabled ) ) {
            s_state.heatmap_enabled = !s_state.heatmap_enabled;
            s_state.cfg_heatmap_enabled = s_state.heatmap_enabled ? 1u : 0u;
        }
        ui_tooltip ( _("Show per-frame event distribution histogram above Log table.") );

        ImGui::Separator ( );
        if ( ImGui::MenuItem ( _L("Show Only Bookmarked###evw_bm_show_only"), NULL, s_state.show_only_bookmarked ) ) {
            s_state.show_only_bookmarked = !s_state.show_only_bookmarked;
        }
        ui_tooltip ( _("Show only bookmarked events (overrides filter expression).") );
        if ( ImGui::MenuItem ( _L("Clear All Bookmarks...##evw_bm_clear"), NULL, false, evw_bookmark_count ( ) > 0 ) ) {
            s_state.confirm_clear_bookmarks = true;
        }
        ui_test_mark ( "evw.bm_clear" );
        ui_tooltip ( _("Remove all bookmarks (confirmation required).") );
        ImGui::EndMenu ( );
    }

    ui_tool_menubar_end ( );
}


/**
 * @brief Obsah popupu nápovědy syntaxe filtru.
 *
 * Řádky jsou zarovnané mezerami, proto se kreslí neproporcionálním písmem.
 *
 * @pre Uvnitř otevřeného popupu.
 */
static void evw_render_filter_help ( void )
{
    UiMonoFontScope mono;
    ImGui::TextUnformatted ( _("Filter syntax (Tier 1):") );
    ImGui::Separator ( );
    ImGui::TextUnformatted ( _("  cat:NAME[,NAME]   - per-category (cpu_int, gdg_mode, ...)") );
    ImGui::TextUnformatted ( _("  sub:N[,N]         - per-subtype (uint8)") );
    ImGui::TextUnformatted ( _("  pc:HEX            - PC exact match (e.g. pc:4042)") );
    ImGui::TextUnformatted ( _("  pc:HEX-HEX        - PC range (e.g. pc:4000-40FF)") );
    ImGui::TextUnformatted ( _("  frame:N / >N / <N - frame number") );
    ImGui::TextUnformatted ( _("  cycle:N[M|k] / >N - pxclk range, M/k suffix") );
    {
        /* sline a px se dekódují dělením šíří celého řádku včetně zatemnění */
        char line[160];
        snprintf ( line, sizeof ( line ), _("  sline:N-N         - scanline range, decimal (0..%u)"),
                   (unsigned) VIDEO_SCREEN_HEIGHT - 1u );
        ImGui::TextUnformatted ( line );
        snprintf ( line, sizeof ( line ), _("  px:N-N            - position in the whole line incl. blanking, decimal (0..%u)"),
                   (unsigned) VIDEO_SCREEN_WIDTH - 1u );
        ImGui::TextUnformatted ( line );
    }
    ImGui::TextUnformatted ( _("  payload:HEX       - payload uint32 match") );
    ImGui::TextUnformatted ( _("  !TOKEN            - negation (e.g. !cat:gdg_video)") );
    ImGui::TextUnformatted ( _("  ( T1 or T2 )      - OR group (parens required)") );
    ImGui::TextUnformatted ( _("  TOKEN TOKEN       - AND (whitespace separator)") );
    ImGui::Separator ( );
    ImGui::TextUnformatted ( _("Tier 2 (symbol-aware):") );
    ImGui::TextUnformatted ( _("  sym:NAME / sym:PREFIX_*       - PC == addr of symbol(s)") );
    ImGui::TextUnformatted ( _("  from_sym:A to_sym:B           - PC in [A.addr, B.addr]") );
    ImGui::Separator ( );
    ImGui::TextUnformatted ( _("Tier 3 - state-aware:") );
    ImGui::TextUnformatted ( _("  if iff1:0|1                   - CPU interrupt enable") );
    ImGui::TextUnformatted ( _("  if im:0|1|2                   - Z80 IM mode") );
    ImGui::TextUnformatted ( _("  if reason:NAME                - BP fire reason") );
    ImGui::TextUnformatted ( _("    (reset/ei/di/int_ack/nmi_ack/reti/retn/none)") );
    ImGui::TextUnformatted ( _("  if banking:NAME               - memory banking summary") );
    ImGui::TextUnformatted ( _("    (default/all_ram/rom_low_off/rom_high_off/") );
    ImGui::TextUnformatted ( _("     cgrom/vram_640/pcg_high/other)") );
    ImGui::Separator ( );
    ImGui::TextUnformatted ( _("Tier 3 - temporal:") );
    ImGui::TextUnformatted ( _("  before(N) <ref>               - events in last N pxclk before match") );
    ImGui::TextUnformatted ( _("  after(M) <ref>                - events in M pxclk after match") );
    ImGui::TextUnformatted ( _("  near(K) <ref>                 - events in window +-K around match") );
    ImGui::TextUnformatted ( _("    N/M/K: dec, 'k' (=1000) / 'M' (=10^6) suffix") );
    ImGui::TextUnformatted ( _("    <ref>: any sub-expression (cat:/sym:/if/...)") );
    ImGui::TextUnformatted ( _("    Max nesting depth = 2 levels") );
    ImGui::Separator ( );
    ImGui::TextDisabled ( "%s", _("Example: cat:bp_fire,user_mark ( pc:4000-40FF or pc:5000 )") );
    ImGui::TextDisabled ( "%s", _("Example: cat:cpu_int if iff1:0  (= INT taken while IFF1=0)") );
    ImGui::TextDisabled ( "%s", _("Example: before(1k) cat:irq_ack_im2  (= what preceded IRQ)") );
    ImGui::Separator ( );
    ImGui::TextUnformatted ( _("Group By (menu View):") );
    ImGui::TextUnformatted ( _("  None / Frame / Category / PC - aggregates filtered") );
    ImGui::TextUnformatted ( _("  events into collapsible groups. Filter syntax above") );
    ImGui::TextUnformatted ( _("  applies first; grouping operates on filter result.") );
}


/**
 * @brief Položka lišty s počtem záložek událostí: hvězda a číslo.
 *
 * Hvězda je jantarová, když nějaká záložka existuje, jinak tlumená (stav
 * je poznat i z čísla).
 *
 * @param count Počet záložek.
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
static void evw_toolbar_bookmark_count ( size_t count )
{
    ImGuiWindow *window = ImGui::GetCurrentWindow ( );
    if ( window->SkipItems ) return;
    ui_toolbar_item ( );
    const float h = ui_px ( UI_CONTROL_H );
    const float is = ui_px ( UI_ICON_SIZE );
    const float gap = ui_px ( UI_ROW_GAP * 0.5f );
    /* účaří jako u ostatních prvků lišty (základní písmo) */
    float base_y = floorf ( ( h - ImGui::GetFontSize ( ) ) * 0.5f );
    if ( base_y < 0.0f ) base_y = 0.0f;
    char num[24];
    snprintf ( num, sizeof ( num ), "%zu", count );
    ImGui::PushFont ( ui_font_mono ( ), UI_FONT_SMALL );
    const ImVec2 ts = ImGui::CalcTextSize ( num, NULL, false );
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb ( pos, ImVec2 ( pos.x + is + gap + ceilf ( ts.x ), pos.y + h ) );
    ImGui::ItemSize ( bb.GetSize ( ), base_y );
    if ( ImGui::ItemAdd ( bb, 0 ) ) {
        ImDrawList *dl = window->DrawList;
        const ImU32 star = ui_col ( count > 0 ? UI_COL_AMBER : UI_COL_MUTED );
        if ( !ui_draw_icon ( dl, ImVec2 ( pos.x, floorf ( pos.y + ( h - is ) * 0.5f ) ), is, ICON_LC_STAR, star ) ) {
            dl->AddText ( ImVec2 ( pos.x, floorf ( pos.y + ( h - ts.y ) * 0.5f ) ), star, "*" );
        }
        dl->AddText ( ImVec2 ( pos.x + is + gap, floorf ( pos.y + ( h - ts.y ) * 0.5f ) ), ui_col ( UI_COL_TEXT_SECONDARY ), num );
    }
    ImGui::PopFont ( );
    ui_tooltip ( _("Bookmarks count.") );
}


/**
 * @brief Nástrojová lišta okna.
 *
 * Vlevo: kontrolka záznamu a kombo režimu, filtr výrazem s počtem
 * "zobrazeno / celkem" (při chybě syntaxe s červeným rámečkem), nápověda
 * syntaxe, nabídka Presets. Vpravo: počet záložek událostí, skok na
 * předchozí a další záložku, přepínač Follow.
 *
 * Vedlejší efekty: změna textu filtru nastaví s_state.filter_dirty (filtr
 * se rozebere na začátku příštího snímku); kombo režimu posílá příkaz
 * emu vláknu; skoky po záložkách mění výběr a přepínají na záložku Log.
 */
static void evw_render_toolbar ( void )
{
    ui_toolbar_begin ( "evw_toolbar" );

    ui_toolbar_item ( );
    ImGui::AlignTextToFramePadding ( );
    ui_led ( g_eventlog_active ? UI_STATUS_OK : UI_STATUS_IDLE );
    ui_tooltip ( g_eventlog_active ? _("Events are being recorded.") : _("Recording is stopped.") );
    ImGui::SameLine ( 0.0f, ui_px ( UI_ROW_GAP ) );
    ImGui::SetNextItemWidth ( evw_mode_combo_width ( ) );
    evw_render_mode_combo ( "##evw_mode" );
    ui_tooltip ( _("When events are recorded: never, only while this window is open, or always.") );

    const char *err = eventlog_filter_get_error ( s_state.filter_handle );
    /* počet v poli má místo pro celý ring: lišta neposkočí, když počet událostí přejde přes řád */
    ui_filter_set_next_capacity ( (size_t) g_eventlog_config.capacity );
    if ( ui_filter_field_ex ( "evw_filter", s_state.filter_text, (int) sizeof ( s_state.filter_text ),
                              _("cat:cpu_int pc:4000-40FF (! for negate)"),
                              s_view.rows.size ( ), s_ring.count, EVW_FILTER_W, ICON_LC_FUNNEL, err != NULL ) ) {
        s_state.filter_dirty = true;
    }
    ui_test_mark ( "evw.filter" );

    ui_toolbar_item ( );
    if ( ui_tool_icon_button ( "##evw_filter_help", ICON_LC_CIRCLE_HELP, "?", _("Filter syntax help") ) ) {
        ImGui::OpenPopup ( "##evw_filter_help_popup" );
    }
    if ( ImGui::BeginPopup ( "##evw_filter_help_popup" ) ) {
        evw_render_filter_help ( );
        ImGui::EndPopup ( );
    }

    if ( ui_toolbar_button ( _L("Presets##evw_presets"), ICON_LC_CHEVRON_DOWN, true,
                             _("Apply a quick or saved filter expression, save the current one.") ) ) {
        ImGui::OpenPopup ( "##evw_presets_menu" );
    }
    ui_test_mark ( "evw.presets" );
    {
        const ImVec2 below ( ImGui::GetItemRectMin ( ).x, ImGui::GetItemRectMax ( ).y );
        ImGui::SetNextWindowPos ( below, ImGuiCond_Appearing );
        if ( ImGui::BeginPopup ( "##evw_presets_menu" ) ) {
            evw_render_presets_menu ( );
            ImGui::EndPopup ( );
        }
    }

    ui_toolbar_right ( );
    const size_t bm_count = evw_bookmark_count ( );
    evw_toolbar_bookmark_count ( bm_count );
    ImGui::BeginDisabled ( bm_count == 0 );
    ui_toolbar_item ( );
    if ( ui_tool_icon_button ( "##evw_bm_prev", ICON_LC_CHEVRON_LEFT, "<",
                               _("Jump to previous bookmark.  Hotkey: Ctrl+Shift+B") ) ) {
        (void) evw_bookmark_jump ( -1 );
    }
    ui_test_mark ( "evw.bm_prev" );
    ui_toolbar_item ( );
    if ( ui_tool_icon_button ( "##evw_bm_next", ICON_LC_CHEVRON_RIGHT, ">",
                               _("Jump to next bookmark.  Hotkey: Ctrl+B") ) ) {
        (void) evw_bookmark_jump ( +1 );
    }
    ui_test_mark ( "evw.bm_next" );
    ImGui::EndDisabled ( );
    ui_follow_toggle ( &s_state.follow_tail );
    ui_test_mark ( "evw.follow" );
    ui_toolbar_end ( );
}


/**
 * @brief Stavový řádek: vlevo chyba filtru nebo poslední zpráva, vpravo počty a maska kategorií.
 *
 * Chyba syntaxe filtru má přednost před zprávou a je červená; zpráva
 * o úspěchu je zelená, o chybě červená.
 */
static void evw_render_statusline ( void )
{
    char right[ 160 ];
    snprintf ( right, sizeof ( right ), _("Total: %zu  Filtered: %zu  Mask: 0x%016llX"),
               s_ring.count, s_view.rows.size ( ), (unsigned long long) g_eventlog_active_mask );
    const char *err = eventlog_filter_get_error ( s_state.filter_handle );
    if ( err ) {
        char left[ 400 ];
        snprintf ( left, sizeof ( left ), "%s %s", _("[Syntax error]"), err );
        ui_statusline_tone ( left, UI_STATUS_ERROR, right );
    } else {
        ui_statusline_tone ( s_state.status, s_state.status[0] ? s_state.status_tone : UI_STATUS_IDLE, right );
    }
}

/* ===========================================================================
 *  Strip tab - helpers (Vlna 2 Commit 10)
 * =========================================================================== */

/**
 * @brief One-shot init Strip state (= default colors + mode + zoom).
 *
 * Volá se z @c evw_render_strip_tab() při prvním vstupu do Strip tabu.
 * Idempotentní přes @c s_strip_state.initialized guard. Persistence
 * per-kategorie barev v cfg je follow-up (= zatím defaulty per session).
 */
static void evw_init_strip_state_once ( void )
{
    if ( s_strip_state.initialized ) return;

    s_strip_state.fit_to_window       = true;
    s_strip_state.zoom                = 1.0f;
    s_strip_state.show_colors         = false;
    s_strip_state.selected_idx        = -1;
    s_strip_state.hovered_idx         = -1;
    s_strip_state.popup_idx           = -1;
    /* Propagace cfg -> live: cfg_show_previous_frame byl naplněn cfg
     * load loaderem (default 0). Při prvním vstupu do Strip tabu se
     * hodnota zkopíruje, dál UI mutace zapisuje zpět do cfg fieldu
     * (= viz toolbar checkbox handler níže). */
    s_strip_state.show_previous_frame =
        ( s_strip_state.cfg_show_previous_frame != 0u );
    /* Grid toggle - default OFF, propagace cfg -> live identicky jako
     * show_previous_frame. */
    s_strip_state.show_grid =
        ( s_strip_state.cfg_show_grid != 0u );
    /* Legend toggle - default OFF (viz registrace klíče strip_legend),
     * cfg propagate stejným patternem. */
    s_strip_state.show_legend =
        ( s_strip_state.cfg_show_legend != 0u );
    for ( int i = 0; i < (int) EVENTLOG_CAT_COUNT; i++ ) {
        s_strip_state.category_colors[i] = s_default_category_colors[i];
    }
    s_strip_state.initialized = true;
}


/**
 * @brief Vrátí barvu bodu pro danou kategorii.
 *
 * @param category  Kategorie eventu (@ref en_EVENTLOG_CATEGORY hodnota).
 * @return @c ImU32 barva ze @c s_strip_state.category_colors, fallback
 *         neutrální bílá pro out-of-range index.
 */
static ImU32 evw_category_color ( uint8_t category )
{
    if ( (int) category >= (int) EVENTLOG_CAT_COUNT ) {
        return IM_COL32 ( 255, 255, 255, 255 );
    }
    return s_strip_state.category_colors[category];
}


/**
 * @brief Vrátí poloměr bodu (= velikost) per kategorie + subtype.
 *
 * Heuristika z README Vlny 2:
 *   - @c BP_FIRE / @c USER_MARK = 4 px (velké body, debugger eventy).
 *   - @c IRQ_ACK_IM2 = 3 px (středně velké, IRQ vector).
 *   - @c CPU_INT / @c CPU_CTRL = 2.5 px (střední, HALT / RST / state).
 *   - @c GDG_VIDEO (HBLN/HS) = 1 px (často, malé aby nepřebily strip).
 *   - default = 1.5 px (rozumný kompromis viditelnost vs hustota).
 *
 * @param cat  Kategorie eventu.
 * @param sub  Subtype (zatím nepoužitý - rezerva pro per-subtype
 *             rozlišení, např. RETI bigger než EI, či NMI bigger
 *             než INT). Connection-aware velikost přijde s rich
 *             decodery v Commit 20.
 * @return Poloměr v ImGui pixelech (= screen px po násobení scale).
 */
static float evw_subtype_radius ( uint8_t cat, uint8_t sub )
{
    (void) sub;
    if ( cat == EVENTLOG_CAT_BP_FIRE || cat == EVENTLOG_CAT_USER_MARK ) {
        return 4.0f;
    }
    if ( cat == EVENTLOG_CAT_SYS ) {
        /* Vlna 5 Commit 31 - SYS lifecycle eventy jsou rare a důležité,
         * kreslíme je jako "large markers" stejně jako BP_FIRE / USER_MARK. */
        return 4.0f;
    }
    if ( cat == EVENTLOG_CAT_IRQ_ACK_IM2 ) {
        return 3.0f;
    }
    if ( cat == EVENTLOG_CAT_CPU_INT || cat == EVENTLOG_CAT_CPU_CTRL ) {
        return 2.5f;
    }
    if ( cat == EVENTLOG_CAT_GDG_VIDEO ) {
        return 1.0f;
    }
    return 1.5f;
}


/**
 * @brief Vrátí aktuální frame number z g_gdg (= screens_total counter).
 *
 * Strip tab kreslí eventy z aktuálního snímku (= @c screens_total
 * shodný s tímto vráceným číslem) a volitelně z předchozího
 * (= @c current_screen - 1) pokud je toggle "Show previous frame"
 * zapnutý (Commit 12).
 *
 * Implementace: thin wrapper nad @c tlog_common_get_screens_total(),
 * která čte @c g_gdg.total_elapsed.screens. Toto je thread-safe public
 * API pattern shodný s ostatními trace subsystems (intlog/marklog/...).
 * Důvod přechodu z heuristiky "screens_total z posledního eventu v
 * ringu" (Commit 10): pokud user pauzne emu uprostřed framu N+1, ale
 * poslední event je z framu N, heuristika by hlásila current=N a
 * "previous" by ukazovalo N-1 - místo aby Strip ukázal N+1 jako
 * (možná prázdný) current a N jako previous.
 *
 * @return Číslo aktuálního snímku (= shodné s @c screens_total
 *         field v eventech, které právě teď generuje hot-path).
 */
static uint32_t evw_get_current_screen ( void );


/* ===========================================================================
 *  Záložka Log
 * =========================================================================== */

/**
 * @brief Bitová maska sloupců, které se v tabulce Log vynechávají.
 *
 * V režimu skupin se vynechá sloupec, který je klíčem skupiny (jeho
 * hodnota je v nadpisu skupiny).
 */
enum en_EVW_LOG_SKIP {
    EVW_LOG_SKIP_NONE  = 0,       /**< Všech devět sloupců. */
    EVW_LOG_SKIP_FRAME = 1u << 0, /**< Bez sloupce Frame. */
    EVW_LOG_SKIP_PC    = 1u << 1, /**< Bez sloupce PC. */
    EVW_LOG_SKIP_CAT   = 1u << 2, /**< Bez sloupce Category. */
};


/**
 * @brief Text buňky tabulky Log bez vlastního chování (kliky patří položce přes celý řádek).
 *
 * Text je svisle vystředěný na výšku řádku (uvnitř tabulky nástroje má
 * rámeček prvku výšku řádku).
 *
 * @param text  Text.
 * @param col   Token barvy (UI_COL_*).
 * @param mono  true = neproporcionálním písmem.
 * @param right true = zarovnat k pravé hraně buňky.
 * @post Poslední položkou ImGui je text buňky.
 */
static void evw_cell ( const char *text, ImU32 col, bool mono, bool right )
{
    ImFont *font = mono ? ui_font_mono ( ) : NULL;
    if ( font ) ImGui::PushFont ( font, 0.0f );
    if ( right ) {
        const float w = ImGui::CalcTextSize ( text ).x;
        const float avail = ImGui::GetContentRegionAvail ( ).x;
        if ( avail > w ) ImGui::SetCursorPosX ( ImGui::GetCursorPosX ( ) + avail - w );
    }
    ImGui::AlignTextToFramePadding ( );
    ImGui::PushStyleColor ( ImGuiCol_Text, ui_col ( col ) );
    ImGui::TextUnformatted ( text );
    ImGui::PopStyleColor ( );
    if ( font ) ImGui::PopFont ( );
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
static float evw_column_width ( const char *header, const char *sample, bool mono )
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
 * @brief Počet sloupců tabulky Log pro danou masku vynechaných sloupců.
 * @param skip_cols Maska en_EVW_LOG_SKIP.
 * @return 9 minus počet vynechaných sloupců.
 */
static int evw_log_column_count ( unsigned skip_cols )
{
    int n = 9;
    if ( skip_cols & EVW_LOG_SKIP_FRAME ) n--;
    if ( skip_cols & EVW_LOG_SKIP_PC )    n--;
    if ( skip_cols & EVW_LOG_SKIP_CAT )   n--;
    return n;
}


/**
 * @brief Nastaví sloupce tabulky Log a vykreslí řádek záhlaví.
 *
 * Sloupce: Pxclk, Frame, Line, Px, PC, hvězda, Category, Sub, Detail.
 * Šířky se berou ze záhlaví a z nejširšího očekávaného obsahu, Detail
 * zabere zbytek. Sloupec hvězdy má v záhlaví ikonu.
 *
 * @param skip_cols Maska en_EVW_LOG_SKIP.
 * @pre Po otevření tabulky nástroje s evw_log_column_count() sloupci.
 */
static void evw_log_setup_columns ( unsigned skip_cols )
{
    /* nejdelší jméno kategorie + čtvereček */
    float cat_w = 0.0f;
    for ( int i = 0; i < (int) EVENTLOG_CAT_COUNT; i++ ) {
        const char *name = eventlog_filter_cat_to_name ( (uint8_t) i );
        if ( !name ) continue;
        const float w = ImGui::CalcTextSize ( name ).x;
        if ( w > cat_w ) cat_w = w;
    }
    cat_w = ceilf ( cat_w ) + ui_px ( EVW_CAT_SQUARE ) + ui_px ( UI_ROW_GAP * 0.75f );
    const float cat_head = evw_column_width ( _("Category"), NULL, false );
    if ( cat_head > cat_w ) cat_w = cat_head;

    /* jméno sloupce = přeložený text + ID nezávislé na jazyku */
    char name[ 96 ];
    int star_col = 3;
    snprintf ( name, sizeof ( name ), "%s##evw_col_pxclk", _("Pxclk") );
    ImGui::TableSetupColumn ( name, ImGuiTableColumnFlags_WidthFixed, evw_column_width ( _("Pxclk"), "000000000000", true ) );
    if ( !( skip_cols & EVW_LOG_SKIP_FRAME ) ) {
        snprintf ( name, sizeof ( name ), "%s##evw_col_frame", _("Frame") );
        ImGui::TableSetupColumn ( name, ImGuiTableColumnFlags_WidthFixed, evw_column_width ( _("Frame"), "00000000", true ) );
        star_col++;
    }
    snprintf ( name, sizeof ( name ), "%s##evw_col_sline", _("Line") );
    ImGui::TableSetupColumn ( name, ImGuiTableColumnFlags_WidthFixed, evw_column_width ( _("Line"), "000", true ) );
    snprintf ( name, sizeof ( name ), "%s##evw_col_px", _("Px") );
    ImGui::TableSetupColumn ( name, ImGuiTableColumnFlags_WidthFixed, evw_column_width ( _("Px"), "0000", true ) );
    if ( !( skip_cols & EVW_LOG_SKIP_PC ) ) {
        snprintf ( name, sizeof ( name ), "%s##evw_col_pc", _("PC") );
        ImGui::TableSetupColumn ( name, ImGuiTableColumnFlags_WidthFixed, evw_column_width ( _("PC"), "0x0000", true ) );
        star_col++;
    }
    ImGui::TableSetupColumn ( "##evw_col_bm", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize,
                              ui_px ( UI_CONTROL_H ) );
    if ( !( skip_cols & EVW_LOG_SKIP_CAT ) ) {
        snprintf ( name, sizeof ( name ), "%s##evw_col_cat", _("Category") );
        ImGui::TableSetupColumn ( name, ImGuiTableColumnFlags_WidthFixed, cat_w );
    }
    snprintf ( name, sizeof ( name ), "%s##evw_col_sub", _("Sub") );
    ImGui::TableSetupColumn ( name, ImGuiTableColumnFlags_WidthFixed, evw_column_width ( _("Sub"), "00000000", true ) );
    snprintf ( name, sizeof ( name ), "%s##evw_col_detail", _("Detail") );
    ImGui::TableSetupColumn ( name, ImGuiTableColumnFlags_WidthStretch, 1.0f );
    ui_tool_table_headers ( );

    /* hvězda v záhlaví sloupce záložek */
    if ( ImGui::TableSetColumnIndex ( star_col ) ) {
        const float is = ui_px ( UI_ICON_SIZE );
        const float h = ui_px ( UI_TOOL_ROW_H );
        const ImVec2 p = ImGui::GetCursorScreenPos ( );
        ui_draw_icon ( ImGui::GetWindowDrawList ( ),
                       ImVec2 ( floorf ( p.x + ( ui_px ( UI_CONTROL_H ) - is ) * 0.5f ), floorf ( p.y + ( h - is ) * 0.5f ) ),
                       is, ICON_LC_STAR, ui_col ( UI_COL_TEXT_SECONDARY ) );
    }
}


/**
 * @brief Obsah kontextové nabídky řádku tabulky Log.
 *
 * Položky: "Pause emu + show in disasm", "Pause emu here", "Show in
 * disasm", "Show port in Overview" (jen u kategorií iorq_in, iorq_out,
 * mmio_r a mmio_w; otevře okno I/O Ports na portu události), "Copy event".
 *
 * @param e Událost řádku; nesmí být NULL.
 * @pre Uvnitř otevřeného popupu.
 */
static void evw_render_row_menu ( const st_EVENTLOG_EVENT *e )
{
    if ( ImGui::MenuItem ( _L("Pause emu + show in disasm###evw_pause_disasm") ) ) {
        evw_click_pause ( e, true );
    }
    if ( ImGui::MenuItem ( _L("Pause emu here###evw_pause_here") ) ) {
        evw_click_pause ( e, false );
    }

    ImGui::Separator ( );

    if ( ImGui::MenuItem ( _L("Show in disasm##evw_row_disasm") ) ) {
        dbg_disasm_show_in_slot ( 0, e->pc );
    }

    const bool is_iorq = ( e->category == EVENTLOG_CAT_IORQ_IN || e->category == EVENTLOG_CAT_IORQ_OUT );
    const bool is_mmio = ( e->category == EVENTLOG_CAT_MMIO_R || e->category == EVENTLOG_CAT_MMIO_W );
    if ( is_iorq || is_mmio ) {
        if ( ImGui::MenuItem ( _L("Show port in Overview##evw_row_io") ) ) {
            /* dolních 16 bitů payloadu: u IORQ adresa portu (okno hledá podle dolního bajtu), u MMIO celá adresa */
            const uint16_t addr = (uint16_t) ( e->payload & 0xFFFFu );
            io_window_request_show_port ( is_iorq ? (uint16_t) ( addr & 0xFFu ) : addr );
        }
    }

    ImGui::Separator ( );

    if ( ImGui::MenuItem ( _L("Copy event##evw_ctx_copy") ) ) {
        evw_copy_event ( e );
    }
}


/** @brief Událost, pro kterou je otevřená kontextová nabídka řádku tabulky Log (pořadové číslo). */
static uint64_t s_row_ctx_seq = EVW_SEQ_NONE;
/** @brief Žádost o otevření kontextové nabídky řádku (pravý klik v tomto snímku). */
static bool s_row_ctx_request = false;


/**
 * @brief Kontextová nabídka řádku tabulky Log, kreslená mimo řádek.
 *
 * Nabídka patří události (s_row_ctx_seq), ne řádku: zůstane otevřená,
 * i když řádek za běžící emulace odroluje, takže ho tabulka přestane
 * kreslit. Když událost mezitím z ringu vypadne, nabídka to řekne místo
 * položek.
 *
 * @pre V těle záložky Log, po tabulce, každý snímek na stejné úrovni zásobníku ID.
 */
static void evw_render_row_context ( void )
{
    if ( s_row_ctx_request ) {
        ImGui::OpenPopup ( "##evw_row_ctx" );
        s_row_ctx_request = false;
    }
    if ( !ImGui::BeginPopup ( "##evw_row_ctx" ) ) return;
    const st_EVENTLOG_EVENT *e = evw_event_by_seq ( s_row_ctx_seq );
    if ( e ) {
        evw_render_row_menu ( e );
    } else {
        ImGui::TextDisabled ( "%s", _("The event is no longer in the ring.") );
    }
    ImGui::EndPopup ( );
}


/**
 * @brief Vykreslí jeden řádek tabulky Log.
 *
 * Položka přes celý řádek nese výběr (klik), dvojklik (pauza a PC
 * v disassembleru) a kontextovou nabídku (pravý klik kdekoli na řádku;
 * řádek také vybere). Každý výběr řádku vypne Follow, aby vybraný řádek
 * neodjel;
 * hvězda ve svém sloupci přepíná záložku události. Texty buněk se kreslí
 * přes položku řádku a kliky jí neberou.
 *
 * @param e         Událost; nesmí být NULL.
 * @param seq       Pořadové číslo události (ID řádku a identita výběru).
 * @param skip_cols Maska vynechaných sloupců (en_EVW_LOG_SKIP).
 * @param first     true = první vykreslený řádek tabulky (značky pro testy).
 *
 * Vedlejší efekty: mění s_state.selected_seq, s_state.follow_tail, záložky událostí, může
 * pozastavit emulaci (evw_click_pause()).
 * @pre Uvnitř otevřené tabulky nástroje se sloupci z evw_log_setup_columns().
 */
static void evw_render_log_row ( const st_EVENTLOG_EVENT *e, uint64_t seq, unsigned skip_cols, bool first )
{
    const bool selected = ( s_state.selected_seq == seq );
    ui_tool_table_row ( selected );
    if ( s_state.row_coloring && !selected ) {
        /* podklad barvou kategorie (sdílená se záložkou Strip), zeslabený kvůli čitelnosti textu */
        const ImU32 base = evw_category_color ( e->category );
        ImGui::TableSetBgColor ( ImGuiTableBgTarget_RowBg0, ( base & ~IM_COL32_A_MASK ) | ( (ImU32) 72 << IM_COL32_A_SHIFT ) );
    }

    const float row_h = ui_px ( UI_TOOL_ROW_H );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    ImGui::PushID ( (const void *) (uintptr_t) seq );
    const char *cell_tip = NULL;
    char sub_full[ 96 ];

    /* položka přes celý řádek: výběr, dvojklik, kontextová nabídka */
    const ImVec2 pos = ImGui::GetCursorScreenPos ( );
    ImGui::PushStyleColor ( ImGuiCol_Header, ImVec4 ( 0.0f, 0.0f, 0.0f, 0.0f ) );
    if ( ImGui::Selectable ( "##row", selected,
                             UI_TOOL_ROW_SELECTABLE_FLAGS | ImGuiSelectableFlags_AllowOverlap
                             | ImGuiSelectableFlags_AllowDoubleClick,
                             ImVec2 ( 0.0f, row_h ) ) ) {
        s_state.selected_seq = seq;
        /* výběr (myší i klávesnicí) vypne Follow, aby vybraný řádek neodjel; stejně jako v okně I/O Ports */
        s_state.follow_tail = false;
        if ( ImGui::IsMouseDoubleClicked ( ImGuiMouseButton_Left ) ) {
            evw_click_pause ( e, true );
        }
    }
    ImGui::PopStyleColor ( );
    if ( first ) ui_test_mark ( "evw.row0" );
    const bool row_tip = ImGui::IsItemHovered ( ImGuiHoveredFlags_ForTooltip );
    if ( ImGui::IsItemHovered ( ) && ImGui::IsMouseReleased ( ImGuiMouseButton_Right ) ) {
        /* nabídku kreslí evw_render_row_context() mimo řádek: vydrží, i když řádek odroluje nebo se přestane kreslit */
        s_state.selected_seq = seq;
        s_state.follow_tail = false;
        s_row_ctx_seq = seq;
        s_row_ctx_request = true;
    }
    ImGui::SetCursorScreenPos ( pos );

    uint32_t sline = 0, px = 0;
    evw_decode_raster ( e->pxclk_in_screen, &sline, &px );
    char num[ 32 ];

    snprintf ( num, sizeof ( num ), "%llu", (unsigned long long) e->pxclk_total );
    evw_cell ( num, UI_COL_TEXT_SECONDARY, true, true );

    if ( !( skip_cols & EVW_LOG_SKIP_FRAME ) ) {
        ImGui::TableNextColumn ( );
        snprintf ( num, sizeof ( num ), "%u", (unsigned) e->screens_total );
        evw_cell ( num, UI_COL_TEXT, true, true );
    }

    ImGui::TableNextColumn ( );
    snprintf ( num, sizeof ( num ), "%u", (unsigned) sline );
    evw_cell ( num, UI_COL_TEXT, true, true );

    ImGui::TableNextColumn ( );
    snprintf ( num, sizeof ( num ), "%u", (unsigned) px );
    evw_cell ( num, UI_COL_TEXT, true, true );

    if ( !( skip_cols & EVW_LOG_SKIP_PC ) ) {
        ImGui::TableNextColumn ( );
        evw_cell ( "0x", UI_COL_TEXT_SECONDARY, true, false );
        ImGui::SameLine ( 0.0f, 0.0f );
        snprintf ( num, sizeof ( num ), "%04X", (unsigned) e->pc );
        evw_cell ( num, UI_COL_TEXT, true, false );
    }

    /* hvězda: klik přepíná záložku události */
    ImGui::TableNextColumn ( );
    {
        const bool is_bm = evw_bookmark_contains ( e->screens_total, e->pxclk_in_screen );
        const ImVec2 p = ImGui::GetCursorScreenPos ( );
        if ( ui_tool_icon_button ( "##bm", ICON_LC_STAR, "*", is_bm ? _("Remove bookmark") : _("Add bookmark") ) ) {
            evw_bookmark_toggle ( e->screens_total, e->pxclk_in_screen );
        }
        if ( first ) ui_test_mark ( "evw.star0" );
        if ( is_bm ) {
            /* označená hvězda jantarově přes ikonu tlačítka */
            const float side = ui_px ( UI_CONTROL_H );
            const float is = ui_px ( UI_ICON_SIZE );
            ui_draw_icon ( dl, ImVec2 ( floorf ( p.x + ( side - is ) * 0.5f ), floorf ( p.y + ( side - is ) * 0.5f ) ),
                           is, ICON_LC_STAR, ui_col ( UI_COL_AMBER ) );
        }
    }

    if ( !( skip_cols & EVW_LOG_SKIP_CAT ) ) {
        ImGui::TableNextColumn ( );
        const char *cat_name = eventlog_filter_cat_to_name ( e->category );
        const float sq = ui_px ( EVW_CAT_SQUARE );
        const ImVec2 p = ImGui::GetCursorScreenPos ( );
        const float sy = floorf ( p.y + ( row_h - sq ) * 0.5f );
        dl->AddRectFilled ( ImVec2 ( p.x, sy ), ImVec2 ( p.x + sq, sy + sq ), evw_category_color ( e->category ), ui_px ( 2.0f ) );
        ImGui::SetCursorPosX ( ImGui::GetCursorPosX ( ) + sq + ui_px ( UI_ROW_GAP * 0.75f ) );
        evw_cell ( cat_name ? cat_name : "?", UI_COL_TEXT, false, false );
    }

    ImGui::TableNextColumn ( );
    char sub_label[ 16 ];
    evw_format_subtype ( e->category, e->subtype, sub_label, sizeof ( sub_label ) );
    evw_cell ( sub_label, UI_COL_TEXT_SECONDARY, true, false );
    if ( ImGui::IsItemHovered ( ImGuiHoveredFlags_ForTooltip ) ) {
        /* plný popis podtypu */
        evw_format_subtype_full ( e->category, e->subtype, sub_full, sizeof ( sub_full ) );
        cell_tip = sub_full;
    }

    ImGui::TableNextColumn ( );
    char detail[ 128 ];
    evw_format_detail ( e, detail, sizeof ( detail ) );
    evw_cell ( detail, UI_COL_TEXT, false, false );

    if ( cell_tip ) {
        evw_tooltip_text ( cell_tip );
    } else if ( row_tip && !ImGui::IsMouseDown ( ImGuiMouseButton_Left ) ) {
        evw_tooltip_text ( _("Double-click to pause emu + show in disasm") );
    }
    ImGui::PopID ( );
}


/**
 * @brief Tabulka Log v časovém pořadí (Group By = None).
 *
 * Kreslí jen viditelné řádky seznamu s_view (ImGuiListClipper). Vyřídí
 * žádost o posun na událost (s_state.want_scroll_seq) a Follow
 * (ui_follow_apply()).
 *
 * @pre s_view.rows není prázdný.
 */
static void evw_render_log_chronological ( void )
{
    const st_EVW_SEQ_LIST &rows = s_view.rows;
    if ( !ui_tool_table_begin ( "##evw_log", 9, ImGuiTableFlags_None ) ) return;
    evw_log_setup_columns ( EVW_LOG_SKIP_NONE );

    const float row_h = ui_px ( UI_TOOL_ROW_H );
    ImGuiListClipper clip;
    clip.Begin ( (int) rows.size ( ), row_h );
    bool first = true;
    while ( clip.Step ( ) ) {
        for ( int r = clip.DisplayStart; r < clip.DisplayEnd; r++ ) {
            const uint64_t seq = rows.at ( (size_t) r );
            const st_EVENTLOG_EVENT *e = evw_event_by_seq ( seq );
            if ( !e ) {
                /* událost mezitím vypadla z ringu: prázdný řádek drží výšku seznamu */
                ui_tool_table_row ( false );
                continue;
            }
            evw_render_log_row ( e, seq, EVW_LOG_SKIP_NONE, first );
            first = false;
        }
    }

    ui_follow_apply ( &s_state.follow_tail );
    if ( s_state.want_scroll_seq != EVW_SEQ_NONE ) {
        const int64_t pos = rows.find ( s_state.want_scroll_seq );
        if ( pos >= 0 ) {
            /* řádek doprostřed plochy pod zamrzlým záhlavím */
            float y = ( (float) pos + 0.5f ) * row_h - ( ImGui::GetWindowHeight ( ) - row_h ) * 0.5f;
            if ( y < 0.0f ) y = 0.0f;
            ImGui::SetScrollY ( y );
        }
        s_state.want_scroll_seq = EVW_SEQ_NONE;
    }
    ui_tool_table_end ( );
}


/* ---------------------------------------------------------------------------
 *  Skupiny (Group By)
 * --------------------------------------------------------------------------- */

/**
 * @brief Jedna skupina událostí režimu Group By.
 *
 * Invariant: `rows` je vzestupný seznam seq událostí, které mají klíč `key`.
 */
struct st_EVW_GROUP {
    uint32_t key;         /**< klíč skupiny: číslo snímku, kategorie nebo PC */
    st_EVW_SEQ_LIST rows; /**< události skupiny v časovém pořadí */
};

/**
 * @brief Skupiny viditelných událostí pro režim Group By.
 *
 * Stav se udržuje mezi snímky: nové události seznamu s_view se zařadí do
 * svých skupin (hledání klíče v mapě), události vypadlé z ringu se
 * skupinám odeberou zepředu. Celé se skupiny sestaví znovu jen po úplném
 * přepočtu s_view, při změně režimu a když přibude příliš prázdných
 * skupin (snímky, které z ringu vypadly celé).
 *
 * Invarianty: `by_key` mapuje klíč na index do `groups`; `order` jsou
 * indexy skupin seřazené podle klíče vzestupně (platí, když není
 * `order_dirty`).
 */
struct st_EVW_GROUPS {
    std::vector<st_EVW_GROUP> groups;            /**< skupiny v pořadí vzniku */
    std::unordered_map<uint32_t, size_t> by_key; /**< klíč -> index skupiny */
    std::vector<size_t> order;                   /**< indexy skupin podle klíče */
    bool order_dirty;                            /**< `order` je třeba seřadit */
    bool valid;                                  /**< skupiny byly sestaveny */
    int group_by;                                /**< režim, pro který skupiny platí */
    unsigned rebuild_gen;                        /**< s_view.rebuild_gen při sestavení */
    uint64_t appended;                           /**< kolik položek s_view (od jeho přepočtu) je zařazeno */
    uint64_t first_seq;                          /**< nejstarší seq ringu při posledním zkrácení */
};

static st_EVW_GROUPS s_groups = {};


/**
 * @brief Klíč skupiny události pro daný režim.
 * @param e        Událost; nesmí být NULL.
 * @param group_by Režim (en_EVW_GROUP_BY).
 * @return Číslo snímku, kategorie nebo PC; 0 pro neznámý režim.
 */
static uint32_t evw_event_group_key ( const st_EVENTLOG_EVENT *e, int group_by )
{
    switch ( group_by ) {
        case EVW_GROUP_FRAME:    return (uint32_t) e->screens_total;
        case EVW_GROUP_CATEGORY: return (uint32_t) e->category;
        case EVW_GROUP_PC:       return (uint32_t) e->pc;
        default:                 return 0u;
    }
}


/**
 * @brief Zařadí událost do její skupiny (skupinu založí, když neexistuje).
 * @param seq      Pořadové číslo události (větší než všechna dříve zařazená).
 * @param group_by Režim.
 */
static void evw_groups_add ( uint64_t seq, int group_by )
{
    const st_EVENTLOG_EVENT *e = evw_event_by_seq ( seq );
    if ( !e ) return;
    const uint32_t key = evw_event_group_key ( e, group_by );
    st_EVW_GROUPS &g = s_groups;
    auto it = g.by_key.find ( key );
    size_t gi;
    if ( it == g.by_key.end ( ) ) {
        gi = g.groups.size ( );
        g.groups.emplace_back ( );
        g.groups.back ( ).key = key;
        g.by_key.emplace ( key, gi );
        /* klíč větší než dosud největší (nový snímek) pořadí nerozbije */
        if ( !g.order.empty ( ) && g.groups[g.order.back ( )].key > key ) g.order_dirty = true;
        g.order.push_back ( gi );
    } else {
        gi = it->second;
    }
    g.groups[gi].rows.push ( seq );
}


/**
 * @brief Srovná skupiny se seznamem viditelných událostí.
 *
 * @param group_by Režim (ne EVW_GROUP_NONE).
 * @post s_groups odpovídá s_view; `order` je seřazené.
 */
static void evw_groups_update ( int group_by )
{
    st_EVW_GROUPS &g = s_groups;
    const st_EVW_SEQ_LIST &rows = s_view.rows;
    const uint64_t first_seq = s_ring.end_seq - s_ring.count;

    bool rebuild = !g.valid || g.group_by != group_by || g.rebuild_gen != s_view.rebuild_gen
                   || g.appended > s_view.appended;
    if ( !rebuild && g.first_seq != first_seq ) {
        /* události vypadlé z ringu; skupiny, které tím zanikly, se jednou za čas uklidí přestavbou */
        size_t empty = 0;
        for ( st_EVW_GROUP &grp : g.groups ) {
            grp.rows.trim ( first_seq );
            if ( grp.rows.size ( ) == 0 ) empty++;
        }
        g.first_seq = first_seq;
        if ( empty > 64 && empty > g.groups.size ( ) / 2 ) rebuild = true;
    }

    if ( rebuild ) {
        g.groups.clear ( );
        g.by_key.clear ( );
        g.order.clear ( );
        g.order_dirty = false;
        g.valid = true;
        g.group_by = group_by;
        g.rebuild_gen = s_view.rebuild_gen;
        g.first_seq = first_seq;
        for ( size_t i = 0; i < rows.size ( ); i++ ) evw_groups_add ( rows.at ( i ), group_by );
        g.appended = s_view.appended;
    } else if ( g.appended < s_view.appended ) {
        /* nové položky jsou na konci seznamu */
        uint64_t add = s_view.appended - g.appended;
        if ( add > rows.size ( ) ) add = rows.size ( );
        for ( size_t i = rows.size ( ) - (size_t) add; i < rows.size ( ); i++ ) evw_groups_add ( rows.at ( i ), group_by );
        g.appended = s_view.appended;
    }

    if ( g.order_dirty ) {
        std::sort ( g.order.begin ( ), g.order.end ( ),
                    [&g] ( size_t a, size_t b ) { return g.groups[a].key < g.groups[b].key; } );
        g.order_dirty = false;
    }
}


/**
 * @brief Sestaví nadpis skupiny: "Frame N (M events)", "kategorie (M events)" nebo "0xXXXX (M events)".
 *
 * ID nadpisu závisí jen na klíči skupiny, takže rozbalení skupiny vydrží,
 * i když přibudou jiné skupiny nebo se změní počet.
 *
 * @param group_by Režim.
 * @param key      Klíč skupiny.
 * @param count    Počet událostí skupiny.
 * @param buf      Výstupní buffer (aspoň 96 B).
 * @param buf_size Velikost bufferu.
 */
static void evw_format_group_header ( int group_by, uint32_t key, size_t count, char *buf, size_t buf_size )
{
    switch ( group_by ) {
        case EVW_GROUP_FRAME:
            snprintf ( buf, buf_size, "%s %u (%zu %s)###evw_grp_%u",
                       _("Frame"), (unsigned) key, count, _("events"), (unsigned) key );
            break;
        case EVW_GROUP_CATEGORY: {
            const char *cn = eventlog_filter_cat_to_name ( (uint8_t) key );
            snprintf ( buf, buf_size, "%s (%zu %s)###evw_grp_%u",
                       cn ? cn : "?", count, _("events"), (unsigned) key );
            break;
        }
        case EVW_GROUP_PC:
            snprintf ( buf, buf_size, "0x%04X (%zu %s)###evw_grp_%u",
                       (unsigned) key, count, _("events"), (unsigned) key );
            break;
        default:
            snprintf ( buf, buf_size, "?###evw_grp_%u", (unsigned) key );
            break;
    }
}


/**
 * @brief Tabulka Log v režimu skupin (Frame, Category, PC).
 *
 * Řada sbalitelných nadpisů s počtem událostí; rozbalená skupina má
 * tabulku bez vlastního posuvu a bez sloupce, který je klíčem skupiny.
 * Všechny skupiny leží v jedné rolovací oblasti a jejich tabulky sdílejí
 * šířky sloupců. Kreslí se jen viditelné řádky. Žádost o posun na událost
 * rozbalí její skupinu a posune na řádek.
 *
 * @param group_by Režim (ne EVW_GROUP_NONE).
 * @pre s_view.rows není prázdný.
 */
static void evw_render_log_grouped ( int group_by )
{
    evw_groups_update ( group_by );
    st_EVW_GROUPS &g = s_groups;

    unsigned skip_cols = EVW_LOG_SKIP_NONE;
    switch ( group_by ) {
        case EVW_GROUP_FRAME:    skip_cols = EVW_LOG_SKIP_FRAME; break;
        case EVW_GROUP_CATEGORY: skip_cols = EVW_LOG_SKIP_CAT;   break;
        case EVW_GROUP_PC:       skip_cols = EVW_LOG_SKIP_PC;    break;
        default: break;
    }
    const int col_count = evw_log_column_count ( skip_cols );
    char table_id[ 32 ];
    snprintf ( table_id, sizeof ( table_id ), "##evw_log_grp%d", group_by );

    /* skupina události, na kterou se má posunout */
    bool want_scroll = false;
    uint32_t scroll_key = 0;
    if ( s_state.want_scroll_seq != EVW_SEQ_NONE ) {
        const st_EVENTLOG_EVENT *e = evw_event_by_seq ( s_state.want_scroll_seq );
        if ( e ) {
            want_scroll = true;
            scroll_key = evw_event_group_key ( e, group_by );
        }
    }

    const float row_h = ui_px ( UI_TOOL_ROW_H );
    if ( ImGui::BeginChild ( "##evw_groups", ImVec2 ( 0.0f, 0.0f ) ) ) {
        bool first = true;
        for ( size_t oi = 0; oi < g.order.size ( ); oi++ ) {
            const st_EVW_GROUP &grp = g.groups[g.order[oi]];
            const size_t n = grp.rows.size ( );
            if ( n == 0 ) continue;
            char header[ 128 ];
            evw_format_group_header ( group_by, grp.key, n, header, sizeof ( header ) );
            const bool target = want_scroll && grp.key == scroll_key;
            if ( target ) ImGui::SetNextItemOpen ( true );
            /* nadpisy skupin jsou řádky seznamu, ne zvýrazněné prvky: plocha z tokenů místo akcentu */
            ImGui::PushStyleColor ( ImGuiCol_Header, UI_COL_RAISED );
            ImGui::PushStyleColor ( ImGuiCol_HeaderHovered, UI_COL_SELECTED );
            ImGui::PushStyleColor ( ImGuiCol_HeaderActive, UI_COL_PRESSED );
            const bool open = ImGui::CollapsingHeader ( header );
            ImGui::PopStyleColor ( 3 );
            if ( !open ) continue;

            /* stejné ID tabulky u všech skupin: ImGui je bere jako instance jedné tabulky se společnými šířkami sloupců */
            if ( ui_tool_table_begin_ex ( table_id, col_count, ImGuiTableFlags_None, false ) ) {
                evw_log_setup_columns ( skip_cols );
                if ( target ) {
                    const int64_t k = grp.rows.find ( s_state.want_scroll_seq );
                    if ( k >= 0 ) {
                        const float y = ImGui::GetCursorScreenPos ( ).y + ( (float) k + 0.5f ) * row_h;
                        ImGui::SetScrollFromPosY ( y - ImGui::GetWindowPos ( ).y, 0.5f );
                    }
                }
                ImGuiListClipper clip;
                clip.Begin ( (int) n, row_h );
                while ( clip.Step ( ) ) {
                    for ( int r = clip.DisplayStart; r < clip.DisplayEnd; r++ ) {
                        const uint64_t seq = grp.rows.at ( (size_t) r );
                        const st_EVENTLOG_EVENT *e = evw_event_by_seq ( seq );
                        if ( !e ) {
                            ui_tool_table_row ( false );
                            continue;
                        }
                        evw_render_log_row ( e, seq, skip_cols, first );
                        first = false;
                    }
                }
                ui_tool_table_end ( );
            }
        }
    }
    ImGui::EndChild ( );
    s_state.want_scroll_seq = EVW_SEQ_NONE;
}


/**
 * @brief Počet skupin s aspoň jednou událostí (pro testy).
 * @return Počet neprázdných skupin naposledy sestavených evw_groups_update().
 */
static size_t evw_groups_nonempty ( void )
{
    size_t n = 0;
    for ( const st_EVW_GROUP &grp : s_groups.groups ) {
        if ( grp.rows.size ( ) > 0 ) n++;
    }
    return n;
}


/* ---------------------------------------------------------------------------
 *  Histogram
 * --------------------------------------------------------------------------- */

/** @brief Sloupce histogramu naplněné při poslední změně seznamu viditelných událostí. */
static st_EVW_HEATMAP_BIN s_heatmap[EVW_HEATMAP_BIN_COUNT];
/** @brief s_view.gen, pro které s_heatmap platí. */
static unsigned s_heatmap_gen = 0;
/** @brief Byl s_heatmap aspoň jednou naplněn? */
static bool s_heatmap_valid = false;


/**
 * @brief Histogram rozložení viditelných událostí ve snímku nad tabulkou Log.
 *
 * Osa X dělí pixelové takty jednoho snímku (VIDEO_SCREEN_WIDTH x
 * VIDEO_SCREEN_HEIGHT) na EVW_HEATMAP_BIN_COUNT sloupců; do sloupce se
 * sčítají viditelné události všech snímků v ringu podle polohy ve snímku.
 * Sloupec je složený z barev kategorií (sdílené se záložkou Strip), výška
 * je vztažená k nejvyššímu sloupci. Sloupce se přepočítávají jen při
 * změně seznamu viditelných událostí.
 *
 * Bublina ukazuje rozsah sloupce a počty podle kategorií; klik vybere
 * první viditelnou událost sloupce a posune na ni tabulku (vypne Follow).
 *
 * Vedlejší efekty: přepisuje s_heatmap; klik mění výběr a s_state.want_scroll_seq.
 */
static void evw_render_log_heatmap ( void )
{
    const st_EVW_SEQ_LIST &rows = s_view.rows;
    const uint32_t bin_size_pxclk =
        ( (uint32_t) VIDEO_SCREEN_WIDTH * (uint32_t) VIDEO_SCREEN_HEIGHT ) / EVW_HEATMAP_BIN_COUNT;

    if ( !s_heatmap_valid || s_heatmap_gen != s_view.gen ) {
        memset ( s_heatmap, 0, sizeof ( s_heatmap ) );
        for ( size_t i = 0; i < rows.size ( ); i++ ) {
            const st_EVENTLOG_EVENT *e = evw_event_by_seq ( rows.at ( i ) );
            if ( !e ) continue;
            uint32_t bin_idx = ( bin_size_pxclk > 0u ) ? ( e->pxclk_in_screen / bin_size_pxclk ) : 0u;
            if ( bin_idx >= EVW_HEATMAP_BIN_COUNT ) bin_idx = EVW_HEATMAP_BIN_COUNT - 1u;
            s_heatmap[bin_idx].total++;
            if ( (int) e->category < (int) EVENTLOG_CAT_COUNT ) s_heatmap[bin_idx].per_cat[e->category]++;
        }
        s_heatmap_gen = s_view.gen;
        s_heatmap_valid = true;
    }

    uint32_t max_count = 0;
    for ( int i = 0; i < EVW_HEATMAP_BIN_COUNT; i++ ) {
        if ( s_heatmap[i].total > max_count ) max_count = s_heatmap[i].total;
    }

    ImGui::BeginChild ( "##evw_heatmap", ImVec2 ( 0.0f, ui_px ( EVW_HEATMAP_HEIGHT_PX ) ), ImGuiChildFlags_Borders );

    ImVec2 origin    = ImGui::GetCursorScreenPos ( );
    ImDrawList *dl   = ImGui::GetWindowDrawList ( );
    float avail_w    = ImGui::GetContentRegionAvail ( ).x;
    float child_h    = ImGui::GetContentRegionAvail ( ).y;
    if ( child_h < 8.0f ) child_h = 8.0f;
    float bin_w      = ( avail_w > 0.0f ) ? ( avail_w / (float) EVW_HEATMAP_BIN_COUNT ) : 0.0f;

    if ( max_count == 0u ) {
        ImGui::TextDisabled ( "%s", _("(no events in heatmap range)") );
    } else if ( bin_w > 0.0f ) {
        const float y_bottom_base = origin.y + child_h - ui_px ( 1.0f );
        const float bar_max_h     = child_h - ui_px ( 2.0f );
        for ( int i = 0; i < EVW_HEATMAP_BIN_COUNT; i++ ) {
            if ( s_heatmap[i].total == 0u ) continue;

            float x0 = origin.x + (float) i * bin_w;
            float x1 = x0 + bin_w - 1.0f;
            if ( x1 <= x0 ) x1 = x0 + 1.0f;

            /* kategorie na sobě zdola nahoru */
            float y_bottom = y_bottom_base;
            for ( int cat = 0; cat < (int) EVENTLOG_CAT_COUNT; cat++ ) {
                uint32_t c = s_heatmap[i].per_cat[cat];
                if ( c == 0u ) continue;
                float seg_h = ( (float) c / (float) max_count ) * bar_max_h;
                if ( seg_h < 1.0f ) seg_h = 1.0f;
                dl->AddRectFilled ( ImVec2 ( x0, y_bottom - seg_h ), ImVec2 ( x1, y_bottom ),
                                    evw_category_color ( (uint8_t) cat ) );
                y_bottom -= seg_h;
            }
        }
    }

    /* neviditelné tlačítko přes plochu: bublina a klik */
    ImGui::SetCursorScreenPos ( origin );
    ImGui::InvisibleButton ( "##evw_heatmap_hit", ImVec2 ( avail_w > 0.0f ? avail_w : 1.0f, child_h ) );
    bool hit_hovered = ImGui::IsItemHovered ( );
    bool hit_clicked = ImGui::IsItemClicked ( ImGuiMouseButton_Left );

    if ( hit_hovered && bin_w > 0.0f ) {
        ImVec2 mouse = ImGui::GetIO ( ).MousePos;
        int hover_bin = (int) ( ( mouse.x - origin.x ) / bin_w );
        if ( hover_bin >= 0 && hover_bin < EVW_HEATMAP_BIN_COUNT && s_heatmap[hover_bin].total > 0u ) {
            uint64_t pxclk_lo = (uint64_t) hover_bin * (uint64_t) bin_size_pxclk;
            uint64_t pxclk_hi = pxclk_lo + (uint64_t) bin_size_pxclk - 1u;
            uint32_t sline_lo = (uint32_t) ( pxclk_lo / (uint64_t) VIDEO_SCREEN_WIDTH );
            uint32_t sline_hi = (uint32_t) ( pxclk_hi / (uint64_t) VIDEO_SCREEN_WIDTH );

            /* písmo bubliny se vyjme před EndTooltip() (UiTooltipScope) */
            if ( UiTooltipScope tip{} ) {
                ImGui::Text ( _("Bin %d: pxclk %llu..%llu (sline %u..%u)"),
                              hover_bin,
                              (unsigned long long) pxclk_lo,
                              (unsigned long long) pxclk_hi,
                              (unsigned) sline_lo, (unsigned) sline_hi );
                ImGui::Text ( _("Total: %u events"), (unsigned) s_heatmap[hover_bin].total );
                ImGui::Separator ( );
                for ( int cat = 0; cat < (int) EVENTLOG_CAT_COUNT; cat++ ) {
                    uint32_t c = s_heatmap[hover_bin].per_cat[cat];
                    if ( c == 0u ) continue;
                    const char *name = eventlog_filter_cat_to_name ( (uint8_t) cat );
                    ImGui::Text ( "  %s: %u", name ? name : "?", (unsigned) c );
                }
            }

            /* klik: první viditelná událost sloupce */
            if ( hit_clicked ) {
                for ( size_t i = 0; i < rows.size ( ); i++ ) {
                    const st_EVENTLOG_EVENT *e = evw_event_by_seq ( rows.at ( i ) );
                    if ( !e ) continue;
                    if ( e->pxclk_in_screen >= (uint32_t) pxclk_lo && e->pxclk_in_screen <= (uint32_t) pxclk_hi ) {
                        s_state.selected_seq    = rows.at ( i );
                        s_state.want_scroll_seq = rows.at ( i );
                        s_state.follow_tail     = false;
                        break;
                    }
                }
            }
        }
    }

    ImGui::EndChild ( );
}


/**
 * @brief Tělo záložky Log: volitelný histogram a tabulka, skupiny nebo prázdný stav.
 *
 * Prázdné stavy: záznam vypnutý (tlačítko přepne režim na "While window is
 * open"), žádné události, žádná událost neprojde filtrem (tlačítko smaže
 * text filtru a volbu Show Only Bookmarked).
 */
static void evw_render_log_tab ( void )
{
    if ( s_ring.count == 0 ) {
        s_state.want_scroll_seq = EVW_SEQ_NONE;
        if ( g_eventlog_config.mode == EVENTLOG_MODE_OFF ) {
            if ( ui_empty_state_ex ( ICON_LC_CIRCLE_OFF, _("Recording is off"),
                                     _("Events are recorded while the mode is \"While window is open\" or \"Always\"."),
                                     _L("Record While Window Is Open##evw_empty_rec"), ICON_LC_PLAY ) ) {
                if ( !dbg_ui_eventlog_set_mode ( (uint32_t) EVENTLOG_MODE_WHEN_WINDOW_OPEN, NULL ) ) {
                    evw_set_status ( UI_STATUS_ERROR, _("The emulator did not respond in time; the recording mode is unchanged.") );
                }
            }
            ui_test_mark ( "evw.empty_action" );
        } else {
            ui_empty_state ( ICON_LC_ACTIVITY, _("No events yet"),
                             _("Events appear here as the emulated machine runs. A paused emulation records nothing."), NULL );
        }
        return;
    }
    if ( s_view.rows.size ( ) == 0 ) {
        s_state.want_scroll_seq = EVW_SEQ_NONE;
        /* neplatný výraz nepropustí nic: říct to jinak než u filtru, který jen nic nenašel */
        const char *err = eventlog_filter_get_error ( s_state.filter_handle );
        const bool pressed = err
            ? ui_empty_state_ex ( ICON_LC_FUNNEL_X, _("The filter expression is not valid."), err,
                                  _L("Clear Filter##evw_empty_clear"), NULL )
            : ui_empty_state_ex ( ICON_LC_SEARCH, _("No rows match the filter."),
                                  _("Events are hidden by the filter expression, by Show Only Bookmarked or by the recorded categories."),
                                  _L("Clear Filter##evw_empty_clear"), NULL );
        if ( pressed ) {
            s_state.filter_text[0] = '\0';
            s_state.filter_dirty = true;
            s_state.show_only_bookmarked = false;
        }
        ui_test_mark ( "evw.empty_action" );
        return;
    }

    if ( s_state.heatmap_enabled ) {
        evw_render_log_heatmap ( );
    }
    if ( s_state.group_by == EVW_GROUP_NONE ) {
        evw_render_log_chronological ( );
    } else {
        evw_render_log_grouped ( s_state.group_by );
    }
    evw_render_row_context ( );
}


/**
 * @brief Lišta záložky Strip a sbalitelný oddíl barev kategorií.
 *
 * Lišta: Mode ("Fit to window" / "1:1"), Zoom (0,5 až 4; v režimu Fit
 * zakázaný), Show previous frame, Grid, Legend; vpravo číslo snímku
 * a počet nakreslených bodů. Pod lištou oddíl "Strip colors": tlačítko
 * "Reset to defaults" a výběr barvy pro každou kategorii.
 *
 * Vedlejší efekty: mění s_strip_state (režim, zoom, volby a jejich
 * zrcadla pro konfiguraci, barvy kategorií).
 *
 * @param current_screen Číslo zobrazeného snímku.
 * @param drawn_count    Počet bodů nakreslených v minulém snímku okna.
 */
static void evw_render_strip_toolbar ( uint32_t current_screen,
                                        size_t drawn_count )
{
    ui_toolbar_begin ( "evw_strip_toolbar" );

    ui_toolbar_text ( _("Mode") );
    ui_toolbar_item ( );
    const char *mode_items[2] = { _("Fit to window"), _("1:1") };
    int mode_idx = s_strip_state.fit_to_window ? 0 : 1;
    ImGui::SetNextItemWidth ( ui_combo_fit_width ( mode_items, 2 ) );
    if ( ui_combo ( "##evw_strip_mode", &mode_idx, mode_items, 2 ) ) {
        s_strip_state.fit_to_window = ( mode_idx == 0 );
    }

    ui_toolbar_text ( _("Zoom") );
    ui_toolbar_item ( );
    ImGui::SetNextItemWidth ( ui_px ( EVW_ZOOM_W ) );
    /* v režimu "Fit to window" obraz vyplňuje plochu, zoom se nepoužije; dvojklik vrací 1,00x */
    ImGui::BeginDisabled ( s_strip_state.fit_to_window );
    ui_slider_float ( "##evw_strip_zoom", &s_strip_state.zoom, 0.5f, 4.0f, "%.2fx", 1.0f );
    ImGui::EndDisabled ( );
    if ( ImGui::IsItemHovered ( ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled ) ) {
        evw_tooltip_text ( s_strip_state.fit_to_window
            ? _("Switch Mode to '1:1' to enable zoom.  In '1:1' you can also Ctrl+wheel over canvas.")
            : _("Zoom 0.5x..4x.  Ctrl+mouse wheel over canvas = zoom in/out.") );
    }

    ui_toolbar_item ( );
    if ( ui_checkbox ( _L("Show previous frame##evw_strip_prev"), &s_strip_state.show_previous_frame ) ) {
        s_strip_state.cfg_show_previous_frame = s_strip_state.show_previous_frame ? 1u : 0u;
    }
    ui_toolbar_item ( );
    if ( ui_checkbox ( _L("Grid##evw_strip_grid"), &s_strip_state.show_grid ) ) {
        s_strip_state.cfg_show_grid = s_strip_state.show_grid ? 1u : 0u;
    }
    ui_toolbar_item ( );
    if ( ui_checkbox ( _L("Legend##evw_strip_legend"), &s_strip_state.show_legend ) ) {
        s_strip_state.cfg_show_legend = s_strip_state.show_legend ? 1u : 0u;
    }

    ui_toolbar_right ( );
    char info[ 96 ];
    snprintf ( info, sizeof ( info ), _("Frame: %u  Events drawn: %zu"), (unsigned) current_screen, drawn_count );
    ui_toolbar_text ( info );
    ui_toolbar_end ( );

    /* barvy kategorií (sdílené s podkladem řádků tabulky Log a s histogramem) */
    if ( ImGui::CollapsingHeader ( _L("Strip colors##evw_strip_colors_hdr"),
                                    s_strip_state.show_colors ? ImGuiTreeNodeFlags_DefaultOpen : 0 ) ) {
        if ( ui_button ( _L("Reset to defaults##evw_strip_colors_reset"), UI_BUTTON_DEFAULT ) ) {
            for ( int i = 0; i < (int) EVENTLOG_CAT_COUNT; i++ ) {
                s_strip_state.category_colors[i] = s_default_category_colors[i];
            }
        }
        ui_tooltip ( _("Restore all Strip colors to default Mesen-inspired scheme.") );
        ImGui::Separator ( );
        ImGui::Columns ( 4, "##evw_strip_color_cols", false );
        for ( int i = 0; i < (int) EVENTLOG_CAT_COUNT; i++ ) {
            const char *name = eventlog_filter_cat_to_name ( (uint8_t) i );
            if ( !name ) name = "?";

            /* ColorEdit3 pracuje s float[3]; převod z ImU32 a zpět */
            ImU32 col_u32 = s_strip_state.category_colors[i];
            float col_f[3];
            col_f[0] = ( ( col_u32       ) & 0xFF ) / 255.0f;
            col_f[1] = ( ( col_u32 >>  8 ) & 0xFF ) / 255.0f;
            col_f[2] = ( ( col_u32 >> 16 ) & 0xFF ) / 255.0f;

            char id[64];
            snprintf ( id, sizeof ( id ), "%s##evw_strip_color_%d", name, i );
            if ( ImGui::ColorEdit3 ( id, col_f,
                                      ImGuiColorEditFlags_NoInputs
                                      | ImGuiColorEditFlags_NoLabel
                                      | ImGuiColorEditFlags_AlphaPreview ) ) {
                uint32_t r = (uint32_t) ( col_f[0] * 255.0f + 0.5f );
                uint32_t g = (uint32_t) ( col_f[1] * 255.0f + 0.5f );
                uint32_t b = (uint32_t) ( col_f[2] * 255.0f + 0.5f );
                if ( r > 255 ) r = 255;
                if ( g > 255 ) g = 255;
                if ( b > 255 ) b = 255;
                s_strip_state.category_colors[i] = IM_COL32 ( r, g, b, 255 );
            }
            ImGui::SameLine ( );
            ImGui::TextUnformatted ( name );
            ImGui::NextColumn ( );
        }
        ImGui::Columns ( 1 );
    }
}

/**
 * @brief Hit-test lineárním scanem nad @c s_strip_drawn cache.
 *
 * Pro každý vykreslený bod změří euklidovskou vzdálenost @c mouse_pos
 * od jeho středu. Vrátí @c event_idx prvního bodu, kde @c distance
 * <= @c radius + @c EVW_STRIP_HIT_SLACK_PX. Pokud žádný bod nesedí,
 * vrátí @c -1.
 *
 * Komplexita: O(N) kde N = počet vykreslených bodů v posledním framu
 * (typicky <2000 pro běžný HW emulator). Pro N < 10000 je scan pod
 * 0.5 ms na běžném CPU - grid binning přidá až pokud profiling ukáže
 * jako bottleneck.
 *
 * @param mouse_pos  Absolutní pozice myši v ImGui screen space.
 * @return Index eventu v ringu, nebo @c -1 pokud žádný bod není v hit
 *         radius pod kurzorem.
 */
#define EVW_STRIP_HIT_SLACK_PX  2.0f    /**< Tolerance hit-testu nad
                                            kreslený radius (= jemné
                                            kulaté body se chytí i mírně
                                            mimo střed). */

static int64_t evw_strip_hit_test ( ImVec2 mouse_pos )
{
    int64_t hit = -1;
    float best_dist2 = 1e9f;
    const size_t n = s_strip_drawn.size ( );
    for ( size_t i = 0; i < n; i++ ) {
        const st_EVW_STRIP_DRAWN &d = s_strip_drawn[i];
        const float dx = mouse_pos.x - d.screen_x;
        const float dy = mouse_pos.y - d.screen_y;
        const float dist2 = dx * dx + dy * dy;
        const float tol = d.radius + EVW_STRIP_HIT_SLACK_PX;
        if ( dist2 <= tol * tol && dist2 < best_dist2 ) {
            best_dist2 = dist2;
            hit = (int64_t) d.event_idx;
        }
    }
    return hit;
}


/**
 * @brief Vykreslí Strip canvas tooltip s detaily eventu.
 *
 * Layout:
 *   0. (volitelně) "(previous frame)" indikátor + separator, pokud event
 *      pochází z předchozího framu (Commit 12 "Show previous frame").
 *   1. Frame / Pxclk / Sline / Px / PC.
 *   2. Kategorie + subtype (textový label, ne číslo).
 *   3. Decoded detail (= @c evw_format_detail výstup).
 *
 * Reuse formátovacích helperů z Vlny 1 Log tabu (= konzistence labelů).
 *
 * @param e               Pointer na event (nesmí být @c NULL).
 * @param from_prev_frame @c true = event je z předchozího framu (zobrazí
 *                        se hlavička "(previous frame)"). @c false = z
 *                        aktuálního.
 */
static void evw_render_strip_tooltip ( const st_EVENTLOG_EVENT *e,
                                        bool from_prev_frame )
{
    if ( !e ) return;

    uint32_t sline = 0, px = 0;
    evw_decode_raster ( e->pxclk_in_screen, &sline, &px );

    const char *cat_name = eventlog_filter_cat_to_name ( e->category );
    if ( !cat_name ) cat_name = "?";

    char sub_label[16];
    evw_format_subtype ( e->category, e->subtype, sub_label,
                          sizeof ( sub_label ) );

    /* Vlna 3 Commit 22: plný popis (= tooltip čtenář nemá hover nad Sub
     * buňkou jako v Log tabu, proto plný text přímo). Pokud short ==
     * full nebo full začíná na short, vynecháme redundanci. */
    char sub_full[ 96 ];
    evw_format_subtype_full ( e->category, e->subtype,
                               sub_full, sizeof ( sub_full ) );

    char detail[128];
    evw_format_detail ( e, detail, sizeof ( detail ) );

    /* písmo a zalamování se vyjmou před EndTooltip() (UiTooltipScope) */
    UiTooltipScope tip;
    if ( !tip ) return;
    if ( from_prev_frame ) {
        ImGui::TextDisabled ( "%s", _("(previous frame)") );
        ImGui::Separator ( );
    }
    /* popisky jsou jména sloupců tabulky Log (stejné překlady) */
    ImGui::Text ( "%s: %llu", _("Pxclk"), (unsigned long long) e->pxclk_total );
    ImGui::Text ( "%s: %u  %s: %u  %s: %u",
                  _("Frame"), (unsigned) e->screens_total,
                  _("Line"), (unsigned) sline, _("Px"), (unsigned) px );
    ImGui::Text ( "%s: 0x%04X", _("PC"), (unsigned) e->pc );
    ImGui::Separator ( );
    ImGui::Text ( "%s: %s", _("Category"), cat_name );
    /* Krátká zkratka + plný popis v závorkách - kontext pro uživatele,
     * který si zatím nepamatuje všechny zkratky. */
    if ( strcmp ( sub_label, sub_full ) == 0 ) {
        ImGui::Text ( "%s: %s", _("Sub"), sub_label );
    } else {
        ImGui::Text ( "%s: %s  (%s)", _("Sub"), sub_label, sub_full );
    }
    ImGui::Separator ( );
    ImGui::TextUnformatted ( detail );
}


/**
 * @brief Kontextová nabídka bodu na záložce Strip.
 *
 * Položky: "Pause emu + show in disasm", "Pause emu here", "Bookmark this
 * event" / "Remove bookmark", "Show in Log tab" (vybere událost v tabulce
 * Log, posune na ni a přepne záložku), "Copy event".
 *
 * @param e         Událost bodu; NULL = nic.
 * @param event_idx Index události v ringu v tomto snímku.
 */
static void evw_render_strip_popup ( const st_EVENTLOG_EVENT *e,
                                       size_t event_idx )
{
    if ( !e ) return;

    if ( ImGui::BeginPopup ( "##evw_strip_ctx" ) ) {
        if ( ImGui::MenuItem ( _L("Pause emu + show in disasm###evw_strip_ctx_pause_disasm") ) ) {
            evw_click_pause ( e, true );
        }
        if ( ImGui::MenuItem ( _L("Pause emu here###evw_strip_ctx_pause_here") ) ) {
            evw_click_pause ( e, false );
        }

        ImGui::Separator ( );

        /* popisek podle toho, zda událost záložku má */
        {
            const bool is_bm = evw_bookmark_contains (
                e->screens_total, e->pxclk_in_screen );
            if ( !is_bm ) {
                if ( ImGui::MenuItem ( _L("Bookmark this event##evw_strip_ctx_bookmark") ) ) {
                    evw_bookmark_toggle ( e->screens_total,
                                           e->pxclk_in_screen );
                }
            } else {
                if ( ImGui::MenuItem ( _L("Remove bookmark##evw_strip_ctx_unbookmark") ) ) {
                    evw_bookmark_toggle ( e->screens_total,
                                           e->pxclk_in_screen );
                }
            }
        }

        ImGui::Separator ( );

        if ( ImGui::MenuItem ( _L("Show in Log tab##evw_strip_ctx_log") ) ) {
            evw_show_in_log ( evw_index_to_seq ( event_idx, s_ring.end_seq, s_ring.count ) );
        }

        ImGui::Separator ( );

        if ( ImGui::MenuItem ( _L("Copy event##evw_ctx_copy") ) ) {
            evw_copy_event ( e );
        }

        ImGui::EndPopup ( );
    }
}

/**
 * @brief Vykreslí overlay - bílý obrys viditelné display area + šedý obrys
 *        aktivní pixel oblasti (canvas) v logical Strip souřadnicích.
 *
 * Display area = (0, 0) - (VIDEO_BEAM_DISPLAY_LAST_COLUMN, VIDEO_BEAM_DISPLAY_LAST_ROW)
 * = viditelná část obrazu včetně borderu. Pro MZ-800 (0, 0)-(927, 287).
 *
 * Canvas (active pixel area) = (VIDEO_BEAM_CANVAS_FIRST_COLUMN,
 * VIDEO_BEAM_CANVAS_FIRST_ROW) - (VIDEO_BEAM_CANVAS_LAST_COLUMN,
 * VIDEO_BEAM_CANVAS_LAST_ROW). Pro MZ-800 (154, 46)-(793, 245) = 640x200.
 *
 * Rendering pořadí: pozadí canvasu (čisté logical screen) je už vykreslen
 * v evw_render_strip_tab. Overlay rect = tenké rámečky na top, takže
 * nepřebijí kreslené body (alpha < 255).
 *
 * @param dl              ImDrawList (= canvas drawlist).
 * @param canvas_origin   Absolutní screen pozice (0,0) logical canvasu.
 * @param scale_x         Logical px -> screen px škálování (X).
 * @param scale_y         Logical px -> screen px škálování (Y).
 */
static void evw_render_strip_visible_canvas_overlay ( ImDrawList *dl,
                                                       ImVec2 canvas_origin,
                                                       float scale_x,
                                                       float scale_y )
{
    if ( !dl ) return;

    /* Display area (= visible incl. border) - tenký bílý polotransparentní
     * rámeček. Začátek (0,0) = canvas_origin. */
    const ImVec2 disp_min ( canvas_origin.x,
                            canvas_origin.y );
    const ImVec2 disp_max (
        canvas_origin.x + (float) ( VIDEO_BEAM_DISPLAY_LAST_COLUMN + 1 ) * scale_x,
        canvas_origin.y + (float) ( VIDEO_BEAM_DISPLAY_LAST_ROW    + 1 ) * scale_y );
    dl->AddRect ( disp_min, disp_max,
                   IM_COL32 ( 255, 255, 255, 128 ),
                   0.0f, 1.0f);

    /* Canvas (= active pixel area, bez borderu) - světle šedý
     * polotransparentní rámeček, menší a uvnitř display. */
    const ImVec2 cv_min (
        canvas_origin.x + (float) VIDEO_BEAM_CANVAS_FIRST_COLUMN * scale_x,
        canvas_origin.y + (float) VIDEO_BEAM_CANVAS_FIRST_ROW    * scale_y );
    const ImVec2 cv_max (
        canvas_origin.x + (float) ( VIDEO_BEAM_CANVAS_LAST_COLUMN + 1 ) * scale_x,
        canvas_origin.y + (float) ( VIDEO_BEAM_CANVAS_LAST_ROW    + 1 ) * scale_y );
    dl->AddRect ( cv_min, cv_max,
                   IM_COL32 ( 180, 180, 180, 96 ),
                   0.0f, 1.0f);
}


/**
 * @brief Vykreslí grid lines (= mřížku) v logical Strip souřadnicích.
 *
 * Sekundární grid: vertikální čáry každých @c GRID_STEP_X_SEC = 64 px,
 * horizontální každých @c GRID_STEP_Y_SEC = 32 sline. Barva
 * @c IM_COL32(100,100,100,80) = velmi jemný šedý.
 *
 * Primární grid: zvýrazněné čáry každých @c GRID_STEP_X_PRI = 256 px,
 * horizontální každých @c GRID_STEP_Y_PRI = 128 sline. Barva
 * @c IM_COL32(140,140,140,140) = sytější odstín pro hlavní orientaci.
 *
 * Linie se kreslí jen v rozsahu [0, VIDEO_SCREEN_WIDTH-1] x
 * [0, VIDEO_SCREEN_HEIGHT-1] - mimo screen je blanking, kde se eventy
 * nezobrazují.
 *
 * @param dl             ImDrawList canvas drawlistu.
 * @param canvas_origin  Absolutní screen pozice (0,0) logical canvasu.
 * @param scale_x        Logical -> screen px škálování (X).
 * @param scale_y        Logical -> screen px škálování (Y).
 */
static void evw_render_strip_grid ( ImDrawList *dl,
                                     ImVec2 canvas_origin,
                                     float scale_x,
                                     float scale_y )
{
    if ( !dl ) return;

    /* Hranice gridu v logical souřadnicích (= 0..SCREEN_WIDTH/HEIGHT). */
    const float full_w = (float) VIDEO_SCREEN_WIDTH  * scale_x;
    const float full_h = (float) VIDEO_SCREEN_HEIGHT * scale_y;

    const int GRID_STEP_X_SEC = 64;
    const int GRID_STEP_Y_SEC = 32;
    const int GRID_STEP_X_PRI = 256;
    const int GRID_STEP_Y_PRI = 128;

    const ImU32 col_sec = IM_COL32 ( 100, 100, 100,  80 );
    const ImU32 col_pri = IM_COL32 ( 140, 140, 140, 140 );

    /* Vertikální čáry (cols). Primární test bere přednost = jedna čára
     * jeden render (jinak by primary linka byla překreslena secondary). */
    for ( int x = GRID_STEP_X_SEC; x < (int) VIDEO_SCREEN_WIDTH;
          x += GRID_STEP_X_SEC ) {
        const bool primary = ( ( x % GRID_STEP_X_PRI ) == 0 );
        const float sx = canvas_origin.x + (float) x * scale_x;
        dl->AddLine ( ImVec2 ( sx, canvas_origin.y ),
                       ImVec2 ( sx, canvas_origin.y + full_h ),
                       primary ? col_pri : col_sec, 1.0f );
    }

    /* Horizontální čáry (rows). */
    for ( int y = GRID_STEP_Y_SEC; y < (int) VIDEO_SCREEN_HEIGHT;
          y += GRID_STEP_Y_SEC ) {
        const bool primary = ( ( y % GRID_STEP_Y_PRI ) == 0 );
        const float sy = canvas_origin.y + (float) y * scale_y;
        dl->AddLine ( ImVec2 ( canvas_origin.x,           sy ),
                       ImVec2 ( canvas_origin.x + full_w, sy ),
                       primary ? col_pri : col_sec, 1.0f );
    }

    (void) full_w; /* Variable used by horizontal lines only - keep
                     definition for readability. */
}


/**
 * @brief Vykreslí scanline cursor - cross-hair na aktuální beam pozici.
 *
 * Beam pozice se čte přes thread-safe accessory:
 *   - @c tlog_common_get_screens_total() = aktuální screen number (unused
 *     tady - cursor patří k zobrazenému canvasu, nemusí být per-screen
 *     gated).
 *   - @c tlog_common_get_pxclk_in_screen() = pxclk pozice 0..SCREEN_TICKS-1
 *     uvnitř právě skenovaného framu.
 *
 * Z @c pxclk_in_screen dekódujeme (sline, px) přes @c evw_decode_raster.
 * Vykreslí se tenká vertikální čára na @c px (= "v tomto pixelu právě
 * teď beam") a horizontální na @c sline (= "tento řádek právě teď
 * beam"). Žlutá barva s alpha 200 pro dobrý kontrast nad tmavým canvasem.
 *
 * Label "sline=N px=M" se renderuje vedle průsečíku malým textem.
 *
 * Cursor se kreslí vždy (= "kde se právě teď řeže obraz" - užitečné i bez
 * pauzy). Pokud je emu pauznutý (@c EMULATOR_TEST_PAUSED), pozice stojí
 * a uživatel vidí přesné místo, kam emu dorazil.
 *
 * @param dl             ImDrawList canvas drawlistu.
 * @param canvas_origin  Absolutní screen pozice (0,0) logical canvasu.
 * @param scale_x        Logical -> screen px škálování (X).
 * @param scale_y        Logical -> screen px škálování (Y).
 */
static void evw_render_strip_scanline_cursor ( ImDrawList *dl,
                                                ImVec2 canvas_origin,
                                                float scale_x,
                                                float scale_y )
{
    if ( !dl ) return;

    /* Pxclk pozice v aktuálním framu. Hot-path emu vlákno průběžně mění
     * g_gdg.beam_row + g_gdg.total_elapsed.ticks; tlog_common_*
     * accessor čte stejný field, žádný extra lock - krátký data race
     * vůči concurrent update je akceptovatelný (cursor blikne max o 1
     * frame nesprávně, irrelevantní). */
    const uint32_t pxclk_in_screen = tlog_common_get_pxclk_in_screen ( );

    uint32_t sline = 0, px = 0;
    evw_decode_raster ( pxclk_in_screen, &sline, &px );

    /* Defensive clip - pxclk_in_screen by se měl pohybovat v rozsahu
     * 0..VIDEO_SCREEN_TICKS-1 (= sline 0..SCREEN_HEIGHT-1), ale guard
     * proti corner case bezprostředně po reset / před prvním screen
     * done. */
    if ( sline >= (uint32_t) VIDEO_SCREEN_HEIGHT ) sline = VIDEO_SCREEN_HEIGHT - 1;
    if ( px    >= (uint32_t) VIDEO_SCREEN_WIDTH  ) px    = VIDEO_SCREEN_WIDTH  - 1;

    const float sx_full = (float) VIDEO_SCREEN_WIDTH  * scale_x;
    const float sy_full = (float) VIDEO_SCREEN_HEIGHT * scale_y;

    const float cx = canvas_origin.x + (float) px    * scale_x;
    const float cy = canvas_origin.y + (float) sline * scale_y;

    /* Cross-hair = žlutá s alpha 200. Tenká 1 px tloušťka aby cursor
     * nepřekryl příliš mnoho bodů pod sebou. */
    const ImU32 col = IM_COL32 ( 255, 220, 0, 200 );

    /* Vertikální čára (= aktuální pixel column). */
    dl->AddLine ( ImVec2 ( cx, canvas_origin.y ),
                   ImVec2 ( cx, canvas_origin.y + sy_full ),
                   col, 1.0f );
    /* Horizontální čára (= aktuální scanline). */
    dl->AddLine ( ImVec2 ( canvas_origin.x,           cy ),
                   ImVec2 ( canvas_origin.x + sx_full, cy ),
                   col, 1.0f );

    /* Label "sline=N px=M" - malý text vedle průsečíku. Pokud by label
     * uplýtnul mimo canvas (kurzor blízko pravého/dolního okraje),
     * posun do druhého kvadrantu. */
    char label[48];
    snprintf ( label, sizeof ( label ), "sline=%u px=%u",
               (unsigned) sline, (unsigned) px );

    const ImVec2 text_size = ImGui::CalcTextSize ( label );
    float lx = cx + ui_px(2.0f);
    float ly = cy + ui_px(1.0f);
    if ( lx + text_size.x > canvas_origin.x + sx_full ) {
        lx = cx - text_size.x - ui_px(2.0f);
    }
    if ( ly + text_size.y > canvas_origin.y + sy_full ) {
        ly = cy - text_size.y - ui_px(1.0f);
    }
    /* Stín pro čitelnost nad tmavým + barevným pozadím. */
    dl->AddText ( ImVec2 ( lx + 1.0f, ly + 1.0f ),
                   IM_COL32 ( 0, 0, 0, 200 ), label );
    dl->AddText ( ImVec2 ( lx, ly ), col, label );
}


/**
 * @brief Vykreslí legendu (= per-kategorie color key) pod canvasem.
 *
 * Renderuje se jako collapsible sekce stejným patternem jako "Strip
 * colors" - umístění na konci Strip tabu (= po canvasu). Zobrazí pouze
 * kategorie, které jsou aktuálně viditelné (bit ON v
 * @c g_eventlog_active_mask) - schované kategorie nemají v legendě smysl.
 *
 * Layout: 4 sloupce, v každé buňce barevný čtvereček (12x12 px
 * @c AddRectFilled přes @c ImDrawList) + jméno kategorie. Stejný styl
 * jako Categories sekce v hlavním toolbaru pro UX konzistenci.
 */
static void evw_render_strip_legend ( void )
{
    if ( !ImGui::CollapsingHeader ( _L("Legend##evw_strip_legend_hdr"),
                                     ImGuiTreeNodeFlags_DefaultOpen ) ) {
        return;
    }

    /* Vysvětlení velikostí bodů - každý řádek symbol + popisek
     * (= user vidí "tečka v této velikosti znamená X"). */
    ImGui::TextDisabled ( "%s", _("Dot size = subtype priority:") );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    const float text_h = ImGui::GetTextLineHeight ( );
    struct {
        float radius;
        const char *label;
        const char *cats;
    } size_legend[] = {
        { 4.0f, N_("large"),  N_("BP_FIRE, USER_MARK (debug markers)") },
        { 3.0f, N_("medium"), N_("IRQ_ACK_IM2 (IM 2 dispatch)") },
        { 2.5f, N_("normal"), N_("CPU_INT, CPU_CTRL (IM/IFF + HALT/RST)") },
        { 1.5f, N_("small"),  N_("default (most HW events)") },
        { 1.0f, N_("tiny"),   N_("GDG_VIDEO (HBLN/HS edges, dense)") },
    };
    const int n_size_rows = (int) ( sizeof ( size_legend ) / sizeof ( size_legend[0] ) );
    for ( int s = 0; s < n_size_rows; s++ ) {
        ImVec2 p = ImGui::GetCursorScreenPos ( );
        float cx = p.x + ui_px(5.0f);
        float cy = p.y + text_h * 0.5f;
        dl->AddCircleFilled ( ImVec2 ( cx, cy ),
                               size_legend[s].radius,
                               IM_COL32 ( 220, 220, 220, 255 ) );
        ImGui::Dummy ( ImVec2 ( ui_px(11.0f), text_h ) );
        ImGui::SameLine ( );
        ImGui::Text ( "%s - %s", _( size_legend[s].label ),
                                   _( size_legend[s].cats ) );
    }

    ImGui::Separator ( );
    ImGui::TextDisabled ( "%s", _("Color = category (visible only):") );

    /* Per-kategorie color key. Nakreslíme kruh skutečné base velikosti
     * (= evw_subtype_radius pro subtype 0) v dané kategorii barvě, takže
     * user vidí jak vypadá konkrétní typ eventu ve Stripu. */
    ImGui::Columns ( 3, "##evw_strip_legend_cols", false );
    for ( int i = 0; i < (int) EVENTLOG_CAT_COUNT; i++ ) {
        /* Pouze viditelné kategorie. */
        if ( !( g_eventlog_active_mask & ( UINT64_C(1) << i ) ) ) continue;

        const char *name = eventlog_filter_cat_to_name ( (uint8_t) i );
        if ( !name ) name = "?";

        /* Kruh ve velikosti default subtype 0 - reprezentuje "typický
         * bod této kategorie na Stripu". */
        const float radius = evw_subtype_radius ( (uint8_t) i, 0u );
        ImVec2 p = ImGui::GetCursorScreenPos ( );
        float cx = p.x + ui_px(5.0f);
        float cy = p.y + text_h * 0.5f;
        dl->AddCircleFilled ( ImVec2 ( cx, cy ), radius,
                               s_strip_state.category_colors[i] );

        ImGui::Dummy ( ImVec2 ( ui_px(11.0f), text_h ) );
        ImGui::SameLine ( );
        ImGui::TextUnformatted ( name );

        ImGui::NextColumn ( );
    }
    ImGui::Columns ( 1 );
}


/**
 * @brief Vykreslí Strip tab - 2D canvas s body per-event.
 *
 * Render pipeline:
 *   1. Lazy init Strip state (defaulty colors + mode).
 *   2. Zjisti aktuální frame number (@c g_gdg.total_elapsed.screens).
 *   3. Spočítej canvas dimenze (logické = VIDEO_SCREEN_WIDTH x HEIGHT,
 *      fyzické = logical * scale).
 *   4. Vykresli rámec canvasu (= tmavé pozadí pro kontrast bodů).
 *   5. Iteruj eventy v ringu; pro každý s @c screens_total ==
 *      current_screen + per-kategorie visibility on + filter match
 *      kresli @c AddCircleFilled na (px, sline) pozici.
 *   6. Toolbar zobrazí drawn_count.
 *
 * Implementační rozhodnutí:
 *   - Per-frame ring iteration je O(N), nikoliv O(N) per pixel - na
 *     50000 eventech max ~10000 v jednom frame, ImDrawList zvládá.
 *   - @c AddCircleFilled má vyšší overhead než @c AddRectFilled, ale
 *     vizuálně lepší. Switch je triviální pokud se ukáže perf problém.
 *   - Aspect ratio v "Fit to window" se škáluje proporcionálně podle
 *     menší dimenze regionu (= celý frame se vejde se zachovaným ratio).
 *   - "1:1" mode obalí canvas do ChildWindow se scrollbars, aby šel
 *     prohlížet i full-size 1136x312 frame na malém okně.
 *
 * @note Hit-test, hover tooltip, single / double / right click handling
 *       přibyly v Commit 11 (Vlna 2). Hit-test je lineární scan nad
 *       per-frame draw cache @c s_strip_drawn (= O(N), pro typický
 *       <2000 visible events <0.5 ms). InvisibleButton overlayed přes
 *       celý canvas slouží jako hit region pro ImGui hover/click queries.
 */
static void evw_render_strip_tab ( void )
{
    evw_init_strip_state_once ( );

    /* Logické dimenze canvasu - per-arch (VIDEO_SCREEN_WIDTH/HEIGHT
     * makra rezolvují podle compile-time MZARCH + PAL/NTSC variant). */
    const float logical_w = (float) VIDEO_SCREEN_WIDTH;
    const float logical_h = (float) VIDEO_SCREEN_HEIGHT;

    /* Toolbar. Drawn count je z PŘEDCHOZÍHO renderu (= cached v static)
     * aby uživatel nemusel čekat na další frame na update; pro hodnotu
     * tohoto framu by se musel toolbar renderovat AŽ po canvasu, což
     * by rozbilo layout (toolbar nad canvasem). */
    static size_t s_last_drawn = 0;
    const uint32_t current_screen = evw_get_current_screen ( );
    evw_render_strip_toolbar ( current_screen, s_last_drawn );

    /* Legenda (= per-kategorie color/size key). Renderujeme PŘED
     * canvasem aby zabrala vlastní prostor v layoutu; canvas níže
     * vezme jen zbývající ContentRegion. Kdyby byla po EndChild,
     * canvas BeginChild s ImVec2(0, 0) by zabral celý zbytek a
     * legenda by spadla pod viewport (= scrollbar Events okna).
     * Toggle z toolbaru (default OFF). */
    if ( s_strip_state.show_legend ) {
        evw_render_strip_legend ( );
    }

    /* Wrap do ChildWindow.
     *  - "1:1" mode má scrollbars zapnuté (= canvas > avail je běžné).
     *  - "Fit to window" má scrollbars i borders vypnuté (= canvas má
     *    být přesně vnitřní region; border/scrollbar reservation by
     *    canvas posunuly přes hranice + projevily by se vertikálním
     *    scrollerem i v Fit režimu). */
    ImGuiWindowFlags child_flags = ImGuiWindowFlags_NoScrollbar;
    ImGuiChildFlags  child_extras = 0;
    if ( !s_strip_state.fit_to_window ) {
        child_flags = ImGuiWindowFlags_HorizontalScrollbar;
        child_extras = ImGuiChildFlags_Borders;
    }
    ImGui::BeginChild ( "##evw_strip_child", ImVec2 ( 0, 0 ),
                         child_extras, child_flags );

    /* Compute canvas physical size UVNITŘ BeginChild - GetContentRegionAvail
     * tady reflektuje skutečný vnitřní prostor child window (= ne včetně
     * border/scrollbar padding rodiče, který způsoboval že canvas v Fit
     * režimu přesahoval o pár pixelů → vertikální scroll). */
    ImVec2 avail = ImGui::GetContentRegionAvail ( );
    if ( avail.x < 50.0f ) avail.x = 50.0f;
    if ( avail.y < 30.0f ) avail.y = 30.0f;

    float scale_x = 1.0f;
    float scale_y = 1.0f;

    if ( s_strip_state.fit_to_window ) {
        /* "Fit to window" = vyplnit celý vnitřní region NEZÁVISLE na
         * aspect ratio. Canvas má aspect 1136:312 (~3.64:1), aspect-
         * preserving fit by nechával velké prázdné pásy. Pro Strip view
         * jsou (px, sline) abstraktní souřadnice eventu, ne pixel-perfect
         * render obrazu - distortion nemění význam, zaplnění je
         * intuitivnější UX. User chce přesný aspect → "1:1" mode. */
        scale_x = avail.x / logical_w;
        scale_y = avail.y / logical_h;
    } else {
        /* 1:1 mode - logický px = fyzický px (* zoom). */
        scale_x = 1.0f * s_strip_state.zoom;
        scale_y = 1.0f * s_strip_state.zoom;
    }

    const float canvas_w = logical_w * scale_x;
    const float canvas_h = logical_h * scale_y;

    /* Ctrl+wheel zoom nad canvasem (jen v 1:1 mode). */
    if ( !s_strip_state.fit_to_window
         && ImGui::IsWindowHovered ( ) ) {
        ImGuiIO &io = ImGui::GetIO ( );
        if ( io.KeyCtrl && io.MouseWheel != 0.0f ) {
            float new_zoom = s_strip_state.zoom * ( 1.0f + io.MouseWheel * 0.1f );
            if ( new_zoom < 0.5f ) new_zoom = 0.5f;
            if ( new_zoom > 4.0f ) new_zoom = 4.0f;
            s_strip_state.zoom = new_zoom;
        }
    }

    /* Tmavé pozadí canvasu pro kontrast s body. */
    ImVec2 canvas_origin = ImGui::GetCursorScreenPos ( );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    dl->AddRectFilled ( canvas_origin,
                         ImVec2 ( canvas_origin.x + canvas_w,
                                  canvas_origin.y + canvas_h ),
                         IM_COL32 ( 16, 16, 24, 255 ) );
    dl->AddRect ( canvas_origin,
                   ImVec2 ( canvas_origin.x + canvas_w,
                            canvas_origin.y + canvas_h ),
                   IM_COL32 ( 80, 80, 96, 255 ) );

    /* Grid lines (= pod overlays / event body). Toggle z toolbaru. */
    if ( s_strip_state.show_grid ) {
        evw_render_strip_grid ( dl, canvas_origin, scale_x, scale_y );
    }

    /* Visible display area + active canvas rect overlay - tenké obrysy
     * pomáhají uživateli zorientovat se kde je border vs pixel area. */
    evw_render_strip_visible_canvas_overlay ( dl, canvas_origin,
                                                scale_x, scale_y );

    /* Reset draw cache (= per-frame populace). Capacity se neuvolňuje,
     * další framy reuse buffer. */
    s_strip_drawn.clear ( );

    /* Previous frame number pro double buffer overlay (Commit 12).
     * UINT32_MAX = sentinel "žádný previous frame" pro current_screen==0,
     * kdy by current-1 wraplo na 0xFFFFFFFF a omylem matchovalo
     * eventy z extrémních screens_total hodnot. */
    const uint32_t prev_screen = ( current_screen > 0 )
                                   ? ( current_screen - 1 )
                                   : UINT32_MAX;

    /* Iteruj ring a kresli body z aktuálního (+ volitelně předchozího) framu. */
    size_t drawn = 0;
    const size_t total = eventlog_get_count ( );
    /* Temporal filter ctx (Vlna 4 Commit 26) - reference scope je celý ring,
     * ne jen aktuální frame (= před(N) může najít reference v předchozím
     * snímku). */
    st_EVENTLOG_FILTER_CTX flt_ctx;
    flt_ctx.events = NULL;
    flt_ctx.count  = total;
    for ( size_t i = 0; i < total; i++ ) {
        const st_EVENTLOG_EVENT *e = eventlog_get_event ( i );
        if ( !e ) continue;

        /* Per-frame filter - current + volitelně previous (Commit 12). */
        const bool is_current  = ( e->screens_total == current_screen );
        const bool is_previous = s_strip_state.show_previous_frame
                                  && ( e->screens_total == prev_screen );
        if ( !is_current && !is_previous ) continue;

        /* Per-kategorie visibility (sdílené s Log tab). */
        if ( !( g_eventlog_active_mask
                & ( UINT64_C(1) << e->category ) ) ) continue;

        /* Filter expression match (sdílené s Log tab). */
        if ( !eventlog_filter_match_ctx ( s_state.filter_handle, e, &flt_ctx ) ) continue;

        /* "Show only ★" override (Commit 14) - viz Log tab. */
        if ( s_state.show_only_bookmarked
             && !evw_bookmark_contains ( e->screens_total,
                                          e->pxclk_in_screen ) ) {
            continue;
        }

        uint32_t sline = 0, px = 0;
        evw_decode_raster ( e->pxclk_in_screen, &sline, &px );

        /* Safety: pxclk_in_screen by neměl překročit screen dimenze,
         * ale defensive clip aby out-of-bounds bod neuteklo ven. */
        if ( sline >= (uint32_t) VIDEO_SCREEN_HEIGHT ) continue;
        if ( px    >= (uint32_t) VIDEO_SCREEN_WIDTH  ) continue;

        ImVec2 pos = ImVec2 (
            canvas_origin.x + (float) px    * scale_x,
            canvas_origin.y + (float) sline * scale_y );
        ImU32 color = evw_category_color ( e->category );
        /* Radius škálujeme společně s canvas scale = body rostou
         * proporcionálně se zoomem. Min 1.0 (= subpixel by zmizel),
         * max 8.0 (= velký bod by zaplavil obraz). Scale faktor
         * = průměr scale_x/scale_y (= aspect ratio je zachován ve
         * "Fit to window" + "1:1" modech). */
        float scale_factor = ( scale_x + scale_y ) * 0.5f;
        float radius = evw_subtype_radius ( e->category, e->subtype )
                       * scale_factor;
        if ( radius < 1.0f ) radius = 1.0f;
        if ( radius > 8.0f ) radius = 8.0f;

        /* Previous frame = "ghost" overlay - alpha / 2 (= zachová odstín,
         * sníží viditelnost aby current dominoval). IM_COL32 layout je
         * ABGR (= alpha v top byte). */
        if ( is_previous ) {
            uint32_t a = ( color >> IM_COL32_A_SHIFT ) & 0xFFu;
            a = ( a >> 1 );
            color = ( color & ~( (ImU32) 0xFFu << IM_COL32_A_SHIFT ) )
                    | ( a << IM_COL32_A_SHIFT );
        }

        /* AddCircleFilled - vizuálně lepší než Rect, perf při <10k
         * bodů per frame OK. Pokud benchmark ukáže problém, swap
         * na AddRectFilled (+/- radius / 2 around pos). */
        dl->AddCircleFilled ( pos, radius, color );

        /* Zápis do hit-test cache. */
        st_EVW_STRIP_DRAWN d;
        d.event_idx       = i;
        d.screen_x        = pos.x;
        d.screen_y        = pos.y;
        d.radius          = radius;
        d.from_prev_frame = is_previous;
        s_strip_drawn.push_back ( d );

        drawn++;
    }

    /* Hit region overlay - InvisibleButton přes celý canvas slouží jako
     * ImGui item pro hover / click queries. Cursor je teď za canvasem
     * (= za pozadím rectu), vrátíme ho na origin a InvisibleButton ho
     * zase posune za canvas (= ChildWindow scroll size dorovnán). */
    ImGui::SetCursorScreenPos ( canvas_origin );
    ImGui::InvisibleButton ( "##evw_strip_hit",
                              ImVec2 ( canvas_w, canvas_h ),
                              ImGuiButtonFlags_MouseButtonLeft
                              | ImGuiButtonFlags_MouseButtonRight );

    /* Hit-test pouze pokud kurzor je nad canvas itemem. */
    s_strip_state.hovered_idx = -1;
    if ( ImGui::IsItemHovered ( ) ) {
        const ImVec2 mouse = ImGui::GetIO ( ).MousePos;
        const int64_t hit  = evw_strip_hit_test ( mouse );
        s_strip_state.hovered_idx = hit;

        if ( hit >= 0 ) {
            const st_EVENTLOG_EVENT *he = eventlog_get_event ( (size_t) hit );
            if ( he ) {
                /* from_prev_frame flag dohledáme v draw cache - lineární
                 * scan stejnou metodou jako hit-test (cache je malá). */
                bool hit_from_prev = false;
                for ( const auto &d : s_strip_drawn ) {
                    if ( (int64_t) d.event_idx == hit ) {
                        hit_from_prev = d.from_prev_frame;
                        break;
                    }
                }
                evw_render_strip_tooltip ( he, hit_from_prev );
            }

            /* Single click levým = select highlight. */
            if ( ImGui::IsMouseClicked ( ImGuiMouseButton_Left ) ) {
                s_strip_state.selected_idx = hit;
            }
            /* Double click levým = pause + disasm focus (= shodné s
             * Log tabem double-click UX). */
            if ( ImGui::IsMouseDoubleClicked ( ImGuiMouseButton_Left ) ) {
                if ( he ) {
                    evw_click_pause ( he, true );
                }
            }
            /* Pravý klik = context popup. ImGui rezerva popup pod globálním
             * ID "##evw_strip_ctx" - viz @ref evw_render_strip_popup. */
            if ( ImGui::IsMouseClicked ( ImGuiMouseButton_Right ) ) {
                s_strip_state.popup_idx = hit;
                ImGui::OpenPopup ( "##evw_strip_ctx" );
            }
        } else {
            /* Klik mimo bod = zruš selection (= UX jako file manageru). */
            if ( ImGui::IsMouseClicked ( ImGuiMouseButton_Left ) ) {
                s_strip_state.selected_idx = -1;
            }
        }
    }

    /* Bookmark outline (Commit 14) - žlutý kroužek kolem každého
     * bookmarkovaného bodu. Kreslíme PŘED selected outline aby bílý
     * select highlight přebil žlutou bookmark indikaci u dvojného
     * stavu (bookmarked + selected). */
    if ( !s_bookmarks.empty ( ) ) {
        const ImU32 bm_col = IM_COL32 ( 255, 220, 0, 255 );
        for ( const auto &d : s_strip_drawn ) {
            const st_EVENTLOG_EVENT *be =
                eventlog_get_event ( d.event_idx );
            if ( !be ) continue;
            if ( !evw_bookmark_contains ( be->screens_total,
                                           be->pxclk_in_screen ) ) {
                continue;
            }
            dl->AddCircle ( ImVec2 ( d.screen_x, d.screen_y ),
                             d.radius + 2.0f, bm_col, 0, 1.5f );
        }
    }

    /* Render outline pro selected bod (přes všechny body = na top).
     * Bílý 2px ring kolem středu s radius + 2px = jasně viditelný i pro
     * jemné body (radius 1.0..1.5). */
    if ( s_strip_state.selected_idx >= 0 ) {
        for ( const auto &d : s_strip_drawn ) {
            if ( (int64_t) d.event_idx != s_strip_state.selected_idx ) continue;
            dl->AddCircle ( ImVec2 ( d.screen_x, d.screen_y ),
                             d.radius + 2.0f,
                             IM_COL32 ( 255, 255, 255, 255 ),
                             0, 2.0f );
            break;
        }
    }

    /* Hover indicator - jemný gray ring kolem bodu pod kurzorem, jen
     * pokud není shodný se selected (= výrazný outline by stačil). */
    if ( s_strip_state.hovered_idx >= 0
         && s_strip_state.hovered_idx != s_strip_state.selected_idx ) {
        for ( const auto &d : s_strip_drawn ) {
            if ( (int64_t) d.event_idx != s_strip_state.hovered_idx ) continue;
            dl->AddCircle ( ImVec2 ( d.screen_x, d.screen_y ),
                             d.radius + 2.0f,
                             IM_COL32 ( 180, 180, 180, 200 ),
                             0, 1.0f );
            break;
        }
    }

    /* Scanline cursor (beam cross-hair) - vykreslen nad body a outline
     * (= žluté čáry vidí uživatel nad veškerým obsahem canvasu).
     * Zobrazuje se vždy (= živá pozice beam při běhu, statická při pauze).
     * Side effect žádný, čte přes thread-safe accessory. */
    evw_render_strip_scanline_cursor ( dl, canvas_origin, scale_x, scale_y );

    /* Hotkey Alt+P (pause toggle) je řešen na úrovni
     * event_viewer_window_render() = funguje v obou tabech, ne jen
     * Strip. Viz tam. */

    /* Context popup - rendered always; ImGui sám interně testuje "is
     * open" flag a renderuje obsah jen pokud user OpenPopup zavolal. */
    if ( s_strip_state.popup_idx >= 0 ) {
        const st_EVENTLOG_EVENT *pe =
            eventlog_get_event ( (size_t) s_strip_state.popup_idx );
        if ( pe ) {
            evw_render_strip_popup ( pe, (size_t) s_strip_state.popup_idx );
        }
    }

    ImGui::EndChild ( );

    /* Legenda byla přesunuta NAD canvas (viz výše), aby canvas nezatlačil
     * legendu pod viewport. */

    s_last_drawn = drawn;
}


/**
 * @brief Implementace deklarovaná výše - get current screen number.
 *
 * Commit 12 přechod: čistý accessor @c tlog_common_get_screens_total()
 * (= thin wrapper nad @c g_gdg.total_elapsed.screens) místo
 * heuristiky "screens_total posledního eventu v ringu" z Commit 10.
 * Důvod viz Doxygen forward deklarace - rozlišení current vs prev
 * frame v "Show previous frame" toggle vyžaduje hodnotu nezávislou
 * na obsahu ringu (pauznutý emu uprostřed framu N+1 s posledním
 * eventem ve framu N).
 *
 * Strategie: scan ringu, najdi MAX @c screens_total mezi všemi aktuálně
 * uloženými eventy. Vrátí tento snímek = "snímek z něhož máme nejnovější
 * data".
 *
 * Důvod oproti @c tlog_common_get_screens_total() (= g_gdg counter):
 *  - Když user pauzne emu, @c g_gdg.total_elapsed.screens stojí na N+1
 *    (= další frame začal před pauzou), ale eventy z N+1 ještě nejsou
 *    v ringu (= nebo jsou, ale ne všechny). Render hledá events s
 *    @c screens_total == N+1 a vidí prázdný canvas.
 *  - Scan ringu vrátí to, co user reálně vidí jako "poslední data".
 *
 * Performance: O(N) per UI frame, ale N <= capacity (default 50000) a
 * scan je jen čtení 4 B per event. Při typické load <2000 events/frame
 * je to <100 us. Pokud N velké a UI pomalé, fallback = cache `static
 * uint32_t s_last_max_screen` + aktualizace jen pokud `count` se změnil.
 *
 * Thread safety: per-event čtení screens_total je 32-bit atomic read.
 * Hot-path zapisuje eventlog_record v emu vlákně, UI scan v UI vlákně.
 * Krátký data race vůči concurrent write je akceptovatelný (= max ukáže
 * starší hodnotu o 1 frame, irrelevantní pro live UX).
 */
static uint32_t evw_get_current_screen ( void )
{
    uint32_t max_screen = 0;
    size_t count = eventlog_get_count ( );
    for ( size_t i = 0; i < count; i++ ) {
        const st_EVENTLOG_EVENT *e = eventlog_get_event ( i );
        if ( !e ) continue;
        if ( e->screens_total > max_screen ) max_screen = e->screens_total;
    }
    return max_screen;
}


/* ===========================================================================
 *  Záložka Recording
 * =========================================================================== */

/**
 * @brief Tělo záložky Recording: režim, kapacita ringu a zaznamenávané kategorie.
 *
 * Mode je totéž kombo jako v liště okna. Capacity se píše do pole a platí
 * až po Apply (změna zahodí zaznamenané události; nad neprázdným ringem se
 * okno zeptá). Zaškrtávátka kategorií mění masku ZÁZNAMU v jádře: událost
 * nezaškrtnuté kategorie se vůbec nezapíše (a táž maska ji skrývá i mezi
 * už zaznamenanými). Skrýt kategorii bez zastavení jejího záznamu jde jen
 * filtrem `!cat:`.
 *
 * Vedlejší efekty: příkazy fronty dbgapi (režim, kapacita, maska).
 */
static void evw_render_recording_tab ( void )
{
    if ( s_state.pending_capacity < 0 ) s_state.pending_capacity = (int) g_eventlog_config.capacity;

    const char *labels[] = { _("Mode"), _("Capacity") };
    if ( !ui_form_begin ( "evw_recording", labels, (int) ( sizeof ( labels ) / sizeof ( labels[0] ) ) ) ) return;

    ui_form_section ( _("Mode and capacity") );
    ui_form_row ( _("Mode") );
    ImGui::SetNextItemWidth ( evw_mode_combo_width ( ) );
    evw_render_mode_combo ( "##evw_rec_mode" );

    ui_form_row ( _("Capacity") );
    ImGui::SetNextItemWidth ( ui_px ( EVW_CAPACITY_W ) );
    ImGui::InputInt ( "##evw_cap", &s_state.pending_capacity, 0, 0 );
    if ( !ImGui::IsItemActive ( ) ) {
        /* rozsah se hlídá až po dopsání, aby šlo číslo psát po číslicích */
        if ( s_state.pending_capacity < (int) EVENTLOG_MIN_CAPACITY ) s_state.pending_capacity = (int) EVENTLOG_MIN_CAPACITY;
        if ( s_state.pending_capacity > (int) EVENTLOG_MAX_CAPACITY ) s_state.pending_capacity = (int) EVENTLOG_MAX_CAPACITY;
    }
    ImGui::SameLine ( 0.0f, ui_px ( UI_ROW_GAP ) );
    const bool cap_changed = ( (unsigned) s_state.pending_capacity != g_eventlog_config.capacity );
    ImGui::BeginDisabled ( !cap_changed );
    if ( ui_button ( _L("Apply##evw_cap_apply"), UI_BUTTON_DEFAULT ) ) {
        if ( eventlog_get_count ( ) > 0 ) s_state.confirm_capacity = true;
        else evw_ring_set_capacity ( );
    }
    ImGui::EndDisabled ( );
    {
        char hint[ 200 ];
        snprintf ( hint, sizeof ( hint ), _("%u to %u events. Applying a new capacity discards the recorded events."),
                   (unsigned) EVENTLOG_MIN_CAPACITY, (unsigned) EVENTLOG_MAX_CAPACITY );
        ui_form_hint ( hint );
    }

    ui_form_section ( _("Recorded categories") );
    ui_form_row_wide ( );
    ImGui::AlignTextToFramePadding ( );
    ImGui::TextUnformatted ( _("Unchecked categories are not recorded at all.") );
    const uint64_t mask = g_eventlog_active_mask;
    ImGui::SameLine ( 0.0f, ui_px ( UI_GROUP_GAP ) );
    if ( ui_button ( _L("All##evw_cat_all"), UI_BUTTON_DEFAULT ) ) evw_set_category_mask ( mask | EVW_ALL_CATEGORIES );
    ImGui::SameLine ( 0.0f, ui_px ( UI_ROW_GAP ) );
    if ( ui_button ( _L("None##evw_cat_none"), UI_BUTTON_DEFAULT ) ) evw_set_category_mask ( mask & ~EVW_ALL_CATEGORIES );

    ui_form_row_wide ( );
    if ( ImGui::BeginTable ( "##evw_cat_grid", EVW_CATEGORY_COLUMNS, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings ) ) {
        for ( int i = 0; i < (int) EVENTLOG_CAT_COUNT; i++ ) {
            const char *name = eventlog_filter_cat_to_name ( (uint8_t) i );
            if ( !name ) name = "?";
            ImGui::TableNextColumn ( );
            bool on = ( mask & ( UINT64_C(1) << i ) ) != 0;
            char id[ 64 ];
            /* jméno kategorie je slovo jazyka filtru (cat:jméno), nepřekládá se */
            snprintf ( id, sizeof ( id ), "%s##evw_cat_%d", name, i );
            if ( ui_checkbox ( id, &on ) ) {
                evw_set_category_mask ( on ? ( mask | ( UINT64_C(1) << i ) ) : ( mask & ~( UINT64_C(1) << i ) ) );
            }
            if ( i == 0 ) ui_test_mark ( "evw.cat0" );
        }
        ImGui::EndTable ( );
    }

    ui_form_end ( );
}


/* ===========================================================================
 *  Veřejné API
 * =========================================================================== */

/** @brief Vybraný bod záložky Strip jako pořadové číslo (kreslení plátna pracuje s indexem tohoto snímku). */
static uint64_t s_strip_selected_seq = EVW_SEQ_NONE;
/** @brief Bod záložky Strip, pro který je otevřená kontextová nabídka, jako pořadové číslo. */
static uint64_t s_strip_popup_seq = EVW_SEQ_NONE;
/** @brief Záložka zvolená v naposledy vykresleném snímku okna (en_EVW_TAB). */
static int s_active_tab = EVW_TAB_LOG;


/**
 * @brief Vykreslí záložku Strip s výběrem drženým mezi snímky v pořadových číslech.
 *
 * evw_render_strip_tab() pracuje s indexy ringu platnými jen v jednom
 * snímku (s_strip_state.selected_idx, popup_idx). Před kreslením se do
 * nich převedou uložená pořadová čísla a po kreslení zpět, takže výběr
 * po zaplnění ringu nepřeskakuje na jiné události.
 */
static void evw_render_strip_tab_stable ( void )
{
    s_strip_state.selected_idx = evw_seq_to_index ( s_strip_selected_seq, s_ring.end_seq, s_ring.count );
    s_strip_state.popup_idx = evw_seq_to_index ( s_strip_popup_seq, s_ring.end_seq, s_ring.count );
    evw_render_strip_tab ( );
    s_strip_selected_seq = ( s_strip_state.selected_idx >= 0 )
        ? evw_index_to_seq ( (size_t) s_strip_state.selected_idx, s_ring.end_seq, s_ring.count ) : EVW_SEQ_NONE;
    s_strip_popup_seq = ( s_strip_state.popup_idx >= 0 )
        ? evw_index_to_seq ( (size_t) s_strip_state.popup_idx, s_ring.end_seq, s_ring.count ) : EVW_SEQ_NONE;
}


/**
 * @brief Převezme hodnoty z konfigurace do živého stavu okna (jednou, při prvním vykreslení).
 *
 * Nastaví filtru šíři řádku (VIDEO_SCREEN_WIDTH), zkopíruje uložený text
 * filtru a volby Follow, Color Rows, Group By a Heatmap.
 */
static void evw_apply_cfg_once ( void )
{
    if ( s_screen_width_initialized ) return;
    eventlog_filter_set_screen_width ( (uint32_t) VIDEO_SCREEN_WIDTH );
    s_screen_width_initialized = true;
    if ( s_state.cfg_filter_text && s_state.cfg_filter_text[0] ) {
        g_strlcpy ( s_state.filter_text, s_state.cfg_filter_text, sizeof ( s_state.filter_text ) );
    }
    s_state.filter_dirty = true;
    s_state.follow_tail = ( s_state.cfg_follow_tail != 0u );
    s_state.row_coloring = ( s_state.cfg_row_coloring != 0u );
    {
        unsigned gb = s_state.cfg_group_by;
        if ( gb >= (unsigned) EVW_GROUP_COUNT ) gb = EVW_GROUP_NONE;
        s_state.group_by = (int) gb;
    }
    s_state.heatmap_enabled = ( s_state.cfg_heatmap_enabled != 0u );
    s_state.selected_seq = EVW_SEQ_NONE;
    s_state.want_scroll_seq = EVW_SEQ_NONE;
}


extern "C" void event_viewer_window_request_focus ( void )
{
    s_focus_pending = true;
}


extern "C" void event_viewer_window_render ( bool *p_open )
{
    if ( !p_open ) return;

    /* Viditelnost z INI jednou za běh: hodnotu načte debugger_init() na
     * vlákně emulátoru až po iface_init(), a proto ji uplatní až první
     * snímek po inicializaci debuggeru (volající je v bloku
     * debugger_is_initialized()). Jen otevírá; hrana níže pak ohlásí
     * otevření jádru jako u otevření z nabídky. */
    if ( !s_persisted_applied ) {
        s_persisted_applied = true;
        if ( s_state.cfg_window_open != 0u ) *p_open = true;
    }

    /* Hrana otevření a zavření: ohlásit jádru (režim "While window is open"). */
    const bool opened_now = *p_open && !s_prev_open;
    if ( *p_open != s_prev_open ) {
        eventlog_notify_window_open ( *p_open ? 1 : 0 );
        s_prev_open = *p_open;
        s_state.cfg_window_open = *p_open ? 1u : 0u;
    }

    if ( !*p_open ) return;

    /* Barvy kategorií jsou potřeba i pro tabulku Log a histogram, ne jen pro záložku Strip. */
    evw_init_strip_state_once ( );

    const bool first_render = !s_screen_width_initialized;
    evw_apply_cfg_once ( );

    /* Znovuotevření okna za běhu programu: Follow zapnout a výběr zrušit
     * (okno zavřené po kliknutí na řádek by jinak po otevření stálo se
     * starým výběrem a vypnutým Follow). První otevření po startu bere
     * volbu Follow z konfigurace. */
    if ( opened_now && !first_render ) {
        s_state.selected_seq = EVW_SEQ_NONE;
        s_state.want_scroll_seq = EVW_SEQ_NONE;
        /* ve skupinách Follow nemá smysl (evw_set_group_by()) */
        s_state.follow_tail = ( s_state.group_by == EVW_GROUP_NONE );
    }

    if ( s_focus_pending ) {
        ImGui::SetNextWindowFocus ( );
    }

    const st_UI_WINDOW_SPEC spec = { _("Events###event_viewer_window"), "event_viewer_window", EVW_WIN_W, EVW_WIN_H,
                                     EVW_WIN_MIN_W, EVW_WIN_MIN_H, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar,
                                     UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_TOOL };
    if ( !ui_window_begin ( &spec, p_open ) ) {
        ui_window_end ( );
        /* křížek v titulku mohl okno zavřít i ve sbaleném stavu */
        if ( !*p_open && s_prev_open ) {
            eventlog_notify_window_open ( 0 );
            s_prev_open = false;
            s_state.cfg_window_open = 0u;
        }
        return;
    }

    /* Žádost o fokus z jiného okna: okno nástroje má vlastní okno systému, které je třeba zvednout. */
    if ( s_focus_pending ) {
        ImGuiViewport *vp      = ImGui::GetWindowViewport ( );
        ImGuiViewport *main_vp = ImGui::GetMainViewport ( );
        ImGuiPlatformIO &pio   = ImGui::GetPlatformIO ( );
        if ( vp && vp != main_vp && vp->PlatformWindowCreated
             && pio.Platform_SetWindowFocus ) {
            pio.Platform_SetWindowFocus ( vp );
        }
        s_focus_pending = false;
    }

    evw_view_update ( );

    evw_render_menubar ( );
    evw_render_toolbar ( );

    /* Záložky; značka u jména říká, že na záložce je zapnuté něco, co platí i jinde. */
    const char *tab_labels[EVW_TAB_COUNT] = {
        _L("Log###evw_tab_log"), _L("Strip###evw_tab_strip"), _L("Triggers##evw_tab_triggers"), _L("Recording##evw_tab_recording")
    };
    en_UI_TAB_MARK tab_marks[EVW_TAB_COUNT] = { UI_TAB_MARK_NONE, UI_TAB_MARK_NONE, UI_TAB_MARK_NONE, UI_TAB_MARK_NONE };
    if ( evw_any_trigger_armed ( ) ) tab_marks[EVW_TAB_TRIGGERS] = UI_TAB_MARK_ACCENT;
    if ( ( g_eventlog_active_mask & EVW_ALL_CATEGORIES ) != EVW_ALL_CATEGORIES ) tab_marks[EVW_TAB_RECORDING] = UI_TAB_MARK_ACCENT;
    const int tab = ui_tabs_bar_marked ( EVW_TABS_ID, tab_labels, EVW_TAB_COUNT, tab_marks );
    s_active_tab = tab;

    if ( ImGui::BeginChild ( "##evw_body", ImVec2 ( 0.0f, -ui_statusline_height ( ) ) ) ) {
        switch ( tab ) {
            case EVW_TAB_STRIP:     evw_render_strip_tab_stable ( ); break;
            case EVW_TAB_TRIGGERS:  evw_render_triggers_tab ( ); break;
            case EVW_TAB_RECORDING: evw_render_recording_tab ( ); break;
            case EVW_TAB_LOG:
            default:                evw_render_log_tab ( ); break;
        }
    }
    ImGui::EndChild ( );

    evw_render_statusline ( );
    evw_render_modals ( );

    /* Alt+P = přepnutí pauzy (na všech záložkách). Vlastní zkratka okna má
     * přednost: klávesa se zamkne, aby ji globální zkratky v rámu okna
     * (ui_window_end()) nevykonaly podruhé. */
    if ( ImGui::Shortcut ( ImGuiMod_Alt | ImGuiKey_P,
                            ImGuiInputFlags_RouteFocused ) ) {
        dbg_ui_pause_toggle ( );
        ui_window_key_consume ( ImGuiKey_P );
    }

    /* Ctrl+B = další záložka události, Ctrl+Shift+B = předchozí (jen při
     * fokusu okna). Kombinace se Shift se zkouší první. */
    if ( ImGui::Shortcut ( ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_B,
                            ImGuiInputFlags_RouteFocused ) ) {
        (void) evw_bookmark_jump ( -1 );
    } else if ( ImGui::Shortcut ( ImGuiMod_Ctrl | ImGuiKey_B,
                                    ImGuiInputFlags_RouteFocused ) ) {
        (void) evw_bookmark_jump ( +1 );
    }

    /* F = přepnutí Follow; ne při psaní do pole a ne, když je nad oknem otevřený modál nebo nabídka. */
    if ( !ImGui::IsAnyItemActive ( )
         && ImGui::IsWindowFocused ( ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy )
         && ImGui::IsKeyPressed ( ImGuiKey_F, false ) ) {
        s_state.follow_tail = !s_state.follow_tail;
    }

    /* zrcadlo volby Follow pro konfiguraci (mění ji přepínač, klávesa, odrolování i skoky) */
    s_state.cfg_follow_tail = s_state.follow_tail ? 1u : 0u;

    ui_window_end ( );

    /* křížek v titulku */
    if ( !*p_open && s_prev_open ) {
        eventlog_notify_window_open ( 0 );
        s_prev_open = false;
        s_state.cfg_window_open = 0u;
    }
}


/* ===========================================================================
 *  Rozhraní pro testy (tests/ui/test_d9b_events.cpp)
 * =========================================================================== */

extern "C" bool event_viewer_window_test_follow ( void )
{
    return s_state.follow_tail;
}

extern "C" long long event_viewer_window_test_selected_payload ( void )
{
    const st_EVENTLOG_EVENT *e = evw_event_by_seq ( s_state.selected_seq );
    return e ? (long long) e->payload : -1;
}

extern "C" size_t event_viewer_window_test_shown ( void )
{
    return s_view.rows.size ( );
}

extern "C" size_t event_viewer_window_test_bookmarks ( void )
{
    return evw_bookmark_count ( );
}

extern "C" const char *event_viewer_window_test_filter ( void )
{
    return s_state.filter_text;
}

extern "C" const char *event_viewer_window_test_status ( void )
{
    return s_state.status;
}

extern "C" int event_viewer_window_test_group_by ( void )
{
    return s_state.group_by;
}

extern "C" size_t event_viewer_window_test_group_count ( void )
{
    return evw_groups_nonempty ( );
}

extern "C" int event_viewer_window_test_tab ( void )
{
    return s_active_tab;
}

extern "C" void event_viewer_window_test_reset ( void )
{
    if ( s_state.filter_handle ) eventlog_filter_free ( s_state.filter_handle );
    char *cfg_filter = s_state.cfg_filter_text;
    s_state = st_EVW_STATE ( );
    s_state.cfg_filter_text = cfg_filter;
    s_state.cfg_follow_tail = 1u;
    s_state.follow_tail = true;
    s_state.cfg_row_coloring = 1u;
    s_state.row_coloring = true;
    s_state.selected_seq = EVW_SEQ_NONE;
    s_state.want_scroll_seq = EVW_SEQ_NONE;
    s_state.pending_capacity = -1;
    s_prev_open = false;
    s_persisted_applied = false;
    s_focus_pending = false;
    s_screen_width_initialized = false;
    s_ring = st_EVW_RING_POS ( );
    s_view = st_EVW_VIEW ( );
    s_groups = st_EVW_GROUPS ( );
    s_heatmap_valid = false;
    s_bookmarks.clear ( );
    s_bookmark_gen++;
    s_pause_trigger = st_EVW_PAUSE_TRIGGER ( );
    s_automark_trigger = st_EVW_AUTOMARK_TRIGGER ( );
    s_strip_selected_seq = EVW_SEQ_NONE;
    s_strip_popup_seq = EVW_SEQ_NONE;
    s_row_ctx_seq = EVW_SEQ_NONE;
    s_row_ctx_request = false;
    s_active_tab = EVW_TAB_LOG;
    s_saved_presets.clear ( );
    s_saved_preset_active = -1;
    ui_tabs_request_select ( EVW_TABS_ID, EVW_TAB_LOG );
}

/* ===========================================================================
 *  Cfg persistence
 * =========================================================================== */

extern "C" void event_viewer_window_register_persistence ( void *cmod_void )
{
    if ( !cmod_void ) return;

    st_CFGMODULE *cmod = (st_CFGMODULE *) cmod_void;
    st_CFGELEMENT *elm;

    /* window_open - default 0 (= okno zavřené po čerstvé instalaci). */
    elm = cfgmodule_register_new_element ( cmod, (char *) "window_open",
                                            CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm,
                              (void *) &s_state.cfg_window_open,
                              (void *) &s_state.cfg_window_open );

    /* filter_expression - default prázdný (= match all). cfgmodule
     * vlastní string, my v render loopu zkopírujeme do
     * @c s_state.filter_text. */
    elm = cfgmodule_register_new_element ( cmod, (char *) "filter_expression",
                                            CFGENTYPE_TEXT, (char *) "" );
    cfgelement_bind ( elm, (void *) &s_state.cfg_filter_text );

    /* follow_tail - default 1 (= live debug UX, auto-scroll dolů).
     * Hodnota se propaguje do @c s_state.follow_tail při prvním
     * renderu (= stejný lifecycle jako @c cfg_filter_text). */
    s_state.cfg_follow_tail = 1u;
    s_state.follow_tail = true;
    elm = cfgmodule_register_new_element ( cmod, (char *) "follow_tail",
                                            CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( elm,
                              (void *) &s_state.cfg_follow_tail,
                              (void *) &s_state.cfg_follow_tail );

    /* row_coloring - default 1 (= ON, barvy řádků v Log tabulce dle
     * kategorie, sdílí color picker se Strip tab). */
    s_state.cfg_row_coloring = 1u;
    s_state.row_coloring = true;
    elm = cfgmodule_register_new_element ( cmod, (char *) "row_coloring",
                                            CFGENTYPE_BOOL, 1 );
    cfgelement_set_handlers ( elm,
                              (void *) &s_state.cfg_row_coloring,
                              (void *) &s_state.cfg_row_coloring );

    /* group_by (Vlna 4 Commit 27) - default 0 (= EVW_GROUP_NONE,
     * chronologický výpis). Hodnota z @ref en_EVW_GROUP_BY. Propagace
     * cfg -> live při prvním renderu (= identický pattern jako
     * cfg_follow_tail). */
    s_state.cfg_group_by = 0u;
    s_state.group_by = EVW_GROUP_NONE;
    /* CFGENTYPE_UNSIGNED bere výchozí hodnotu, minimum a maximum. */
    elm = cfgmodule_register_new_element ( cmod, (char *) "group_by",
                                            CFGENTYPE_UNSIGNED, 0, 0,
                                            (int) EVW_GROUP_COUNT - 1 );
    cfgelement_set_handlers ( elm,
                              (void *) &s_state.cfg_group_by,
                              (void *) &s_state.cfg_group_by );

    /* heatmap (Vlna 4 Commit 28) - default 0 (= OFF, heatmap region
     * zabírá ~70 px nad Log tabulkou, user zapne explicit). Cfg propagace
     * při prvním renderu - viz blok níže u cfg_filter_text. */
    s_state.cfg_heatmap_enabled = 0u;
    s_state.heatmap_enabled = false;
    elm = cfgmodule_register_new_element ( cmod, (char *) "heatmap",
                                            CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm,
                              (void *) &s_state.cfg_heatmap_enabled,
                              (void *) &s_state.cfg_heatmap_enabled );

    /* strip_show_prev - default 0 (= OFF, Commit 12). Hodnota se
     * propaguje do @c s_strip_state.show_previous_frame při prvním
     * vstupu do Strip tabu (= @c evw_init_strip_state_once). UI mutace
     * (checkbox v toolbaru) zapisuje zpět do @c cfg_show_previous_frame
     * aby další cfg save zachoval stav. */
    s_strip_state.cfg_show_previous_frame = 0u;
    s_strip_state.show_previous_frame = false;
    elm = cfgmodule_register_new_element ( cmod, (char *) "strip_show_prev",
                                            CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm,
                              (void *) &s_strip_state.cfg_show_previous_frame,
                              (void *) &s_strip_state.cfg_show_previous_frame );

    /* strip_grid - default 0 (= OFF). Grid lines mřížka, persistence
     * identicky jako strip_show_prev. */
    s_strip_state.cfg_show_grid = 0u;
    s_strip_state.show_grid = false;
    elm = cfgmodule_register_new_element ( cmod, (char *) "strip_grid",
                                            CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm,
                              (void *) &s_strip_state.cfg_show_grid,
                              (void *) &s_strip_state.cfg_show_grid );

    /* strip_legend - default 0 (= OFF). Legenda zabírá vertikální
     * prostor nad canvasem a default ON překvapil uživatele = canvas
     * v malém okně byl příliš zmenšený. User explicit zapne pokud chce. */
    s_strip_state.cfg_show_legend = 0u;
    s_strip_state.show_legend = false;
    elm = cfgmodule_register_new_element ( cmod, (char *) "strip_legend",
                                            CFGENTYPE_BOOL, 0 );
    cfgelement_set_handlers ( elm,
                              (void *) &s_strip_state.cfg_show_legend,
                              (void *) &s_strip_state.cfg_show_legend );

    /* žádný výběr, žádná žádost o posun, kapacita se převezme z jádra při prvním zobrazení záložky Recording */
    s_state.selected_seq = EVW_SEQ_NONE;
    s_state.want_scroll_seq = EVW_SEQ_NONE;
    s_state.pending_capacity = -1;
}


extern "C" void event_viewer_window_apply_persisted ( void )
{
    if ( !g_gui ) return;
    /* jen otevírá: okno, které je už otevřené, nezavře; s_prev_open zůstává
     * false, takže hranu otevření (eventlog_notify_window_open(1)) ohlásí
     * první render */
    if ( s_state.cfg_window_open != 0 ) g_gui->showEventViewerWindow = true;
}


/* ===========================================================================
 *  Cfg persistence - [EVENT_LOG_FILTERS] (Vlna 2 Commit 15)
 * =========================================================================== */

/**
 * @brief Element handle per slot pro pozdější @c cfgelement_set_text_value().
 *
 * Lifecycle: alokované v
 * @c event_viewer_window_register_filters_persistence(), držené pro
 * sync-on-save v @c event_viewer_window_sync_filters_to_cfg().
 */
static st_CFGELEMENT *s_cfg_preset_name_elm[EVW_SAVED_PRESET_MAX_COUNT] = { 0 };
static st_CFGELEMENT *s_cfg_preset_expr_elm[EVW_SAVED_PRESET_MAX_COUNT] = { 0 };


extern "C" void event_viewer_window_register_filters_persistence ( void *cmod_void )
{
    if ( !cmod_void ) return;

    st_CFGMODULE *cmod = (st_CFGMODULE *) cmod_void;

    /* Předregistrovaných 32 slotů - každý slot má 2 klíče:
     * preset_NN_name + preset_NN_expr. Default hodnota prázdná =
     * slot neaktivní. cfgelement_bind drží pointer na slot v poli
     * cfg-vlastněných stringů; cfgmodule_propagate naalokuje hodnotu
     * a uloží ji do *pointer. */
    for ( unsigned i = 0; i < EVW_SAVED_PRESET_MAX_COUNT; i++ ) {
        char key_name[32];
        char key_expr[32];
        snprintf ( key_name, sizeof ( key_name ), "preset_%02u_name", i );
        snprintf ( key_expr, sizeof ( key_expr ), "preset_%02u_expr", i );

        st_CFGELEMENT *en = cfgmodule_register_new_element ( cmod,
                                key_name, CFGENTYPE_TEXT, (char *) "" );
        cfgelement_bind ( en, (void *) &s_cfg_saved_preset_name[i] );
        s_cfg_preset_name_elm[i] = en;

        st_CFGELEMENT *ee = cfgmodule_register_new_element ( cmod,
                                key_expr, CFGENTYPE_TEXT, (char *) "" );
        cfgelement_bind ( ee, (void *) &s_cfg_saved_preset_expr[i] );
        s_cfg_preset_expr_elm[i] = ee;
    }
}


extern "C" void event_viewer_window_apply_filters_persisted ( void )
{
    s_saved_presets.clear ( );
    for ( unsigned i = 0; i < EVW_SAVED_PRESET_MAX_COUNT; i++ ) {
        const char *nm = s_cfg_saved_preset_name[i];
        const char *ex = s_cfg_saved_preset_expr[i];
        if ( !nm || !nm[0] ) continue;
        if ( !ex ) ex = "";

        st_EVW_SAVED_PRESET p;
        memset ( &p, 0, sizeof ( p ) );
        g_strlcpy ( p.name, nm, sizeof ( p.name ) );
        g_strlcpy ( p.expr, ex, sizeof ( p.expr ) );
        s_saved_presets.push_back ( p );
        if ( s_saved_presets.size ( ) >= EVW_SAVED_PRESET_MAX_COUNT ) break;
    }
    s_saved_preset_active = -1;
}


extern "C" void event_viewer_window_sync_filters_to_cfg ( void )
{
    /* Pro každý slot 0..MAX nastav cfg element value text. Pokud
     * je vektor kratší, zbylé sloty dostanou prázdné stringy
     * (= cfg save zapíše empty value, načtení vrátí slot prázdný). */
    for ( unsigned i = 0; i < EVW_SAVED_PRESET_MAX_COUNT; i++ ) {
        if ( !s_cfg_preset_name_elm[i] || !s_cfg_preset_expr_elm[i] ) continue;
        const char *nm = "";
        const char *ex = "";
        if ( i < s_saved_presets.size ( ) ) {
            nm = s_saved_presets[i].name;
            ex = s_saved_presets[i].expr;
        }
        cfgelement_set_text_value ( s_cfg_preset_name_elm[i], nm );
        cfgelement_set_text_value ( s_cfg_preset_expr_elm[i], ex );
    }
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
