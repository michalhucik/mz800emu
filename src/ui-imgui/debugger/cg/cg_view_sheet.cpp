/**
 * @file   cg_view_sheet.cpp
 * @brief  Tělo okna Character Generator: arch znaků (textura, zoom, mřížka, hlavičky, výběr, zvýraznění, klávesy).
 *
 * Arch se kreslí z bufferu RGBA modulu cg_glyph.c jako jedna textura OpenGL (filtr
 * GL_NEAREST), přegenerovaná jen při změně otisku (data zdroje, pořadí bitů, rozvržení, barvy).
 * Mřížka, zvýraznění, výběr a hlavičky os se kreslí přes ImDrawList nad texturou. Zoom je
 * v celých bodech obrazovky na bod znaku, nezávisle na měřítku UI.
 *
 * V testech (MZTEST_HEADLESS) se textura nevytváří (bez kontextu GL); arch je jen vyhrazená
 * plocha s obsluhou myši.
 *
 * Celý obsah souboru je pod `#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)`.
 *
 * @par Vlákna
 * Jen UI vlákno.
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
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "mzarch/mzarch_config.h"

#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef MZTEST_HEADLESS
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#endif

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"
#include "ui-imgui/debugger/cg/cg_view_internal.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/**
 * @brief Buffer RGBA archu: nejvíc CG_SHEET_MAX_CELLS pozic po 8 x 8 bodech po 4 bajtech (asi 160 KB).
 *
 * Velikost je mez z modulu cg_glyph (počet pozic platného rozvržení); před vykreslením se
 * rozvržení proti ní ověří.
 */
static uint8_t s_rgba[CG_SHEET_MAX_CELLS * 64u * 4u];

/* ================================================================
 * Textura
 * ================================================================ */

void cv_tex_upload(st_CV_TEX *t, const uint8_t *rgba, unsigned w, unsigned h)
{
#ifdef MZTEST_HEADLESS
    (void)t;
    (void)rgba;
    (void)w;
    (void)h;
#else
    if (t->failed) return;
    GLuint tex = (GLuint)t->tex;
    if (tex && (t->w != w || t->h != h)) {
        glDeleteTextures(1, &tex);
        tex = 0;
        t->tex = 0;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (!tex) {
        glGenTextures(1, &tex);
        if (!tex) {
            t->failed = true;
            return;
        }
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        glBindTexture(GL_TEXTURE_2D, 0);
        t->tex = (unsigned)tex;
        t->w = w;
        t->h = h;
    } else {
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
#endif
}

void cv_tex_release(st_CV_TEX *t)
{
#ifndef MZTEST_HEADLESS
    if (t->tex) {
        GLuint tex = (GLuint)t->tex;
        glDeleteTextures(1, &tex);
    }
#endif
    t->tex = 0;
    t->w = t->h = 0;
    t->failed = false;
}

uint32_t cv_fnv1a(uint32_t h, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

void cv_colors(const st_CG_SNAPSHOT *snap, uint8_t ink[4], uint8_t paper[4])
{
    const st_CG_VIEW_UI *v = cv_ui();
    cg_glyph_color_rgba(snap->color_rgb, (unsigned)v->opts.ink, ink);
    cg_glyph_color_rgba(snap->color_rgb, (unsigned)v->opts.paper, paper);
}

/**
 * @brief Přegeneruje texturu archu, když se změnil otisk obsahu.
 * @param snap Snímek (barvy).
 * @param f    Sada.
 * @param s    Platné rozvržení.
 * @return false = rozvržení přesahuje buffer (pojistka; arch se nekreslí).
 */
static bool cv_sheet_update(const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s)
{
    st_CG_VIEW_UI *v = cv_ui();
    const unsigned cols = cg_sheet_cols(s), rows = cg_sheet_rows(s);
    if (cols * rows > CG_SHEET_MAX_CELLS || cols * 8u > CG_SHEET_MAX_PX || rows * 8u > CG_SHEET_MAX_PX) return false;
    uint8_t ink[4], paper[4];
    cv_colors(snap, ink, paper);
    const ImU32 pc = ui_col(UI_COL_PANEL);
    const uint8_t empty[4] = {(uint8_t)((pc >> IM_COL32_R_SHIFT) & 0xFF), (uint8_t)((pc >> IM_COL32_G_SHIFT) & 0xFF),
                              (uint8_t)((pc >> IM_COL32_B_SHIFT) & 0xFF), 0xFF};
    uint32_t h = 2166136261u;
    h = cv_fnv1a(h, f->data, (size_t)f->chars * CG_CHAR_BYTES);
    h = cv_fnv1a(h, &f->order, sizeof(f->order));
    h = cv_fnv1a(h, s, sizeof(*s));
    h = cv_fnv1a(h, ink, 4);
    h = cv_fnv1a(h, paper, 4);
    h = cv_fnv1a(h, empty, 4);
    if (v->sheet_valid && h == v->sheet_hash && (v->tex.tex || v->tex.failed)) return true;
    cg_sheet_render(f, s, ink, paper, empty, s_rgba, (size_t)cols * 32u);
    cv_tex_upload(&v->tex, s_rgba, cols * 8u, rows * 8u);
    v->sheet_hash = h;
    v->sheet_valid = true;
    return true;
}

/* ================================================================
 * Výběr, klávesy, zoom
 * ================================================================ */

/**
 * @brief Klávesy archu: šipky (se Shift rozšíření), Home / End, PgUp / PgDn, F (Freeze), Ctrl+C (Copy bytes a kopie znaků do
 *        schránky okna), Ctrl+G (pole Character), Enter (pohled Canvas).
 *
 * U surového zdroje navíc Ctrl+Left / Ctrl+Right posun o bajt, Ctrl+Up / Ctrl+Down o řádek archu
 * (`šířka * 8` bajtů), Ctrl+PgUp / Ctrl+PgDn o celý arch (počet znaků * 8); posun se ořízne do regionu.
 *
 * Volá se jen při fokusu archu. Navigační klávesy si arch přivlastní (SetKeyOwner), aby jimi
 * navigace ImGui nepřesouvala fokus. Klávesy s Alt okno nevyřizuje (globální zkratky).
 * Vyřízené klávesy F, C a G se zamknou (ui_window_key_consume()).
 *
 * @param snap  Snímek (Copy bytes).
 * @param s     Rozvržení.
 * @param cols  Sloupce archu.
 * @param rows  Řádky archu.
 * @param owner ID plochy archu (vlastník kláves).
 */
static void cv_sheet_keys(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, unsigned cols, unsigned rows, ImGuiID owner)
{
    static const ImGuiKey k_nav[] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow,
                                     ImGuiKey_Home,      ImGuiKey_End,        ImGuiKey_PageUp,  ImGuiKey_PageDown};
    st_CG_VIEW_UI *v = cv_ui();
    for (ImGuiKey k : k_nav) ImGui::SetKeyOwner(k, owner);
    if (ui_popup_was_open_last_frame()) return;
    const ImGuiIO &io = ImGui::GetIO();
    if (io.KeyAlt) return;

    int c = (int)v->cur_c;
    int r = (int)v->cur_r;
    const int page = (int)v->visible_rows;
    bool moved = false;
    if (!io.KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, owner)) { c--; moved = true; }
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, owner)) { c++; moved = true; }
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, owner)) { r--; moved = true; }
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, owner)) { r++; moved = true; }
        if (ImGui::IsKeyPressed(ImGuiKey_Home, ImGuiInputFlags_None, owner)) { c = 0; moved = true; }
        if (ImGui::IsKeyPressed(ImGuiKey_End, ImGuiInputFlags_None, owner)) { c = (int)cols - 1; moved = true; }
        if (ImGui::IsKeyPressed(ImGuiKey_PageUp, ImGuiInputFlags_Repeat, owner)) { r -= page; moved = true; }
        if (ImGui::IsKeyPressed(ImGuiKey_PageDown, ImGuiInputFlags_Repeat, owner)) { r += page; moved = true; }
    }
    if (io.KeyCtrl && v->opts.source == CG_SOURCE_RAW) {
        /* surový zdroj: posun po bajtu, po řádku archu a po celém archu (oříznuto do regionu) */
        const long row = (long)s->width * (long)CG_CHAR_BYTES;
        const long page = (long)(s->sets * s->per_set) * (long)CG_CHAR_BYTES;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, owner)) cv_raw_shift(snap, -1);
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, owner)) cv_raw_shift(snap, 1);
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, owner)) cv_raw_shift(snap, -row);
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, owner)) cv_raw_shift(snap, row);
        if (ImGui::IsKeyPressed(ImGuiKey_PageUp, ImGuiInputFlags_Repeat, owner)) cv_raw_shift(snap, -page);
        if (ImGui::IsKeyPressed(ImGuiKey_PageDown, ImGuiInputFlags_Repeat, owner)) cv_raw_shift(snap, page);
    }
    if (moved) {
        if (c < 0) c = 0;
        if (c > (int)cols - 1) c = (int)cols - 1;
        if (r < 0) r = 0;
        if (r > (int)rows - 1) r = (int)rows - 1;
        v->cur_c = (unsigned)c;
        v->cur_r = (unsigned)r;
        if (!io.KeyShift) {
            v->anc_c = v->cur_c;
            v->anc_r = v->cur_r;
        }
        v->scroll_req = true;
    }
    if (!io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        v->frozen = !v->frozen;
        ui_window_key_consume(ImGuiKey_F);
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
        /* text bajtů do schránky systému a znaky výběru do schránky okna (vložení Ctrl+V) */
        cv_copy_bytes(snap, s);
        cv_edit_copy(snap, s);
        ui_window_key_consume(ImGuiKey_C);
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_G, false)) {
        v->focus_char_field = true;
        ui_window_key_consume(ImGuiKey_G);
    }
    if (!io.KeyCtrl && !io.KeyShift && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) {
        /* Enter: výběr na plátno (pohled Canvas) */
        v->opts.view = CG_VIEW_CANVAS;
        ui_window_key_consume(ImGuiKey_Enter);
        ui_window_key_consume(ImGuiKey_KeypadEnter);
    }
}

int cv_fit_zoom(int opt_zoom, float avail_w, float avail_h, unsigned w_px, unsigned h_px)
{
    if (opt_zoom != CG_VIEW_ZOOM_FIT && opt_zoom != CG_VIEW_ZOOM_FIT_WIDTH) return opt_zoom;
    const float fx = avail_w / (float)(w_px ? w_px : 1u);
    const float fy = avail_h / (float)(h_px ? h_px : 1u);
    int zoom = (int)floorf((opt_zoom == CG_VIEW_ZOOM_FIT_WIDTH || fx < fy) ? fx : fy);
    if (zoom < 1) zoom = 1;
    if (zoom > CG_FIT_ZOOM_MAX) zoom = CG_FIT_ZOOM_MAX;
    return zoom;
}

void cv_wheel_zoom(int zoom, bool hovered, ImGuiID hit_id, ImVec2 origin, float unit, int *opt_zoom, st_CV_ZOOM_ANCHOR *za)
{
    ImGuiIO &io = ImGui::GetIO();
    ImGuiWindow *win = ImGui::GetCurrentWindow();
    if (za->pending) {
        const float sx0 = origin.x - win->Pos.x + win->Scroll.x;
        const float sy0 = origin.y - win->Pos.y + win->Scroll.y;
        ImGui::SetScrollX(sx0 + za->u * unit - za->vx);
        ImGui::SetScrollY(sy0 + za->v * unit - za->vy);
        za->pending = false;
    }
    if (!hovered || !io.KeyCtrl) return;
    ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, hit_id);
    ImGui::SetKeyOwner(ImGuiKey_MouseWheelX, hit_id);
    if (io.MouseWheel == 0.0f) return;
    int nz = zoom;
    if (io.MouseWheel > 0.0f) {
        if (zoom < CG_VIEW_ZOOM_MAX) nz = zoom + 1;
    } else {
        nz = zoom - 1;
        if (nz > CG_VIEW_ZOOM_MAX) nz = CG_VIEW_ZOOM_MAX;
        if (nz < 1) nz = 1;
    }
    if (nz != zoom && nz != *opt_zoom) {
        const ImVec2 m = io.MousePos;
        *opt_zoom = nz;
        za->pending = true;
        za->u = (m.x - origin.x) / unit;
        za->v = (m.y - origin.y) / unit;
        za->vx = m.x - win->Pos.x;
        za->vy = m.y - win->Pos.y;
    }
}

/* ================================================================
 * Hlavičky a bublina
 * ================================================================ */

/**
 * @brief Text hlavičky řádku archu: kód prvního znaku řádku (u sad vedle sebe kód sady 1); u surového zdroje offset
 *        prvního znaku řádku v regionu ("0x1200").
 * @param src  Zdroj.
 * @param s    Rozvržení.
 * @param row  Řádek archu.
 * @param[out] buf  Výstup; prázdný = řádek bez znaku.
 * @param size Velikost výstupu.
 */
static void cv_row_label(const st_CG_SOURCE_INFO *src, const st_CG_SHEET *s, unsigned row, char *buf, size_t size)
{
    buf[0] = 0;
    const unsigned cols = (s->place == CG_SETS_SIDE) ? s->width : cg_sheet_cols(s);
    for (unsigned c = 0; c < cols; c++) {
        const int ch = cg_sheet_char_at(s, c, row);
        if (ch >= 0) {
            if (cv_ui()->opts.source == CG_SOURCE_RAW) {
                snprintf(buf, size, "0x%04X", (unsigned)(src->region_offset + (uint32_t)ch * CG_CHAR_BYTES));
            } else {
                cv_code_text(src, s, (unsigned)ch, buf, size);
            }
            return;
        }
    }
}

/**
 * @brief Bublina nad znakem (hned, volá se jen při myši nad archem): kód (se sadou), ASCII (když převod
 *        existuje; u surového zdroje ne), offset v regionu zdroje, adresa na sběrnici (když ji zdroj má),
 *        počet buněk obrazovky se znakem (jen když je použití k dispozici a nenulové).
 * @param snap Snímek (použití znaků obrazovky).
 * @param src  Zdroj.
 * @param s    Rozvržení.
 * @param ch   Index znaku.
 */
static void cv_char_tooltip(const st_CG_SNAPSHOT *snap, const st_CG_SOURCE_INFO *src, const st_CG_SHEET *s, unsigned ch)
{
    char line1[64];
    const unsigned per_set = s->per_set ? s->per_set : 1u;
    unsigned code = ch;
    if (s->sets == 2) {
        code = src->first_code + ch % per_set;
        snprintf(line1, sizeof(line1), _("Set %u   0x%02X (%u)"), ch / per_set + 1u, code, code);
    } else {
        snprintf(line1, sizeof(line1), "0x%03X (%u)", ch, ch);
    }
    char ascii[48];
    ascii[0] = 0;
    const int a = (cv_ui()->opts.source != CG_SOURCE_RAW && code <= 0xFFu) ? cv_ascii_of(code, cv_ui()->opts.ascii_jp != 0) : -1;
    if (a >= 0x21 && a <= 0x7E) snprintf(ascii, sizeof(ascii), _("ASCII 0x%02X '%c'"), (unsigned)a, (char)a);
    else if (a >= 0) snprintf(ascii, sizeof(ascii), _("ASCII 0x%02X"), (unsigned)a);
    char line2[48];
    snprintf(line2, sizeof(line2), _("Offset 0x%04X"), (unsigned)(src->region_offset + ch * CG_CHAR_BYTES));
    char line3[48];
    line3[0] = 0;
    if (src->bus_base != 0xFFFFFFFFu) snprintf(line3, sizeof(line3), _("Address 0x%04X"), (unsigned)(src->bus_base + ch * CG_CHAR_BYTES));
    char line4[48];
    line4[0] = 0;
    const int use = cv_screen_char_use(snap, s, ch);
    if (use > 0) snprintf(line4, sizeof(line4), _("On screen: %d"), use);
    /* o zobrazení rozhoduje volající (myš nad plochou archu), proto bublina hned */
    char tip[320];
    int n = snprintf(tip, sizeof(tip), "%s", line1);
    if (ascii[0] && n > 0 && (size_t)n < sizeof(tip)) n += snprintf(tip + n, sizeof(tip) - (size_t)n, "\n%s", ascii);
    if (n > 0 && (size_t)n < sizeof(tip)) n += snprintf(tip + n, sizeof(tip) - (size_t)n, "\n%s", line2);
    if (line3[0] && n > 0 && (size_t)n < sizeof(tip)) n += snprintf(tip + n, sizeof(tip) - (size_t)n, "\n%s", line3);
    if (line4[0] && n > 0 && (size_t)n < sizeof(tip)) snprintf(tip + n, sizeof(tip) - (size_t)n, "\n%s", line4);
    ui_tooltip_show(tip);
#ifdef MZTEST_HEADLESS
    snprintf(cv_test()->tip_code, sizeof(cv_test()->tip_code), "%s", line1);
#endif
}

/* ================================================================
 * Arch
 * ================================================================ */

void cv_sheet(const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s, ImVec2 size)
{
    st_CG_VIEW_UI *v = cv_ui();
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    const unsigned cols = cg_sheet_cols(s), rows = cg_sheet_rows(s);

    /* výběr do archu (rozvržení se mohlo změnit) */
    if (v->anc_c >= cols) v->anc_c = cols - 1;
    if (v->cur_c >= cols) v->cur_c = cols - 1;
    if (v->anc_r >= rows) v->anc_r = rows - 1;
    if (v->cur_r >= rows) v->cur_r = rows - 1;

    /* hlavičky písmem mono, nejméně 12 logických bodů */
    const float hdr_font = UI_FONT_SMALL > 12.0f ? UI_FONT_SMALL : 12.0f;
    ImGui::PushFont(ui_font_mono(), hdr_font);
    const float hdr_w = ceilf(ImGui::CalcTextSize(v->opts.source == CG_SOURCE_RAW ? "0x00000" : "2:FF").x) + ui_px(12.0f);
    const float hdr_h = ceilf(ImGui::GetFontSize()) + ui_px(8.0f);
    ImGui::PopFont();
    const float pad = ui_px(CG_SHEET_PAD);
    const float sb = ImGui::GetStyle().ScrollbarSize;

    /* zoom: celé body obrazovky na bod znaku, nezávisle na měřítku UI; Fit width má svislý posuvník započtený */
    const int zoom = cv_fit_zoom(v->opts.zoom, size.x - hdr_w - 2.0f * pad - sb, size.y - hdr_h - 2.0f * pad - sb, cols * 8u, rows * 8u);
    const float cell = (float)(zoom * 8);
    v->zoom_px = zoom;
    const bool tex_ok = cv_sheet_update(snap, f, s);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0x00, 0x00, 0x00, 0xFF));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    const bool visible = ImGui::BeginChild("##cg_sheet", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PopStyleColor(2);
    bool dim = false;
    unsigned n_dimmed = 0;
    if (visible) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 smin(floorf(origin.x + hdr_w), floorf(origin.y + hdr_h));
        const ImVec2 ssz((float)cols * cell, (float)rows * cell);
        const ImVec2 smax(smin.x + ssz.x, smin.y + ssz.y);

        /* obsluha myši: plocha archu jako neviditelné tlačítko (funguje i bez textury) */
        ImGui::SetCursorScreenPos(smin);
        ImGui::InvisibleButton("##cg_sheet_hit", ssz);
        ui_test_mark("cg.sheet");
        const ImGuiID hit_id = ImGui::GetItemID();
        const bool hit_hovered = ImGui::IsItemHovered();
        const ImVec2 m = ImGui::GetIO().MousePos;
        float fc = floorf((m.x - smin.x) / cell);
        float fr = floorf((m.y - smin.y) / cell);
        if (fc < 0.0f) fc = 0.0f;
        if (fr < 0.0f) fr = 0.0f;
        if (fc > (float)(cols - 1)) fc = (float)(cols - 1);
        if (fr > (float)(rows - 1)) fr = (float)(rows - 1);
        const unsigned mc = (unsigned)fc;
        const unsigned mr = (unsigned)fr;
        /* výběr pozicí myši jen při stisku a tažení myší (aktivace z klávesnice by vybrala znak pod myší) */
        const bool mouse_l = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (ImGui::IsItemActivated() && mouse_l) {
            if (!ImGui::GetIO().KeyShift) {
                v->anc_c = mc;
                v->anc_r = mr;
            }
            v->cur_c = mc;
            v->cur_r = mr;
        } else if (ImGui::IsItemActive() && mouse_l) {
            v->cur_c = mc;
            v->cur_r = mr;
        }
        v->hover = -1;
        if (hit_hovered) {
            v->hover = cg_sheet_char_at(s, mc, mr);
            v->hover_c = mc;
            v->hover_r = mr;
            /* dvojklik na znak: výběr na plátno (pohled Canvas) */
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && v->hover >= 0) v->opts.view = CG_VIEW_CANVAS;
        }

        cv_wheel_zoom(zoom, hit_hovered, hit_id, smin, cell, &v->opts.zoom, &v->sheet_anchor);

        /* kolik řádků archu je vidět (krok PgUp / PgDn) */
        {
            const float vis_h = ImGui::GetCurrentWindow()->InnerClipRect.GetHeight() - hdr_h;
            const int vr = (int)floorf(vis_h / cell);
            v->visible_rows = vr > 1 ? (unsigned)vr : 1u;
        }

        if (ImGui::GetFocusID() == hit_id && ImGui::IsWindowFocused()) cv_sheet_keys(snap, s, cols, rows, hit_id);

        if (tex_ok && v->tex.tex) {
            ui_draw_sampler_nearest_begin(dl);
            dl->AddImage((ImTextureID)(intptr_t)v->tex.tex, smin, smax);
            ui_draw_sampler_nearest_end(dl);
        }

        /* zvýraznění Differs from reference a Used on screen: netlumený zůstane jen znak, který splní všechny
         * zapnuté podmínky; podmínka, která nemá co ukázat (0 odlišných, 0 použitých znaků, zdroj bez
         * protějšku v CG-ROM, použití není k dispozici), se nepočítá */
        const bool dim_diff = v->opts.hl_differs && cv_ref(snap, NULL) && v->n_differs > 0;
        const bool dim_used = v->opts.hl_used && v->use_avail && v->n_used > 0;
        dim = dim_diff || dim_used;
        const float tri = (float)(zoom * 3 < 4 ? 4 : zoom * 3);
        for (unsigned r = 0; r < rows; r++) {
            for (unsigned c = 0; c < cols; c++) {
                const int ch = cg_sheet_char_at(s, c, r);
                if (ch < 0) continue;
                const ImVec2 a(smin.x + (float)c * cell, smin.y + (float)r * cell);
                const bool keep = (!dim_diff || (v->flags[ch] & CG_F_DIFFERS)) && (!dim_used || (v->flags[ch] & CG_F_USED));
                if (dim && !keep) {
                    dl->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), IM_COL32(0x00, 0x00, 0x00, CG_DIM_ALPHA));
                    n_dimmed++;
                }
                if (v->opts.hl_changed && v->changed_hold[ch] > 0) {
                    /* značka změny: jantarový trojúhelník s černým okrajem v pravém horním rohu */
                    const float x1 = a.x + cell;
                    const ImVec2 p0(x1 - tri, a.y), p1(x1, a.y), p2(x1, a.y + tri);
                    dl->AddTriangleFilled(p0, p1, p2, ui_col(UI_COL_AMBER));
                    dl->AddTriangle(p0, p1, p2, IM_COL32(0x00, 0x00, 0x00, 0xFF), 1.0f);
                }
            }
        }

        /* mřížka od 2x: tenká linka mezi znaky */
        if (zoom >= 2 && v->opts.grid) {
            const ImU32 thin = ui_col(UI_COL_RAISED);
            for (unsigned c = 1; c < cols; c++) {
                const float x = smin.x + (float)c * cell + 0.5f;
                dl->AddLine(ImVec2(x, smin.y), ImVec2(x, smax.y), thin);
            }
            for (unsigned r = 1; r < rows; r++) {
                const float y = smin.y + (float)r * cell + 0.5f;
                dl->AddLine(ImVec2(smin.x, y), ImVec2(smax.x, y), thin);
            }
        }
        /* mezi sadami vždy silnější linka (i při vypnuté mřížce) */
        if (s->sets == 2) {
            const ImU32 strong = ui_col(UI_COL_BORDER_STRONG);
            if (s->place == CG_SETS_SIDE) {
                const float x = smin.x + (float)s->width * cell;
                dl->AddLine(ImVec2(x, smin.y), ImVec2(x, smax.y), strong, 2.0f);
            } else {
                const float y = smin.y + (float)(rows / 2u) * cell;
                dl->AddLine(ImVec2(smin.x, y), ImVec2(smax.x, y), strong, 2.0f);
            }
        }

        /* výběr: obrys 2 px akcentní barvou s černou linkou 1 px z obou stran */
        {
            unsigned c0, r0, c1, r1;
            cv_sel_rect(&c0, &r0, &c1, &r1);
            const ImVec2 a(smin.x + (float)c0 * cell, smin.y + (float)r0 * cell);
            const ImVec2 b(smin.x + (float)(c1 + 1) * cell, smin.y + (float)(r1 + 1) * cell);
            const ImU32 black = IM_COL32(0x00, 0x00, 0x00, 0xFF);
            dl->AddRect(ImVec2(a.x - 2.5f, a.y - 2.5f), ImVec2(b.x + 2.5f, b.y + 2.5f), black, 0.0f, 1.0f);
            dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_ACCENT), 0.0f, 2.0f);
            dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), black, 0.0f, 1.0f);
        }

        /* hlavičky os: roh "Hex", pořadí v řádku (každý čtvrtý sloupec, u sad vedle sebe pro každou sadu), kódy řádků */
        ImGui::PushFont(ui_font_mono(), hdr_font);
        const ImU32 hdr_col = ui_col(UI_COL_TEXT_SECONDARY);
        const float fh = ImGui::GetFontSize();
        dl->AddText(ImVec2(origin.x, origin.y + floorf((hdr_h - fh) * 0.5f)), hdr_col, _("Hex"));
        for (unsigned c = 0; c < cols; c++) {
            const unsigned in_set = c % s->width;
            if (in_set % 4u) continue;
            char t[12];
            snprintf(t, sizeof(t), "+%02X", in_set);
            dl->AddText(ImVec2(smin.x + (float)c * cell, origin.y + floorf((hdr_h - fh) * 0.5f)), hdr_col, t);
        }
        const unsigned row_step = (zoom >= 2) ? 1u : 4u;
        for (unsigned r = 0; r < rows; r += row_step) {
            char t[16];
            cv_row_label(src, s, r, t, sizeof(t));
            if (!t[0]) continue;
            dl->AddText(ImVec2(origin.x, smin.y + (float)r * cell + floorf((cell - fh) * 0.5f)), hdr_col, t);
        }
        ImGui::PopFont();

        /* okraj pod a vpravo od archu */
        ImGui::SetCursorScreenPos(smax);
        ImGui::Dummy(ImVec2(pad, pad));

        /* odrolování ke kurzoru výběru, když není celý vidět */
        if (v->scroll_req) {
            ImGuiWindow *win = ImGui::GetCurrentWindow();
            const ImVec2 a(smin.x + (float)v->cur_c * cell, smin.y + (float)v->cur_r * cell);
            const ImRect cr(a, ImVec2(a.x + cell, a.y + cell));
            if (!win->InnerClipRect.Contains(cr)) {
                ImGui::SetScrollFromPosY(cr.GetCenter().y - win->Pos.y, 0.5f);
                ImGui::SetScrollFromPosX(cr.GetCenter().x - win->Pos.x, 0.5f);
            }
            v->scroll_req = false;
        }

        if (hit_hovered && v->hover >= 0) cv_char_tooltip(snap, src, s, (unsigned)v->hover);
    }
    ImGui::EndChild();

    /* zmrazení: jantarový rámeček 2 px kolem archu */
    if (v->frozen) {
        const ImVec2 a = ImGui::GetItemRectMin();
        const ImVec2 b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_AMBER), 0.0f, 2.0f);
    }
#ifdef MZTEST_HEADLESS
    cv_test()->dim_active = dim;
    cv_test()->n_dimmed = n_dimmed;
#else
    (void)dim;
    (void)n_dimmed;
#endif
}

void cv_sheet_status_mid(const st_CG_SNAPSHOT *snap, char *buf, size_t size)
{
    buf[0] = 0;
    st_CG_FONT f;
    st_CG_SHEET s;
    if (!cv_layout(snap, &f, &s)) return;
    const st_CG_VIEW_UI *v = cv_ui();
    unsigned c = v->cur_c, r = v->cur_r;
    int ch = cg_sheet_char_at(&s, c, r);
    if (v->hover >= 0) {
        c = v->hover_c;
        r = v->hover_r;
        ch = v->hover;
    }
    if (ch < 0) return;
    char code[16];
    cv_code_text(cv_source(snap), &s, (unsigned)ch, code, sizeof(code));
    snprintf(buf, size, _("%s  x %u  y %u"), code, c, r);
}

/** @brief Největší strana pozice zmenšeného archu v logických px. */
#define CG_MINI_CELL_MAX 16.0f
/** @brief Nejmenší strana pozice zmenšeného archu v px. */
#define CG_MINI_CELL_MIN 3.0f

void cv_mini_sheet(const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s)
{
    st_CG_VIEW_UI *v = cv_ui();
    const bool tex_ok = cv_sheet_update(snap, f, s);
    const unsigned cols = cg_sheet_cols(s), rows = cg_sheet_rows(s);
    const float avail = ImGui::GetContentRegionAvail().x;
    /* strana pozice: celý arch na šířku karty, nejvýš 16 logických px (textura se zmenší s GL_NEAREST) */
    float cell = floorf(avail / (float)(cols ? cols : 1u));
    if (cell > ui_px(CG_MINI_CELL_MAX)) cell = floorf(ui_px(CG_MINI_CELL_MAX));
    if (cell < CG_MINI_CELL_MIN) cell = CG_MINI_CELL_MIN;
    const ImVec2 msz((float)cols * cell, (float)rows * cell);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##cg_mini_hit", msz);
    ui_test_mark("cg.mini");
    /* klik myší vybere znak, tažení obdélník; se Shift kurzor na pozici a kotva zůstane */
    const ImVec2 m = ImGui::GetIO().MousePos;
    float fc = floorf((m.x - o.x) / cell), fr = floorf((m.y - o.y) / cell);
    if (fc < 0.0f) fc = 0.0f;
    if (fr < 0.0f) fr = 0.0f;
    if (fc > (float)(cols - 1)) fc = (float)(cols - 1);
    if (fr > (float)(rows - 1)) fr = (float)(rows - 1);
    const bool mouse_l = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (ImGui::IsItemActivated() && mouse_l) {
        if (!ImGui::GetIO().KeyShift) {
            v->anc_c = (unsigned)fc;
            v->anc_r = (unsigned)fr;
        }
        v->cur_c = (unsigned)fc;
        v->cur_r = (unsigned)fr;
    } else if (ImGui::IsItemActive() && mouse_l) {
        v->cur_c = (unsigned)fc;
        v->cur_r = (unsigned)fr;
    }
    if (tex_ok && v->tex.tex) {
        ui_draw_sampler_nearest_begin(dl);
        dl->AddImage((ImTextureID)(intptr_t)v->tex.tex, o, ImVec2(o.x + msz.x, o.y + msz.y));
        ui_draw_sampler_nearest_end(dl);
    }
    /* výběr: obrys akcentní barvou s černou linkou jako v archu */
    unsigned c0, r0, c1, r1;
    cv_sel_rect(&c0, &r0, &c1, &r1);
    const ImVec2 a(o.x + (float)c0 * cell, o.y + (float)r0 * cell);
    const ImVec2 b(o.x + (float)(c1 + 1) * cell, o.y + (float)(r1 + 1) * cell);
    dl->AddRect(ImVec2(a.x - 1.5f, a.y - 1.5f), ImVec2(b.x + 1.5f, b.y + 1.5f), IM_COL32(0x00, 0x00, 0x00, 0xFF), 0.0f, 1.0f);
    dl->AddRect(a, b, ui_col(UI_COL_ACCENT), 0.0f, 2.0f);
}

#endif /* defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS) */
