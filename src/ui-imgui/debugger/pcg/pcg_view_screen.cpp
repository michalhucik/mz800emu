/**
 * @file   pcg_view_screen.cpp
 * @brief  Záložka Screen okna PCG Editor: mapa obrazovky 40 x 25 složená z textu a PCG, karty buňky a zmenšeného archu.
 *
 * Mapu skládá čistý modul mz1500_pcg_screen.c ze snímku stavu (stejné pravidlo jako
 * vykreslovač MZ-1500), ne kopie obrazu emulátoru: mapa tak sedí s archem, se zmrazením
 * a s vrstvami "jen PCG" a "jen text". Ukazuje stav v jednom okamžiku; změnu palety nebo
 * portu 0F0h uprostřed snímku obrazu (rastrové efekty) neukáže.
 *
 * Mapa je textura 320 x 200 bodů (jeden bod na bod znaku), překreslená jen při změně
 * otisku (roviny, VRAM, CG-ROM, paleta, port 0F0h, tabulka barev, vrstvy, volba palety).
 * Zvětšení je v celých bodech obrazovky na bod mapy (čtvercové body). Mřížka, tlumení buněk
 * bez PCG, obrysy výskytů vybraných znaků a výběr buněk se kreslí přes ImDrawList.
 *
 * Výběr buněk je obdélník mezi kotvou a kurzorem (klik, tažení, šipky se Shift); kurzor je
 * aktivní buňka (karta CELL). Klik na buňku s povoleným PCG vybere její znak v archu
 * (vybraný znak je společný všem záložkám). Grab from screen udělá z výběru buněk sprite.
 *
 * Soubor drží i kartu zmenšeného archu (pv_card_mini_sheet()), kterou sdílí záložky Screen
 * a Sprites.
 *
 * Celý obsah souboru je pod `#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)` jako tělo
 * okna (pcg_view_ui.cpp); v testech se textura nevytváří.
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

#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"
#include "ui-imgui/debugger/pcg/pcg_view_internal.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief Největší výška karty zmenšeného archu v logických px (vyšší arch se roluje). */
#define PCG_MINI_MAX_H 256.0f

/**
 * @brief Stav záložky Screen (jediná instance).
 *
 * Invarianty: `anc_*`, `cur_*` leží v 0 až 39 (sloupec) a 0 až 24 (řádek); `hover_cell` je
 * -1 nebo 0 až 999; `tex_valid == false` vynutí nové složení mapy; `occ` platí pro otisk
 * `occ_hash` při `occ_valid`.
 */
typedef struct st_PV_SCREEN {
    unsigned anc_col, anc_row;            /**< kotva výběru buněk */
    unsigned cur_col, cur_row;            /**< kurzor výběru buněk (aktivní buňka) */
    int hover_cell;                       /**< buňka pod myší, -1 = žádná */
    st_PV_ZOOM_ANCHOR anchor;             /**< kotva zvětšení mapy Ctrl + kolečkem */
    st_PV_TEX tex;                        /**< textura mapy 320 x 200 */
    uint32_t tex_hash;                    /**< otisk obsahu textury mapy */
    bool tex_valid;                       /**< textura odpovídá `tex_hash` */
    float group_w[3];                     /**< šířka skupin řady 2 z minulého snímku (0 = neznámá) */
    float grab_w;                         /**< šířka tlačítka Grab from screen z minulého snímku */
    uint32_t occ_hash;                    /**< otisk výběru archu a VRAM, pro který platí `occ` */
    bool occ_valid;                       /**< `occ` je spočítané */
    bool occ[MZ1500_PCG_SCREEN_CELLS];    /**< buňka má obrys výskytu vybraného znaku */
    int n_occ;                            /**< počet buněk s obrysem */
    int ctx_cell;                         /**< buňka, nad kterou se naposledy otevřela kontextová nabídka mapy (-1 = žádná) */
} st_PV_SCREEN;

/** @brief Stav záložky Screen. */
static st_PV_SCREEN s_scr;

/** @brief Barvy stroje bodů mapy (výstup mz1500_pcg_screen_render()). */
static uint8_t s_scr_colors[MZ1500_SCREEN_H][MZ1500_SCREEN_W];

/** @brief Buffer RGBA mapy (těsné řádky). */
static uint8_t s_scr_rgba[MZ1500_SCREEN_H * MZ1500_SCREEN_W * 4];

void pv_screen_reset(void)
{
    const st_PV_TEX tex = s_scr.tex; /* textura se ruší jen v pv_screen_release() (kontext GL) */
    memset(&s_scr, 0, sizeof(s_scr));
    s_scr.tex = tex;
    s_scr.hover_cell = -1;
    s_scr.ctx_cell = -1;
}

void pv_screen_release(void)
{
    pv_tex_release(&s_scr.tex);
    s_scr.tex_valid = false;
}

/**
 * @brief Zdroj dat modulu mapy ze snímku.
 * @param snap Snímek.
 * @param[out] src Zdroj (ukazatele do snímku; platí, dokud snímek žije).
 */
static void pv_scr_src(const st_PCG_SNAPSHOT *snap, st_PCG_SCREEN_SRC *src)
{
    src->plane = snap->plane;
    src->vram_text = snap->vram_text;
    src->vram_attr = snap->vram_attr;
    src->vram_code = snap->vram_code;
    src->vram_hi = snap->vram_hi;
    src->cgrom = snap->cgrom;
    src->palette = snap->palette;
    src->dmd = snap->dmd;
}

/**
 * @brief Normalizovaný obdélník výběru buněk (včetně krajních).
 * @param[out] c0 Levý sloupec.
 * @param[out] r0 Horní řádek.
 * @param[out] c1 Pravý sloupec.
 * @param[out] r1 Dolní řádek.
 */
static void pv_scr_sel_rect(unsigned *c0, unsigned *r0, unsigned *c1, unsigned *r1)
{
    *c0 = s_scr.anc_col < s_scr.cur_col ? s_scr.anc_col : s_scr.cur_col;
    *c1 = s_scr.anc_col < s_scr.cur_col ? s_scr.cur_col : s_scr.anc_col;
    *r0 = s_scr.anc_row < s_scr.cur_row ? s_scr.anc_row : s_scr.cur_row;
    *r1 = s_scr.anc_row < s_scr.cur_row ? s_scr.cur_row : s_scr.anc_row;
}

void pv_screen_sel_get(unsigned *c0, unsigned *r0, unsigned *c1, unsigned *r1)
{
    pv_scr_sel_rect(c0, r0, c1, r1);
}

void pv_screen_sel_cursor(unsigned *col, unsigned *row)
{
    *col = s_scr.cur_col;
    *row = s_scr.cur_row;
}

void pv_screen_sel_set(unsigned col, unsigned row, unsigned cols, unsigned rows)
{
    if (cols < 1u || rows < 1u || col + cols > MZ1500_SCREEN_COLS || row + rows > MZ1500_SCREEN_ROWS) return;
    /* jako tažení myší z levého horního do pravého dolního rohu: kurzor je buňka pod myší při puštění */
    s_scr.anc_col = col;
    s_scr.anc_row = row;
    s_scr.cur_col = col + cols - 1u;
    s_scr.cur_row = row + rows - 1u;
}

void pv_screen_sel_save(st_PV_SCREEN_SEL *out)
{
    out->anc_col = s_scr.anc_col;
    out->anc_row = s_scr.anc_row;
    out->cur_col = s_scr.cur_col;
    out->cur_row = s_scr.cur_row;
}

void pv_screen_sel_restore(const st_PV_SCREEN_SEL *in)
{
    if (in->anc_col >= MZ1500_SCREEN_COLS || in->cur_col >= MZ1500_SCREEN_COLS || in->anc_row >= MZ1500_SCREEN_ROWS || in->cur_row >= MZ1500_SCREEN_ROWS) return;
    s_scr.anc_col = in->anc_col;
    s_scr.anc_row = in->anc_row;
    s_scr.cur_col = in->cur_col;
    s_scr.cur_row = in->cur_row;
}

/**
 * @brief Složí mapu do textury, když se od minula změnil obsah.
 * @param snap Platný snímek.
 */
static void pv_scr_update(const st_PCG_SNAPSHOT *snap)
{
    const st_PCG_VIEW_OPTS *o = &pv_ui()->opts;
    uint32_t h = 2166136261u;
    h = pv_fnv1a(h, snap->plane, sizeof(snap->plane));
    h = pv_fnv1a(h, snap->vram_text, sizeof(snap->vram_text));
    h = pv_fnv1a(h, snap->vram_attr, sizeof(snap->vram_attr));
    h = pv_fnv1a(h, snap->vram_code, sizeof(snap->vram_code));
    h = pv_fnv1a(h, snap->vram_hi, sizeof(snap->vram_hi));
    h = pv_fnv1a(h, snap->cgrom, sizeof(snap->cgrom));
    h = pv_fnv1a(h, snap->palette, sizeof(snap->palette));
    h = pv_fnv1a(h, &snap->dmd, sizeof(snap->dmd));
    h = pv_fnv1a(h, snap->color_rgb, sizeof(snap->color_rgb));
    h = pv_fnv1a(h, &o->scr_layers, sizeof(o->scr_layers));
    h = pv_fnv1a(h, &o->palette_mode, sizeof(o->palette_mode));
    if (s_scr.tex_valid && h == s_scr.tex_hash && (s_scr.tex.tex || s_scr.tex.failed)) return;

    st_PCG_SCREEN_SRC src;
    pv_scr_src(snap, &src);
    mz1500_pcg_screen_render(&src, (en_PCG_SCREEN_LAYERS)o->scr_layers, (en_PCG_VIEW_PALETTE)o->palette_mode, s_scr_colors);
    mz1500_pcg_screen_to_rgba((const uint8_t(*)[MZ1500_SCREEN_W])s_scr_colors, snap->color_rgb, s_scr_rgba, MZ1500_SCREEN_W * 4u);
    pv_tex_upload(&s_scr.tex, s_scr_rgba, MZ1500_SCREEN_W, MZ1500_SCREEN_H);
    s_scr.tex_hash = h;
    s_scr.tex_valid = true;
}

/**
 * @brief Spočítá buňky s obrysem výskytu: povolené PCG a kód z obdélníku výběru archu.
 *
 * Přepočítává se jen při změně výběru archu, rozvržení nebo VRAM (otisk).
 *
 * @param snap Platný snímek.
 */
static void pv_scr_occurrences(const st_PCG_SNAPSHOT *snap)
{
    const st_PCG_VIEW_ARRANGE *a = pv_arr();
    unsigned c0 = 0, r0 = 0, c1 = 0, r1 = 0;
    pv_sel_rect(&c0, &r0, &c1, &r1);
    const unsigned sel[4] = {c0, r0, c1, r1};
    uint32_t h = 2166136261u;
    h = pv_fnv1a(h, sel, sizeof(sel));
    h = pv_fnv1a(h, &pv_ui()->arr_lay, sizeof(pv_ui()->arr_lay));
    h = pv_fnv1a(h, snap->vram_code, sizeof(snap->vram_code));
    h = pv_fnv1a(h, snap->vram_hi, sizeof(snap->vram_hi));
    if (s_scr.occ_valid && h == s_scr.occ_hash) return;

    static bool in_sel[MZ1500_PCG_CHARS];
    memset(in_sel, 0, sizeof(in_sel));
    for (unsigned r = r0; r <= r1; r++) {
        for (unsigned c = c0; c <= c1; c++) {
            const int code = mz1500_pcg_view_layout_code_at(a, c, r);
            if (code >= 0) in_sel[code] = true;
        }
    }
    s_scr.n_occ = 0;
    for (unsigned i = 0; i < MZ1500_PCG_SCREEN_CELLS; i++) {
        const unsigned code = ((unsigned)(snap->vram_hi[i] & 0xC0u) << 2) | snap->vram_code[i];
        s_scr.occ[i] = (snap->vram_hi[i] & 0x08u) && in_sel[code];
        if (s_scr.occ[i]) s_scr.n_occ++;
    }
    s_scr.occ_hash = h;
    s_scr.occ_valid = true;
}

/* ================================================================
 * Řada 2 lišty
 * ================================================================ */

int pv_screen_grab(const st_PCG_SNAPSHOT *snap)
{
    unsigned c0, r0, c1, r1;
    pv_scr_sel_rect(&c0, &r0, &c1, &r1);
    char name[PCG_SPRITE_NAME_MAX];
    pv_doc_unique_name("sprite", name, sizeof(name));
    st_PCG_SPRITE s;
    if (!mz1500_pcg_sprite_init(&s, name, 1, 1)) return PV_SPRITE_ERR_COMPOSE;
    if (!mz1500_pcg_sprite_grab_screen(&s, snap->vram_code, snap->vram_hi, c0, r0, c1 - c0 + 1u, r1 - r0 + 1u)) return PV_SPRITE_ERR_COMPOSE;
    const int idx = pv_sprites_add_and_show(&s);
    return idx >= 0 ? idx : PV_SPRITE_ERR_FULL;
}

void pv_screen_toolbar_row2(const st_PCG_SNAPSHOT *snap)
{
    st_PCG_VIEW_OPTS *o = &pv_ui()->opts;
    const ImVec2 row_pos = ImGui::GetCursorScreenPos();
    const float gap = ui_px(UI_ROW_GAP);
    /* skupiny se nesmí dostat pod tlačítko Grab from screen vpravo */
    const float x_end = row_pos.x + ImGui::GetContentRegionAvail().x - (s_scr.grab_w > 0.0f ? s_scr.grab_w + ui_px(UI_GROUP_GAP) : 0.0f);

    /* skupina 1: Zoom */
    ImGui::BeginGroup();
    const char *zl[PCG_VIEW_ZOOM_MAX + 2] = {_("Fit"), _("Fit width"), "1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};
    int zsel = (o->scr_zoom == PCG_VIEW_ZOOM_FIT) ? 0 : (o->scr_zoom == PCG_VIEW_ZOOM_FIT_WIDTH) ? 1 : o->scr_zoom + 1;
    if (pv_combo_named("##pcg_scr_zoom", _("Zoom: %s"), zl, PCG_VIEW_ZOOM_MAX + 2, &zsel)) {
        o->scr_zoom = (zsel == 0) ? PCG_VIEW_ZOOM_FIT : (zsel == 1) ? PCG_VIEW_ZOOM_FIT_WIDTH : zsel - 1;
    }
    ui_test_mark("pcg.scr_zoom");
    ImGui::EndGroup();
    s_scr.group_w[0] = ImGui::GetItemRectSize().x;
    float prev_max = ImGui::GetItemRectMax().x;

    /* skupina 2: Layers, Palette */
    pv_group_place(s_scr.group_w[1], ui_px(320.0f), x_end, prev_max);
    ImGui::BeginGroup();
    const char *ll[3] = {_("All"), _("PCG"), _("Text")};
    (void)pv_combo_named("##pcg_scr_layers", _("Layers: %s"), ll, 3, &o->scr_layers);
    ui_test_mark("pcg.scr_layers");
    ImGui::SameLine(0.0f, gap);
    const char *pl[2] = {_("Machine"), _("Identity")};
    (void)pv_combo_named("##pcg_scr_palette", _("Palette: %s"), pl, 2, &o->palette_mode);
    ImGui::EndGroup();
    s_scr.group_w[1] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;

    /* skupina 3: Show: Grid, PCG cells */
    pv_group_place(s_scr.group_w[2], ui_px(260.0f), x_end, prev_max);
    ImGui::BeginGroup();
    pv_label_control_h(_("Show:"));
    ImGui::SameLine(0.0f, gap);
    bool grid = o->scr_grid != 0;
    if (ui_checkbox(_L("Grid##pcg_scr_grid"), &grid)) o->scr_grid = grid ? 1 : 0;
    ui_tooltip(_("Lines between the cells (from zoom 2x)"));
    ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    bool hl = o->scr_hl_pcg != 0;
    if (ui_checkbox(_L("PCG cells##pcg_scr_hl_pcg"), &hl)) o->scr_hl_pcg = hl ? 1 : 0;
    ui_test_mark("pcg.scr_hl_pcg");
    ui_tooltip(_("Dim the cells without PCG"));
    ImGui::EndGroup();
    s_scr.group_w[2] = ImGui::GetItemRectSize().x;
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
    const float after_y = ImGui::GetCursorScreenPos().y;

    /* vpravo v první řadě: Grab from screen (sprite z výběru buněk) */
    ImGui::SetCursorScreenPos(row_pos);
    ui_toolbar_begin("pcg_scr_row2");
    ui_toolbar_right();
    const bool grab = ui_toolbar_button(_L("Grab from screen##pcg_grab"), ICON_LC_SCAN, snap->valid, _("Create a sprite from the selected cells"));
    s_scr.grab_w = ImGui::GetItemRectSize().x;
    ui_test_mark("pcg.grab");
    ui_toolbar_end();
    if (grab && snap->valid) (void)pv_screen_grab(snap);
    if (ImGui::GetCursorScreenPos().y < after_y) ImGui::SetCursorScreenPos(ImVec2(row_pos.x, after_y));
}

/* ================================================================
 * Mapa
 * ================================================================ */

/**
 * @brief Klávesy mapy při jejím fokusu: šipky posouvají kurzor buňky, Shift + šipky rozšiřují výběr, F zmrazení.
 *
 * Šipky si mapa přivlastní (SetKeyOwner), aby jimi navigace ImGui nepřesouvala fokus.
 * Esc obsluhuje rám okna.
 *
 * @param owner ID plochy mapy.
 */
static void pv_scr_keys(ImGuiID owner)
{
    static const ImGuiKey k_nav[] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
    for (ImGuiKey k : k_nav) ImGui::SetKeyOwner(k, owner);
    if (ui_popup_was_open_last_frame()) return;

    const ImGuiIO &io = ImGui::GetIO();
    int c = (int)s_scr.cur_col;
    int r = (int)s_scr.cur_row;
    bool moved = false;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, owner)) { c--; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, owner)) { c++; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, owner)) { r--; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, owner)) { r++; moved = true; }
    if (moved) {
        if (c < 0) c = 0;
        if (c > MZ1500_SCREEN_COLS - 1) c = MZ1500_SCREEN_COLS - 1;
        if (r < 0) r = 0;
        if (r > MZ1500_SCREEN_ROWS - 1) r = MZ1500_SCREEN_ROWS - 1;
        s_scr.cur_col = (unsigned)c;
        s_scr.cur_row = (unsigned)r;
        if (!io.KeyShift) {
            s_scr.anc_col = s_scr.cur_col;
            s_scr.anc_row = s_scr.cur_row;
        }
    }
    if (!io.KeyCtrl && !io.KeyAlt && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        if (!pv_project_mode()) pv_ui()->frozen = !pv_ui()->frozen; /* v režimu Project se nezmrazuje */
        ui_window_key_consume(ImGuiKey_F);
    }
}

/**
 * @brief Bublina nad buňkou: souřadnice a index, text a atribut, kód PCG.
 * @param snap Platný snímek.
 * @param cell Index buňky 0 až 999.
 */
static void pv_scr_cell_tooltip(const st_PCG_SNAPSHOT *snap, unsigned cell)
{
    st_PCG_SCREEN_SRC src;
    pv_scr_src(snap, &src);
    st_PCG_SCREEN_CELL ci;
    if (!mz1500_pcg_screen_cell(&src, cell, &ci)) return;
    char l1[64], l2[64], l3[48];
    snprintf(l1, sizeof(l1), _("Cell %u, %u (%u)"), ci.col, ci.row, ci.cell);
    snprintf(l2, sizeof(l2), _("Text 0x%02X, attribute 0x%02X"), ci.text_code, ci.attr);
    if (ci.pcg_enabled) snprintf(l3, sizeof(l3), _("PCG 0x%03X"), ci.pcg_code);
    else snprintf(l3, sizeof(l3), "%s", _("PCG off"));
    ui_tooltip_showf("%s\n%s\n%s", l1, l2, l3);
}

/**
 * @brief Položky kontextové nabídky mapy: breakpoint na zápis do buňky a při povoleném PCG i do jejího znaku.
 * @param snap Platný snímek (kód PCG buňky).
 * @param cell Index buňky; mimo 0 až 999 jsou položky zakázané.
 * @pre Uvnitř otevřené nabídky.
 */
static void pv_scr_bp_menu(const st_PCG_SNAPSHOT *snap, int cell)
{
    st_PCG_BP_SPEC spec;
    const bool ok = cell >= 0 && mz1500_pcg_screen_bp_cell((unsigned)cell, &spec);
    if (ImGui::MenuItem(_L("Break on write to this cell##pcg_bp_cell"), NULL, false, ok) && ok) (void)pv_bp_create(&spec, NULL);
    ui_test_mark("pcg.bp_cell");
    if (ok) {
        const unsigned hi_addr = (unsigned)spec.addr | 0x0800u; /* 0DC00h + buňka: bity 9 a 8 kódu a povolení PCG */
        ui_tooltipf(_("Breaks when the CPU of the machine writes to 0x%04X or 0x%04X while VRAM is mapped."), (unsigned)spec.addr, hi_addr);
    }
    st_PCG_SCREEN_SRC src;
    pv_scr_src(snap, &src);
    st_PCG_SCREEN_CELL ci;
    if (ok && mz1500_pcg_screen_cell(&src, (unsigned)cell, &ci) && ci.pcg_enabled) {
        st_PCG_BP_SPEC cs;
        if (ImGui::MenuItem(_L("Break on write to its character##pcg_bp_cell_char")) && mz1500_pcg_screen_bp_char(ci.pcg_code, &cs)) (void)pv_bp_create(&cs, NULL);
        ui_test_mark("pcg.bp_cell_char");
        ui_tooltip(_("Breaks when the CPU of the machine writes to any of the 24 bytes of the character while a PCG plane is mapped."));
    }
}

/**
 * @brief Karta mapy: hlavičky os, textura, tlumení, mřížka, výskyty, výběr, obsluha myši a kláves,
 *        kontextová nabídka s breakpointy.
 *
 * @param snap Platný snímek.
 * @param size Rozměr karty v px.
 */
static void pv_scr_map(const st_PCG_SNAPSHOT *snap, ImVec2 size)
{
    st_PCG_VIEW_UI *pv = pv_ui();
    st_PCG_VIEW_OPTS *o = &pv->opts;

    ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
    const float hdr_w = ceilf(ImGui::CalcTextSize("00").x) + ui_px(12.0f);
    const float hdr_h = ceilf(ImGui::GetFontSize()) + ui_px(8.0f);
    ImGui::PopFont();
    const float pad = ui_px(PCG_SHEET_PAD);
    const float sb = ImGui::GetStyle().ScrollbarSize;

    /* zvětšení: celé body obrazovky na bod mapy (čtvercové body) */
    const int zoom = pv_fit_zoom(o->scr_zoom, size.x - hdr_w - 2.0f * pad - sb, size.y - hdr_h - 2.0f * pad - sb, MZ1500_SCREEN_W, MZ1500_SCREEN_H);
    const float cell = (float)(zoom * 8);

    pv_scr_update(snap);
    pv_scr_occurrences(snap);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0x00, 0x00, 0x00, 0xFF));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    const bool visible = ImGui::BeginChild("##pcg_screen", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PopStyleColor(2);
    int dimmed = 0;
    if (visible) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 smin(floorf(origin.x + hdr_w), floorf(origin.y + hdr_h));
        const ImVec2 ssz((float)MZ1500_SCREEN_COLS * cell, (float)MZ1500_SCREEN_ROWS * cell);
        const ImVec2 smax(smin.x + ssz.x, smin.y + ssz.y);

        /* obsluha myši: plocha mapy jako neviditelné tlačítko (funguje i bez textury) */
        ImGui::SetCursorScreenPos(smin);
        ImGui::InvisibleButton("##pcg_screen_hit", ssz);
        ui_test_mark("pcg.screen");
        const ImGuiID hit_id = ImGui::GetItemID();
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 m = ImGui::GetIO().MousePos;
        float fc = floorf((m.x - smin.x) / cell);
        float fr = floorf((m.y - smin.y) / cell);
        if (fc < 0.0f) fc = 0.0f;
        if (fr < 0.0f) fr = 0.0f;
        if (fc > (float)(MZ1500_SCREEN_COLS - 1)) fc = (float)(MZ1500_SCREEN_COLS - 1);
        if (fr > (float)(MZ1500_SCREEN_ROWS - 1)) fr = (float)(MZ1500_SCREEN_ROWS - 1);
        const unsigned mc = (unsigned)fc, mr = (unsigned)fr;
        /* výběr pozicí myši jen při stisku a tažení myší; aktivace z klávesnice (Space, Enter
         * při navigaci) by jinak vybrala buňku pod náhodně stojící myší */
        const bool mouse_l = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (ImGui::IsItemActivated() && mouse_l) {
            if (!ImGui::GetIO().KeyShift) {
                s_scr.anc_col = mc;
                s_scr.anc_row = mr;
            }
            s_scr.cur_col = mc;
            s_scr.cur_row = mr;
            /* buňka s povoleným PCG vybere svůj znak v archu; bez PCG se výběr archu nemění */
            const unsigned i = mr * MZ1500_SCREEN_COLS + mc;
            if (snap->vram_hi[i] & 0x08u) pv_select_code(pv_arr(), ((unsigned)(snap->vram_hi[i] & 0xC0u) << 2) | snap->vram_code[i]);
        } else if (ImGui::IsItemActive() && mouse_l) {
            s_scr.cur_col = mc;
            s_scr.cur_row = mr;
        }
        s_scr.hover_cell = hovered ? (int)(mr * MZ1500_SCREEN_COLS + mc) : -1;

        /* pravý klik nad buňkou: nabídka s breakpointy (buňka se zapamatuje při otevření) */
        if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) s_scr.ctx_cell = s_scr.hover_cell;
        if (ImGui::BeginPopupContextItem("##pcg_screen_ctx")) {
            pv_scr_bp_menu(snap, s_scr.ctx_cell);
            ImGui::EndPopup();
        }

        /* Ctrl + kolečko: zvětšení mapy o 1, bod pod kurzorem zůstane pod kurzorem (archu se netýká) */
        pv_wheel_zoom(&o->scr_zoom, &s_scr.anchor, zoom, hovered, hit_id, smin, cell);

        if (ImGui::GetFocusID() == hit_id && ImGui::IsWindowFocused()) pv_scr_keys(hit_id);

        if (s_scr.tex.tex) {
            ui_draw_sampler_nearest_begin(dl);
            dl->AddImage((ImTextureID)(intptr_t)s_scr.tex.tex, smin, smax);
            ui_draw_sampler_nearest_end(dl);
        }

        /* PCG cells: buňky bez povoleného PCG tlumené jako nepoužité znaky v archu */
        if (o->scr_hl_pcg) {
            for (unsigned i = 0; i < MZ1500_PCG_SCREEN_CELLS; i++) {
                if (snap->vram_hi[i] & 0x08u) continue;
                const ImVec2 a(smin.x + (float)(i % MZ1500_SCREEN_COLS) * cell, smin.y + (float)(i / MZ1500_SCREEN_COLS) * cell);
                dl->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), IM_COL32(0x00, 0x00, 0x00, PCG_DIM_ALPHA));
                dimmed++;
            }
        }

        /* mřížka mezi buňkami od 2x */
        if (o->scr_grid && zoom >= 2) {
            const ImU32 thin = ui_col(PCG_GRID_COL);
            for (unsigned c = 1; c < MZ1500_SCREEN_COLS; c++) {
                const float x = smin.x + (float)c * cell + 0.5f;
                dl->AddLine(ImVec2(x, smin.y), ImVec2(x, smax.y), thin);
            }
            for (unsigned r = 1; r < MZ1500_SCREEN_ROWS; r++) {
                const float y = smin.y + (float)r * cell + 0.5f;
                dl->AddLine(ImVec2(smin.x, y), ImVec2(smax.x, y), thin);
            }
        }

        /* výskyty vybraných znaků: obrys 1 bod jantarovou */
        {
            const ImU32 amber = ui_col(UI_COL_AMBER);
            for (unsigned i = 0; i < MZ1500_PCG_SCREEN_CELLS; i++) {
                if (!s_scr.occ[i]) continue;
                const ImVec2 a(smin.x + (float)(i % MZ1500_SCREEN_COLS) * cell, smin.y + (float)(i / MZ1500_SCREEN_COLS) * cell);
                dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(a.x + cell - 0.5f, a.y + cell - 0.5f), amber, 0.0f, 1.0f);
            }
        }

        /* výběr buněk: obrys 2 px akcentní barvou s černou linkou z obou stran (jako v archu) */
        {
            unsigned c0, r0, c1, r1;
            pv_scr_sel_rect(&c0, &r0, &c1, &r1);
            const ImVec2 a(smin.x + (float)c0 * cell, smin.y + (float)r0 * cell);
            const ImVec2 b(smin.x + (float)(c1 + 1) * cell, smin.y + (float)(r1 + 1) * cell);
            const ImU32 black = IM_COL32(0x00, 0x00, 0x00, 0xFF);
            dl->AddRect(ImVec2(a.x - 2.5f, a.y - 2.5f), ImVec2(b.x + 2.5f, b.y + 2.5f), black, 0.0f, 1.0f);
            dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_ACCENT), 0.0f, 2.0f);
            dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), black, 0.0f, 1.0f);
        }

        /* hlavičky os: čísla sloupců a řádků dekadicky po 5 */
        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
        const ImU32 hdr_col = ui_col(UI_COL_TEXT_SECONDARY);
        const float fh = ImGui::GetFontSize();
        for (unsigned c = 0; c < MZ1500_SCREEN_COLS; c += 5) {
            char t[8];
            snprintf(t, sizeof(t), "%u", c);
            dl->AddText(ImVec2(smin.x + (float)c * cell, origin.y + floorf((hdr_h - fh) * 0.5f)), hdr_col, t);
        }
        for (unsigned r = 0; r < MZ1500_SCREEN_ROWS; r += 5) {
            char t[8];
            snprintf(t, sizeof(t), "%u", r);
            dl->AddText(ImVec2(origin.x, smin.y + (float)r * cell + floorf((cell - fh) * 0.5f)), hdr_col, t);
        }
        ImGui::PopFont();

        /* okraj pod a vpravo od mapy */
        ImGui::SetCursorScreenPos(smax);
        ImGui::Dummy(ImVec2(pad, pad));

        if (hovered && s_scr.hover_cell >= 0) pv_scr_cell_tooltip(snap, (unsigned)s_scr.hover_cell);
    }
    ImGui::EndChild();

    /* zmrazení: jantarový rámeček 2 px kolem karty mapy */
    if (pv->frozen) {
        const ImVec2 a = ImGui::GetItemRectMin();
        const ImVec2 b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_AMBER), 0.0f, 2.0f);
    }

#ifdef MZTEST_HEADLESS
    st_PCG_VIEW_UI_TEST *t = pv_test();
    unsigned c0, r0, c1, r1;
    pv_scr_sel_rect(&c0, &r0, &c1, &r1);
    t->scr_sel_col0 = c0;
    t->scr_sel_row0 = r0;
    t->scr_sel_col1 = c1;
    t->scr_sel_row1 = r1;
    t->scr_cur_cell = (int)(s_scr.cur_row * MZ1500_SCREEN_COLS + s_scr.cur_col);
    t->scr_hover_cell = s_scr.hover_cell;
    t->scr_zoom = zoom;
    t->scr_occurrences = s_scr.n_occ;
    t->scr_dimmed = dimmed;
#else
    (void)dimmed;
#endif
}

int pv_screen_left(const st_PCG_SNAPSHOT *snap)
{
    /* pruh palety jedné barvy ve všech vrstvách: paleta 0F1h barví i text */
    const int notice = pv_notice(snap, true);
    /* projekt bez obrazovky: mapa z nulové VRAM, pruh to řekne */
    if (pv_project_mode() && !pv_project_has_screen()) (void)ui_notice_bar("pcg_notice_screen", _("The project has no screen."), NULL, NULL);
    if (snap->valid) {
        const ImVec2 sa = ImGui::GetContentRegionAvail();
        pv_scr_map(snap, ImVec2(floorf(sa.x), floorf(sa.y)));
    }
    return notice;
}

/* ================================================================
 * Pravý sloupec
 * ================================================================ */

/**
 * @brief Karta CELL: údaje o aktivní buňce mapy (index, adresa, text, barvy, PCG, priorita z portu 0F0h).
 * @param snap Platný snímek.
 */
static void pv_scr_card_cell(const st_PCG_SNAPSHOT *snap)
{
    st_PCG_SCREEN_SRC src;
    pv_scr_src(snap, &src);
    st_PCG_SCREEN_CELL ci;
    const unsigned cell = s_scr.cur_row * MZ1500_SCREEN_COLS + s_scr.cur_col;
    if (!mz1500_pcg_screen_cell(&src, cell, &ci)) return;
    char info[48];
    snprintf(info, sizeof(info), _("x %u  y %u"), ci.col, ci.row);
#ifdef MZTEST_HEADLESS
    snprintf(pv_test()->scr_cell_info, sizeof(pv_test()->scr_cell_info), "%s", info);
#endif
    if (pv_card_begin("##pcg_card_cell", _("Cell"), info)) {
        const char *labels[6] = {_("Index"), _("Address"), _("Text"), _("Colors"), _("PCG"), _("Priority")};
        char values[6][64];
        snprintf(values[0], sizeof(values[0]), "%u", ci.cell);
        snprintf(values[1], sizeof(values[1]), "0x%04X", 0xD000u + ci.cell);
        snprintf(values[2], sizeof(values[2]), _("0x%02X, set %u"), ci.text_code, ci.text_set2 ? 2u : 1u);
        snprintf(values[3], sizeof(values[3]), _("fg %u, bg %u"), ci.fg, ci.bg);
        if (ci.pcg_enabled) snprintf(values[4], sizeof(values[4]), "0x%03X", ci.pcg_code);
        else snprintf(values[4], sizeof(values[4]), "%s", _("Off"));
        const char *prio = !(snap->dmd & 0x01) ? _("PCG layer off") : (snap->dmd & 0x02) ? _("PCG over text") : _("Text over PCG");
        snprintf(values[5], sizeof(values[5]), "%s", prio);

        float lw = 0.0f;
        for (int i = 0; i < 6; i++) {
            const float w = ImGui::CalcTextSize(labels[i]).x;
            if (w > lw) lw = w;
        }
        lw = ceilf(lw + ui_px(UI_GROUP_GAP));
        const float x0 = ImGui::GetCursorPosX();
        for (int i = 0; i < 6; i++) {
            pv_label_control_h(labels[i]);
            ImGui::SameLine(x0 + lw, 0.0f);
            const bool mono = (i == 0 || i == 1 || (i == 4 && ci.pcg_enabled));
            if (mono) ImGui::PushFont(ui_font_mono(), 0.0f);
            pv_label_control_h(values[i]);
            if (mono) ImGui::PopFont();
        }
    }
    pv_card_end();
}

void pv_card_mini_sheet(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4])
{
    st_PCG_VIEW_UI *pv = pv_ui();
    pv_sheet_update(snap, l, colors);
    if (pv_card_begin("##pcg_card_mini", _("Characters"), NULL)) {
        const unsigned rows = mz1500_pcg_view_layout_rows(l);
        const float cw = 8.0f; /* zvětšení 1x: bod znaku = bod obrazovky */
        const ImVec2 msz((float)l->width * cw, (float)rows * cw);
        const float avail = ImGui::GetContentRegionAvail().x;
        const float sb = ImGui::GetStyle().ScrollbarSize;
        float h = msz.y + (msz.x > avail ? sb : 0.0f);
        if (h > ui_px(PCG_MINI_MAX_H)) h = ui_px(PCG_MINI_MAX_H);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0x00, 0x00, 0x00, 0xFF));
        if (ImGui::BeginChild("##pcg_mini", ImVec2(avail, h), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
            ImDrawList *dl = ImGui::GetWindowDrawList();
            const ImVec2 o = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##pcg_mini_hit", msz);
            ui_test_mark("pcg.mini_sheet");
            /* klik myší (ne aktivace klávesnicí) vybere znak pod myší; se Shift rozšíří výběr (kurzor
             * na znak, kotva zůstane) */
            if (ImGui::IsItemActivated() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                const ImVec2 m = ImGui::GetIO().MousePos;
                const int mc = (int)floorf((m.x - o.x) / cw), mr = (int)floorf((m.y - o.y) / cw);
                if (mc >= 0 && mr >= 0) {
                    const int code = mz1500_pcg_view_layout_code_at(l, (unsigned)mc, (unsigned)mr);
                    if (code >= 0 && ImGui::GetIO().KeyShift) {
                        pv->cur_c = (unsigned)mc;
                        pv->cur_r = (unsigned)mr;
                        pv->scroll_req = true;
                    } else if (code >= 0) {
                        pv_select_code(l, (unsigned)code);
                    }
                }
            }
            /* pravý klik nad znakem: nabídka s breakpointem (znak se zapamatuje při otevření) */
            if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
                const ImVec2 m = ImGui::GetIO().MousePos;
                const int mc = (int)floorf((m.x - o.x) / cw), mr = (int)floorf((m.y - o.y) / cw);
                pv->ctx_code = (mc >= 0 && mr >= 0) ? mz1500_pcg_view_layout_code_at(l, (unsigned)mc, (unsigned)mr) : -1;
            }
            if (ImGui::BeginPopupContextItem("##pcg_mini_ctx")) {
                pv_bp_char_menu_item(pv->ctx_code);
                ImGui::EndPopup();
            }
            /* tažení znaku (kód podle místa stisku) třeba na buňku náhledu spritu */
            if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
                const ImVec2 p = ImGui::GetIO().MouseClickedPos[ImGuiMouseButton_Left];
                const int mc = (int)floorf((p.x - o.x) / cw), mr = (int)floorf((p.y - o.y) / cw);
                const int code = (mc >= 0 && mr >= 0) ? mz1500_pcg_view_layout_code_at(l, (unsigned)mc, (unsigned)mr) : -1;
                if (code >= 0) {
                    ImGui::SetDragDropPayload(PCG_DND_CODE, &code, sizeof(code));
                    ImGui::Text("0x%03X", (unsigned)code);
                }
                ImGui::EndDragDropSource();
            }
            if (pv->tex.tex && !pv->sheet_overflow) {
                ui_draw_sampler_nearest_begin(dl);
                dl->AddImage((ImTextureID)(intptr_t)pv->tex.tex, o, ImVec2(o.x + msz.x, o.y + msz.y));
                ui_draw_sampler_nearest_end(dl);
            }
            /* prázdná místa barvou pozadí okna (jako v archu) */
            const ImU32 panel = ui_col(UI_COL_PANEL);
            for (unsigned r = 0; r < rows; r++) {
                for (unsigned c = 0; c < l->width; c++) {
                    if (mz1500_pcg_view_layout_code_at(l, c, r) >= 0) continue;
                    const ImVec2 a(o.x + (float)c * cw, o.y + (float)r * cw);
                    dl->AddRectFilled(a, ImVec2(a.x + cw, a.y + cw), panel);
                }
            }
            /* výběr archu jako v archu */
            unsigned c0, r0, c1, r1;
            pv_sel_rect(&c0, &r0, &c1, &r1);
            const ImVec2 a(o.x + (float)c0 * cw, o.y + (float)r0 * cw);
            const ImVec2 b(o.x + (float)(c1 + 1) * cw, o.y + (float)(r1 + 1) * cw);
            const ImU32 black = IM_COL32(0x00, 0x00, 0x00, 0xFF);
            dl->AddRect(ImVec2(a.x - 2.5f, a.y - 2.5f), ImVec2(b.x + 2.5f, b.y + 2.5f), black, 0.0f, 1.0f);
            dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_ACCENT), 0.0f, 2.0f);
            dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), black, 0.0f, 1.0f);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }
    pv_card_end();
}

void pv_screen_right(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4])
{
    pv_scr_card_cell(snap);
    pv_card_mini_sheet(snap, l, colors);
    pv_card_character(snap, l);
}

void pv_screen_status_mid(const st_PCG_SNAPSHOT *snap, char *buf, size_t size)
{
    if (size > 0) buf[0] = 0;
    if (!snap->valid) return;
    const unsigned cell = s_scr.hover_cell >= 0 ? (unsigned)s_scr.hover_cell : s_scr.cur_row * MZ1500_SCREEN_COLS + s_scr.cur_col;
    st_PCG_SCREEN_SRC src;
    pv_scr_src(snap, &src);
    st_PCG_SCREEN_CELL ci;
    if (!mz1500_pcg_screen_cell(&src, cell, &ci)) return;
    if (ci.pcg_enabled) snprintf(buf, size, _("x %u  y %u  PCG 0x%03X"), ci.col, ci.row, ci.pcg_code);
    else snprintf(buf, size, _("x %u  y %u  PCG off"), ci.col, ci.row);
}

#endif /* (MZARCH == 1500) || defined(MZTEST_HEADLESS) */
