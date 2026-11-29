/**
 * @file   dbg_profiler_pc.cpp
 * @brief  Záložka "Per PC" okna CPU Profiler (viz dbg_profiler_pc.h).
 *
 * Shora dolů: nástrojová lišta (hlavní tlačítko Start / Stop, rozsah adres
 * From a To s předponou 0x, nápověda; vpravo Export... a Reset), tabulka
 * adres a stavový řádek (kontrolka a stav sběru, vpravo součty a rozdělení
 * času).
 *
 * Každých 250 ms (jen když je záložka vidět) si vyžádá nejvýše
 * DBGAPI_PROFILER_PC_ROWS_MAX řádků v rozsahu adres, které vybere a seřadí
 * emulátor podle zvoleného sloupce (T-stavy, počet a WAIT sestupně, adresa
 * vzestupně; profiler_pc.h), a k nim souhrn. Kopie se pak řadí místně podle
 * směru zvoleného v tabulce: vzestupné řazení podle počtu tedy jen obrátí
 * těch 1000 řádků, které emulátor vybral jako nejvyšší (bubliny záhlaví to
 * říkají). Řadí se jen po obnově a po změně řazení, ne každý snímek.
 * Symbol řádku = nejbližší symbol na adrese nebo pod ní (+ posun), dohledaný
 * v UI vlákně jen pro viditelné řádky.
 *
 * Klik na řádek ho vybere a otevře adresu v Disassembly #1, pravý klik
 * nabídne breakpoint a Disassembly #2 až #5 nad kopií adresy řádku.
 *
 * Export dělá emu vlákno a zapíše všechny adresy s vykonáním (ne jen
 * zobrazené řádky a bez ohledu na rozsah) seřazené podle adresy.
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence: GPLv3
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <string>
#include <vector>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "i18n.h"

#include "dbg_profiler_pc.h"
#include "ui-imgui/debugger/profiler/profiler_common.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"  /* dbg_disasm_show_in_slot */
#include "ui-imgui/debugger/dbgapi_helpers.h"             /* dbg_ui_bp_add, dbg_ui_profiler_pc */
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

extern "C" {
#include "emulator/debugger/dbgapi_cmdrq.h"
#include "emulator/debugger/profiler_pc.h"
#include "emulator/debugger/symbols/sym_db.h"
}


namespace {

/** @brief Sloupce tabulky (ColumnUserID = hodnota). */
enum PcCol {
    PC_COL_ADDR = 0,  /**< Adresa instrukce. */
    PC_COL_SYMBOL,    /**< Nejbližší symbol + posun (neřaditelné). */
    PC_COL_COUNT,     /**< Počet vykonání. */
    PC_COL_PCT,       /**< Podíl na T-stavech všech instrukcí (řadí jako T-states). */
    PC_COL_TSTATES,   /**< Součet T-stavů. */
    PC_COL_AVG,       /**< Průměr T-stavů na vykonání (neřaditelné). */
    PC_COL_WAIT,      /**< Součet čekacích stavů. */
    PC_COL_COUNT_ALL  /**< Počet sloupců. */
};

/**
 * @brief Stav záložky mezi snímky (jen UI vlákno).
 *
 * @invariant rows obsahuje nejvýše DBGAPI_PROFILER_PC_ROWS_MAX položek a je seřazené podle sort_col a sort_asc.
 * @invariant from <= 0xFFFF a to <= 0xFFFF (hex pole se 4 číslicemi).
 */
struct PcPanelState {
    std::vector<st_PROFILER_PC_ROW> rows; /**< Poslední načtené řádky (seřazené místně). */
    st_PROFILER_PC_SUMMARY summary {};    /**< Poslední souhrn. */
    size_t total_rows = 0;                /**< Adres s vykonáním v rozsahu. */
    bool valid = false;                   /**< Aspoň jeden úspěšný GET. */
    double last_refresh_s = -1.0;         /**< Čas posledního GET (ImGui::GetTime), záporný = načíst hned. */

    en_PROFILER_PC_SORT server_sort = PROFILER_PC_SORT_TSTATES; /**< Řazení pro GET. */
    int sort_col = PC_COL_TSTATES;        /**< Sloupec řazení v tabulce. */
    bool sort_asc = false;                /**< Směr řazení v tabulce. */

    unsigned from = 0x0000;               /**< Rozsah adres - od. */
    unsigned to = 0xFFFF;                 /**< Rozsah adres - do (včetně). */

    ProfilerSymCache syms;                /**< Adresy symbolů pro sloupec Symbol. */

    bool has_sel = false;                 /**< Nějaký řádek je vybraný. */
    uint16_t sel_pc = 0;                  /**< Adresa vybraného řádku. */
    bool ctx_request = false;             /**< Pravý klik: otevřít nabídku řádku v tomto snímku. */
    uint16_t ctx_pc = 0;                  /**< Adresa řádku, ke kterému nabídka patří. */

    bool confirm_reset = false;           /**< Dotaz před vynulováním je otevřený. */
    bool export_dialog_open = false;      /**< Souborový dialog exportu je otevřený. */
    bool export_error_open = false;       /**< Modál chyby exportu je otevřený. */
    char export_error[256] = "";          /**< Text chyby exportu. */

    /** [test, prohlídka] Obnova z jádra je vypnutá (data dodal dbg_profiler_pc_test_inject()). */
    bool test_hold = false;
};

PcPanelState g_pc;


/** @brief Seřadí g_pc.rows podle sort_col a sort_asc (při shodě podle adresy). */
void pc_sort_rows(void)
{
    const int col = g_pc.sort_col;
    const bool asc = g_pc.sort_asc;
    std::stable_sort(g_pc.rows.begin(), g_pc.rows.end(), [col, asc](const st_PROFILER_PC_ROW &a, const st_PROFILER_PC_ROW &b) {
        uint64_t ka, kb;
        switch (col) {
            case PC_COL_COUNT: ka = a.count; kb = b.count; break;
            case PC_COL_PCT:
            case PC_COL_TSTATES: ka = a.tstates; kb = b.tstates; break;
            case PC_COL_WAIT: ka = a.wait; kb = b.wait; break;
            default: ka = a.pc; kb = b.pc; break;
        }
        if (ka != kb) return asc ? (ka < kb) : (ka > kb);
        return a.pc < b.pc;
    });
}


/**
 * @brief Odešle operaci START, STOP nebo RESET a vyžádá okamžitou obnovu.
 * @param op Operace (START vynuluje data, viz bublina Start).
 */
void pc_send_op(en_DBGAPI_PROFILER_PC_OP op)
{
    st_DBGAPI_PROFILER_PC_PARAM p;
    memset(&p, 0, sizeof(p));
    p.op = op;
    p.reset = true;
    if (dbg_ui_profiler_pc(&p, DBG_UI_PROFILER_OP_TIMEOUT_MS)) {
        g_pc.summary = p.out_summary;
        if (op == DBGAPI_PROFILER_PC_OP_RESET || op == DBGAPI_PROFILER_PC_OP_START) {
            g_pc.rows.clear();
            g_pc.total_rows = 0;
            g_pc.has_sel = false;
        }
    }
    g_pc.last_refresh_s = -1.0;
}


/**
 * @brief Načte souhrn a řádky (GET) do g_pc a seřadí je.
 *
 * Při plné frontě nebo vypršení limitu nechá předchozí data.
 */
void pc_refresh(void)
{
    std::vector<st_DBGAPI_PROFILER_PC_ROW> buf(DBGAPI_PROFILER_PC_ROWS_MAX);
    st_DBGAPI_PROFILER_PC_PARAM p;
    memset(&p, 0, sizeof(p));
    p.op = DBGAPI_PROFILER_PC_OP_GET;
    p.sort = g_pc.server_sort;
    /* obrácený rozsah se prohodí (jako v záložce Coverage) */
    p.lo = (uint16_t)(g_pc.from <= g_pc.to ? g_pc.from : g_pc.to);
    p.hi = (uint16_t)(g_pc.from <= g_pc.to ? g_pc.to : g_pc.from);
    p.with_symbols = false;
    p.rows = buf.data();
    p.rows_max = buf.size();
    if (!dbg_ui_profiler_pc(&p, DBG_UI_PROFILER_GET_TIMEOUT_MS)) return;
    g_pc.rows.clear();
    for (size_t i = 0; i < p.out_written; i++) g_pc.rows.push_back(buf[i].r);
    g_pc.summary = p.out_summary;
    g_pc.total_rows = p.out_total;
    g_pc.valid = true;
    pc_sort_rows();
}


/** @brief Řazení na serveru odpovídající sloupci tabulky. */
en_PROFILER_PC_SORT pc_server_sort_for_col(int col)
{
    switch (col) {
        case PC_COL_COUNT: return PROFILER_PC_SORT_COUNT;
        case PC_COL_WAIT: return PROFILER_PC_SORT_WAIT;
        case PC_COL_ADDR: return PROFILER_PC_SORT_ADDR;
        default: return PROFILER_PC_SORT_TSTATES;
    }
}


/**
 * @brief Obslouží otevřený dialog exportu; po potvrzení zapíše CSV emulátorem (všechny adresy, podle adresy).
 *
 * Export čeká na emu vlákno nejvýš DBG_UI_PROFILER_EXPORT_TIMEOUT_MS; po
 * vypršení ukáže chybu (inventura V142: soubor může emu vlákno dopsat
 * později; důsledek [neověřeno]).
 */
void pc_render_export_dialog(void)
{
    if (!g_pc.export_dialog_open) return;
    if (!ui_file_dialog_display("ProfilerPcExportDialog")) return;
    if (ImGuiFileDialog::Instance()->IsOk()) {
        const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
        st_DBGAPI_PROFILER_PC_PARAM p;
        memset(&p, 0, sizeof(p));
        p.op = DBGAPI_PROFILER_PC_OP_EXPORT;
        p.sort = PROFILER_PC_SORT_ADDR;
        p.path = path.c_str();
        if (!dbg_ui_profiler_pc(&p, DBG_UI_PROFILER_EXPORT_TIMEOUT_MS)) {
            g_strlcpy(g_pc.export_error, p.out_error[0] ? p.out_error : _("Export failed"), sizeof(g_pc.export_error));
            g_pc.export_error_open = true;
        }
    }
    ImGuiFileDialog::Instance()->Close();
    g_pc.export_dialog_open = false;
}


/**
 * @brief Text nápovědy záložky (značka za rozsahem).
 * @param buf  Výstup.
 * @param size Velikost výstupu.
 */
void pc_help_text(char *buf, size_t size)
{
    snprintf(buf, size, "%s\n\n- %s\n- %s\n- %s\n- %s\n- %s\n- %s", _("Per-PC profiler"),
             _("Counts every executed instruction by its address: executions,\n"
               "T-states (including wait states) and WAIT states."),
             _("Unlike Functions it also sees code that is jumped to, not called."), _("Block instructions (LDIR, ...) count every repetition."),
             _("Address = logical PC, memory banks are not told apart."), _("Range: show only addresses within it (hex)."),
             _("Only the first 1000 rows of the chosen sort column are shown;\n"
               "Export CSV writes all addresses."));
}


/** @brief Lišta: Start / Stop, rozsah From a To, nápověda; vpravo Export... a Reset. */
void pc_render_toolbar(void)
{
    ui_toolbar_begin("pfpc_toolbar");
    const bool active = g_pc.summary.active;
    if (profiler_run_button(active, _("Start clears the previous data.")))
        pc_send_op(active ? DBGAPI_PROFILER_PC_OP_STOP : DBGAPI_PROFILER_PC_OP_START);
    ui_test_mark("pfpc.run");

    ui_toolbar_text(_("From"));
    ui_toolbar_item();
    if (ui_hex_field_prefixed("pfpc_from", &g_pc.from, 4)) g_pc.last_refresh_s = -1.0;
    ui_tooltip(_("Lowest address shown (hex)."));
    ui_test_mark("pfpc.from");
    ui_toolbar_text(_("To"));
    ui_toolbar_item();
    if (ui_hex_field_prefixed("pfpc_to", &g_pc.to, 4)) g_pc.last_refresh_s = -1.0;
    ui_tooltip(_("Highest address shown (hex, inclusive)."));
    ui_test_mark("pfpc.to");
    char help[1024];
    pc_help_text(help, sizeof(help));
    ui_help_marker(help);

    ui_toolbar_right();
    if (ui_toolbar_button(_L("Export...##pfpc_export"), ICON_LC_DOWNLOAD, g_pc.summary.unique_pcs > 0,
                          _("Export all executed addresses (not only the rows shown and regardless of the range), sorted by address, to a "
                            "CSV file. The emulator writes the file."))) {
        g_pc.export_dialog_open = true;
        profiler_open_export_dialog("ProfilerPcExportDialog", _("Export per-PC profile as CSV"), ".csv,.*", "profiler_pc", "csv");
    }
    ui_test_mark("pfpc.export");
    if (ui_toolbar_button(_L("Reset##pfpc_reset"), ICON_LC_ROTATE_CCW, true,
                          _("Clear the collected data (asks first when there is something to clear)."))) {
        if (g_pc.summary.unique_pcs > 0 || !g_pc.rows.empty()) g_pc.confirm_reset = true;
        else pc_send_op(DBGAPI_PROFILER_PC_OP_RESET);
    }
    ui_test_mark("pfpc.reset");
    ui_toolbar_end();
}


/**
 * @brief Kontextová nabídka řádku nad adresou z okamžiku pravého kliku (položky beze změny).
 * @pre Uvnitř okna, každý snímek na stejné úrovni zásobníku ID.
 */
void pc_row_context(void)
{
    if (g_pc.ctx_request) {
        ImGui::OpenPopup("##pfpc_row_ctx");
        g_pc.ctx_request = false;
    }
    if (!ImGui::BeginPopup("##pfpc_row_ctx")) return;
    const uint16_t pc = g_pc.ctx_pc;
    if (ImGui::MenuItem(_L("Set Breakpoint###pf_bp"))) dbg_ui_bp_add(pc, NULL);
    ImGui::Separator();
    if (ImGui::MenuItem(_L("Show in Disassembly #2###pf_d2"))) dbg_disasm_show_in_slot(1, pc);
    if (ImGui::MenuItem(_L("Show in Disassembly #3###pf_d3"))) dbg_disasm_show_in_slot(2, pc);
    if (ImGui::MenuItem(_L("Show in Disassembly #4###pf_d4"))) dbg_disasm_show_in_slot(3, pc);
    if (ImGui::MenuItem(_L("Show in Disassembly #5###pf_d5"))) dbg_disasm_show_in_slot(4, pc);
    ImGui::EndPopup();
}


/**
 * @brief Číselná buňka zarovnaná vpravo (neproporcionálně).
 * @param v         Hodnota.
 * @param col_token Token barvy textu.
 */
void pc_cell_u64(uint64_t v, unsigned col_token)
{
    char num[32];
    snprintf(num, sizeof(num), "%llu", (unsigned long long)v);
    ui_tool_cell_static(num, col_token, true, true);
}


/**
 * @brief Jeden řádek tabulky.
 * @param r       Řádek.
 * @param total_t T-stavy všech instrukcí (jmenovatel T %).
 * @param first   true = první vykreslený řádek (značka pro testy).
 */
void pc_render_row(const st_PROFILER_PC_ROW &r, uint64_t total_t, bool first)
{
    const bool selected = g_pc.has_sel && g_pc.sel_pc == r.pc;
    ui_tool_table_row(selected);
    ImGui::PushID((int)r.pc);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    if (ImGui::Selectable("##row", selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                          ImVec2(0.0f, ui_px(UI_TOOL_ROW_H)))) {
        g_pc.has_sel = true;
        g_pc.sel_pc = r.pc;
        dbg_disasm_show_in_slot(0, r.pc);
    }
    ImGui::PopStyleColor();
    if (first) ui_test_mark("pfpc.row0");
    if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        g_pc.has_sel = true;
        g_pc.sel_pc = r.pc;
        g_pc.ctx_pc = r.pc;
        g_pc.ctx_request = true;
    }
    ImGui::SetCursorScreenPos(pos);

    ui_tool_cell_static_hex(r.pc, 4, UI_COL_TEXT);
    if (ImGui::TableSetColumnIndex(PC_COL_SYMBOL)) {
        char sym[160];
        profiler_symbol_text(g_pc.syms, r.pc, sym, sizeof(sym));
        ui_tool_cell_static(sym, UI_COL_TEXT, false, false);
    }
    if (ImGui::TableSetColumnIndex(PC_COL_COUNT)) pc_cell_u64(r.count, UI_COL_TEXT);
    if (ImGui::TableSetColumnIndex(PC_COL_PCT)) {
        char pct[24];
        snprintf(pct, sizeof(pct), "%.2f%%", total_t ? 100.0 * (double)r.tstates / (double)total_t : 0.0);
        ui_tool_cell_static(pct, UI_COL_TEXT, true, true);
    }
    if (ImGui::TableSetColumnIndex(PC_COL_TSTATES)) pc_cell_u64(r.tstates, UI_COL_TEXT);
    if (ImGui::TableSetColumnIndex(PC_COL_AVG)) {
        char avg[24];
        snprintf(avg, sizeof(avg), "%.1f", r.count ? (double)r.tstates / (double)r.count : 0.0);
        ui_tool_cell_static(avg, UI_COL_TEXT_SECONDARY, true, true);
    }
    if (ImGui::TableSetColumnIndex(PC_COL_WAIT)) pc_cell_u64(r.wait, r.wait ? UI_COL_TEXT : UI_COL_TEXT_DISABLED);
    ImGui::PopID();
}


/**
 * @brief Tabulka řádků s řazením a akcemi, nebo prázdný stav.
 *
 * Prázdné stavy: sběr neběží a dat není (tlačítko Start), sběr běží a ještě
 * nic nepřišlo, data jsou, ale v rozsahu žádná adresa není (tlačítko Full
 * Range nastaví 0x0000 až 0xFFFF).
 */
void pc_render_table(void)
{
    if (!g_pc.valid || g_pc.rows.empty()) {
        if (g_pc.valid && g_pc.summary.unique_pcs > 0) {
            char hint[160];
            snprintf(hint, sizeof(hint), _("No executed address lies between 0x%04X and 0x%04X."), g_pc.from, g_pc.to);
            if (ui_empty_state_ex(ICON_LC_FILTER, _("No rows match the filter."), hint, _L("Full Range##pfpc_empty_range"), NULL)) {
                g_pc.from = 0x0000;
                g_pc.to = 0xFFFF;
                g_pc.last_refresh_s = -1.0;
            }
            ui_test_mark("pfpc.empty_action");
        } else if (g_pc.summary.active) {
            ui_empty_state(ICON_LC_GAUGE, _("Collecting - the table fills while the emulation runs."), NULL, NULL);
        } else {
            if (ui_empty_state_ex(ICON_LC_GAUGE, _("No data. Press Start and let the emulation run."), NULL, _L("Start##pfpc_empty_start"),
                                  ICON_LC_PLAY))
                pc_send_op(DBGAPI_PROFILER_PC_OP_START);
            ui_test_mark("pfpc.empty_action");
        }
        return;
    }

    if (!ui_tool_table_begin("##pf_per_pc", PC_COL_COUNT_ALL, ImGuiTableFlags_Hideable | ImGuiTableFlags_Sortable)) return;
    const char *h_addr = _L("Address##pfpc_col_addr");
    const char *h_sym = _L("Symbol##pfpc_col_sym");
    const char *h_count = _L("Count##pfpc_col_count");
    const char *h_pct = _L("T %##pfpc_col_pct");
    const char *h_t = _L("T-states##pfpc_col_t");
    const char *h_avg = _L("Avg T##pfpc_col_avg");
    const char *h_wait = _L("Wait##pfpc_col_wait");
    const ImGuiTableColumnFlags fx = ImGuiTableColumnFlags_WidthFixed;
    ImGui::TableSetupColumn(h_addr, fx, profiler_col_w(h_addr, "0x0000", true) + ui_px(16.0f), PC_COL_ADDR);
    ImGui::TableSetupColumn(h_sym, ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoSort, 1.0f, PC_COL_SYMBOL);
    ImGui::TableSetupColumn(h_count, fx | ImGuiTableColumnFlags_PreferSortDescending, profiler_col_w(h_count, "9999999999", true) + ui_px(16.0f),
                            PC_COL_COUNT);
    ImGui::TableSetupColumn(h_pct, fx | ImGuiTableColumnFlags_PreferSortDescending, profiler_col_w(h_pct, "100.00%", true) + ui_px(16.0f),
                            PC_COL_PCT);
    ImGui::TableSetupColumn(h_t, fx | ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending,
                            profiler_col_w(h_t, "9999999999", true) + ui_px(16.0f), PC_COL_TSTATES);
    ImGui::TableSetupColumn(h_avg, fx | ImGuiTableColumnFlags_NoSort, profiler_col_w(h_avg, "99999.9", true), PC_COL_AVG);
    ImGui::TableSetupColumn(h_wait, fx | ImGuiTableColumnFlags_PreferSortDescending, profiler_col_w(h_wait, "9999999999", true) + ui_px(16.0f),
                            PC_COL_WAIT);

    static const char *const k_tips[PC_COL_COUNT_ALL] = {
        N_("Address of the instruction (logical PC).\nLeft click: open in Disassembly #1.\n"
           "Sorted by address, the table shows the 1000 lowest addresses of the range."),
        N_("Nearest symbol at or below the address, + offset."),
        N_("How many times the instruction was executed.\n"
           "The table shows the 1000 highest values picked by the emulator;\n"
           "the ascending order only reverses these rows."),
        N_("Share of all instruction T-states (without HALT idle\nand interrupt acknowledge).\n"
           "The table shows the 1000 highest values picked by the emulator;\n"
           "the ascending order only reverses these rows."),
        N_("T-states spent in the instruction, including wait states.\nSort here to find hot spots.\n"
           "The table shows the 1000 highest values picked by the emulator;\n"
           "the ascending order only reverses these rows."),
        N_("Average T-states per execution = T-states / Count."),
        N_("Wait states inserted by the hardware (VRAM access, PSG write).\n"
           "The table shows the 1000 highest values picked by the emulator;\n"
           "the ascending order only reverses these rows."),
    };
    const char *tips[PC_COL_COUNT_ALL];
    for (int c = 0; c < PC_COL_COUNT_ALL; c++) tips[c] = _(k_tips[c]);
    ui_tool_table_headers_tips(tips);

    ImGuiTableSortSpecs *specs = ImGui::TableGetSortSpecs();
    if (specs && specs->SpecsDirty) {
        if (specs->SpecsCount > 0) {
            const ImGuiTableColumnSortSpecs &s = specs->Specs[0];
            g_pc.sort_col = (int)s.ColumnUserID;
            g_pc.sort_asc = (s.SortDirection == ImGuiSortDirection_Ascending);
            const en_PROFILER_PC_SORT ss = pc_server_sort_for_col(g_pc.sort_col);
            if (ss != g_pc.server_sort) {
                g_pc.server_sort = ss;
                g_pc.last_refresh_s = -1.0;
            }
        }
        specs->SpecsDirty = false;
        pc_sort_rows();
    }

    const uint64_t total_t = g_pc.summary.tstates;
    ImGuiListClipper clipper;
    clipper.Begin((int)g_pc.rows.size(), ui_px(UI_TOOL_ROW_H));
    bool first = true;
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
            pc_render_row(g_pc.rows[(size_t)i], total_t, first);
            first = false;
        }
    }
    ui_tool_table_end();
}


/** @brief Stavový řádek: kontrolka a stav sběru, vpravo instrukce, rozdělení času, WAIT a počet adres (bublina k času). */
void pc_render_status(void)
{
    const st_PROFILER_PC_SUMMARY &s = g_pc.summary;
    char ins[64], tim[160], wai[64], adr[64], right[400];
    snprintf(ins, sizeof(ins), _("Instructions: %llu"), (unsigned long long)s.instructions);
    const double el = s.elapsed_tstates ? (double)s.elapsed_tstates : 1.0;
    snprintf(tim, sizeof(tim), _("Time: %llu T = instructions %.1f%% + HALT %.1f%% + other %.1f%%"), (unsigned long long)s.elapsed_tstates,
             100.0 * (double)s.tstates / el, 100.0 * (double)s.halt_idle / el, 100.0 * (double)s.other_tstates / el);
    snprintf(wai, sizeof(wai), _("WAIT: %llu T"), (unsigned long long)s.wait);
    snprintf(adr, sizeof(adr), _("Addresses: %u of %u"), (unsigned)g_pc.rows.size(), s.unique_pcs);
    snprintf(right, sizeof(right), "%s   %s   %s   %s", ins, tim, wai, adr);
    ui_statusline_led(s.active ? UI_STATUS_OK : UI_STATUS_IDLE, s.active ? C_("profiler state", "Running") : C_("profiler state", "Stopped"),
                      s.active ? UI_STATUS_OK : UI_STATUS_IDLE, right);
    if (ui_statusline_right_hovered()) {
        /* písmo a zalamování bubliny se vyjmou před EndTooltip() (UiTooltipScope) */
        if (UiTooltipScope tip{}) {
            ImGui::TextUnformatted(_("Emulated CPU time since Start.\n"
                                     "HALT = CPU waiting in HALT for an interrupt.\n"
                                     "Other = mainly interrupt acknowledge."));
        }
    }
}

} /* namespace */


extern "C" void dbg_profiler_pc_render(void)
{
    ImGui::PushID("pfpc");
    const double now = ImGui::GetTime();
    if (!g_pc.test_hold && (g_pc.last_refresh_s < 0.0 || (now - g_pc.last_refresh_s) > 0.25)) {
        g_pc.last_refresh_s = now;
        pc_refresh();
    }
    g_pc.syms.update();
    /* výběr adresy, která z řádků zmizela, se zruší */
    if (g_pc.has_sel) {
        bool found = false;
        for (const st_PROFILER_PC_ROW &r : g_pc.rows) {
            if (r.pc == g_pc.sel_pc) {
                found = true;
                break;
            }
        }
        if (!found) g_pc.has_sel = false;
    }

    pc_render_toolbar();
    if (ImGui::BeginChild("##pfpc_body", ImVec2(0.0f, -ui_statusline_height()))) {
        pc_render_table();
        pc_row_context();
    }
    ImGui::EndChild();
    pc_render_status();

    if (ui_confirm_modal("pfpc_confirm_reset", &g_pc.confirm_reset, _("Reset Per-PC Profile?"),
                         _("Clear the counts, T-states and WAIT states of all addresses?"), _L("Reset##pfpc_confirm_reset_yes"), true) == 1)
        pc_send_op(DBGAPI_PROFILER_PC_OP_RESET);
    pc_render_export_dialog();
    (void)ui_message_modal("pfpc_export_error", &g_pc.export_error_open, _("Export Error"), g_pc.export_error);
    ImGui::PopID();
}


extern "C" int dbg_profiler_pc_test_row_count(void)
{
    return (int)g_pc.rows.size();
}


extern "C" int dbg_profiler_pc_test_row_addr(int index)
{
    if (index < 0 || (size_t)index >= g_pc.rows.size()) return -1;
    return (int)g_pc.rows[(size_t)index].pc;
}


extern "C" void dbg_profiler_pc_test_inject(const st_PROFILER_PC_ROW *rows, int count, const st_PROFILER_PC_SUMMARY *summary)
{
    g_pc.test_hold = true;
    g_pc.rows.clear();
    if (rows && count > 0) g_pc.rows.assign(rows, rows + count);
    if (g_pc.rows.size() > DBGAPI_PROFILER_PC_ROWS_MAX) g_pc.rows.resize(DBGAPI_PROFILER_PC_ROWS_MAX);
    g_pc.summary = summary ? *summary : st_PROFILER_PC_SUMMARY {};
    g_pc.total_rows = g_pc.rows.size();
    g_pc.valid = true;
    pc_sort_rows();
}


extern "C" void dbg_profiler_pc_test_release(void)
{
    g_pc = PcPanelState();
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
