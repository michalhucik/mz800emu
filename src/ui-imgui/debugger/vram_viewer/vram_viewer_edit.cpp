/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_viewer_edit.cpp
 * @brief Kreslení do obrázku otevřeného v okně VRAM Viewer (viz vram_viewer_edit.h).
 *
 * Tah drží masku bodů, přes které myš přešla. V každém snímku se na obrázek z doby před tahem použije
 * celá maska znovu, takže náhled je přesně výsledek a EXOR žádný bod nepřeklopí dvakrát.
 */

#include "mzarch/mzarch_config.h"

#if (MZARCH == 800) && (defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS))

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "emulator/debugger/vram_view/vram_draw.h"
}

#include "i18n.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_doc.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_edit.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_files.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief Skupin na řadě nástrojů. */
#define VV_EDIT_GROUPS 4
/** @brief Největší vzdálenost konce tahu od plochy v bodech; dál se myš ořízne. */
#define VV_EDIT_REACH 2048

/** @brief Co dělá stisknuté tlačítko myši. */
typedef enum en_VV_DRAG {
    VV_DRAG_NONE = 0, /**< nic */
    VV_DRAG_DRAW,     /**< tah nebo tvar; obrázek má otevřenou úpravu */
    VV_DRAG_SELECT,   /**< natahuje se výběr */
    VV_DRAG_WAIT      /**< úprava je zrušená klávesou Esc, čeká se na puštění tlačítka */
} en_VV_DRAG;

/**
 * @brief Stav kreslení.
 *
 * Invariant: `drag == VV_DRAG_DRAW` právě když má obrázek otevřenou úpravu (vv_doc_edit_begin()).
 */
typedef struct st_VV_EDIT {
    int tool;                      /**< en_VV_TOOL */
    int op;                        /**< en_VRAM_DRAW_OP */
    int color[2];                  /**< kód barvy A (levé tlačítko) a B (pravé) */
    bool sel;                      /**< je vybraný obdélník */
    int x0, y0, x1, y1;            /**< rohy výběru včetně, x0 <= x1, y0 <= y1 */
    int drag;                      /**< en_VV_DRAG */
    int drag_tool;                 /**< nástroj tahu */
    int button;                    /**< tlačítko myši tahu */
    int ax, ay;                    /**< začátek tahu */
    int lx, ly;                    /**< poslední bod tahu */
    st_VRAM_DRAW_BRUSH brush;      /**< štětec tahu */
    float group_w[VV_EDIT_GROUPS]; /**< šířky skupin lišty z minulého snímku */
} st_VV_EDIT;

/** @brief Výchozí stav. */
static const st_VV_EDIT k_default = {VV_TOOL_POINT, VRAM_DRAW_PSET, {1, 0}, false, 0, 0, 0, 0, VV_DRAG_NONE, 0, 0, 0, 0, 0, 0, {0, 0, 0}, {0}};
/** @brief Stav kreslení. */
static st_VV_EDIT s_ed = k_default;
/** @brief Body tahu. */
static uint8_t s_mask[VRAM_DRAW_POINTS];
/** @brief Schránka okna. */
static st_VRAM_DRAW_CLIP s_clip;

/** @brief Popis tlačítka nástroje. */
typedef struct st_VV_TOOL_DEF {
    const char *id;   /**< ID prvku */
    const char *icon; /**< ikona */
    const char *fb;   /**< text místo ikony */
    const char *tip;  /**< bublina */
    const char *mark; /**< značka testu */
    ImGuiKey key;     /**< klávesa */
} st_VV_TOOL_DEF;

/** @brief Nástroje v pořadí en_VV_TOOL; klávesy společných nástrojů jako v okně PCG Editor. */
static const st_VV_TOOL_DEF k_tools[VV_TOOL_COUNT] = {
    {"##vv_tool_point", ICON_LC_MOUSE_POINTER, N_("Point"), N_("Select a pixel (P)"), "vv.tool_point", ImGuiKey_P},
    {"##vv_tool_select", ICON_LC_SQUARE_DASHED, N_("Select"), N_("Select a rectangle to copy, fill or clear (M); a click cancels it"), "vv.tool_select", ImGuiKey_M},
    {"##vv_tool_pencil", ICON_LC_PENCIL, N_("Draw"), N_("Pencil (B)"), "vv.tool_pencil", ImGuiKey_B},
    {"##vv_tool_eraser", ICON_LC_ERASER, N_("Erase"), N_("Eraser (E)"), "vv.tool_eraser", ImGuiKey_E},
    {"##vv_tool_fill", ICON_LC_PAINT_BUCKET, N_("Fill"), N_("Fill (G)"), "vv.tool_fill", ImGuiKey_G},
    {"##vv_tool_rect", ICON_LC_SQUARE, N_("Draw rectangle"), N_("Rectangle (U); hold Shift for a filled one"), "vv.tool_rect", ImGuiKey_U},
    {"##vv_tool_line", ICON_LC_SLASH, N_("Draw line"), N_("Line (L)"), "vv.tool_line", ImGuiKey_L},
    {"##vv_tool_pick", ICON_LC_PIPETTE, N_("Pick color"), N_("Color picker (I); Ctrl + click with another tool also picks"), "vv.tool_pick", ImGuiKey_I},
};

/** @brief Kódů barev v režimu obrázku. */
static int ed_codes(void)
{
    const int n = vram_view_mode_codes(vv_doc_dmd());
    return n < 2 ? 2 : (n > 16 ? 16 : n);
}

/** @brief Štětec s kódem @p code; roviny podle lišty okna. */
static st_VRAM_DRAW_BRUSH ed_brush(const st_VRAM_VIEW_OPTS *o, int code, int op)
{
    st_VRAM_DRAW_BRUSH b;
    b.code = (uint8_t)(code & (ed_codes() - 1));
    b.plane_mask = (uint8_t)(o->plane_mask & 0x0F);
    b.op = op;
    return b;
}

/** @brief Dá se do zapnutých rovin kreslit? Jinak to ohlásí stavový řádek. */
static bool ed_can_draw(const st_VRAM_VIEW_OPTS *o)
{
    if ((unsigned)o->plane_mask & vram_pic_mode_planes(vv_doc_dmd())) return true;
    vv_warn_message(_("All planes of this mode are off, nothing can be drawn."));
    return false;
}

/** @brief Obrázek z doby před tahem s použitou maskou. */
static void ed_preview(void)
{
    vram_draw_apply(vv_doc_edit_base(), s_mask, &s_ed.brush);
    vv_doc_edit_show();
}

/** @brief Dokončí tah jedním krokem undo. */
static void ed_commit(void)
{
    vv_doc_edit_end(k_tools[s_ed.drag_tool].fb);
    s_ed.drag = VV_DRAG_NONE;
}

/** @brief Obdélník, se kterým pracuje Fill a Clear: výběr, nebo celý obrázek. */
static void ed_area(int *x0, int *y0, int *x1, int *y1)
{
    *x0 = s_ed.sel ? s_ed.x0 : 0;
    *y0 = s_ed.sel ? s_ed.y0 : 0;
    *x1 = s_ed.sel ? s_ed.x1 : vram_draw_width(vv_doc_dmd()) - 1;
    *y1 = s_ed.sel ? s_ed.y1 : VRAM_SIM_CANVAS_H - 1;
}

/** @brief Vyplní výběr (nebo celý obrázek) kódem; roviny a způsob podle štětce. */
static void ed_area_fill(const st_VRAM_VIEW_OPTS *o, int code, int op, const char *label)
{
    if (!ed_can_draw(o)) return;
    int x0, y0, x1, y1;
    ed_area(&x0, &y0, &x1, &y1);
    const st_VRAM_DRAW_BRUSH b = ed_brush(o, code, op);
    memset(s_mask, 0, sizeof(s_mask));
    vram_draw_mask_rect(s_mask, vram_draw_width(vv_doc_dmd()), x0, y0, x1, y1, true);
    vv_doc_edit_begin();
    vram_draw_apply(vv_doc_edit_base(), s_mask, &b);
    vv_doc_edit_end(label);
}

/** @brief Zkopíruje výběr do schránky okna. */
static void ed_copy(void)
{
    if (!s_ed.sel) return;
    static st_VRAM_PIC pic;
    vv_doc_get(&pic);
    vram_draw_copy(&pic, s_ed.x0, s_ed.y0, s_ed.x1, s_ed.y1, &s_clip);
    char msg[96];
    snprintf(msg, sizeof(msg), _("Copied %d x %d"), s_clip.w, s_clip.h);
    vv_ok_message(msg);
}

/** @brief Vloží schránku na levý horní roh výběru (bez výběru do rohu obrázku) a vybere vložené. */
static void ed_paste(const st_VRAM_VIEW_OPTS *o)
{
    if (s_clip.w == 0 || !ed_can_draw(o)) return;
    const int x = s_ed.sel ? s_ed.x0 : 0, y = s_ed.sel ? s_ed.y0 : 0;
    const st_VRAM_DRAW_BRUSH b = ed_brush(o, 0, s_ed.op);
    vv_doc_edit_begin();
    vram_draw_paste(vv_doc_edit_base(), &s_clip, x, y, &b);
    vv_doc_edit_end(N_("Paste"));
    s_ed.sel = true;
    s_ed.x0 = x;
    s_ed.y0 = y;
    s_ed.x1 = ImMin(x + s_clip.w, vram_draw_width(vv_doc_dmd())) - 1;
    s_ed.y1 = ImMin(y + s_clip.h, VRAM_SIM_CANVAS_H) - 1;
}

/** @brief Undo nebo redo; výběr mimo plochu jiného režimu zruší. */
static void ed_undo(bool redo)
{
    const int dmd = vv_doc_dmd();
    if (vv_doc_undo(redo) && vram_draw_width(dmd) != vram_draw_width(vv_doc_dmd())) s_ed.sel = false;
}

void vv_edit_set_mode(int dmd)
{
    const int w = vram_draw_width(vv_doc_dmd());
    vv_doc_set_mode(dmd);
    if (vram_draw_width(vv_doc_dmd()) != w) s_ed.sel = false;
}

bool vv_edit_active(const st_VRAM_VIEW_OPTS *o)
{
    return vv_doc_open() && o->kind == VRAM_VIEW_SCREEN && !(vv_doc_dmd() & 0x08);
}

bool vv_edit_takes_mouse(const st_VRAM_VIEW_OPTS *o)
{
    return vv_edit_active(o) && (s_ed.tool != VV_TOOL_POINT || s_ed.drag != VV_DRAG_NONE);
}

/* ================================================================
 * Lišta
 * ================================================================ */

/** @brief Začne skupinu lišty; nevejde-li se podle minulé šířky za předchozí, jde na nový řádek. */
static void ed_group_begin(int index, float x_end)
{
    if (index > 0 && ImGui::GetItemRectMax().x + ui_px(UI_GROUP_GAP) + s_ed.group_w[index] <= x_end) ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    ImGui::BeginGroup();
}

/** @brief Ukončí skupinu a zapamatuje její šířku. */
static void ed_group_end(int index)
{
    ImGui::EndGroup();
    s_ed.group_w[index] = ImGui::GetItemRectSize().x;
}

/**
 * @brief Políčka kódů: levé tlačítko vybere barvu A, pravé barvu B; písmena A a B jsou v políčku.
 */
static void ed_colors(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_OPTS *o)
{
    static const char *const marks[16] = {"vv.code0", "vv.code1", "vv.code2",  "vv.code3",  "vv.code4",  "vv.code5",  "vv.code6",  "vv.code7",
                                          "vv.code8", "vv.code9", "vv.code10", "vv.code11", "vv.code12", "vv.code13", "vv.code14", "vv.code15"};
    const int dmd = vv_doc_dmd(), n = ed_codes();
    st_VRAM_SIM_PALETTE pal;
    uint8_t colors[VRAM_SIM_CODE_COUNT];
    uint32_t rgb[16];
    vram_view_palette(snap, o, dmd, &pal);
    vram_sim_code_colors((uint8_t)dmd, &pal, colors);
    vram_view_colors(snap, o, rgb);
    const float h = ui_px(UI_CONTROL_H), w = ui_px(22.0f), r = ui_px(UI_RADIUS_CONTROL);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < n; i++) {
        if (i) ImGui::SameLine(0.0f, ui_px(5.0f));
        const int igrb = colors[i] & 0x0F;
        const uint32_t c = rgb[o->palette == VRAM_VIEW_PAL_GRAY ? i : igrb];
        const ImVec2 p = ImGui::GetCursorScreenPos(), e(p.x + w, p.y + h);
        ImGui::PushID(i);
        ImGui::InvisibleButton("##vv_code", ImVec2(w, h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        ImGui::PopID();
        ui_test_mark(marks[i]);
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) s_ed.color[0] = i;
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) s_ed.color[1] = i;
        const bool a = (s_ed.color[0] & (n - 1)) == i, b = (s_ed.color[1] & (n - 1)) == i;
        const int cr = (int)(c >> 16 & 0xFF), cg = (int)(c >> 8 & 0xFF), cb = (int)(c & 0xFF);
        dl->AddRectFilled(p, e, IM_COL32(cr, cg, cb, 0xFF), r);
        dl->AddRect(p, e, ui_col(a || b ? UI_COL_ACCENT : UI_COL_BORDER_CONTROL), r, a || b ? ui_px(2.0f) : ui_border_px());
        if (a || b) {
            const char *t = a ? (b ? "AB" : "A") : "B";
            ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
            const ImVec2 ts = ImGui::CalcTextSize(t);
            const bool light = cr * 299 + cg * 587 + cb * 114 > 128000;
            dl->AddText(ImVec2(floorf(p.x + (w - ts.x) * 0.5f), floorf(p.y + (h - ts.y) * 0.5f)), light ? IM_COL32_BLACK : IM_COL32_WHITE, t);
            ImGui::PopFont();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
            char tip[192];
            snprintf(tip, sizeof(tip), _("Code %d, color 0x%X. Left click: color A (left mouse button). Right click: color B (right button)."), i, (unsigned)igrb);
            ui_tooltip_show(tip);
        }
    }
}

void vv_edit_toolbar(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_OPTS *o)
{
    const float x_end = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float gap = ui_px(UI_ROW_GAP);
    char tip[192];

    ed_group_begin(0, x_end);
    for (int i = 0; i < VV_TOOL_COUNT; i++) {
        if (i) ImGui::SameLine(0.0f, gap);
        bool on = s_ed.tool == i;
        if (ui_toolbar_icon_toggle(k_tools[i].id, k_tools[i].icon, _(k_tools[i].fb), &on, _(k_tools[i].tip))) s_ed.tool = i;
        ui_test_mark(k_tools[i].mark);
    }
    ed_group_end(0);

    ed_group_begin(1, x_end);
    ed_colors(snap, o);
    ed_group_end(1);

    ed_group_begin(2, x_end);
    const char *ops[VRAM_DRAW_OP_COUNT] = {"PSET", "EXOR", "OR", "RESET"};
    (void)vv_combo("##vv_op", _("Draw: %s"), ops, VRAM_DRAW_OP_COUNT, &s_ed.op);
    ui_test_mark("vv.op");
    ui_tooltip(_("How the color is written, as in the write modes of the machine: PSET sets the code, EXOR and OR combine it with the dot, RESET clears its bits. Only the planes that are on are written."));
    ed_group_end(2);

    ed_group_begin(3, x_end);
    if (ui_toolbar_icon_button("##vv_ed_copy", ICON_LC_COPY, _("Copy"), s_ed.sel, _("Copy the selected rectangle (Ctrl+C)"))) ed_copy();
    ui_test_mark("vv.ed_copy");
    ImGui::SameLine(0.0f, gap);
    if (ui_toolbar_icon_button("##vv_ed_paste", ICON_LC_CLIPBOARD_PASTE, _("Paste"), s_clip.w > 0,
                               _("Paste at the top left corner of the selection (Ctrl+V)")))
        ed_paste(o);
    ui_test_mark("vv.ed_paste");
    ImGui::SameLine(0.0f, gap);
    if (ui_toolbar_icon_button("##vv_ed_area", ICON_LC_PAINT_ROLLER, _("Fill"), true,
                               s_ed.sel ? _("Fill the selection with color A") : _("Fill the whole picture with color A")))
        ed_area_fill(o, s_ed.color[0], s_ed.op, N_("Fill"));
    ui_test_mark("vv.ed_area");
    ImGui::SameLine(0.0f, gap);
    if (ui_toolbar_icon_button("##vv_ed_clear", ICON_LC_TRASH_2, _("Clear"), true,
                               s_ed.sel ? _("Clear the selection in the planes that are on (Delete)")
                                        : _("Clear the whole picture in the planes that are on")))
        ed_area_fill(o, 0, VRAM_DRAW_PSET, N_("Clear"));
    ui_test_mark("vv.ed_clear");
    ImGui::SameLine(0.0f, gap);
    const char *ul = vv_doc_undo_label(false), *rl = vv_doc_undo_label(true);
    if (ul) snprintf(tip, sizeof(tip), _("Undo: %s (Ctrl+Z)"), _(ul));
    else snprintf(tip, sizeof(tip), "%s", _("Undo (Ctrl+Z)"));
    if (ui_toolbar_icon_button("##vv_ed_undo", ICON_LC_UNDO_2, _("Undo"), ul != NULL, tip)) ed_undo(false);
    ui_test_mark("vv.ed_undo");
    ImGui::SameLine(0.0f, gap);
    if (rl) snprintf(tip, sizeof(tip), _("Redo: %s (Ctrl+Y)"), _(rl));
    else snprintf(tip, sizeof(tip), "%s", _("Redo (Ctrl+Y)"));
    if (ui_toolbar_icon_button("##vv_ed_redo", ICON_LC_REDO_2, _("Redo"), rl != NULL, tip)) ed_undo(true);
    ui_test_mark("vv.ed_redo");
    ed_group_end(3);
    ui_gap(4.0f);
}

/* ================================================================
 * Klávesy a myš
 * ================================================================ */

/** @brief Stisk klávesy, kterou pak už nikdo další nedostane. */
static bool ed_key(ImGuiKey k)
{
    if (!ImGui::IsKeyPressed(k, false)) return false;
    ui_window_key_consume(k);
    return true;
}

void vv_edit_keys(const st_VRAM_VIEW_OPTS *o)
{
    const ImGuiIO &io = ImGui::GetIO();
    if (s_ed.drag != VV_DRAG_NONE || ImGui::IsAnyItemActive() || io.WantTextInput || ui_popup_was_open_last_frame() || io.KeyAlt) return;
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
    if (io.KeyCtrl) {
        if (ed_key(ImGuiKey_Z)) ed_undo(io.KeyShift);
        else if (io.KeyShift) return;
        else if (ed_key(ImGuiKey_Y)) ed_undo(true);
        else if (!vv_edit_active(o)) return;
        else if (ed_key(ImGuiKey_C)) ed_copy();
        else if (ed_key(ImGuiKey_V)) ed_paste(o);
        return;
    }
    if (!vv_edit_active(o)) return;
    for (int i = 0; i < 10; i++) {
        const bool top = ed_key((ImGuiKey)(ImGuiKey_0 + i)), pad = ed_key((ImGuiKey)(ImGuiKey_Keypad0 + i));
        if ((top || pad) && i < ed_codes()) s_ed.color[io.KeyShift ? 1 : 0] = i;
    }
    if (io.KeyShift) return;
    for (int i = 0; i < VV_TOOL_COUNT; i++)
        if (ed_key(k_tools[i].key)) s_ed.tool = i;
    if (ed_key(ImGuiKey_X)) {
        const int t = s_ed.color[0];
        s_ed.color[0] = s_ed.color[1];
        s_ed.color[1] = t;
    }
    /* bez výběru by Delete smazal celý obrázek; na to je tlačítko */
    if (s_ed.sel && ed_key(ImGuiKey_Delete)) ed_area_fill(o, 0, VRAM_DRAW_PSET, N_("Clear"));
}

/** @brief Průběh tahu nebo tvaru do bodu (x, y). */
static void ed_drag_draw(int x, int y)
{
    const int w = vram_draw_width(vv_doc_dmd());
    if (s_ed.drag_tool == VV_TOOL_PENCIL || s_ed.drag_tool == VV_TOOL_ERASER) {
        if (x == s_ed.lx && y == s_ed.ly) return;
        vram_draw_mask_line(s_mask, w, s_ed.lx, s_ed.ly, x, y);
    } else {
        memset(s_mask, 0, sizeof(s_mask));
        if (s_ed.drag_tool == VV_TOOL_RECT) vram_draw_mask_rect(s_mask, w, s_ed.ax, s_ed.ay, x, y, ImGui::GetIO().KeyShift);
        else vram_draw_mask_line(s_mask, w, s_ed.ax, s_ed.ay, x, y);
    }
    s_ed.lx = x;
    s_ed.ly = y;
    ed_preview();
}

/** @brief Výběr mezi začátkem tahu a bodem (x, y), oříznutý plochou; tah bez pohybu výběr zruší. */
static void ed_drag_select(int x, int y)
{
    const int w = vram_draw_width(vv_doc_dmd());
    x = ImClamp(x, 0, w - 1);
    y = ImClamp(y, 0, VRAM_SIM_CANVAS_H - 1);
    s_ed.sel = x != s_ed.ax || y != s_ed.ay;
    s_ed.x0 = ImMin(s_ed.ax, x);
    s_ed.x1 = ImMax(s_ed.ax, x);
    s_ed.y0 = ImMin(s_ed.ay, y);
    s_ed.y1 = ImMax(s_ed.ay, y);
}

void vv_edit_mouse(const st_VRAM_VIEW_OPTS *o, const st_VV_EDIT_MAP *m, bool hovered)
{
    const ImGuiIO &io = ImGui::GetIO();
    int x = s_ed.lx, y = s_ed.ly;
    if (ImGui::IsMousePosValid()) {
        x = (int)ImClamp(floorf((io.MousePos.x - m->o.x) / m->dx), (float)-VV_EDIT_REACH, (float)VV_EDIT_REACH);
        y = (int)ImClamp(floorf((io.MousePos.y - m->o.y) / m->dy), (float)-VV_EDIT_REACH, (float)VV_EDIT_REACH);
    }
    const bool down = ImGui::IsMouseDown(s_ed.button);
    switch (s_ed.drag) {
        case VV_DRAG_WAIT:
            if (!down) s_ed.drag = VV_DRAG_NONE;
            return;
        case VV_DRAG_SELECT:
            ed_drag_select(x, y);
            if (!down) s_ed.drag = VV_DRAG_NONE;
            return;
        case VV_DRAG_DRAW:
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                vv_doc_edit_cancel(); /* Esc tah zruší, okno se nezavře */
                s_ed.drag = VV_DRAG_WAIT;
                return;
            }
            ed_drag_draw(x, y);
            if (!down) ed_commit();
            return;
        default:
            break;
    }

    if (!hovered) return;
    const int button = ImGui::IsMouseClicked(ImGuiMouseButton_Left) ? 0 : (ImGui::IsMouseClicked(ImGuiMouseButton_Right) ? 1 : -1);
    if (button < 0) return;
    static st_VRAM_PIC pic;
    vv_doc_get(&pic);
    const int here = vram_draw_code(&pic, x, y);
    if (here < 0) return;
    s_ed.button = button;
    s_ed.ax = s_ed.lx = x;
    s_ed.ay = s_ed.ly = y;
    if (s_ed.tool == VV_TOOL_PICK || io.KeyCtrl) {
        s_ed.color[button] = here;
        return;
    }
    if (s_ed.tool == VV_TOOL_SELECT) {
        s_ed.drag = VV_DRAG_SELECT;
        ed_drag_select(x, y);
        return;
    }
    if (!ed_can_draw(o)) return;
    const bool erase = s_ed.tool == VV_TOOL_ERASER;
    s_ed.brush = ed_brush(o, erase ? 0 : s_ed.color[button], erase ? (int)VRAM_DRAW_PSET : s_ed.op);
    s_ed.drag_tool = s_ed.tool;
    memset(s_mask, 0, sizeof(s_mask));
    vv_doc_edit_begin();
    if (s_ed.tool == VV_TOOL_FILL) {
        vram_draw_mask_fill(s_mask, &pic, x, y);
        ed_preview();
        ed_commit();
        return;
    }
    s_mask[y * vram_draw_width(pic.dmd) + x] = 1;
    s_ed.drag = VV_DRAG_DRAW;
    ed_preview();
}

void vv_edit_draw(ImDrawList *dl, const st_VV_EDIT_MAP *m)
{
    if (!s_ed.sel) return;
    const ImVec2 a(m->o.x + (float)s_ed.x0 * m->dx, m->o.y + (float)s_ed.y0 * m->dy);
    const ImVec2 b(m->o.x + (float)(s_ed.x1 + 1) * m->dx, m->o.y + (float)(s_ed.y1 + 1) * m->dy);
    dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), IM_COL32_BLACK, 0.0f, 3.0f);
    dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_ACCENT), 0.0f, 1.0f);
}

void vv_edit_finish(void)
{
    if (s_ed.drag == VV_DRAG_DRAW) ed_commit();
    s_ed.drag = VV_DRAG_NONE;
}

void vv_edit_reset(void)
{
    if (s_ed.drag == VV_DRAG_DRAW) vv_doc_edit_cancel();
    s_ed.drag = VV_DRAG_NONE;
    s_ed.sel = false;
}

const char *vv_edit_hint(void)
{
    switch (s_ed.tool) {
        case VV_TOOL_POINT: return _("Point at the picture, or click to select a pixel.");
        case VV_TOOL_SELECT: return _("Drag to select a rectangle, click to cancel it.");
        case VV_TOOL_ERASER: return _("Drag to erase.");
        case VV_TOOL_PICK: return _("Left click picks color A, right click color B.");
        default: return _("Left button draws with color A, right with color B.");
    }
}

void vv_edit_set_tool(int tool)
{
    s_ed.tool = ImClamp(tool, 0, VV_TOOL_COUNT - 1);
}

#ifdef MZTEST_HEADLESS
void vv_edit_test_reset(void)
{
    s_ed = k_default;
    s_clip.w = s_clip.h = 0;
}
#endif

#endif /* MZ-800 s debuggerem nebo testy */
