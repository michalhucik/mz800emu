/**
 * @file   dbg_stack_panel.cpp
 * @brief  Společný stav a obsah oken zásobníku (viz dbg_stack_panel.h).
 *
 * Obsah okna Stack Monitor shora dolů: nabídka View, pruh souhrnu (SP,
 * Depth, výběr regionu, varování "stack creep"), lišta (History, Center SP,
 * Breakpoint at SP-256, vpravo Reset Watermark), svislý posuvník pozice SP
 * a tabulka 40 řádků paměti kolem SP (Address, Bytes, Word, Decode, značka
 * SP / min), dole sekce SP history (graf a řádky údajů). Dále modály Add
 * region a Edit region, graf Trend pro okno Stack Regions a graf a řádky
 * údajů historie pro okno Stack History.
 *
 * Kresba posuvníku pozice SP (stack_render_sp_slider()) a grafu historie
 * (dbg_stack_panel_render_history_plot()) je převzatá beze změny; mění se
 * jen barvy (tokeny) a umístění.
 *
 * Obnova: při taktu obnovy debuggeru (g_dbg_ui.refresh.should_refresh)
 * okna čtou přes helpery dbg_ui_stack_*(): výpis kolem SP (jen Stack
 * Monitor), seznam regionů a historii SP (jednou za snímek, ať je čte
 * kterékoli okno). Při plné frontě příkazů se obnova vynechá a zůstane
 * kopie.
 *
 * @par Vlákna
 * Jen UI vlákno; stav g_stack nesdílí žádné jiné vlákno.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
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
 */

#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <float.h>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "i18n.h"

#include "dbg_stack_panel.h"
#include "dbg_stack_logic.h"
#include "ui-imgui/debugger/debugger_state.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/debugger/stack_history_window/stack_history_window.h"
#include "ui-imgui/debugger/stack_regions_window/stack_regions_window.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"

extern "C" {
#include "emulator/debugger/dbgapi_cmdrq.h"
#include "emulator/debugger/breakpoints.h"
#include "emulator/debugger/bookmarks/bookmarks.h"
#include "emulator/emulator.h"
#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"
}


/* ========================================================================= */
/*  Konstanty a stav                                                         */
/* ========================================================================= */

namespace {

/** @brief Výchozí počet řádků nad SP (32 nad + 8 pod; stack roste dolů, nad SP jsou starší položky). */
constexpr int K_LINES_ABOVE_SP_DEFAULT = 32;

/** @brief Výchozí počet řádků pod SP. */
constexpr int K_LINES_BELOW_SP_DEFAULT = 8;

/** @brief Počet řádků tabulky (pevný; posuvník mění jen pozici řádku SP v něm). */
constexpr int K_LINES_TOTAL = K_LINES_ABOVE_SP_DEFAULT + K_LINES_BELOW_SP_DEFAULT;

/**
 * @brief Nejmenší počet řádků nad SP.
 *
 * Jádro bere lines_above == 0 jako absolutní režim výpisu (čte vzestupně od
 * adresy z parametru, viz st_DBGAPI_STACK_DUMP_PARAM), tabulka by pak
 * neukazovala paměť kolem SP. Řádek SP proto nejde na úplně horní řádek.
 */
constexpr int K_LINES_ABOVE_SP_MIN = 1;

/** @brief Řádek SP po "Center SP" a při čtení starého klíče INI lock_sp_center = 1. */
constexpr int K_LINES_ABOVE_SP_CENTERED = K_LINES_TOTAL / 2;

/** @brief Velikost výpisu (bajty): 40 řádků po 2 bajtech (i při lichém SP, kdy se ukazuje jen první polovina). */
constexpr int K_BUF_SIZE = K_LINES_TOTAL * 2;

/** @brief Délka jména regionu včetně ukončovací nuly (jako st_DBGAPI_STACK_REGION_INFO::name). */
constexpr int K_NAME_MAX = 32;

/**
 * @brief Práh varování "stack creep": sklon SP menší (zápornější) než tento znamená, že SP v čase klesá.
 *
 * -1e-4 = SP klesá v průměru o 0,0001 na takt (při 3,5 MHz asi 350 B/s).
 */
constexpr float K_CREEP_SLOPE_THRESHOLD = -1.0e-4f;

/** @brief Počet posledních vzorků, ze kterých jádro počítá sklon. */
constexpr uint32_t K_CREEP_SLOPE_WINDOW = 256u;

/** @brief Průhlednost podkladu řádků vybraného regionu (akcentní barva). */
constexpr unsigned K_TINT_SELECTED_ALPHA = 0x30;
/** @brief Průhlednost podkladu řádků jiného regionu. */
constexpr unsigned K_TINT_OTHER_ALPHA = 0x14;

/** @brief Sloupce tabulky Stack Monitoru. */
enum StackCol {
    STACK_COL_ADDR = 0, /**< Adresa řádku (hex bez předpony, jako pohled paměti). */
    STACK_COL_BYTES,    /**< Bajty na adrese a za ní. */
    STACK_COL_WORD,     /**< Slovo na adrese (dvojklik = úprava). */
    STACK_COL_DECODE,   /**< Odhad návratové adresy. */
    STACK_COL_MARK,     /**< Značka SP / min. */
    STACK_COL_COUNT     /**< Počet sloupců. */
};

/**
 * @brief Stav oken zásobníku mezi snímky.
 *
 * Invarianty: buf a decode_buf platí jen při buf_valid (decode jen při
 * decode_valid); regions jen při regions_valid; selected_name je prázdné,
 * nebo jméno regionu, který v poslední kopii byl (po obnově se výběr, který
 * v seznamu není, zruší); sp_lines_above je K_LINES_ABOVE_SP_MIN až
 * K_LINES_TOTAL - 1 (čte se přes stack_lines_above()); selected_history_idx
 * je -1 nebo index do history_samples menší než history_count.
 */
struct StackPanelState {
    /* výpis kolem SP (DBGAPI_CMD_STACK_DUMP): buf[k] = bajt na adrese base_addr - k */
    uint8_t buf[K_BUF_SIZE] = {};                               /**< Bajty výpisu. */
    st_DBGAPI_STACK_DECODE_INFO decode_buf[K_LINES_TOTAL] = {};  /**< Odhad návratové adresy po řádcích. */
    uint16_t base_addr = 0;                                      /**< Adresa buf[0] (nejvyšší řádek). */
    uint16_t sp_now = 0;                                         /**< SP v okamžiku výpisu. */
    uint8_t sp_odd = 0;                                          /**< 1 = lichý SP: řádek po bajtu, bez slov a odhadu. */
    bool buf_valid = false;                                      /**< Výpis už jednou přišel. */
    bool decode_valid = false;                                   /**< decode_buf platí (sudý SP). */

    /* regiony */
    st_DBGAPI_STACK_REGIONS_LIST_PARAM regions = {};             /**< Kopie seznamu regionů. */
    bool regions_valid = false;                                  /**< Kopie platí. */
    char selected_name[K_NAME_MAX] = {};                         /**< Jméno vybraného regionu; "" = žádný. */

    /* modál Add region / Edit region */
    int form_owner = 0;                                          /**< Okno modálu (en_DBG_STACK_OWNER); 0 = žádné. */
    bool form_request = false;                                   /**< Otevřít modál v příštím snímku okna form_owner. */
    bool form_is_edit = false;                                   /**< true = Edit region. */
    int form_center_frames = 0;                                  /**< Snímky se vnucenou polohou na středu okna. */
    bool form_focus_name = false;                                /**< Dát fokus poli Name (první snímek modálu). */
    char form_name[K_NAME_MAX] = {};                             /**< Pole Name. */
    unsigned form_base = 0;                                      /**< Pole Base. */
    unsigned form_limit = 0;                                     /**< Pole Limit. */
    char form_orig_name[K_NAME_MAX] = {};                        /**< Edit: jméno upravovaného regionu (identita). */
    char form_error[192] = {};                                   /**< Chyba k zobrazení v patičce; "" = žádná. */
    bool form_reset_hint = false;                                /**< Add: SP byl 0xFFFF nebo neznámý, Base předvyplněn 0x10F0. */
    bool form_moved_hint = false;                                /**< Add: rozsah od SP se překrýval s regionem, předvyplněn volný rozsah. */

    /* hlášení o selhání příkazu */
    int msg_owner = 0;                                           /**< Okno hlášení; 0 = žádné. */
    bool msg_open = false;                                       /**< Hlášení je otevřené. */
    char msg_text[256] = {};                                     /**< Text hlášení. */

    /* posuvník a tabulka */
    int sp_lines_above = K_LINES_ABOVE_SP_DEFAULT;               /**< Řádek SP v tabulce (počet řádků nad SP). */
    float hex_scroll_y_last = 0.0f;                              /**< Posun tabulky v minulém snímku. */
    float hex_viewport_h_last = 0.0f;                            /**< Výška rolovací oblasti tabulky (se záhlavím). */
    float hex_row_h_last = 0.0f;                                 /**< Výška řádku tabulky. */
    float hex_data_top_y_last = 0.0f;                            /**< Svislá souřadnice prvního datového řádku. */
    bool hex_state_valid = false;                                /**< Předchozí čtyři hodnoty platí. */
    bool pending_scroll_to_sp = false;                           /**< Tabulka má v příštím snímku odrolovat na řádek SP. */

    /* úprava slova */
    int word_edit_row = -1;                                      /**< Upravovaný řádek; -1 = žádný. */
    uint16_t word_edit_addr = 0;                                 /**< Adresa slova (uložená při otevření úpravy). */
    uint16_t word_edit_orig = 0;                                 /**< Slovo při otevření úpravy. */
    bool word_edit_just_opened = false;                          /**< První snímek úpravy (naplnit pole, fokus). */
    char word_edit_buf[5] = {};                                  /**< Text pole (4 hex číslice). */

    /* zvýraznění změny slova (jen po klidu, st_UI_CHANGE) */
    st_UI_CHANGE word_chg[K_LINES_TOTAL] = {};                   /**< Paměti změny slov po řádcích. */
    uint16_t word_chg_addr[K_LINES_TOTAL] = {};                  /**< Adresa řádku, ke které paměť patří. */
    bool word_lit[K_LINES_TOTAL] = {};                           /**< [test] Slovo řádku bylo v minulém snímku jantarové. */
    int word_chg_frame = -1;                                     /**< Snímek posledního kreslení tabulky (ui_change_frame_gap()). */

    /* nabídka buňky Decode */
    uint16_t decode_rmb_target = 0;                              /**< Cíl odhadu z okamžiku pravého kliku. */
    bool decode_rmb_open = false;                                /**< Otevřít nabídku v tomto snímku. */

    /* historie SP */
    bool history_enabled = false;                                /**< Kopie stavu záznamu v jádře. */
    bool history_sync_done = false;                              /**< Stav záznamu už byl jednou převzat z jádra. */
    st_DBGAPI_STACK_HISTORY_SAMPLE history_samples[DBGAPI_STACK_HISTORY_MAX] = {}; /**< Vzorky od nejstaršího. */
    uint32_t history_count = 0;                                  /**< Počet vzorků. */
    bool history_valid = false;                                  /**< Kopie historie platí. */
    float creep_slope = 0.0f;                                    /**< Sklon z poslední obnovy. */
    bool creep_warning = false;                                  /**< Sklon pod prahem při plném okně sklonu. */
    int selected_history_idx = -1;                               /**< Vybraný vzorek; -1 = žádný. */
    bool show_events = true;                                     /**< Značky změn SP nad grafem. */
    bool history_header_open = true;                             /**< Sekce SP history ve Stack Monitoru je rozbalená (minulý snímek). */
    bool history_prev_enabled = false;                           /**< Stav záznamu v minulém snímku (zapnutí sekci rozbalí). */

    bool test_hold = false;                                      /**< [test, prohlídka] Data jsou vložená, obnova z jádra je vypnutá. */
    char test_last_msg[256] = {};                                /**< [test] Text posledního hlášení. */
};

/** @brief Stav oken zásobníku. */
StackPanelState g_stack;

/**
 * @brief Řádek SP v tabulce oříznutý na K_LINES_ABOVE_SP_MIN až K_LINES_TOTAL - 1.
 * @return Počet řádků nad SP.
 */
inline int stack_lines_above(void)
{
    int v = g_stack.sp_lines_above;
    if (v < K_LINES_ABOVE_SP_MIN) v = K_LINES_ABOVE_SP_MIN;
    if (v > K_LINES_TOTAL - 1) v = K_LINES_TOTAL - 1;
    return v;
}

/**
 * @brief Barva tokenu s danou průhledností.
 * @param token Token UI_COL_*.
 * @param alpha Průhlednost 0 až 255.
 * @return Barva tokenu s nahrazenou průhledností.
 */
inline ImU32 stack_tint(ImU32 token, unsigned alpha)
{
    return (token & ~IM_COL32_A_MASK) | ((ImU32)(alpha & 0xFFu) << IM_COL32_A_SHIFT);
}

} /* anonymní jmenný prostor */


/* ========================================================================= */
/*  Hlášení a pomocné funkce                                                 */
/* ========================================================================= */

/**
 * @brief Ukáže hlášení o selhání příkazu nad oknem @p owner (ui_message_modal() v dbg_stack_panel_render_modals()).
 * @param owner Okno.
 * @param text  Přeložený text.
 */
static void stack_report(en_DBG_STACK_OWNER owner, const char *text)
{
    g_strlcpy(g_stack.msg_text, text ? text : "", sizeof(g_stack.msg_text));
    g_strlcpy(g_stack.test_last_msg, g_stack.msg_text, sizeof(g_stack.test_last_msg));
    g_stack.msg_owner = (int)owner;
    g_stack.msg_open = true;
}

/**
 * @brief Vybraný region v kopii.
 * @return Ukazatel do kopie, nebo NULL (žádný výběr, kopie neplatná nebo region v ní není).
 */
static const st_DBGAPI_STACK_REGION_INFO *stack_selected_region(void)
{
    if (!g_stack.regions_valid) return NULL;
    const int idx = dbg_stack_region_find(&g_stack.regions, g_stack.selected_name);
    return (idx >= 0) ? &g_stack.regions.regions[idx] : NULL;
}

/**
 * @brief Index regionu v kopii, do kterého adresa padne (Limit až Base včetně).
 * @param addr Adresa.
 * @return Index, nebo -1.
 */
static int stack_region_idx_for_addr(uint16_t addr)
{
    if (!g_stack.regions_valid) return -1;
    for (int i = 0; i < g_stack.regions.count; i++) {
        const st_DBGAPI_STACK_REGION_INFO *r = &g_stack.regions.regions[i];
        if (addr >= r->limit && addr <= r->base) return i;
    }
    return -1;
}


/* ========================================================================= */
/*  Obnova dat                                                               */
/* ========================================================================= */

/**
 * @brief Přečte výpis kolem SP (DBGAPI_CMD_STACK_DUMP) do kopie; při neúspěchu kopie zůstane.
 *
 * Jádro samo spočítá base = SP + řádky nad SP x krok (krok 1 při lichém
 * SP, jinak 2), takže okno odpovídá SP z téhož okamžiku.
 */
static void stack_refresh_dump(void)
{
    if (g_stack.test_hold) return;
    st_DBGAPI_STACK_DUMP_PARAM p;
    memset(&p, 0, sizeof(p));
    p.len = (uint16_t)K_BUF_SIZE;
    p.lines_above = (uint16_t)stack_lines_above();
    p.buf = g_stack.buf;
    p.decode_buf = g_stack.decode_buf;
    p.decode_count = (uint16_t)K_LINES_TOTAL;
    if (!dbg_ui_stack_dump(&p)) return;
    g_stack.base_addr = p.addr;
    g_stack.sp_now = p.sp_now;
    g_stack.sp_odd = p.sp_odd;
    g_stack.buf_valid = true;
    g_stack.decode_valid = (p.sp_odd == 0);
}

/**
 * @brief Přečte seznam regionů do kopie; výběr regionu, který v seznamu není, zruší.
 */
static void stack_refresh_regions(void)
{
    if (g_stack.test_hold) return;
    st_DBGAPI_STACK_REGIONS_LIST_PARAM local;
    memset(&local, 0, sizeof(local));
    if (!dbg_ui_stack_regions_list(&local)) return;
    g_stack.regions = local;
    g_stack.regions_valid = true;
    if (g_stack.selected_name[0] && dbg_stack_region_find(&g_stack.regions, g_stack.selected_name) < 0) g_stack.selected_name[0] = '\0';
}

/**
 * @brief Přečte stav záznamu a historii SP do kopie a vyhodnotí varování "stack creep".
 *
 * Stav záznamu (zapnuto / vypnuto) se převezme z jádra při každém čtení,
 * ne jen jednou: záznam mohl zapnout INI při startu nebo ho přepnul jiný
 * klient (MCP stack_history_enable). Dřív okno převzalo stav jen jednou
 * a pak ukazovalo svůj, takže záznam zapnutý přes MCP v okně chyběl
 * a vypnutý přes MCP okno dál hlásilo jako zapnutý.
 *
 * Varování platí, jen když je vzorků aspoň na celé okno sklonu (z pár
 * vzorků se dá vyčíst cokoli). Výběr vzorku mimo nový počet se zruší.
 * Při selhání příkazu zůstane kopie i stav beze změny.
 */
static void stack_refresh_history(void)
{
    if (g_stack.test_hold) return;
    st_DBGAPI_STACK_HISTORY_GET_PARAM p;
    memset(&p, 0, sizeof(p));
    p.max_count = DBGAPI_STACK_HISTORY_MAX;
    p.slope_window = K_CREEP_SLOPE_WINDOW;
    p.samples = g_stack.history_samples;
    if (!dbg_ui_stack_history_get(&p)) return;
    g_stack.history_sync_done = true;
    g_stack.history_enabled = (p.active != 0);
    if (!g_stack.history_enabled) p.count = 0; /* vypnutý záznam jádro vyprázdní; kopie také */
    g_stack.history_count = p.count;
    g_stack.history_valid = true;
    g_stack.creep_slope = g_stack.history_enabled ? p.slope : 0.0f;
    g_stack.creep_warning = (p.count >= K_CREEP_SLOPE_WINDOW && p.slope < K_CREEP_SLOPE_THRESHOLD);
    if (g_stack.selected_history_idx >= (int)p.count) g_stack.selected_history_idx = -1;
}

extern "C" void dbg_stack_panel_frame_refresh(void)
{
    static int s_last_frame = -1;
    const int frame = ImGui::GetFrameCount();
    if (frame == s_last_frame) return;
    s_last_frame = frame;
    if (g_dbg_ui.refresh.should_refresh) {
        stack_refresh_regions();
        stack_refresh_history();
    } else {
        if (!g_stack.regions_valid) stack_refresh_regions();
        /* stav záznamu hned v prvním snímku, ať okno neukáže "off", když INI záznam zapnulo */
        if (!g_stack.history_sync_done) stack_refresh_history();
    }
}


/* ========================================================================= */
/*  Příkazy                                                                  */
/* ========================================================================= */

/**
 * @brief Založí breakpoint, který zastaví emulaci, když SP klesne pod SP - 256 (DBGAPI SP_THRESHOLD).
 *
 * SP pod 256 se zalomí (16 bitů) jako dřív; práh jde upravit v okně
 * Breakpoints. Selhání ohlásí.
 */
static void stack_set_bp_sp_minus_256(void)
{
    if (!g_stack.buf_valid) return;
    const uint16_t threshold = (uint16_t)(g_stack.sp_now - 256);
    st_DBGAPI_BP_UPDATE_PARAM p;
    memset(&p, 0, sizeof(p));
    p.update_mask = DBGAPI_BP_UM_ADDR | DBGAPI_BP_UM_TYPE | DBGAPI_BP_UM_SP_THRESHOLD;
    p.addr = threshold;
    p.type = (uint8_t)BPT_TYPE_SP_THRESHOLD;
    p.sp_threshold = threshold;
    if (!dbg_ui_bp_create_with_init(&p, NULL))
        stack_report(DBG_STACK_OWNER_MONITOR, _("The breakpoint was not created: the emulator did not respond."));
}

extern "C" void dbg_stack_panel_set_history_enabled(en_DBG_STACK_OWNER owner, bool enable)
{
    if (!dbg_ui_stack_history_enable(enable)) {
        stack_report(owner, _("SP history was not switched: the emulator did not respond."));
        return;
    }
    g_stack.history_enabled = enable;
    g_stack.history_sync_done = true;
    if (!enable) {
        /* jádro vzorky při vypnutí smaže; kopii také, ať graf hned zmizí */
        g_stack.history_count = 0;
        g_stack.history_valid = true;
        g_stack.creep_warning = false;
        g_stack.creep_slope = 0.0f;
        g_stack.selected_history_idx = -1;
    }
}

extern "C" void dbg_stack_panel_reset_region(en_DBG_STACK_OWNER owner, int idx)
{
    if (!g_stack.regions_valid || idx < 0 || idx >= g_stack.regions.count) return;
    if (!dbg_ui_stack_regions_reset_watermark(idx)) {
        stack_report(owner, _("Min and the Push and Pop counters were not reset: the emulator did not respond."));
        return;
    }
    g_stack.regions_valid = false;
}

extern "C" bool dbg_stack_panel_remove_region(en_DBG_STACK_OWNER owner, const char *name)
{
    const int idx = g_stack.regions_valid ? dbg_stack_region_find(&g_stack.regions, name) : -1;
    if (idx < 0) return false;
    if (!dbg_ui_stack_regions_remove(idx)) {
        stack_report(owner, _("The region was not deleted: the emulator did not respond."));
        return false;
    }
    if (strcmp(g_stack.selected_name, name) == 0) g_stack.selected_name[0] = '\0';
    g_stack.regions_valid = false;
    return true;
}


/* ========================================================================= */
/*  Modál Add region / Edit region                                           */
/* ========================================================================= */

static void stack_form_check_text(en_DBG_STACK_REGION_CHECK c, int other, char *buf, size_t size);

extern "C" void dbg_stack_panel_request_add_modal(en_DBG_STACK_OWNER owner)
{
    const st_DBGAPI_STACK_REGIONS_LIST_PARAM *list = g_stack.regions_valid ? &g_stack.regions : NULL;
    dbg_stack_region_suggest_name(list, g_stack.form_name, sizeof(g_stack.form_name));
    uint16_t pref;
    bool reset_sp;
    if (!g_stack.buf_valid || g_stack.sp_now == 0xFFFF) {
        /* SP po resetu Z80 (nebo ještě neznámý): region 0xFEFF až 0xFFFF by nikdy nic nezachytil;
         * 0x10F0 je NEWSP, zásobník monitoru ROM MZ-700 a MZ-800 */
        pref = 0x10F0;
        reset_sp = true;
    } else {
        pref = g_stack.sp_now;
        reset_sp = false;
    }
    /* rozsah, který se s existujícími regiony nepřekrývá (jinak by Add založil region, který by ani jeden
     * z překrytých regionů nedovolil upravit) */
    uint16_t base = pref, limit = 0;
    const bool free_range = dbg_stack_region_suggest(list, pref, &base, &limit);
    g_stack.form_base = base;
    g_stack.form_limit = limit;
    g_stack.form_moved_hint = free_range && base != pref;
    g_stack.form_reset_hint = reset_sp && !g_stack.form_moved_hint;
    g_stack.form_orig_name[0] = '\0';
    g_stack.form_error[0] = '\0';
    if (!free_range) {
        /* volný rozsah není: chyba je vidět hned po otevření, ne až po potvrzení */
        int other = -1;
        const en_DBG_STACK_REGION_CHECK c = dbg_stack_region_check(list, -1, g_stack.form_name, base, limit, &other);
        stack_form_check_text(c, other, g_stack.form_error, sizeof(g_stack.form_error));
    }
    g_stack.form_is_edit = false;
    g_stack.form_owner = (int)owner;
    g_stack.form_request = true;
}

extern "C" void dbg_stack_panel_request_edit_modal(en_DBG_STACK_OWNER owner, int idx)
{
    if (!g_stack.regions_valid || idx < 0 || idx >= g_stack.regions.count) return;
    const st_DBGAPI_STACK_REGION_INFO *r = &g_stack.regions.regions[idx];
    g_strlcpy(g_stack.form_name, r->name, sizeof(g_stack.form_name));
    g_strlcpy(g_stack.form_orig_name, r->name, sizeof(g_stack.form_orig_name));
    g_stack.form_base = r->base;
    g_stack.form_limit = r->limit;
    g_stack.form_error[0] = '\0';
    g_stack.form_reset_hint = false;
    g_stack.form_moved_hint = false;
    g_stack.form_is_edit = true;
    g_stack.form_owner = (int)owner;
    g_stack.form_request = true;
}

/**
 * @brief Text chyby kontroly formuláře.
 * @param c     Výsledek kontroly.
 * @param other Index regionu, se kterým se jméno shoduje nebo rozsah překrývá (-1 = žádný).
 * @param[out] buf  Výstup.
 * @param size  Velikost výstupu.
 */
static void stack_form_check_text(en_DBG_STACK_REGION_CHECK c, int other, char *buf, size_t size)
{
    switch (c) {
        case DBG_STACK_REGION_NAME_EMPTY: g_strlcpy(buf, _("Enter a name."), size); break;
        case DBG_STACK_REGION_NAME_LONG: snprintf(buf, size, _("The name is too long (at most %d characters)."), K_NAME_MAX - 1); break;
        case DBG_STACK_REGION_NAME_CHARS: g_strlcpy(buf, _("The name may contain only letters A-Z, digits and _."), size); break;
        case DBG_STACK_REGION_NAME_DUP: g_strlcpy(buf, _("A region with this name already exists."), size); break;
        case DBG_STACK_REGION_RANGE: g_strlcpy(buf, _("Base must be higher than Limit."), size); break;
        case DBG_STACK_REGION_OVERLAP:
            snprintf(buf, size, _("The range overlaps the region %s."),
                     (other >= 0 && other < g_stack.regions.count) ? g_stack.regions.regions[other].name : "?");
            break;
        case DBG_STACK_REGION_FULL:
            snprintf(buf, size, _("All %d regions are in use. Delete one first."), DBGAPI_STACK_REGIONS_MAX);
            break;
        default: buf[0] = '\0'; break;
    }
}

/**
 * @brief Potvrzení modálu: kontrola, příkaz jádru a při úspěchu výběr regionu.
 *
 * Přidaný region se vybere (jako dřív); při úpravě vybraného regionu výběr
 * přejde na nové jméno. Upravovaný region se hledá podle jména z okamžiku
 * otevření modálu (index se mezitím mohl posunout).
 *
 * @return true = hotovo, modál se zavře; false = chyba je v g_stack.form_error.
 */
static bool stack_form_submit(void)
{
    g_stack.form_error[0] = '\0';
    const uint16_t base = (uint16_t)g_stack.form_base;
    const uint16_t limit = (uint16_t)g_stack.form_limit;
    int edit_idx = -1;
    if (g_stack.form_is_edit) {
        edit_idx = g_stack.regions_valid ? dbg_stack_region_find(&g_stack.regions, g_stack.form_orig_name) : -1;
        if (edit_idx < 0) {
            g_strlcpy(g_stack.form_error, _("The region no longer exists."), sizeof(g_stack.form_error));
            return false;
        }
    }
    int other = -1;
    const en_DBG_STACK_REGION_CHECK c = dbg_stack_region_check(g_stack.regions_valid ? &g_stack.regions : NULL, edit_idx,
                                                               g_stack.form_name, base, limit, &other);
    if (c != DBG_STACK_REGION_OK) {
        stack_form_check_text(c, other, g_stack.form_error, sizeof(g_stack.form_error));
        return false;
    }
    if (!g_stack.form_is_edit) {
        st_DBGAPI_STACK_REGIONS_ADD_PARAM p;
        memset(&p, 0, sizeof(p));
        g_strlcpy(p.name, g_stack.form_name, sizeof(p.name));
        p.base = base;
        p.limit = limit;
        p.result_index = -1;
        if (!dbg_ui_stack_regions_add(&p)) {
            g_strlcpy(g_stack.form_error, _("The emulator did not respond. Try again."), sizeof(g_stack.form_error));
            return false;
        }
        if (p.result_index < 0) {
            g_strlcpy(g_stack.form_error, _("The emulator refused the region."), sizeof(g_stack.form_error));
            return false;
        }
        g_strlcpy(g_stack.selected_name, g_stack.form_name, sizeof(g_stack.selected_name));
    } else {
        st_DBGAPI_STACK_REGIONS_EDIT_PARAM p;
        memset(&p, 0, sizeof(p));
        p.idx = (uint8_t)edit_idx;
        g_strlcpy(p.name, g_stack.form_name, sizeof(p.name));
        p.base = base;
        p.limit = limit;
        if (!dbg_ui_stack_regions_edit(&p)) {
            g_strlcpy(g_stack.form_error, _("The emulator did not accept the change or did not respond."), sizeof(g_stack.form_error));
            return false;
        }
        if (strcmp(g_stack.selected_name, g_stack.form_orig_name) == 0)
            g_strlcpy(g_stack.selected_name, g_stack.form_name, sizeof(g_stack.selected_name));
    }
    g_stack.regions_valid = false;
    return true;
}

/**
 * @brief Modál Add region / Edit region nad oknem, které ho kreslí.
 *
 * Formulář Name, Base a Limit (pole s předponou 0x), pod Base text
 * o předvyplněném 0x10F0 po resetu nebo o předvyplněném volném rozsahu
 * (rozsah od SP se překrýval s regionem), u úpravy věta o vynulování Min
 * a čítačů. Patička: Cancel, Add / Save; chyba kontroly vlevo v patičce
 * (u přidání bez volného rozsahu už od otevření).
 * Enter potvrdí (patička), Esc zavře; klávesu, která modál zavřela, okno
 * pod ním nedostane.
 *
 * @pre Uvnitř okna na úrovni okna; žádost (form_request) patří tomuto oknu.
 */
static void stack_render_form_modal(void)
{
    char name[160];
    snprintf(name, sizeof(name), "%s###stack_region_form", g_stack.form_is_edit ? _("Edit Region") : _("Add Region"));
    if (g_stack.form_request) {
        ImGui::OpenPopup(name);
        g_stack.form_request = false;
        g_stack.form_center_frames = UI_MODAL_RECENTER_FRAMES;
        g_stack.form_focus_name = true;
    }
    ui_modal_center_next(&g_stack.form_center_frames);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar();
        return;
    }
    ui_layout_push();
    bool close = false;

    const char *labels[3] = {_("Name"), _("Base"), _("Limit")};
    const float control_w = ui_px(240.0f);
    ImGui::Dummy(ImVec2(ui_px(ui_form_fit_window_width(0.0f, labels, 3, control_w) - 2.0f * UI_WINDOW_PAD), 0.0f));
    ui_form_set_next_control_need(control_w);
    if (ui_form_begin("stack_region_form", labels, 3)) {
        ui_form_row(labels[0]);
        if (g_stack.form_focus_name) {
            ImGui::SetKeyboardFocusHere();
            g_stack.form_focus_name = false;
        }
        if (ImGui::InputText("##stack_form_name", g_stack.form_name, sizeof(g_stack.form_name))) g_stack.form_error[0] = '\0';
        ui_test_mark("stack.form_name");
        ui_form_hint(_("Letters, digits and _ only."));
        ui_form_row(labels[1]);
        if (ui_hex_field_prefixed("stack_form_base", &g_stack.form_base, 4)) g_stack.form_error[0] = '\0';
        ui_test_mark("stack.form_base");
        ui_tooltip(_("Highest address of the region; the stack grows down from it."));
        if (g_stack.form_reset_hint)
            ui_form_hint(_("SP is 0xFFFF (the Z80 reset value), so Base is preset to 0x10F0, the stack of the ROM monitor (NEWSP)."));
        if (g_stack.form_moved_hint) ui_form_hint(_("The range from SP (or from 0x10F0) overlaps a region, so a free range is preset."));
        ui_form_row(labels[2]);
        if (ui_hex_field_prefixed("stack_form_limit", &g_stack.form_limit, 4)) g_stack.form_error[0] = '\0';
        ui_test_mark("stack.form_limit");
        ui_tooltip(_("Lowest address of the region."));
        if (g_stack.form_is_edit) ui_form_hint(_("Saving resets Min and the Push and Pop counters of the region."));
        ui_form_end();
    }

    const char *cancel_lbl = _L("Cancel##stack_form_cancel");
    const char *ok_lbl = g_stack.form_is_edit ? _L("Save##stack_form_save") : _L("Add##stack_form_add");
    const char *buttons[2] = {cancel_lbl, ok_lbl};
    ui_dialog_footer_begin_error(g_stack.form_error, buttons, 2);
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT)) close = true;
    ui_test_mark("stack.form_cancel");
    const bool ok = ui_dialog_footer_button(ok_lbl, UI_BUTTON_PRIMARY);
    ui_test_mark("stack.form_ok");
    ui_dialog_footer_end();
    if (ok && !close && stack_form_submit()) close = true;
    if (!close && ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive()) close = true;
    ui_layout_pop();
    if (close) {
        /* Enter nebo Esc, které modál vyřídily, nesmí v tomto snímku dostat okno pod ním */
        ui_modal_consume_keys();
        g_stack.form_owner = 0;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

extern "C" void dbg_stack_panel_render_modals(en_DBG_STACK_OWNER owner)
{
    if (g_stack.form_owner == (int)owner) stack_render_form_modal();
    if (g_stack.msg_open && g_stack.msg_owner == (int)owner) {
        ui_message_modal("stack_msg", &g_stack.msg_open, _("Stack Command Failed"), g_stack.msg_text);
    }
}


/* ========================================================================= */
/*  Stack Monitor: nabídka, pruh souhrnu, lišta                              */
/* ========================================================================= */

/**
 * @brief Nabídka View: Stack Regions a Stack History (otevře a přenese do popředí).
 */
static void stack_render_menubar(void)
{
    if (!ui_tool_menubar_begin()) return;
    if (ImGui::BeginMenu(_L("View##stack_menu_view"))) {
        if (ImGui::MenuItem(_L("Stack Regions"), "Alt+Shift+S") && g_gui) {
            g_gui->showStackRegionsWindow = true;
            stack_regions_window_request_focus();
        }
        if (ImGui::MenuItem(_L("Stack History"), "Alt+Shift+H") && g_gui) {
            g_gui->showStackHistoryWindow = true;
            stack_history_window_request_focus();
        }
        ImGui::EndMenu();
    }
    ui_test_mark("stack.menu_view");
    ui_tool_menubar_end();
}

/**
 * @brief Hodnota pole pruhu souhrnu: neproporcionální text svisle vystředěný na výšku UI_CONTROL_H.
 * @param prefix Předpona vedlejší barvou ("0x"); NULL = žádná.
 * @param text   Text hlavní barvou.
 * @param sample Vzorek nejširší hodnoty (šířka pole se s hodnotou nemění).
 * @pre Uvnitř pole ui_labeled_begin().
 */
static void stack_summary_value(const char *prefix, const char *text, const char *sample)
{
    UiMonoFontScope mono;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float h = ui_px(UI_CONTROL_H);
    const float pw = prefix ? ImGui::CalcTextSize(prefix).x : 0.0f;
    float w = pw + ImGui::CalcTextSize(text).x;
    const float sw = ImGui::CalcTextSize(sample).x;
    if (sw > w) w = sw;
    ImGui::Dummy(ImVec2(w, h));
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float y = floorf(pos.y + (h - ImGui::GetFontSize()) * 0.5f);
    if (prefix) dl->AddText(ImVec2(pos.x, y), ui_col(UI_COL_TEXT_SECONDARY), prefix);
    dl->AddText(ImVec2(pos.x + pw, y), ui_col(UI_COL_TEXT), text);
}

/**
 * @brief Svislá dělicí linka mezi poli pruhu souhrnu (mezi dvěma ImGui::SameLine()).
 * @param y0 Horní okraj linky.
 * @param y1 Dolní okraj linky.
 */
static void stack_summary_divider(float y0, float y1)
{
    const float gap = ui_px(UI_GROUP_GAP);
    ImGui::SameLine(0.0f, gap);
    const float x = floorf(ImGui::GetCursorScreenPos().x);
    ImGui::GetWindowDrawList()->AddLine(ImVec2(x, y0), ImVec2(x, y1), ui_col(UI_COL_BORDER), ui_border_px());
    ImGui::SameLine(0.0f, gap);
}

/**
 * @brief Pruh souhrnu Stack Monitoru: karta se SP, Depth, výběrem regionu a vpravo varováním "stack creep".
 *
 * Depth = Base vybraného regionu - SP, jen když SP leží v regionu. Kombo
 * nabízí "(none)" a jména regionů; výběr si pamatuje jméno regionu.
 */
static void stack_render_summary(void)
{
    const st_DBGAPI_STACK_REGION_INFO *sel = stack_selected_region();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float pad_x = ui_px(UI_RECORD_STRIP_PAD_X);
    const float pad_y = ui_px(UI_BAND_PAD_Y);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const float h = ui_labeled_height() + 2.0f * pad_y;

    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad_x, p0.y + pad_y));

    char text[32];
    ui_labeled_begin(_("SP"), 0.0f);
    if (g_stack.buf_valid) {
        snprintf(text, sizeof(text), "%04X", g_stack.sp_now);
        stack_summary_value("0x", text, "0xFFFF");
    } else {
        stack_summary_value(NULL, "-", "0xFFFF");
    }
    ui_labeled_end();
    ui_tooltip(_("Stack pointer at the last refresh."));
    ui_test_mark("stack.sp");

    stack_summary_divider(p0.y + pad_y, p0.y + h - pad_y);
    ui_labeled_begin(_("Depth"), 0.0f);
    if (sel && g_stack.buf_valid && g_stack.sp_now <= sel->base && g_stack.sp_now >= sel->limit) {
        snprintf(text, sizeof(text), "%d B", (int)sel->base - (int)g_stack.sp_now);
        stack_summary_value(NULL, text, "65535 B");
    } else {
        stack_summary_value(NULL, "-", "65535 B");
    }
    ui_labeled_end();
    ui_tooltip(_("Base of the selected region minus SP; shown only when SP lies in the selected region."));

    stack_summary_divider(p0.y + pad_y, p0.y + h - pad_y);
    ui_labeled_begin(_("Region"), 0.0f);
    {
        const char *items[DBGAPI_STACK_REGIONS_MAX + 1];
        int n = 0;
        items[n++] = _("(none)");
        if (g_stack.regions_valid) {
            for (int i = 0; i < g_stack.regions.count && n < DBGAPI_STACK_REGIONS_MAX + 1; i++) items[n++] = g_stack.regions.regions[i].name;
        }
        float cw = ui_combo_fit_width(items, n);
        if (cw < ui_px(150.0f)) cw = ui_px(150.0f);
        ImGui::SetNextItemWidth(cw);
        if (ui_combo_begin("##stack_region_combo", sel ? sel->name : _("(none)"))) {
            if (ImGui::Selectable(_L("(none)##stack_region_none"), sel == NULL)) g_stack.selected_name[0] = '\0';
            if (g_stack.regions_valid) {
                for (int i = 0; i < g_stack.regions.count; i++) {
                    const st_DBGAPI_STACK_REGION_INFO *r = &g_stack.regions.regions[i];
                    char label[64];
                    snprintf(label, sizeof(label), "%s##stack_region_item_%d", r->name, i);
                    if (ImGui::Selectable(label, sel == r)) g_strlcpy(g_stack.selected_name, r->name, sizeof(g_stack.selected_name));
                }
            }
            ui_combo_end();
        }
        ui_test_mark("stack.region_combo");
    }
    ui_labeled_end();
    ui_tooltip(_("Region for Depth, the min mark and the row tint. Regions are defined in the Stack Regions window (View menu)."));

    /* varování "stack creep" u pravého okraje karty */
    if (g_stack.history_enabled && g_stack.creep_warning) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        const char *warn = _("stack creep");
        const float is = ui_px(UI_ICON_SIZE);
        const float gap = ui_px(UI_ROW_GAP * 0.5f);
        const ImVec2 ts = ImGui::CalcTextSize(warn);
        const float ww = is + gap + ts.x;
        const ImVec2 wp(floorf(p0.x + w - pad_x - ww), floorf(p0.y + (h - is) * 0.5f));
        ImGui::SetCursorScreenPos(wp);
        ImGui::Dummy(ImVec2(ww, is));
        if (!ui_draw_icon(dl, wp, is, ICON_LC_TRIANGLE_ALERT, ui_col(UI_COL_AMBER))) dl->AddText(wp, ui_col(UI_COL_AMBER), "!");
        dl->AddText(ImVec2(wp.x + is + gap, floorf(p0.y + (h - ts.y) * 0.5f)), ui_col(UI_COL_AMBER), warn);
        ImGui::PopFont();
        char tip[256];
        snprintf(tip, sizeof(tip), _("SP is trending downward (linear regression over the last %u samples). Slope: %.6f SP/cycle."),
                 (unsigned)K_CREEP_SLOPE_WINDOW, (double)g_stack.creep_slope);
        ui_tooltip(tip);
        ui_test_mark("stack.creep");
    }

    dl->ChannelsSetCurrent(0);
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + h), ui_col(UI_COL_CARD), ui_px(UI_RADIUS_CARD));
    dl->AddRect(p0, ImVec2(p0.x + w, p0.y + h), ui_col(UI_COL_BORDER), ui_px(UI_RADIUS_CARD), 0, ui_border_px());
    dl->ChannelsMerge();
    ImGui::SetCursorScreenPos(p0);
    ImGui::Dummy(ImVec2(w, h));
}

/**
 * @brief Lišta Stack Monitoru: History, Center SP, Breakpoint at SP-256; vpravo Reset Watermark.
 */
static void stack_render_toolbar(void)
{
    const st_DBGAPI_STACK_REGION_INFO *sel = stack_selected_region();
    ui_toolbar_begin("stack_toolbar");
    bool hist = g_stack.history_enabled;
    if (ui_toolbar_toggle(_L("History##stack_hist"), ICON_LC_ACTIVITY, &hist,
                          _("Record every change of SP for the history chart and the stack creep warning. Switching it off discards the "
                            "recorded samples.")))
        dbg_stack_panel_set_history_enabled(DBG_STACK_OWNER_MONITOR, hist);
    ui_test_mark("stack.history");
    if (ui_toolbar_button(_L("Center SP##stack_center"), ICON_LC_CROSSHAIR, true,
                          _("Put the SP row in the middle of the table (the pointer on the left moves it anywhere)."))) {
        g_stack.sp_lines_above = K_LINES_ABOVE_SP_CENTERED;
        g_stack.pending_scroll_to_sp = true;
    }
    ui_test_mark("stack.center");
    char tip[192];
    snprintf(tip, sizeof(tip), _("Add a breakpoint that stops the emulation when SP falls below SP - 256 (now 0x%04X)."),
             (unsigned)(uint16_t)(g_stack.sp_now - 256));
    if (ui_toolbar_button(_L("Breakpoint at SP-256##stack_bp"), ICON_LC_OCTAGON, g_stack.buf_valid, tip)) stack_set_bp_sp_minus_256();
    ui_test_mark("stack.bp");
    ui_toolbar_right();
    if (ui_toolbar_button(_L("Reset Watermark##stack_resetw"), ICON_LC_ROTATE_CCW, sel != NULL,
                          sel ? _("Reset Min (the lowest SP) and the Push and Pop counters of the selected region.")
                              : _("Select a region first (Region in the strip above).")) &&
        sel) {
        dbg_stack_panel_reset_region(DBG_STACK_OWNER_MONITOR, dbg_stack_region_find(&g_stack.regions, sel->name));
    }
    ui_test_mark("stack.resetw");
    ui_toolbar_end();
}


/* ========================================================================= */
/*  Stack Monitor: nabídka buňky Decode                                      */
/* ========================================================================= */

/**
 * @brief Kontextová nabídka buňky Decode nad cílem z okamžiku pravého kliku.
 *
 * Položky beze změny: skok do disassembleru (hlavní okno a Disassembly #2
 * až #5), kopie cíle do schránky ("1234", beze změny), záložka (otevře
 * okno Bookmarks) a breakpoint; selhání záložky a breakpointu ohlásí.
 *
 * @pre Uvnitř okna po tabulce, každý snímek na stejné úrovni zásobníku ID.
 */
static void stack_render_decode_menu(void)
{
    if (g_stack.decode_rmb_open) {
        ImGui::OpenPopup("##stack_decode_popup");
        g_stack.decode_rmb_open = false;
    }
    if (!ImGui::BeginPopup("##stack_decode_popup")) return;
    const uint16_t target = g_stack.decode_rmb_target;
    char label[96];
    for (int slot = 0; slot < 5; slot++) {
        if (slot == 0) snprintf(label, sizeof(label), "%s##stack_decode_slot0", _("Focus in Disassembly (main)"));
        else snprintf(label, sizeof(label), "%s #%d##stack_decode_slot%d", _("Focus in Disassembly"), slot + 1, slot);
        if (ImGui::MenuItem(label)) dbg_disasm_show_in_slot(slot, target);
    }
    ImGui::Separator();
    snprintf(label, sizeof(label), "%s (0x%04X)##stack_decode_copy", _("Copy target hex"), target);
    if (ImGui::MenuItem(label)) {
        char clip[8];
        snprintf(clip, sizeof(clip), "%04X", target);
        ImGui::SetClipboardText(clip);
    }
    ImGui::Separator();
    snprintf(label, sizeof(label), "%s (0x%04X)##stack_decode_save_bm", _("Save as bookmark"), target);
    if (ImGui::MenuItem(label)) {
        char input[16];
        snprintf(input, sizeof(input), "#%04X", target);
        if (bookmarks_add(input, "") != 0) {
            if (g_gui) g_gui->showBookmarksWindow = true;
        } else {
            stack_report(DBG_STACK_OWNER_MONITOR, _("The bookmark was not created."));
        }
    }
    ui_tooltip(_("Adds a bookmark pointing at the target address.\nComment is empty - edit it in the Bookmarks window."));
    snprintf(label, sizeof(label), "%s (0x%04X)##stack_decode_create_bp", _("Create BP"), target);
    if (ImGui::MenuItem(label)) {
        int new_id = -1;
        if (dbg_ui_bp_add(target, &new_id)) {
            dbg_refresh_request();
        } else {
            char msg[192];
            snprintf(msg, sizeof(msg), _("No breakpoint was created at 0x%04X (there may already be one, or the emulator did not respond)."),
                     target);
            stack_report(DBG_STACK_OWNER_MONITOR, msg);
        }
    }
    ui_tooltip(_("Creates an execution breakpoint at the target address.\nNo-op if an existing BP occupies it."));
    ImGui::EndPopup();
}


/* ========================================================================= */
/*  Stack Monitor: svislý posuvník pozice SP (vlastní kresba)                */
/* ========================================================================= */

/**
 * @brief Svislý posuvník pozice řádku SP vlevo od tabulky (vlastní kresba převzatá beze změny, barvy z tokenů).
 *
 * Dráha odpovídá viditelné části tabulky (stav posunu z minulého snímku);
 * šipka ukazuje na řádek SP, a je-li řádek SP mimo viditelnou část, stojí
 * na horní nebo dolní hraně dráhy červeně. Tah mění sp_lines_above
 * (K_LINES_ABOVE_SP_MIN až K_LINES_TOTAL - 1) a žádá posun tabulky na řádek SP.
 *
 * @param slider_w Šířka posuvníku v pixelech.
 * @param slider_h Výška posuvníku v pixelech (= výška tabulky).
 */
static void stack_render_sp_slider(float slider_w, float slider_h)
{
    if (slider_w <= 0.0f || slider_h <= 0.0f) return;

    ImVec2 cursor = ImGui::GetCursorScreenPos();

    /* dráha začíná pod záhlavím tabulky (snímek polohy prvního řádku z minulého snímku) */
    float track_top_offset;
    if (g_stack.hex_state_valid && g_stack.hex_data_top_y_last > cursor.y) {
        track_top_offset = g_stack.hex_data_top_y_last - cursor.y;
    } else {
        track_top_offset = ui_px(UI_TOOL_ROW_H);
    };
    const float track_bottom_margin = ui_px(5.0f);

    float track_h = slider_h - track_top_offset - track_bottom_margin;
    if (track_h < ui_px(6.0f)) {
        track_h = ui_px(6.0f);
    };

    ImVec2 track_min = ImVec2(cursor.x, cursor.y + track_top_offset);
    ImVec2 track_size = ImVec2(slider_w, track_h);

    /* viditelný rozsah řádků z minulého snímku; bez něj celá tabulka */
    int visible_first = 0;
    int visible_last = K_LINES_TOTAL - 1;
    int visible_count = K_LINES_TOTAL;
    float data_row_h = ui_px(UI_TOOL_ROW_H);
    bool scroll_valid = g_stack.hex_state_valid && g_stack.hex_row_h_last > 0.0f && g_stack.hex_viewport_h_last > 0.0f;

    if (scroll_valid) {
        data_row_h = g_stack.hex_row_h_last;
        float scroll_y = g_stack.hex_scroll_y_last;
        /* rolovací oblast bez zamrzlého záhlaví */
        float vp_h = g_stack.hex_viewport_h_last - data_row_h;
        if (vp_h < data_row_h) vp_h = data_row_h;
        visible_first = (int)(scroll_y / data_row_h);
        int last_full = visible_first + (int)((vp_h) / data_row_h) - 1;
        if (last_full < visible_first) last_full = visible_first;
        if (visible_first < 0) visible_first = 0;
        if (last_full > K_LINES_TOTAL - 1) last_full = K_LINES_TOTAL - 1;
        visible_last = last_full;
        visible_count = visible_last - visible_first + 1;
        if (visible_count < 1) visible_count = 1;
    };

    ImGui::InvisibleButton("##stack_sp_slider", ImVec2(slider_w, slider_h), ImGuiButtonFlags_MouseButtonLeft);
    ui_test_mark("stack.slider");

    bool hovered = ImGui::IsItemHovered();
    bool active = ImGui::IsItemActive();

    if (active) {
        float mouse_y = ImGui::GetIO().MousePos.y;
        float rel = (mouse_y - track_min.y) / track_size.y;
        if (rel < 0.0f) rel = 0.0f;
        if (rel > 1.0f) rel = 1.0f;
        int new_idx;
        if (scroll_valid) {
            new_idx = visible_first + (int)(rel * (float)(visible_count - 1) + 0.5f);
        } else {
            new_idx = (int)(rel * (float)(K_LINES_TOTAL - 1) + 0.5f);
        };
        if (new_idx < K_LINES_ABOVE_SP_MIN) new_idx = K_LINES_ABOVE_SP_MIN;
        if (new_idx > K_LINES_TOTAL - 1) new_idx = K_LINES_TOTAL - 1;
        if (new_idx != g_stack.sp_lines_above) {
            g_stack.sp_lines_above = new_idx;
            g_stack.pending_scroll_to_sp = true;
        };
    };

    ImDrawList *dl = ImGui::GetWindowDrawList();

    ImU32 track_col = (hovered || active) ? ui_col(UI_COL_BORDER_STRONG) : ui_col(UI_COL_BORDER);
    dl->AddRect(track_min, ImVec2(track_min.x + slider_w, track_min.y + track_size.y), track_col, ui_px(1.0f));

    int idx = stack_lines_above();
    float arrow_y;
    bool sp_off_top = false;
    bool sp_off_bottom = false;

    if (scroll_valid) {
        if (idx < visible_first) {
            arrow_y = track_min.y + 1.0f;
            sp_off_top = true;
        } else if (idx > visible_last) {
            arrow_y = track_min.y + track_size.y - 1.0f;
            sp_off_bottom = true;
        } else {
            int visible_offset = idx - visible_first;
            float row_step = data_row_h;
            arrow_y = track_min.y + ((float)visible_offset + 0.5f) * row_step;
        };
    } else {
        float row_step = track_size.y / (float)K_LINES_TOTAL;
        arrow_y = track_min.y + ((float)idx + 0.5f) * row_step;
    };

    constexpr float ARROW_HALF_HEIGHT = 6.0f;
    float arrow_half_h = ui_px(ARROW_HALF_HEIGHT);
    if (sp_off_top) {
        arrow_y = track_min.y + arrow_half_h + 1.0f;
    };
    if (sp_off_bottom) {
        arrow_y = track_min.y + track_size.y - arrow_half_h - 1.0f;
    };

    float tip_x = track_min.x + slider_w - ui_px(1.0f);
    float base_x = track_min.x + 1.0f;

    ImVec2 a = ImVec2(base_x, arrow_y - arrow_half_h);
    ImVec2 b = ImVec2(tip_x, arrow_y);
    ImVec2 c = ImVec2(base_x, arrow_y + arrow_half_h);

    /* šipka barvou značky SP (akcent); řádek SP mimo viditelnou část červeně */
    ImU32 arrow_col;
    if (sp_off_top || sp_off_bottom) {
        arrow_col = (hovered || active) ? ui_col(UI_COL_RED_TEXT) : ui_col(UI_COL_RED);
    } else {
        arrow_col = (hovered || active) ? ui_col(UI_COL_ACCENT_TEXT) : ui_col(UI_COL_ACCENT);
    };
    dl->AddTriangleFilled(a, b, c, arrow_col);

    if (hovered) {
        char tip[160];
        if (sp_off_top) {
            snprintf(tip, sizeof(tip), "%s %d / %d\n%s", _("SP row:"), idx, K_LINES_TOTAL - 1, _("(SP is above viewport)"));
        } else if (sp_off_bottom) {
            snprintf(tip, sizeof(tip), "%s %d / %d\n%s", _("SP row:"), idx, K_LINES_TOTAL - 1, _("(SP is below viewport)"));
        } else {
            snprintf(tip, sizeof(tip), "%s %d / %d", _("SP row:"), idx, K_LINES_TOTAL - 1);
        };
        ui_tooltip(tip);
    };
}


/* ========================================================================= */
/*  Stack Monitor: tabulka                                                   */
/* ========================================================================= */

/**
 * @brief Buňka Word: slovo (jantarově chvíli po změně, jen po klidu) nebo pole úpravy.
 *
 * Dvojklik zastaví emulaci (jinak by se slovo měnilo pod rukama) a otevře
 * pole 4 hex číslic; Enter slovo zapíše (LSB na adresu, MSB za ni), Esc
 * nebo klik mimo úpravu zruší. Esc v poli okno nezavře.
 *
 * Paměť změny řádku (g_stack.word_chg[row]) se obnovuje v každém snímku i během
 * úpravy (jako u CPU Registers): bez toho by po zavření editoru pozorování začalo
 * znovu (mezera ve snímcích, ui_change_update()) a slovo zapsané úpravou po klidu
 * by se nezvýraznilo.
 *
 * @param row  Řádek tabulky.
 * @param addr Adresa slova.
 * @param w    Slovo.
 *
 * @post g_stack.word_lit[row] = stav zvýraznění v tomto snímku (během úpravy se jen
 *       zaznamená, pole úpravy se jantarově nekreslí).
 */
static void stack_cell_word(int row, uint16_t addr, uint16_t w)
{
    /* paměť změny se obnovuje i během úpravy, aby vlastní zápis slova po zavření editoru zesvětlil */
    const bool lit = ui_change_update(&g_stack.word_chg[row], w);
    g_stack.word_lit[row] = lit;
    if (g_stack.word_edit_row == row) {
        if (g_stack.word_edit_just_opened) {
            snprintf(g_stack.word_edit_buf, sizeof(g_stack.word_edit_buf), "%04X", g_stack.word_edit_orig);
            ImGui::SetKeyboardFocusHere();
            g_stack.word_edit_just_opened = false;
        }
        ImGui::SetNextItemWidth(-1.0f);
        const bool commit = ImGui::InputText("##stack_word_edit", g_stack.word_edit_buf, sizeof(g_stack.word_edit_buf),
                                             ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CharsHexadecimal |
                                                 ImGuiInputTextFlags_AutoSelectAll);
        ui_test_mark("stack.word_edit");
        const bool deactivated = ImGui::IsItemDeactivated();
        const bool deactivated_edit = ImGui::IsItemDeactivatedAfterEdit();
        if (commit) {
            unsigned new_w = 0;
            if (sscanf(g_stack.word_edit_buf, "%x", &new_w) == 1) {
                const uint8_t bytes[2] = {(uint8_t)(new_w & 0xFFu), (uint8_t)((new_w >> 8) & 0xFFu)};
                if (!dbg_ui_mem_write(g_stack.word_edit_addr, bytes, 2))
                    stack_report(DBG_STACK_OWNER_MONITOR, _("The word was not written: the emulator did not respond."));
                else
                    dbg_refresh_request();
            }
            g_stack.word_edit_row = -1;
        } else if (deactivated && !deactivated_edit) {
            g_stack.word_edit_row = -1;
        }
        return;
    }
    char text[8];
    snprintf(text, sizeof(text), "%04X", w);
    char id[24];
    snprintf(id, sizeof(id), "##stack_word_%d", row);
    bool dbl = false;
    ui_tool_cell_text(id, text, lit ? UI_COL_AMBER : UI_COL_TEXT, true, false, &dbl);
    if (row == stack_lines_above()) ui_test_mark("stack.word_sp");
    ui_tooltip(_("Double-click to edit the word; this pauses the emulation. Enter writes it, Esc cancels."));
    if (dbl) {
        if (!EMULATOR_TEST_PAUSED) dbg_ui_pause();
        g_stack.word_edit_row = row;
        g_stack.word_edit_addr = addr;
        g_stack.word_edit_orig = w;
        g_stack.word_edit_just_opened = true;
    }
}

/**
 * @brief Buňka Decode: odhad návratové adresy (klik = hlavní disassembler, pravý klik = nabídka), jinak "-".
 * @param row Řádek tabulky.
 * @param d   Odhad z jádra; NULL = bez odhadu.
 */
static void stack_cell_decode(int row, const st_DBGAPI_STACK_DECODE_INFO *d)
{
    if (!d || d->type == DBGAPI_STACK_DECODE_NONE) {
        ui_tool_cell_static("-", UI_COL_TEXT_SECONDARY, true, false);
        return;
    }
    char text[48];
    switch (d->type) {
        case DBGAPI_STACK_DECODE_CALL: snprintf(text, sizeof(text), "ret CALL 0x%04X", d->target); break;
        case DBGAPI_STACK_DECODE_CALL_CC: snprintf(text, sizeof(text), "ret CALL cc 0x%04X", d->target); break;
        case DBGAPI_STACK_DECODE_RST: snprintf(text, sizeof(text), "ret RST 0x%02X", d->target); break;
        default: snprintf(text, sizeof(text), "-"); break;
    }
    char id[24];
    snprintf(id, sizeof(id), "##stack_decode_%d", row);
    ui_tool_cell_text(id, text, UI_COL_ACCENT_TEXT, true, false, NULL);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) dbg_disasm_show_in_slot(0, d->target);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        g_stack.decode_rmb_target = d->target;
        g_stack.decode_rmb_open = true;
    }
    char tip[320];
    snprintf(tip, sizeof(tip),
             _("Possible return address (heuristic).\nOpcode at W-%d: 0x%02X\nCall target: 0x%04X\n\nClick: focus primary "
               "Disassembly.\nRight-click: choose slot or copy."),
             (d->type == DBGAPI_STACK_DECODE_RST) ? 1 : 3, d->opcode, d->target);
    ui_tooltip(tip);
}

/**
 * @brief Tabulka 40 řádků paměti kolem SP.
 *
 * Řádek SP má akcentní pruh vlevo a značku SP, řádek nejnižšího SP
 * vybraného regionu značku min (SP má přednost). Řádky vybraného regionu
 * mají akcentní podklad, řádky jiných regionů slabší. Při lichém SP je
 * řádek po bajtu a Word a Decode ukazují "-".
 *
 * @pre g_stack.buf_valid.
 */
static void stack_render_table(void)
{
    const bool word_mode = (g_stack.sp_odd == 0);
    const st_DBGAPI_STACK_REGION_INFO *sel = stack_selected_region();
    const int sel_idx = sel ? (int)(sel - g_stack.regions.regions) : -1;

    if (!ui_tool_table_begin("##stack_dump", STACK_COL_COUNT, ImGuiTableFlags_BordersInnerV)) return;
    const float pad = 2.0f * ui_px(UI_TOOL_CELL_PAD_X);
    float w_hex;
    float w_bytes;
    float w_mark;
    {
        UiMonoFontScope mono;
        w_hex = ImGui::CalcTextSize("FFFF").x;
        w_bytes = ImGui::CalcTextSize("FF FF").x;
        w_mark = ImGui::CalcTextSize("min").x;
    }
    const char *h_addr = _L("Address##stack_col_addr");
    const char *h_bytes = _L("Bytes##stack_col_bytes");
    const char *h_word = _L("Word##stack_col_word");
    const char *h_decode = _L("Decode##stack_col_decode");
    char up[64];
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    /* záhlaví se kreslí verzálkami: šířka sloupce podle verzálek (delší překlad) */
    float wh[3];
    const char *hs[3] = {h_addr, h_bytes, h_word};
    for (int k = 0; k < 3; k++) {
        char shown[64];
        snprintf(shown, sizeof(shown), "%.*s", (int)(ImGui::FindRenderedTextEnd(hs[k]) - hs[k]), hs[k]);
        ui_text_upper(up, sizeof(up), shown);
        wh[k] = ImGui::CalcTextSize(up).x;
    }
    ImGui::PopFont();
    ImGui::TableSetupColumn(h_addr, ImGuiTableColumnFlags_WidthFixed, ImMax(w_hex, wh[0]) + pad);
    ImGui::TableSetupColumn(h_bytes, ImGuiTableColumnFlags_WidthFixed, ImMax(w_bytes, wh[1]) + pad);
    ImGui::TableSetupColumn(h_word, ImGuiTableColumnFlags_WidthFixed, ImMax(w_hex, wh[2]) + pad);
    ImGui::TableSetupColumn(h_decode, ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("##stack_col_mark", ImGuiTableColumnFlags_WidthFixed, w_mark + pad);
    const char *tips[STACK_COL_COUNT] = {
        _("Address of the stack slot (hex, like a memory view). The table shows 40 rows around SP; the pointer on the left "
          "moves the SP row."),
        _("The byte at the address and the next one (low byte first)."),
        _("The word at the address (little endian). Double-click to edit it; this pauses the emulation."),
        _("Possible return address: the word points just after a CALL or RST instruction (heuristic). Click opens the "
          "Disassembly, right-click offers more."),
        _("SP = row of the stack pointer. min = the lowest SP reached in the selected region (watermark)."),
    };
    ui_tool_table_headers_tips(tips);

    g_stack.hex_data_top_y_last = ImGui::GetCursorScreenPos().y;
    const float row_h = ui_px(UI_TOOL_ROW_H);
    /* okno, které se v minulém snímku nekreslilo (otevření): paměti změny slov začínají znovu a tabulka
     * odroluje na řádek SP (ve výchozím řádku 32 by jinak SP při otevření nebyl vidět) */
    const bool gap = ui_change_frame_gap(&g_stack.word_chg_frame);
    if (gap) g_stack.pending_scroll_to_sp = true;
    if (g_stack.pending_scroll_to_sp && g_stack.hex_state_valid) {
        const float target_y = ((float)stack_lines_above() + 0.5f) * row_h - (g_stack.hex_viewport_h_last - row_h) * 0.5f;
        ImGui::SetScrollY(target_y > 0.0f ? target_y : 0.0f);
        g_stack.pending_scroll_to_sp = false;
    }

    /* paměti změny slov: při lichém SP a u řádku s jinou adresou také začínají znovu */
    const int step = word_mode ? 2 : 1;
    for (int i = 0; i < K_LINES_TOTAL; i++) {
        const uint16_t addr = (uint16_t)(g_stack.base_addr - (uint32_t)i * (uint32_t)step);
        const int off = i * step;
        if (off + (step - 1) >= K_BUF_SIZE) break;
        /* buf[k] = bajt na adrese base_addr - k: LSB slova na adrese addr je buf[off], MSB (addr + 1) buf[off - 1];
         * horní řádek MSB ve výpisu nemá */
        const uint8_t b0 = g_stack.buf[off];
        const uint8_t b1 = (word_mode && off > 0) ? g_stack.buf[off - 1] : 0;
        if (gap || !word_mode || g_stack.word_chg_addr[i] != addr) {
            memset(&g_stack.word_chg[i], 0, sizeof(g_stack.word_chg[i]));
            g_stack.word_chg_addr[i] = addr;
            g_stack.word_lit[i] = false;
        }

        ImGui::PushID(i);
        ui_tool_table_row(false);
        const int region_idx = stack_region_idx_for_addr(addr);
        if (region_idx >= 0) {
            const unsigned alpha = (region_idx == sel_idx) ? K_TINT_SELECTED_ALPHA : K_TINT_OTHER_ALPHA;
            ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ui_col(stack_tint(UI_COL_ACCENT, alpha)));
        }
        const bool is_sp = (addr == g_stack.sp_now);
        if (is_sp) {
            ImGuiTable *table = ImGui::GetCurrentTable();
            if (table) {
                const float x = table->Columns[0].MinX;
                const float y = table->RowPosY1;
                ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(x, y), ImVec2(x + ui_px(UI_ACCENT_LINE_W), y + row_h), ui_col(UI_COL_ACCENT));
            }
        }

        char text[16];
        snprintf(text, sizeof(text), "%04X", addr);
        ui_tool_cell_static(text, UI_COL_TEXT_SECONDARY, true, false);
        ImGui::TableSetColumnIndex(STACK_COL_BYTES);
        if (word_mode) snprintf(text, sizeof(text), "%02X %02X", b0, b1);
        else snprintf(text, sizeof(text), "%02X", b0);
        ui_tool_cell_static(text, UI_COL_TEXT_SECONDARY, true, false);
        ImGui::TableSetColumnIndex(STACK_COL_WORD);
        if (word_mode) stack_cell_word(i, addr, (uint16_t)(((uint16_t)b1 << 8) | b0));
        else ui_tool_cell_static("-", UI_COL_TEXT_SECONDARY, true, false);
        ImGui::TableSetColumnIndex(STACK_COL_DECODE);
        stack_cell_decode(i, (word_mode && g_stack.decode_valid) ? &g_stack.decode_buf[i] : NULL);
        ImGui::TableSetColumnIndex(STACK_COL_MARK);
        if (is_sp) ui_tool_cell_static("SP", UI_COL_ACCENT_TEXT, true, false);
        else if (sel && addr == sel->watermark) ui_tool_cell_static("min", UI_COL_TEXT_SECONDARY, true, false);
        ImGui::PopID();
    }

    /* stav posunu pro posuvník v příštím snímku */
    g_stack.hex_scroll_y_last = ImGui::GetScrollY();
    g_stack.hex_viewport_h_last = ImGui::GetWindowSize().y;
    g_stack.hex_row_h_last = row_h;
    g_stack.hex_state_valid = true;
    ui_tool_table_end();
    stack_render_decode_menu();
}


/* ========================================================================= */
/*  Historie SP                                                              */
/* ========================================================================= */

/** @brief Výška pruhu značek a grafu historie ve Stack Monitoru (logické px; jako dřív 9 + 1 + 34). */
#define STACK_MON_PLOT_H (9.0f + 1.0f + 34.0f)

/**
 * @brief Výška řádků údajů historie v podobě pro Stack Monitor (dbg_stack_panel_render_history_info()).
 * @return Výška v pixelech včetně rozestupů.
 */
static float stack_history_info_height(void)
{
    const float sp = ImGui::GetStyle().ItemSpacing.y;
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float line = ImGui::GetTextLineHeight();
    ImGui::PopFont();
    float h = 2.0f * (line + sp) + ui_px(UI_CONTROL_H) + sp;
    if (g_stack.selected_history_idx >= 0 && g_stack.selected_history_idx < (int)g_stack.history_count) h += line + sp;
    return h;
}

/**
 * @brief Výška sekce SP history ve Stack Monitoru podle stavu (rozbalená, se vzorky, s vybraným vzorkem).
 * @return Výška v pixelech; 0 při vypnutém záznamu.
 */
static float stack_history_section_height(void)
{
    if (!g_stack.history_enabled) return 0.0f;
    const ImGuiStyle &style = ImGui::GetStyle();
    float h = ImGui::GetFrameHeight() + style.ItemSpacing.y;
    if (g_stack.history_header_open) {
        if (!g_stack.history_valid || g_stack.history_count == 0) {
            ImGui::PushFont(NULL, UI_FONT_SMALL);
            h += ImGui::GetTextLineHeight() + style.ItemSpacing.y;
            ImGui::PopFont();
        } else {
            h += ui_px(STACK_MON_PLOT_H) + style.ItemSpacing.y + stack_history_info_height();
        }
    }
    return h + ui_px(2.0f);
}

/**
 * @brief Sekce SP history dole ve Stack Monitoru: sbalitelný nadpis, graf a řádky údajů (jen při zapnutém záznamu).
 */
static void stack_render_history_section(void)
{
    if (!g_stack.history_enabled) return;
    const bool open = ImGui::CollapsingHeader(_L("SP history###stack_history_header"), ImGuiTreeNodeFlags_DefaultOpen);
    g_stack.history_header_open = open;
    if (!open) return;
    if (!g_stack.history_valid || g_stack.history_count == 0) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
        /* vzorky přibývají jen za běhu emulace (při změně SP); v pauze to řádek řekne */
        ImGui::TextUnformatted(EMULATOR_TEST_PAUSED ? _("No samples yet - the emulation is paused.") : _("No samples yet - recording."));
        ImGui::PopStyleColor();
        ImGui::PopFont();
        return;
    }
    float w = ImGui::GetContentRegionAvail().x;
    if (w < ui_px(46.0f)) w = ui_px(46.0f);
    dbg_stack_panel_render_history_plot(w, ui_px(STACK_MON_PLOT_H));
    dbg_stack_panel_render_history_info("mon", true);
}

extern "C" void dbg_stack_panel_render_history_plot(float width, float height)
{
    if (!g_stack.history_enabled) return;
    if (!g_stack.history_valid || g_stack.history_count == 0) return;

    /* Ochrana parametrů. */
    if (width < ui_px(46.0f)) width = ui_px(46.0f);
    if (height < ui_px(17.0f)) height = ui_px(17.0f);

    const uint32_t count = g_stack.history_count;

    /* Pruh značek a mezera, graf dostane zbytek. */
    const float marker_h = ui_px(9.0f);
    const float gap_h = ui_px(1.0f);
    const float plot_h = height - marker_h - gap_h;

    ImVec2 area_min = ImGui::GetCursorScreenPos();
    ImVec2 area_size(width, height);

    /* Stejné ID ve dvou oknech nevadí (zásobník ID je pro každé okno vlastní). */
    ImGui::InvisibleButton("##stack_history_hit", area_size);
    ui_test_mark("stack.history_plot");
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);

    ImDrawList *dl = ImGui::GetWindowDrawList();

    const ImVec2 plot_min(area_min.x, area_min.y + marker_h + gap_h);
    const ImVec2 plot_max(area_min.x + width, plot_min.y + plot_h);

    const ImVec2 mark_min(area_min.x, area_min.y);
    const ImVec2 mark_max(area_min.x + width, area_min.y + marker_h);

    /* Podklad a rámeček grafu. */
    const ImU32 col_bg = ui_col(UI_COL_PANEL);
    const ImU32 col_border = ui_col(UI_COL_BORDER);
    dl->AddRectFilled(plot_min, plot_max, col_bg);
    dl->AddRect(plot_min, plot_max, col_border);

    /* Rozsah hodnot SP pro normalizaci. */
    float sp_min = (float)g_stack.history_samples[0].sp;
    float sp_max = sp_min;
    for (uint32_t i = 1; i < count; i++) {
        float v = (float)g_stack.history_samples[i].sp;
        if (v < sp_min) sp_min = v;
        if (v > sp_max) sp_max = v;
    };
    float sp_range = sp_max - sp_min;
    if (sp_range < 1.0f) sp_range = 1.0f;

    const float plot_w_inner = plot_max.x - plot_min.x;
    auto idx_to_x = [&](uint32_t i) -> float {
        if (count <= 1) return plot_min.x;
        return plot_min.x + ((float)i / (float)(count - 1)) * plot_w_inner;
    };
    auto sp_to_y = [&](float sp) -> float {
        float norm = (sp - sp_min) / sp_range;
        return plot_max.y - norm * plot_h;
    };

    /* Svislé značky změn nad grafem: PUSH (-2) červeně, POP (+2) zeleně, jiná změna jantarově;
     * při hustých datech (víc vzorků než 2 x šířka) jen jiné změny. */
    if (g_stack.show_events && count >= 2) {
        const bool dense = ((float)count > 2.0f * plot_w_inner);
        const ImU32 col_push = ui_col(UI_COL_RED);
        const ImU32 col_pop = ui_col(UI_COL_GREEN_TEXT);
        const ImU32 col_other = ui_col(UI_COL_AMBER);

        for (uint32_t i = 1; i < count; i++) {
            int delta = (int)g_stack.history_samples[i].sp - (int)g_stack.history_samples[i - 1].sp;
            ImU32 col;
            if (delta == -2) {
                if (dense) continue;
                col = col_push;
            } else if (delta == 2) {
                if (dense) continue;
                col = col_pop;
            } else {
                col = col_other;
            };

            float x = idx_to_x(i);
            dl->AddLine(ImVec2(x, mark_min.y), ImVec2(x, mark_max.y), col, ui_px(1.0f));
        };
    };

    /* Lomená čára přes vzorky. */
    if (count >= 2) {
        static ImVec2 s_pts[DBGAPI_STACK_HISTORY_MAX];
        uint32_t n_pts = count;
        if (n_pts > DBGAPI_STACK_HISTORY_MAX) n_pts = DBGAPI_STACK_HISTORY_MAX;
        for (uint32_t i = 0; i < n_pts; i++) {
            s_pts[i].x = idx_to_x(i);
            s_pts[i].y = sp_to_y((float)g_stack.history_samples[i].sp);
        };
        dl->AddPolyline(s_pts, (int)n_pts, ui_col(UI_COL_ACCENT), ImDrawFlags_None, 1.0f);
    } else {
        float x = idx_to_x(0);
        float y = sp_to_y((float)g_stack.history_samples[0].sp);
        dl->AddCircleFilled(ImVec2(x, y), ui_px(1.0f), ui_col(UI_COL_ACCENT));
    };

    /* Vzorek pod ukazatelem, svislá čára a bublina. */
    int hover_idx = -1;
    if (hovered) {
        float mouse_x = ImGui::GetIO().MousePos.x;
        float dx = mouse_x - plot_min.x;
        if (dx < 0) dx = 0;
        if (count == 1) {
            hover_idx = 0;
        } else {
            float step = plot_w_inner / (float)(count - 1);
            if (step <= 0.0f) {
                hover_idx = 0;
            } else {
                int i = (int)(dx / step + 0.5f);
                if (i < 0) i = 0;
                if (i >= (int)count) i = (int)count - 1;
                hover_idx = i;
            };
        };
    };

    if (hover_idx >= 0) {
        float x = idx_to_x((uint32_t)hover_idx);
        dl->AddLine(ImVec2(x, plot_min.y), ImVec2(x, plot_max.y), ui_col(UI_COL_TEXT_SECONDARY), 1.0f);
        st_DBGAPI_STACK_HISTORY_SAMPLE s = g_stack.history_samples[hover_idx];
        char tip[256];
        int n = snprintf(tip, sizeof(tip), _("Sample %d   SP 0x%04X   cycle %u"), hover_idx, s.sp, (unsigned)s.cycles);
        if (hover_idx > 0 && n > 0 && (size_t)n < sizeof(tip)) {
            int delta = (int)s.sp - (int)g_stack.history_samples[hover_idx - 1].sp;
            const char *kind;
            if (delta == -2) kind = "PUSH";
            else if (delta == 2) kind = "POP";
            else kind = _("LD SP / other");
            snprintf(tip + n, sizeof(tip) - (size_t)n, "\n%s %+d (%s)", _("Change:"), delta, kind);
        }
        /* písmo bubliny se vyjme před EndTooltip() (UiTooltipScope) */
        if (UiTooltipScope tip_window{}) {
            ImGui::TextUnformatted(tip);
        }
    };

    /* Klik vybere vzorek, druhý klik na tentýž výběr zruší. */
    if (clicked && hover_idx >= 0) {
        if (g_stack.selected_history_idx == hover_idx) {
            g_stack.selected_history_idx = -1;
        } else {
            g_stack.selected_history_idx = hover_idx;
        };
    };

    /* Vybraný vzorek: trvalá svislá čára. */
    if (g_stack.selected_history_idx >= 0 && g_stack.selected_history_idx < (int)count) {
        float x = idx_to_x((uint32_t)g_stack.selected_history_idx);
        dl->AddLine(ImVec2(x, mark_min.y), ImVec2(x, plot_max.y), ui_col(UI_COL_AMBER), 1.5f);
    };
}

extern "C" void dbg_stack_panel_render_history_info(const char *id_suffix, bool in_monitor)
{
    if (!id_suffix) id_suffix = "x";
    if (!g_stack.history_enabled || !g_stack.history_valid || g_stack.history_count == 0) return;
    const uint32_t count = g_stack.history_count;
    const st_DBGAPI_STACK_HISTORY_SAMPLE first = g_stack.history_samples[0];
    const st_DBGAPI_STACK_HISTORY_SAMPLE last = g_stack.history_samples[count - 1];
    char line[256];

    ImGui::PushFont(NULL, UI_FONT_SMALL);
    ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
    char fl[160];
    snprintf(fl, sizeof(fl), _("First SP 0x%04X at cycle %u   Last SP 0x%04X at cycle %u"), first.sp, (unsigned)first.cycles, last.sp,
             (unsigned)last.cycles);
    if (in_monitor) {
        char samples[64];
        snprintf(samples, sizeof(samples), _("Samples: %u"), (unsigned)count);
        snprintf(line, sizeof(line), "%s   %s", samples, fl);
        ImGui::TextUnformatted(line);
        /* varování "stack creep" ukazuje karta souhrnu nahoře; tady by bylo podruhé */
        snprintf(line, sizeof(line), _("Slope: %.6f SP/cycle"), (double)g_stack.creep_slope);
        ImGui::TextUnformatted(line);
    } else {
        ImGui::TextUnformatted(fl);
    }
    if (g_stack.selected_history_idx >= 0 && g_stack.selected_history_idx < (int)count) {
        const st_DBGAPI_STACK_HISTORY_SAMPLE s = g_stack.history_samples[g_stack.selected_history_idx];
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_AMBER));
        snprintf(line, sizeof(line), _("Selected: sample %d   SP 0x%04X   cycle %u"), g_stack.selected_history_idx, s.sp, (unsigned)s.cycles);
        ImGui::TextUnformatted(line);
        ImGui::PopStyleColor();
        ImGui::SameLine();
        char btn[96];
        snprintf(btn, sizeof(btn), "%s##stack_hist_clear_%s", _("Clear"), id_suffix);
        if (ImGui::SmallButton(btn)) g_stack.selected_history_idx = -1;
        ui_tooltip(_("Clear the selected sample."));
    }
    ImGui::PopStyleColor();
    ImGui::PopFont();
    if (in_monitor) {
        char chk[96];
        snprintf(chk, sizeof(chk), "%s##stack_hist_events_%s", _("Show events"), id_suffix);
        ui_checkbox(chk, &g_stack.show_events);
        ui_tooltip(_("Marks above the chart: red = PUSH, green = POP, amber = LD SP or interrupt dispatch. When the data is dense "
                     "(more samples than twice the width), only the amber marks are shown."));
    }
}

extern "C" bool dbg_stack_panel_history_enabled(void)
{
    return g_stack.history_enabled;
}

extern "C" uint32_t dbg_stack_panel_history_count(void)
{
    return (g_stack.history_enabled && g_stack.history_valid) ? g_stack.history_count : 0;
}

extern "C" float dbg_stack_panel_history_slope(bool *creep)
{
    if (creep) *creep = g_stack.history_enabled && g_stack.creep_warning;
    return g_stack.history_enabled ? g_stack.creep_slope : 0.0f;
}

extern "C" bool *dbg_stack_panel_show_events(void)
{
    return &g_stack.show_events;
}


/* ========================================================================= */
/*  Obsah okna Stack Monitor                                                 */
/* ========================================================================= */

extern "C" void dbg_stack_panel_render(void)
{
    if (g_dbg_ui.refresh.should_refresh) stack_refresh_dump();
    dbg_stack_panel_frame_refresh();

    stack_render_menubar();
    stack_render_summary();
    stack_render_toolbar();

    /* zapnutí záznamu sekci historie rozbalí */
    if (g_stack.history_enabled && !g_stack.history_prev_enabled) {
        ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        g_stack.history_header_open = true;
    }
    g_stack.history_prev_enabled = g_stack.history_enabled;

    const float hist_h = stack_history_section_height();
    float top_h = ImGui::GetContentRegionAvail().y - hist_h;
    if (hist_h > 0.0f) top_h -= ImGui::GetStyle().ItemSpacing.y;
    if (top_h < ui_px(46.0f)) top_h = ui_px(46.0f);

    if (ImGui::BeginChild("##stack_top", ImVec2(0.0f, top_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar)) {
        if (!g_stack.buf_valid) {
            ui_empty_state(ICON_LC_LAYERS, _("No stack data yet"), _("The memory around SP appears at the next refresh of the debugger data."),
                           NULL);
        } else {
            const float inner_h = ImGui::GetContentRegionAvail().y;
            stack_render_sp_slider(ui_px(13.0f), inner_h);
            ImGui::SameLine(0.0f, ui_px(1.0f));
            stack_render_table();
        }
    }
    ImGui::EndChild();

    if (hist_h > 0.0f) {
        if (ImGui::BeginChild("##stack_hist", ImVec2(0.0f, hist_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar)) {
            stack_render_history_section();
        }
        ImGui::EndChild();
    }

    dbg_stack_panel_render_modals(DBG_STACK_OWNER_MONITOR);
}


/* ========================================================================= */
/*  Rozhraní pro Stack Regions                                               */
/* ========================================================================= */

extern "C" int dbg_stack_panel_regions_count(void)
{
    return g_stack.regions_valid ? g_stack.regions.count : 0;
}

extern "C" const st_DBGAPI_STACK_REGION_INFO *dbg_stack_panel_get_region(int idx)
{
    if (!g_stack.regions_valid || idx < 0 || idx >= g_stack.regions.count) return NULL;
    return &g_stack.regions.regions[idx];
}

extern "C" uint16_t dbg_stack_panel_sp_now(void)
{
    return g_stack.regions_valid ? g_stack.regions.sp_now : 0;
}

extern "C" int dbg_stack_panel_get_selected(void)
{
    return g_stack.regions_valid ? dbg_stack_region_find(&g_stack.regions, g_stack.selected_name) : -1;
}

extern "C" void dbg_stack_panel_set_selected(int idx)
{
    if (!g_stack.regions_valid || idx < 0 || idx >= g_stack.regions.count) {
        g_stack.selected_name[0] = '\0';
        return;
    }
    g_strlcpy(g_stack.selected_name, g_stack.regions.regions[idx].name, sizeof(g_stack.selected_name));
}

extern "C" const char *dbg_stack_panel_selected_name(void)
{
    return g_stack.selected_name;
}

extern "C" void dbg_stack_panel_render_region_trend(int region_idx, float width, float height)
{
    if (!g_stack.regions_valid || region_idx < 0 || region_idx >= g_stack.regions.count || !g_stack.history_enabled || !g_stack.history_valid ||
        g_stack.history_count == 0) {
        ui_tool_cell_static("-", UI_COL_TEXT_SECONDARY, true, false);
        return;
    }
    const st_DBGAPI_STACK_REGION_INFO *r = &g_stack.regions.regions[region_idx];
    float tmp[DBG_STACK_TREND_MAX];
    uint32_t in_region = 0;
    const uint32_t n = dbg_stack_trend_samples(g_stack.history_samples, g_stack.history_count, r->limit, r->base, tmp, DBG_STACK_TREND_MAX,
                                               &in_region);
    if (n == 0) {
        ui_tool_cell_static("-", UI_COL_TEXT_SECONDARY, true, false);
        return;
    }
    char id[40];
    snprintf(id, sizeof(id), "##stack_reg_trend_%d", region_idx);
    /* graf svisle uprostřed řádku */
    const float row_h = ui_px(UI_TOOL_ROW_H);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(pos.x, floorf(pos.y + (row_h - height) * 0.5f)));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ui_col(UI_COL_PANEL));
    ImGui::PushStyleColor(ImGuiCol_PlotLines, ui_col(UI_COL_ACCENT));
    ImGui::PlotLines(id, tmp, (int)n, 0, NULL, FLT_MAX, FLT_MAX, ImVec2(width, height));
    ImGui::PopStyleColor(2);
    char tip[192];
    snprintf(tip, sizeof(tip), _("Samples of the SP history in the region: %u. The trend shows the last %u."), (unsigned)in_region, (unsigned)n);
    ui_tooltip(tip);
}


/* ========================================================================= */
/*  Přenesení okna do popředí                                                */
/* ========================================================================= */

extern "C" bool dbg_stack_window_focus_begin(bool *pending)
{
    if (!pending || !*pending) return false;
    ImGui::SetNextWindowFocus();
    *pending = false;
    return true;
}

extern "C" void dbg_stack_window_focus_raise(bool was_pending)
{
    if (!was_pending) return;
    ImGuiViewport *vp = ImGui::GetWindowViewport();
    ImGuiViewport *main_vp = ImGui::GetMainViewport();
    ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
    if (vp && vp != main_vp && vp->PlatformWindowCreated && pio.Platform_SetWindowFocus) pio.Platform_SetWindowFocus(vp);
}


/* ========================================================================= */
/*  Testy a prohlídka                                                        */
/* ========================================================================= */

extern "C" void dbg_stack_panel_test_reset(void)
{
    g_stack = StackPanelState();
}

extern "C" void dbg_stack_panel_test_inject(const st_DBGAPI_STACK_REGIONS_LIST_PARAM *regions, const st_DBGAPI_STACK_HISTORY_SAMPLE *samples,
                                            uint32_t n_samples, bool history_on, const st_DBGAPI_STACK_DUMP_PARAM *dump)
{
    g_stack.test_hold = true;
    if (regions) g_stack.regions = *regions;
    else memset(&g_stack.regions, 0, sizeof(g_stack.regions));
    g_stack.regions_valid = true;
    if (n_samples > DBGAPI_STACK_HISTORY_MAX) n_samples = DBGAPI_STACK_HISTORY_MAX;
    if (samples && n_samples) memcpy(g_stack.history_samples, samples, sizeof(samples[0]) * n_samples);
    g_stack.history_count = samples ? n_samples : 0;
    g_stack.history_valid = true;
    g_stack.history_enabled = history_on;
    g_stack.history_sync_done = true;
    g_stack.selected_history_idx = -1;
    if (dump && dump->buf) {
        memcpy(g_stack.buf, dump->buf, K_BUF_SIZE);
        if (dump->decode_buf) memcpy(g_stack.decode_buf, dump->decode_buf, sizeof(g_stack.decode_buf));
        else memset(g_stack.decode_buf, 0, sizeof(g_stack.decode_buf));
        g_stack.base_addr = dump->addr;
        g_stack.sp_now = dump->sp_now;
        g_stack.sp_odd = dump->sp_odd;
        g_stack.buf_valid = true;
        g_stack.decode_valid = (dump->sp_odd == 0);
    } else {
        g_stack.buf_valid = false;
        g_stack.decode_valid = false;
    }
}

extern "C" int dbg_stack_panel_test_sp_row(void)
{
    return stack_lines_above();
}

extern "C" const char *dbg_stack_panel_test_message(void)
{
    return g_stack.test_last_msg;
}

extern "C" const char *dbg_stack_panel_test_form_error(void)
{
    return g_stack.form_error;
}

extern "C" bool dbg_stack_panel_test_word_lit(int row)
{
    return (row >= 0 && row < K_LINES_TOTAL) ? g_stack.word_lit[row] : false;
}


/* ========================================================================= */
/*  Uložení voleb do INI, sekce [STACK_PANEL]                                */
/* ========================================================================= */

namespace {

/** @brief Sekce INI je zaregistrovaná (dbg_stack_panel_cfg_init() je idempotentní). */
bool s_cfg_panel_registered = false;

/**
 * @brief Čtení starého klíče lock_sp_center: 1 = řádek SP uprostřed tabulky.
 *
 * Klíč sp_lines_above je zaregistrovaný až po něm, takže když INI obsahuje
 * oba, platí sp_lines_above.
 */
void cfg_propagate_lock_sp_center(void *e, void *data)
{
    (void)data;
    if (cfgelement_get_bool_value((st_CFGELEMENT *)e)) g_stack.sp_lines_above = K_LINES_ABOVE_SP_CENTERED;
}

/** @brief Uložení starého klíče lock_sp_center: vždy 0 (platí sp_lines_above). */
void cfg_save_lock_sp_center(void *e, void *data)
{
    (void)data;
    cfgelement_set_bool_value((st_CFGELEMENT *)e, 0);
}

/** @brief Čtení sp_lines_above (oříznuto na K_LINES_ABOVE_SP_MIN až K_LINES_TOTAL - 1). */
void cfg_propagate_sp_lines_above(void *e, void *data)
{
    (void)data;
    int v = (int)cfgelement_get_unsigned_value((st_CFGELEMENT *)e);
    if (v < K_LINES_ABOVE_SP_MIN) v = K_LINES_ABOVE_SP_MIN;
    if (v > K_LINES_TOTAL - 1) v = K_LINES_TOTAL - 1;
    g_stack.sp_lines_above = v;
}

/** @brief Uložení sp_lines_above. */
void cfg_save_sp_lines_above(void *e, void *data)
{
    (void)data;
    cfgelement_set_unsigned_value((st_CFGELEMENT *)e, (unsigned)stack_lines_above());
}

/** @brief Čtení viditelnosti okna Stack Regions. */
void cfg_propagate_show_regions_window(void *e, void *data)
{
    (void)data;
    if (g_gui) g_gui->showStackRegionsWindow = cfgelement_get_bool_value((st_CFGELEMENT *)e) ? true : false;
}

/** @brief Uložení viditelnosti okna Stack Regions. */
void cfg_save_show_regions_window(void *e, void *data)
{
    (void)data;
    cfgelement_set_bool_value((st_CFGELEMENT *)e, (g_gui && g_gui->showStackRegionsWindow) ? 1 : 0);
}

/** @brief Čtení viditelnosti okna Stack History. */
void cfg_propagate_show_history_window(void *e, void *data)
{
    (void)data;
    if (g_gui) g_gui->showStackHistoryWindow = cfgelement_get_bool_value((st_CFGELEMENT *)e) ? true : false;
}

/** @brief Uložení viditelnosti okna Stack History. */
void cfg_save_show_history_window(void *e, void *data)
{
    (void)data;
    cfgelement_set_bool_value((st_CFGELEMENT *)e, (g_gui && g_gui->showStackHistoryWindow) ? 1 : 0);
}

} /* anonymní jmenný prostor */

extern "C" void dbg_stack_panel_cfg_init(void)
{
    if (s_cfg_panel_registered) return;
    s_cfg_panel_registered = true;

    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, (char *)"STACK_PANEL");
    if (!cmod) return; /* sekce už existuje: panel pojede bez ukládání */
    cfgmodule_set_registration_owner(cmod, CFGOWNER_UI); /* sekce UI: háčky volá jen vlákno UI */

    CFGELM *elm;
    elm = cfgmodule_register_new_element(cmod, (char *)"lock_sp_center", CFGENTYPE_BOOL, 0);
    cfgelement_set_propagate_cb(elm, cfg_propagate_lock_sp_center, NULL);
    cfgelement_set_save_cb(elm, cfg_save_lock_sp_center, NULL);

    /* rozsah v INI zůstává 0 až 39 (starší verze ukládaly i 0); čtení ořízne na 1 */
    elm = cfgmodule_register_new_element(cmod, (char *)"sp_lines_above", CFGENTYPE_UNSIGNED, (unsigned)K_LINES_ABOVE_SP_DEFAULT, (unsigned)0,
                                         (unsigned)(K_LINES_TOTAL - 1));
    cfgelement_set_propagate_cb(elm, cfg_propagate_sp_lines_above, NULL);
    cfgelement_set_save_cb(elm, cfg_save_sp_lines_above, NULL);

    elm = cfgmodule_register_new_element(cmod, (char *)"show_regions_window", CFGENTYPE_BOOL, 0);
    cfgelement_set_propagate_cb(elm, cfg_propagate_show_regions_window, NULL);
    cfgelement_set_save_cb(elm, cfg_save_show_regions_window, NULL);

    elm = cfgmodule_register_new_element(cmod, (char *)"show_history_window", CFGENTYPE_BOOL, 0);
    cfgelement_set_propagate_cb(elm, cfg_propagate_show_history_window, NULL);
    cfgelement_set_save_cb(elm, cfg_save_show_history_window, NULL);

    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
