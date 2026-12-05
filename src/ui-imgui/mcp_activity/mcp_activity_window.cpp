/**
 * @file   mcp_activity_window.cpp
 * @brief  Okno MCP Activity: záznam akcí provedených přes MCP (viz mcp_activity_window.h).
 *
 * Rozhodnutí:
 *
 *   1. Ring = std::deque<ActivityEntry>, nejvýš MCP_ACTIVITY_RING_MAX_ENTRIES
 *      záznamů; při přetečení se zahazuje nejstarší.
 *
 *   2. Okno kreslí vlastní kopii ringu (pohled). Kopie se obnovuje jen po
 *      změně ringu a jen když není zapnutá pauza: Pause zmrazí zobrazení,
 *      záznam do ringu i do souboru akcí běží dál.
 *
 *   3. Filtr (text a původ) se vyhodnocuje při kreslení jedním průchodem
 *      pohledu za snímek; tabulka kreslí jen viditelné řádky (clipper).
 *
 *   4. Značka původu je jedno písmeno (owner_badge_render_cell()); soubor
 *      akcí píše původ slovem (user, mcp, test, internal).
 *
 *   5. Stav okna (pauza, Follow, filtr, původy) se drží po dobu běhu
 *      programu a do INI se neukládá.
 *
 *   6. Celý soubor se překládá jen v buildu s MCP serverem
 *      (MZ800EMU_CFG_MCP_SERVER_ENABLED, ten vždy zahrnuje debugger);
 *      bez MCP je prázdná překladová jednotka. Okno zobrazuje jen akce MCP
 *      a všechna volání (bootstrap UI, main_window, nabídka Tools,
 *      dispatcher DBGAPI) jsou pod stejnou podmínkou. Bez debuggeru navíc
 *      neexistuje dbgapi_cmd_to_str(), na kterém sloupec Command stojí.
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_MCP_SERVER_ENABLED

#include "main.h"
#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "i18n.h"  /* lokalizace _() / _L() */
#include "mcp_activity_window.h"
#include "owner_badge.h"

#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/* Skok na cílovou entitu záznamu do jejího okna. */
#include "emulator/debugger/dbgapi_msg.h"  /* DBGAPI_ENTITY_KIND_* makra */
#include "ui-imgui/debugger/breakpoints/bpt_window.h"   /* bpt_window_focus_id */
#include "ui-imgui/debugger/watch/watch_window.h"       /* watch_window_focus_id */
#include "ui-imgui/debugger/symbols/sym_window.h"       /* sym_window_focus_addr */
#include "ui-imgui/debugger/bookmarks/bm_window.h"      /* bm_window_focus_id */

#ifdef MZ800EMU_CFG_MCP_TCP_ENABLED
#include "emulator/mcp/mcp_config.h"  /* action_log_path */
#endif

#include <deque>
#include <string>
#include <vector>
#include <cstring>
#include <cstdio>
#include <ctime>

#include <glib.h>
#include <glib/gstdio.h>  /* g_fopen pro action_log_path */

/** @brief Výchozí šířka okna v logických px. */
#define MCP_ACT_WIN_W 800.0f
/** @brief Výchozí výška okna v logických px. */
#define MCP_ACT_WIN_H 400.0f
/** @brief Nejmenší šířka okna v logických px. */
#define MCP_ACT_WIN_MIN_W 480.0f
/** @brief Nejmenší výška okna v logických px. */
#define MCP_ACT_WIN_MIN_H 240.0f
/** @brief Šířka pole filtru v logických px. */
#define MCP_ACT_FILTER_W 240.0f
/** @brief Výchozí šířka sloupce Command v logických px. */
#define MCP_ACT_COL_CMD_W 180.0f
/** @brief Počet původů příkazu (štítků filtru). */
#define MCP_ACT_ORIGINS 4

/* ============================================================================
 * Interní data
 * ============================================================================ */

/**
 * @brief Jeden záznam ringu.
 *
 * `description` je vlastní kopie textu. `entity_kind` a `entity_id` nesou
 * cíl akce pro tlačítko skoku (DBGAPI_ENTITY_KIND_NONE = řádek bez cíle);
 * význam `entity_id` závisí na `entity_kind` (viz dbgapi_msg.h).
 *
 * Invariant: `timestamp_us` je monotónní čas z g_get_monotonic_time()
 * (smysl mají jen rozdíly); `time_text` je místní čas dne, kdy akce vznikla,
 * ve tvaru HH:MM:SS.mmm.
 */
struct ActivityEntry
{
    uint64_t timestamp_us;         /**< Monotónní čas vzniku akce [us]. */
    en_DBGAPI_CMD_ORIGIN origin;   /**< Původ příkazu. */
    en_DBGAPI_CMD cmd;             /**< Příkaz fronty dbgapi. */
    std::string description;       /**< Popis akce z jádra (anglicky). */
    uint8_t entity_kind;           /**< DBGAPI_ENTITY_KIND_* (0 = NONE). */
    int32_t entity_id;             /**< ID nebo adresa cílové entity. */
    bool rejected;                 /**< Podmíněný zápis odmítnutý nesplněnou podmínkou (nic se nezměnilo). */
    char time_text[16];            /**< Místní čas dne "HH:MM:SS.mmm". */
};

/** @brief Ring záznamů (při přetečení se zahazuje nejstarší). Chrání g_log_mutex. */
static std::deque<ActivityEntry> g_log_ring;

/** @brief Čítač změn ringu (zápis, vyprázdnění); podle něj okno pozná, že má obnovit pohled. Chrání g_log_mutex. */
static uint64_t g_log_gen = 0;

/** @brief Počet všech záznamů zapsaných od spuštění (i těch, které už z ringu vypadly). Chrání g_log_mutex. */
static uint64_t g_log_total = 0;

/**
 * @brief Mutex chránící g_log_ring, g_log_gen a g_log_total.
 *
 * Zápis (mcp_activity_window_log_action()) i kreslení dnes běží v UI
 * vlákně; mutex je pro případ zápisu z jiného vlákna.
 */
static GMutex g_log_mutex;

/** @brief Stav inicializace: true mezi init a shutdown. */
static bool g_initialized = false;

namespace {

/**
 * @brief Stav okna mezi snímky (jen UI vlákno).
 *
 * Invarianty: `view` je kopie ringu z okamžiku, kdy měl čítač změn hodnotu
 * `view_gen`; při zapnuté pauze se neobnovuje. `rows` jsou indexy do `view`,
 * které prošly filtrem, a platí pro právě kreslený snímek.
 */
struct McpActUi {
    bool paused = false;                                        /**< zobrazení je zmrazené */
    bool follow = true;                                         /**< tabulka se drží na konci */
    char filter[128] = "";                                      /**< text filtru */
    bool origin[MCP_ACT_ORIGINS] = {true, true, false, false};  /**< zobrazené původy: USER, AI, TEST, SYS */
    std::vector<ActivityEntry> view;                            /**< zobrazená kopie ringu */
    uint64_t view_gen = UINT64_MAX;                             /**< čítač změn ringu v okamžiku kopie */
    uint64_t view_total = 0;                                    /**< g_log_total v okamžiku kopie */
    std::vector<int> rows;                                      /**< indexy do view, které prošly filtrem */
    bool confirm_clear = false;                                 /**< modál "Clear MCP Activity?" */
};

} /* namespace */

/** @brief Stav okna. */
static McpActUi g_ui_state;

/* ============================================================================
 * Pomocné funkce
 * ============================================================================ */

/**
 * @brief Místní čas dne, kdy akce vznikla, jako "HH:MM:SS.mmm".
 *
 * Monotónní čas vzniku se převede na čas dne přes rozdíl proti současnému
 * monotónnímu času; nulový nebo budoucí čas vzniku se bere jako "teď".
 *
 * @param[out] buf          Výstup, nejméně 13 bajtů.
 * @param      size         Velikost výstupu.
 * @param      timestamp_us Monotónní čas vzniku akce [us].
 */
static void mcp_act_format_time(char *buf, size_t size, uint64_t timestamp_us)
{
    const gint64 mono_now = g_get_monotonic_time();
    gint64 age_us = (timestamp_us != 0) ? mono_now - (gint64)timestamp_us : 0;
    if (age_us < 0) age_us = 0;
    const gint64 wall_us = g_get_real_time() - age_us;
    const time_t sec = (time_t)(wall_us / G_USEC_PER_SEC);
    const unsigned ms = (unsigned)((wall_us % G_USEC_PER_SEC) / 1000);
    struct tm tm_local;
#ifdef _WIN32
    localtime_s(&tm_local, &sec);
#else
    localtime_r(&sec, &tm_local);
#endif
    snprintf(buf, size, "%02d:%02d:%02d.%03u", tm_local.tm_hour, tm_local.tm_min, tm_local.tm_sec, ms % 1000u);
}

/**
 * @brief Index štítku původu (pořadí USER, AI, TEST, SYS).
 * @param origin Původ příkazu.
 * @return Index 0 až MCP_ACT_ORIGINS - 1; neznámý původ jako USER.
 */
static int mcp_act_origin_index(en_DBGAPI_CMD_ORIGIN origin)
{
    switch (origin) {
        case DBGAPI_CMD_ORIGIN_MCP:      return 1;
        case DBGAPI_CMD_ORIGIN_TEST:     return 2;
        case DBGAPI_CMD_ORIGIN_INTERNAL: return 3;
        case DBGAPI_CMD_ORIGIN_USER:
        default:                         return 0;
    }
}

/**
 * @brief Text sloupce Description: popis z jádra (liší-li se od jména příkazu) a cíl akce.
 *
 * Jádro dnes jako popis posílá jméno příkazu (dbgapi_cmd_to_str()), které
 * ukazuje sloupec Command; takový popis se neopakuje. Cíl akce se skládá
 * z druhu a ID entity, které záznam nese.
 *
 * @param      e    Záznam.
 * @param[out] buf  Výstup (přeložený text; prázdný, když záznam nenese nic navíc).
 * @param      size Velikost výstupu.
 */
static void mcp_act_describe(const ActivityEntry &e, char *buf, size_t size)
{
    char target[64] = "";
    switch (e.entity_kind) {
        case DBGAPI_ENTITY_KIND_BP:       snprintf(target, sizeof(target), _("Breakpoint #%d"), (int)e.entity_id); break;
        case DBGAPI_ENTITY_KIND_WATCH:    snprintf(target, sizeof(target), _("Watch #%d"), (int)e.entity_id); break;
        case DBGAPI_ENTITY_KIND_SYMBOL:   snprintf(target, sizeof(target), _("Symbol at 0x%04X"), (unsigned)(e.entity_id & 0xFFFF)); break;
        case DBGAPI_ENTITY_KIND_BOOKMARK: snprintf(target, sizeof(target), _("Bookmark #%u"), (unsigned)e.entity_id); break;
        default: break;
    }
    const bool same_as_cmd = strcmp(e.description.c_str(), dbgapi_cmd_to_str(e.cmd)) == 0;
    const char *desc = same_as_cmd ? "" : e.description.c_str();
    if (desc[0] && target[0]) snprintf(buf, size, "%s (%s)", desc, target);
    else snprintf(buf, size, "%s", desc[0] ? desc : target);
}

/**
 * @brief Projde záznam filtrem (původ a text)?
 * @param e Záznam.
 * @return true = řádek se má zobrazit. Text filtru se hledá ve jménu příkazu, v popisu z jádra a v textu sloupce Description.
 */
static bool mcp_act_filter_match(const ActivityEntry &e)
{
    if (!g_ui_state.origin[mcp_act_origin_index(e.origin)]) return false;
    if (!g_ui_state.filter[0]) return true;
    if (ui_filter_match(g_ui_state.filter, dbgapi_cmd_to_str(e.cmd))) return true;
    if (ui_filter_match(g_ui_state.filter, e.description.c_str())) return true;
    char text[256];
    mcp_act_describe(e, text, sizeof(text));
    return ui_filter_match(g_ui_state.filter, text);
}

/**
 * @brief Obnoví pohled z ringu (když se ring změnil a není pauza) a přepočítá řádky, které prošly filtrem.
 *
 * Jeden průchod pohledem za snímek. Kopie ringu se dělá pod zámkem, ale
 * jen po změně ringu.
 *
 * @param[out] total   Počet záznamů v ringu (i při pauze skutečný stav ringu).
 * @param[out] waiting Počet záznamů zapsaných od poslední obnovy pohledu (nenulový jen při pauze).
 */
static void mcp_act_update_view(size_t *total, uint64_t *waiting)
{
    McpActUi &u = g_ui_state;
    g_mutex_lock(&g_log_mutex);
    if (!u.paused && u.view_gen != g_log_gen) {
        u.view.assign(g_log_ring.begin(), g_log_ring.end());
        u.view_gen = g_log_gen;
        u.view_total = g_log_total;
    }
    *total = g_log_ring.size();
    *waiting = g_log_total - u.view_total;
    g_mutex_unlock(&g_log_mutex);

    u.rows.clear();
    for (size_t i = 0; i < u.view.size(); i++)
        if (mcp_act_filter_match(u.view[i])) u.rows.push_back((int)i);
}

/** @brief Vyprázdní ring i pohled (tlačítko Clear po potvrzení). Soubor akcí se nemění. */
static void mcp_act_clear(void)
{
    g_mutex_lock(&g_log_mutex);
    g_log_ring.clear();
    g_log_gen++;
    g_ui_state.view_total = g_log_total;
    g_ui_state.view_gen = g_log_gen;
    g_mutex_unlock(&g_log_mutex);
    g_ui_state.view.clear();
    g_ui_state.rows.clear();
}

/**
 * @brief Otevře okno cílové entity záznamu.
 *
 * Okna breakpointů, watch, symbolů a záložek patří debuggeru; ten je
 * v buildu s MCP serverem vždy (viz bod 6 v hlavičce souboru).
 *
 * @param e Záznam s entity_kind != DBGAPI_ENTITY_KIND_NONE; jiný druh
 *          entity se ignoruje.
 */
static void mcp_act_goto(const ActivityEntry &e)
{
    switch (e.entity_kind) {
        case DBGAPI_ENTITY_KIND_BP:       bpt_window_focus_id((int)e.entity_id); break;
        case DBGAPI_ENTITY_KIND_WATCH:    watch_window_focus_id((int)e.entity_id); break;
        /* entity_id nese 16bitovou adresu CPU */
        case DBGAPI_ENTITY_KIND_SYMBOL:   sym_window_focus_addr((uint16_t)(e.entity_id & 0xFFFF)); break;
        case DBGAPI_ENTITY_KIND_BOOKMARK: bm_window_focus_id((uint32_t)e.entity_id); break;
        default: break;
    }
}

/* ============================================================================
 * Veřejné API
 * ============================================================================ */

extern "C" void mcp_activity_window_init(void)
{
    if (g_initialized)
    {
        return;
    }
    g_mutex_init(&g_log_mutex);
    g_log_ring.clear();
    g_log_gen = 0;
    g_log_total = 0;
    g_ui_state = McpActUi();
    g_initialized = true;
}

extern "C" void mcp_activity_window_shutdown(void)
{
    if (!g_initialized)
    {
        return;
    }
    g_mutex_lock(&g_log_mutex);
    g_log_ring.clear();
    g_mutex_unlock(&g_log_mutex);
    g_mutex_clear(&g_log_mutex);
    g_ui_state = McpActUi();
    g_initialized = false;
}

extern "C" void mcp_activity_window_log_action(en_DBGAPI_CMD_ORIGIN origin,
                                                en_DBGAPI_CMD cmd,
                                                const char *description,
                                                uint64_t timestamp_us,
                                                uint8_t entity_kind,
                                                int32_t entity_id,
                                                bool rejected)
{
    if (!g_initialized)
    {
        return;
    }

    ActivityEntry entry;
    entry.timestamp_us = timestamp_us;
    entry.origin = origin;
    entry.cmd = cmd;
    entry.description = description ? description : "";
    entry.entity_kind = entity_kind;
    entry.entity_id = entity_id;
    entry.rejected = rejected;
    mcp_act_format_time(entry.time_text, sizeof(entry.time_text), timestamp_us);

    /* Pauza okna zápis neovlivňuje: zmrazí jen zobrazení (mcp_act_update_view()). */
    g_mutex_lock(&g_log_mutex);
    while (g_log_ring.size() >= MCP_ACTIVITY_RING_MAX_ENTRIES)
    {
        g_log_ring.pop_front();
    }
    g_log_ring.push_back(std::move(entry));
    g_log_gen++;
    g_log_total++;
    g_mutex_unlock(&g_log_mutex);

#ifdef MZ800EMU_CFG_MCP_TCP_ENABLED
    /* Soubor akcí (best-effort): je-li v INI [MCP] action_log_path, připíše
     * se každý záznam jako
     *
     *   <ISO8601> [<origin>] <cmd>: <description>
     *
     * Chyba otevření nebo zápisu se ignoruje (ring v paměti platí dál).
     * Formát je anglický a na jazyku UI nezávisí. */
    const char *log_path = mcp_config_get_action_log_path();
    if (log_path && log_path[0])
    {
        FILE *f = g_fopen(log_path, "a");
        if (f)
        {
            /* čas UTC po sekundách (soubor se čte vedle jiných logů) */
            char iso[40];
            time_t now_sec = time(NULL);
            struct tm tm_utc;
#ifdef _WIN32
            gmtime_s(&tm_utc, &now_sec);
#else
            gmtime_r(&now_sec, &tm_utc);
#endif
            strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%SZ", &tm_utc);

            const char *origin_str = "user";
            switch (origin)
            {
                case DBGAPI_CMD_ORIGIN_MCP:      origin_str = "mcp";      break;
                case DBGAPI_CMD_ORIGIN_TEST:     origin_str = "test";     break;
                case DBGAPI_CMD_ORIGIN_INTERNAL: origin_str = "internal"; break;
                case DBGAPI_CMD_ORIGIN_USER:
                default:                         origin_str = "user";     break;
            }

            fprintf(f, "%s [%s] %s: %s%s\n",
                    iso, origin_str,
                    dbgapi_cmd_to_str(cmd),
                    description ? description : "",
                    rejected ? " (rejected)" : "");
            fclose(f);
        }
    }
#endif /* MZ800EMU_CFG_MCP_TCP_ENABLED */
}

extern "C" size_t mcp_activity_window_entry_count(void)
{
    if (!g_initialized) return 0;
    g_mutex_lock(&g_log_mutex);
    const size_t n = g_log_ring.size();
    g_mutex_unlock(&g_log_mutex);
    return n;
}

extern "C" void mcp_activity_window_set_paused(bool paused)
{
    g_ui_state.paused = paused;
}

extern "C" bool mcp_activity_window_is_paused(void)
{
    return g_ui_state.paused;
}

extern "C" size_t mcp_activity_window_test_shown_count(void)
{
    return g_ui_state.rows.size();
}

extern "C" bool mcp_activity_window_test_follow(void)
{
    return g_ui_state.follow;
}

/* ============================================================================
 * Části okna
 * ============================================================================ */

/**
 * @brief Nástrojová lišta: filtr s počtem, štítky původu, vpravo Pause, Follow a Clear.
 * @param total Počet záznamů v ringu.
 */
static void mcp_act_render_toolbar(size_t total)
{
    McpActUi &u = g_ui_state;
    static const char *const k_origins[MCP_ACT_ORIGINS] = {"USER", "AI", "TEST", "SYS"};
    ui_toolbar_begin("mcp_act_toolbar");
    ui_filter_field("mcp_act_filter", u.filter, sizeof(u.filter), _("Filter by command or description"), u.rows.size(), u.view.size(),
                    MCP_ACT_FILTER_W);
    ui_tooltip(_("Filter matches the command name or the description (case-insensitive substring)."));
    ui_toolbar_item();
    ui_toggle_chips("mcp_act_origin", k_origins, u.origin, MCP_ACT_ORIGINS);
    ui_tooltip(_("Show entries by origin: USER = user interface, AI = agent over MCP, TEST = test framework, SYS = emulator itself."));

    ui_toolbar_right();
    ui_toolbar_toggle(_L("Pause##mcp_act_pause"), ICON_LC_PAUSE, &u.paused,
                      _("Freeze the list. Recording continues: new entries (and the action log file) are kept and appear after you resume."));
    ui_test_mark("mcp_act.pause");
    ui_follow_toggle(&u.follow);
    ui_test_mark("mcp_act.follow");
    if (ui_toolbar_button(_L("Clear##mcp_act_clear"), ICON_LC_TRASH_2, total > 0, _("Remove all entries from the list (asks first)."))) u.confirm_clear = true;
    ui_test_mark("mcp_act.clear");
    ui_toolbar_end();
}

/**
 * @brief Tabulka záznamů (jen viditelné řádky), nebo prázdný stav.
 * @param total Počet záznamů v ringu.
 */
static void mcp_act_render_body(size_t total)
{
    McpActUi &u = g_ui_state;
    if (u.view.empty()) {
        if (u.paused && total > 0)
            ui_empty_state(ICON_LC_PAUSE, _("The list is paused"), _("New entries are being recorded. Switch Pause off to see them."), NULL);
        else
            ui_empty_state(ICON_LC_BOT, _("No MCP activity yet"), _("Commands sent by an agent over MCP are listed here as they run."), NULL);
        return;
    }
    if (u.rows.empty()) {
        if (ui_empty_state_ex(ICON_LC_SEARCH, _("No rows match the filter."), _("Entries are hidden by the filter text or by the origin switches."),
                              _L("Show All##mcp_act_empty_clear"), NULL)) {
            u.filter[0] = '\0';
            for (int i = 0; i < MCP_ACT_ORIGINS; i++) u.origin[i] = true;
        }
        return;
    }

    if (!ui_tool_table_begin("mcp_activity_log", 4, ImGuiTableFlags_None)) return;
    float time_w, origin_w;
    {
        UiMonoFontScope mono;
        time_w = ceilf(ImGui::CalcTextSize("00:00:00.000").x);
    }
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    char origin_upper[64];
    ui_text_upper(origin_upper, sizeof(origin_upper), _("Origin"));
    origin_w = ceilf(ImGui::CalcTextSize(origin_upper).x);
    ImGui::PopFont();
    ImGui::TableSetupColumn(_L("Time##mcp_act_col_time"), ImGuiTableColumnFlags_WidthFixed, time_w);
    ImGui::TableSetupColumn(_L("Origin##mcp_act_col_orig"), ImGuiTableColumnFlags_WidthFixed, origin_w);
    ImGui::TableSetupColumn(_L("Command##mcp_act_col_cmd"), ImGuiTableColumnFlags_WidthFixed, ui_px(MCP_ACT_COL_CMD_W));
    ImGui::TableSetupColumn(_L("Description##mcp_act_col_desc"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ui_tool_table_headers();

    ImGuiListClipper clip;
    clip.Begin((int)u.rows.size(), ui_px(UI_TOOL_ROW_H));
    while (clip.Step()) {
        for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
            const ActivityEntry &e = u.view[(size_t)u.rows[(size_t)r]];
            ImGui::PushID(r);
            ui_tool_table_row(false);
            ui_tool_cell_text("##time", e.time_text, UI_COL_TEXT_SECONDARY, true, false, NULL);

            ImGui::TableSetColumnIndex(1);
            owner_badge_render_cell(e.origin);

            ImGui::TableSetColumnIndex(2);
            ui_tool_cell_text("##cmd", dbgapi_cmd_to_str(e.cmd), UI_COL_TEXT, true, false, NULL);

            ImGui::TableSetColumnIndex(3);
            if (e.entity_kind != DBGAPI_ENTITY_KIND_NONE) {
                /* skok jen u řádků s cílem (breakpoint, watch, symbol, záložka) */
                if (ui_tool_icon_button("##mcp_act_goto", ICON_LC_ARROW_RIGHT, ">", _("Open the related window"))) mcp_act_goto(e);
                ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP * 0.5f));
            }
            char text[320], desc[256];
            mcp_act_describe(e, desc, sizeof(desc));
            if (e.rejected) {
                /* podmíněný zápis odmítnut: stav se od čtení agenta změnil, nic se nezapsalo */
                snprintf(text, sizeof(text), "%s%s%s", desc, desc[0] ? "  " : "", _("rejected: state changed since it was read"));
                ui_tool_cell_text("##desc", text, UI_COL_AMBER, false, false, NULL);
            } else {
                ui_tool_cell_text("##desc", desc, UI_COL_TEXT, false, false, NULL);
            }
            ImGui::PopID();
        }
    }
    ui_follow_apply(&u.follow);
    ui_tool_table_end();
}

extern "C" void mcp_activity_window_render(bool *p_open)
{
    if (!p_open || !*p_open)
    {
        return;
    }
    if (!g_initialized)
    {
        /* okno se nesmí kreslit před init */
        return;
    }

    const st_UI_WINDOW_SPEC spec = {_("MCP Activity###mcp_activity_window"), "mcp_activity_window", MCP_ACT_WIN_W, MCP_ACT_WIN_H,
                                    MCP_ACT_WIN_MIN_W, MCP_ACT_WIN_MIN_H, ImGuiWindowFlags_NoCollapse, UI_WINDOW_PLACE_NONE,
                                    UI_WINDOW_KIND_TOOL};
    if (!ui_window_begin(&spec, p_open)) {
        ui_window_end();
        return;
    }

    McpActUi &u = g_ui_state;
    size_t total = 0;
    uint64_t waiting = 0;
    mcp_act_update_view(&total, &waiting);

    mcp_act_render_toolbar(total);
    if (ImGui::BeginChild("##mcp_act_body", ImVec2(0.0f, -ui_statusline_height()))) mcp_act_render_body(total);
    ImGui::EndChild();

    char left[160], right[96];
    if (u.paused) snprintf(left, sizeof(left), _("Paused - %llu new entries are waiting"), (unsigned long long)waiting);
    else snprintf(left, sizeof(left), "%s", _("Recording"));
    if (total >= MCP_ACTIVITY_RING_MAX_ENTRIES) snprintf(right, sizeof(right), _("%zu entries (the newest %d are kept)"), total, MCP_ACTIVITY_RING_MAX_ENTRIES);
    else snprintf(right, sizeof(right), _("%zu entries"), total);
    ui_statusline(left, false, right);

    char text[256];
    snprintf(text, sizeof(text), _("Remove all %zu entries from the list?\nThe action log file is not changed."), total);
    if (ui_confirm_modal("mcp_act_confirm_clear", &u.confirm_clear, _("Clear MCP Activity?"), text, _L("Clear##mcp_act_confirm_clear_yes"), true) == 1)
        mcp_act_clear();

    ui_window_end();
}

#endif /* MZ800EMU_CFG_MCP_SERVER_ENABLED */
