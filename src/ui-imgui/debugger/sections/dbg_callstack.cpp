/**
 * @file   dbg_callstack.cpp
 * @brief  Obsah okna Callstack (experimental): nabídka View, lišta, tabulka stínového zásobníku, stavový řádek a dialogy.
 *
 * Okno ukazuje stínový zásobník volání, který vede jádro (emulator/debugger/
 * callstack.h): rámce vznikají při CALL, RST, přijetí přerušení a NMI,
 * zanikají při RET. Shora dolů: nabídka View (sloupce Frame a Pxclk),
 * nástrojová lišta (přepínač Record, štítky druhů rámců Interrupts a
 * Synthetic, nápověda, vpravo Divergences s počtem a Reset), tabulka rámců
 * (nejmladší nahoře) a stavový řádek (stav záznamu, hloubka a čítače).
 *
 * Data: při taktu obnovy debuggeru (g_dbg_ui.refresh.should_refresh) panel
 * pošle DBGAPI_CMD_GET_CALLSTACK s limitem 50 ms a odpověď zkopíruje do
 * vlastní kopie (g_cs). Když je fronta příkazů plná nebo příkaz nestihne
 * limit, zůstane poslední kopie. Výjimka: dialog Divergences čte ring
 * nedávných divergencí jádra přímo (callstack_get_recent_diverg()) z UI
 * vlákna, bez fronty a bez zámku (inventura V135; důsledek [neověřeno]).
 *
 * Výběr řádku drží identitu rámce (takt CPU při vstupu, SP a návratová
 * adresa), ne pozici v tabulce: zásobník se za běhu emulace mění každou
 * obnovu. Kontextová nabídka řádku patří kopii rámce z okamžiku pravého
 * kliku, takže při změně zásobníku pod otevřenou nabídkou nepůsobí na jiný
 * rámec.
 *
 * Jména symbolů cílů se hledají jen po obnově kopie nebo po změně databáze
 * symbolů (sym_db_get_version()), ne každý snímek.
 *
 * @par Vlákna
 * Jen UI vlákno; g_cs čte a zapisuje jen ono.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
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

#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <string>
#include <vector>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "i18n.h"

#include "dbg_callstack.h"
#include "ui-imgui/debugger/debugger_state.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"

extern "C" {
#include "emulator/debugger/dbgapi_cmdrq.h"
#include "emulator/debugger/dbgapi_ui.h"
#include "emulator/debugger/callstack.h"
#include "emulator/debugger/bookmarks/bookmarks.h"
#include "emulator/debugger/symbols/sym_db.h"
#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"
}
#include "gdg/video.h" /* VIDEO_SCREEN_WIDTH pro rozklad polohy rastru na řádek a sloupec */

/* g_dbgapi_cmdrq_queue je definovaná v emulator/debugger/dbgapi.c. */
extern "C" st_DBGAPI_CMDRQ_QUEUE g_dbgapi_cmdrq_queue;

/** @brief Index sloupce Frame v tabulce rámců (výchozí skrytý). */
#define CS_COL_FRAME 6
/** @brief Index sloupce Pxclk v tabulce rámců (výchozí skrytý). */
#define CS_COL_PXCLK 9
/** @brief Počet sloupců tabulky rámců. */
#define CS_COLUMNS 11
/** @brief Počet sloupců tabulky dialogu Divergences. */
#define CS_DIVERG_COLUMNS 9
/** @brief Počet řádků, na které má tabulka dialogu Divergences výšku (víc roluje). */
#define CS_DIVERG_ROWS 8

/* ========================================================================= */
/*  Stav panelu                                                              */
/* ========================================================================= */

namespace {

/**
 * @brief Identita rámce stínového zásobníku pro výběr řádku.
 *
 * Rámec se pozná podle taktu CPU při vstupu, SP po uložení návratové adresy
 * a návratové adresy; pozice v tabulce se s hloubkou mění.
 */
struct CsFrameKey {
    uint64_t cycles = 0;  /**< st_CALLSTACK_ENTRY.cycles_at_entry */
    uint16_t sp = 0;      /**< st_CALLSTACK_ENTRY.sp_at_entry */
    uint16_t ret = 0;     /**< st_CALLSTACK_ENTRY.return_addr */
};

/**
 * @brief Stav panelu mezi snímky: kopie poslední odpovědi jádra a volby UI.
 *
 * Invarianty: `valid` je false do první úspěšné obnovy; `sym_names` má
 * po cs_sym_cache_update() stejný počet prvků jako `entries`; `has_sel`
 * znamená, že rámec `sel` v `entries` je (jinak se výběr zruší).
 * Přístup jen z UI vlákna.
 */
struct CallstackPanelState {
    std::vector<st_CALLSTACK_ENTRY> entries; /**< kopie zásobníku, od nejstaršího rámce po nejmladší */

    int current_depth = 0;          /**< hloubka zásobníku při poslední obnově */
    int max_depth_reached = 0;      /**< největší hloubka od posledního nulování */
    uint32_t divergence_count = 0;  /**< součet divergencí (trampolína + longjmp + nesoulad) */
    uint32_t diverg_trampoline = 0; /**< RET nad prázdným zásobníkem (PUSH + RET) */
    uint32_t diverg_longjmp = 0;    /**< RET odebral víc rámců naráz */
    uint32_t diverg_mismatch = 0;   /**< RET nesouhlasil s vrcholem, odebrán jeden rámec */
    uint32_t sp_swap_count = 0;     /**< výměny SP (jádro V1 nepočítá, vždy 0) */
    uint32_t overflow_count = 0;    /**< pokusy o vložení nad CALLSTACK_MAX_DEPTH */
    uint32_t stack_discard_count = 0; /**< SP vyskočil nad nejhlubší sledovaný rámec */
    bool active = false;            /**< záznam běží (g_callstack_active jádra) */
    bool valid = false;             /**< kopie pochází z odpovědi jádra (nebo z testu) */

    /** Takt CPU v okamžiku kopie; sloupec Cycles In = cycles_now - cycles_at_entry. */
    uint64_t cycles_now = 0;

    /* volby ukládané do INI ([CALLSTACK_PANEL]) */
    bool hide_irq = false;   /**< skrýt rámce přerušení a NMI (štítek Interrupts vypnutý) */
    bool hide_synth = false; /**< skrýt syntetické rámce (štítek Synthetic vypnutý) */

    /* výběr a nabídka řádku */
    bool has_sel = false;                /**< nějaký rámec je vybraný */
    CsFrameKey sel;                      /**< vybraný rámec */
    bool ctx_request = false;            /**< pravý klik: otevřít nabídku řádku v tomto snímku */
    st_CALLSTACK_ENTRY ctx_entry = {};   /**< kopie rámce, ke kterému nabídka patří */

    /* dialogy */
    bool confirm_reset = false;   /**< dotaz před nulováním je otevřený */
    bool diverg_request = false;  /**< otevřít dialog Divergences */
    int diverg_center_frames = 0; /**< snímky, po které se dialog Divergences drží na středu okna (ui_modal_center_next()) */

    /* sloupce Frame a Pxclk (nabídka View) */
    bool col_frame_on = false;    /**< sloupec Frame je zobrazený (stav tabulky z minulého snímku) */
    bool col_pxclk_on = false;    /**< sloupec Pxclk je zobrazený */
    bool col_frame_toggle = false; /**< žádost nabídky o přepnutí sloupce Frame */
    bool col_pxclk_toggle = false; /**< žádost nabídky o přepnutí sloupce Pxclk */

    /* jména symbolů cílů (obnova jen při nové kopii nebo nové verzi sym_db) */
    std::vector<std::string> sym_names; /**< jméno symbolu cíle pro každý prvek entries; prázdné = bez symbolu */
    bool sym_dirty = true;              /**< kopie se změnila, jména je třeba najít znovu */
    unsigned sym_version = 0;           /**< verze sym_db, pro kterou jména platí */

    /** [test] Obnova z jádra je vypnutá (data dodal dbg_callstack_test_inject()). */
    bool test_hold = false;
};

CallstackPanelState g_cs;

}  /* anonymous namespace */


/* ========================================================================= */
/*  Obnova z jádra                                                           */
/* ========================================================================= */

/**
 * @brief Obnoví kopii stínového zásobníku z jádra (DBGAPI_CMD_GET_CALLSTACK).
 *
 * Obsluha příkazu v emu vlákně alokuje pole rámců; panel ho zkopíruje do
 * g_cs.entries a uvolní přes callstack_snapshot_free(). Při plné frontě
 * nebo vypršení limitu 50 ms zůstane poslední kopie.
 *
 * Vedlejší efekty: mění g_cs (rámce, čítače, active, valid); označí jména
 * symbolů k obnově.
 */
static void callstack_refresh(void)
{
    if (dbgapi_ui_queue_is_full(&g_dbgapi_cmdrq_queue)) return;

    st_DBGAPI_CALLSTACK_GET_PARAM p;
    memset(&p, 0, sizeof(p));
    if (!dbgapi_ui_submit_cmd_sync(&g_dbgapi_cmdrq_queue, DBGAPI_CMD_GET_CALLSTACK, &p, NULL, 50)) return;

    /* vlastnictví p.entries přechází na volajícího: po kopii uvolnit */
    g_cs.entries.clear();
    if (p.entries && p.count > 0) {
        const st_CALLSTACK_ENTRY *src = (const st_CALLSTACK_ENTRY *)p.entries;
        g_cs.entries.assign(src, src + p.count);
    }
    g_cs.current_depth = p.current_depth;
    g_cs.max_depth_reached = p.max_depth_reached;
    g_cs.divergence_count = p.divergence_count;
    g_cs.diverg_trampoline = p.diverg_trampoline;
    g_cs.diverg_longjmp = p.diverg_longjmp;
    g_cs.diverg_mismatch = p.diverg_mismatch;
    g_cs.sp_swap_count = p.sp_swap_count;
    g_cs.overflow_count = p.overflow_count;
    g_cs.stack_discard_count = p.stack_discard_count;
    g_cs.cycles_now = p.cycles_now;
    g_cs.active = (p.active != 0);
    g_cs.valid = true;
    g_cs.sym_dirty = true;

    if (p.entries) callstack_snapshot_free((st_CALLSTACK_ENTRY *)p.entries);
}


/**
 * @brief Vyprázdní kopii zásobníku a čítače v panelu (po nulování nebo zapnutí záznamu).
 *
 * Vedlejší efekty: zruší výběr; jména symbolů se obnoví.
 */
static void cs_clear_copy(void)
{
    g_cs.entries.clear();
    g_cs.current_depth = 0;
    g_cs.max_depth_reached = 0;
    g_cs.divergence_count = 0;
    g_cs.diverg_trampoline = 0;
    g_cs.diverg_longjmp = 0;
    g_cs.diverg_mismatch = 0;
    g_cs.sp_swap_count = 0;
    g_cs.overflow_count = 0;
    g_cs.stack_discard_count = 0;
    g_cs.has_sel = false;
    g_cs.sym_dirty = true;
}


/**
 * @brief Má panel co nulovat (rámce nebo nenulové čítače)?
 * @return true = Reset by zahodil data a má se zeptat.
 */
static bool cs_has_data(void)
{
    return !g_cs.entries.empty() || g_cs.max_depth_reached > 0 || g_cs.divergence_count > 0 || g_cs.sp_swap_count > 0 ||
           g_cs.overflow_count > 0 || g_cs.stack_discard_count > 0;
}


/**
 * @brief Vynuluje stínový zásobník a čítače v jádře (DBGAPI_CMD_CALLSTACK_RESET) a při úspěchu i kopii panelu.
 *
 * Při neúspěchu (vypršení limitu) zůstane kopie do příští obnovy.
 */
static void cs_do_reset(void)
{
    if (dbg_ui_callstack_reset()) cs_clear_copy();
}


/**
 * @brief Obnoví jména symbolů cílů, když se změnila kopie zásobníku nebo databáze symbolů.
 *
 * Hledá v bance rámce (st_CALLSTACK_ENTRY.bank_id), stejně jako dřív při
 * kreslení řádku.
 */
static void cs_sym_cache_update(void)
{
    const unsigned version = sym_db_get_version();
    if (!g_cs.sym_dirty && g_cs.sym_version == version && g_cs.sym_names.size() == g_cs.entries.size()) return;
    g_cs.sym_names.assign(g_cs.entries.size(), std::string());
    for (size_t i = 0; i < g_cs.entries.size(); i++) {
        const st_CALLSTACK_ENTRY &e = g_cs.entries[i];
        const st_SYMBOL *sym = sym_db_lookup_by_addr((uint32_t)e.target_addr, e.bank_id);
        if (sym && sym->name) g_cs.sym_names[i] = sym->name;
    }
    g_cs.sym_dirty = false;
    g_cs.sym_version = version;
}


/* ========================================================================= */
/*  Pomocné funkce                                                           */
/* ========================================================================= */

/**
 * @brief Krátké jméno druhu rámce pro sloupec Kind.
 * @param kind Hodnota en_CALLSTACK_ENTRY_KIND.
 * @return Statický řetězec ("CALL", "RST", "IRQ0" ... "SYNT", "?"); nepřekládá se (je to značka druhu).
 */
static const char *kind_to_str(uint8_t kind)
{
    switch (kind) {
        case CS_KIND_CALL: return "CALL";
        case CS_KIND_RST: return "RST";
        case CS_KIND_IRQ_IM0: return "IRQ0";
        case CS_KIND_IRQ_IM1: return "IRQ1";
        case CS_KIND_IRQ_IM2: return "IRQ2";
        case CS_KIND_NMI: return "NMI";
        case CS_KIND_SYNTHETIC: return "SYNT";
        default: return "?";
    }
}


/**
 * @brief Je rámec přerušením nebo NMI (štítek Interrupts)?
 * @param kind Hodnota en_CALLSTACK_ENTRY_KIND.
 * @return true pro IRQ v IM 0, 1, 2 a NMI.
 */
static bool kind_is_irq_or_nmi(uint8_t kind)
{
    return kind == CS_KIND_IRQ_IM0 || kind == CS_KIND_IRQ_IM1 || kind == CS_KIND_IRQ_IM2 || kind == CS_KIND_NMI;
}


/**
 * @brief Prošel rámec štítky druhů?
 * @param e Rámec.
 * @return true = řádek se zobrazí.
 */
static bool cs_frame_shown(const st_CALLSTACK_ENTRY &e)
{
    if (g_cs.hide_irq && kind_is_irq_or_nmi(e.kind)) return false;
    if (g_cs.hide_synth && e.kind == CS_KIND_SYNTHETIC) return false;
    return true;
}


/**
 * @brief Patří rámec k identitě výběru?
 * @param e Rámec.
 * @param k Identita.
 * @return true = je to tentýž rámec.
 */
static bool cs_key_match(const st_CALLSTACK_ENTRY &e, const CsFrameKey &k)
{
    return e.cycles_at_entry == k.cycles && e.sp_at_entry == k.sp && e.return_addr == k.ret;
}


/**
 * @brief Identita rámce pro výběr.
 * @param e Rámec.
 * @return Identita.
 */
static CsFrameKey cs_key_of(const st_CALLSTACK_ENTRY &e)
{
    CsFrameKey k;
    k.cycles = e.cycles_at_entry;
    k.sp = e.sp_at_entry;
    k.ret = e.return_addr;
    return k;
}


/**
 * @brief Bublina se zalomeným textem, když je ukazatel nad poslední položkou nebo když @p force.
 * @param text  Přeložený text; NULL nebo prázdný = nic.
 * @param force true = ukázat bez ohledu na poslední položku (volající ověřil polohu myši sám).
 */
static void cs_tooltip(const char *text, bool force)
{
    if (!text || !*text) return;
    if (!force && !ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
    /* písmo a zalamování se vyjmou před EndTooltip() (UiTooltipScope) */
    if (UiTooltipScope tip{}) {
        ImGui::TextUnformatted(text);
    }
}


/**
 * @brief Šířka sloupce tabulky z nejširšího vzorku obsahu a ze záhlaví (verzálky, malé písmo).
 * @param header Jméno sloupce (část od "##" se nepočítá).
 * @param sample Nejširší očekávaný obsah buňky.
 * @param mono   true = obsah se kreslí neproporcionálním písmem.
 * @param extra  Přídavek k šířce obsahu v pixelech (ikona).
 * @return Šířka obsahu sloupce v pixelech (bez okrajů buňky).
 */
static float cs_col_w(const char *header, const char *sample, bool mono, float extra)
{
    char shown[64], upper[64];
    const char *end = ImGui::FindRenderedTextEnd(header);
    snprintf(shown, sizeof(shown), "%.*s", (int)(end - header), header);
    ui_text_upper(upper, sizeof(upper), shown);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float hw = ImGui::CalcTextSize(upper, NULL, false).x;
    ImGui::PopFont();
    float cw;
    {
        ImFont *font = mono ? ui_font_mono() : NULL;
        if (font) ImGui::PushFont(font, 0.0f);
        cw = ImGui::CalcTextSize(sample, NULL, false).x + extra;
        if (font) ImGui::PopFont();
    }
    return ceilf(hw > cw ? hw : cw);
}


/* ========================================================================= */
/*  Nabídka View a lišta                                                     */
/* ========================================================================= */

/**
 * @brief Nabídka okna: View > Frame Column, Pxclk Column.
 *
 * Položky jen žádají přepnutí; tabulka ho provede v témže snímku
 * (ImGui::TableSetColumnEnabled() smí jen uvnitř tabulky). Zaškrtnutí
 * ukazuje stav tabulky z minulého snímku.
 */
static void cs_render_menubar(void)
{
    if (!ui_tool_menubar_begin()) return;
    if (ImGui::BeginMenu(_L("View##cs_menu_view"))) {
        if (ImGui::MenuItem(_L("Frame Column##cs_view_frame"), NULL, g_cs.col_frame_on)) g_cs.col_frame_toggle = true;
        if (ImGui::MenuItem(_L("Pxclk Column##cs_view_pxclk"), NULL, g_cs.col_pxclk_on)) g_cs.col_pxclk_toggle = true;
        ImGui::EndMenu();
    }
    ui_test_mark("cs.menu_view");
    ui_tool_menubar_end();
}


/**
 * @brief Text nápovědy okna (značka za štítky druhů): ovládání řádků a sloupců.
 * @param buf  Výstup.
 * @param size Velikost výstupu.
 */
static void cs_help_text(char *buf, size_t size)
{
    snprintf(buf, size, "%s\n\n- %s\n- %s\n- %s\n- %s\n- %s\n\n- %s\n- %s\n- %s\n\n%s %s", _("Callstack panel controls"),
             _("Row click: focus disasm at Call address"), _("Row Shift+click: focus disasm at Target address"),
             _("Row double-click: open Disasm #2 at Call"), _("Row right-click: context menu (bookmark, BP, copy, ...)"),
             _("Row hover: tooltip with frame details"), _("Column header right-click: show/hide columns"),
             _("Column header drag: reorder columns"), _("Column border drag: resize"),
             _("Frame and Pxclk columns are hidden by default."), _("The View menu shows them."));
}


/**
 * @brief Nástrojová lišta: Record, štítky Interrupts a Synthetic, nápověda; vpravo Divergences a Reset.
 *
 * Record zapíná a vypíná záznam v jádře (DBGAPI_CMD_CALLSTACK_SET_ACTIVE,
 * dbg_ui_callstack_set_active()); zapnutí jádro spojí s vynulováním
 * zásobníku a čítačů, panel proto při úspěšném zapnutí vyprázdní i kopii.
 * Při neúspěchu (vypršení limitu) zůstane stav, který srovná příští obnova.
 * Štítky mění jen zobrazení (hide_irq, hide_synth). Reset nad neprázdným
 * zásobníkem nebo nenulovými čítači se zeptá.
 */
static void cs_render_toolbar(void)
{
    ui_toolbar_begin("cs_toolbar");
    bool rec = g_cs.active;
    if (ui_toolbar_toggle(_L("Record##cs_record"), ICON_LC_CIRCLE_DOT, &rec,
                          _("Record the call stack. Switching recording on clears the stack and the counters."))) {
        bool after = g_cs.active;
        if (dbg_ui_callstack_set_active(rec, &after)) {
            if (after && !g_cs.active) cs_clear_copy();
            g_cs.active = after;
        }
    }
    ui_test_mark("cs.record");

    ui_toolbar_item();
    const char *chips[2] = {_("Interrupts"), _("Synthetic")};
    bool states[2] = {!g_cs.hide_irq, !g_cs.hide_synth};
    if (ui_toggle_chips("cs_kinds", chips, states, 2)) {
        g_cs.hide_irq = !states[0];
        g_cs.hide_synth = !states[1];
    }
    ui_tooltip(_("Show frames by kind: Interrupts = IRQ in IM 0, 1, 2 and NMI; Synthetic = frames added when a RET did not "
                 "match the stack. Calls (CALL and RST) are always shown."));
    ui_test_mark("cs.chips");
    char help[2048];
    cs_help_text(help, sizeof(help));
    ui_help_marker(help);

    ui_toolbar_right();
    char diverg[96];
    snprintf(diverg, sizeof(diverg), "%s %u###cs_diverg", _("Divergences"), (unsigned)g_cs.divergence_count);
    if (ui_toolbar_button(diverg, ICON_LC_GIT_BRANCH, true, _("Show the recent divergence events (where a RET did not match the stack).")))
        g_cs.diverg_request = true;
    ui_test_mark("cs.diverg");
    if (ui_toolbar_button(_L("Reset##cs_reset"), ICON_LC_ROTATE_CCW, true,
                          _("Clear the call stack and all counters (asks first when there is something to clear)."))) {
        if (cs_has_data()) g_cs.confirm_reset = true;
        else cs_do_reset();
    }
    ui_test_mark("cs.reset");
    ui_toolbar_end();
}


/* ========================================================================= */
/*  Tabulka rámců                                                            */
/* ========================================================================= */

/**
 * @brief Bublina řádku: návod ke klikání a údaje rámce.
 * @param e Rámec.
 */
static void cs_row_tooltip(const st_CALLSTACK_ENTRY &e)
{
    /* písmo bubliny se vyjme před EndTooltip() (UiTooltipScope) */
    UiTooltipScope tip;
    if (!tip) return;
    {
        ImGui::TextUnformatted(_("Click: focus disasm at Call"));
        ImGui::TextUnformatted(_("Shift+Click: focus disasm at Target"));
        ImGui::TextUnformatted(_("Double-click: open in Disasm #2 at Call"));
        ImGui::TextUnformatted(_("Right-click: more actions"));
        ImGui::Separator();
        ImGui::Text("%s 0x%04X", _("Return:"), e.return_addr);
        ImGui::Text("%s 0x%04X", _("Call:"), e.call_site_addr);
        ImGui::Text("%s 0x%04X", _("Target:"), e.target_addr);
        ImGui::Text("%s 0x%04X", _("SP:"), e.sp_at_entry);
        ImGui::Text("%s %s", _("Kind:"), kind_to_str(e.kind));
        if (e.kind == CS_KIND_IRQ_IM2) ImGui::Text("%s 0x%04X", _("IM2 vector:"), e.im2_vector_addr);
        if ((e.flags & CS_FLAG_DIVERGENT) != 0) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_AMBER));
            ImGui::TextUnformatted(_("DIVERGENT (push+ret trampoline or longjmp)"));
            ImGui::PopStyleColor();
        }
    }
}


/**
 * @brief Kontextová nabídka řádku, kreslená mimo řádek nad kopií rámce z okamžiku pravého kliku.
 *
 * Položky beze změny proti dřívějšímu panelu: skoky do disassembleru
 * (hlavní okno a Disassembly #2), záložky, breakpointy a kopie adres do
 * schránky (zápis "1234h" jako dřív; schránka se nemění).
 *
 * @pre Uvnitř okna, po tabulce, každý snímek na stejné úrovni zásobníku ID.
 */
static void cs_row_context(void)
{
    if (g_cs.ctx_request) {
        ImGui::OpenPopup("##cs_row_ctx");
        g_cs.ctx_request = false;
    }
    if (!ImGui::BeginPopup("##cs_row_ctx")) return;
    const st_CALLSTACK_ENTRY &e = g_cs.ctx_entry;
    char buf[64];

    if (ImGui::MenuItem(_L("Focus disasm at Call###cs_focus_call"))) dbg_disasm_show_in_slot(0, e.call_site_addr);
    if (ImGui::MenuItem(_L("Focus disasm at Target###cs_focus_target"))) dbg_disasm_show_in_slot(0, e.target_addr);
    if (ImGui::MenuItem(_L("Open Disasm #2 at Call###cs_disasm2_call"))) dbg_disasm_show_in_slot(1, e.call_site_addr);
    if (ImGui::MenuItem(_L("Open Disasm #2 at Target###cs_disasm2_target"))) dbg_disasm_show_in_slot(1, e.target_addr);
    ImGui::Separator();
    if (ImGui::MenuItem(_L("Add bookmark at Call###cs_bm_call"))) {
        const st_SYMBOL *sym = sym_db_lookup_by_addr((uint32_t)e.call_site_addr, e.bank_id);
        if (sym && sym->name && sym->name[0]) snprintf(buf, sizeof(buf), "%s", sym->name);
        else snprintf(buf, sizeof(buf), "#%04X", e.call_site_addr);
        bookmarks_add(buf, "");
        g_gui->showBookmarksWindow = true;
    }
    if (ImGui::MenuItem(_L("Add bookmark at Target###cs_bm_target"))) {
        const st_SYMBOL *sym = sym_db_lookup_by_addr((uint32_t)e.target_addr, e.bank_id);
        if (sym && sym->name && sym->name[0]) snprintf(buf, sizeof(buf), "%s", sym->name);
        else snprintf(buf, sizeof(buf), "#%04X", e.target_addr);
        bookmarks_add(buf, "");
        g_gui->showBookmarksWindow = true;
    }
    ImGui::Separator();
    if (ImGui::MenuItem(_L("Set BP at Call###cs_bp_call"))) dbg_ui_bp_add(e.call_site_addr, NULL);
    if (ImGui::MenuItem(_L("Set BP at Target###cs_bp_target"))) dbg_ui_bp_add(e.target_addr, NULL);
    ImGui::Separator();
    if (ImGui::MenuItem(_L("Copy Call address###cs_copy_call"))) {
        snprintf(buf, sizeof(buf), "%04Xh", e.call_site_addr);
        ImGui::SetClipboardText(buf);
    }
    if (ImGui::MenuItem(_L("Copy Target address###cs_copy_target"))) {
        snprintf(buf, sizeof(buf), "%04Xh", e.target_addr);
        ImGui::SetClipboardText(buf);
    }
    if (ImGui::MenuItem(_L("Copy Return address###cs_copy_ret"))) {
        snprintf(buf, sizeof(buf), "%04Xh", e.return_addr);
        ImGui::SetClipboardText(buf);
    }
    ImGui::EndPopup();
}


/**
 * @brief Buňka Kind: značka druhu; divergentní rámec jantarově s ikonou varování, přerušení barvou akcentu.
 * @param e Rámec.
 */
static void cs_cell_kind(const st_CALLSTACK_ENTRY &e)
{
    unsigned col = UI_COL_TEXT;
    if ((e.flags & CS_FLAG_DIVERGENT) != 0) {
        col = UI_COL_AMBER;
        const float is = ui_px(UI_ICON_SIZE);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        if (ui_draw_icon(ImGui::GetWindowDrawList(), ImVec2(pos.x, floorf(pos.y + (ui_px(UI_TOOL_ROW_H) - is) * 0.5f)), is,
                         ICON_LC_TRIANGLE_ALERT, ui_col(UI_COL_AMBER))) {
            ImGui::SetCursorScreenPos(ImVec2(pos.x + is + ui_px(UI_ROW_GAP * 0.5f), pos.y));
        } else {
            /* bez písma ikon nese značku text */
            char text[16];
            snprintf(text, sizeof(text), "! %s", kind_to_str(e.kind));
            ui_tool_cell_static(text, col, true, false);
            return;
        }
    } else if (kind_is_irq_or_nmi(e.kind)) {
        col = UI_COL_ACCENT_TEXT;
    } else if (e.kind == CS_KIND_SYNTHETIC) {
        col = UI_COL_TEXT_SECONDARY;
    }
    ui_tool_cell_static(kind_to_str(e.kind), col, true, false);
}


/**
 * @brief Jeden řádek tabulky rámců.
 *
 * Položka přes celý řádek nese výběr a kliky jako dřív: klik vybere a skočí
 * v hlavním disassembleru na adresu volání, Shift+klik na cíl, dvojklik
 * otevře Disassembly #2 na adrese volání; pravý klik vybere a otevře
 * nabídku nad kopií rámce.
 *
 * @param ui_idx  Pozice od vrcholu (0 = nejmladší rámec).
 * @param vec_idx Index v g_cs.entries.
 * @param first   true = první vykreslený řádek (značka pro testy).
 */
static void cs_render_row(int ui_idx, int vec_idx, bool first)
{
    const st_CALLSTACK_ENTRY &e = g_cs.entries[(size_t)vec_idx];
    const bool selected = g_cs.has_sel && cs_key_match(e, g_cs.sel);
    ui_tool_table_row(selected);
    ImGui::PushID(ui_idx);

    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    if (ImGui::Selectable("##row", selected,
                          ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick,
                          ImVec2(0.0f, ui_px(UI_TOOL_ROW_H)))) {
        g_cs.has_sel = true;
        g_cs.sel = cs_key_of(e);
        const bool shift = ImGui::GetIO().KeyShift;
        const uint16_t addr = shift ? e.target_addr : e.call_site_addr;
        dbg_disasm_show_in_slot(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) ? 1 : 0, addr);
    }
    ImGui::PopStyleColor();
    if (first) ui_test_mark("cs.row0");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) cs_row_tooltip(e);
    if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        g_cs.has_sel = true;
        g_cs.sel = cs_key_of(e);
        g_cs.ctx_entry = e;
        g_cs.ctx_request = true;
    }
    ImGui::SetCursorScreenPos(pos);

    char num[32];
    snprintf(num, sizeof(num), "%d", ui_idx);
    ui_tool_cell_static(num, UI_COL_TEXT_SECONDARY, true, true);
    ImGui::TableSetColumnIndex(1);
    ui_tool_cell_static_hex(e.return_addr, 4, UI_COL_TEXT);
    ImGui::TableSetColumnIndex(2);
    ui_tool_cell_static_hex(e.call_site_addr, 4, UI_COL_TEXT);
    ImGui::TableSetColumnIndex(3);
    ui_tool_cell_static_hex(e.target_addr, 4, UI_COL_TEXT);
    ImGui::TableSetColumnIndex(4);
    const std::string &sym = g_cs.sym_names[(size_t)vec_idx];
    if (!sym.empty()) ui_tool_cell_static(sym.c_str(), UI_COL_TEXT, false, false);
    else ui_tool_cell_static(_("(no symbol)"), UI_COL_TEXT_SECONDARY, false, false);
    ImGui::TableSetColumnIndex(5);
    cs_cell_kind(e);

    /* poloha rastru při vstupu do rámce: řádek a sloupec v celém řádku (šířka VIDEO_SCREEN_WIDTH) */
    const uint32_t v_width = (uint32_t)VIDEO_SCREEN_WIDTH;
    if (ImGui::TableSetColumnIndex(CS_COL_FRAME)) {
        snprintf(num, sizeof(num), "%u", (unsigned)e.screens_total);
        ui_tool_cell_static(num, UI_COL_TEXT, true, true);
    }
    ImGui::TableSetColumnIndex(7);
    snprintf(num, sizeof(num), "%u", (unsigned)(e.pxclk_in_screen / v_width));
    ui_tool_cell_static(num, UI_COL_TEXT, true, true);
    ImGui::TableSetColumnIndex(8);
    snprintf(num, sizeof(num), "%u", (unsigned)(e.pxclk_in_screen % v_width));
    ui_tool_cell_static(num, UI_COL_TEXT, true, true);
    if (ImGui::TableSetColumnIndex(CS_COL_PXCLK)) {
        snprintf(num, sizeof(num), "%llu", (unsigned long long)e.pxclk_total);
        ui_tool_cell_static(num, UI_COL_TEXT, true, true);
    }
    ImGui::TableSetColumnIndex(10);
    /* takty CPU od vstupu do rámce po okamžik kopie (nejstarší rámec má nejvíc) */
    const uint64_t cyc_in = (g_cs.cycles_now > e.cycles_at_entry) ? g_cs.cycles_now - e.cycles_at_entry : 0;
    snprintf(num, sizeof(num), "%llu", (unsigned long long)cyc_in);
    ui_tool_cell_static(num, UI_COL_TEXT, true, true);

    ImGui::PopID();
}


/**
 * @brief Tabulka rámců (jen viditelné řádky přes clipper) nebo prázdný stav.
 *
 * Prázdné stavy: záznam vypnutý a zásobník prázdný (tlačítko Start
 * Recording zapne záznam), záznam běží a zásobník je prázdný, štítky
 * skryly všechny rámce (tlačítko Show All).
 */
static void cs_render_body(void)
{
    if (g_cs.entries.empty()) {
        if (!g_cs.active) {
            if (ui_empty_state_ex(ICON_LC_CIRCLE_DOT, _("Recording is off"),
                                  _("Switch Record on to follow calls, interrupts and returns of the running program."),
                                  _L("Start Recording##cs_empty_record"), ICON_LC_CIRCLE_DOT)) {
                bool after = false;
                if (dbg_ui_callstack_set_active(true, &after)) {
                    if (after) cs_clear_copy();
                    g_cs.active = after;
                }
            }
            ui_test_mark("cs.empty_action");
        } else {
            ui_empty_state(ICON_LC_LAYERS, _("The call stack is empty"),
                           _("A frame appears when the program calls a subroutine or an interrupt is accepted."), NULL);
        }
        return;
    }

    /* viditelné rámce od vrcholu (vector je od nejstaršího) */
    const int n = (int)g_cs.entries.size();
    std::vector<int> vis;
    vis.reserve((size_t)n);
    for (int ui_idx = 0; ui_idx < n; ui_idx++) {
        const int vec_idx = (n - 1) - ui_idx;
        if (cs_frame_shown(g_cs.entries[(size_t)vec_idx])) vis.push_back(ui_idx);
    }
    if (vis.empty()) {
        if (ui_empty_state_ex(ICON_LC_FILTER, _("No rows match the filter."), _("All frames are hidden by the Interrupts and Synthetic switches."),
                              _L("Show All##cs_empty_show_all"), NULL)) {
            g_cs.hide_irq = false;
            g_cs.hide_synth = false;
        }
        ui_test_mark("cs.empty_action");
        return;
    }

    if (!ui_tool_table_begin("##cs_frames", CS_COLUMNS, ImGuiTableFlags_Reorderable | ImGuiTableFlags_Hideable)) return;
    const float pad = ui_px(UI_ROW_GAP * 0.5f);
    const float w_hex = cs_col_w(_L("Return##cs_col_ret"), "0x0000", true, 0.0f);
    ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, cs_col_w("#", "999", true, 0.0f));
    ImGui::TableSetupColumn(_L("Return##cs_col_ret"), ImGuiTableColumnFlags_WidthFixed, w_hex);
    ImGui::TableSetupColumn(_L("Call##cs_col_call"), ImGuiTableColumnFlags_WidthFixed, w_hex);
    ImGui::TableSetupColumn(_L("Target##cs_col_target"), ImGuiTableColumnFlags_WidthFixed, w_hex);
    ImGui::TableSetupColumn(_L("Symbol##cs_col_sym"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn(_L("Kind##cs_col_kind"), ImGuiTableColumnFlags_WidthFixed,
                            cs_col_w(_L("Kind##cs_col_kind"), "SYNT", true, ui_px(UI_ICON_SIZE) + pad));
    ImGui::TableSetupColumn(_L("Frame##cs_col_frame"), ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultHide,
                            cs_col_w(_L("Frame##cs_col_frame"), "9999999", true, 0.0f));
    ImGui::TableSetupColumn(_L("Line##cs_col_line"), ImGuiTableColumnFlags_WidthFixed, cs_col_w(_L("Line##cs_col_line"), "999", true, 0.0f));
    ImGui::TableSetupColumn(_L("Px##cs_col_px"), ImGuiTableColumnFlags_WidthFixed, cs_col_w(_L("Px##cs_col_px"), "9999", true, 0.0f));
    ImGui::TableSetupColumn(_L("Pxclk##cs_col_pxclk"), ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultHide,
                            cs_col_w(_L("Pxclk##cs_col_pxclk"), "9999999999", true, 0.0f));
    ImGui::TableSetupColumn(_L("Cycles In##cs_col_cyc"), ImGuiTableColumnFlags_WidthFixed,
                            cs_col_w(_L("Cycles In##cs_col_cyc"), "99999999", true, 0.0f));
    /* žádosti nabídky View; stav pro zaškrtnutí položek */
    if (g_cs.col_frame_toggle) ImGui::TableSetColumnEnabled(CS_COL_FRAME, !g_cs.col_frame_on);
    if (g_cs.col_pxclk_toggle) ImGui::TableSetColumnEnabled(CS_COL_PXCLK, !g_cs.col_pxclk_on);
    g_cs.col_frame_toggle = false;
    g_cs.col_pxclk_toggle = false;
    g_cs.col_frame_on = (ImGui::TableGetColumnFlags(CS_COL_FRAME) & ImGuiTableColumnFlags_IsEnabled) != 0;
    g_cs.col_pxclk_on = (ImGui::TableGetColumnFlags(CS_COL_PXCLK) & ImGuiTableColumnFlags_IsEnabled) != 0;
    ui_tool_table_headers();

    ImGuiListClipper clip;
    clip.Begin((int)vis.size(), ui_px(UI_TOOL_ROW_H));
    bool first = true;
    while (clip.Step()) {
        for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
            const int ui_idx = vis[(size_t)r];
            cs_render_row(ui_idx, (n - 1) - ui_idx, first);
            first = false;
        }
    }
    ui_tool_table_end();
}


/* ========================================================================= */
/*  Stavový řádek a dialogy                                                  */
/* ========================================================================= */

/**
 * @brief Stavový řádek: vlevo stav záznamu, vpravo hloubka a čítače s bublinou rozpisu.
 */
static void cs_render_statusline(void)
{
    char right[256];
    snprintf(right, sizeof(right), _("Depth %d (max %d)   Divergences %u   SP swaps %u   Overflow %u   Discarded %u"), g_cs.current_depth,
             g_cs.max_depth_reached, (unsigned)g_cs.divergence_count, (unsigned)g_cs.sp_swap_count, (unsigned)g_cs.overflow_count,
             (unsigned)g_cs.stack_discard_count);
    ui_statusline(g_cs.active ? _("Recording is on") : _("Recording is off"), false, right);
    if (ui_statusline_right_hovered()) {
        char tip[2048];
        snprintf(tip, sizeof(tip), "%s\n%s %u\n%s %u\n%s %u\n\n%s\n%s\n%s\n\n%s", _("Divergence breakdown"), _("Trampoline:"),
                 (unsigned)g_cs.diverg_trampoline, _("Longjmp:"), (unsigned)g_cs.diverg_longjmp, _("Mismatch:"), (unsigned)g_cs.diverg_mismatch,
                 _("Trampoline = PUSH+RET (e.g. CP/M BDOS dispatch)"), _("Longjmp    = RET unwinds multiple frames at once"),
                 _("Mismatch   = RET top mismatch, conservative pop"),
                 _("Discard counter = SP jumped above deepest tracked frame "
                   "(possible stack reset: warm boot, ROM reset, exception, "
                   "OS scheduler). Counter only - shadow is NOT auto-cleared "
                   "(OS patterns like CP/M BDOS multi-stack would false-trigger). "
                   "If counter grows during analysis, press Reset for clean start."));
        cs_tooltip(tip, true);
    }
}


/**
 * @brief Jméno druhu události divergence.
 * @param kind Hodnota en_CALLSTACK_DIVERG_KIND.
 * @return Přeložené jméno.
 */
static const char *cs_diverg_kind_str(uint8_t kind)
{
    switch (kind) {
        case CS_DIVERG_TRAMPOLINE: return _("Trampoline");
        case CS_DIVERG_LONGJMP: return _("Longjmp");
        case CS_DIVERG_MISMATCH: return _("Mismatch");
        case CS_DIVERG_STACK_DISCARD: return _("Discard");
        default: return "?";
    }
}


/**
 * @brief Dialog Divergences: tabulka posledních událostí divergence z ringu jádra a tlačítko Close.
 *
 * Ring čte přímo z UI vlákna každý snímek, kdy je dialog otevřený
 * (callstack_get_recent_diverg(), viz hlavička souboru). Close, Enter
 * i Esc dialog zavřou; klávesu, která ho zavřela, nedostane okno pod ním.
 *
 * Dialog leží na středu okna Callstack jako dotaz Reset. Zalamovaná nápověda
 * patičky mění v prvních snímcích jeho výšku, proto ho ui_modal_center_next()
 * po otevření drží na středu UI_MODAL_RECENTER_FRAMES snímků (dřív se
 * středil jen při objevení a zůstal posunutý nahoru přes titulek okna).
 *
 * @pre Uvnitř okna na úrovni okna, každý snímek na stejné úrovni zásobníku ID.
 */
static void cs_render_diverg_modal(void)
{
    char name[160];
    snprintf(name, sizeof(name), "%s###cs_diverg_modal", _("Divergence Events"));
    if (g_cs.diverg_request) {
        ImGui::OpenPopup(name);
        g_cs.diverg_request = false;
        g_cs.diverg_center_frames = UI_MODAL_RECENTER_FRAMES;
    }
    ui_modal_center_next(&g_cs.diverg_center_frames);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar();
        return;
    }
    ui_layout_push();
    bool close = false;

    st_CALLSTACK_DIVERG_EVENT events[CALLSTACK_DIVERG_RING_SIZE];
    const int n = callstack_get_recent_diverg(events);

    /* šířky sloupců z textu; tabulka má šířku jejich součtu */
    const char *heads[CS_DIVERG_COLUMNS] = {
        "#",              _L("Kind##cs_dv_kind"),     _L("RET Address##cs_dv_ret"), _L("Popped Target##cs_dv_pop"),
        _L("SP Before##cs_dv_sp"), _L("Top Return##cs_dv_topret"), _L("Top SP##cs_dv_topsp"), _L("Top Kind##cs_dv_topkind"),
        _L("Depth##cs_dv_depth")};
    const char *samples[CS_DIVERG_COLUMNS] = {"99", "Trampoline", "0x0000", "0x0000", "0x0000", "0x0000", "0x0000", "SYNT", "999"};
    float widths[CS_DIVERG_COLUMNS];
    float total_w = 0.0f;
    for (int c = 0; c < CS_DIVERG_COLUMNS; c++) {
        widths[c] = cs_col_w(heads[c], samples[c], c != 1, 0.0f);
        total_w += widths[c] + 2.0f * ui_px(UI_TOOL_CELL_PAD_X);
    }
    total_w += ImGui::GetStyle().ScrollbarSize + 2.0f * ui_border_px();

    ImGui::PushFont(NULL, UI_FONT_SMALL);
    ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
    ImGui::TextUnformatted(_("Recent divergence events (ring buffer, oldest first)"));
    ImGui::PopStyleColor();
    ImGui::PopFont();

    const float body_h = ui_px(UI_TOOL_ROW_H) * (float)(CS_DIVERG_ROWS + 1) + 2.0f * ui_border_px();
    if (ImGui::BeginChild("##cs_diverg_body", ImVec2(total_w, body_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar)) {
        if (n == 0) {
            ui_empty_state(ICON_LC_GIT_BRANCH, _("No divergence events recorded yet."), NULL, NULL);
        } else if (ui_tool_table_begin("##cs_diverg_table", CS_DIVERG_COLUMNS, ImGuiTableFlags_None)) {
            for (int c = 0; c < CS_DIVERG_COLUMNS; c++) ImGui::TableSetupColumn(heads[c], ImGuiTableColumnFlags_WidthFixed, widths[c]);
            ui_tool_table_headers();
            for (int i = 0; i < n; i++) {
                const st_CALLSTACK_DIVERG_EVENT &e = events[i];
                ImGui::PushID(i);
                ui_tool_table_row(false);
                char num[16];
                snprintf(num, sizeof(num), "%d", i);
                ui_tool_cell_static(num, UI_COL_TEXT_SECONDARY, true, true);
                ImGui::TableSetColumnIndex(1);
                ui_tool_cell_static(cs_diverg_kind_str(e.kind), UI_COL_TEXT, false, false);
                ImGui::TableSetColumnIndex(2);
                /* RETI a RETN hook neumí přečíst: jádro zapíše nuly */
                if (e.ret_pc == 0 && e.pop_target == 0 && e.sp_before == 0) ui_tool_cell_static("RETI/N", UI_COL_TEXT_SECONDARY, true, false);
                else ui_tool_cell_static_hex(e.ret_pc, 4, UI_COL_TEXT);
                ImGui::TableSetColumnIndex(3);
                ui_tool_cell_static_hex(e.pop_target, 4, UI_COL_TEXT);
                ImGui::TableSetColumnIndex(4);
                ui_tool_cell_static_hex(e.sp_before, 4, UI_COL_TEXT);
                ImGui::TableSetColumnIndex(5);
                if (e.shadow_depth == 0) ui_tool_cell_static("-", UI_COL_TEXT_SECONDARY, true, false);
                else ui_tool_cell_static_hex(e.top_return, 4, UI_COL_TEXT);
                ImGui::TableSetColumnIndex(6);
                if (e.shadow_depth == 0) ui_tool_cell_static("-", UI_COL_TEXT_SECONDARY, true, false);
                else ui_tool_cell_static_hex(e.top_sp, 4, UI_COL_TEXT);
                ImGui::TableSetColumnIndex(7);
                if (e.top_kind == 0xFF) ui_tool_cell_static(_("empty"), UI_COL_TEXT_SECONDARY, false, false);
                else ui_tool_cell_static(kind_to_str(e.top_kind), UI_COL_TEXT, true, false);
                ImGui::TableSetColumnIndex(8);
                snprintf(num, sizeof(num), "%u", (unsigned)e.shadow_depth);
                ui_tool_cell_static(num, UI_COL_TEXT, true, true);
                ImGui::PopID();
            }
            ui_tool_table_end();
        }
    }
    ImGui::EndChild();

    const char *close_lbl = _L("Close##cs_diverg_close");
    const char *buttons[1] = {close_lbl};
    ui_dialog_footer_begin(_("Tip: RET pc shows where divergence occurred. Open it in disasm to investigate the calling pattern."), buttons, 1);
    if (ui_dialog_footer_button(close_lbl, UI_BUTTON_PRIMARY)) close = true;
    ui_test_mark("cs.diverg_close");
    ui_dialog_footer_end();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !ImGui::IsAnyItemActive()) close = true;
    ui_layout_pop();
    if (close) {
        /* Enter nebo Esc, které dialog vyřídily, nesmí v tomto snímku dostat nikdo další */
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}


/* ========================================================================= */
/*  Veřejné rozhraní                                                         */
/* ========================================================================= */

extern "C" void dbg_callstack_render(void)
{
    if (g_dbg_ui.refresh.should_refresh && !g_cs.test_hold) callstack_refresh();

    /* výběr rámce, který ze zásobníku zmizel, se zruší */
    if (g_cs.has_sel) {
        bool found = false;
        for (const st_CALLSTACK_ENTRY &e : g_cs.entries) {
            if (cs_key_match(e, g_cs.sel)) {
                found = true;
                break;
            }
        }
        if (!found) g_cs.has_sel = false;
    }
    cs_sym_cache_update();

    cs_render_menubar();
    cs_render_toolbar();
    if (ImGui::BeginChild("##cs_body", ImVec2(0.0f, -ui_statusline_height()))) {
        cs_render_body();
        cs_row_context();
    }
    ImGui::EndChild();
    cs_render_statusline();

    if (ui_confirm_modal("cs_confirm_reset", &g_cs.confirm_reset, _("Reset Callstack?"),
                         _("Clear the recorded call stack and all counters (depth maximum, divergences, overflows, discards)?"),
                         _L("Reset##cs_confirm_reset_yes"), true) == 1)
        cs_do_reset();
    cs_render_diverg_modal();
}


extern "C" bool dbg_callstack_test_record_active(void)
{
    return g_cs.active;
}


extern "C" bool dbg_callstack_test_kind_shown(int which)
{
    return which == 0 ? !g_cs.hide_irq : !g_cs.hide_synth;
}


extern "C" int dbg_callstack_test_selected_depth(void)
{
    if (!g_cs.has_sel) return -1;
    const int n = (int)g_cs.entries.size();
    for (int i = 0; i < n; i++) {
        if (cs_key_match(g_cs.entries[(size_t)i], g_cs.sel)) return (n - 1) - i;
    }
    return -1;
}


extern "C" void dbg_callstack_test_inject(const st_CALLSTACK_ENTRY *entries, int count, bool active, uint32_t divergences)
{
    g_cs.test_hold = true;
    g_cs.entries.clear();
    if (entries && count > 0) g_cs.entries.assign(entries, entries + count);
    g_cs.current_depth = count;
    g_cs.max_depth_reached = (count > g_cs.max_depth_reached) ? count : g_cs.max_depth_reached;
    g_cs.active = active;
    g_cs.valid = true;
    g_cs.divergence_count = divergences;
    g_cs.diverg_trampoline = divergences;
    g_cs.sym_dirty = true;
}


extern "C" void dbg_callstack_test_release(void)
{
    /* přiřazení drží objekt na místě: adresy voleb navázané na INI platí dál */
    g_cs = CallstackPanelState();
}


/* ========================================================================= */
/*  cfgmain - sekce [CALLSTACK_PANEL]                                        */
/* ========================================================================= */

extern "C" void dbg_callstack_cfg_init(void)
{
    static bool s_registered = false;
    if (s_registered) return;
    s_registered = true;

    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, (char *)"CALLSTACK_PANEL");
    if (!cmod) return;
    cfgmodule_set_registration_owner(cmod, CFGOWNER_UI); /* sekce UI: háčky volá jen vlákno UI */

    CFGELM *elm;
    /* pole jsou bool: vazba cfgelement_bind_bool() (vazba handlery by četla a zapisovala int přes sousední pole) */
    elm = cfgmodule_register_new_element(cmod, (char *)"hide_irq", CFGENTYPE_BOOL, 0);
    cfgelement_bind_bool(elm, &g_cs.hide_irq);
    elm = cfgmodule_register_new_element(cmod, (char *)"hide_synth", CFGENTYPE_BOOL, 0);
    cfgelement_bind_bool(elm, &g_cs.hide_synth);

    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
}


#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
