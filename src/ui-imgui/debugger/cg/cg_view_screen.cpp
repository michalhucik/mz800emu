/**
 * @file   cg_view_screen.cpp
 * @brief  Tělo okna Character Generator: pohled Screen (mapa textu obrazovky 40 x 25, kurzor buňky, výskyty znaků).
 *
 * Mapa se skládá ze snímku (`snap->scr`: kódy, atributy, offsety řádků, generátor, ze kterého
 * stroj kreslí) čistým modulem cg_screen.c do bufferu barev stroje, převede se na RGBA podle
 * tabulky barev displeje a nahraje jako jedna textura OpenGL 320 x 200 (filtr GL_NEAREST).
 * Textura se přegeneruje jen při změně otisku obsahu. Mřížka, výskyty vybraných znaků, kurzor
 * buňky a hlavičky os se kreslí přes ImDrawList nad texturou. Zvětšení je v celých bodech
 * obrazovky na bod mapy, nezávisle na měřítku UI.
 *
 * Klik na buňku (a posun kurzoru šipkami) vybere v archu znak buňky: index znaku zobrazeného
 * zdroje z glyfu buňky (cg_screen_glyph_to_index()); surový zdroj znaky obrazovky nemá. Když
 * zobrazený zdroj znak nemá, výběr archu se nemění a stavový řádek to řekne. Klávesy úprav
 * znaků se v pohledu Screen nevyřizují (výběr archu není vidět); undo a redo ano
 * (cv_edit_keys()).
 *
 * Soubor počítá i použití znaků obrazovky (cv_screen_usage(), počty buněk podle kódu a sady,
 * jednou za snímek okna), ze kterého tělo nastavuje příznak CG_F_USED znakům archu a karta
 * CHARACTER řádek On screen; kartu CELL kreslí cv_card_cell() (cg_view_cards.cpp).
 *
 * V testech (MZTEST_HEADLESS) se textura nevytváří (bez kontextu GL); mapa je jen vyhrazená
 * plocha s obsluhou myši.
 *
 * Celý obsah souboru je pod `#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)`.
 *
 * @par Vlákna
 * Jen UI vlákno. Snímek čte jen po dobu volání.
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

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "emulator/debugger/cg/cg_screen.h"
#include "i18n.h"
#include "ui-imgui/debugger/cg/cg_view_internal.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/**
 * @brief Stav pohledu Screen (jediná instance).
 *
 * Invarianty: `cur_col` 0 až 39, `cur_row` 0 až 24; `hover_cell` je -1 nebo 0 až 999;
 * `tex_valid == false` vynutí nové složení mapy; `occ` a `n_occ` platí pro otisk `occ_hash`
 * při `occ_valid`. `shown`, `text`, `notice` a `zoom_px` jsou z posledního kreslení levé části.
 */
typedef struct st_CV_SCREEN {
    unsigned cur_col, cur_row;      /**< kurzor buňky */
    int hover_cell;                 /**< buňka pod myší (řádek * 40 + sloupec), -1 = žádná */
    st_CV_ZOOM_ANCHOR anchor;       /**< kotva zvětšení mapy Ctrl + kolečkem */
    st_CV_TEX tex;                  /**< textura mapy 320 x 200 */
    uint32_t tex_hash;              /**< otisk obsahu textury mapy */
    bool tex_valid;                 /**< textura odpovídá `tex_hash` */
    uint32_t occ_hash;              /**< otisk výběru archu, zdroje a textu, pro který platí `occ` */
    bool occ_valid;                 /**< `occ` je spočítané */
    bool occ[CG_SCREEN_CELLS];      /**< buňka má obrys výskytu znaku výběru archu */
    int n_occ;                      /**< počet buněk s obrysem */
    bool shown;                     /**< mapa se v posledním kreslení kreslila */
    int text;                       /**< místo mapy text: 0 žádný, 1 režim MZ-800, 2 text obrazovky není */
    int notice;                     /**< pruh upozornění 0 až 4 */
    int zoom_px;                    /**< skutečné zvětšení mapy; 0 = mapa se nekreslila */
} st_CV_SCREEN;

/** @brief Stav pohledu Screen. */
static st_CV_SCREEN s_scr;

/** @brief Barvy stroje bodů mapy (výstup cg_screen_render()), 64 000 bajtů. */
static uint8_t s_scr_colors[CG_SCREEN_H][CG_SCREEN_W];

/** @brief Buffer RGBA mapy (těsné řádky), 256 000 bajtů. */
static uint8_t s_scr_rgba[CG_SCREEN_H * CG_SCREEN_W * 4u];

/**
 * @brief Použití znaků obrazovky spočítané v jednom snímku okna (cv_screen_usage()).
 *
 * Invarianty: `use` platí při `ok` pro snímek ImGui `frame` a zobrazený zdroj `source`;
 * `frame == -1` vynutí nový výpočet.
 */
typedef struct st_CV_SCREEN_USE {
    uint16_t use[CG_SCREEN_GLYPHS]; /**< počet buněk podle glyfu (sada * 256 + kód) */
    bool ok;                        /**< použití je k dispozici */
    int frame;                      /**< ImGui::GetFrameCount() výpočtu, -1 = neplatí */
    int source;                     /**< zobrazený zdroj při výpočtu */
} st_CV_SCREEN_USE;

static int cv_scr_text_reason(const st_CG_SNAPSHOT *snap);

/** @brief Použití znaků obrazovky. */
static st_CV_SCREEN_USE s_use = {{0}, false, -1, -1};

void cv_screen_cursor(unsigned *col, unsigned *row)
{
    *col = s_scr.cur_col;
    *row = s_scr.cur_row;
}

void cv_screen_set_cursor(unsigned col, unsigned row)
{
    s_scr.cur_col = (col < CG_SCREEN_COLS) ? col : CG_SCREEN_COLS - 1u;
    s_scr.cur_row = (row < CG_SCREEN_ROWS) ? row : CG_SCREEN_ROWS - 1u;
}

bool cv_screen_has_map(const st_CG_SNAPSHOT *snap)
{
    return cv_scr_text_reason(snap) == 0;
}

void cv_screen_reset(void)
{
    const st_CV_TEX tex = s_scr.tex; /* textura se ruší jen v cv_screen_release() (kontext GL) */
    memset(&s_scr, 0, sizeof(s_scr));
    s_scr.tex = tex;
    s_scr.hover_cell = -1;
    s_use.frame = -1;
    s_use.ok = false;
}

void cv_screen_release(void)
{
    cv_tex_release(&s_scr.tex);
    s_scr.tex_valid = false;
    s_scr.occ_valid = false;
    s_use.frame = -1;
}

const uint16_t *cv_screen_usage(const st_CG_SNAPSHOT *snap)
{
    const int frame = ImGui::GetFrameCount();
    const int source = cv_ui()->opts.source;
    if (frame == s_use.frame && source == s_use.source) return s_use.ok ? s_use.use : NULL;
    s_use.frame = frame;
    s_use.source = source;
    const st_CG_SCREEN_SNAP *s = &snap->scr;
    /* použití se počítá podle kódu a sady pro každý zdroj kromě surového, jen když je na obrazovce text */
    s_use.ok = snap->valid && s->available && s->mode != CG_SCR_MZ800_GRAPHICS && source != CG_SOURCE_RAW;
    if (s_use.ok) {
        const st_CG_SCREEN_SRC src = {s->chr, s->attr, NULL, s->row_off, NULL}; /* generátor ani paletu počty nepotřebují */
        cg_screen_usage(&src, s_use.use);
    }
    return s_use.ok ? s_use.use : NULL;
}

int cv_screen_char_use(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, unsigned ch)
{
    const uint16_t *use = cv_screen_usage(snap);
    if (!use) return -1;
    const int g = cg_screen_index_to_glyph(ch, s->sets, s->per_set, cv_source(snap)->first_code);
    return g < 0 ? 0 : (int)use[g];
}

void cv_scr_src(const st_CG_SNAPSHOT *snap, st_CG_SCREEN_SRC *src)
{
    src->chr = snap->scr.chr;
    src->attr = snap->scr.attr;
    src->gen = snap->src[snap->scr.gen_source].data;
    src->row_off = snap->scr.row_off;
    src->palette = snap->scr.palette_on ? snap->scr.palette : NULL;
}

/**
 * @brief Může se mapa kreslit? Jinak vrátí, který text se ukáže místo ní.
 * @param snap Snímek.
 * @return 0 mapa se kreslí, 1 obrazovka je v režimu MZ-800 (text na ní není), 2 text obrazovky není k dispozici.
 */
static int cv_scr_text_reason(const st_CG_SNAPSHOT *snap)
{
    const st_CG_SCREEN_SNAP *s = &snap->scr;
    if (s->mode == CG_SCR_MZ800_GRAPHICS) return 1;
    if (!snap->valid || !s->available || s->gen_source < 0 || s->gen_source >= CG_SOURCE_COUNT) return 2;
    if (!snap->src[s->gen_source].available || snap->src[s->gen_source].bytes < CG_SCREEN_GEN_BYTES) return 2;
    return 0;
}

/**
 * @brief Index znaku zobrazeného zdroje pro glyf obrazovky.
 * @param snap Snímek.
 * @param glyph Glyf `sada * 256 + kód`.
 * @param[out] s Rozvržení zobrazeného zdroje (platí při návratu >= 0).
 * @return Index znaku, nebo -1: zdroj nemá znaky, je surový, nebo glyf nemá (kód mimo rozsah zdroje).
 */
static int cv_scr_glyph_index(const st_CG_SNAPSHOT *snap, unsigned glyph, st_CG_SHEET *s)
{
    if (cv_ui()->opts.source == CG_SOURCE_RAW) return -1; /* surový zdroj kódy obrazovky nemá */
    st_CG_FONT f;
    if (!cv_layout(snap, &f, s)) return -1;
    return cg_screen_glyph_to_index(glyph, s->sets, s->per_set, cv_source(snap)->first_code);
}

/**
 * @brief Kurzor buňky na (col, row) a výběr znaku buňky v archu.
 *
 * Když zobrazený zdroj znak buňky nemá, výběr archu se nemění a stavový řádek ukáže varování.
 *
 * @param snap Snímek s platnou mapou.
 * @param col  Sloupec 0 až 39.
 * @param row  Řádek 0 až 24.
 * @return Index vybraného znaku, nebo -1 (zdroj ho nemá).
 */
static int cv_scr_pick(const st_CG_SNAPSHOT *snap, unsigned col, unsigned row)
{
    s_scr.cur_col = col;
    s_scr.cur_row = row;
    st_CG_SCREEN_SRC src;
    cv_scr_src(snap, &src);
    st_CG_SCREEN_CELL ci;
    if (!cg_screen_cell(&src, col, row, &ci)) return -1;
    st_CG_SHEET s;
    const int idx = cv_scr_glyph_index(snap, ci.glyph, &s);
    if (idx < 0) {
        cv_status_message(_("The displayed source does not hold this character."), UI_STATUS_WARN);
        return -1;
    }
    cv_select_char(&s, (unsigned)idx);
    return idx;
}

void cv_screen_pick(const st_CG_SNAPSHOT *snap, unsigned col, unsigned row)
{
    (void)cv_scr_pick(snap, col, row);
}

/**
 * @brief Složí mapu do textury, když se od minula změnil obsah (text, atributy, offsety řádků, generátor,
 *        paleta MZ-1500, barvy).
 * @param snap Snímek s platnou mapou.
 */
static void cv_scr_update(const st_CG_SNAPSHOT *snap)
{
    const st_CG_SCREEN_SNAP *s = &snap->scr;
    uint32_t h = 2166136261u;
    h = cv_fnv1a(h, s->chr, sizeof(s->chr));
    h = cv_fnv1a(h, s->attr, sizeof(s->attr));
    h = cv_fnv1a(h, s->row_off, sizeof(s->row_off));
    const uint8_t pal_on = s->palette_on ? 1u : 0u;
    h = cv_fnv1a(h, &pal_on, 1);
    h = cv_fnv1a(h, s->palette, sizeof(s->palette));
    h = cv_fnv1a(h, snap->src[s->gen_source].data, CG_SCREEN_GEN_BYTES);
    h = cv_fnv1a(h, snap->color_rgb, sizeof(snap->color_rgb));
    if (s_scr.tex_valid && h == s_scr.tex_hash && (s_scr.tex.tex || s_scr.tex.failed)) return;
    st_CG_SCREEN_SRC src;
    cv_scr_src(snap, &src);
    cg_screen_render(&src, s_scr_colors);
    cg_screen_to_rgba((const uint8_t(*)[CG_SCREEN_W])s_scr_colors, snap->color_rgb, s_scr_rgba, CG_SCREEN_W * 4u);
    cv_tex_upload(&s_scr.tex, s_scr_rgba, CG_SCREEN_W, CG_SCREEN_H);
    s_scr.tex_hash = h;
    s_scr.tex_valid = true;
}

/**
 * @brief Spočítá buňky s obrysem výskytu: glyf buňky patří některému znaku výběru archu.
 *
 * Přepočítává se jen při změně výběru, zdroje, rozvržení, textu nebo volby (otisk). Při vypnuté
 * volbě `scr_hl_sel`, při úpravách textu a u surového zdroje nemá obrys žádná buňka.
 *
 * @param snap Snímek s platnou mapou.
 */
static void cv_scr_occurrences(const st_CG_SNAPSHOT *snap)
{
    const st_CG_VIEW_UI *v = cv_ui();
    st_CG_FONT f;
    st_CG_SHEET s;
    const bool lay = v->opts.source != CG_SOURCE_RAW && cv_layout(snap, &f, &s);
    unsigned c0 = 0, r0 = 0, c1 = 0, r1 = 0;
    cv_sel_rect(&c0, &r0, &c1, &r1);
    const unsigned first = cv_source(snap)->first_code;
    uint32_t h = 2166136261u;
    const int hl = v->opts.scr_hl_sel && !cv_text_on(); /* psaný znak je vybraný, obrys by ho zakryl */
    const int source = v->opts.source;
    const unsigned rect[4] = {c0, r0, c1, r1};
    h = cv_fnv1a(h, &hl, sizeof(hl));
    h = cv_fnv1a(h, &source, sizeof(source));
    h = cv_fnv1a(h, &lay, sizeof(lay));
    h = cv_fnv1a(h, rect, sizeof(rect));
    if (lay) h = cv_fnv1a(h, &s, sizeof(s));
    h = cv_fnv1a(h, &first, sizeof(first));
    h = cv_fnv1a(h, snap->scr.chr, sizeof(snap->scr.chr));
    h = cv_fnv1a(h, snap->scr.attr, sizeof(snap->scr.attr));
    h = cv_fnv1a(h, snap->scr.row_off, sizeof(snap->scr.row_off));
    if (s_scr.occ_valid && h == s_scr.occ_hash) return;
    s_scr.occ_hash = h;
    s_scr.occ_valid = true;
    memset(s_scr.occ, 0, sizeof(s_scr.occ));
    s_scr.n_occ = 0;
    if (!hl || !lay) return;

    /* množina glyfů obrazovky, které odpovídají znakům výběru archu */
    bool want[CG_SCREEN_GLYPHS];
    memset(want, 0, sizeof(want));
    bool any = false;
    for (unsigned r = r0; r <= r1; r++) {
        for (unsigned c = c0; c <= c1; c++) {
            const int ch = cg_sheet_char_at(&s, c, r);
            if (ch < 0) continue;
            const int g = cg_screen_index_to_glyph((unsigned)ch, s.sets, s.per_set, first);
            if (g < 0) continue;
            want[g] = true;
            any = true;
        }
    }
    if (!any) return;
    st_CG_SCREEN_SRC src;
    cv_scr_src(snap, &src);
    for (unsigned row = 0; row < CG_SCREEN_ROWS; row++) {
        for (unsigned col = 0; col < CG_SCREEN_COLS; col++) {
            st_CG_SCREEN_CELL ci;
            if (!cg_screen_cell(&src, col, row, &ci) || !want[ci.glyph]) continue;
            s_scr.occ[ci.cell] = true;
            s_scr.n_occ++;
        }
    }
}

/**
 * @brief Klávesy mapy: šipky posun kurzoru buňky, Home / End začátek a konec řádku (vše s výběrem znaku buňky),
 *        F Freeze, Enter pohled Canvas. Při úpravách textu šipky jen posouvají kurzor a ostatní klávesy píšou
 *        (cv_text_keys()).
 *
 * Volá se jen při fokusu mapy. Navigační klávesy si mapa přivlastní (SetKeyOwner), aby jimi
 * navigace ImGui nepřesouvala fokus. Klávesy s Ctrl a Alt mapa nevyřizuje (undo a redo vyřizuje
 * cv_edit_keys(), globální zkratky s Alt aplikace). Esc obsluhuje rám okna.
 *
 * @param snap  Snímek s platnou mapou.
 * @param owner ID plochy mapy.
 */
static void cv_scr_keys(const st_CG_SNAPSHOT *snap, ImGuiID owner)
{
    static const ImGuiKey k_nav[] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow,
                                     ImGuiKey_Home,      ImGuiKey_End};
    for (ImGuiKey k : k_nav) ImGui::SetKeyOwner(k, owner);
    if (ui_popup_was_open_last_frame()) return;
    if (cv_text_on()) cv_text_keys(snap); /* zamkne klávesy, které píšou (F, Enter) */
    const ImGuiIO &io = ImGui::GetIO();
    if (io.KeyAlt || io.KeyCtrl) return;

    int c = (int)s_scr.cur_col;
    int r = (int)s_scr.cur_row;
    bool moved = false;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, owner)) { c--; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, owner)) { c++; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, owner)) { r--; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, owner)) { r++; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_Home, ImGuiInputFlags_None, owner)) { c = 0; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_End, ImGuiInputFlags_None, owner)) { c = (int)CG_SCREEN_COLS - 1; moved = true; }
    if (moved) {
        if (c < 0) c = 0;
        if (c > (int)CG_SCREEN_COLS - 1) c = (int)CG_SCREEN_COLS - 1;
        if (r < 0) r = 0;
        if (r > (int)CG_SCREEN_ROWS - 1) r = (int)CG_SCREEN_ROWS - 1;
        if (cv_text_on()) cv_screen_set_cursor((unsigned)c, (unsigned)r);
        else (void)cv_scr_pick(snap, (unsigned)c, (unsigned)r);
    }
    if (io.KeyShift) return;
    if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        cv_ui()->frozen = !cv_ui()->frozen;
        ui_window_key_consume(ImGuiKey_F);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
        /* Enter: výběr na plátno (pohled Canvas) */
        cv_ui()->opts.view = CG_VIEW_CANVAS;
        ui_window_key_consume(ImGuiKey_Enter);
        ui_window_key_consume(ImGuiKey_KeypadEnter);
    }
}

/**
 * @brief Bublina nad buňkou: souřadnice a index buňky, znak se sadou, atribut.
 * @param snap Snímek s platnou mapou.
 * @param cell Index buňky 0 až 999.
 */
static void cv_scr_cell_tooltip(const st_CG_SNAPSHOT *snap, unsigned cell)
{
    st_CG_SCREEN_SRC src;
    cv_scr_src(snap, &src);
    st_CG_SCREEN_CELL ci;
    if (!cg_screen_cell(&src, cell % CG_SCREEN_COLS, cell / CG_SCREEN_COLS, &ci)) return;
    char l1[64], l2[64], l3[48];
    snprintf(l1, sizeof(l1), _("Cell %u, %u (%u)"), ci.col, ci.row, ci.cell);
    snprintf(l2, sizeof(l2), _("Character 0x%02X, set %u"), (unsigned)ci.code, ci.set + 1u);
    snprintf(l3, sizeof(l3), _("Attribute 0x%02X"), (unsigned)ci.attr);
    ui_tooltip_showf("%s\n%s\n%s", l1, l2, l3);
}

/**
 * @brief Pruh upozornění nad mapou (nejvýš jeden, v pořadí priority).
 * @param snap Snímek s platnou mapou.
 * @return 0 žádný, 1 DMD 0Ch až 0Fh, 2 rozložení se mění během snímku, 3 obraz kreslí zařízení, 4 vrstva PCG MZ-1500.
 */
static int cv_scr_notice(const st_CG_SNAPSHOT *snap)
{
    const st_CG_SCREEN_SNAP *s = &snap->scr;
    if (s->mode == CG_SCR_MZ800_DMD0C) {
        (void)ui_notice_bar("cg_scr_notice",
                            _("Display mode 0x0C to 0x0F: the machine draws the cells differently; the map shows the characters only."), NULL,
                            NULL);
        return 1;
    }
    if (!s->rows_regular) {
        (void)ui_notice_bar("cg_scr_notice", _("The text layout changes during the frame; the map shows the row start of each text row."), NULL,
                            NULL);
        return 2;
    }
    if (s->device_rows) {
        (void)ui_notice_bar("cg_scr_notice", _("An expansion device draws the screen; the map shows the 40 x 25 text of the machine."), NULL,
                            NULL);
        return 3;
    }
    if (s->pcg1500_layer) {
        (void)ui_notice_bar("cg_scr_notice", _("The PCG layer is on; the map shows the text layer only (see the PCG Editor)."), NULL, NULL);
        return 4;
    }
    return 0;
}

/**
 * @brief Karta s vystředěným textem místo mapy.
 * @param text Přeložený text.
 * @param size Rozměr karty v px.
 */
static void cv_scr_text_card(const char *text, ImVec2 size)
{
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    if (ImGui::BeginChild("##cg_screen_text", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar)) {
        const float wrap = size.x - ui_px(32.0f);
        const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false, wrap > 1.0f ? wrap : 1.0f);
        ImGui::SetCursorPos(ImVec2(floorf((size.x - ts.x) * 0.5f), floorf((size.y - ts.y) * 0.5f)));
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ts.x);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

/**
 * @brief Karta mapy: hlavičky os, textura, mřížka, výskyty, kurzor buňky, obsluha myši a kláves, bublina.
 * @param snap Snímek s platnou mapou.
 * @param size Rozměr karty v px.
 */
static void cv_scr_map(const st_CG_SNAPSHOT *snap, ImVec2 size)
{
    st_CG_VIEW_UI *v = cv_ui();
    st_CG_VIEW_OPTS *o = &v->opts;

    /* hlavičky písmem hlaviček archu: mono, nejméně 12 logických bodů */
    const float hdr_font = UI_FONT_SMALL > 12.0f ? UI_FONT_SMALL : 12.0f;
    ImGui::PushFont(ui_font_mono(), hdr_font);
    const float hdr_w = ceilf(ImGui::CalcTextSize("00").x) + ui_px(12.0f);
    const float hdr_h = ceilf(ImGui::GetFontSize()) + ui_px(8.0f);
    ImGui::PopFont();
    const float pad = ui_px(CG_SHEET_PAD);
    const float sb = ImGui::GetStyle().ScrollbarSize;

    /* zvětšení: celé body obrazovky na bod mapy, nezávisle na měřítku UI */
    const int zoom = cv_fit_zoom(o->scr_zoom, size.x - hdr_w - 2.0f * pad - sb, size.y - hdr_h - 2.0f * pad - sb, CG_SCREEN_W, CG_SCREEN_H);
    const float cell = (float)(zoom * 8);
    s_scr.zoom_px = zoom;

    cv_scr_update(snap);
    cv_scr_occurrences(snap);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0x00, 0x00, 0x00, 0xFF));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    const bool visible = ImGui::BeginChild("##cg_screen", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PopStyleColor(2);
    if (visible) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 smin(floorf(origin.x + hdr_w), floorf(origin.y + hdr_h));
        const ImVec2 ssz((float)CG_SCREEN_COLS * cell, (float)CG_SCREEN_ROWS * cell);
        const ImVec2 smax(smin.x + ssz.x, smin.y + ssz.y);

        /* obsluha myši: plocha mapy jako neviditelné tlačítko (funguje i bez textury) */
        ImGui::SetCursorScreenPos(smin);
        ImGui::InvisibleButton("##cg_screen_hit", ssz);
        ui_test_mark("cg.screen");
        const ImGuiID hit_id = ImGui::GetItemID();
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 m = ImGui::GetIO().MousePos;
        float fc = floorf((m.x - smin.x) / cell);
        float fr = floorf((m.y - smin.y) / cell);
        if (fc < 0.0f) fc = 0.0f;
        if (fr < 0.0f) fr = 0.0f;
        if (fc > (float)(CG_SCREEN_COLS - 1)) fc = (float)(CG_SCREEN_COLS - 1);
        if (fr > (float)(CG_SCREEN_ROWS - 1)) fr = (float)(CG_SCREEN_ROWS - 1);
        const unsigned mc = (unsigned)fc, mr = (unsigned)fr;
        /* výběr buňky jen stiskem myši (aktivace z klávesnice by vybrala buňku pod náhodně stojící myší) */
        int picked = -2;
        if (cv_text_on()) cv_text_mouse(snap, mc, mr, hovered);
        else if (ImGui::IsItemActivated() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) picked = cv_scr_pick(snap, mc, mr);
        s_scr.hover_cell = hovered ? (int)(mr * CG_SCREEN_COLS + mc) : -1;
        /* dvojklik na buňku: znak buňky na plátno (pohled Canvas); buňka, jejíž znak zdroj nemá, pohled nemění */
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && picked >= 0) o->view = CG_VIEW_CANVAS;

        /* Ctrl + kolečko: zvětšení mapy o 1, bod pod kurzorem zůstane pod kurzorem (archu ani plátna se netýká) */
        cv_wheel_zoom(zoom, hovered, hit_id, smin, cell, &o->scr_zoom, &s_scr.anchor);

        if (ImGui::GetFocusID() == hit_id && ImGui::IsWindowFocused()) cv_scr_keys(snap, hit_id);

        if (s_scr.tex.tex) {
            ui_draw_sampler_nearest_begin(dl);
            dl->AddImage((ImTextureID)(intptr_t)s_scr.tex.tex, smin, smax);
            ui_draw_sampler_nearest_end(dl);
        }

        /* mřížka mezi buňkami od 2x */
        if (o->scr_grid && zoom >= 2) {
            const ImU32 thin = ui_col(UI_COL_RAISED);
            for (unsigned c = 1; c < CG_SCREEN_COLS; c++) {
                const float x = smin.x + (float)c * cell + 0.5f;
                dl->AddLine(ImVec2(x, smin.y), ImVec2(x, smax.y), thin);
            }
            for (unsigned r = 1; r < CG_SCREEN_ROWS; r++) {
                const float y = smin.y + (float)r * cell + 0.5f;
                dl->AddLine(ImVec2(smin.x, y), ImVec2(smax.x, y), thin);
            }
        }

        /* výskyty znaků výběru archu: obrys 1 bod jantarovou */
        if (s_scr.n_occ > 0) {
            const ImU32 amber = ui_col(UI_COL_AMBER);
            for (unsigned i = 0; i < CG_SCREEN_CELLS; i++) {
                if (!s_scr.occ[i]) continue;
                const ImVec2 a(smin.x + (float)(i % CG_SCREEN_COLS) * cell, smin.y + (float)(i / CG_SCREEN_COLS) * cell);
                dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(a.x + cell - 0.5f, a.y + cell - 0.5f), amber, 0.0f, 1.0f);
            }
        }

        /* kurzor buňky: obrys 2 px akcentní barvou s černou linkou z obou stran (jako výběr archu) */
        {
            const ImVec2 a(smin.x + (float)s_scr.cur_col * cell, smin.y + (float)s_scr.cur_row * cell);
            const ImVec2 b(a.x + cell, a.y + cell);
            const ImU32 black = IM_COL32(0x00, 0x00, 0x00, 0xFF);
            dl->AddRect(ImVec2(a.x - 2.5f, a.y - 2.5f), ImVec2(b.x + 2.5f, b.y + 2.5f), black, 0.0f, 1.0f);
            dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_ACCENT), 0.0f, 2.0f);
            dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), black, 0.0f, 1.0f);
        }

        if (cv_text_on()) cv_text_draw(dl, smin, cell);

        /* hlavičky os: čísla sloupců a řádků dekadicky po 5 */
        ImGui::PushFont(ui_font_mono(), hdr_font);
        const ImU32 hdr_col = ui_col(UI_COL_TEXT_SECONDARY);
        const float fh = ImGui::GetFontSize();
        for (unsigned c = 0; c < CG_SCREEN_COLS; c += 5) {
            char t[8];
            snprintf(t, sizeof(t), "%u", c);
            dl->AddText(ImVec2(smin.x + (float)c * cell, origin.y + floorf((hdr_h - fh) * 0.5f)), hdr_col, t);
        }
        for (unsigned r = 0; r < CG_SCREEN_ROWS; r += 5) {
            char t[8];
            snprintf(t, sizeof(t), "%u", r);
            dl->AddText(ImVec2(origin.x, smin.y + (float)r * cell + floorf((cell - fh) * 0.5f)), hdr_col, t);
        }
        ImGui::PopFont();

        /* okraj pod a vpravo od mapy */
        ImGui::SetCursorScreenPos(smax);
        ImGui::Dummy(ImVec2(pad, pad));

        if (hovered && s_scr.hover_cell >= 0) cv_scr_cell_tooltip(snap, (unsigned)s_scr.hover_cell);
    }
    ImGui::EndChild();

    /* zmrazení: jantarový rámeček 2 px kolem karty mapy (jako u archu) */
    if (v->frozen) {
        const ImVec2 a = ImGui::GetItemRectMin();
        const ImVec2 b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_AMBER), 0.0f, 2.0f);
    }
}

void cv_screen_left(const st_CG_SNAPSHOT *snap)
{
    s_scr.shown = false;
    s_scr.notice = 0;
    s_scr.zoom_px = 0;
    s_scr.hover_cell = -1;
    s_scr.text = cv_scr_text_reason(snap);
    if (s_scr.cur_col >= CG_SCREEN_COLS) s_scr.cur_col = CG_SCREEN_COLS - 1;
    if (s_scr.cur_row >= CG_SCREEN_ROWS) s_scr.cur_row = CG_SCREEN_ROWS - 1;
    if (s_scr.text == 0) {
        s_scr.notice = cv_scr_notice(snap);
        const ImVec2 sa = ImGui::GetContentRegionAvail();
        cv_scr_map(snap, ImVec2(floorf(sa.x), floorf(sa.y)));
        s_scr.shown = true;
    } else {
        const ImVec2 sa = ImGui::GetContentRegionAvail();
        cv_scr_text_card(s_scr.text == 1 ? _("Screen is in MZ-800 mode: there is no text on the screen.") : _("Screen text is not available."),
                         ImVec2(floorf(sa.x), floorf(sa.y)));
        s_scr.occ_valid = false;
        s_scr.n_occ = 0;
    }
#ifdef MZTEST_HEADLESS
    st_CG_VIEW_UI_TEST *t = cv_test();
    t->scr_shown = s_scr.shown;
    t->scr_text = s_scr.text;
    t->scr_notice = s_scr.notice;
    t->scr_cur_col = (int)s_scr.cur_col;
    t->scr_cur_row = (int)s_scr.cur_row;
    t->scr_hover_cell = s_scr.hover_cell;
    t->scr_zoom_px = s_scr.zoom_px;
    t->scr_occurrences = s_scr.shown ? s_scr.n_occ : 0;
#endif
}

void cv_screen_right(const st_CG_SNAPSHOT *snap)
{
    /* karta CELL: buňka kurzoru, bez platné mapy všude "-" */
    st_CG_SCREEN_CELL ci;
    bool have_cell = false;
    if (cv_scr_text_reason(snap) == 0) {
        st_CG_SCREEN_SRC src;
        cv_scr_src(snap, &src);
        have_cell = cg_screen_cell(&src, s_scr.cur_col, s_scr.cur_row, &ci);
    }
    cv_card_cell(snap, have_cell ? &ci : NULL);
    st_CG_FONT f;
    st_CG_SHEET s;
    if (cv_layout(snap, &f, &s)) cv_cards_canvas(snap, &f, &s);
}

void cv_screen_status_mid(const st_CG_SNAPSHOT *snap, char *buf, size_t size)
{
    buf[0] = 0;
    if (!s_scr.shown || cv_scr_text_reason(snap) != 0) return;
    unsigned col = s_scr.cur_col, row = s_scr.cur_row;
    if (s_scr.hover_cell >= 0) {
        col = (unsigned)s_scr.hover_cell % CG_SCREEN_COLS;
        row = (unsigned)s_scr.hover_cell / CG_SCREEN_COLS;
    }
    st_CG_SCREEN_SRC src;
    cv_scr_src(snap, &src);
    st_CG_SCREEN_CELL ci;
    if (!cg_screen_cell(&src, col, row, &ci)) return;
    snprintf(buf, size, _("x %u  y %u  %u:%02X"), col, row, ci.set + 1u, (unsigned)ci.code);
}

#ifdef MZTEST_HEADLESS
const uint8_t *cg_view_ui_test_screen_colors(void)
{
    return &s_scr_colors[0][0];
}
#endif

#endif /* defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS) */
