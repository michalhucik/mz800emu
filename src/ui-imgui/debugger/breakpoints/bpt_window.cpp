/**
 * @file   bpt_window.cpp
 * @brief  Okno Breakpoints: tabulkový nástroj se seznamem typů a skupin vlevo.
 *
 * Skladba shora dolů: nabídková lišta (File, Settings), nástrojová lišta
 * (pole adresy s "Add", "New...", filtr, "Enabled only"), tělo (vlevo
 * seznam Type s počty a pod ním seznam Groups; vpravo strom, tabulka
 * breakpointů nebo tabulka skupin podle volby vlevo) a stavový řádek
 * (výsledek uložení a načtení, vpravo počty).
 *
 * Pohledy pravé části:
 * - All: strom skupin a breakpointů s přetahováním do skupin;
 * - EXEC, Memory, I/O, IRQ, Events, Misc: tabulka breakpointů daných typů;
 * - Groups: tabulka skupin;
 * - "(root)" nebo skupina ze seznamu Groups: tabulka breakpointů přímo
 *   v kořeni nebo v dané skupině.
 *
 * Otevření: Alt+B (global_shortcuts.cpp), nabídka Debugger, ikona v liště
 * debuggeru, zásah breakpointu. Zavření: Esc, Alt+B při fokusu okna,
 * křížek, File -> Hide.
 *
 * @par Vlákna
 * Jen UI vlákno. Data čte přímo z g_breakpoints bez zámku (jádro zámek
 * nenabízí); breakpointy a skupiny mění jen přes frontu dbgapi
 * (dbg_ui_bp_*, dbg_ui_bpgrp_*, synchronní příkazy). Výjimky zděděné
 * z dřívějška: uložení do souboru (breakpoints_save_to_file(),
 * breakpoints_save_to_filepath()) a nastavení auto_load, auto_save,
 * groups_first a default_file volá a zapisuje UI vlákno přímo.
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

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include <algorithm>
#include <unordered_map>
#include <vector>

#include <glib/gstdio.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "i18n.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "debugger/breakpoints.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "mzarch/mzarch.h"     /* g_mzarch_main.cpu->pc: konec zvýraznění naposledy zasaženého breakpointu */
#include "emulator/emulator.h" /* EMULATOR_TEST_PAUSED */
#include "libs/sdlapp/sdlapp.h"

#include "bpt_window.h"
#include "bpt_state.h"
#include "bpt_edit_panel.h"
#include "ui-imgui/mcp_activity/owner_badge.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"

#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"

/* ================================================================
 * Rozměry v logických pixelech
 * ================================================================ */

/** @brief Výchozí šířka okna. */
#define BPT_WIN_W 1080.0f
/** @brief Výchozí výška okna. */
#define BPT_WIN_H 520.0f
/** @brief Nejmenší šířka okna. */
#define BPT_WIN_MIN_W 640.0f
/** @brief Nejmenší výška okna. */
#define BPT_WIN_MIN_H 320.0f
/** @brief Šířka levého panelu se seznamy Type a Groups. */
#define BPT_SIDE_W 190.0f
/** @brief Šířka pole filtru v liště. */
#define BPT_FILTER_W 260.0f
/** @brief Šířka sloupce ID. */
#define BPT_COL_ID_W 36.0f
/** @brief Šířka sloupce Group. */
#define BPT_COL_GROUP_W 84.0f
/** @brief Šířka sloupce Target. */
#define BPT_COL_TARGET_W 150.0f
/** @brief Šířka sloupce Hits. */
#define BPT_COL_HITS_W 52.0f
/** @brief Váha pružného sloupce Label vůči sloupci Condition (váha 1). */
#define BPT_COL_LABEL_WEIGHT 1.4f
/** @brief Největší hloubka vnoření skupin, kterou levý seznam kreslí (ochrana proti cyklu v datech). */
#define BPT_GROUP_DEPTH_MAX 16
/** @brief Hodnota `view_group`, když pravá část ukazuje pohled seznamu Type. */
#define BPT_VIEW_TYPE (-2)
/** @brief Hodnota `view_group` pro breakpointy v kořeni. */
#define BPT_VIEW_ROOT (-1)
/** @brief Průhlednost podkladu naposledy zasaženého breakpointu (0 až 255). */
#define BPT_HIT_TINT_ALPHA 0x48
/** @brief Výchozí barva textu breakpointu a skupiny v jádře (bílá): taková se kreslí barvou textu z tokenů. */
#define BPT_DEFAULT_FG_RGB 0xFFFFFFu

BptUIState g_bpt_ui;

/**
 * @brief Sada typů breakpointů jednoho typového pohledu.
 *
 * Hodnota je index do polí filtru (BptUIState::tab_filter_text) a po
 * přičtení 1 hodnota BptUIState::active_tab.
 */
typedef enum en_BPT_TAB_FILTER {
    BPT_TAB_EXEC = 0, /**< BPT_TYPE_PC_EXEC */
    BPT_TAB_MEM,      /**< BPT_TYPE_MEM_R a MEM_W */
    BPT_TAB_IO,       /**< BPT_TYPE_IORQ_R a IORQ_W */
    BPT_TAB_IRQ,      /**< BPT_TYPE_IRQ a IRQ_SIG */
    BPT_TAB_EVENTS,   /**< BPT_TYPE_HW_EVENT */
    BPT_TAB_MISC,     /**< BPT_TYPE_SP_THRESHOLD a GLOBAL */
} en_BPT_TAB_FILTER;

/** @brief Počet řádků seznamu Type: All, šest typových pohledů a Groups. */
#define BPT_TYPE_ROWS 8

namespace {

/**
 * @brief Stav okna, který se neukládá a nepatří do sdíleného g_bpt_ui.
 *
 * Invariant: `view_group` je BPT_VIEW_TYPE, BPT_VIEW_ROOT nebo ID
 * existující skupiny (zaniklá skupina vrací pohled na BPT_VIEW_TYPE).
 */
struct BptWinState {
    int view_group = BPT_VIEW_TYPE;              /**< pohled pravé části: seznam Type, kořen, nebo skupina */
    char group_filter[BPT_TAB_FILTER_TEXT_LEN] = ""; /**< text filtru pohledu skupiny */
    bool group_enabled_only = false;             /**< "Enabled only" pohledu skupiny */

    char status[768] = "";     /**< text stavového řádku (přeložený) */
    bool status_error = false; /**< stavový řádek hlásí chybu */

    bool confirm_delete_all = false;   /**< dotaz "Delete All Breakpoints?" */
    bool confirm_delete_group = false; /**< dotaz "Delete Group?" */
    int confirm_group_id = -1;         /**< skupina čekající na potvrzení smazání */
    bool confirm_load = false;         /**< dotaz "Replace All Breakpoints?" */
    char pending_load_path[1024] = ""; /**< soubor čekající na potvrzení; prázdný = výchozí soubor */

    int last_seen_trig_id = -1; /**< naposledy zasažený breakpoint, pro který je zapsaný `pc_at_trig` */
    uint16_t pc_at_trig = 0;    /**< PC v okamžiku zásahu */
};

/** @brief Počty spočítané jednou za snímek jedním průchodem přes breakpointy. */
struct BptCounts {
    size_t type[BPT_TYPE_ROWS] = {0, 0, 0, 0, 0, 0, 0, 0}; /**< počty řádků seznamu Type */
    size_t root = 0;                                        /**< breakpointy v kořeni */
    std::unordered_map<int, size_t> group;                  /**< počet breakpointů přímo ve skupině podle jejího ID */
    size_t view_total = 0;                                  /**< breakpointy současného pohledu bez filtru */
    size_t view_shown = 0;                                  /**< breakpointy současného pohledu po filtru */
};

} /* namespace */

/** @brief Stav okna. */
static BptWinState g_bw;

/* ================================================================
 * Pomocné funkce
 * ================================================================ */

void bpt_state_init(void)
{
    memset(&g_bpt_ui, 0x00, sizeof(g_bpt_ui));
    g_bpt_ui.selected_id = -1;
    g_bpt_ui.last_triggered_id = -1;
    g_bpt_ui.active_tab = 0;
    g_bpt_ui.initialized = true;
    g_bw = BptWinState();
}

/**
 * @brief Nastaví text stavového řádku.
 * @param error true = hláška je chyba (kreslí se červeně).
 * @param fmt   Formát printf (přeložený).
 */
static void bpt_status(bool error, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void bpt_status(bool error, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_bw.status, sizeof(g_bw.status), fmt, ap);
    va_end(ap);
    g_bw.status_error = error;
}

/**
 * @brief Přečte adresu z pole rychlého přidání.
 * @param text          Hex číslice.
 * @param[out] out_addr Adresa.
 * @return true = text je neprázdné hex číslo do 0xFFFF.
 */
static bool bpt_parse_hex_input(const char *text, uint16_t *out_addr)
{
    if (!text || !text[0]) return false;
    char *end = NULL;
    const unsigned long val = strtoul(text, &end, 16);
    if (!end || *end != '\0' || val > 0xFFFF) return false;
    *out_addr = (uint16_t)val;
    return true;
}

/**
 * @brief Převede barvu 0xRRGGBB na barvu ImGui.
 * @param rgb   Barva.
 * @param alpha Průhlednost 0 až 255.
 * @return Barva ImGui.
 */
static ImU32 bpt_rgb_to_imu32(uint32_t rgb, int alpha)
{
    return IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, alpha);
}

/**
 * @brief Barva textu položky: barva zadaná uživatelem, výchozí bílá jako barva textu z tokenů.
 * @param fg_rgb Barva textu položky v jádře.
 * @return Barva ImGui.
 */
static ImU32 bpt_item_fg(uint32_t fg_rgb)
{
    return (fg_rgb == BPT_DEFAULT_FG_RGB) ? (ImU32)UI_COL_TEXT : bpt_rgb_to_imu32(fg_rgb, 255);
}

/**
 * @brief Bublina poslední položky, i když je zakázaná.
 * @param text Přeložený text; NULL nebo prázdný = nic.
 */
static void bpt_tooltip_any(const char *text)
{
    if (!text || !*text) return;
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) return;
    /* písmo a zalamování se vyjmou před EndTooltip() (UiTooltipScope) */
    if (UiTooltipScope tip{}) {
        ImGui::TextUnformatted(text);
    }
}

/**
 * @brief Patří typ breakpointu do typového pohledu?
 * @param bp_type Typ breakpointu.
 * @param tab     Typový pohled.
 * @return true = patří.
 */
static bool bpt_passes_tab_filter(en_BPT_TYPE bp_type, en_BPT_TAB_FILTER tab)
{
    switch (tab) {
        case BPT_TAB_EXEC:
            return bp_type == BPT_TYPE_PC_EXEC;
        case BPT_TAB_MEM:
            return bp_type == BPT_TYPE_MEM_R || bp_type == BPT_TYPE_MEM_W;
        case BPT_TAB_IO:
            return bp_type == BPT_TYPE_IORQ_R || bp_type == BPT_TYPE_IORQ_W;
        case BPT_TAB_IRQ:
            return bp_type == BPT_TYPE_IRQ || bp_type == BPT_TYPE_IRQ_SIG;
        case BPT_TAB_EVENTS:
            return bp_type == BPT_TYPE_HW_EVENT;
        case BPT_TAB_MISC:
            return bp_type == BPT_TYPE_SP_THRESHOLD || bp_type == BPT_TYPE_GLOBAL;
    }
    return false;
}

/**
 * @brief Typový pohled, do kterého patří typ breakpointu.
 * @param bp_type Typ breakpointu.
 * @return Typový pohled (neznámý typ = BPT_TAB_MISC).
 */
static en_BPT_TAB_FILTER bpt_tab_of_type(en_BPT_TYPE bp_type)
{
    for (int t = 0; t < BPT_TAB_FILTER_COUNT; t++)
        if (bpt_passes_tab_filter(bp_type, (en_BPT_TAB_FILTER)t)) return (en_BPT_TAB_FILTER)t;
    return BPT_TAB_MISC;
}

/**
 * @brief Složí text sloupce Target: adresa, rozsah, port, událost, práh SP podle typu.
 * @param bp       Breakpoint.
 * @param[out] out Výstup, vždy ukončený nulou.
 * @param out_sz   Velikost bufferu.
 */
static void bpt_format_target_text(const st_BPT *bp, char *out, size_t out_sz)
{
    if (!out || out_sz == 0) return;
    out[0] = '\0';

    switch (bp->type) {
        case BPT_TYPE_PC_EXEC:
        case BPT_TYPE_MEM_R:
        case BPT_TYPE_MEM_W:
            if (bp->addr_match_mode == BP_MATCH_RANGE) snprintf(out, out_sz, "0x%04X..0x%04X", bp->addr, bp->addr_end);
            else if (bp->addr_match_mode == BP_MATCH_MASK) snprintf(out, out_sz, "0x%04X & 0x%04X", bp->addr, bp->addr_mask);
            else snprintf(out, out_sz, "0x%04X", bp->addr);
            break;
        case BPT_TYPE_IORQ_R:
        case BPT_TYPE_IORQ_W:
            if (bp->port_match_mode == BP_MATCH_RANGE) snprintf(out, out_sz, "port 0x%04X..0x%04X", bp->port, bp->port_end);
            else if (bp->port_match_mode == BP_MATCH_MASK) snprintf(out, out_sz, "port 0x%04X & 0x%04X", bp->port, bp->port_mask);
            else snprintf(out, out_sz, "port 0x%04X", bp->port);
            break;
        case BPT_TYPE_IRQ:
            snprintf(out, out_sz, "IM%s%s%s%s", bp->im0_enabled ? "0" : "", bp->im1_enabled ? "1" : "", bp->im2_enabled ? "2" : "",
                     (bp->im0_enabled || bp->im1_enabled || bp->im2_enabled) ? "" : "(none)");
            break;
        case BPT_TYPE_IRQ_SIG:
            snprintf(out, out_sz, "mask 0x%02X", (unsigned)bp->irq_sig_source_mask);
            break;
        case BPT_TYPE_HW_EVENT:
            snprintf(out, out_sz, "%s", bp->event_name ? bp->event_name : _("(unnamed)"));
            break;
        case BPT_TYPE_SP_THRESHOLD:
            if (bp->sp_mode == BP_SP_WINDOW) snprintf(out, out_sz, "SP 0x%04X..0x%04X", bp->sp_threshold, bp->sp_upper);
            else snprintf(out, out_sz, "SP < 0x%04X", bp->sp_threshold);
            break;
        case BPT_TYPE_GLOBAL:
            snprintf(out, out_sz, "%s", _("(condition-based)"));
            break;
        default:
            snprintf(out, out_sz, "0x%04X", bp->addr);
            break;
    }
}

/**
 * @brief Je pravá část v pohledu, který má filtr (typový pohled nebo pohled skupiny)?
 * @param[out] text         Buffer textu filtru pohledu; smí být NULL.
 * @param[out] enabled_only Příznak "Enabled only" pohledu; smí být NULL.
 * @return true = pohled filtr má a výstupy jsou platné.
 */
static bool bpt_view_filter(char **text, bool **enabled_only)
{
    if (g_bw.view_group != BPT_VIEW_TYPE) {
        if (text) *text = g_bw.group_filter;
        if (enabled_only) *enabled_only = &g_bw.group_enabled_only;
        return true;
    }
    const int idx = BPT_ACTIVE_TAB_TO_FILTER(g_bpt_ui.active_tab);
    if (idx < 0 || idx >= BPT_TAB_FILTER_COUNT) return false;
    if (text) *text = g_bpt_ui.tab_filter_text[idx];
    if (enabled_only) *enabled_only = &g_bpt_ui.tab_filter_enabled_only[idx];
    return true;
}

/**
 * @brief Patří breakpoint do současného pohledu tabulky (bez ohledu na filtr)?
 * @param bpt Breakpoint.
 * @return true = patří do zvoleného typového pohledu, kořene nebo skupiny; ve stromu a v tabulce skupin false.
 */
static bool bpt_in_view(const st_BPT *bpt)
{
    if (g_bw.view_group != BPT_VIEW_TYPE) return bpt->parent == g_bw.view_group || (g_bw.view_group == BPT_VIEW_ROOT && bpt->parent < 0);
    const int idx = BPT_ACTIVE_TAB_TO_FILTER(g_bpt_ui.active_tab);
    if (idx < 0 || idx >= BPT_TAB_FILTER_COUNT) return false;
    return bpt_passes_tab_filter(bpt->type, (en_BPT_TAB_FILTER)idx);
}

/**
 * @brief Projde breakpoint filtrem současného pohledu?
 *
 * Text filtru se hledá ve jméně, podmínce a textu sloupce Target bez
 * ohledu na velikost písmen; "Enabled only" propustí jen povolené.
 *
 * @param bpt Breakpoint.
 * @return true = má se zobrazit (pohled bez filtru propustí vše).
 */
static bool bpt_passes_user_filter(const st_BPT *bpt)
{
    char *needle = NULL;
    bool *enabled_only = NULL;
    if (!bpt_view_filter(&needle, &enabled_only)) return true;
    if (*enabled_only && !bpt->enabled) return false;
    if (!needle[0]) return true;
    if (ui_filter_match(needle, bpt->name)) return true;
    if (ui_filter_match(needle, bpt->expr)) return true;
    char target[64];
    bpt_format_target_text(bpt, target, sizeof(target));
    return ui_filter_match(needle, target);
}

/**
 * @brief Spočítá počty pro levý panel a pro filtr jedním průchodem přes breakpointy.
 * @param[out] c Počty.
 */
static void bpt_count(BptCounts *c)
{
    const unsigned n = g_breakpoints.breakpoints->len;
    c->type[0] = n;
    c->type[BPT_TYPE_ROWS - 1] = g_breakpoints.groups->len;
    for (unsigned i = 0; i < n; i++) {
        const st_BPT *bpt = &g_array_index(g_breakpoints.breakpoints, st_BPT, i);
        c->type[1 + (int)bpt_tab_of_type(bpt->type)]++;
        if (bpt->parent < 0) c->root++;
        else c->group[bpt->parent]++;
        if (bpt_in_view(bpt)) {
            c->view_total++;
            if (bpt_passes_user_filter(bpt)) c->view_shown++;
        }
    }
}

/**
 * @brief Má skupina obsah (breakpoint nebo podskupinu)?
 * @param group_id ID skupiny.
 * @return true = smazání skupiny se dotkne dalších položek (jádro je přesune do kořene).
 */
static bool bpt_group_has_content(int group_id)
{
    for (unsigned i = 0; i < g_breakpoints.breakpoints->len; i++)
        if (g_array_index(g_breakpoints.breakpoints, st_BPT, i).parent == group_id) return true;
    for (unsigned i = 0; i < g_breakpoints.groups->len; i++)
        if (g_array_index(g_breakpoints.groups, st_BPTGROUP, i).parent == group_id) return true;
    return false;
}

/**
 * @brief Má vybraná položka nadřazenou skupinu?
 * @return true = položku lze vyjmout ze skupiny (Unparent).
 */
static bool bpt_selected_has_parent(void)
{
    if (g_bpt_ui.selected_id < 0) return false;
    if (g_bpt_ui.selected_type == BPT_ITEM_GROUP) {
        const st_BPTGROUP *grp = breakpoints_group_find_by_id(g_bpt_ui.selected_id);
        return grp && grp->parent >= 0;
    }
    const st_BPT *bpt = breakpoints_find_by_id(g_bpt_ui.selected_id);
    return bpt && bpt->parent >= 0;
}

/* ================================================================
 * Akce
 * ================================================================ */

/**
 * @brief Přesune skupinu pod jinou skupinu nebo do kořene.
 * @param group_id  ID skupiny.
 * @param parent_id Nová nadřazená skupina, -1 = kořen.
 */
static void bpt_group_set_parent(int group_id, int parent_id)
{
    st_DBGAPI_BPGRP_UPDATE_PARAM p;
    memset(&p, 0, sizeof(p));
    p.id = group_id;
    p.update_mask = DBGAPI_BPGRP_UM_PARENT;
    p.parent = parent_id;
    dbg_ui_bpgrp_update(&p);
}

/**
 * @brief Povolí nebo zakáže skupinu.
 * @param group_id ID skupiny.
 * @param enabled  Nový stav.
 */
static void bpt_group_set_enabled(int group_id, bool enabled)
{
    st_DBGAPI_BPGRP_UPDATE_PARAM p;
    memset(&p, 0, sizeof(p));
    p.id = group_id;
    p.update_mask = DBGAPI_BPGRP_UM_ENABLED;
    p.enabled = enabled;
    dbg_ui_bpgrp_update(&p);
}

/** @brief Vyjme vybranou položku ze skupiny do kořene (Unparent). */
static void bpt_unparent_selected(void)
{
    if (g_bpt_ui.selected_id < 0) return;
    if (g_bpt_ui.selected_type == BPT_ITEM_GROUP) bpt_group_set_parent(g_bpt_ui.selected_id, -1);
    else dbg_ui_bp_set_parent(g_bpt_ui.selected_id, -1);
}

/**
 * @brief Smaže skupinu a uklidí po ní výběr a pohled.
 *
 * Jádro maže jen skupinu samu: její breakpointy a podskupiny přesune do
 * kořene (breakpoints_group_remove()).
 *
 * @param group_id ID skupiny.
 */
static void bpt_delete_group_now(int group_id)
{
    if (!dbg_ui_bpgrp_remove(group_id)) return;
    if (g_bpt_ui.selected_type == BPT_ITEM_GROUP && g_bpt_ui.selected_id == group_id) g_bpt_ui.selected_id = -1;
    if (g_bw.view_group == group_id) g_bw.view_group = BPT_VIEW_TYPE;
}

/**
 * @brief Požadavek na smazání vybrané položky.
 *
 * Breakpoint a prázdná skupina se mažou hned; skupina s obsahem
 * (breakpointy nebo podskupiny) až po potvrzení, protože se její obsah
 * přesune do kořene.
 */
static void bpt_request_delete_selected(void)
{
    if (g_bpt_ui.selected_id < 0) return;
    if (g_bpt_ui.selected_type == BPT_ITEM_EVENT) {
        if (dbg_ui_bp_remove(g_bpt_ui.selected_id)) g_bpt_ui.selected_id = -1;
        return;
    }
    if (bpt_group_has_content(g_bpt_ui.selected_id)) {
        g_bw.confirm_group_id = g_bpt_ui.selected_id;
        g_bw.confirm_delete_group = true;
    } else {
        bpt_delete_group_now(g_bpt_ui.selected_id);
    }
}

/**
 * @brief Smaže všechny breakpointy, skupiny a proměnné přes frontu dbgapi.
 * @post Při úspěchu není nic vybráno a pohled skupiny se vrací na seznam Type.
 */
static void bpt_delete_all_now(void)
{
    if (!dbg_ui_bp_clear_all()) {
        bpt_status(true, "%s", _("Delete failed: the emulator did not respond in time."));
        return;
    }
    g_bpt_ui.selected_id = -1;
    g_bw.view_group = BPT_VIEW_TYPE;
    bpt_status(false, "%s", _("All breakpoints, groups and variables deleted."));
}

/**
 * @brief Cesta výchozího souboru breakpointů vyhodnocená proti konfiguračnímu adresáři.
 * @return Nově alokovaný řetězec (uvolnit g_free()), nebo NULL.
 */
static char *bpt_default_filepath(void)
{
    if (!g_breakpoints.default_file || !g_breakpoints.default_file[0]) return NULL;
    return sdlapp_paths_resolve_cfg(g_sdlapp->paths, g_breakpoints.default_file);
}

/**
 * @brief Uloží breakpointy do souboru a výsledek napíše do stavového řádku.
 *
 * Funkce jádra výsledek nevracejí (chybu píší jen na stderr); úspěch se
 * proto posuzuje podle souboru: musí po uložení existovat a mít čas změny
 * z doby uložení. Neúplný zápis (plný disk) tím poznat nejde.
 *
 * @param path Cesta; NULL = výchozí soubor.
 */
static void bpt_action_save(const char *path)
{
    char *def = path ? NULL : bpt_default_filepath();
    const char *target = path ? path : def;
    if (!target) {
        bpt_status(true, "%s", _("Save failed: no default file is set."));
        return;
    }
    const gint64 before = g_get_real_time() / G_USEC_PER_SEC;
    if (path) breakpoints_save_to_filepath(path);
    else breakpoints_save_to_file();
    GStatBuf st;
    /* 2 s vůle na zrnitost času změny souborového systému */
    if (g_stat(target, &st) == 0 && (gint64)st.st_mtime >= before - 2) bpt_status(false, _("Saved to %s"), target);
    else bpt_status(true, _("Save failed: %s"), target);
    g_free(def);
}

/**
 * @brief Nahradí breakpointy obsahem souboru přes frontu dbgapi a výsledek napíše do stavového řádku.
 *
 * Soubor čte emulační vlákno. Jádro stávající data smaže vždy; chybějící
 * soubor zanechá prázdný stav, což stavový řádek ohlásí jako chybu.
 *
 * @param path Cesta; NULL nebo prázdná = výchozí soubor.
 * @post Při provedeném příkazu není nic vybráno.
 */
static void bpt_action_load(const char *path)
{
    const bool use_default = (!path || !path[0]);
    char *def = use_default ? bpt_default_filepath() : NULL;
    const char *target = use_default ? def : path;
    const bool exists = target && g_file_test(target, G_FILE_TEST_IS_REGULAR);
    if (!dbg_ui_bp_load_from_file(use_default ? NULL : path)) {
        bpt_status(true, "%s", _("Load failed: the emulator did not respond in time."));
        g_free(def);
        return;
    }
    g_bpt_ui.selected_id = -1;
    g_bw.view_group = BPT_VIEW_TYPE;
    if (!exists) bpt_status(true, _("Load failed: file not found (%s). The list is now empty."), target ? target : "?");
    else bpt_status(false, _("Loaded %u breakpoints from %s"), breakpoints_count(), target);
    g_free(def);
}

/**
 * @brief Požadavek na načtení ze souboru: při existujících breakpointech nebo skupinách se nejdřív zeptá.
 * @param path Cesta; NULL nebo prázdná = výchozí soubor.
 */
static void bpt_request_load(const char *path)
{
    if (breakpoints_count() == 0 && breakpoints_group_count() == 0) {
        bpt_action_load(path);
        return;
    }
    g_strlcpy(g_bw.pending_load_path, path ? path : "", sizeof(g_bw.pending_load_path));
    g_bw.confirm_load = true;
}

/**
 * @brief Přidá breakpoint PC_EXEC s automatickým jménem na adresu z pole rychlého přidání.
 * @return true = breakpoint byl přidán a pole se vyprázdnilo.
 */
static bool bpt_quick_add(void)
{
    uint16_t addr;
    if (!bpt_parse_hex_input(g_bpt_ui.hex_input, &addr)) return false;
    int new_id = -1;
    if (!dbg_ui_bp_add(addr, &new_id)) {
        bpt_status(true, "%s", _("Add failed: the emulator did not respond in time."));
        return false;
    }
    g_bpt_ui.hex_input[0] = '\0';
    if (new_id >= 0) {
        /* jádro při přidání nechává jméno prázdné (breakpoints_add_auto()); automatické jméno složí až
         * zapnutí volby, proto se žádá zvlášť */
        st_DBGAPI_BP_UPDATE_PARAM p;
        memset(&p, 0, sizeof(p));
        p.id = new_id;
        p.update_mask = DBGAPI_BP_UM_AUTO_NAME;
        p.auto_name = true;
        dbg_ui_bp_update(&p);
        g_bpt_ui.selected_id = new_id;
        g_bpt_ui.selected_type = BPT_ITEM_EVENT;
    }
    return true;
}

/**
 * @brief Otevře souborový dialog okna.
 * @param key       Klíč dialogu.
 * @param title     Přeložený titulek.
 * @param filters   Filtr přípon.
 * @param overwrite true = dialog ukládání (s dotazem na přepsání).
 */
static void bpt_open_file_dialog(const char *key, const char *title, const char *filters, bool overwrite)
{
    IGFD::FileDialogConfig config;
    config.path = (g_breakpoints.default_file && g_breakpoints.default_file[0]) ? g_breakpoints.default_file : ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles;
    if (overwrite) config.flags |= ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_LISTS, config);
    ImGuiFileDialog::Instance()->OpenDialog(key, title, filters, config);
}

/* ================================================================
 * Kontextové nabídky
 * ================================================================ */

/**
 * @brief Společný konec nabídek: položka "Delete All", která otevře dotaz na smazání všeho.
 * @param label Popisek položky s ID (tvar z _L()).
 */
static void bpt_menu_delete_all(const char *label)
{
    const bool has_data = (breakpoints_group_count() > 0 || breakpoints_count() > 0);
    if (ImGui::MenuItem(label, NULL, false, has_data)) g_bw.confirm_delete_all = true;
}

/** @brief Nabídka stromu (pohled All): rozbalení, přidání, úprava, Unparent, mazání. */
static void bpt_render_context_menu(void)
{
    if (!ImGui::BeginPopup("##bpt_context")) return;

    if (ImGui::MenuItem(_L("Expand All##bpt"))) g_bpt_ui.request_expand_all = true;
    if (ImGui::MenuItem(_L("Collapse All##bpt"))) g_bpt_ui.request_collapse_all = true;
    ImGui::Separator();
    if (ImGui::MenuItem(_L("Add Breakpoint Event...##bpt"))) bpt_edit_panel_open(BPT_ITEM_EVENT, -1);
    if (ImGui::MenuItem(_L("Add Group...##bpt"))) bpt_edit_panel_open(BPT_ITEM_GROUP, -1);
    ImGui::Separator();

    const bool has_selection = (g_bpt_ui.selected_id >= 0);
    if (ImGui::MenuItem(_L("Edit row...##bpt"), NULL, false, has_selection)) bpt_edit_panel_open(g_bpt_ui.selected_type, g_bpt_ui.selected_id);
    if (ImGui::MenuItem(_L("Unparent##bpt"), NULL, false, has_selection && bpt_selected_has_parent())) bpt_unparent_selected();
    ImGui::Separator();
    if (ImGui::MenuItem(_L("Delete Row##bpt"), "Del", false, has_selection)) bpt_request_delete_selected();
    bpt_menu_delete_all(_L("Delete All##bpt"));

    ImGui::EndPopup();
}

/** @brief Nabídka tabulky breakpointů (typové pohledy a pohled skupiny): přidání, úprava, Unparent, mazání. */
static void bpt_render_filtered_context_menu(void)
{
    if (!ImGui::BeginPopup("##bpt_filtered_context")) return;

    if (ImGui::MenuItem(_L("Add Breakpoint Event...##bptf"))) bpt_edit_panel_open(BPT_ITEM_EVENT, -1);
    ImGui::Separator();

    const bool has_selection = (g_bpt_ui.selected_id >= 0 && g_bpt_ui.selected_type == BPT_ITEM_EVENT);
    if (ImGui::MenuItem(_L("Edit row...##bptf"), NULL, false, has_selection)) bpt_edit_panel_open(BPT_ITEM_EVENT, g_bpt_ui.selected_id);
    if (ImGui::MenuItem(_L("Unparent##bptf"), NULL, false, has_selection && bpt_selected_has_parent())) bpt_unparent_selected();
    ImGui::Separator();
    if (ImGui::MenuItem(_L("Delete Row##bptf"), "Del", false, has_selection)) bpt_request_delete_selected();
    bpt_menu_delete_all(_L("Delete All##bptf"));

    ImGui::EndPopup();
}

/** @brief Nabídka tabulky skupin: přidání, úprava, Unparent, smazání skupiny (obsah se přesune do kořene), smazání všeho. */
static void bpt_render_groups_context_menu(void)
{
    if (!ImGui::BeginPopup("##bpt_groups_context")) return;

    if (ImGui::MenuItem(_L("Add Group...##bptg"))) bpt_edit_panel_open(BPT_ITEM_GROUP, -1);
    ImGui::Separator();

    const bool has_selection = (g_bpt_ui.selected_id >= 0 && g_bpt_ui.selected_type == BPT_ITEM_GROUP);
    if (ImGui::MenuItem(_L("Edit row...##bptg"), NULL, false, has_selection)) bpt_edit_panel_open(BPT_ITEM_GROUP, g_bpt_ui.selected_id);
    if (ImGui::MenuItem(_L("Unparent##bptg"), NULL, false, has_selection && bpt_selected_has_parent())) bpt_unparent_selected();
    ImGui::Separator();
    if (ImGui::MenuItem(_L("Delete Group##bptg"), "Del", false, has_selection)) bpt_request_delete_selected();
    bpt_menu_delete_all(_L("Delete All##bptg"));

    ImGui::EndPopup();
}

/* ================================================================
 * Společné chování řádku breakpointu
 * ================================================================ */

/**
 * @brief Posune seznam na řádek breakpointu, pokud na něj čeká požadavek.
 *
 * Spotřebuje požadavek po zásahu breakpointu (scroll_to_last_triggered)
 * i požadavek z MCP Activity (pending_focus_id). Volá se před kreslením
 * řádku v pohledu, který je vidět.
 *
 * @param bpt Breakpoint kresleného řádku.
 */
static void bpt_consume_scroll(const st_BPT *bpt)
{
    if (g_bpt_ui.scroll_to_last_triggered && g_bpt_ui.last_triggered_id == bpt->id) {
        ImGui::SetScrollHereY(0.5f);
        g_bpt_ui.scroll_to_last_triggered = false;
    }
    if (g_bpt_ui.pending_focus_id > 0 && g_bpt_ui.pending_focus_id == bpt->id) {
        ImGui::SetScrollHereY(0.5f);
        g_bpt_ui.pending_focus_id = 0;
    }
}

/**
 * @brief Chování řádku breakpointu nad naposledy kreslenou položkou: výběr, dvojklik, nabídka a zdroj tahu.
 *
 * Levý i pravý klik řádek vybere, dvojklik otevře editor, pravý klik žádá
 * otevření nabídky daného pohledu. Tah myší nese položku "BPT_ITEM"; cíl
 * tahu má jen strom (skupina nebo prázdná plocha).
 *
 * @param bpt       Breakpoint.
 * @param open_menu Příznak, který pravý klik nastaví (odložené otevření nabídky mimo zásobník ID řádku).
 * @pre Hned po položce, která řádek nese (ImGui::Selectable()).
 */
static void bpt_event_interaction_handler(const st_BPT *bpt, bool *open_menu)
{
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        g_bpt_ui.selected_id = bpt->id;
        g_bpt_ui.selected_type = BPT_ITEM_EVENT;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) bpt_edit_panel_open(BPT_ITEM_EVENT, bpt->id);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && open_menu) *open_menu = true;

    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
        BptTreeItem item = {BPT_ITEM_EVENT, bpt->id, bpt->parent};
        ImGui::SetDragDropPayload("BPT_ITEM", &item, sizeof(item));
        ImGui::TextUnformatted(bpt->name ? bpt->name : "");
        ImGui::EndDragDropSource();
    }
}

/**
 * @brief Přijme tah položky "BPT_ITEM" nad naposledy kreslenou položkou a přesune ji pod danou skupinu.
 * @param parent_id Cílová skupina, -1 = kořen.
 */
static void bpt_accept_drop(int parent_id)
{
    if (!ImGui::BeginDragDropTarget()) return;
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("BPT_ITEM")) {
        const BptTreeItem *dropped = (const BptTreeItem *)payload->Data;
        if (dropped->type == BPT_ITEM_GROUP) {
            /* skupinu nelze vložit samu do sebe */
            if (dropped->id != parent_id) bpt_group_set_parent(dropped->id, parent_id);
        } else {
            dbg_ui_bp_set_parent(dropped->id, parent_id);
        }
    }
    ImGui::EndDragDropTarget();
}

/* ================================================================
 * Pohled All: strom
 * ================================================================ */

/**
 * @brief Podklad řádku stromu: barva zadaná uživatelem a podklad naposledy zasaženého breakpointu.
 * @param bg_rgb   Barva podkladu položky (0 = žádná).
 * @param last_hit true = řádek je naposledy zasažený breakpoint.
 * @param selected true = řádek je vybraný (podklad výběru a akcentní pruh vlevo).
 *
 * Podklad výběru se kreslí tady, pod obsahem řádku: položka řádku sahá
 * přes celou šířku okna a její vlastní podklad by zakryl zaškrtávátko a typ.
 */
static void bpt_tree_row_background(uint32_t bg_rgb, bool last_hit, bool selected)
{
    if (bg_rgb == 0x000000 && !last_hit && !selected) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    const float y = ImGui::GetCursorScreenPos().y;
    const ImVec2 min(window->WorkRect.Min.x, y);
    const ImVec2 max(window->WorkRect.Max.x, y + ImGui::GetFrameHeight());
    ImDrawList *dl = window->DrawList;
    if (selected) dl->AddRectFilled(min, max, ui_col(UI_COL_SELECTED));
    if (bg_rgb != 0x000000) dl->AddRectFilled(min, max, bpt_rgb_to_imu32(bg_rgb, 255));
    if (last_hit) dl->AddRectFilled(min, max, (UI_COL_AMBER & ~IM_COL32_A_MASK) | ((ImU32)BPT_HIT_TINT_ALPHA << IM_COL32_A_SHIFT));
    if (selected) dl->AddRectFilled(min, ImVec2(min.x + ui_px(UI_ACCENT_LINE_W), max.y), ui_col(UI_COL_ACCENT));
}

/** @brief [test] Svislá poloha posledního přeškrtnutí; záporná = zatím žádné. */
static float s_test_strike_y = -1.0f;
/** @brief [test] Obdélník položky posledního přeškrtnutého řádku. */
static ImVec4 s_test_strike_row;

/**
 * @brief Přeškrtne naposledy kreslenou položku (nadřazená skupina je vypnutá).
 *
 * Čára vede středem písmen řádku, ne středem položky: Selectable řádku
 * breakpointu začíná text u horní hrany (posunuté o odsazení z
 * ImGui::AlignTextToFramePadding()) a jeho položka sahá o stejný kus pod
 * text, střed položky proto ležel u spodní hrany písmen. Čára vede
 * středem velkého písmene H písma řádku (ImFontGlyph Y0 a Y1 vůči horní
 * hraně textu); písmo bez H dostane polovinu výšky písma.
 *
 * @param color  Barva čáry.
 * @param text_y Horní hrana textu položky v px obrazovky.
 * @pre Aktuální písmo je písmo textu položky.
 */
static void bpt_tree_strike(ImU32 color, float text_y)
{
    const ImVec2 p_min = ImGui::GetItemRectMin();
    const ImVec2 p_max = ImGui::GetItemRectMax();
    /* střed velkého písmene H v písmu řádku (Y0 a Y1 znaku jsou vůči horní hraně textu); bez znaku polovina výšky písma */
    const ImFontGlyph *gh = ImGui::GetFontBaked()->FindGlyphNoFallback((ImWchar)'H');
    const float mid = gh ? (gh->Y0 + gh->Y1) * 0.5f : ImGui::GetFontSize() * 0.5f;
    const float y_mid = floorf(text_y + mid);
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p_min.x, y_mid), ImVec2(p_max.x, y_mid), color, ui_border_px());
    s_test_strike_y = y_mid;
    s_test_strike_row = ImVec4(p_min.x, p_min.y, p_max.x, p_max.y);
}

extern "C" bool bpt_window_test_last_strike(float *line_y, float *row)
{
    if (line_y) *line_y = s_test_strike_y;
    if (row) {
        row[0] = s_test_strike_row.x;
        row[1] = s_test_strike_row.y;
        row[2] = s_test_strike_row.z;
        row[3] = s_test_strike_row.w;
    }
    return s_test_strike_y >= 0.0f;
}

/**
 * @brief Řádek breakpointu ve stromu: zaškrtávátko, typ, jméno a adresa vpravo.
 * @param bpt             Breakpoint (kopie, řádek smí měnit jádro přes dbgapi).
 * @param parent_disabled true = některá nadřazená skupina je vypnutá (řádek se přeškrtne).
 */
static void bpt_render_event(const st_BPT *bpt, bool parent_disabled)
{
    ImGui::PushID(bpt->id);
    bpt_consume_scroll(bpt);
    const bool is_selected = (g_bpt_ui.selected_id == bpt->id && g_bpt_ui.selected_type == BPT_ITEM_EVENT);
    bpt_tree_row_background(bpt->bg_rgb, g_bpt_ui.last_triggered_id == bpt->id, is_selected);

    bool enabled = bpt->enabled;
    if (ImGui::Checkbox("##en", &enabled)) dbg_ui_bp_set_enabled(bpt->id, enabled);
    ImGui::SameLine();

    /* typ ve sloupci šířky nejdelšího jména, aby jména breakpointů začínala pod sebou */
    float type_w;
    {
        UiMonoFontScope mono;
        type_w = ImGui::CalcTextSize("SP_THRESHOLD ").x;
        const float type_x = ImGui::GetCursorPosX();
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_ACCENT_TEXT);
        ImGui::TextUnformatted(bpt_type_to_string(bpt->type));
        ImGui::PopStyleColor();
        ImGui::SameLine(type_x + type_w);
    }

    const ImU32 fg = bpt_item_fg(bpt->fg_rgb);
    ImGui::PushStyleColor(ImGuiCol_Text, fg);
    char label[160];
    snprintf(label, sizeof(label), "%s###row", bpt->name ? bpt->name : "");
    ImGui::AlignTextToFramePadding();
    /* Selectable kreslí text o odsazení řádku (CurrLineTextBaseOffset) pod horní hranou kurzoru */
    const float text_y = ImGui::GetCursorScreenPos().y + ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;
    /* výběr kreslí bpt_tree_row_background(); položka sama jen průsvitný podklad pod myší */
    ImGui::Selectable(label, false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0.0f, ImGui::GetFrameHeight()));
    bpt_event_interaction_handler(bpt, &g_bpt_ui.open_context_menu);
    if (parent_disabled) bpt_tree_strike(fg, text_y);
    ImGui::PopStyleColor();

    /* adresa u pravého okraje */
    {
        UiMonoFontScope mono;
        char addr[16];
        snprintf(addr, sizeof(addr), "%04X", bpt->addr);
        const float w = ImGui::CalcTextSize("0x").x + ImGui::CalcTextSize(addr).x;
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - w);
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
        ImGui::TextUnformatted("0x");
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::TextUnformatted(addr);
    }
    ImGui::PopID();
}

/**
 * @brief Pořadí breakpointů ve stromu: podle adresy.
 * @param a,b Ukazatele na st_BPT.
 * @return Záporné, 0, kladné jako u qsort().
 */
static int bpt_compare_events_by_addr(const void *a, const void *b)
{
    const st_BPT *ea = (const st_BPT *)a;
    const st_BPT *eb = (const st_BPT *)b;
    if (ea->addr < eb->addr) return -1;
    if (ea->addr > eb->addr) return 1;
    return 0;
}

/**
 * @brief Pořadí skupin: podle `order`, pak jména bez ohledu na velikost písmen, pak ID.
 * @param ga,gb Skupiny.
 * @return true = @p ga patří před @p gb.
 */
static bool bpt_group_less(const st_BPTGROUP *ga, const st_BPTGROUP *gb)
{
    if (ga->order != gb->order) return ga->order < gb->order;
    const int cmp = g_ascii_strcasecmp(ga->name ? ga->name : "", gb->name ? gb->name : "");
    if (cmp != 0) return cmp < 0;
    return ga->id < gb->id;
}

/**
 * @brief Vykreslí breakpointy přímo v dané skupině (nebo v kořeni), seřazené podle adresy.
 * @param parent_id       ID skupiny, -1 = kořen.
 * @param parent_disabled true = některá nadřazená skupina je vypnutá.
 */
static void bpt_render_events_for_parent(int parent_id, bool parent_disabled)
{
    const unsigned count = g_breakpoints.breakpoints->len;
    std::vector<st_BPT> sorted;
    for (unsigned i = 0; i < count; i++) {
        const st_BPT *bpt = &g_array_index(g_breakpoints.breakpoints, st_BPT, i);
        if (bpt->parent == parent_id) sorted.push_back(*bpt);
    }
    if (sorted.empty()) return;
    qsort(sorted.data(), sorted.size(), sizeof(st_BPT), bpt_compare_events_by_addr);
    for (const st_BPT &b : sorted) bpt_render_event(&b, parent_disabled);
}

/**
 * @brief Vykreslí skupiny přímo pod danou skupinou (nebo v kořeni) a rekurzivně jejich obsah.
 * @param parent_id       ID skupiny, -1 = kořen.
 * @param parent_disabled true = některá nadřazená skupina je vypnutá.
 * @param depth           Hloubka vnoření (ochrana proti cyklu v datech).
 */
static void bpt_render_groups_for_parent(int parent_id, bool parent_disabled, int depth)
{
    if (depth > BPT_GROUP_DEPTH_MAX) return;
    std::vector<st_BPTGROUP> sorted;
    for (unsigned i = 0; i < g_breakpoints.groups->len; i++) {
        const st_BPTGROUP *grp = &g_array_index(g_breakpoints.groups, st_BPTGROUP, i);
        if (grp->parent == parent_id) sorted.push_back(*grp);
    }
    if (sorted.empty()) return;
    std::sort(sorted.begin(), sorted.end(), [](const st_BPTGROUP &a, const st_BPTGROUP &b) { return bpt_group_less(&a, &b); });

    for (const st_BPTGROUP &g : sorted) {
        const st_BPTGROUP *grp = &g;
        ImGui::PushID(grp->id);
        const ImU32 fg = bpt_item_fg(grp->fg_rgb);
        const bool grp_selected = (g_bpt_ui.selected_id == grp->id && g_bpt_ui.selected_type == BPT_ITEM_GROUP);
        bpt_tree_row_background(grp->bg_rgb, false, grp_selected);

        bool enabled = grp->enabled;
        if (ImGui::Checkbox("##en", &enabled)) bpt_group_set_enabled(grp->id, enabled);
        ImGui::SameLine();

        ImGui::PushStyleColor(ImGuiCol_Text, fg);
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
        if (g_bpt_ui.request_expand_all) ImGui::SetNextItemOpen(true);
        else if (g_bpt_ui.request_collapse_all) ImGui::SetNextItemOpen(false);

        char label[160];
        snprintf(label, sizeof(label), "%s###grp", grp->name ? grp->name : "");
        /* TreeNodeEx s ImGuiTreeNodeFlags_FramePadding kreslí text o max(FramePadding.y, odsazení řádku) pod horní hranou */
        const float text_y = ImGui::GetCursorScreenPos().y + ImMax(ImGui::GetStyle().FramePadding.y, ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset);
        const bool is_open = ImGui::TreeNodeEx(label, flags);

        if ((ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            g_bpt_ui.selected_id = grp->id;
            g_bpt_ui.selected_type = BPT_ITEM_GROUP;
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) bpt_edit_panel_open(BPT_ITEM_GROUP, grp->id);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) g_bpt_ui.open_context_menu = true;
        if (parent_disabled) bpt_tree_strike(fg, text_y);

        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
            BptTreeItem item = {BPT_ITEM_GROUP, grp->id, grp->parent};
            ImGui::SetDragDropPayload("BPT_ITEM", &item, sizeof(item));
            ImGui::TextUnformatted(grp->name ? grp->name : "");
            ImGui::EndDragDropSource();
        }
        bpt_accept_drop(grp->id);
        ImGui::PopStyleColor();

        if (is_open) {
            const bool child_disabled = parent_disabled || !grp->enabled;
            if (g_breakpoints.groups_first) {
                bpt_render_groups_for_parent(grp->id, child_disabled, depth + 1);
                bpt_render_events_for_parent(grp->id, child_disabled);
            } else {
                bpt_render_events_for_parent(grp->id, child_disabled);
                bpt_render_groups_for_parent(grp->id, child_disabled, depth + 1);
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
}

/**
 * @brief Pohled All: strom skupin a breakpointů, plocha pro puštění do kořene a nabídka.
 *
 * Bez breakpointů a bez skupin ukáže prázdný stav s návodem; nabídka
 * (Add Group...) je i tam dostupná pravým klikem.
 */
static void bpt_render_tree(void)
{
    const bool empty = (g_breakpoints.breakpoints->len == 0 && g_breakpoints.groups->len == 0);
    if (empty) {
        if (ui_empty_state(ICON_LC_CIRCLE_DOT, _("No breakpoints yet"), _("Type an address above, or right-click an instruction in the disassembly."),
                           _L("New Breakpoint##bpt_empty_new")))
            bpt_edit_panel_open(BPT_ITEM_EVENT, -1);
        if (ImGui::IsWindowHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) g_bpt_ui.open_context_menu = true;
    } else {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, ui_px(4.0f)));
        /* podklad položky pod myší je průsvitný: sahá přes celou šířku a kreslí se až po zaškrtávátku a typu */
        ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, (UI_COL_TEXT & ~IM_COL32_A_MASK) | ((ImU32)0x14 << IM_COL32_A_SHIFT));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, (UI_COL_TEXT & ~IM_COL32_A_MASK) | ((ImU32)0x24 << IM_COL32_A_SHIFT));
        if (g_breakpoints.groups_first) {
            bpt_render_groups_for_parent(-1, false, 0);
            bpt_render_events_for_parent(-1, false);
        } else {
            bpt_render_events_for_parent(-1, false);
            bpt_render_groups_for_parent(-1, false, 0);
        }
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();

        /* zbylá plocha: puštění položky sem ji vrací do kořene, pravý klik otevírá nabídku */
        ImVec2 avail = ImGui::GetContentRegionAvail();
        if (avail.y < ui_px(20.0f)) avail.y = ui_px(20.0f);
        ImGui::InvisibleButton("##bpt_drop_root", avail);
        bpt_accept_drop(-1);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) g_bpt_ui.open_context_menu = true;
    }
    g_bpt_ui.request_expand_all = false;
    g_bpt_ui.request_collapse_all = false;

    if (g_bpt_ui.open_context_menu) {
        ImGui::OpenPopup("##bpt_context");
        g_bpt_ui.open_context_menu = false;
    }
    bpt_render_context_menu();
}

/* ================================================================
 * Tabulka breakpointů a tabulka skupin
 * ================================================================ */

/**
 * @brief Text buňky tabulky bez vlastního chování (kliky patří řádku): svisle vystředěný, při přetečení s výpustkou.
 * @param text  Text; NULL = prázdný.
 * @param color Barva textu.
 * @param mono  true = neproporcionálním písmem.
 * @param right true = zarovnaný k pravé hraně buňky.
 * @param small true = písmem velikosti UI_FONT_SMALL.
 * @return true = text se do buňky nevešel celý.
 * @post Poslední položkou ImGui je plocha buňky (pro bublinu).
 */
static bool bpt_cell_text_ex(const char *text, ImU32 color, bool mono, bool right, bool small)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    const float h = ui_px(UI_TOOL_ROW_H);
    float w = ImGui::GetContentRegionAvail().x;
    if (w < 1.0f) w = 1.0f;
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + w, pos.y + h));
    /* účaří jako u prvků výšky UI_CONTROL_H v základním písmu, aby buňka řádek nezvýšila */
    const float base = floorf((h - ImGui::GetFontSize()) * 0.5f);
    bool clipped = false;
    if (text && *text) {
        ImFont *font = mono ? ui_font_mono() : NULL;
        if (font || small) ImGui::PushFont(font, small ? UI_FONT_SMALL : 0.0f);
        const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
        clipped = ts.x > w;
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(color));
        if (!right && clipped) {
            const float ty = floorf(bb.Min.y + (h - ts.y) * 0.5f);
            ImGui::RenderTextEllipsis(window->DrawList, ImVec2(bb.Min.x, ty), ImVec2(bb.Max.x, ty + ts.y), bb.Max.x, text, NULL, &ts);
        } else {
            ImGui::RenderTextClipped(bb.Min, bb.Max, text, NULL, &ts, ImVec2(right ? 1.0f : 0.0f, 0.5f), &bb);
        }
        ImGui::PopStyleColor();
        if (font || small) ImGui::PopFont();
    }
    ImGui::ItemSize(bb.GetSize(), base > 0.0f ? base : 0.0f);
    ImGui::ItemAdd(bb, 0);
    return clipped;
}

/**
 * @brief Text buňky tabulky základní velikostí písma (viz bpt_cell_text_ex()).
 * @param text  Text; NULL = prázdný.
 * @param color Barva textu.
 * @param mono  true = neproporcionálním písmem.
 * @param right true = zarovnaný k pravé hraně buňky.
 * @return true = text se do buňky nevešel celý.
 */
static bool bpt_cell_text(const char *text, ImU32 color, bool mono, bool right)
{
    return bpt_cell_text_ex(text, color, mono, right, false);
}

/**
 * @brief Text buňky tabulky malým neproporcionálním písmem (typ breakpointu).
 * @param text  Text; NULL = prázdný.
 * @param color Barva textu.
 * @return true = text se do buňky nevešel celý.
 */
static bool bpt_cell_text_small_mono(const char *text, ImU32 color)
{
    return bpt_cell_text_ex(text, color, true, false, true);
}

/**
 * @brief Položka přes celý řádek tabulky, která nese kliky, a nad ní zaškrtávátko povolení.
 * @param enabled  Stav zaškrtávátka; mění se na místě.
 * @param row_item Funkce volaná hned po položce řádku (obsluha výběru, dvojkliku, nabídky a tahu); smí být NULL.
 * @param ctx      Ukazatel předaný @p row_item (breakpoint nebo skupina řádku).
 * @return true = uživatel zaškrtávátko přepnul.
 * @pre V prvním sloupci řádku otevřeného ui_tool_table_row().
 * @post Poslední položkou ImGui je zaškrtávátko.
 */
static bool bpt_row_begin(bool *enabled, void (*row_item)(void *), void *ctx)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::SetNextItemAllowOverlap();
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::Selectable("##row", false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0.0f, ui_px(UI_TOOL_ROW_H)));
    ImGui::PopStyleColor();
    ui_test_mark("bpt.row"); /* naposledy kreslený řádek tabulky */
    if (row_item) row_item(ctx);
    ImGui::SetCursorScreenPos(pos);
    return ui_checkbox("##en", enabled);
}

/**
 * @brief Chování řádku tabulky breakpointů.
 * @param ctx Ukazatel na st_BPT řádku.
 */
static void bpt_bp_row_item(void *ctx)
{
    bpt_event_interaction_handler((const st_BPT *)ctx, &g_bpt_ui.open_filtered_context);
}

/**
 * @brief Chování řádku tabulky skupin: výběr, dvojklik otevře editor, pravý klik žádá nabídku.
 * @param ctx Ukazatel na st_BPTGROUP řádku.
 */
static void bpt_group_row_item(void *ctx)
{
    const st_BPTGROUP *grp = (const st_BPTGROUP *)ctx;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        g_bpt_ui.selected_id = grp->id;
        g_bpt_ui.selected_type = BPT_ITEM_GROUP;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) bpt_edit_panel_open(BPT_ITEM_GROUP, grp->id);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) g_bpt_ui.open_groups_context = true;
}

/**
 * @brief Otevře odloženou nabídku tabulky a pravým klikem na prázdnou plochu ji vyžádá.
 * @param flag     Příznak odloženého otevření.
 * @param popup_id ID nabídky.
 * @pre Hned po ui_tool_table_end() nebo po prázdném stavu.
 */
static void bpt_table_context(bool *flag, const char *popup_id)
{
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
        !ImGui::IsPopupOpen(popup_id))
        *flag = true;
    if (*flag) {
        ImGui::OpenPopup(popup_id);
        *flag = false;
    }
}

/**
 * @brief Tabulka breakpointů současného pohledu (typový pohled, kořen nebo skupina), nebo prázdný stav.
 * @param c Počty tohoto snímku.
 */
static void bpt_render_bp_table(const BptCounts *c)
{
    if (c->view_total == 0) {
        const bool none_at_all = (g_breakpoints.breakpoints->len == 0);
        const char *title = none_at_all ? _("No breakpoints yet")
                                        : ((g_bw.view_group != BPT_VIEW_TYPE) ? _("No breakpoints in this group.") : _("No breakpoints of this type."));
        if (ui_empty_state(ICON_LC_CIRCLE_DOT, title, _("Type an address above, or right-click an instruction in the disassembly."),
                           _L("New Breakpoint##bpt_empty_new")))
            bpt_edit_panel_open(BPT_ITEM_EVENT, -1);
    } else if (c->view_shown == 0) {
        if (ui_empty_state_ex(ICON_LC_SEARCH, _("No breakpoints match the filter."), NULL, _L("Clear Filter##bpt_empty_clear"), NULL)) {
            char *text = NULL;
            bool *enabled_only = NULL;
            if (bpt_view_filter(&text, &enabled_only)) {
                text[0] = '\0';
                *enabled_only = false;
            }
        }
    } else if (ui_tool_table_begin("##bpt_table", 9, ImGuiTableFlags_None)) {
        ImGui::TableSetupColumn("##en", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, ui_px(UI_CHECKBOX_SIZE));
        ImGui::TableSetupColumn(_("ID"), ImGuiTableColumnFlags_WidthFixed, ui_px(BPT_COL_ID_W));
        /* šířky podle textu v písmu, kterým se sloupec kreslí (záhlaví a typ malým písmem) */
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        char own_upper[32];
        ui_text_upper(own_upper, sizeof(own_upper), _("Own"));
        const float own_w = ceilf(ImGui::CalcTextSize(own_upper).x);
        ImGui::PopFont();
        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
        const float type_w = ceilf(ImGui::CalcTextSize("SP_THRESHOLD").x);
        ImGui::PopFont();
        ImGui::TableSetupColumn(_("Own"), ImGuiTableColumnFlags_WidthFixed, own_w);
        ImGui::TableSetupColumn(_("Type"), ImGuiTableColumnFlags_WidthFixed, type_w);
        ImGui::TableSetupColumn(_("Group"), ImGuiTableColumnFlags_WidthFixed, ui_px(BPT_COL_GROUP_W));
        ImGui::TableSetupColumn(_("Label"), ImGuiTableColumnFlags_WidthStretch, BPT_COL_LABEL_WEIGHT);
        ImGui::TableSetupColumn(_("Target"), ImGuiTableColumnFlags_WidthFixed, ui_px(BPT_COL_TARGET_W));
        ImGui::TableSetupColumn(_("Condition"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn(_("Hits"), ImGuiTableColumnFlags_WidthFixed, ui_px(BPT_COL_HITS_W));
        ui_tool_table_headers();

        /* ID řádků se sbírají předem: zápis přes dbgapi během kreslení smí pole breakpointů přesunout */
        std::vector<int> ids;
        ids.reserve(c->view_shown);
        for (unsigned i = 0; i < g_breakpoints.breakpoints->len; i++) {
            const st_BPT *b = &g_array_index(g_breakpoints.breakpoints, st_BPT, i);
            if (bpt_in_view(b) && bpt_passes_user_filter(b)) ids.push_back(b->id);
        }
        for (int id : ids) {
            st_BPT *bpt = breakpoints_find_by_id(id);
            if (!bpt) continue;
            const bool selected = (g_bpt_ui.selected_id == id && g_bpt_ui.selected_type == BPT_ITEM_EVENT);
            const bool last_hit = (g_bpt_ui.last_triggered_id == id);
            ImGui::PushID(id);
            ui_tool_table_row(selected);
            bpt_consume_scroll(bpt);
            if (last_hit)
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, (UI_COL_AMBER & ~IM_COL32_A_MASK) | ((ImU32)BPT_HIT_TINT_ALPHA << IM_COL32_A_SHIFT));
            else if (bpt->bg_rgb != 0x000000) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, bpt_rgb_to_imu32(bpt->bg_rgb, 255));

            bool enabled = bpt->enabled;
            const bool toggled = bpt_row_begin(&enabled, bpt_bp_row_item, bpt);

            char buf[64];
            ImGui::TableSetColumnIndex(1);
            snprintf(buf, sizeof(buf), "#%d", bpt->id);
            bpt_cell_text(buf, UI_COL_TEXT_SECONDARY, true, false);

            ImGui::TableSetColumnIndex(2);
            owner_badge_render_cell(bpt->cmd_origin);

            ImGui::TableSetColumnIndex(3);
            bpt_cell_text_small_mono(bpt_type_to_string(bpt->type), UI_COL_ACCENT_TEXT);

            ImGui::TableSetColumnIndex(4);
            if (bpt->parent >= 0) {
                const st_BPTGROUP *grp = breakpoints_group_find_by_id(bpt->parent);
                if (grp && grp->name && grp->name[0]) bpt_cell_text(grp->name, UI_COL_TEXT, false, false);
                else bpt_cell_text("?", UI_COL_TEXT_SECONDARY, false, false);
            } else {
                bpt_cell_text("-", UI_COL_TEXT_SECONDARY, false, false);
            }

            ImGui::TableSetColumnIndex(5);
            const bool named = (bpt->name && bpt->name[0]);
            if (bpt_cell_text(named ? bpt->name : _("(unnamed)"), named ? bpt_item_fg(bpt->fg_rgb) : (ImU32)UI_COL_TEXT_SECONDARY, false, false) && named)
                ui_tooltip(bpt->name);

            ImGui::TableSetColumnIndex(6);
            bpt_format_target_text(bpt, buf, sizeof(buf));
            if (bpt_cell_text(buf, UI_COL_TEXT, true, false)) ui_tooltip(buf);

            ImGui::TableSetColumnIndex(7);
            if (bpt->expr && bpt->expr[0]) {
                if (bpt_cell_text(bpt->expr, UI_COL_TEXT_SECONDARY, true, false)) ui_tooltip(bpt->expr);
            } else {
                bpt_cell_text("-", UI_COL_TEXT_SECONDARY, true, false);
            }

            ImGui::TableSetColumnIndex(8);
            snprintf(buf, sizeof(buf), "%llu", (unsigned long long)bpt->hits);
            bpt_cell_text(buf, bpt->hits > 0 ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY, true, true);

            ImGui::PopID();
            /* zápis až po dokreslení řádku: ukazatel bpt po něm nemusí platit */
            if (toggled) dbg_ui_bp_set_enabled(id, enabled);
        }
        ui_tool_table_end();
    }

    bpt_table_context(&g_bpt_ui.open_filtered_context, "##bpt_filtered_context");
    bpt_render_filtered_context_menu();
}

/**
 * @brief Pohled Groups: tabulka všech skupin (pořadí jako v jádře), nebo prázdný stav.
 * @param c Počty tohoto snímku.
 */
static void bpt_render_groups_table(const BptCounts *c)
{
    if (g_breakpoints.groups->len == 0) {
        if (ui_empty_state(ICON_LC_FOLDER, _("No groups defined."), _("Groups switch several breakpoints on and off at once."),
                           _L("New Group##bpt_empty_newgrp")))
            bpt_edit_panel_open(BPT_ITEM_GROUP, -1);
    } else if (ui_tool_table_begin("##bpt_groups_table", 5, ImGuiTableFlags_None)) {
        ImGui::TableSetupColumn("##gen", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoResize, ui_px(UI_CHECKBOX_SIZE));
        ImGui::TableSetupColumn(_("ID"), ImGuiTableColumnFlags_WidthFixed, ui_px(BPT_COL_ID_W));
        ImGui::TableSetupColumn(_("Name"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn(_("Parent"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn(_("Breakpoints"), ImGuiTableColumnFlags_WidthFixed, ui_field_width("BREAKPOINTS"));
        ui_tool_table_headers();

        std::vector<int> ids;
        for (unsigned i = 0; i < g_breakpoints.groups->len; i++) ids.push_back(g_array_index(g_breakpoints.groups, st_BPTGROUP, i).id);
        for (int id : ids) {
            st_BPTGROUP *grp = breakpoints_group_find_by_id(id);
            if (!grp) continue;
            ImGui::PushID(id);
            ui_tool_table_row(g_bpt_ui.selected_id == id && g_bpt_ui.selected_type == BPT_ITEM_GROUP);
            if (grp->bg_rgb != 0x000000) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, bpt_rgb_to_imu32(grp->bg_rgb, 255));

            bool enabled = grp->enabled;
            const bool toggled = bpt_row_begin(&enabled, bpt_group_row_item, grp);

            char buf[32];
            ImGui::TableSetColumnIndex(1);
            snprintf(buf, sizeof(buf), "#%d", grp->id);
            bpt_cell_text(buf, UI_COL_TEXT_SECONDARY, true, false);

            ImGui::TableSetColumnIndex(2);
            const bool named = (grp->name && grp->name[0]);
            bpt_cell_text(named ? grp->name : _("(unnamed)"), named ? bpt_item_fg(grp->fg_rgb) : (ImU32)UI_COL_TEXT_SECONDARY, false, false);

            ImGui::TableSetColumnIndex(3);
            if (grp->parent >= 0) {
                const st_BPTGROUP *par = breakpoints_group_find_by_id(grp->parent);
                if (par && par->name && par->name[0]) bpt_cell_text(par->name, UI_COL_TEXT, false, false);
                else bpt_cell_text("?", UI_COL_TEXT_SECONDARY, false, false);
            } else {
                bpt_cell_text("-", UI_COL_TEXT_SECONDARY, false, false);
            }

            ImGui::TableSetColumnIndex(4);
            const auto it = c->group.find(id);
            const size_t nbp = (it != c->group.end()) ? it->second : 0;
            snprintf(buf, sizeof(buf), "%zu", nbp);
            bpt_cell_text(buf, nbp > 0 ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY, true, true);

            ImGui::PopID();
            if (toggled) bpt_group_set_enabled(id, enabled);
        }
        ui_tool_table_end();
    }

    bpt_table_context(&g_bpt_ui.open_groups_context, "##bpt_groups_context");
    bpt_render_groups_context_menu();
}

/* ================================================================
 * Části okna
 * ================================================================ */

/** @brief Nabídková lišta okna: "File" a "Settings". */
static void bpt_render_menu(void)
{
    if (!ui_tool_menubar_begin()) return;

    if (ImGui::BeginMenu(_L("File##bpt"))) {
        if (ImGui::MenuItem(_L("Load Default##bpt"))) bpt_request_load(NULL);
        ui_tooltip(_("Replace all breakpoints with the content of the default file."));
        if (ImGui::MenuItem(_L("Save##bpt"))) bpt_action_save(NULL);
        ui_tooltip(_("Save breakpoints to file (an empty state overwrites the file too)."));
        ImGui::Separator();
        if (ImGui::MenuItem(_L("Load...##bpt"))) bpt_open_file_dialog("BptLoadDialog", _("Load Breakpoints From..."), ".bpt,.*", false);
        ui_tooltip(_("Replace all breakpoints with the content of a chosen file."));
        if (ImGui::MenuItem(_L("Save As...##bpt"))) bpt_open_file_dialog("BptSaveDialog", _("Save Breakpoints As..."), ".bpt", true);
        ImGui::Separator();
        if (ImGui::MenuItem(_L("Hide##bpt"), "Alt+B")) g_gui->showBreakpointsWindow = false;
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu(_L("Settings##bpt"))) {
        if (ImGui::MenuItem(_L("Auto Load##bpt"), NULL, g_breakpoints.auto_load ? true : false)) g_breakpoints.auto_load = !g_breakpoints.auto_load;
        if (ImGui::MenuItem(_L("Auto Save##bpt"), NULL, g_breakpoints.auto_save ? true : false)) g_breakpoints.auto_save = !g_breakpoints.auto_save;
        ImGui::Separator();
        if (ImGui::MenuItem(_L("Default BPT file...##bpt")))
            bpt_open_file_dialog("BptDefaultFileDialog", _("Select Default BPT File"), ".bpt,.*", false);
        if (g_breakpoints.default_file && g_breakpoints.default_file[0]) {
            /* současná cesta zašedle pod položkou */
            ImGui::Indent();
            ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
            ImGui::TextUnformatted(g_breakpoints.default_file);
            ImGui::PopStyleColor();
            ImGui::Unindent();
        }
        ImGui::Separator();
        if (ImGui::MenuItem(_L("Groups First##bpt"), NULL, g_breakpoints.groups_first ? true : false))
            g_breakpoints.groups_first = !g_breakpoints.groups_first;
        ImGui::EndMenu();
    }
    ui_tool_menubar_end();
}

/**
 * @brief Pole adresy rychlého přidání: předpona "0x" uvnitř pole, zástupný text "address", jen hex znaky.
 * @return true = uživatel v poli stiskl Enter.
 * @pre Uvnitř nástrojové lišty (platí rozestupy ui_layout_push()).
 */
static bool bpt_addr_field(void)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    ImGuiContext &g = *GImGui;
    ui_toolbar_item();
    UiMonoFontScope mono;
    const float h = ui_px(UI_CONTROL_H);
    const float pad_x = ui_px(UI_CONTROL_PAD_X);
    const float rounding = ui_px(UI_RADIUS_CONTROL);
    const char *hint = _("address");
    const float prefix_w = ceilf(ImGui::CalcTextSize("0x", NULL, false).x);
    const float input_w = ceilf(ImMax(ImGui::CalcTextSize(hint, NULL, false).x, ImGui::CalcTextSize("FFFF", NULL, false).x)) + 2.0f * pad_x;
    const float lead_w = pad_x + prefix_w;
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + lead_w + input_w, pos.y + h));
    const ImGuiID input_id = window->GetID("##bpt_hex");

    ImGui::BeginGroup();
    const bool active = g.ActiveId == input_id;
    const bool hovered = g.HoveredIdPreviousFrame == input_id;
    window->DrawList->AddRectFilled(bb.Min, bb.Max, ImGui::GetColorU32(active ? ImGuiCol_FrameBgActive : (hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg)),
                                    rounding);
    window->DrawList->AddText(ImVec2(floorf(pos.x + pad_x), floorf(pos.y + (h - ImGui::GetFontSize()) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), "0x");
    ImGui::Dummy(ImVec2(lead_w, h));
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ui_px(2.0f), ImGui::GetStyle().FramePadding.y));
    ImGui::SetNextItemWidth(input_w);
    const bool enter = ImGui::InputTextWithHint("##bpt_hex", hint, g_bpt_ui.hex_input, sizeof(g_bpt_ui.hex_input),
                                                ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(3);
    window->DrawList->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER_CONTROL), rounding, 0, ui_border_px());
    ImGui::EndGroup();
    return enter;
}

/**
 * @brief Nástrojová lišta: adresa a Add, New..., filtr a Enabled only.
 * @param c Počty tohoto snímku.
 */
static void bpt_render_toolbar(const BptCounts *c)
{
    ui_toolbar_begin("bpt_toolbar");

    const bool enter = bpt_addr_field();
    ui_tooltip(_("Address of a new execution breakpoint (hex). Enter adds it."));
    uint16_t addr;
    const bool valid = bpt_parse_hex_input(g_bpt_ui.hex_input, &addr);
    const bool add = ui_toolbar_button(_L("Add##bpt"), ICON_LC_PLUS, valid, _("Add an execution breakpoint (PC_EXEC) at this address."));
    if ((add || enter) && valid) bpt_quick_add();

    const bool new_bp = ui_toolbar_button(_L("New...##bpt_new"), NULL, true, _("Open the editor of a new breakpoint (any type, condition, action)."));
    ui_test_mark("bpt.new");
    if (new_bp) bpt_edit_panel_open(BPT_ITEM_EVENT, -1);

    char *text = NULL;
    bool *enabled_only = NULL;
    const bool has_filter = bpt_view_filter(&text, &enabled_only);
    static char no_text[4] = "";
    static bool no_flag = false;
    ImGui::BeginDisabled(!has_filter);
    ui_filter_field("bpt_filter", has_filter ? text : no_text, has_filter ? BPT_TAB_FILTER_TEXT_LEN : (int)sizeof(no_text),
                    _("Filter by label, condition or target"), has_filter ? c->view_shown : 0, has_filter ? c->view_total : 0, BPT_FILTER_W);
    ImGui::EndDisabled();
    bpt_tooltip_any(has_filter ? _("Filter matches the label, the condition and the target (case-insensitive substring).")
                               : _("The filter works in the type lists and in a group. The All tree and the Groups table show everything."));
    ui_toolbar_item();
    ImGui::BeginDisabled(!has_filter);
    ui_checkbox(_L("Enabled only##bpt_filter_enbo"), has_filter ? enabled_only : &no_flag);
    ImGui::EndDisabled();
    bpt_tooltip_any(_("Show only enabled breakpoints."));

    ui_toolbar_end();
}

/**
 * @brief Řádky skupin levého panelu pod danou nadřazenou skupinou (rekurzivně, s odsazením).
 * @param children Skupiny podle ID nadřazené skupiny (-1 = kořen), každý seznam už seřazený.
 * @param parent   ID nadřazené skupiny.
 * @param depth    Hloubka vnoření.
 * @param c        Počty tohoto snímku.
 */
static void bpt_side_groups(const std::unordered_map<int, std::vector<const st_BPTGROUP *>> &children, int parent, int depth, const BptCounts *c)
{
    if (depth > BPT_GROUP_DEPTH_MAX) return;
    const auto it = children.find(parent);
    if (it == children.end()) return;
    for (const st_BPTGROUP *grp : it->second) {
        /* kopie: zápis povolení přes dbgapi smí pole skupin přesunout */
        const int id = grp->id;
        bool enabled = grp->enabled;
        bool check_changed = false;
        char row_id[32];
        snprintf(row_id, sizeof(row_id), "##g%d", id);
        const auto cnt = c->group.find(id);
        const bool picked = ui_group_panel_row(row_id, (grp->name && grp->name[0]) ? grp->name : _("(unnamed)"), (cnt != c->group.end()) ? cnt->second : 0,
                                               g_bw.view_group == id, depth, &enabled, &check_changed);
        if (picked) g_bw.view_group = id;
        bpt_side_groups(children, id, depth + 1, c);
        if (check_changed) bpt_group_set_enabled(id, enabled);
    }
}

/**
 * @brief Levý panel: seznam Type s počty a pod ním seznam Groups s povolením a počty členů.
 * @param c Počty tohoto snímku.
 */
static void bpt_render_side(const BptCounts *c)
{
    if (ui_group_panel_begin("##bpt_side", BPT_SIDE_W)) {
        const char *type_names[BPT_TYPE_ROWS] = {_("All"), "EXEC", _("Memory"), "I/O", "IRQ", _("Events"), _("Misc"), _("Groups")};
        ui_group_panel_caption(_("Type"));
        for (int i = 0; i < BPT_TYPE_ROWS; i++) {
            char row_id[32];
            snprintf(row_id, sizeof(row_id), "##t%d", i);
            if (ui_group_panel_row(row_id, type_names[i], c->type[i], g_bw.view_group == BPT_VIEW_TYPE && (int)g_bpt_ui.active_tab == i, 0, NULL, NULL)) {
                g_bpt_ui.active_tab = (unsigned)i;
                g_bw.view_group = BPT_VIEW_TYPE;
            }
        }

        ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP)));
        ui_group_panel_caption(_("Groups"));
        if (ui_group_panel_row("##root", _("(root)"), c->root, g_bw.view_group == BPT_VIEW_ROOT, 0, NULL, NULL)) g_bw.view_group = BPT_VIEW_ROOT;

        /* skupiny podle nadřazené skupiny; skupina s neexistujícím rodičem se řadí do kořene */
        std::unordered_map<int, std::vector<const st_BPTGROUP *>> children;
        for (unsigned i = 0; i < g_breakpoints.groups->len; i++) {
            const st_BPTGROUP *grp = &g_array_index(g_breakpoints.groups, st_BPTGROUP, i);
            const int parent = (grp->parent >= 0 && breakpoints_group_find_by_id(grp->parent)) ? grp->parent : -1;
            children[parent].push_back(grp);
        }
        for (auto &kv : children) std::sort(kv.second.begin(), kv.second.end(), bpt_group_less);
        bpt_side_groups(children, -1, 0, c);
    }
    ui_group_panel_end();
}

/**
 * @brief Stavový řádek: vlevo výsledek poslední souborové akce, vpravo počty.
 * @param c Počty tohoto snímku.
 */
static void bpt_render_statusline(const BptCounts *c)
{
    char right[128];
    snprintf(right, sizeof(right), _("%zu breakpoints, %zu groups"), c->type[0], c->type[BPT_TYPE_ROWS - 1]);
    ui_statusline(g_bw.status, g_bw.status_error, right);
}

/** @brief Potvrzovací dotazy okna: smazání všeho, smazání skupiny s obsahem, nahrazení ze souboru. */
static void bpt_render_modals(void)
{
    char text[1400];

    snprintf(text, sizeof(text), _("Delete all %u breakpoints and %u groups?\nBreakpoint variables are deleted too. This cannot be undone."),
             breakpoints_count(), breakpoints_group_count());
    if (ui_confirm_modal("bpt_confirm_delall", &g_bw.confirm_delete_all, _("Delete All Breakpoints?"), text, _L("Delete All##bpt_confirm_delall_yes"),
                         true) == 1)
        bpt_delete_all_now();

    const st_BPTGROUP *grp = g_bw.confirm_delete_group ? breakpoints_group_find_by_id(g_bw.confirm_group_id) : NULL;
    if (g_bw.confirm_delete_group && !grp) g_bw.confirm_delete_group = false; /* skupina mezitím zanikla */
    snprintf(text, sizeof(text), _("Delete the group \"%s\"?\nIts breakpoints and subgroups are kept and move to the root."), (grp && grp->name) ? grp->name : "");
    if (ui_confirm_modal("bpt_confirm_delgrp", &g_bw.confirm_delete_group, _("Delete Group?"), text, _L("Delete##bpt_confirm_delgrp_yes"), true) == 1)
        bpt_delete_group_now(g_bw.confirm_group_id);

    char *def = g_bw.pending_load_path[0] ? NULL : bpt_default_filepath();
    snprintf(text, sizeof(text), "%s\n%s", _("Replace all current breakpoints, groups and variables with the content of:"),
             g_bw.pending_load_path[0] ? g_bw.pending_load_path : (def ? def : "?"));
    g_free(def);
    if (ui_confirm_modal("bpt_confirm_load", &g_bw.confirm_load, _("Replace All Breakpoints?"), text, _L("Replace##bpt_confirm_load_yes"), true) == 1)
        bpt_action_load(g_bw.pending_load_path);
}

/** @brief Souborové dialogy okna: načtení (přes dotaz), uložení a volba výchozího souboru. */
static void bpt_render_file_dialogs(void)
{
    ImGuiFileDialog *fd = ImGuiFileDialog::Instance();
    if (ui_file_dialog_display("BptLoadDialog")) {
        if (fd->IsOk()) bpt_request_load(fd->GetFilePathName().c_str());
        fd->Close();
    }
    if (ui_file_dialog_display("BptSaveDialog")) {
        if (fd->IsOk()) bpt_action_save(fd->GetFilePathName().c_str());
        fd->Close();
    }
    if (ui_file_dialog_display("BptDefaultFileDialog")) {
        if (fd->IsOk()) {
            /* řetězec vlastní jádro a uvolňuje ho g_free() */
            if (g_breakpoints.default_file) g_free(g_breakpoints.default_file);
            g_breakpoints.default_file = g_strdup(fd->GetFilePathName().c_str());
        }
        fd->Close();
    }
}

/**
 * @brief Ukončí zvýraznění naposledy zasaženého breakpointu, když emulace běží dál nebo se PC posunul.
 *
 * Zprávu o pokračování emulace jádro neposílá; stav se proto pozná
 * z příznaku pauzy a z PC zapamatovaného při zásahu.
 */
static void bpt_expire_last_triggered(void)
{
    const int cur = g_bpt_ui.last_triggered_id;
    if (cur < 0) {
        g_bw.last_seen_trig_id = -1;
    } else if (cur != g_bw.last_seen_trig_id) {
        g_bw.last_seen_trig_id = cur;
        g_bw.pc_at_trig = g_mzarch_main.cpu->pc;
    } else if (!EMULATOR_TEST_PAUSED || g_mzarch_main.cpu->pc != g_bw.pc_at_trig) {
        g_bpt_ui.last_triggered_id = -1;
        g_bpt_ui.scroll_to_last_triggered = false;
        g_bw.last_seen_trig_id = -1;
    }
}

/**
 * @brief Převezme požadavek disassembleru "Show N Breakpoints at ... in BP List".
 * @post Pohled EXEC s adresou ve filtru; příznak požadavku je vynulovaný.
 */
static void bpt_consume_pending_filter(void)
{
    if (!g_bpt_ui.pending_filter_active) return;
    g_bpt_ui.pending_filter_active = false;
    g_bw.view_group = BPT_VIEW_TYPE;
    g_bpt_ui.active_tab = BPT_FILTER_TO_ACTIVE_TAB(BPT_TAB_EXEC);
    snprintf(g_bpt_ui.tab_filter_text[BPT_TAB_EXEC], BPT_TAB_FILTER_TEXT_LEN, "0x%04X", g_bpt_ui.pending_filter_addr);
    g_bpt_ui.tab_filter_enabled_only[BPT_TAB_EXEC] = false;
}

/**
 * @brief Vykreslí okno Breakpoints a jeho souborové dialogy.
 * @param p_open Příznak otevření okna; křížek, Esc a Alt+B ho nastaví na false.
 * @pre UI vlákno, uvnitř snímku ImGui; *p_open je true.
 */
static void bpt_render_window(bool *p_open)
{
    if (!g_bpt_ui.initialized) bpt_state_init();

    const st_UI_WINDOW_SPEC win_spec = {_("Breakpoints##bpt_main"), "Breakpoints##bpt_main##Breakpoints##bpt_main", BPT_WIN_W, BPT_WIN_H, BPT_WIN_MIN_W,
                                        BPT_WIN_MIN_H, ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoCollapse, UI_WINDOW_PLACE_PORTRAIT,
                                        UI_WINDOW_KIND_TOOL};
    if (!ui_window_begin(&win_spec, p_open)) {
        ui_window_end();
        bpt_render_file_dialogs();
        return;
    }

    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    bool close = false;
    if (focused) {
        /* Alt+B při fokusu okno zavírá; stisk, který okno právě otevřel, se nepočítá. Vlastní
         * zkratka má přednost: klávesa se zamkne, aby ji globální zkratky v rámu okna
         * (ui_window_end()) nevykonaly podruhé a okno znovu neotevřely. Alt+Shift+B je
         * globální zkratka okna Bookmarks, okno ji nechává jí. */
        const ImGuiIO &io = ImGui::GetIO();
        if (g_bpt_ui.opened_via_alt_b) g_bpt_ui.opened_via_alt_b = false;
        else if (io.KeyAlt && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_B, false)) {
            close = true;
            ui_window_key_consume(ImGuiKey_B);
        }
    }
    if (ui_window_escape_pressed()) close = true;
    if (close) {
        *p_open = false;
        ui_window_end();
        return;
    }

    bpt_expire_last_triggered();
    bpt_consume_pending_filter();
    if (g_bw.view_group >= 0 && !breakpoints_group_find_by_id(g_bw.view_group)) g_bw.view_group = BPT_VIEW_TYPE;
    if (g_bpt_ui.active_tab >= BPT_TYPE_ROWS) g_bpt_ui.active_tab = 0;

    /* klávesa Delete maže vybraný řádek; ne při psaní do pole a ne pod otevřeným popupem */
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && ImGui::GetActiveID() == 0 && !ImGui::GetIO().WantTextInput &&
        ImGui::IsKeyPressed(ImGuiKey_Delete, false))
        bpt_request_delete_selected();

    BptCounts counts;
    bpt_count(&counts);

    bpt_render_menu();
    bpt_render_toolbar(&counts);

    if (ImGui::BeginChild("##bpt_body", ImVec2(0.0f, -ui_statusline_height()))) {
        bpt_render_side(&counts);
        ImGui::SameLine(0.0f, 0.0f);
        if (ImGui::BeginChild("##bpt_view", ImVec2(0.0f, 0.0f))) {
            if (g_bw.view_group != BPT_VIEW_TYPE) bpt_render_bp_table(&counts);
            else if (g_bpt_ui.active_tab == 0) bpt_render_tree();
            else if (g_bpt_ui.active_tab == BPT_ACTIVE_TAB_GROUPS) bpt_render_groups_table(&counts);
            else bpt_render_bp_table(&counts);
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();
    bpt_render_statusline(&counts);

    bpt_render_modals();
    ui_window_end();
    bpt_render_file_dialogs();
}

/* ================================================================
 * Veřejné funkce
 * ================================================================ */

void breakpoints_show_hide_window(void)
{
    g_gui->showBreakpointsWindow = !g_gui->showBreakpointsWindow;
}

extern "C" void bpt_window_focus_id(int bp_id)
{
    if (bp_id <= 0) return;
    if (!g_bpt_ui.initialized) bpt_state_init();
    g_gui->showBreakpointsWindow = true;
    const st_BPT *bpt = breakpoints_find_by_id(bp_id);
    if (!bpt) return; /* breakpoint mezitím zanikl: okno se jen otevře */

    /* typový pohled breakpoint ukáže vždy (ve stromu může být ve sbalené skupině); řádek se na něj posune */
    g_bw.view_group = BPT_VIEW_TYPE;
    g_bpt_ui.active_tab = BPT_FILTER_TO_ACTIVE_TAB(bpt_tab_of_type(bpt->type));
    g_bpt_ui.selected_id = bp_id;
    g_bpt_ui.selected_type = BPT_ITEM_EVENT;
    g_bpt_ui.pending_focus_id = bp_id;
    bpt_edit_panel_open(BPT_ITEM_EVENT, bp_id);
}

/**
 * @brief Přenese text filtru z konfigurace do bufferu okna.
 * @param e    Prvek konfigurace (st_CFGELEMENT).
 * @param data Index typového pohledu (GINT_TO_POINTER).
 * @note Prvek typu TEXT nejde svázat s polem znaků ve struktuře (vázání čeká ukazatel na ukazatel), proto vlastní funkce.
 */
static void bpt_filter_text_propagate_cb(void *e, void *data)
{
    const int idx = GPOINTER_TO_INT(data);
    if (idx < 0 || idx >= BPT_TAB_FILTER_COUNT) return;
    const char *val = cfgelement_get_text_value((st_CFGELEMENT *)e);
    if (val) g_strlcpy(g_bpt_ui.tab_filter_text[idx], val, BPT_TAB_FILTER_TEXT_LEN);
    else g_bpt_ui.tab_filter_text[idx][0] = '\0';
}

/**
 * @brief Uloží text filtru z bufferu okna do konfigurace.
 * @param e    Prvek konfigurace (st_CFGELEMENT).
 * @param data Index typového pohledu (GINT_TO_POINTER).
 */
static void bpt_filter_text_save_cb(void *e, void *data)
{
    const int idx = GPOINTER_TO_INT(data);
    if (idx < 0 || idx >= BPT_TAB_FILTER_COUNT) return;
    cfgelement_set_text_value((st_CFGELEMENT *)e, g_bpt_ui.tab_filter_text[idx]);
}

extern "C" void bpt_window_register_persistence(void *cmod_void)
{
    if (!cmod_void) return;
    if (!g_bpt_ui.initialized) bpt_state_init();

    st_CFGMODULE *cmod = (st_CFGMODULE *)cmod_void;
    st_CFGELEMENT *elm;

    /* zvolený řádek seznamu Type: klíče a hodnoty jako u dřívějších záložek */
    elm = cfgmodule_register_new_element(cmod, (char *)"active_tab", CFGENTYPE_KEYWORD, 0, 0, "all", 1 + BPT_TAB_EXEC, "exec", 1 + BPT_TAB_MEM, "mem",
                                         1 + BPT_TAB_IO, "io", 1 + BPT_TAB_IRQ, "irq", 1 + BPT_TAB_EVENTS, "events", 1 + BPT_TAB_MISC, "misc",
                                         (int)BPT_ACTIVE_TAB_GROUPS, "groups", -1);
    cfgelement_set_handlers(elm, (void *)&g_bpt_ui.active_tab, (void *)&g_bpt_ui.active_tab);

    static const char *k_tab_names[BPT_TAB_FILTER_COUNT] = {"exec", "mem", "io", "irq", "events", "misc"};
    for (int i = 0; i < BPT_TAB_FILTER_COUNT; i++) {
        char key[64];
        snprintf(key, sizeof(key), "tab_%s_filter", k_tab_names[i]);
        elm = cfgmodule_register_new_element(cmod, key, CFGENTYPE_TEXT, "");
        cfgelement_set_propagate_cb(elm, bpt_filter_text_propagate_cb, GINT_TO_POINTER(i));
        cfgelement_set_save_cb(elm, bpt_filter_text_save_cb, GINT_TO_POINTER(i));

        snprintf(key, sizeof(key), "tab_%s_enabled_only", k_tab_names[i]);
        elm = cfgmodule_register_new_element(cmod, key, CFGENTYPE_BOOL, 0);
        /* pole bool: vazba handlery by četla a zapisovala int, tedy i další prvky pole a bajty za ním */
        cfgelement_bind_bool(elm, &g_bpt_ui.tab_filter_enabled_only[i]);
    }
}

void imgui_breakpoints_window(bool *p_open)
{
    if (p_open && *p_open) bpt_render_window(p_open);

    /* Editor breakpointu a skupiny je samostatné okno: kreslí se i při
     * zavřeném okně Breakpoints (otevření z I/O Ports, Bus Map nebo
     * disassembleru) a zavření okna Breakpoints ho neskryje. */
    bpt_edit_panel_render();
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
