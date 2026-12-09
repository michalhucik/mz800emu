/**
 * @file   pcg_view_sprites.cpp
 * @brief  Záložka Sprites okna PCG Editor: seznam spritů, náhled aktivního spritu, ruční skládání z kódů znaků.
 *
 * Sprite je pojmenovaný obdélník W x H buněk s kódy znaků PCG (modul mz1500_pcg_sprite.c);
 * seznam drží dokument okna (pcg_view_project.cpp). Sprite nese jen kódy: kresba se bere
 * z rovin snímku, který okno právě ukazuje, s pohledem a paletou z voleb okna.
 *
 * Rozvržení: vlevo seznam spritů s náhledy (nabídka pravým tlačítkem, dvojklik přejmenuje,
 * tlačítka New, Duplicate, Delete a šipky), uprostřed jméno, rozměr, tlačítka Put character
 * a Clear cell a náhled aktivního spritu (textura (W * 8) x (H * 8), zvětšení Fit nebo 1x až
 * 8x, Ctrl + kolečko, mřížka od 2x, kódy v rozích buněk od 48 px), vpravo karty SPRITE,
 * CHARACTERS (zmenšený arch, z něj se táhne znak na buňku náhledu) a CHARACTER.
 *
 * Soubor drží i dialog Export spritu a znaků výběru archu (zdroj ASM po znacích nebo po
 * rovinách, hex 24 bajtů na znak, u spritu obrázek PNG); otevírá se z karty SPRITE a z karty
 * SELECTION záložky Characters.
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
#include <string>
#include <vector>

#include <glib.h>

#ifndef MZTEST_HEADLESS
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#endif

#include "emulator/debugger/png_encode.h"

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

/** @brief Šířka panelu seznamu spritů v logických px. */
#define PCG_SPR_LIST_W 240.0f
/** @brief Strana náhledu spritu v řádku seznamu v logických px. */
#define PCG_SPR_THUMB 32.0f
/** @brief Nejmenší šířka buňky náhledu (px), od které se do jejího rohu píše kód. */
#define PCG_SPR_LABEL_MIN_PX 48.0f
/** @brief Výchozí rozměr spritu v dialogu New Sprite. */
#define PCG_SPR_NEW_DEFAULT 2

/** @brief Značky ui_test_mark() řádků 0 až 3 seznamu spritů (literály, značka ukládá ukazatel). */
static const char *const k_mark_spr_row[4] = {"pcg.spr_row0", "pcg.spr_row1", "pcg.spr_row2", "pcg.spr_row3"};

/**
 * @brief Stav záložky Sprites (jediná instance).
 *
 * Invarianty: `cur_x`, `cur_y` leží uvnitř aktivního spritu (srovná se při kreslení);
 * `rename_idx` je -1 nebo index přejmenovávaného spritu; `tex_valid == false` vynutí nové
 * vykreslení náhledu.
 */
typedef struct st_PV_SPRITES {
    unsigned cur_x, cur_y;             /**< kurzor buňky náhledu */
    int hover_x, hover_y;              /**< buňka náhledu pod myší, -1 = žádná */
    st_PV_ZOOM_ANCHOR anchor;          /**< kotva zvětšení náhledu Ctrl + kolečkem */
    st_PV_TEX tex;                     /**< textura náhledu aktivního spritu */
    uint32_t tex_hash;                 /**< otisk obsahu textury */
    bool tex_valid;                    /**< textura odpovídá `tex_hash` */
    float group_w[2];                  /**< šířka skupin řady 2 z minulého snímku */
    int rename_idx;                    /**< sprite přejmenovávaný v seznamu, -1 = žádný */
    bool rename_focus;                 /**< při příštím kreslení dát fokus poli přejmenování */
    char rename_buf[64];               /**< text pole přejmenování v seznamu */
    int name_for;                      /**< index spritu, jehož jméno je v `name_buf` (-1 = načíst znovu) */
    char name_buf[64];                 /**< text pole Name nad náhledem */
    bool new_req;                      /**< otevřít dialog New Sprite při příštím kreslení */
    bool new_open;                     /**< dialog New Sprite je otevřený */
    char new_name[64];                 /**< dialog New Sprite: jméno */
    int new_w, new_h;                  /**< dialog New Sprite: rozměr */
    bool del_open;                     /**< potvrzení smazání je otevřené */
    int del_idx;                       /**< sprite ke smazání */
} st_PV_SPRITES;

/** @brief Stav záložky Sprites. */
static st_PV_SPRITES s_spr;

/** @brief Buffer RGBA náhledu spritu (nejvýš 320 x 200 bodů). */
static uint8_t s_spr_rgba[PCG_SPRITE_W_MAX * 8 * PCG_SPRITE_H_MAX * 8 * 4];

/**
 * @brief Formát dialogu Export spritu a znaků (hodnoty 0 až 2 jsou en_PCG_TEXT_FORMAT).
 */
enum en_PV_EXP_FMT {
    PV_EXP_ASM_CHAR = PCG_TEXT_ASM_BY_CHAR,   /**< ASM po znacích */
    PV_EXP_ASM_PLANE = PCG_TEXT_ASM_BY_PLANE, /**< ASM po rovinách */
    PV_EXP_HEX24 = PCG_TEXT_HEX24,            /**< hex 24 bajtů na znak */
    PV_EXP_PNG                                /**< obrázek PNG (jen sprite) */
};

/**
 * @brief Stav dialogu Export spritu a znaků (jediná instance).
 *
 * Volby (formát, mapa, zvětšení, mřížka, průhlednost) platí do konce běhu programu, neukládají
 * se. Invarianty: u zdroje výběru (`selection`) není `fmt` @ref PV_EXP_PNG; `sprite` je index
 * spritu dokumentu ze chvíle otevření (u zdroje spritu).
 */
typedef struct st_PV_TXT_EXPORT {
    bool req;          /**< otevřít modál při příštím kreslení */
    bool open;         /**< modál je otevřený */
    bool selection;    /**< zdroj: true znaky výběru archu, false sprite */
    int sprite;        /**< zdrojový sprite (index v dokumentu) */
    int fmt;           /**< en_PV_EXP_FMT */
    char label[64];    /**< návěští, jak ho uživatel napsal (upraví se mz1500_pcg_asm_label()) */
    bool include_map;  /**< ASM spritu: mapa buněk */
    int scale;         /**< PNG: zvětšení 1 až 8 */
    bool grid;         /**< PNG: mřížka mezi buňkami */
    bool transparent;  /**< PNG: zachovat průhlednost */
} st_PV_TXT_EXPORT;

/** @brief Stav dialogu Export spritu a znaků. */
static st_PV_TXT_EXPORT s_txe;

/** @brief Klíč souborového dialogu exportu spritu a znaků (v aplikaci jedinečný). */
#define PCG_TXT_EXPORT_FD_KEY "PcgTextExportFch"

int pv_sprites_dialog(void)
{
    if (s_txe.open || s_txe.req) return MCP_PCG_WIN_DIALOG_EXPORT;
    if (s_spr.new_open || s_spr.new_req) return MCP_PCG_WIN_DIALOG_NEW_SPRITE;
    if (s_spr.del_open) return MCP_PCG_WIN_DIALOG_DELETE_SPRITE;
    return MCP_PCG_WIN_DIALOG_NONE;
}

void pv_sprites_reset(void)
{
    const st_PV_TEX tex = s_spr.tex; /* textura se ruší jen v pv_sprites_release() (kontext GL) */
    memset(&s_spr, 0, sizeof(s_spr));
    s_spr.tex = tex;
    s_spr.hover_x = s_spr.hover_y = -1;
    s_spr.rename_idx = -1;
    s_spr.name_for = -1;
    s_spr.del_idx = -1;
    memset(&s_txe, 0, sizeof(s_txe));
    s_txe.sprite = -1;
    s_txe.fmt = PV_EXP_ASM_CHAR;
    s_txe.include_map = true;
    s_txe.scale = 2; /* výchozí volby jako export archu */
}

void pv_sprites_release(void)
{
    pv_tex_release(&s_spr.tex);
    s_spr.tex_valid = false;
}

int pv_sprites_add_and_show(const st_PCG_SPRITE *s)
{
    const int idx = pv_doc_add(s);
    if (idx < 0) {
        char msg[96];
        snprintf(msg, sizeof(msg), _("The sprite list is full (%d sprites)."), PCG_SPRITES_MAX);
        pv_status_message(msg, UI_STATUS_ERROR);
        return -1;
    }
    pv_doc_set_active(idx);
    s_spr.cur_x = s_spr.cur_y = 0;
    s_spr.name_for = -1;
    pv_ui()->opts.tab = PCG_VIEW_TAB_SPRITES;
    return idx;
}

/**
 * @brief Aktivní znak archu pro Put character: znak pod kurzorem výběru, jinak první znak výběru.
 * @param l Sestavené rozvržení.
 * @return Kód, -1 = výběr jen z prázdných míst.
 */
static int pv_spr_active_char(const st_PCG_VIEW_ARRANGE *l)
{
    const st_PCG_VIEW_UI *pv = pv_ui();
    const int code = mz1500_pcg_view_layout_code_at(l, pv->cur_c, pv->cur_r);
    return code >= 0 ? code : pv_sel_first_code(l);
}

/**
 * @brief Nastaví buňku aktivního spritu a označí dokument jako změněný.
 * @param x    Sloupec.
 * @param y    Řádek.
 * @param code Kód, nebo -1 = vyprázdnit.
 */
static void pv_spr_set_cell(unsigned x, unsigned y, int code)
{
    st_PCG_SPRITE *s = pv_doc_get(pv_doc_active());
    if (s && mz1500_pcg_sprite_set_cell(s, x, y, code)) pv_doc_touch();
}

/* ================================================================
 * Řada 2 lišty
 * ================================================================ */

void pv_sprites_toolbar_row2(void)
{
    st_PCG_VIEW_OPTS *o = &pv_ui()->opts;
    const float x_end = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float gap = ui_px(UI_ROW_GAP);

    ImGui::BeginGroup();
    const char *zl[PCG_VIEW_ZOOM_MAX + 2] = {_("Fit"), _("Fit width"), "1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};
    int zsel = (o->spr_zoom == PCG_VIEW_ZOOM_FIT) ? 0 : (o->spr_zoom == PCG_VIEW_ZOOM_FIT_WIDTH) ? 1 : o->spr_zoom + 1;
    if (pv_combo_named("##pcg_spr_zoom", _("Zoom: %s"), zl, PCG_VIEW_ZOOM_MAX + 2, &zsel)) {
        o->spr_zoom = (zsel == 0) ? PCG_VIEW_ZOOM_FIT : (zsel == 1) ? PCG_VIEW_ZOOM_FIT_WIDTH : zsel - 1;
    }
    ImGui::EndGroup();
    s_spr.group_w[0] = ImGui::GetItemRectSize().x;
    const float prev_max = ImGui::GetItemRectMax().x;

    pv_group_place(s_spr.group_w[1], ui_px(320.0f), x_end, prev_max);
    ImGui::BeginGroup();
    const char *vl[4] = {_("Color"), _("Blue"), _("Red"), _("Green")};
    (void)pv_combo_named("##pcg_spr_view", _("View: %s"), vl, 4, &o->view);
    ImGui::SameLine(0.0f, gap);
    const char *pl[2] = {_("Machine"), _("Identity")};
    (void)pv_combo_named("##pcg_spr_palette", _("Palette: %s"), pl, 2, &o->palette_mode);
    ImGui::EndGroup();
    s_spr.group_w[1] = ImGui::GetItemRectSize().x;
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
}

/* ================================================================
 * Seznam spritů
 * ================================================================ */

/**
 * @brief Zmenšený náhled spritu do čtverce strany @p side (nejbližší bod, prázdné buňky barvou panelu).
 * @param dl     Seznam kreslení.
 * @param o      Levý horní roh čtverce.
 * @param side   Strana čtverce v px.
 * @param snap   Snímek (roviny).
 * @param s      Sprite.
 * @param colors Barvy indexů.
 */
static void pv_spr_thumb(ImDrawList *dl, ImVec2 o, float side, const st_PCG_SNAPSHOT *snap, const st_PCG_SPRITE *s,
                         const uint8_t colors[8][4])
{
    const unsigned dw = s->w * 8u, dh = s->h * 8u;
    const float scale = fminf(side / (float)dw, side / (float)dh);
    /* počet bodů náhledu: celý sprite, nejvýš strana čtverce v px */
    const unsigned tw = (unsigned)fmaxf(1.0f, floorf((float)dw * scale));
    const unsigned th = (unsigned)fmaxf(1.0f, floorf((float)dh * scale));
    const float px = (float)dw * scale / (float)tw;
    const float py = (float)dh * scale / (float)th;
    dl->AddRectFilled(o, ImVec2(o.x + side, o.y + side), IM_COL32(0x00, 0x00, 0x00, 0xFF));
    const en_PCG_VIEW_PLANES view = (en_PCG_VIEW_PLANES)pv_ui()->opts.view;
    for (unsigned ty = 0; ty < th; ty++) {
        const unsigned sy = ty * dh / th;
        for (unsigned tx = 0; tx < tw; tx++) {
            const unsigned sx = tx * dw / tw;
            const int code = s->cell[sy / 8u][sx / 8u];
            const ImVec2 a(o.x + (float)tx * px, o.y + (float)ty * py);
            if (code < 0) {
                dl->AddRectFilled(a, ImVec2(a.x + px, a.y + py), ui_col(UI_COL_PANEL));
                continue;
            }
            unsigned idx = mz1500_pcg_view_pixel_index(snap->plane, (unsigned)code, sx % 8u, sy % 8u);
            if (view != PCG_VIEW_COLOR) idx &= (view == PCG_VIEW_BLUE) ? 1u : (view == PCG_VIEW_RED) ? 2u : 4u;
            if (colors[idx][3] == 0) continue;
            dl->AddRectFilled(a, ImVec2(a.x + px, a.y + py), IM_COL32(colors[idx][0], colors[idx][1], colors[idx][2], 0xFF));
        }
    }
}

/** @brief Začne přejmenování spritu v seznamu. */
static void pv_spr_begin_rename(int i)
{
    const st_PCG_SPRITE *s = pv_doc_get(i);
    if (!s) return;
    s_spr.rename_idx = i;
    snprintf(s_spr.rename_buf, sizeof(s_spr.rename_buf), "%s", s->name);
    s_spr.rename_focus = true;
}

bool pv_sprites_rename(int i, const char *name)
{
    const bool ok = pv_doc_rename(i, name);
    if (!ok) pv_status_message(_("The name is empty, too long, or used by another sprite."), UI_STATUS_ERROR);
    s_spr.name_for = -1;
    return ok;
}

/** @brief Krátké jméno pv_sprites_rename() pro vnitřní použití v tomto souboru. */
#define pv_spr_rename(i, name) ((void)pv_sprites_rename((i), (name)))

int pv_sprites_duplicate(int i)
{
    if (!pv_doc_get(i)) return -1;
    const int k = pv_doc_duplicate(i);
    if (k >= 0) pv_doc_set_active(k);
    return k;
}

/** @brief Akce nad spritem ze seznamu (tlačítka a nabídka). */
enum en_PV_SPR_ACTION {
    PV_SPR_NONE = 0, /**< nic */
    PV_SPR_DUP,      /**< zkopírovat */
    PV_SPR_DEL,      /**< smazat (s potvrzením) */
    PV_SPR_UP,       /**< posunout nahoru */
    PV_SPR_DOWN,     /**< posunout dolů */
    PV_SPR_RENAME    /**< přejmenovat v řádku */
};

/**
 * @brief Provede akci nad spritem.
 * @param act Akce (en_PV_SPR_ACTION).
 * @param i   Index spritu.
 */
static void pv_spr_action(int act, int i)
{
    if (!pv_doc_get(i)) return;
    switch (act) {
        case PV_SPR_DUP:
            (void)pv_sprites_duplicate(i);
            break;
        case PV_SPR_DEL:
            s_spr.del_idx = i;
            s_spr.del_open = true;
            break;
        case PV_SPR_UP:
            (void)pv_doc_move(i, -1);
            break;
        case PV_SPR_DOWN:
            (void)pv_doc_move(i, +1);
            break;
        case PV_SPR_RENAME:
            pv_spr_begin_rename(i);
            break;
        default:
            break;
    }
    s_spr.name_for = -1;
}

/**
 * @brief Panel seznamu: nadpis s počtem, řádky s náhledem, jménem a rozměrem, tlačítka pod seznamem.
 * @param snap   Platný snímek.
 * @param colors Barvy indexů.
 * @param size   Rozměr panelu.
 */
static void pv_spr_list(const st_PCG_SNAPSHOT *snap, const uint8_t colors[8][4], ImVec2 size)
{
    if (!ImGui::BeginChild("##pcg_spr_list_panel", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::EndChild();
        return;
    }
    const unsigned n = pv_doc_count();
    /* nadpis SPRITES a počet vpravo (jako nadpis karty) */
    {
        char upper[64];
        ui_text_upper(upper, (int)sizeof(upper), _("Sprites"));
        char cnt[16];
        snprintf(cnt, sizeof(cnt), "%u", n);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        ImGui::PushFont(ui_font_bold(), UI_FONT_SMALL);
        const ImVec2 ts = ImGui::CalcTextSize(upper);
        dl->AddText(p, ui_col(UI_COL_TEXT_SECONDARY), upper);
        ImGui::PopFont();
        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
        const ImVec2 cs = ImGui::CalcTextSize(cnt);
        dl->AddText(ImVec2(floorf(p.x + w - cs.x), p.y), ui_col(UI_COL_TEXT_SECONDARY), cnt);
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(w, ceilf(ts.y) + ui_px(UI_ROW_GAP)));
    }

    const float btn_h = ui_px(UI_CONTROL_H) + ui_px(UI_ROW_GAP);
    const float list_h = fmaxf(1.0f, ImGui::GetContentRegionAvail().y - btn_h);
    int act = PV_SPR_NONE, act_idx = -1;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui_col(UI_COL_CARD));
    if (ImGui::BeginChild("##pcg_spr_list", ImVec2(0.0f, list_h), ImGuiChildFlags_Borders, 0)) {
        if (n == 0) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
            ImGui::TextWrapped("%s", _("No sprites yet. Grab one from the screen, make one from a character selection, or create a new one with +."));
            ImGui::PopStyleColor();
        }
        const float thumb = ui_px(PCG_SPR_THUMB);
        const float pad = ui_px(4.0f);
        const float row_h = thumb + 2.0f * pad;
        for (unsigned i = 0; i < n; i++) {
            const st_PCG_SPRITE *s = pv_doc_get((int)i);
            ImGui::PushID((int)i);
            const ImVec2 rp = ImGui::GetCursorScreenPos();
            const bool active = (int)i == pv_doc_active();
            if (ImGui::Selectable("##pcg_spr_row", active, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0.0f, row_h))) {
                pv_doc_set_active((int)i);
                s_spr.name_for = -1;
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) pv_spr_begin_rename((int)i);
            }
            if (i < 4) ui_test_mark(k_mark_spr_row[i]);
            if (ImGui::BeginPopupContextItem("##pcg_spr_ctx")) {
                pv_doc_set_active((int)i);
                if (ImGui::MenuItem(_L("Rename##pcg_spr_ctx_rename"))) act = PV_SPR_RENAME, act_idx = (int)i;
                if (ImGui::MenuItem(_L("Duplicate##pcg_spr_ctx_dup"))) act = PV_SPR_DUP, act_idx = (int)i;
                if (ImGui::MenuItem(_L("Delete##pcg_spr_ctx_del"))) act = PV_SPR_DEL, act_idx = (int)i;
                ImGui::Separator();
                if (ImGui::MenuItem(_L("Move up##pcg_spr_ctx_up"), NULL, false, i > 0)) act = PV_SPR_UP, act_idx = (int)i;
                if (ImGui::MenuItem(_L("Move down##pcg_spr_ctx_down"), NULL, false, i + 1 < n)) act = PV_SPR_DOWN, act_idx = (int)i;
                ImGui::EndPopup();
            }
            const ImVec2 after = ImGui::GetCursorScreenPos();
            ImDrawList *dl = ImGui::GetWindowDrawList();
            pv_spr_thumb(dl, ImVec2(rp.x + pad, rp.y + pad), thumb, snap, s, colors);
            const float tx = rp.x + pad + thumb + ui_px(UI_ROW_GAP);
            if (s_spr.rename_idx == (int)i) {
                ImGui::SetCursorScreenPos(ImVec2(tx, rp.y + pad));
                ImGui::SetNextItemWidth(fmaxf(40.0f, ImGui::GetContentRegionAvail().x));
                if (s_spr.rename_focus) {
                    ImGui::SetKeyboardFocusHere();
                    s_spr.rename_focus = false;
                }
                const bool done = ImGui::InputText("##pcg_spr_rename", s_spr.rename_buf, sizeof(s_spr.rename_buf),
                                                   ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
                /* Enter a ztráta fokusu po změně ukládají; Esc a odchod beze změny ne */
                if (done || ImGui::IsItemDeactivatedAfterEdit()) {
                    if (!ImGui::IsKeyPressed(ImGuiKey_Escape, false)) pv_spr_rename((int)i, s_spr.rename_buf);
                    s_spr.rename_idx = -1;
                } else if (ImGui::IsItemDeactivated()) {
                    s_spr.rename_idx = -1;
                }
                ImGui::SetCursorScreenPos(after);
            } else {
                dl->AddText(ImVec2(tx, rp.y + pad), ui_col(UI_COL_TEXT), s->name);
                char sz[32];
                snprintf(sz, sizeof(sz), _("%u x %u"), s->w, s->h);
                ImGui::PushFont(NULL, UI_FONT_SMALL);
                dl->AddText(ImVec2(tx, rp.y + pad + ImGui::GetFontSize() + ui_px(4.0f)), ui_col(UI_COL_TEXT_SECONDARY), sz);
                ImGui::PopFont();
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ui_test_mark("pcg.sprite_list");

    /* tlačítka pod seznamem: New, Duplicate, Delete, nahoru, dolů (ikony s bublinou; panel je úzký) */
    const int a = pv_doc_active();
    if (ui_tool_icon_button("##pcg_spr_new", ICON_LC_PLUS, "+", _("New sprite..."))) s_spr.new_req = true;
    ui_test_mark("pcg.spr_new");
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    ImGui::BeginDisabled(a < 0);
    if (ui_tool_icon_button("##pcg_spr_dup", ICON_LC_COPY_PLUS, "D", _("Duplicate"))) act = PV_SPR_DUP, act_idx = a;
    ui_test_mark("pcg.spr_dup");
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    if (ui_tool_icon_button("##pcg_spr_del", ICON_LC_TRASH_2, "x", _("Delete..."))) act = PV_SPR_DEL, act_idx = a;
    ui_test_mark("pcg.spr_del");
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    ImGui::BeginDisabled(a <= 0);
    if (ui_tool_icon_button("##pcg_spr_up", ICON_LC_ARROW_UP, "^", _("Move up"))) act = PV_SPR_UP, act_idx = a;
    ui_test_mark("pcg.spr_up");
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    ImGui::BeginDisabled(a < 0 || a + 1 >= (int)n);
    if (ui_tool_icon_button("##pcg_spr_down", ICON_LC_ARROW_DOWN, "v", _("Move down"))) act = PV_SPR_DOWN, act_idx = a;
    ui_test_mark("pcg.spr_down");
    ImGui::EndDisabled();
    ImGui::EndChild();

    if (act != PV_SPR_NONE) pv_spr_action(act, act_idx);
}

/* ================================================================
 * Náhled aktivního spritu
 * ================================================================ */

/**
 * @brief Vykreslí aktivní sprite do textury, když se od minula změnil obsah.
 * @param snap   Platný snímek.
 * @param s      Sprite.
 * @param colors Barvy indexů.
 */
static void pv_spr_tex_update(const st_PCG_SNAPSHOT *snap, const st_PCG_SPRITE *s, const uint8_t colors[8][4])
{
    uint32_t h = 2166136261u;
    h = pv_fnv1a(h, snap->plane, sizeof(snap->plane));
    h = pv_fnv1a(h, &s->w, sizeof(s->w));
    h = pv_fnv1a(h, &s->h, sizeof(s->h));
    h = pv_fnv1a(h, s->cell, sizeof(s->cell));
    h = pv_fnv1a(h, colors, 8 * 4);
    h = pv_fnv1a(h, &pv_ui()->opts.view, sizeof(pv_ui()->opts.view));
    if (s_spr.tex_valid && h == s_spr.tex_hash && (s_spr.tex.tex || s_spr.tex.failed)) return;
    const unsigned w = s->w * 8u, hh = s->h * 8u;
    mz1500_pcg_sprite_render(snap->plane, s, (en_PCG_VIEW_PLANES)pv_ui()->opts.view, colors, s_spr_rgba, (size_t)w * 4u);
    pv_tex_upload(&s_spr.tex, s_spr_rgba, w, hh);
    s_spr.tex_hash = h;
    s_spr.tex_valid = true;
}

/**
 * @brief Klávesy náhledu při jeho fokusu: šipky posouvají kurzor buňky, Enter vloží aktivní znak, Delete buňku vyprázdní.
 * @param owner ID plochy náhledu.
 * @param s     Aktivní sprite.
 * @param l     Sestavené rozvržení archu (aktivní znak).
 */
static void pv_spr_keys(ImGuiID owner, const st_PCG_SPRITE *s, const st_PCG_VIEW_ARRANGE *l)
{
    static const ImGuiKey k_own[] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow,
                                     ImGuiKey_Enter,     ImGuiKey_KeypadEnter, ImGuiKey_Delete};
    for (ImGuiKey k : k_own) ImGui::SetKeyOwner(k, owner);
    if (ui_popup_was_open_last_frame()) return;
    int x = (int)s_spr.cur_x, y = (int)s_spr.cur_y;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, owner)) x--;
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, owner)) x++;
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, owner)) y--;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, owner)) y++;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x > (int)s->w - 1) x = (int)s->w - 1;
    if (y > (int)s->h - 1) y = (int)s->h - 1;
    s_spr.cur_x = (unsigned)x;
    s_spr.cur_y = (unsigned)y;
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false, owner) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false, owner)) {
        const int code = pv_spr_active_char(l);
        if (code >= 0) pv_spr_set_cell(s_spr.cur_x, s_spr.cur_y, code);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false, owner)) pv_spr_set_cell(s_spr.cur_x, s_spr.cur_y, PCG_SPRITE_EMPTY);
}

/**
 * @brief Karta náhledu: textura, prázdné buňky, mřížka, kódy v rozích, kurzor buňky, myš, klávesy a puštění znaku.
 * @param snap   Platný snímek.
 * @param s      Aktivní sprite.
 * @param l      Sestavené rozvržení archu.
 * @param colors Barvy indexů.
 * @param size   Rozměr karty.
 */
static void pv_spr_view(const st_PCG_SNAPSHOT *snap, const st_PCG_SPRITE *s, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4],
                        ImVec2 size)
{
    st_PCG_VIEW_UI *pv = pv_ui();
    const float pad = ui_px(PCG_SHEET_PAD);
    const float sb = ImGui::GetStyle().ScrollbarSize;
    const int zoom = pv_fit_zoom(pv->opts.spr_zoom, size.x - 2.0f * pad - sb, size.y - 2.0f * pad - sb, s->w * 8u, s->h * 8u);
    const float cell = (float)(zoom * 8);
    pv_spr_tex_update(snap, s, colors);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0x00, 0x00, 0x00, 0xFF));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    const bool visible = ImGui::BeginChild("##pcg_spr_view", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PopStyleColor(2);
    if (visible) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 smin(floorf(origin.x + pad), floorf(origin.y + pad));
        const ImVec2 ssz((float)s->w * cell, (float)s->h * cell);
        const ImVec2 smax(smin.x + ssz.x, smin.y + ssz.y);
        ImGui::SetCursorScreenPos(smin);
        ImGui::InvisibleButton("##pcg_spr_hit", ssz);
        ui_test_mark("pcg.sprite_view");
        const ImGuiID hit_id = ImGui::GetItemID();
        const bool hovered = ImGui::IsItemHovered();
        const ImVec2 m = ImGui::GetIO().MousePos;
        int mx = (int)floorf((m.x - smin.x) / cell), my = (int)floorf((m.y - smin.y) / cell);
        if (mx < 0) mx = 0;
        if (my < 0) my = 0;
        if (mx > (int)s->w - 1) mx = (int)s->w - 1;
        if (my > (int)s->h - 1) my = (int)s->h - 1;
        /* klik myší (ne aktivace klávesnicí) vybere buňku; buňka s kódem vybere i znak v archu */
        if (ImGui::IsItemActivated() && ImGui::GetIO().MouseDown[ImGuiMouseButton_Left]) {
            s_spr.cur_x = (unsigned)mx;
            s_spr.cur_y = (unsigned)my;
            const int code = s->cell[my][mx];
            if (code >= 0) pv_select_code(l, (unsigned)code);
        }
        /* puštění znaku z mini-archu na buňku */
        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload *pl = ImGui::AcceptDragDropPayload(PCG_DND_CODE)) {
                int code = -1;
                if (pl->DataSize == (int)sizeof(int)) memcpy(&code, pl->Data, sizeof(int));
                if (code >= 0 && code < MZ1500_PCG_CHARS) {
                    s_spr.cur_x = (unsigned)mx;
                    s_spr.cur_y = (unsigned)my;
                    pv_spr_set_cell((unsigned)mx, (unsigned)my, code);
                }
            }
            ImGui::EndDragDropTarget();
        }
        s_spr.hover_x = hovered ? mx : -1;
        s_spr.hover_y = hovered ? my : -1;
        pv_wheel_zoom(&pv->opts.spr_zoom, &s_spr.anchor, zoom, hovered, hit_id, smin, cell);
        if (ImGui::GetFocusID() == hit_id && ImGui::IsWindowFocused()) pv_spr_keys(hit_id, s, l);

        if (s_spr.tex.tex) {
            ui_draw_sampler_nearest_begin(dl);
            dl->AddImage((ImTextureID)(intptr_t)s_spr.tex.tex, smin, smax);
            ui_draw_sampler_nearest_end(dl);
        }
        /* prázdné buňky barvou pozadí okna (jako prázdná místa archu) */
        for (unsigned y = 0; y < s->h; y++)
            for (unsigned x = 0; x < s->w; x++) {
                if (s->cell[y][x] >= 0) continue;
                const ImVec2 a(smin.x + (float)x * cell, smin.y + (float)y * cell);
                dl->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), ui_col(UI_COL_PANEL));
            }
        if (zoom >= 2) {
            const ImU32 thin = ui_col(PCG_GRID_COL);
            for (unsigned x = 1; x < s->w; x++) {
                const float gx = smin.x + (float)x * cell + 0.5f;
                dl->AddLine(ImVec2(gx, smin.y), ImVec2(gx, smax.y), thin);
            }
            for (unsigned y = 1; y < s->h; y++) {
                const float gy = smin.y + (float)y * cell + 0.5f;
                dl->AddLine(ImVec2(smin.x, gy), ImVec2(smax.x, gy), thin);
            }
        }
        if (cell >= ui_px(PCG_SPR_LABEL_MIN_PX)) {
            ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
            for (unsigned y = 0; y < s->h; y++)
                for (unsigned x = 0; x < s->w; x++) {
                    if (s->cell[y][x] < 0) continue;
                    char t[8];
                    snprintf(t, sizeof(t), "%03X", (unsigned)s->cell[y][x]);
                    dl->AddText(ImVec2(smin.x + (float)x * cell + 3.0f, smin.y + (float)y * cell + 2.0f), ui_col(UI_COL_TEXT_SECONDARY), t);
                }
            ImGui::PopFont();
        }
        /* kurzor buňky: obrys jako výběr v archu */
        {
            const ImVec2 a(smin.x + (float)s_spr.cur_x * cell, smin.y + (float)s_spr.cur_y * cell);
            const ImVec2 b(a.x + cell, a.y + cell);
            const ImU32 black = IM_COL32(0x00, 0x00, 0x00, 0xFF);
            dl->AddRect(ImVec2(a.x - 2.5f, a.y - 2.5f), ImVec2(b.x + 2.5f, b.y + 2.5f), black, 0.0f, 1.0f);
            dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_ACCENT), 0.0f, 2.0f);
            dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), black, 0.0f, 1.0f);
        }
        ImGui::SetCursorScreenPos(smax);
        ImGui::Dummy(ImVec2(pad, pad));
        if (hovered) {
            const int code = s->cell[my][mx];
            if (code >= 0) ui_tooltip_showf(_("Cell %d, %d: 0x%03X"), mx, my, (unsigned)code);
            else ui_tooltip_showf(_("Cell %d, %d: empty"), mx, my);
        }
    }
    ImGui::EndChild();
#ifdef MZTEST_HEADLESS
    pv_test()->spr_zoom = zoom;
#endif
}

/**
 * @brief Střed levé části: jméno, rozměr, Put character, Clear cell a náhled aktivního spritu.
 * @param snap   Platný snímek.
 * @param l      Sestavené rozvržení archu.
 * @param colors Barvy indexů.
 * @param size   Rozměr středu.
 */
static void pv_spr_center(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4], ImVec2 size)
{
    if (!ImGui::BeginChild("##pcg_spr_center", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::EndChild();
        return;
    }
    const int ai = pv_doc_active();
    st_PCG_SPRITE *s = pv_doc_get(ai);
    if (!s) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
        ImGui::TextWrapped("%s", _("No sprite selected."));
        ImGui::PopStyleColor();
        ImGui::EndChild();
        return;
    }
    if (s_spr.cur_x >= s->w) s_spr.cur_x = s->w - 1;
    if (s_spr.cur_y >= s->h) s_spr.cur_y = s->h - 1;
    const float gap = ui_px(UI_ROW_GAP);

    /* Name: převezme se Enterem nebo po dokončení úpravy; neplatné jméno se nepřijme */
    pv_label_control_h(_("Name"));
    ImGui::SameLine(0.0f, gap);
    /* pole se plní jménem spritu, jen když se zrovna neupravuje */
    if (s_spr.name_for != ai && ImGui::GetActiveID() != ImGui::GetID("##pcg_spr_name")) {
        snprintf(s_spr.name_buf, sizeof(s_spr.name_buf), "%s", s->name);
        s_spr.name_for = ai;
    }
    ImGui::SetNextItemWidth(ui_px(220.0f));
    const bool done = ImGui::InputText("##pcg_spr_name", s_spr.name_buf, sizeof(s_spr.name_buf), ImGuiInputTextFlags_EnterReturnsTrue);
    ui_test_mark("pcg.spr_name");
    if (done || ImGui::IsItemDeactivatedAfterEdit()) {
        if (!ImGui::IsKeyPressed(ImGuiKey_Escape, false) && strcmp(s_spr.name_buf, s->name) != 0) pv_spr_rename(ai, s_spr.name_buf);
        s_spr.name_for = -1;
    } else if (ImGui::IsItemDeactivated()) {
        s_spr.name_for = -1;
    }

    /* Size: W x H */
    ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    pv_label_control_h(_("Size"));
    ImGui::SameLine(0.0f, gap);
    int w = (int)s->w, h = (int)s->h;
    bool resized = ui_stepper_int("##pcg_spr_w", &w, 1, PCG_SPRITE_W_MAX, 1, NULL);
    ui_test_mark("pcg.spr_w");
    ImGui::SameLine(0.0f, gap);
    pv_label_control_h("x");
    ImGui::SameLine(0.0f, gap);
    resized |= ui_stepper_int("##pcg_spr_h", &h, 1, PCG_SPRITE_H_MAX, 1, NULL);
    ui_test_mark("pcg.spr_h");
    if (resized && mz1500_pcg_sprite_resize(s, (unsigned)w, (unsigned)h)) pv_doc_touch();

    /* Put character, Clear cell */
    const int code = pv_spr_active_char(l);
    ImGui::BeginDisabled(code < 0);
    if (ui_button(_L("Put character##pcg_spr_put"), UI_BUTTON_DEFAULT) && code >= 0) pv_spr_set_cell(s_spr.cur_x, s_spr.cur_y, code);
    ui_test_mark("pcg.spr_put");
    ImGui::EndDisabled();
    ui_tooltip(_("Put the active character of the sheet into the cell (Enter)"));
    ImGui::SameLine(0.0f, gap);
    if (ui_button(_L("Clear cell##pcg_spr_clear"), UI_BUTTON_DEFAULT)) pv_spr_set_cell(s_spr.cur_x, s_spr.cur_y, PCG_SPRITE_EMPTY);
    ui_test_mark("pcg.spr_clear");
    ui_tooltip(_("Empty the cell (Delete)"));
    ImGui::Dummy(ImVec2(1.0f, gap * 0.5f));

    const ImVec2 va = ImGui::GetContentRegionAvail();
    pv_spr_view(snap, s, l, colors, ImVec2(floorf(va.x), floorf(fmaxf(1.0f, va.y))));
    ImGui::EndChild();
}

/* ================================================================
 * Dialogy
 * ================================================================ */

/** @brief Dialog New Sprite (modál): Name, Width, Height; Cancel a Create. */
static void pv_spr_new_modal(void)
{
    char title[128];
    snprintf(title, sizeof(title), "%s###pcg_spr_new_dlg", _("New Sprite"));
    if (s_spr.new_req) {
        pv_doc_unique_name("sprite", s_spr.new_name, sizeof(s_spr.new_name));
        s_spr.new_w = s_spr.new_h = PCG_SPR_NEW_DEFAULT;
        ImGui::OpenPopup(title);
        s_spr.new_req = false;
    }
    s_spr.new_open = false;
    ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar();
        return;
    }
    s_spr.new_open = true;
    ui_layout_push();
    bool close = false;
    const bool name_ok = mz1500_pcg_sprite_name_valid(s_spr.new_name);
    const char *labels[3] = {_("Name"), _("Width"), _("Height")};
    if (ui_form_begin("pcg_spr_new_form", labels, 3)) {
        ui_form_row(labels[0]);
        ImGui::SetNextItemWidth(ui_px(220.0f));
        (void)ImGui::InputText("##pcg_spr_new_name", s_spr.new_name, sizeof(s_spr.new_name));
        if (!name_ok) ui_form_hint(_("1 to 31 bytes, no control characters."));
        ui_form_row(labels[1]);
        (void)ui_stepper_int("##pcg_spr_new_w", &s_spr.new_w, 1, PCG_SPRITE_W_MAX, 1, "1 - 40");
        ui_test_mark("pcg.spr_new_w");
        ui_form_row(labels[2]);
        (void)ui_stepper_int("##pcg_spr_new_h", &s_spr.new_h, 1, PCG_SPRITE_H_MAX, 1, "1 - 25");
        ui_test_mark("pcg.spr_new_h");
        ui_form_end();
    }
    const char *cancel_lbl = _L("Cancel##pcg_spr_new_cancel");
    const char *create_lbl = _L("Create##pcg_spr_new_create");
    const char *buttons[2] = {cancel_lbl, create_lbl};
    ui_dialog_footer_begin(NULL, buttons, 2);
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT)) close = true;
    ImGui::BeginDisabled(!name_ok);
    const bool create = ui_dialog_footer_button(create_lbl, UI_BUTTON_PRIMARY);
    ImGui::EndDisabled();
    ui_test_mark("pcg.spr_new_create");
    ui_dialog_footer_end();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true;
    if (create && !close && name_ok) {
        st_PCG_SPRITE ns;
        if (mz1500_pcg_sprite_init(&ns, s_spr.new_name, (unsigned)s_spr.new_w, (unsigned)s_spr.new_h)) (void)pv_sprites_add_and_show(&ns);
        close = true;
    }
    ui_layout_pop();
    if (close) {
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
        s_spr.new_open = false;
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

/** @brief Potvrzení smazání spritu (destruktivní). */
static void pv_spr_delete_confirm(void)
{
    const st_PCG_SPRITE *s = pv_doc_get(s_spr.del_idx);
    char text[160];
    snprintf(text, sizeof(text), _("Delete the sprite %s?"), s ? s->name : "");
    const int r = ui_confirm_modal("pcg_spr_del", &s_spr.del_open, _("Delete Sprite"), text, _L("Delete##pcg_spr_del_ok"), true);
    if (r == 1 && s) pv_sprites_delete(s_spr.del_idx);
}

void pv_sprites_delete(int i)
{
    (void)pv_doc_remove(i);
    s_spr.name_for = -1;
    s_spr.rename_idx = -1;
}

/* ================================================================
 * Export spritu a znaků (ASM, hex, PNG)
 * ================================================================ */

/**
 * @brief Výchozí návěští zdroje: jméno spritu upravené na návěští, u výběru `pcg_selection`.
 * @param selection Zdroj je výběr archu.
 * @param sprite    Index spritu (u zdroje spritu).
 * @param[out] out  Výstup; nesmí být NULL.
 * @param size      Velikost výstupu.
 */
void pv_txe_default_label(bool selection, int sprite, char *out, size_t size)
{
    const st_PCG_SPRITE *s = selection ? NULL : pv_doc_get(sprite);
    if (s) mz1500_pcg_asm_label(s->name, out, size);
    else snprintf(out, size, "%s", "pcg_selection"); /* návěští se nepřekládá */
}

/**
 * @brief Složí textový export (mz1500_pcg_export_text()) nad rovinami snímku.
 *
 * Zdroj výběr: kódy výběru archu po řádcích pozic bez prázdných míst (pv_sel_codes()).
 * Zdroj sprite: jedinečné kódy spritu v pořadí prvního výskytu (mz1500_pcg_sprite_chars()),
 * u ASM a @p include_map i mapa buněk.
 *
 * @param snap        Platný snímek.
 * @param l           Sestavené rozvržení archu.
 * @param selection   Zdroj je výběr archu.
 * @param sprite      Index spritu (u zdroje spritu).
 * @param fmt         Tvar textu (en_PCG_TEXT_FORMAT).
 * @param label       Návěští (upraví se v modulu).
 * @param include_map Mapa buněk spritu.
 * @param[out] out_len Délka textu bez nuly; smí být NULL.
 * @return Text ukončený nulou (uvolnit g_free()); NULL bez zdroje (sprite neexistuje, výběr jen z prázdných míst).
 */
char *pv_txe_compose(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, bool selection, int sprite, int fmt, const char *label,
                     bool include_map, size_t *out_len)
{
    static uint16_t codes[MZ1500_PCG_CHARS]; /* sprite má nejvýš 1000 různých kódů */
    const st_PCG_SPRITE *map = NULL;
    unsigned n = 0;
    if (selection) {
        n = pv_sel_codes(l, codes);
        if (n == 0) return NULL;
    } else {
        const st_PCG_SPRITE *s = pv_doc_get(sprite);
        if (!s) return NULL;
        n = mz1500_pcg_sprite_chars(s, codes);
        if (include_map && fmt != PCG_TEXT_HEX24) map = s;
    }
    const size_t len = mz1500_pcg_export_text(snap->plane, codes, n, map, label, (en_PCG_TEXT_FORMAT)fmt, NULL, 0);
    char *buf = (char *)g_malloc(len + 1u);
    (void)mz1500_pcg_export_text(snap->plane, codes, n, map, label, (en_PCG_TEXT_FORMAT)fmt, buf, len + 1u);
    if (out_len) *out_len = len;
    return buf;
}

/**
 * @brief Složí obrázek spritu (mz1500_pcg_sprite_export_compose(), pohled a paleta z voleb okna) a zakóduje ho do PNG.
 * @param snap        Platný snímek.
 * @param s           Sprite.
 * @param scale       Zvětšení 1 až 8.
 * @param grid        Mřížka mezi buňkami.
 * @param transparent Zachovat průhlednost.
 * @param[out] out_len Délka PNG; nesmí být NULL.
 * @param[out] out_w   Šířka obrázku; smí být NULL.
 * @param[out] out_h   Výška obrázku; smí být NULL.
 * @return PNG (uvolnit g_free()), NULL při chybě.
 */
uint8_t *pv_txe_png(const st_PCG_SNAPSHOT *snap, const st_PCG_SPRITE *s, unsigned scale, bool grid, bool transparent, size_t *out_len,
                    unsigned *out_w, unsigned *out_h)
{
    *out_len = 0;
    unsigned w = 0, h = 0;
    mz1500_pcg_sprite_export_size(s, scale, grid, &w, &h);
    if (w == 0 || h == 0) return NULL;
    const st_PCG_VIEW_OPTS *o = &pv_ui()->opts;
    uint8_t colors[8][4];
    mz1500_pcg_view_colors(snap->palette, snap->color_rgb, (en_PCG_VIEW_PLANES)o->view, (en_PCG_VIEW_PALETTE)o->palette_mode, colors);
    uint8_t *rgba = (uint8_t *)g_malloc((gsize)w * h * 4u);
    if (!mz1500_pcg_sprite_export_compose(snap->plane, s, (en_PCG_VIEW_PLANES)o->view, colors, scale, grid, transparent, rgba)) {
        g_free(rgba);
        return NULL;
    }
    uint8_t *png = png_encode_rgba(rgba, w, h, out_len);
    g_free(rgba);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    return png;
}

void pv_text_export_open(bool selection)
{
    const int sprite = pv_doc_active();
    if (!selection && sprite < 0) return;
    s_txe.req = true;
    s_txe.selection = selection;
    s_txe.sprite = selection ? -1 : sprite;
    if (selection && s_txe.fmt == PV_EXP_PNG) s_txe.fmt = PV_EXP_ASM_CHAR;
    pv_txe_default_label(selection, sprite, s_txe.label, sizeof(s_txe.label));
}

/** @brief Otevře souborový dialog pro uložení exportu (přípona podle formátu; v testech nic). */
static void pv_txe_open_file_dialog(void)
{
#ifndef MZTEST_HEADLESS
    const char *ext = (s_txe.fmt == PV_EXP_PNG) ? ".png" : (s_txe.fmt == PV_EXP_HEX24) ? ".txt" : ".asm";
    char label[PCG_SPRITE_NAME_MAX];
    mz1500_pcg_asm_label(s_txe.label, label, sizeof(label));
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.fileName = std::string(label) + ext; /* návěští má jen znaky A-Z, a-z, 0-9 a _ */
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton |
                   ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_EXPORT, config);
    ImGuiFileDialog::Instance()->OpenDialog(PCG_TXT_EXPORT_FD_KEY, _("Export PCG characters"), ext, config);
#endif
}

/**
 * @brief Zapíše export podle voleb dialogu do souboru a ohlásí výsledek.
 * @param snap Platný snímek.
 * @param l    Sestavené rozvržení archu.
 * @param path Cílový soubor (UTF-8).
 * @return true = soubor je zapsaný celý.
 */
static bool pv_txe_save(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const char *path)
{
    if (!path || !path[0]) return false;
    if (s_txe.fmt == PV_EXP_PNG) {
        const st_PCG_SPRITE *s = pv_doc_get(s_txe.sprite);
        size_t len = 0;
        uint8_t *png = s ? pv_txe_png(snap, s, (unsigned)s_txe.scale, s_txe.grid, s_txe.transparent, &len, NULL, NULL) : NULL;
        if (!png || len == 0) {
            if (png) g_free(png);
            pv_export_error(_("The PNG image could not be created."), path, 0);
            return false;
        }
        const bool ok = pv_export_write_file(path, png, len);
        g_free(png);
        return ok;
    }
    size_t len = 0;
    char *text = pv_txe_compose(snap, l, s_txe.selection, s_txe.sprite, s_txe.fmt, s_txe.label, s_txe.include_map, &len);
    if (!text) {
        pv_export_error(_("There is nothing to export."), path, 0);
        return false;
    }
    const bool ok = pv_export_write_file(path, text, len);
    g_free(text);
    return ok;
}

/**
 * @brief Modál Export: Source, Format, Label (ASM), Options (mapa u ASM spritu; zvětšení, mřížka a průhlednost u PNG);
 *        Cancel, Copy a Save...
 *
 * Copy dá text do schránky a modál zavře (u PNG zakázané); Save... modál zavře a otevře
 * souborový dialog. Esc a Cancel modál zavřou bez exportu.
 *
 * @param snap Snímek; při neplatném jsou Copy a Save... zakázané.
 * @param l    Sestavené rozvržení archu.
 */
static void pv_txe_modal(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l)
{
    char title[128];
    snprintf(title, sizeof(title), "%s###pcg_txt_export_dlg", _("Export"));
    if (s_txe.req) {
        ImGui::OpenPopup(title);
        s_txe.req = false;
    }
    s_txe.open = false;
    ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(title, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar();
        return;
    }
    s_txe.open = true;
    ui_layout_push();
    bool close = false;

    /* zdroj: sprite, nebo znaky výběru */
    const st_PCG_SPRITE *s = s_txe.selection ? NULL : pv_doc_get(s_txe.sprite);
    char source[128];
    bool have_source = true;
    if (s_txe.selection) {
        uint16_t codes[MZ1500_PCG_CHARS];
        const unsigned n = pv_sel_codes(l, codes);
        have_source = n > 0;
        snprintf(source, sizeof(source), ngettext("%u character of the selection", "%u characters of the selection", n), n);
    } else if (s) {
        snprintf(source, sizeof(source), _("Sprite %s, %u x %u cells"), s->name, s->w, s->h);
    } else {
        have_source = false;
        snprintf(source, sizeof(source), "-");
    }

    const bool asm_fmt = s_txe.fmt == PV_EXP_ASM_CHAR || s_txe.fmt == PV_EXP_ASM_PLANE;
    const bool png = s_txe.fmt == PV_EXP_PNG;
    const char *labels[5] = {_("Source"), _("Format"), _("Label"), _("Scale"), _("Options")};
    if (ui_form_begin("pcg_txt_export_form", labels, 5)) {
        ui_form_row(labels[0]);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(source);
        ui_form_row(labels[1]);
        const char *formats[4] = {_("ASM by character"), _("ASM by plane"), _("Hex (24 bytes per character)"), _("PNG image")};
        const int nf = s_txe.selection ? 3 : 4; /* PNG jen u spritu */
        ImGui::SetNextItemWidth(ui_combo_fit_width(formats, nf));
        (void)ui_combo("##pcg_txe_fmt", &s_txe.fmt, formats, nf);
        if (asm_fmt) {
            ui_form_row(labels[2]);
            ImGui::SetNextItemWidth(ui_px(220.0f));
            (void)ImGui::InputText("##pcg_txe_label", s_txe.label, sizeof(s_txe.label));
            ui_test_mark("pcg.txe_label");
            char eff[PCG_SPRITE_NAME_MAX];
            mz1500_pcg_asm_label(s_txe.label, eff, sizeof(eff));
            char hint[96];
            snprintf(hint, sizeof(hint), _("Label in the source: %s"), eff);
            ui_form_hint(hint);
            if (!s_txe.selection) {
                ui_form_row(labels[4]);
                (void)ui_checkbox(_L("Include cell map##pcg_txe_map"), &s_txe.include_map);
            }
        } else if (png) {
            ui_form_row(labels[3]);
            const char *scales[PCG_VIEW_EXPORT_SCALE_MAX] = {"1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};
            int si = s_txe.scale - 1;
            ImGui::SetNextItemWidth(ui_combo_fit_width(scales, PCG_VIEW_EXPORT_SCALE_MAX));
            if (ui_combo("##pcg_txe_scale", &si, scales, PCG_VIEW_EXPORT_SCALE_MAX)) s_txe.scale = si + 1;
            ui_form_row(labels[4]);
            (void)ui_checkbox(_L("Grid##pcg_txe_grid"), &s_txe.grid);
            ui_form_row_nolabel();
            (void)ui_checkbox(_L("Transparent background##pcg_txe_transp"), &s_txe.transparent);
            ui_form_hint(_("Without it, transparent dots and empty cells are black."));
        }
        ui_form_end();
    }

    const bool can = have_source && snap->valid;
    const char *cancel_lbl = _L("Cancel##pcg_txe_cancel");
    const char *copy_lbl = _L("Copy##pcg_txe_copy");
    const char *save_lbl = _L("Save...##pcg_txe_save");
    const char *buttons[3] = {cancel_lbl, copy_lbl, save_lbl};
    ui_dialog_footer_begin(NULL, buttons, 3);
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT)) close = true;
    ImGui::BeginDisabled(!can || png);
    const bool copy = ui_dialog_footer_button(copy_lbl, UI_BUTTON_DEFAULT);
    ui_test_mark("pcg.txe_copy");
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!can);
    const bool save = ui_dialog_footer_button(save_lbl, UI_BUTTON_PRIMARY);
    ui_test_mark("pcg.txe_save");
    ImGui::EndDisabled();
    ui_dialog_footer_end();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true;

    if (copy && !close && can && !png) {
        char *text = pv_txe_compose(snap, l, s_txe.selection, s_txe.sprite, s_txe.fmt, s_txe.label, s_txe.include_map, NULL);
        if (text) {
            ImGui::SetClipboardText(text);
            g_free(text);
            pv_status_message(_("Copied to the clipboard."), UI_STATUS_OK);
        }
        close = true;
    }
    if (save && !close && can) {
        close = true;
        pv_txe_open_file_dialog();
    }
    ui_layout_pop();
    if (close) {
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
        s_txe.open = false;
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void pv_text_export_dialogs(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l)
{
    pv_txe_modal(snap, l);
#ifndef MZTEST_HEADLESS
    if (ui_file_dialog_display(PCG_TXT_EXPORT_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk() && snap->valid) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            (void)pv_txe_save(snap, l, path.c_str());
        }
        ImGuiFileDialog::Instance()->Close();
    }
#else
    (void)pv_txe_save; /* zápis do souboru testy nespouštějí (nemají souborový dialog) */
#endif
#ifdef MZTEST_HEADLESS
    pv_test()->txt_export_open = s_txe.open;
#endif
}

/* ================================================================
 * Levá část, pravý sloupec, stavový řádek
 * ================================================================ */

int pv_sprites_left(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4])
{
    /* pruh palety jen v pohledu Color (jako arch) */
    const int notice = pv_notice(snap, pv_ui()->opts.view == PCG_VIEW_COLOR);
    if (snap->valid) {
        const ImVec2 av = ImGui::GetContentRegionAvail();
        const float gap = ui_px(UI_ROW_GAP);
        const float lw = floorf(fminf(ui_px(PCG_SPR_LIST_W), av.x * 0.5f));
        pv_spr_list(snap, colors, ImVec2(lw, floorf(av.y)));
        ImGui::SameLine(0.0f, gap);
        pv_spr_center(snap, l, colors, ImVec2(floorf(fmaxf(1.0f, av.x - lw - gap)), floorf(av.y)));
    }
    pv_spr_new_modal();
    pv_spr_delete_confirm();
#ifdef MZTEST_HEADLESS
    pv_test()->spr_cur_x = (int)s_spr.cur_x;
    pv_test()->spr_cur_y = (int)s_spr.cur_y;
    pv_test()->spr_new_open = s_spr.new_open;
#endif
    return notice;
}

/**
 * @brief Karta SPRITE: jméno, rozměr a počet různých znaků aktivního spritu a tlačítko Export...
 */
static void pv_spr_card_sprite(void)
{
    const st_PCG_SPRITE *s = pv_doc_get(pv_doc_active());
    char info[32];
    info[0] = 0;
    if (s) snprintf(info, sizeof(info), _("%u x %u"), s->w, s->h);
    if (pv_card_begin("##pcg_card_sprite", _("Sprite"), info)) {
        if (!s) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
            ImGui::TextWrapped("%s", _("No sprite selected."));
            ImGui::PopStyleColor();
        } else {
            uint16_t codes[PCG_SPRITE_W_MAX * PCG_SPRITE_H_MAX];
            const unsigned nc = mz1500_pcg_sprite_chars(s, codes);
            const char *labels[3] = {_("Name"), _("Size"), _("Characters")};
            char values[3][64];
            snprintf(values[0], sizeof(values[0]), "%s", s->name);
            snprintf(values[1], sizeof(values[1]), _("%u x %u cells"), s->w, s->h);
            snprintf(values[2], sizeof(values[2]), "%u", nc); /* počet různých znaků */
            float lw = 0.0f;
            for (int i = 0; i < 3; i++) lw = fmaxf(lw, ImGui::CalcTextSize(labels[i]).x);
            lw = ceilf(lw + ui_px(UI_GROUP_GAP));
            const float x0 = ImGui::GetCursorPosX();
            for (int i = 0; i < 3; i++) {
                pv_label_control_h(labels[i]);
                ImGui::SameLine(x0 + lw, 0.0f);
                pv_label_control_h(values[i]);
            }
            ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
            if (ui_button(_L("Export...##pcg_spr_export"), UI_BUTTON_DEFAULT)) pv_text_export_open(false);
            ui_test_mark("pcg.spr_export");
            ui_tooltip(_("Export the sprite as assembler source, hex or a PNG image"));
        }
    }
    pv_card_end();
}

void pv_sprites_right(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4])
{
    pv_spr_card_sprite();
    pv_card_mini_sheet(snap, l, colors);
    pv_card_character(snap, l);
}

void pv_sprites_status_mid(char *buf, size_t size)
{
    if (size > 0) buf[0] = 0;
    const st_PCG_SPRITE *s = pv_doc_get(pv_doc_active());
    if (!s) return;
    unsigned x = s_spr.cur_x, y = s_spr.cur_y;
    if (s_spr.hover_x >= 0 && s_spr.hover_y >= 0) {
        x = (unsigned)s_spr.hover_x;
        y = (unsigned)s_spr.hover_y;
    }
    if (x >= s->w || y >= s->h) return;
    const int code = s->cell[y][x];
    if (code >= 0) snprintf(buf, size, _("x %u  y %u  PCG 0x%03X"), x, y, (unsigned)code);
    else snprintf(buf, size, _("x %u  y %u  empty"), x, y);
}

#ifdef MZTEST_HEADLESS
extern "C" char *pcg_view_ui_test_export_text(const st_PCG_SNAPSHOT *snap, bool selection, en_PCG_TEXT_FORMAT fmt, const char *label,
                                              bool include_map)
{
    const int sprite = pv_doc_active();
    char def[64];
    pv_txe_default_label(selection, sprite, def, sizeof(def));
    return pv_txe_compose(pv_effective_snap(snap), pv_arr(), selection, sprite, (int)fmt, label ? label : def, include_map, NULL);
}

extern "C" uint8_t *pcg_view_ui_test_export_sprite_png(const st_PCG_SNAPSHOT *snap, unsigned scale, bool grid, bool transparent, size_t *len,
                                                       unsigned *w, unsigned *h)
{
    *len = 0;
    const st_PCG_SPRITE *s = pv_doc_get(pv_doc_active());
    return s ? pv_txe_png(pv_effective_snap(snap), s, scale, grid, transparent, len, w, h) : NULL;
}
#endif

#endif /* (MZARCH == 1500) || defined(MZTEST_HEADLESS) */
