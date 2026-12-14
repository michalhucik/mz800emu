/**
 * @file   dbg_coverage.cpp
 * @brief  Záložka "Coverage" okna CPU Profiler (viz dbg_coverage.h).
 *
 * Shora dolů: nástrojová lišta (úroveň Level, kapacita Capacity jen
 * u úrovně detail, hlavní tlačítko Start / Stop, Mark, rozsah adres From
 * a To s předponou 0x, nápověda; vpravo Export... a Reset s dotazem), pod
 * ní vlevo seznam stavů "State" s počty řádků v rozsahu (Partial branches,
 * Both branches, All conditional, New since mark, All; dřív kombo Show:),
 * vpravo tabulka řádků plné kopie dat (dbg_coverage_data.h) a dole stavový
 * řádek. U úrovně branch je jeden řádek na vykonanou adresu, u úrovně
 * detail jeden řádek na verzi kódu (buňka, adresa, klíč) s čítači.
 *
 * Seznam viditelných řádků a počty stavů se přepočítají jedním průchodem
 * jen při nové kopii dat, změně stavu, rozsahu nebo epochy (Mark).
 *
 * Klik na řádek ho vybere a otevře adresu v Disassembly #1, pravý klik
 * nabídne breakpoint a Disassembly #2 až #5 (adresa se uloží při otevření
 * nabídky: obnova dat může pod otevřenou nabídkou posunout řádky).
 *
 * Export zapíše všechna data pokrytí (JSON nebo CSV podle přípony), ne jen
 * zobrazené řádky: zapisovač jádra (coverage_export_write()) filtr nebere.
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

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "i18n.h"

#include "dbg_coverage.h"
#include "dbg_coverage_data.h"
#include "ui-imgui/debugger/profiler/profiler_common.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"  /* dbg_disasm_show_in_slot */
#include "ui-imgui/debugger/dbgapi_helpers.h"             /* dbg_ui_bp_add */
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

extern "C" {
#include "emulator/debugger/symbols/sym_db.h"
}


namespace {

/** @brief Stavy v seznamu State (index = řádek seznamu; dřív položka komba Show:). */
enum CovShow {
    COV_SHOW_PARTIAL = 0, /**< Podmíněné instrukce jen s jedním výsledkem (taken_only, not_taken_only). */
    COV_SHOW_BOTH,        /**< Podmíněné instrukce s oběma výsledky. */
    COV_SHOW_DECISIONS,   /**< Všechny podmíněné instrukce. */
    COV_SHOW_NEW,         /**< Kód vykonaný poprvé od poslední značky. */
    COV_SHOW_ALL,         /**< Vše. */
    COV_SHOW_COUNT        /**< Počet položek. */
};

/** @brief Sloupce tabulky (index = pořadí v tabulce). */
enum CovCol {
    COV_COL_ADDR = 0,  /**< Adresa. */
    COV_COL_SYMBOL,    /**< Nejbližší symbol + posun. */
    COV_COL_STATE,     /**< Stav větve. */
    COV_COL_EXEC,      /**< Počet vykonání (detail). */
    COV_COL_TAKEN,     /**< Podmínka splněna (detail). */
    COV_COL_NOT_TAKEN, /**< Podmínka nesplněna (detail). */
    COV_COL_CELL,      /**< Prostor a offset buňky (detail). */
    COV_COL_KEY,       /**< Bajty klíče verze kódu (detail). */
    COV_COL_EPOCH,     /**< Epocha prvního vykonání. */
    COV_COL_FLAGS,     /**< Příznaky. */
    COV_COL_COUNT_ALL  /**< Počet sloupců. */
};

/** @brief Kapacity tabulky úrovně detail nabízené v kombu (k nim případně kapacita stávajících dat). */
const uint32_t k_capacities[] = { 16384u, 65536u, 262144u, 1048576u };

/**
 * @brief Stav záložky mezi snímky (jen UI vlákno).
 *
 * @invariant view obsahuje indexy do dbg_cov_data_rows() obnovy view_serial.
 * @invariant counts odpovídají řádkům v rozsahu při posledním přepočtu view.
 */
struct CovPanelState {
    int level = 0;                         /**< Volba úrovně pro Start (0 branch, 1 detail). */
    uint32_t capacity = COVERAGE_DEFAULT_CAPACITY; /**< Kapacita pro Start (detail). */
    en_COVERAGE_KEY key = COVERAGE_KEY_OPCODE; /**< Klíč pro Start (převzatý z dat, GUI ho nemění). */
    bool reset_on_discontinuity = false;   /**< Volba pro Start (převzatá z dat, GUI ji nemění). */
    bool synced = false;                   /**< Volby už jednou převzaly nastavení dat. */
    uint32_t synced_generation = 0;        /**< Generace dat, ze které volby převzaly nastavení. */
    int show = COV_SHOW_PARTIAL;           /**< Vybraný stav v seznamu State (CovShow). */
    unsigned from = 0x0000;                /**< Rozsah adres - od. */
    unsigned to = 0xFFFF;                  /**< Rozsah adres - do (včetně). */

    std::vector<size_t> view;              /**< Indexy řádků, které vyhoví stavu a rozsahu. */
    size_t counts[COV_SHOW_COUNT] = {};    /**< Počty řádků v rozsahu podle stavů seznamu State. */
    uint32_t view_serial = 0;              /**< Obnova dat, ke které patří view. */
    uint32_t view_epoch = 0;               /**< Epocha, ke které patří view (stav New since mark). */
    bool view_dirty = true;                /**< Stav nebo rozsah se změnil, view přepočítat. */

    ProfilerSymCache syms;                 /**< Adresy symbolů pro sloupec Symbol. */

    bool has_sel = false;                  /**< Nějaký řádek je vybraný. */
    uint16_t sel_pc = 0;                   /**< Adresa vybraného řádku. */
    uint16_t ctx_pc = 0;                   /**< Adresa řádku, na kterém se otevřela kontextová nabídka. */
    bool ctx_request = false;              /**< Pravý klik: otevřít nabídku v tomto snímku. */

    bool confirm_reset = false;            /**< Dotaz před smazáním dat je otevřený. */
    bool export_dialog_open = false;       /**< Souborový dialog exportu je otevřený. */
    bool error_open = false;               /**< Modál chyby je otevřený. */
    char error[256] = "";                  /**< Text chyby operace nebo exportu. */
};

CovPanelState g_cv;

/** @brief Text bubliny úplnosti dat ze stavového řádku, naposledy ukázané (render_status(); [test] dbg_coverage_test_status_tip()). */
char s_status_tip[1024] = ""; /* nejdelší překlad (uk) má asi 400 B i s čísly */


/** @brief Ohlásí chybu operace modálem. */
void report_error(const char *msg)
{
    g_strlcpy(g_cv.error, msg && msg[0] ? msg : _("The emulator did not respond"), sizeof(g_cv.error));
    g_cv.error_open = true;
}


/**
 * @brief Přepočítá seznam viditelných řádků a počty stavů, pokud se změnila data, stav, rozsah nebo epocha.
 *
 * Jeden průchod řádky: řádek v rozsahu se započte do všech stavů, kterým
 * vyhoví (stejné podmínky jako coverage_row_match() se stavovou maskou
 * "partial", COVERAGE_STATE_BOTH a "decision", resp. epochou od aktuální
 * značky), a do seznamu, když vyhoví vybranému stavu. Obrácený rozsah se
 * prohodí.
 */
void view_update(void)
{
    const uint32_t serial = dbg_cov_data_full_serial();
    const uint32_t epoch = dbg_cov_data_status()->epoch;
    if (!g_cv.view_dirty && serial == g_cv.view_serial && epoch == g_cv.view_epoch) return;
    g_cv.view_dirty = false;
    g_cv.view_serial = serial;
    g_cv.view_epoch = epoch;
    g_cv.view.clear();
    for (size_t &c : g_cv.counts) c = 0;
    const st_COVERAGE_SNAPSHOT *s = dbg_cov_data_full();
    size_t n = 0;
    const st_COVERAGE_ROW *rows = dbg_cov_data_rows(&n);
    if (!s || !rows) return;
    const uint16_t lo = (uint16_t)(g_cv.from <= g_cv.to ? g_cv.from : g_cv.to);
    const uint16_t hi = (uint16_t)(g_cv.from <= g_cv.to ? g_cv.to : g_cv.from);
    const unsigned partial = coverage_state_bits("partial");
    const unsigned decision = coverage_state_bits("decision");
    for (size_t i = 0; i < n; i++) {
        const st_COVERAGE_ROW *r = &rows[i];
        if (r->pc < lo || r->pc > hi) continue;
        const unsigned bits = coverage_state_bits(coverage_row_state(s, r));
        bool in[COV_SHOW_COUNT];
        in[COV_SHOW_PARTIAL] = (bits & partial) != 0;
        in[COV_SHOW_BOTH] = (bits & COVERAGE_STATE_BOTH) != 0;
        in[COV_SHOW_DECISIONS] = (bits & decision) != 0;
        in[COV_SHOW_NEW] = coverage_row_epoch(s, r) >= epoch;
        in[COV_SHOW_ALL] = true;
        for (int k = 0; k < COV_SHOW_COUNT; k++) {
            if (in[k]) g_cv.counts[k]++;
        }
        if (in[g_cv.show]) g_cv.view.push_back(i);
    }
}


/** @brief Bajty klíče jednotky jako hex text ("DD CB"). */
void key_text(const st_COVERAGE_UNIT *u, char *buf, size_t size)
{
    buf[0] = '\0';
    size_t pos = 0;
    for (unsigned k = 0; k < u->key_len && k < 4; k++) {
        int w = snprintf(buf + pos, size - pos, k ? " %02X" : "%02X", u->key[k]);
        if (w < 0 || (size_t)w >= size - pos) break;
        pos += (size_t)w;
    }
}


/** @brief Příznaky řádku jako krátký text (oddělené mezerou). */
void flags_text(uint16_t flags, char *buf, size_t size)
{
    static const struct { uint16_t bit; const char *name; } k_names[] = {
        { COVERAGE_F_INT_ENTRY, "int" },
        { COVERAGE_F_OPERAND_VARIED, "smc" },
        { COVERAGE_F_CMT_TRAP, "cmt" },
        { COVERAGE_F_HALT, "halt" },
        { COVERAGE_F_FETCH_FALLBACK, "fallback" },
        { COVERAGE_F_SATURATED, "saturated" },
        { COVERAGE_F_CELL_BUS, "bus" },
        { COVERAGE_F_PREFIX_SPLIT, "prefixes" },
        { COVERAGE_F_KEY_TRUNCATED, "long" },
    };
    buf[0] = '\0';
    for (const auto &n : k_names) {
        if (!(flags & n.bit)) continue;
        if (buf[0]) g_strlcat(buf, " ", size);
        g_strlcat(buf, n.name, size);
    }
}


/** @brief Obslouží otevřený dialog exportu; po potvrzení zapíše soubor (všechna data), chybu ukáže modálem. */
void render_export_dialog(void)
{
    if (!g_cv.export_dialog_open) return;
    if (!ui_file_dialog_display("CoverageExportDialog")) return;
    if (ImGuiFileDialog::Instance()->IsOk()) {
        const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
        const bool csv = g_str_has_suffix(path.c_str(), ".csv") || g_str_has_suffix(path.c_str(), ".CSV");
        char err[256];
        if (!dbg_cov_data_export(path.c_str(), csv, NULL, err, sizeof(err))) report_error(err);
    }
    ImGuiFileDialog::Instance()->Close();
    g_cv.export_dialog_open = false;
}


/**
 * @brief Odešle operaci; chybu ukáže modálem.
 * @param op Operace (START s volbami úrovně, kapacity a klíče; STOP, RESET, MARK).
 */
void send_op(en_DBGAPI_COVERAGE_OP op)
{
    st_COVERAGE_CONFIG cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.level = g_cv.level ? COVERAGE_LEVEL_DETAIL : COVERAGE_LEVEL_BRANCH;
    cfg.key = g_cv.key;
    cfg.capacity = g_cv.capacity;
    cfg.reset_on_discontinuity = g_cv.reset_on_discontinuity;
    char err[256];
    if (!dbg_cov_data_op(op, &cfg, false, err, sizeof(err))) report_error(err);
    g_cv.view_dirty = true;
}


/**
 * @brief Text nápovědy záložky (značka v liště).
 * @param buf  Výstup.
 * @param size Velikost výstupu.
 */
void help_text(char *buf, size_t size)
{
    snprintf(buf, size, "%s\n\n- %s\n- %s\n- %s\n- %s\n- %s", _("Code coverage"),
             _("Records which instructions ran and which way the conditional ones went\n"
               "(JR, JP, CALL and RET with a condition, DJNZ, LDIR, CPIR, INIR, OTIR\n"
               "and the decrementing forms)."),
             _("Taken = the condition was met (jump, call, return, repeat)."),
             _("branch: by logical address, memory banks are not told apart."),
             _("detail: also by physical memory cell and code version (banks,\n"
               "self-modifying code), with counters; slows the emulation more."),
             _("Marks in the Disassembly windows show the same data\n"
               "(debugger window: Settings -> Disassembled -> Show code coverage)."));
}


/**
 * @brief Lišta: Level, Capacity (jen detail), Start / Stop, Mark, From, To, nápověda; vpravo Export... a Reset.
 *
 * Volby převezmou nastavení dat za běhu sběru (i spuštěného přes MCP, CLI
 * nebo akci BP) a při každé nové generaci dat. Start po Stop tak se
 * stejnými volbami data nezaloží znovu (coverage_start porovnává úroveň,
 * klíč a kapacitu); změněná úroveň nebo kapacita založí nová. Level
 * a Capacity jsou za běhu sběru zakázané.
 */
void render_toolbar(void)
{
    const st_COVERAGE_STATUS *st = dbg_cov_data_status();
    const bool active = st->active;
    if (st->has_data && (active || !g_cv.synced || st->generation != g_cv.synced_generation)) {
        g_cv.synced = true;
        g_cv.synced_generation = st->generation;
        g_cv.level = (st->level == COVERAGE_LEVEL_DETAIL) ? 1 : 0;
        g_cv.key = st->key;
        g_cv.reset_on_discontinuity = st->reset_on_discontinuity;
        if (st->level == COVERAGE_LEVEL_DETAIL) g_cv.capacity = st->capacity;
    }

    ui_toolbar_begin("cov_toolbar");
    ImGui::BeginDisabled(active);
    ui_toolbar_text(_("Level"));
    ui_toolbar_item();
    static const char *const levels[] = { "branch", "detail" };
    ImGui::SetNextItemWidth(ui_combo_fit_width(levels, 2));
    ui_combo("##cov_level", &g_cv.level, levels, 2);
    ui_tooltip(_("branch: by logical address, memory banks are not told apart."));
    ui_test_mark("cov.level");
    if (g_cv.level == 1) {
        ui_toolbar_text(_("Capacity"));
        ui_toolbar_item();
        std::vector<uint32_t> caps(std::begin(k_capacities), std::end(k_capacities));
        if (std::find(caps.begin(), caps.end(), g_cv.capacity) == caps.end()) {
            caps.push_back(g_cv.capacity); /* kapacita stávajících dat (CLI, INI, MCP) */
            std::sort(caps.begin(), caps.end());
        }
        char texts[8][16];
        const char *items[8];
        int cur = 0;
        const int n = (int)std::min(caps.size(), (size_t)8);
        for (int i = 0; i < n; i++) {
            snprintf(texts[i], sizeof(texts[i]), "%u", caps[(size_t)i]);
            items[i] = texts[i];
            if (caps[(size_t)i] == g_cv.capacity) cur = i;
        }
        ImGui::SetNextItemWidth(ui_combo_fit_width(items, n));
        if (ui_combo("##cov_capacity", &cur, items, n)) g_cv.capacity = caps[(size_t)cur];
        ui_tooltip(_("Number of code versions the detail level can hold (32 bytes each).\n"
                     "When the table is full, new versions are dropped and the data\n"
                     "are reported as incomplete."));
    }
    ImGui::EndDisabled();

    if (profiler_run_button(active, _("Start continues into the existing data if the level and capacity\n"
                                              "are the same, otherwise it starts with empty data.\n"
                                              "Stop keeps the data.")))
        send_op(active ? DBGAPI_COVERAGE_OP_STOP : DBGAPI_COVERAGE_OP_START);
    ui_test_mark("cov.run");
    if (ui_toolbar_button(_L("Mark##cov_mark"), ICON_LC_FLAG, st->has_data,
                          _("Starts a new epoch. \"New since mark\" then lists only code\n"
                            "executed for the first time after this point,\n"
                            "for example what a key press adds.")))
        send_op(DBGAPI_COVERAGE_OP_MARK);
    ui_test_mark("cov.mark");

    ui_toolbar_text(_("From"));
    ui_toolbar_item();
    if (ui_hex_field_prefixed("cov_from", &g_cv.from, 4)) g_cv.view_dirty = true;
    ui_tooltip(_("Lowest address shown (hex)."));
    ui_test_mark("cov.from");
    ui_toolbar_text(_("To"));
    ui_toolbar_item();
    if (ui_hex_field_prefixed("cov_to", &g_cv.to, 4)) g_cv.view_dirty = true;
    ui_tooltip(_("Highest address shown (hex, inclusive)."));
    ui_test_mark("cov.to");
    char help[1536];
    help_text(help, sizeof(help));
    ui_help_marker(help);

    ui_toolbar_right();
    if (ui_toolbar_button(_L("Export...##cov_export"), ICON_LC_DOWNLOAD, st->has_data,
                          _("Export all collected coverage data (JSON, or CSV when the name ends in .csv). The State list and the "
                            "range do not apply: the file holds every row."))) {
        g_cv.export_dialog_open = true;
        profiler_open_export_dialog("CoverageExportDialog", _("Export code coverage (JSON or CSV)"), ".json,.csv,.*", "coverage", "json");
    }
    ui_test_mark("cov.export");
    if (ui_toolbar_button(_L("Reset##cov_reset"), ICON_LC_ROTATE_CCW, st->has_data,
                          _("Clears the data; collecting continues if it is running. Asks first.")))
        g_cv.confirm_reset = true;
    ui_test_mark("cov.reset");
    ui_toolbar_end();
}


/**
 * @brief Kontextová nabídka řádku nad adresou z okamžiku pravého kliku (položky beze změny).
 * @pre Uvnitř okna, každý snímek na stejné úrovni zásobníku ID.
 */
void render_row_context(void)
{
    if (g_cv.ctx_request) {
        ImGui::OpenPopup("##cov_row_ctx");
        g_cv.ctx_request = false;
    }
    if (!ImGui::BeginPopup("##cov_row_ctx")) return;
    const uint16_t pc = g_cv.ctx_pc;
    if (ImGui::MenuItem(_L("Set Breakpoint###cov_bp"))) dbg_ui_bp_add(pc, NULL);
    ImGui::Separator();
    if (ImGui::MenuItem(_L("Show in Disassembly #2###cov_d2"))) dbg_disasm_show_in_slot(1, pc);
    if (ImGui::MenuItem(_L("Show in Disassembly #3###cov_d3"))) dbg_disasm_show_in_slot(2, pc);
    if (ImGui::MenuItem(_L("Show in Disassembly #4###cov_d4"))) dbg_disasm_show_in_slot(3, pc);
    if (ImGui::MenuItem(_L("Show in Disassembly #5###cov_d5"))) dbg_disasm_show_in_slot(4, pc);
    ImGui::EndPopup();
}


/**
 * @brief Číselná buňka zarovnaná vpravo (neproporcionálně).
 * @param v Hodnota.
 */
void cell_u32(uint32_t v)
{
    char num[16];
    snprintf(num, sizeof(num), "%u", (unsigned)v);
    ui_tool_cell_static(num, UI_COL_TEXT, true, true);
}


/**
 * @brief Jeden řádek tabulky.
 * @param s     Plný snímek dat.
 * @param ri    Index řádku v dbg_cov_data_rows().
 * @param r     Řádek.
 * @param first true = první vykreslený řádek (značka pro testy).
 */
void render_row(const st_COVERAGE_SNAPSHOT *s, size_t ri, const st_COVERAGE_ROW *r, bool first)
{
    const st_COVERAGE_UNIT *u = r->unit;
    const bool selected = g_cv.has_sel && g_cv.sel_pc == r->pc;
    ui_tool_table_row(selected);
    ImGui::PushID((int)ri);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    if (ImGui::Selectable("##row", selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                          ImVec2(0.0f, ui_px(UI_TOOL_ROW_H)))) {
        g_cv.has_sel = true;
        g_cv.sel_pc = r->pc;
        dbg_disasm_show_in_slot(0, r->pc);
    }
    ImGui::PopStyleColor();
    if (first) ui_test_mark("cov.row0");
    if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        g_cv.has_sel = true;
        g_cv.sel_pc = r->pc;
        g_cv.ctx_pc = r->pc;
        g_cv.ctx_request = true;
    }
    ImGui::SetCursorScreenPos(pos);

    ui_tool_cell_static_hex(r->pc, 4, UI_COL_TEXT);
    if (ImGui::TableSetColumnIndex(COV_COL_SYMBOL)) {
        char sym[160];
        profiler_symbol_text(g_cv.syms, r->pc, sym, sizeof(sym));
        ui_tool_cell_static(sym, UI_COL_TEXT, false, false);
    }
    if (ImGui::TableSetColumnIndex(COV_COL_STATE)) {
        /* stav textem jádra a barvou značek okna Disassembly; nepodmíněná instrukce tlumeně */
        const char *state = coverage_row_state(s, r);
        const unsigned sbits = coverage_state_bits(state);
        ui_tool_cell_static(state, sbits == COVERAGE_STATE_NONE ? UI_COL_TEXT_DISABLED : dbg_coverage_state_color(sbits), true, false);
    }
    if (u) {
        if (ImGui::TableSetColumnIndex(COV_COL_EXEC)) cell_u32(u->exec);
        if (u->flags & COVERAGE_F_DECISION) {
            if (ImGui::TableSetColumnIndex(COV_COL_TAKEN)) cell_u32(u->taken);
            if (ImGui::TableSetColumnIndex(COV_COL_NOT_TAKEN)) cell_u32(u->not_taken);
        }
        if (ImGui::TableSetColumnIndex(COV_COL_CELL)) {
            char cell[48];
            snprintf(cell, sizeof(cell), "%s 0x%06X", coverage_space_name(COVERAGE_CELL_SPACE(u->cell)), (unsigned)COVERAGE_CELL_OFFSET(u->cell));
            ui_tool_cell_static(cell, UI_COL_TEXT, true, false);
        }
        if (ImGui::TableSetColumnIndex(COV_COL_KEY)) {
            char kb[16];
            key_text(u, kb, sizeof(kb));
            ui_tool_cell_static(kb, UI_COL_TEXT_SECONDARY, true, false);
        }
    }
    if (ImGui::TableSetColumnIndex(COV_COL_EPOCH)) cell_u32(coverage_row_epoch(s, r));
    if (ImGui::TableSetColumnIndex(COV_COL_FLAGS)) {
        char fb[96];
        flags_text(coverage_row_flags(s, r), fb, sizeof(fb));
        ui_tool_cell_static(fb, UI_COL_TEXT_SECONDARY, true, false);
    }
    ImGui::PopID();
}


/**
 * @brief Tabulka řádků (clipper) nebo prázdný stav filtru.
 *
 * Na úrovni branch jsou sloupce Exec, Taken, Not Taken, Cell a Key vypnuté
 * a Symbol zabírá zbylou šířku; na úrovni detail mají všechny sloupce
 * pevnou šířku a tabulka se posouvá i vodorovně.
 *
 * @param s    Plný snímek dat.
 * @param rows Řádky snímku.
 * @param n    Počet řádků.
 */
void render_table(const st_COVERAGE_SNAPSHOT *s, const st_COVERAGE_ROW *rows, size_t n)
{
    if (g_cv.view.empty()) {
        if (ui_empty_state_ex(ICON_LC_FILTER, _("No rows match the filter."), _("The selected state and the address range hide all rows."),
                              _L("Show All##cov_empty_all"), NULL)) {
            g_cv.show = COV_SHOW_ALL;
            g_cv.from = 0x0000;
            g_cv.to = 0xFFFF;
            g_cv.view_dirty = true;
        }
        ui_test_mark("cov.empty_action");
        return;
    }
    const bool detail = (s->status.level == COVERAGE_LEVEL_DETAIL);
    /* úroveň detail má o pět sloupců víc: pevné šířky a vodorovný posuv tabulky místo zúžení sloupce Symbol na nic */
    if (!ui_tool_table_begin("##pf_coverage", COV_COL_COUNT_ALL, ImGuiTableFlags_Hideable | (detail ? ImGuiTableFlags_ScrollX : 0))) return;
    const char *h[COV_COL_COUNT_ALL] = {
        _L("Address##cov_col_addr"), _L("Symbol##cov_col_sym"),    _L("State##cov_col_state"), _L("Exec##cov_col_exec"),
        _L("Taken##cov_col_taken"),  _L("Not Taken##cov_col_nt"),   _L("Cell##cov_col_cell"),   _L("Key##cov_col_key"),
        _L("Epoch##cov_col_epoch"),  _L("Flags##cov_col_flags"),
    };
    const ImGuiTableColumnFlags fx = ImGuiTableColumnFlags_WidthFixed;
    const ImGuiTableColumnFlags fd = fx | (detail ? 0 : ImGuiTableColumnFlags_Disabled);
    ImGui::TableSetupColumn(h[0], fx, profiler_col_w(h[0], "0x0000", true));
    if (detail) ImGui::TableSetupColumn(h[1], fx, profiler_col_w(h[1], "monitor_print_string+999", false));
    else ImGui::TableSetupColumn(h[1], ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn(h[2], fx, profiler_col_w(h[2], "not_taken_only", true));
    ImGui::TableSetupColumn(h[3], fd, profiler_col_w(h[3], "9999999999", true));
    ImGui::TableSetupColumn(h[4], fd, profiler_col_w(h[4], "9999999999", true));
    ImGui::TableSetupColumn(h[5], fd, profiler_col_w(h[5], "9999999999", true));
    ImGui::TableSetupColumn(h[6], fd, profiler_col_w(h[6], "memext 0x07FFFF", true));
    ImGui::TableSetupColumn(h[7], fd, profiler_col_w(h[7], "DD CB 00 46", true));
    ImGui::TableSetupColumn(h[8], fx, profiler_col_w(h[8], "65535", true));
    ImGui::TableSetupColumn(h[9], fx, profiler_col_w(h[9], "int smc fallback", true));

    static const char *const k_tips[COV_COL_COUNT_ALL] = {
        N_("Address of the instruction (logical PC).\nLeft click: open in Disassembly #1."),
        N_("Nearest symbol at or below the address, + offset."),
        N_("none = not a conditional instruction; both, taken_only, not_taken_only\n"
           "= which results of the condition were seen; unobserved = none yet."),
        N_("How many times this code version was executed."),
        N_("How many times the condition was met (jump, call, return, repeat)."),
        N_("How many times the condition was not met."),
        N_("Physical memory cell of the first byte: ram, rom, vram, pcg, memext\n"
           "and the offset; bus = no physical cell (graphic VRAM, mapped ports)."),
        N_("Bytes that tell code versions apart (prefixes and opcode)."),
        N_("Epoch of the first execution (Mark starts a new epoch)."),
        N_("int = first instruction of an interrupt handler, smc = the operand changed,\n"
           "cmt = the CMT hack stepped in, halt = HALT, fallback = a byte was read\n"
           "from memory instead of the CPU fetch, saturated = a counter overflowed,\n"
           "bus = no physical cell, prefixes = part of a split prefix chain (65+),\n"
           "long = key longer than 4 bytes (shortened)."),
    };
    const char *tips[COV_COL_COUNT_ALL];
    for (int c = 0; c < COV_COL_COUNT_ALL; c++) tips[c] = _(k_tips[c]);
    ui_tool_table_headers_tips(tips);

    ImGuiListClipper clipper;
    clipper.Begin((int)g_cv.view.size(), ui_px(UI_TOOL_ROW_H));
    bool first = true;
    while (clipper.Step()) {
        for (int vi = clipper.DisplayStart; vi < clipper.DisplayEnd; vi++) {
            const size_t ri = g_cv.view[(size_t)vi];
            if (ri >= n) continue;
            render_row(s, ri, &rows[ri], first);
            first = false;
        }
    }
    ui_tool_table_end();
}


/**
 * @brief Šířka seznamu State v logických px podle nejdelšího jména a počtu.
 * @param names Jména stavů (přeložená).
 * @return Šířka v logických px.
 */
float state_list_width(const char *const *names)
{
    float w = 0.0f;
    for (int i = 0; i < COV_SHOW_COUNT; i++) w = ImMax(w, ImGui::CalcTextSize(names[i], NULL, false).x);
    float cw;
    {
        ImFont *mono = ui_font_mono();
        if (mono) ImGui::PushFont(mono, UI_FONT_SMALL);
        cw = ImGui::CalcTextSize("9999999", NULL, false).x;
        if (mono) ImGui::PopFont();
    }
    return ceilf((w + cw) / ui_px(1.0f)) + 3.0f * UI_GROUP_PAD_X;
}


/**
 * @brief Tělo záložky: bez řádků prázdný stav, jinak seznam State vlevo a tabulka vpravo.
 *
 * Bez řádků (žádná data nebo snímek s nula řádky): při běžícím sběru
 * "Collecting", jinak tlačítko Start.
 */
void render_body(void)
{
    const st_COVERAGE_SNAPSHOT *s = dbg_cov_data_full();
    size_t n_rows = 0;
    const st_COVERAGE_ROW *rows = dbg_cov_data_rows(&n_rows);
    const st_COVERAGE_STATUS *st = dbg_cov_data_status();
    /* jádro hlásí has_data hned po Start (i po Reset za běhu) a coverage_rows_build() vrací pole i pro nula řádků:
     * o prázdném stavu proto rozhoduje počet řádků, ne ukazatel (jinak "No rows match the filter." bez filtru) */
    if (!s || !rows || n_rows == 0 || !st->has_data) {
        if (st->active) {
            ui_empty_state(ICON_LC_LIST_CHECKS, _("Collecting - the table fills while the emulation runs."), NULL, NULL);
        } else {
            if (ui_empty_state_ex(ICON_LC_LIST_CHECKS, _("No data. Press Start and let the emulation run."), NULL, _L("Start##cov_empty_start"),
                                  ICON_LC_PLAY))
                send_op(DBGAPI_COVERAGE_OP_START);
            ui_test_mark("cov.empty_action");
        }
        return;
    }
    const char *names[COV_SHOW_COUNT] = {
        _("Partial branches"), _("Both branches"), _("All conditional"), _("New since mark"), _("All"),
    };
    const int picked = ui_group_list("cov_state", _("State"), names, g_cv.counts, COV_SHOW_COUNT, g_cv.show, state_list_width(names));
    if (picked >= 0 && picked != g_cv.show) {
        g_cv.show = picked;
        g_cv.view_dirty = true;
        view_update();
    }
    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::BeginChild("##cov_table_area", ImVec2(0.0f, 0.0f))) {
        render_table(s, rows, n_rows);
        render_row_context();
    }
    ImGui::EndChild();
}


/** @brief Stavový řádek: vlevo kontrolka, stav a úplnost dat (bublina se šesti čítači), vpravo úroveň, instrukce, větve, epocha, řádky. */
void render_status(void)
{
    const st_COVERAGE_STATUS *s = dbg_cov_data_status();
    char left[128], right[400] = "";
    en_UI_STATUS tone = s->active ? UI_STATUS_OK : UI_STATUS_IDLE;
    snprintf(left, sizeof(left), "%s", s->active ? C_("profiler state", "Running") : C_("profiler state", "Stopped"));
    if (s->has_data) {
        const size_t used = strlen(left);
        snprintf(left + used, sizeof(left) - used, "   %s", s->complete ? _("Complete") : _("Incomplete"));
        if (!s->complete) tone = UI_STATUS_WARN;
        char ins[64], br[160], ep[48], rw[48];
        snprintf(ins, sizeof(ins), _("Instructions: %llu"), (unsigned long long)s->instructions);
        snprintf(br, sizeof(br), _("Branches: %u, both %u, taken only %u, not taken only %u"), s->decisions, s->branches_both,
                 s->branches_taken_only, s->branches_not_taken_only);
        snprintf(ep, sizeof(ep), _("Epoch: %u"), s->epoch);
        snprintf(rw, sizeof(rw), _("Rows: %u"), (unsigned)g_cv.view.size());
        snprintf(right, sizeof(right), "%s   %s   %s   %s   %s", s->level == COVERAGE_LEVEL_DETAIL ? "detail" : "branch", ins, br, ep, rw);
    }
    ui_statusline_led(s->active ? UI_STATUS_OK : UI_STATUS_IDLE, left, tone, right);
    if (!s->has_data) return;
    /* bublina úplnosti nad levým textem */
    const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
    if (!ImGui::IsWindowHovered() || !ImGui::IsMouseHoveringRect(mn, mx)) return;
    /* písmo bubliny se vyjme před EndTooltip() (UiTooltipScope) */
    if (UiTooltipScope tip{}) {
        /* "z M" jen s tabulkou jednotek (detail); branch kapacitu nemá
         * (coverage.h: capacity 0) a dřív psal "Units: 14 of 0" (S8 Z3) */
        if (s->capacity > 0)
            snprintf(s_status_tip, sizeof(s_status_tip),
                     _("Units: %u of %u\nDropped steps (table full): %llu\n"
                       "Bytes read from memory instead of the CPU fetch: %llu\n"
                       "Counter overflow: %s\n"
                       "Discontinuities (reset, snapshot load, replay seek): %u\n"
                       "Host edits of PC or F: %u"),
                     s->units, s->capacity, (unsigned long long)s->dropped, (unsigned long long)s->fetch_fallback,
                     s->saturated ? _("yes") : _("no"), s->discontinuities, s->host_state_edits);
        else
            snprintf(s_status_tip, sizeof(s_status_tip),
                     _("Units: %u\nDropped steps (table full): %llu\n"
                       "Bytes read from memory instead of the CPU fetch: %llu\n"
                       "Counter overflow: %s\n"
                       "Discontinuities (reset, snapshot load, replay seek): %u\n"
                       "Host edits of PC or F: %u"),
                     s->units, (unsigned long long)s->dropped, (unsigned long long)s->fetch_fallback,
                     s->saturated ? _("yes") : _("no"), s->discontinuities, s->host_state_edits);
        ImGui::TextUnformatted(s_status_tip);
    }
}

} /* namespace */


extern "C" uint32_t dbg_coverage_state_color ( unsigned state )
{
    switch ( state ) {
        case COVERAGE_STATE_NONE:
        case COVERAGE_STATE_BOTH:           return IM_COL32 ( 70, 200, 90, 255 );
        case COVERAGE_STATE_TAKEN_ONLY:     return IM_COL32 ( 235, 205, 40, 255 );
        case COVERAGE_STATE_NOT_TAKEN_ONLY: return IM_COL32 ( 245, 130, 40, 255 );
        case COVERAGE_STATE_UNOBSERVED:     return IM_COL32 ( 150, 150, 150, 255 );
        default:                            return IM_COL32 ( 0, 0, 0, 0 );
    };
}


extern "C" const char *dbg_coverage_state_label ( unsigned state )
{
    switch ( state ) {
        case COVERAGE_STATE_NONE:           return _( "Executed" );
        case COVERAGE_STATE_BOTH:           return _( "Both branches" );
        case COVERAGE_STATE_TAKEN_ONLY:     return _( "Taken only (condition always met)" );
        case COVERAGE_STATE_NOT_TAKEN_ONLY: return _( "Not taken only (condition never met)" );
        case COVERAGE_STATE_UNOBSERVED:     return _( "Condition not observed" );
        default:                            return _( "Not executed" );
    };
}


extern "C" void dbg_coverage_render_tooltip ( uint16_t pc )
{
    dbg_cov_data_poll ( true );
    unsigned state = dbg_cov_data_pc_state ( pc );
    ImGui::TextColored ( ImVec4 ( 0.6f, 0.9f, 0.7f, 1.0f ), "%s:", _( "Coverage" ) );
    ImGui::SameLine ( );
    if ( state ) ImGui::TextColored ( ImGui::ColorConvertU32ToFloat4 ( dbg_coverage_state_color ( state ) ), "%s",
                                      dbg_coverage_state_label ( state ) );
    else ImGui::TextDisabled ( "%s", dbg_coverage_state_label ( state ) );

    const st_COVERAGE_SNAPSHOT *s = dbg_cov_data_full ( );
    if ( !s || !state ) return;
    if ( ( s->int_entry[ pc >> 3 ] >> ( pc & 7u ) ) & 1u ) {
        ImGui::TextUnformatted ( _( "  First instruction of an interrupt handler" ) );
    };
    if ( s->status.level != COVERAGE_LEVEL_DETAIL ) {
        ImGui::Text ( _( "  First executed in epoch %u" ), (unsigned) s->first_epoch[ pc ] );
        return;
    };

    size_t first = 0;
    size_t n = dbg_cov_data_rows_for_pc ( pc, &first );
    size_t n_rows = 0;
    const st_COVERAGE_ROW *rows = dbg_cov_data_rows ( &n_rows );
    if ( n > 1 ) ImGui::Text ( _( "  Code versions at this address: %u" ), (unsigned) n );
    const size_t k_max = 8;
    for ( size_t k = 0; k < n && k < k_max; k++ ) {
        const st_COVERAGE_UNIT *u = rows[ first + k ].unit;
        if ( !u ) continue;
        char kb[ 16 ];
        key_text ( u, kb, sizeof ( kb ) );
        if ( u->flags & COVERAGE_F_DECISION ) {
            ImGui::Text ( _( "  %s %06Xh [%s]: executed %u, taken %u, not taken %u" ),
                          coverage_space_name ( COVERAGE_CELL_SPACE ( u->cell ) ),
                          (unsigned) COVERAGE_CELL_OFFSET ( u->cell ), kb, u->exec, u->taken, u->not_taken );
        }
        else {
            ImGui::Text ( _( "  %s %06Xh [%s]: executed %u" ),
                          coverage_space_name ( COVERAGE_CELL_SPACE ( u->cell ) ),
                          (unsigned) COVERAGE_CELL_OFFSET ( u->cell ), kb, u->exec );
        };
        char fb[ 96 ];
        flags_text ( (uint16_t) ( u->flags & ~COVERAGE_F_DECISION ), fb, sizeof ( fb ) );
        if ( fb[ 0 ] ) {
            ImGui::SameLine ( );
            ImGui::TextDisabled ( "(%s)", fb );
        };
    };
    if ( n > k_max ) ImGui::TextDisabled ( _( "  ... and %u more (see CPU Profiler -> Coverage)" ),
                                           (unsigned) ( n - k_max ) );
}


extern "C" void dbg_coverage_render ( void )
{
    ImGui::PushID ( "cov" );
    dbg_cov_data_poll ( true );
    g_cv.syms.update ( );
    view_update ( );
    /* výběr adresy, která ze seznamu zmizela, se zruší */
    if ( g_cv.has_sel ) {
        size_t n = 0;
        const st_COVERAGE_ROW *rows = dbg_cov_data_rows ( &n );
        bool found = false;
        for ( size_t vi : g_cv.view ) {
            if ( rows && vi < n && rows[ vi ].pc == g_cv.sel_pc ) {
                found = true;
                break;
            };
        };
        if ( !found ) g_cv.has_sel = false;
    };

    render_toolbar ( );
    if ( ImGui::BeginChild ( "##cov_body", ImVec2 ( 0.0f, -ui_statusline_height ( ) ) ) ) render_body ( );
    ImGui::EndChild ( );
    render_status ( );

    if ( ui_confirm_modal ( "cov_confirm_reset", &g_cv.confirm_reset, _( "Reset Coverage?" ),
                            _( "Clear all collected coverage data? Collecting continues if it is running." ),
                            _L ( "Reset##cov_confirm_reset_yes" ), true ) == 1 )
        send_op ( DBGAPI_COVERAGE_OP_RESET );
    render_export_dialog ( );
    (void) ui_message_modal ( "cov_error", &g_cv.error_open, _( "Coverage Error" ), g_cv.error );
    ImGui::PopID ( );
}


extern "C" int dbg_coverage_test_show ( void )
{
    return g_cv.show;
}


extern "C" size_t dbg_coverage_test_view_count ( void )
{
    return g_cv.view.size ( );
}


extern "C" size_t dbg_coverage_test_state_count ( int state )
{
    return ( state >= 0 && state < COV_SHOW_COUNT ) ? g_cv.counts[ state ] : 0;
}


extern "C" void dbg_coverage_test_release ( void )
{
    g_cv = CovPanelState ( );
}


extern "C" const char *dbg_coverage_test_status_tip ( void )
{
    return s_status_tip;
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
