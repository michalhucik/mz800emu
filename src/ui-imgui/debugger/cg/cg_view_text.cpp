/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_view_text.cpp
 * @brief Tělo okna Character Generator: úpravy textu a barev obrazovky v pohledu Screen.
 *
 * Zapíná je tlačítko Edit text na liště pohledu. Píše se znak vybraný na kartě Characters a barvy
 * z lišty; přepínače Character a Colors určují, co z toho. Tužka zapisuje do stroje jednou za snímek
 * okna, obdélník při puštění tlačítka, výplň hned; pravé tlačítko vezme znak a barvy z buňky. Na mapě
 * s fokusem jde text i psát. Zápis: cg_window_write_text(); mění se jen bajty, které se liší.
 *
 * Undo je samostatné (nesouvisí s undo znaků) a zůstává do konce emulátoru. Krok se provede, i když
 * program buňky mezitím přepsal; stavový řádek to ohlásí.
 *
 * @par Vlákna
 * Jen UI vlákno.
 */

#include "mzarch/mzarch_config.h"

#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "emulator/debugger/cg/cg_text.h"
#include "i18n.h"
#include "libs/sharpmz_ascii/sharpmz_ascii.h"
#include "ui-imgui/debugger/cg/cg_view_internal.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief Nejvíc kroků undo; krok má nejvýš 6 KB. */
#define CV_TEXT_UNDO_MAX 256
/** @brief Skupin na řadě úprav textu. */
#define CV_TEXT_GROUPS 5
/** @brief Hodnota sharpmz_display_cnv_to() pro znak, který se nezobrazuje. */
#define CV_TEXT_NO_CODE 0xF0

/** @brief Nástroje. */
typedef enum en_CV_TEXT_TOOL {
    CV_TEXT_PENCIL = 0, /**< tužka */
    CV_TEXT_RECT,       /**< obdélník, se Shift vyplněný */
    CV_TEXT_FILL,       /**< výplň oblasti stejných buněk */
    CV_TEXT_TOOL_COUNT  /**< počet nástrojů */
} en_CV_TEXT_TOOL;

/** @brief Krok undo. */
typedef struct st_CV_TEXT_STEP {
    const char *label;       /**< popis (N_()) */
    unsigned n;              /**< počet změn */
    st_CG_TEXT_CHANGE c[];   /**< změny */
} st_CV_TEXT_STEP;

/**
 * @brief Stav úprav textu (jediná instance).
 * Invariant: `drag` jen s držením levého tlačítka nad mapou; `edit` nese změny rozdělaného tahu tužkou.
 */
typedef struct st_CV_TEXT {
    bool on;                       /**< úpravy jsou zapnuté */
    int tool;                      /**< en_CV_TEXT_TOOL */
    bool chr, color;               /**< psát znak, psát barvy */
    int fg, bg;                    /**< barvy 0 až 7 */
    bool drag;                     /**< běží tah tužkou nebo obdélník */
    int drag_tool;                 /**< nástroj tahu */
    bool seen;                     /**< mapa se v tomto snímku kreslila */
    unsigned ac, ar;               /**< začátek tahu */
    unsigned lc, lr;               /**< poslední buňka tahu */
    st_CG_TEXT_EDIT edit;          /**< sesbíraná změna */
    GPtrArray *undo;               /**< kroky st_CV_TEXT_STEP */
    GPtrArray *redo;               /**< vrácené kroky */
    float group_w[CV_TEXT_GROUPS]; /**< šířky skupin z minulého snímku */
} st_CV_TEXT;

/** @brief Stav úprav textu. */
static st_CV_TEXT s_tx = [] {
    st_CV_TEXT t = {};
    t.chr = t.color = true;
    t.fg = 7;
    return t;
}();

/** @brief Popis tlačítka nástroje. */
static const struct {
    const char *id;   /**< ID prvku */
    const char *icon; /**< ikona */
    const char *fb;   /**< text místo ikony a popis kroku undo */
    const char *tip;  /**< bublina */
    const char *mark; /**< značka testu */
} k_tools[CV_TEXT_TOOL_COUNT] = {
    {"##cg_text_pencil", ICON_LC_PENCIL, N_("Draw"), N_("Pencil; the right mouse button takes the character and the colors of a cell"), "cg.text_pencil"},
    {"##cg_text_rect", ICON_LC_SQUARE, N_("Draw rectangle"), N_("Rectangle; hold Shift for a filled one"), "cg.text_rect"},
    {"##cg_text_fill", ICON_LC_PAINT_BUCKET, N_("Fill"), N_("Fill the area of equal cells"), "cg.text_fill"},
};

/** @brief Text zákazu; NULL = psát jde. */
static const char *tx_blocked(void)
{
    return cv_ui()->frozen ? _("Unfreeze the view to edit.") : NULL;
}

bool cv_text_on(void)
{
    return s_tx.on;
}

bool cv_text_busy(void)
{
    return s_tx.drag;
}

/**
 * @brief Glyf obrazovky znaku vybraného na archu.
 * @return Glyf, nebo -1: zobrazený zdroj kódy obrazovky nemá.
 */
static int tx_glyph(const st_CG_SNAPSHOT *snap)
{
    st_CG_FONT f;
    st_CG_SHEET s;
    if (cv_ui()->opts.source == CG_SOURCE_RAW || !cv_layout(snap, &f, &s)) return -1;
    const int ch = cv_sel_first(&s);
    return ch < 0 ? -1 : cg_screen_index_to_glyph((unsigned)ch, s.sets, s.per_set, cv_source(snap)->first_code);
}

/** @brief Štětec z lišty; false (s hlášením) = není co psát. */
static bool tx_brush(const st_CG_SNAPSHOT *snap, st_CG_TEXT_BRUSH *b)
{
    const int g = tx_glyph(snap);
    b->chr = s_tx.chr;
    b->color = s_tx.color;
    b->glyph = g < 0 ? 0u : (unsigned)g;
    b->fg = (unsigned)s_tx.fg;
    b->bg = (unsigned)s_tx.bg;
    if (b->chr && g < 0) {
        cv_status_message(_("The displayed source has no screen codes; choose another source to write characters."), UI_STATUS_WARN);
        return false;
    }
    if (!b->chr && !b->color) {
        cv_status_message(_("Nothing to write: turn on Character or Colors."), UI_STATUS_WARN);
        return false;
    }
    return true;
}

/** @brief Uloží krok na zásobník. */
static void tx_push(GPtrArray **stack, const st_CG_TEXT_CHANGE *c, unsigned n, const char *label)
{
    if (!*stack) *stack = g_ptr_array_new_with_free_func(g_free);
    if ((*stack)->len >= CV_TEXT_UNDO_MAX) g_ptr_array_remove_index(*stack, 0);
    st_CV_TEXT_STEP *st = (st_CV_TEXT_STEP *)g_malloc(sizeof(st_CV_TEXT_STEP) + n * sizeof(*c));
    st->label = label;
    st->n = n;
    memcpy(st->c, c, n * sizeof(*c));
    g_ptr_array_add(*stack, st);
}

/** @brief Uzavře sesbíranou změnu jedním krokem undo. */
static void tx_commit(const char *label)
{
    if (s_tx.edit.n) {
        tx_push(&s_tx.undo, s_tx.edit.c, s_tx.edit.n, label);
        if (s_tx.redo) g_ptr_array_set_size(s_tx.redo, 0);
    }
    s_tx.edit.n = 0;
}

/**
 * @brief Zapíše vyznačené buňky do stroje a připíše je k sesbírané změně.
 * @return false = zápis selhal (ohlášeno); sesbíraná změna zůstala bez těchto buněk.
 */
static bool tx_write(const st_CG_SNAPSHOT *snap, const bool mask[CG_SCREEN_CELLS], const st_CG_TEXT_BRUSH *b)
{
    static st_CG_TEXT_EDIT now;
    st_CG_SCREEN_SRC src;
    cv_scr_src(snap, &src);
    now.n = 0;
    if (cg_text_paint(&now, &src, mask, b) == 0) return true;
    if (!cg_window_write_text(now.c, now.n)) {
        cv_edit_write_failed();
        return false;
    }
    (void)cg_text_paint(&s_tx.edit, &src, mask, b);
    return true;
}

void cv_text_finish(void)
{
    if (s_tx.drag && s_tx.drag_tool == CV_TEXT_PENCIL) tx_commit(k_tools[CV_TEXT_PENCIL].fb);
    s_tx.drag = false;
}

void cv_text_flush(void)
{
    if (!s_tx.seen) cv_text_finish();
    s_tx.seen = false;
}

void cv_text_undo(const st_CG_SNAPSHOT *snap, bool redo)
{
    GPtrArray *from = redo ? s_tx.redo : s_tx.undo;
    if (s_tx.drag || !from || from->len == 0) return;
    /* v grafickém režimu MZ-800 leží na místě textu obraz */
    const char *blocked = cv_screen_has_map(snap) ? tx_blocked() : _("There is no text on the screen.");
    if (blocked) {
        cv_status_message(blocked, UI_STATUS_WARN);
        return;
    }
    const st_CV_TEXT_STEP *st = (const st_CV_TEXT_STEP *)g_ptr_array_index(from, from->len - 1);
    static st_CG_TEXT_EDIT e;
    e.n = st->n;
    memcpy(e.c, st->c, st->n * sizeof(e.c[0]));
    if (!redo) cg_text_reverse(&e);
    unsigned conflicts = 0;
    for (unsigned i = 0; i < e.n; i++)
        if (snap->scr.chr[e.c[i].off] != e.c[i].chr0 || snap->scr.attr[e.c[i].off] != e.c[i].attr0) conflicts++;
    if (!cg_window_write_text(e.c, e.n)) {
        cv_edit_write_failed();
        return;
    }
    tx_push(redo ? &s_tx.undo : &s_tx.redo, st->c, st->n, st->label);
    g_ptr_array_set_size(from, (gint)from->len - 1);
    if (conflicts) cv_status_message(_("The program changed some of these cells meanwhile."), UI_STATUS_WARN);
}

/* ================================================================
 * Lišta
 * ================================================================ */

void cv_text_toggle_button(void)
{
    bool on = s_tx.on;
    if (ui_toolbar_toggle(_L("Edit text##cg_text_edit"), ICON_LC_TYPE, &on,
                          _("Edit the characters and colors of the screen directly in the machine: draw with the mouse or type on the keyboard"))) {
        cv_text_finish();
        s_tx.on = on;
    }
    ui_test_mark("cg.text_edit");
}

/** @brief Začne skupinu; nevejde-li se podle minulé šířky za předchozí, jde na nový řádek. */
static void tx_group_begin(int index, float x_end)
{
    if (index > 0 && ImGui::GetItemRectMax().x + ui_px(UI_GROUP_GAP) + s_tx.group_w[index] <= x_end) ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    ImGui::BeginGroup();
}

/** @brief Ukončí skupinu a zapamatuje její šířku. */
static void tx_group_end(int index)
{
    ImGui::EndGroup();
    s_tx.group_w[index] = ImGui::GetItemRectSize().x;
}

/** @brief Náhled toho, co se píše: vybraný znak v barvách z lišty. */
static void tx_preview(const st_CG_SNAPSHOT *snap)
{
    const float side = ui_px(UI_CONTROL_H), dot = floorf(side / 8.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##cg_text_preview", ImVec2(side, side));
    ImDrawList *dl = ImGui::GetWindowDrawList();
    st_CG_SCREEN_SRC src;
    cv_scr_src(snap, &src);
    uint8_t ink[4], paper[4];
    cg_glyph_color_rgba(snap->color_rgb, cg_screen_color(&src, (unsigned)s_tx.fg), ink);
    cg_glyph_color_rgba(snap->color_rgb, cg_screen_color(&src, (unsigned)s_tx.bg), paper);
    dl->AddRectFilled(p, ImVec2(p.x + side, p.y + side), IM_COL32(paper[0], paper[1], paper[2], 0xFF));
    const int g = tx_glyph(snap);
    const ImVec2 o(floorf(p.x + (side - 8.0f * dot) * 0.5f), floorf(p.y + (side - 8.0f * dot) * 0.5f));
    if (g >= 0 && src.gen) {
        for (int y = 0; y < 8; y++) {
            const uint8_t row = src.gen[g * 8 + y];
            for (int x = 0; x < 8; x++)
                if (row >> x & 1)
                    dl->AddRectFilled(ImVec2(o.x + (float)x * dot, o.y + (float)y * dot), ImVec2(o.x + (float)(x + 1) * dot, o.y + (float)(y + 1) * dot),
                                      IM_COL32(ink[0], ink[1], ink[2], 0xFF));
        }
    }
    dl->AddRect(p, ImVec2(p.x + side, p.y + side), ui_col(UI_COL_BORDER_CONTROL));
    ui_tooltip(_("What is written. Choose the character on the Characters card, or take it from a cell with the right mouse button."));
}

void cv_text_toolbar(const st_CG_SNAPSHOT *snap)
{
    const float x_end = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float gap = ui_px(UI_ROW_GAP);
    const char *blocked = tx_blocked();
    if (!cv_screen_has_map(snap)) blocked = _("There is no text on the screen.");

    ImGui::BeginDisabled(blocked != NULL);
    tx_group_begin(0, x_end);
    for (int i = 0; i < CV_TEXT_TOOL_COUNT; i++) {
        if (i) ImGui::SameLine(0.0f, gap);
        bool on = s_tx.tool == i;
        if (ui_toolbar_icon_toggle(k_tools[i].id, k_tools[i].icon, _(k_tools[i].fb), &on, blocked ? blocked : _(k_tools[i].tip))) s_tx.tool = i;
        ui_test_mark(k_tools[i].mark);
    }
    tx_group_end(0);

    tx_group_begin(1, x_end);
    if (cv_screen_has_map(snap)) {
        tx_preview(snap);
        ImGui::SameLine(0.0f, gap);
    }
    const char *what[2] = {_("Character"), _("Colors")};
    bool sel[2] = {s_tx.chr, s_tx.color};
    ImGui::SetNextItemWidth(ui_toggle_chips_fit_width(what, 2));
    if (ui_toggle_chips("##cg_text_what", what, sel, 2)) {
        s_tx.chr = sel[0];
        s_tx.color = sel[1];
    }
    ui_test_mark("cg.text_what");
    tx_group_end(1);

    tx_group_begin(2, x_end);
    (void)cv_color_combo("##cg_text_fg", _("Ink: %s"), snap, &s_tx.fg);
    ui_test_mark("cg.text_fg");
    ImGui::SameLine(0.0f, gap);
    (void)cv_color_combo("##cg_text_bg", _("Paper: %s"), snap, &s_tx.bg);
    ui_test_mark("cg.text_bg");
    tx_group_end(2);
    ImGui::EndDisabled();

    tx_group_begin(3, x_end);
    for (int r = 0; r < 2; r++) {
        const GPtrArray *st = r ? s_tx.redo : s_tx.undo;
        const char *label = st && st->len ? ((const st_CV_TEXT_STEP *)g_ptr_array_index(st, st->len - 1))->label : NULL;
        char tip[192];
        if (label) snprintf(tip, sizeof(tip), r ? _("Redo: %s (Ctrl+Y)") : _("Undo: %s (Ctrl+Z)"), _(label));
        else snprintf(tip, sizeof(tip), "%s", r ? _("Redo (Ctrl+Y)") : _("Undo (Ctrl+Z)"));
        if (r) ImGui::SameLine(0.0f, gap);
        if (ui_toolbar_icon_button(r ? "##cg_text_redo" : "##cg_text_undo", r ? ICON_LC_REDO_2 : ICON_LC_UNDO_2, r ? _("Redo") : _("Undo"),
                                   !blocked && label != NULL, tip))
            cv_text_undo(snap, r != 0);
        ui_test_mark(r ? "cg.text_redo" : "cg.text_undo");
    }
    tx_group_end(3);
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
}

/* ================================================================
 * Myš a klávesy mapy
 * ================================================================ */

void cv_text_mouse(const st_CG_SNAPSHOT *snap, unsigned col, unsigned row, bool hovered)
{
    bool mask[CG_SCREEN_CELLS];
    memset(mask, 0, sizeof(mask));
    st_CG_TEXT_BRUSH b;
    s_tx.seen = true;
    if (s_tx.drag) {
        const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (s_tx.drag_tool == CV_TEXT_RECT) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                s_tx.drag = false; /* Esc obdélník zruší, okno se nezavře */
                return;
            }
            s_tx.lc = col;
            s_tx.lr = row;
            if (down) return;
            s_tx.drag = false;
            if (!tx_brush(snap, &b)) return;
            cg_text_rect(mask, s_tx.ac, s_tx.ar, col, row, ImGui::GetIO().KeyShift);
            (void)tx_write(snap, mask, &b);
            tx_commit(k_tools[CV_TEXT_RECT].fb);
            return;
        }
        if (col != s_tx.lc || row != s_tx.lr) {
            cg_text_line(mask, s_tx.lc, s_tx.lr, col, row);
            s_tx.lc = col;
            s_tx.lr = row;
            if (!tx_brush(snap, &b) || !tx_write(snap, mask, &b)) {
                cv_text_finish();
                return;
            }
        }
        if (!down) cv_text_finish();
        return;
    }
    if (!hovered) return;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        st_CG_SCREEN_SRC src;
        cv_scr_src(snap, &src);
        st_CG_SCREEN_CELL ci;
        if (!cg_screen_cell(&src, col, row, &ci)) return;
        s_tx.fg = (int)ci.fg;
        s_tx.bg = (int)ci.bg;
        cv_screen_pick(snap, col, row);
        return;
    }
    if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;
    cv_screen_set_cursor(col, row);
    if (tx_blocked()) {
        cv_status_message(tx_blocked(), UI_STATUS_WARN);
        return;
    }
    if (!tx_brush(snap, &b)) return;
    s_tx.edit.n = 0;
    s_tx.ac = s_tx.lc = col;
    s_tx.ar = s_tx.lr = row;
    s_tx.drag_tool = s_tx.tool;
    if (s_tx.tool == CV_TEXT_RECT) {
        s_tx.drag = true;
        return;
    }
    if (s_tx.tool == CV_TEXT_FILL) {
        st_CG_SCREEN_SRC src;
        cv_scr_src(snap, &src);
        cg_text_fill(mask, &src, col, row);
        (void)tx_write(snap, mask, &b);
        tx_commit(k_tools[CV_TEXT_FILL].fb);
        return;
    }
    mask[row * CG_SCREEN_COLS + col] = true;
    s_tx.drag = tx_write(snap, mask, &b);
}

void cv_text_draw(ImDrawList *dl, ImVec2 o, float cell)
{
    if (!s_tx.drag || s_tx.drag_tool != CV_TEXT_RECT) return;
    const ImVec2 a(o.x + (float)ImMin(s_tx.ac, s_tx.lc) * cell, o.y + (float)ImMin(s_tx.ar, s_tx.lr) * cell);
    const ImVec2 e(o.x + (float)(ImMax(s_tx.ac, s_tx.lc) + 1) * cell, o.y + (float)(ImMax(s_tx.ar, s_tx.lr) + 1) * cell);
    dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(e.x + 1.0f, e.y + 1.0f), IM_COL32_BLACK, 0.0f, 3.0f);
    dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(e.x + 1.0f, e.y + 1.0f), ui_col(UI_COL_ACCENT), 0.0f, 1.0f);
}

/** @brief Zapíše jednu buňku na kurzoru jako krok undo; false = nešlo to. */
static bool tx_type(const st_CG_SNAPSHOT *snap, unsigned col, unsigned row, unsigned code)
{
    bool mask[CG_SCREEN_CELLS];
    memset(mask, 0, sizeof(mask));
    mask[row * CG_SCREEN_COLS + col] = true;
    /* psaní píše znak vždy, barvy podle přepínače; kódy z převodu ASCII patří sadě 1 */
    const st_CG_TEXT_BRUSH b = {true, s_tx.color, code, (unsigned)s_tx.fg, (unsigned)s_tx.bg};
    s_tx.edit.n = 0;
    const bool ok = tx_write(snap, mask, &b);
    tx_commit(N_("Type"));
    return ok;
}

void cv_text_keys(const st_CG_SNAPSHOT *snap)
{
    ImGuiContext &g = *ImGui::GetCurrentContext();
    const ImGuiIO &io = ImGui::GetIO();
    /* backend SDL posílá znaky jen na vyžádání */
    g.PlatformImeData.WantTextInput = true;
    g.PlatformImeData.ViewportId = ImGui::GetWindowViewport()->ID;
    if (io.KeyCtrl && !io.KeyAlt) return; /* Ctrl + Alt je AltGr */
    unsigned col, row;
    cv_screen_cursor(&col, &row);
    static const ImGuiKey k_edit[5] = {ImGuiKey_Backspace, ImGuiKey_Delete, ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Space};
    const bool back = ImGui::IsKeyPressed(ImGuiKey_Backspace, true), del = ImGui::IsKeyPressed(ImGuiKey_Delete, true);
    const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
    /* psací klávesy tu píšou: zkratky okna (F) ani aplikace je nedostanou */
    for (ImGuiKey k : k_edit) ui_window_key_consume(k);
    for (int k = ImGuiKey_0; k <= ImGuiKey_Z; k++) ui_window_key_consume((ImGuiKey)k);
    if (s_tx.drag || (!back && !del && !enter && io.InputQueueCharacters.Size == 0)) return;
    if (tx_blocked()) {
        cv_status_message(tx_blocked(), UI_STATUS_WARN);
        return;
    }
    if (enter) {
        cv_screen_set_cursor(0, row + 1u);
        return;
    }
    if (back || del) {
        if (back && col == 0 && row == 0) return;
        if (back) {
            if (col == 0) row--;
            col = col == 0 ? CG_SCREEN_COLS - 1u : col - 1u;
        }
        if (tx_type(snap, col, row, 0)) cv_screen_set_cursor(col, row);
        return;
    }
    const sharpmz_charset_t cs = cv_ui()->opts.ascii_jp ? SHARPMZ_CHARSET_DISPLAY_JP : SHARPMZ_CHARSET_DISPLAY_EU;
    for (int i = 0; i < io.InputQueueCharacters.Size; i++) {
        const ImWchar c = io.InputQueueCharacters[i];
        if (c < 0x20 || c == 0x7F) continue;
        char utf8[5] = "";
        (void)ImTextCharToUtf8(utf8, c);
        const int code = sharpmz_from_utf8(utf8, cs);
        if (code < 0 || code == CV_TEXT_NO_CODE) {
            cv_status_message(_("The character set of the machine does not have this character."), UI_STATUS_WARN);
            continue;
        }
        if (!tx_type(snap, col, row, (unsigned)code)) return;
        if (++col >= CG_SCREEN_COLS) {
            if (row + 1u >= CG_SCREEN_ROWS) col = CG_SCREEN_COLS - 1u;
            else {
                col = 0;
                row++;
            }
        }
        cv_screen_set_cursor(col, row);
    }
}

void cv_text_reset(void)
{
    if (s_tx.undo) g_ptr_array_free(s_tx.undo, TRUE);
    if (s_tx.redo) g_ptr_array_free(s_tx.redo, TRUE);
    memset(&s_tx, 0, sizeof(s_tx));
    s_tx.chr = s_tx.color = true;
    s_tx.fg = 7;
}

#endif /* defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS) */
