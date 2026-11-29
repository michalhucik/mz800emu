/*
 * ramlog_window.cpp - okno RAM Write Log (záznam zápisů do paměti).
 *
 * Shora dolů:
 *   - pruh stavu záznamu (Recording / Stopped / Not started, rozsah, počty
 *     a paměť),
 *   - řada nastavení s popisky nad poli (From, To, Mode, Records) a tlačítka
 *     Start / Stop (jedno podle stavu) a Clear - stejné operace jako MCP
 *     ramlog_start/stop/clear,
 *   - záložky "Newest writes" (tabulka nejnovějších zápisů) a "Who wrote"
 *     (dotaz na CPU adresu nebo bajt z Memory Browseru: poslední zapisovatel
 *     z mapy a historie zápisů buňky),
 *   - stavový řádek (chyba poslední operace nebo omezení výpisu).
 *
 * Vše jde přes dbg_ui_ramlog (DBGAPI_CMD_RAMLOG v emu vlákně); okno drží
 * jen kopie výsledků. Stav a tabulka se obnovují nejvýš dvakrát za sekundu
 * (s_next_refresh), dotaz "kdo zapsal" jen na vyžádání.
 *
 * Stabilní ID okna: "RAM Write Log###ramlog_window".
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
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "i18n.h"

#include "ramlog_window.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/debugger/trace/ramlog.h"


/** Počet řádků tabulky nejnovějších zápisů. */
#define RLW_RECENT_ROWS 200
/** Nejvýš záznamů historie na buňku v dotazu "kdo zapsal". */
#define RLW_HISTORY_ROWS 100
/** Nejvýš řádků historie buňky viditelných bez rolování. */
#define RLW_HISTORY_VISIBLE 8
/** Interval obnovy stavu a tabulky (s). */
#define RLW_REFRESH_S 0.5
/** Nejvýš buněk jednoho dotazu (velikost st_DBGAPI_RAMLOG_PARAM::out_cells). */
#define RLW_CELLS 4
static_assert(sizeof(((st_DBGAPI_RAMLOG_PARAM *) 0)->out_cells) == RLW_CELLS * sizeof(st_DBGAPI_RAMLOG_CELL),
              "RLW_CELLS must match st_DBGAPI_RAMLOG_PARAM::out_cells");
/** Výchozí šířka okna v logických px. */
#define RLW_WIN_W 900.0f
/** Výchozí výška okna v logických px. */
#define RLW_WIN_H 520.0f
/** Nejmenší šířka okna v logických px. */
#define RLW_WIN_MIN_W 640.0f
/** Nejmenší výška okna v logických px. */
#define RLW_WIN_MIN_H 320.0f
/** Index záložky "Who wrote" v liště ramlog_tabs. */
#define RLW_TAB_WHO 1


/** @brief Druh vyžádaného dotazu "kdo zapsal". */
typedef enum {
    RLW_Q_NONE = 0,  /**< Žádný. */
    RLW_Q_CPU,       /**< CPU adresa (s_q_cpu). */
    RLW_Q_REGION     /**< Bajt regionu Memory Browseru (s_q_kind / s_q_sub / s_q_off). */
} rlw_query_t;


/* Stav záznamu z poslední obnovy (platí jen při s_have_status). */
static st_RAMLOG_STATUS s_status;
static bool s_have_status = false;
/* Text chyby poslední operace uživatele (Start, Stop, Clear, dotaz); prázdný = žádná.
 * Maže ho další úspěšná operace uživatele. */
static char s_error[200] = "";
/* Text chyby poslední pravidelné obnovy; prázdný = žádná. Maže ho úspěšná obnova. */
static char s_refresh_error[200] = "";

/* Formulář startu. Prázdné meze = celá paměť. */
static char s_from_txt[8] = "";
static char s_to_txt[8] = "";
static int s_mode = RAMLOG_MODE_RING;
static int s_capacity = (int) RAMLOG_DEFAULT_CAPACITY;

/* Dotaz "kdo zapsal": pending = provést při příštím vykreslení. */
static rlw_query_t s_q_kind_sel = RLW_Q_NONE;
static bool s_q_pending = false;
static uint16_t s_q_cpu = 0;
static int s_q_kind = 0;
static int s_q_sub = 0;
static uint32_t s_q_off = 0;
static char s_q_addr_txt[8] = "";
static bool s_q_all = false;
/* Výsledek dotazu: buňky + historie (RLW_HISTORY_ROWS na buňku). Platí pro segment záznamu s_q_segment. */
static bool s_q_have = false;
static bool s_q_mmio = false;
static unsigned s_q_n_cells = 0;
static unsigned s_q_segment = 0;
static st_DBGAPI_RAMLOG_CELL s_q_cells[RLW_CELLS];
static std::vector<st_RAMLOG_REC> s_q_recs;
static std::vector<uint64_t> s_q_seqs;

/* Tabulka nejnovějších zápisů. */
static std::vector<st_RAMLOG_REC> s_recent;
static std::vector<uint64_t> s_recent_seqs;
static bool s_recent_all = false;
static bool s_auto_refresh = true;
static double s_next_refresh = 0.0;

static bool s_focus_pending = false;

/* Potvrzovací modály. */
static bool s_confirm_start = false;
static bool s_confirm_clear = false;


/** @brief Zobrazovaný název prostoru (překládaný). */
static const char *rlw_space_label(unsigned space) {
    switch (space) {
        case RAMLOG_SPACE_RAM:    return _("RAM");
        case RAMLOG_SPACE_VRAM:   return _("VRAM");
        case RAMLOG_SPACE_PCG:    return _("PCG");
        case RAMLOG_SPACE_MEMEXT: return _("MemExt");
        case RAMLOG_SPACE_ROM:    return _("ROM");
        default:                  return "?";
    }
}


/** @brief Zobrazovaný název zdroje zápisu (překládaný). */
static const char *rlw_src_label(unsigned src) {
    switch (src) {
        case RAMLOG_SRC_INSN:     return _("Instruction");
        case RAMLOG_SRC_INT_ACK:  return _("Interrupt (return address)");
        case RAMLOG_SRC_NMI_ACK:  return _("NMI (return address)");
        case RAMLOG_SRC_DEBUGGER: return _("Debugger");
        case RAMLOG_SRC_POKE:     return _("Breakpoint poke");
        case RAMLOG_SRC_FREEZE:   return _("Freeze");
        case RAMLOG_SRC_CMT_HACK: return _("Tape (CMT hack)");
        case RAMLOG_SRC_LOAD:     return _("Load");
        default:                  return "?";
    }
}


/**
 * @brief Text buňky "prostor offset (plán)"; offset hexadecimálně s předponou 0x.
 *
 * @param buf Výstup.
 * @param n Velikost výstupu.
 * @param space en_RAMLOG_SPACE.
 * @param offset Offset v prostoru.
 * @param has_plane Buňka je plán grafické VRAM MZ-800.
 * @param plane Plán 0-3.
 */
static void rlw_cell_text(char *buf, size_t n, unsigned space, uint32_t offset,
                          bool has_plane, unsigned plane) {
    if (has_plane) {
        std::snprintf(buf, n, "%s 0x%05X (%s %u)", rlw_space_label(space), (unsigned) offset,
                      _("plane"), plane + 1);
    } else {
        std::snprintf(buf, n, "%s 0x%05X", rlw_space_label(space), (unsigned) offset);
    }
}


/**
 * @brief Načte hex adresu z textu (prázdný text = žádná).
 *
 * @param txt Text (hex, volitelně s předponou 0x nebo příponou h).
 * @param out Výstup 0 až 0xFFFF.
 * @return 1 = adresa, 0 = prázdné, -1 = neplatné.
 */
static int rlw_parse_addr(const char *txt, uint16_t *out) {
    while (*txt == ' ') txt++;
    if (!*txt) return 0;
    char *end = NULL;
    unsigned long v = strtoul(txt, &end, 16);
    if (end == txt) return -1;
    if (end && (*end == 'h' || *end == 'H')) end++;
    while (end && *end == ' ') end++;
    if (!end || *end || v > 0xFFFF) return -1;
    *out = (uint16_t) v;
    return 1;
}


/**
 * @brief Zapíše text chyby operace (prázdný out_error = vypršení času).
 * @param[out] buf Cíl (s_error nebo s_refresh_error).
 * @param n Velikost cíle.
 * @param p Parametr neúspěšné operace.
 */
static void rlw_set_error(char *buf, size_t n, const st_DBGAPI_RAMLOG_PARAM *p) {
    if (p->out_error[0]) {
        /* Text z jádra je anglický (jádro je bez lokalizace). */
        std::snprintf(buf, n, "%s %s", _("Command failed:"), p->out_error);
    } else {
        std::snprintf(buf, n, "%s", _("The emulator did not respond in time."));
    }
}


/**
 * @brief Převezme stav záznamu z odpovědi a zahodí výsledek dotazu, který patřil jinému segmentu záznamu.
 *
 * Segment se mění startem, vyprázdněním, resetem stroje a načtením
 * snapshotu; historie buňky z dřívějšího segmentu už v logu není.
 *
 * @param st Stav z odpovědi příkazu.
 */
static void rlw_take_status(const st_RAMLOG_STATUS *st) {
    s_status = *st;
    s_have_status = true;
    if (s_q_have && s_q_segment != s_status.segment) s_q_have = false;
}


/**
 * @brief Obnoví stav a tabulku nejnovějších zápisů (operace RECENT).
 *
 * Neúspěch zapíše do s_refresh_error; úspěch tuto chybu smaže (chybu
 * operace uživatele v s_error nechává).
 */
static void rlw_refresh(void) {
    st_DBGAPI_RAMLOG_PARAM p;
    memset(&p, 0, sizeof(p));
    p.op = DBGAPI_RAMLOG_OP_RECENT;
    p.limit = RLW_RECENT_ROWS;
    p.include_unchanged = s_recent_all;
    std::vector<st_RAMLOG_REC> recs(RLW_RECENT_ROWS);
    std::vector<uint64_t> seqs(RLW_RECENT_ROWS);
    p.out_recs = recs.data();
    p.out_seqs = seqs.data();
    if (!dbg_ui_ramlog(&p)) {
        rlw_set_error(s_refresh_error, sizeof(s_refresh_error), &p);
        return;
    }
    s_refresh_error[0] = '\0';
    rlw_take_status(&p.out_status);
    recs.resize(p.out_n_recs);
    seqs.resize(p.out_n_recs);
    s_recent.swap(recs);
    s_recent_seqs.swap(seqs);
}


/** @brief Provede vyžádaný dotaz "kdo zapsal". */
static void rlw_run_query(void) {
    st_DBGAPI_RAMLOG_PARAM p;
    memset(&p, 0, sizeof(p));
    p.op = DBGAPI_RAMLOG_OP_WHO_WROTE;
    p.limit = RLW_HISTORY_ROWS;
    p.include_unchanged = s_q_all;
    if (s_q_kind_sel == RLW_Q_CPU) {
        p.by_cpu = true;
        p.cpu_from = s_q_cpu;
    } else {
        p.by_region = true;
        p.region_kind = s_q_kind;
        p.region_sub = s_q_sub;
        p.region_off = s_q_off;
    }
    std::vector<st_RAMLOG_REC> recs((size_t) RLW_CELLS * RLW_HISTORY_ROWS);
    std::vector<uint64_t> seqs(recs.size());
    p.out_recs = recs.data();
    p.out_seqs = seqs.data();
    s_q_have = false;
    if (!dbg_ui_ramlog(&p)) {
        rlw_set_error(s_error, sizeof(s_error), &p);
        return;
    }
    s_error[0] = '\0';
    rlw_take_status(&p.out_status);
    s_q_mmio = p.out_mmio;
    s_q_n_cells = (p.out_n_cells < RLW_CELLS) ? p.out_n_cells : RLW_CELLS;
    memcpy(s_q_cells, p.out_cells, sizeof(s_q_cells));
    s_q_recs.swap(recs);
    s_q_seqs.swap(seqs);
    s_q_segment = s_status.segment;
    s_q_have = true;
}


/** @brief Provede operaci bez výstupních polí (START / STOP / CLEAR). */
static void rlw_simple_op(en_DBGAPI_RAMLOG_OP op, const st_RAMLOG_CONFIG *cfg) {
    st_DBGAPI_RAMLOG_PARAM p;
    memset(&p, 0, sizeof(p));
    p.op = op;
    if (cfg) p.cfg = *cfg;
    if (!dbg_ui_ramlog(&p)) {
        rlw_set_error(s_error, sizeof(s_error), &p);
        return;
    }
    s_error[0] = '\0';
    s_status = p.out_status;
    s_have_status = true;
    s_q_have = false;
    s_next_refresh = 0.0;
}


/** @brief Spustí záznam podle formuláře; neplatný formulář = chyba v s_error. */
static void rlw_start(void) {
    st_RAMLOG_CONFIG cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = (en_RAMLOG_MODE) s_mode;
    int cap = s_capacity;
    if (cap < (int) RAMLOG_MIN_CAPACITY) cap = (int) RAMLOG_MIN_CAPACITY;
    if (cap > (int) RAMLOG_MAX_CAPACITY) cap = (int) RAMLOG_MAX_CAPACITY;
    s_capacity = cap;
    cfg.capacity = (uint32_t) cap;
    uint16_t a = 0, b = 0;
    int ra = rlw_parse_addr(s_from_txt, &a);
    int rb = rlw_parse_addr(s_to_txt, &b);
    if (ra < 0 || rb < 0 || (ra == 0 && rb == 1)) {
        std::snprintf(s_error, sizeof(s_error), "%s",
                      _("Enter the range as hex CPU addresses (From, optionally To), or leave both empty for all memory."));
        return;
    }
    if (ra == 1) {
        if (rb == 0) b = a;
        cfg.n_ranges = 1;
        cfg.ranges[0].phys = false;
        cfg.ranges[0].from = (a < b) ? a : b;
        cfg.ranges[0].to = (a < b) ? b : a;
    }
    rlw_simple_op(DBGAPI_RAMLOG_OP_START, &cfg);
}


/** @brief Počet záznamů, které log právě drží (0 bez stavu nebo bez logu). */
static uint64_t rlw_records_held(void) {
    if (!s_have_status || !s_status.allocated) return 0;
    return s_status.next_seq - s_status.first_seq;
}


/** @brief Tlačítko Start: nad logem se záznamy se nejdřív zeptá (nový záznam je zahodí). */
static void rlw_request_start(void) {
    if (rlw_records_held() > 0) s_confirm_start = true;
    else rlw_start();
}


/** @brief Tlačítko Clear: nad logem se záznamy se nejdřív zeptá. */
static void rlw_request_clear(void) {
    if (rlw_records_held() > 0) s_confirm_clear = true;
    else rlw_simple_op(DBGAPI_RAMLOG_OP_CLEAR, NULL);
}


/**
 * @brief Filtr znaků pole adresy: hex číslice a znaky zápisů, které rozebírá rlw_parse_addr() (0x, přípona h).
 * @param data Data zpětného volání ImGui.
 * @return 0 = znak přijmout, 1 = zahodit.
 */
static int rlw_addr_char_filter(ImGuiInputTextCallbackData *data) {
    const ImWchar c = data->EventChar;
    const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    return (hex || c == 'x' || c == 'X' || c == 'h' || c == 'H') ? 0 : 1;
}


/**
 * @brief Textové pole hex adresy s předponou "0x" uvnitř pole (vedlejší barvou); smí zůstat prázdné.
 *
 * Text se kreslí neproporcionálním písmem. Pole přijímá hex číslice
 * a znaky x a h (zápisy 1200, 0x1200, 1200h).
 *
 * @param id Řetězec pro ID pole.
 * @param buf Buffer textu.
 * @param size Velikost bufferu.
 * @param enter_returns true = funkce vrací true při potvrzení klávesou Enter.
 * @return true = Enter v poli (jen s enter_returns).
 * @post Poslední položkou ImGui je celé pole včetně předpony.
 */
static bool rlw_addr_field(const char *id, char *buf, size_t size, bool enter_returns) {
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    ImGuiContext &g = *GImGui;
    g.NextItemData.ClearFlags();
    ui_layout_push();
    const float h = ui_px(UI_CONTROL_H);
    const float pad_x = ui_px(UI_CONTROL_PAD_X);
    const float rounding = ui_px(UI_RADIUS_CONTROL);
    float prefix_w, input_w;
    {
        UiMonoFontScope mono;
        prefix_w = ceilf(ImGui::CalcTextSize("0x").x);
        /* nejširší přijímaný zápis je šest znaků ("0xFFFF", "FFFFh") a kurzor */
        input_w = ceilf(ImGui::CalcTextSize("DDDDDD").x) + pad_x + ui_px(UI_NUM_FIELD_SLACK);
    }
    const float lead_w = pad_x + prefix_w;
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect bb(pos, ImVec2(pos.x + lead_w + input_w, pos.y + h));
    ImDrawList *dl = window->DrawList;

    ImGui::BeginGroup();
    ImGui::PushID(id);
    const ImGuiID input_id = window->GetID("##addr");
    const bool active = g.ActiveId == input_id;
    const bool hovered = g.HoveredIdPreviousFrame == input_id;
    dl->AddRectFilled(bb.Min, bb.Max, ui_col(active ? UI_COL_RAISED : UI_COL_CARD), rounding);
    {
        UiMonoFontScope mono;
        dl->AddText(ImVec2(floorf(pos.x + pad_x), floorf(pos.y + (h - ImGui::GetFontSize()) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), "0x");
    }
    ImGui::Dummy(ImVec2(lead_w, h));
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, ImGui::GetStyle().FramePadding.y));
    ImGui::SetNextItemWidth(input_w);
    ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackCharFilter | ImGuiInputTextFlags_CharsUppercase;
    if (enter_returns) flags |= ImGuiInputTextFlags_EnterReturnsTrue;
    bool enter;
    {
        UiMonoFontScope mono;
        enter = ImGui::InputText("##addr", buf, size, flags, rlw_addr_char_filter);
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(3);
    dl->AddRect(bb.Min, bb.Max, ui_col(active ? UI_COL_ACCENT : (hovered ? UI_COL_TEXT_SECONDARY : UI_COL_BORDER_CONTROL)), rounding, 0, ui_border_px());
    ImGui::PopID();
    ImGui::EndGroup();
    ui_layout_pop();
    return enter_returns && enter;
}


/**
 * @brief Text buňky tabulky bez vlastního chování, svisle vystředěný na výšku řádku.
 * @param id ID buňky v řádku.
 * @param text Text; NULL = prázdný.
 * @param col Token barvy.
 * @param mono true = neproporcionálně.
 * @param right true = zarovnat vpravo.
 */
static void rlw_cell(const char *id, const char *text, unsigned col, bool mono, bool right) {
    ui_tool_cell_text(id, text, col, mono, right, NULL);
}


/**
 * @brief Tabulka záznamů (historie buňky nebo nejnovější zápisy).
 *
 * Vyplní zbývající plochu okna nebo vnořeného okna, ve kterém se volá.
 *
 * @param id ID tabulky.
 * @param recs Záznamy.
 * @param seqs Pořadová čísla záznamů.
 * @param n Počet záznamů.
 */
static void rlw_records_table(const char *id, const st_RAMLOG_REC *recs, const uint64_t *seqs, size_t n) {
    if (!ui_tool_table_begin(id, 9, ImGuiTableFlags_None)) return;
    /* šířky sloupců z textu: buňky tabulky nástroje vyplňují šířku sloupce a samy ji neurčují */
    float seq_w, addr_w, byte_w, cell_w = 0.0f, src_w = 0.0f;
    {
        UiMonoFontScope mono;
        seq_w = ceilf(ImGui::CalcTextSize("00000000").x);
        addr_w = ceilf(ImGui::CalcTextSize("0xDDDD").x);
        byte_w = ceilf(ImGui::CalcTextSize("0xDD").x);
        for (unsigned sp = 0; sp < RAMLOG_SPACE_COUNT; sp++) {
            char sample[64];
            rlw_cell_text(sample, sizeof(sample), sp, 0xDDDDDu, sp == RAMLOG_SPACE_VRAM, 3);
            cell_w = ImMax(cell_w, ceilf(ImGui::CalcTextSize(sample).x));
        }
    }
    for (unsigned src = 0; src < RAMLOG_SRC_COUNT; src++) src_w = ImMax(src_w, ceilf(ImGui::CalcTextSize(rlw_src_label(src)).x));
    /* sloupec je široký jako jeho nejširší obsah nebo přeložené záhlaví (verzálky malým písmem) */
    const char *const heads[8] = { _L("Seq##rlw_col_seq"), _L("Frame##rlw_col_frame"), _L("PC##rlw_col_pc"), _L("Address##rlw_col_addr"),
                                   _L("Cell##rlw_col_cell"), _L("Old##rlw_col_old"), _L("New##rlw_col_new"), _L("Source##rlw_col_src") };
    float head_w[8];
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    for (int i = 0; i < 8; i++) {
        /* jméno sloupce bez přípony ID */
        char shown[96], upper[96];
        std::snprintf(shown, sizeof(shown), "%.*s", (int) (ImGui::FindRenderedTextEnd(heads[i]) - heads[i]), heads[i]);
        ui_text_upper(upper, sizeof(upper), shown);
        head_w[i] = ceilf(ImGui::CalcTextSize(upper).x);
    }
    ImGui::PopFont();
    ImGui::TableSetupColumn(_L("Seq##rlw_col_seq"), ImGuiTableColumnFlags_WidthFixed, ImMax(seq_w, head_w[0]));
    ImGui::TableSetupColumn(_L("Frame##rlw_col_frame"), ImGuiTableColumnFlags_WidthFixed, ImMax(seq_w, head_w[1]));
    ImGui::TableSetupColumn(_L("PC##rlw_col_pc"), ImGuiTableColumnFlags_WidthFixed, ImMax(addr_w, head_w[2]));
    ImGui::TableSetupColumn(_L("Address##rlw_col_addr"), ImGuiTableColumnFlags_WidthFixed, ImMax(addr_w, head_w[3]));
    ImGui::TableSetupColumn(_L("Cell##rlw_col_cell"), ImGuiTableColumnFlags_WidthFixed, ImMax(cell_w, head_w[4]));
    ImGui::TableSetupColumn(_L("Old##rlw_col_old"), ImGuiTableColumnFlags_WidthFixed, ImMax(byte_w, head_w[5]));
    ImGui::TableSetupColumn(_L("New##rlw_col_new"), ImGuiTableColumnFlags_WidthFixed, ImMax(byte_w, head_w[6]));
    ImGui::TableSetupColumn(_L("Source##rlw_col_src"), ImGuiTableColumnFlags_WidthFixed, ImMax(src_w, head_w[7]));
    ImGui::TableSetupColumn(_L("Note##rlw_col_note"), ImGuiTableColumnFlags_WidthStretch);
    ui_tool_table_headers();
    ImGuiListClipper clip;
    clip.Begin((int) n, ui_px(UI_TOOL_ROW_H));
    while (clip.Step()) {
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
            const st_RAMLOG_REC *r = &recs[i];
            char cell[64], num[32];
            rlw_cell_text(cell, sizeof(cell), r->space, r->offset,
                          (r->flags & RAMLOG_FLAG_PLANE) != 0, r->plane);
            ImGui::PushID(i);
            ui_tool_table_row(false);
            std::snprintf(num, sizeof(num), "%llu", (unsigned long long) seqs[i]);
            rlw_cell("##seq", num, UI_COL_TEXT_SECONDARY, true, true);
            ImGui::TableSetColumnIndex(1);
            std::snprintf(num, sizeof(num), "%u", (unsigned) r->frame);
            rlw_cell("##frame", num, UI_COL_TEXT, true, true);
            ImGui::TableSetColumnIndex(2);
            if (r->src == RAMLOG_SRC_INSN || r->src == RAMLOG_SRC_INT_ACK
                || r->src == RAMLOG_SRC_NMI_ACK || r->src == RAMLOG_SRC_POKE) {
                ui_tool_cell_hex("##pc", (unsigned) r->insn_pc, 4, NULL);
            } else {
                rlw_cell("##pc", "-", UI_COL_TEXT_DISABLED, true, false);
            }
            ImGui::TableSetColumnIndex(3);
            if (r->flags & RAMLOG_FLAG_NO_CPU) rlw_cell("##addr", "-", UI_COL_TEXT_DISABLED, true, false);
            else ui_tool_cell_hex("##addr", (unsigned) r->cpu_addr, 4, NULL);
            ImGui::TableSetColumnIndex(4);
            rlw_cell("##cell", cell, UI_COL_TEXT_SECONDARY, true, false);
            ImGui::TableSetColumnIndex(5);
            ui_tool_cell_hex("##old", (unsigned) r->old_value, 2, NULL);
            ImGui::TableSetColumnIndex(6);
            ui_tool_cell_hex("##new", (unsigned) r->new_value, 2, NULL);
            ImGui::TableSetColumnIndex(7);
            rlw_cell("##src", rlw_src_label(r->src), UI_COL_TEXT, false, false);
            ImGui::TableSetColumnIndex(8);
            if (r->flags & RAMLOG_FLAG_SUMMARY) {
                char note[64];
                std::snprintf(note, sizeof(note), _("%u bytes loaded"), (unsigned) r->count);
                rlw_cell("##note", note, UI_COL_TEXT_SECONDARY, false, false);
            } else if (r->flags & RAMLOG_FLAG_SUPPRESSED) {
                rlw_cell("##note", _("dropped (ROM)"), UI_COL_TEXT_SECONDARY, false, false);
            } else if (r->flags & RAMLOG_FLAG_UNCHANGED) {
                rlw_cell("##note", _("value unchanged"), UI_COL_TEXT_SECONDARY, false, false);
            }
            ImGui::PopID();
        }
    }
    ui_tool_table_end();
}


/** @brief Pruh stavu záznamu: stav, rozsah (a varování u celé paměti) vlevo, počty a paměť vpravo. */
static void rlw_strip(void) {
    const bool active = s_have_status && s_status.active;
    const bool allocated = s_have_status && s_status.allocated;
    char label[64], info[160] = "", right[200] = "";
    ui_text_upper(label, sizeof(label), active ? _("Recording") : (allocated ? _("Stopped") : _("Not started")));
    const char *warn = NULL;
    if (allocated) {
        std::snprintf(right, sizeof(right), _("%llu records of %llu writes, overwritten %llu, dropped %llu, %.1f MB"),
                      (unsigned long long) (s_status.next_seq - s_status.first_seq),
                      (unsigned long long) s_status.total,
                      (unsigned long long) s_status.overwritten,
                      (unsigned long long) s_status.dropped,
                      (double) s_status.memory_bytes / (1024.0 * 1024.0));
        if (s_status.n_ranges == 0) {
            std::snprintf(info, sizeof(info), "%s", _("Range: all memory"));
            if (active) warn = _("(all memory: emulation is slower)");
        } else {
            const st_RAMLOG_RANGE *r = &s_status.ranges[0];
            char range[96], more[48] = "";
            if (r->phys) {
                std::snprintf(range, sizeof(range), _("Range: %s 0x%05X-0x%05X"), rlw_space_label(r->space),
                              (unsigned) r->from, (unsigned) r->to);
            } else {
                std::snprintf(range, sizeof(range), _("Range: CPU 0x%04X-0x%04X"), (unsigned) r->from, (unsigned) r->to);
            }
            if (s_status.n_ranges > 1) std::snprintf(more, sizeof(more), _("(+%u more)"), s_status.n_ranges - 1);
            std::snprintf(info, sizeof(info), "%s%s%s", range, more[0] ? " " : "", more);
        }
    }
    ui_record_strip_ex(active ? UI_STATUS_OK : UI_STATUS_IDLE, label, info, warn, right);
}


/** @brief Řada nastavení (From, To, Mode, Records s popisky nad poli) a vpravo tlačítka Start / Stop a Clear. */
static void rlw_setup_row(void) {
    const float gap = ui_px(UI_LABELED_ROW_GAP);
    const bool active = s_have_status && s_status.active;
    const bool allocated = s_have_status && s_status.allocated;
    const float row_right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;

    ui_labeled_begin(_("From"), 0.0f);
    rlw_addr_field("##rlw_from", s_from_txt, sizeof(s_from_txt), false);
    ui_tooltip(_("First CPU address (hex). Leave From and To empty to record all memory."));
    ui_labeled_end();

    ImGui::SameLine(0.0f, gap);
    ui_labeled_begin(_("To"), 0.0f);
    rlw_addr_field("##rlw_to", s_to_txt, sizeof(s_to_txt), false);
    ui_tooltip(_("Last CPU address (hex); empty = only the From address."));
    ui_labeled_end();

    ImGui::SameLine(0.0f, gap);
    const char *modes[2] = { _("Ring (keep newest)"), _("Fill (keep first)") };
    ui_labeled_begin(_("Mode"), 0.0f);
    ImGui::SetNextItemWidth(ui_combo_fit_width(modes, 2));
    ui_combo("##rlw_mode", &s_mode, modes, 2);
    ui_tooltip(_("Ring keeps the newest records and overwrites the oldest. Fill keeps the first records and counts the rest as dropped."));
    ui_labeled_end();

    ImGui::SameLine(0.0f, gap);
    ui_labeled_begin(_("Records"), 0.0f);
    {
        UiMonoFontScope mono;
        ImGui::SetNextItemWidth(ui_field_width("16777216"));
        ImGui::InputInt("##rlw_records", &s_capacity, 0, 0);
    }
    ui_tooltip(_("Log size in records (16-16777216), 32 bytes each."));
    ui_labeled_end();

    /* tlačítka u pravého okraje; hlavní má šířku delšího z obou popisků, aby se řada se stavem neposouvala */
    const char *start_lbl = _L("Start##rlw_start");
    const char *stop_lbl = _L("Stop##rlw_stop");
    const char *clear_lbl = _L("Clear##rlw_clear");
    const float main_w = ImMax(ui_button_icon_fit_width(start_lbl, ICON_LC_PLAY), ui_button_icon_fit_width(stop_lbl, ICON_LC_SQUARE));
    const float clear_w = ui_button_icon_fit_width(clear_lbl, ICON_LC_TRASH_2);
    ImGui::SameLine(0.0f, gap);
    float x = floorf(row_right - main_w - ui_px(UI_ROW_GAP) - clear_w);
    if (x > ImGui::GetCursorScreenPos().x) ImGui::SetCursorScreenPos(ImVec2(x, ImGui::GetCursorScreenPos().y));
    ui_labeled_begin(NULL, 0.0f);
    if (active) {
        if (ui_button_icon(stop_lbl, ICON_LC_SQUARE, UI_BUTTON_PRIMARY, main_w)) rlw_simple_op(DBGAPI_RAMLOG_OP_STOP, NULL);
        ui_tooltip(_("Stop recording. The log stays and can be read."));
    } else {
        if (ui_button_icon(start_lbl, ICON_LC_PLAY, UI_BUTTON_PRIMARY, main_w)) rlw_request_start();
        ui_tooltip(_("Start recording with these settings; records already in the log are replaced (asks first). Reset and snapshot load empty the log."));
    }
    ui_test_mark("ramlog.main");
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    ImGui::BeginDisabled(!allocated);
    if (ui_button_icon(clear_lbl, ICON_LC_TRASH_2, UI_BUTTON_DEFAULT, clear_w)) rlw_request_clear();
    ImGui::EndDisabled();
    ui_test_mark("ramlog.clear");
    ui_tooltip(_("Empty the log (asks first)."));
    ui_labeled_end();
}


/** @brief Záložka "Newest writes": volby obnovy a tabulka nejnovějších zápisů, nebo prázdný stav. */
static void rlw_tab_newest(void) {
    ui_toolbar_begin("rlw_newest_toolbar");
    ui_toolbar_item();
    ui_checkbox(_L("Auto refresh##rlw_auto"), &s_auto_refresh);
    ui_tooltip(_("Read the newest records twice a second."));
    ui_toolbar_item();
    if (ui_checkbox(_L("Show unchanged##rlw_unchanged"), &s_recent_all)) s_next_refresh = 0.0;
    ui_tooltip(_("Also list writes that stored the value the byte already had."));
    if (!s_auto_refresh) {
        /* obnoví se v příštím snímku */
        if (ui_toolbar_button(_L("Refresh##rlw_refresh"), ICON_LC_REFRESH_CW, true, _("Read the newest records now."))) s_next_refresh = 0.0;
    }
    ui_toolbar_end();

    const bool active = s_have_status && s_status.active;
    const bool allocated = s_have_status && s_status.allocated;
    if (!allocated) {
        ui_empty_state(ICON_LC_PEN_LINE, _("Recording has not started"),
                       _("Set the CPU address range above (or leave it empty for all memory) and press Start."), NULL);
        return;
    }
    if (s_recent.empty()) {
        ui_empty_state(ICON_LC_PEN_LINE, _("No writes recorded yet"),
                       active ? _("Writes to the recorded range appear here as the program runs.")
                              : _("The log holds no records. Press Start to record again."),
                       NULL);
        return;
    }
    rlw_records_table("##rlw_recent", s_recent.data(), s_recent_seqs.data(), s_recent.size());
}


/** @brief Záložka "Who wrote": pole adresy, Find, volba nezměněných zápisů a výsledek dotazu. */
static void rlw_tab_who_wrote(void) {
    ui_toolbar_begin("rlw_who_toolbar");
    ui_toolbar_text(_("CPU address"));
    ui_toolbar_item();
    const bool enter = rlw_addr_field("##rlw_q_addr", s_q_addr_txt, sizeof(s_q_addr_txt), true);
    const bool find = ui_toolbar_button(_L("Find##rlw_find"), ICON_LC_SEARCH, true,
                                        _("Show which instruction last wrote the byte at this CPU address and the history of its writes."));
    if (find || enter) {
        uint16_t a = 0;
        if (rlw_parse_addr(s_q_addr_txt, &a) == 1) {
            s_q_kind_sel = RLW_Q_CPU;
            s_q_cpu = a;
            s_q_pending = true;
        } else {
            std::snprintf(s_error, sizeof(s_error), "%s", _("Enter a hex CPU address."));
        }
    }
    ui_toolbar_item();
    if (ui_checkbox(_L("Include unchanged writes##rlw_q_all"), &s_q_all) && s_q_kind_sel != RLW_Q_NONE) {
        s_q_pending = true;
    }
    ui_tooltip(_("Also list writes that stored the value the byte already had."));
    ui_toolbar_end();

    if (s_q_pending) {
        s_q_pending = false;
        rlw_run_query();
    }
    if (!s_q_have) {
        ui_empty_state(ICON_LC_SEARCH, _("No query yet"), _("Enter an address, or use \"Who wrote this byte?\" in the Memory Browser."), NULL);
        return;
    }
    if (s_q_mmio) {
        ui_empty_state(ICON_LC_SEARCH, _("This address is a memory-mapped I/O port, not a memory cell."), NULL, NULL);
        return;
    }
    if (s_q_n_cells == 0) {
        ui_empty_state(ICON_LC_SEARCH, _("No memory cell is mapped at this address."), NULL, NULL);
        return;
    }
    if (!ImGui::BeginChild("##rlw_who_result", ImVec2(0.0f, 0.0f))) {
        ImGui::EndChild();
        return;
    }
    ui_layout_push();
    for (unsigned c = 0; c < s_q_n_cells; c++) {
        const st_DBGAPI_RAMLOG_CELL *cell = &s_q_cells[c];
        char ct[64];
        rlw_cell_text(ct, sizeof(ct), cell->space, cell->offset, cell->has_plane, cell->plane);
        ImGui::PushID((int) c);
        if (cell->has_last) {
            ImGui::Text(_("%s: last written by PC 0x%04X (%s), record %u"), ct, (unsigned) cell->last.insn_pc,
                        rlw_src_label(cell->last.src), (unsigned) (cell->last.seq1 - 1));
        } else {
            ImGui::Text(_("%s: not written since the log started"), ct);
        }
        if (cell->n_recs) {
            /* tabulka historie: záhlaví a nejvýš RLW_HISTORY_VISIBLE řádků; poslední buňka dostane zbytek okna, je-li větší */
            const size_t rows = (cell->n_recs < RLW_HISTORY_VISIBLE) ? cell->n_recs : RLW_HISTORY_VISIBLE;
            float h = ui_px(UI_TOOL_ROW_H) * (float) (rows + 1) + 2.0f * ui_border_px();
            if (c + 1 == s_q_n_cells && ImGui::GetContentRegionAvail().y > h) h = 0.0f;
            if (ImGui::BeginChild("##rlw_hist_box", ImVec2(0.0f, h))) {
                rlw_records_table("##rlw_hist", &s_q_recs[(size_t) c * RLW_HISTORY_ROWS],
                                  &s_q_seqs[(size_t) c * RLW_HISTORY_ROWS], cell->n_recs);
            }
            ImGui::EndChild();
        } else if (cell->has_last) {
            ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
            ImGui::TextWrapped("%s", _("The write is no longer in the log (overwritten); only the last writer is known."));
            ImGui::PopStyleColor();
        }
        ImGui::PopID();
    }
    ui_layout_pop();
    ImGui::EndChild();
}


/** @brief Potvrzovací modály okna: nový záznam nad logem se záznamy a vyprázdnění logu. */
static void rlw_modals(void) {
    char text[320];
    std::snprintf(text, sizeof(text), _("The log holds %llu records. Starting a new recording discards them."),
                  (unsigned long long) rlw_records_held());
    if (ui_confirm_modal("rlw_confirm_start", &s_confirm_start, _("Start a New Recording?"), text, _L("Start##rlw_confirm_start_yes"), true) == 1)
        rlw_start();
    std::snprintf(text, sizeof(text), _("Remove all %llu records from the log?"), (unsigned long long) rlw_records_held());
    if (ui_confirm_modal("rlw_confirm_clear", &s_confirm_clear, _("Clear the RAM Write Log?"), text, _L("Clear##rlw_confirm_clear_yes"), true) == 1)
        rlw_simple_op(DBGAPI_RAMLOG_OP_CLEAR, NULL);
}


extern "C" void ramlog_window_query_cpu(uint16_t addr) {
    s_q_kind_sel = RLW_Q_CPU;
    s_q_cpu = addr;
    std::snprintf(s_q_addr_txt, sizeof(s_q_addr_txt), "%04X", (unsigned) addr);
    s_q_pending = true;
    s_focus_pending = true;
    ui_tabs_request_select("ramlog_tabs", RLW_TAB_WHO);
    if (g_gui) g_gui->showRamlogWindow = true;
}


extern "C" void ramlog_window_query_region(int region_kind, int sub_id, uint32_t offset) {
    if (region_kind == REGION_KIND_LOGICAL) {
        ramlog_window_query_cpu((uint16_t) offset);
        return;
    }
    s_q_kind_sel = RLW_Q_REGION;
    s_q_kind = region_kind;
    s_q_sub = sub_id;
    s_q_off = offset;
    s_q_addr_txt[0] = '\0';
    s_q_pending = true;
    s_focus_pending = true;
    ui_tabs_request_select("ramlog_tabs", RLW_TAB_WHO);
    if (g_gui) g_gui->showRamlogWindow = true;
}


extern "C" bool ramlog_window_region_supported(int region_kind) {
    switch (region_kind) {
        case REGION_KIND_LOGICAL:
        case REGION_KIND_RAM:
        case REGION_KIND_MEMEXT_RAM:
        case REGION_KIND_CGRAM_700:
        case REGION_KIND_VRAM_700_CHAR:
        case REGION_KIND_VRAM_700_ATTR:
        case REGION_KIND_VRAM_PHYS_PLANE:
        case REGION_KIND_PCG_1500:
            return true;
        default:
            return false;
    }
}


extern "C" const char *ramlog_window_test_error(void) {
    return s_error[0] ? s_error : s_refresh_error;
}


extern "C" void ramlog_window_render(bool *p_open) {
    if (!p_open || !*p_open) return;
    bool was_pending = s_focus_pending;
    if (s_focus_pending) {
        ImGui::SetNextWindowFocus();
        s_focus_pending = false;
    }
    const st_UI_WINDOW_SPEC spec = {_("RAM Write Log###ramlog_window"), "ramlog_window", RLW_WIN_W, RLW_WIN_H, RLW_WIN_MIN_W, RLW_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse, UI_WINDOW_PLACE_NONE, UI_WINDOW_KIND_TOOL};
    if (!ui_window_begin(&spec, p_open)) {
        ui_window_end();
        return;
    }
    /* Multi-viewport: SetNextWindowFocus nezvedne okno platformy (vzor
     * stack_history_window.cpp). */
    if (was_pending) {
        ImGuiViewport *vp = ImGui::GetWindowViewport();
        ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
        if (vp && vp != ImGui::GetMainViewport() && vp->PlatformWindowCreated && pio.Platform_SetWindowFocus) {
            pio.Platform_SetWindowFocus(vp);
        }
    }

    double now = ImGui::GetTime();
    if (now >= s_next_refresh && (s_auto_refresh || !s_have_status || s_next_refresh == 0.0)) {
        rlw_refresh();
        s_next_refresh = now + RLW_REFRESH_S;
    }

    rlw_strip();
    rlw_setup_row();
    const char *tabs[2] = { _L("Newest writes##rlw_tab_newest"), _L("Who wrote##rlw_tab_who") };
    const int tab = ui_tabs_bar("ramlog_tabs", tabs, 2);
    ui_gap(UI_ROW_GAP);
    if (ImGui::BeginChild("##rlw_body", ImVec2(0.0f, -ui_statusline_height()))) {
        if (tab == RLW_TAB_WHO) rlw_tab_who_wrote();
        else rlw_tab_newest();
    }
    ImGui::EndChild();

    /* stavový řádek: chyba operace, jinak chyba obnovy, jinak omezení výpisu */
    char info[160] = "";
    const char *err = s_error[0] ? s_error : s_refresh_error;
    if (!err[0]) {
        if (tab == RLW_TAB_WHO) {
            if (s_q_have && s_q_n_cells > 0) std::snprintf(info, sizeof(info), _("Showing at most %d records per cell"), RLW_HISTORY_ROWS);
        } else if (s_recent.size() >= RLW_RECENT_ROWS) {
            std::snprintf(info, sizeof(info), _("Showing the newest %d records"), RLW_RECENT_ROWS);
        }
    }
    ui_statusline(err[0] ? err : info, err[0] != '\0', NULL);
    rlw_modals();
    ui_window_end();
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
