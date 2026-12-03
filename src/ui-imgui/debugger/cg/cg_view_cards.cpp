/**
 * @file   cg_view_cards.cpp
 * @brief  Tělo okna Character Generator: pravý sloupec karet SELECTION, CHARACTER a COMPARE, Copy bytes.
 *
 * Karty kreslí ze snímku: náhled výběru v barvách Ink a Paper, údaje o prvním znaku výběru
 * (kód, display kód a ASCII, sada, offset, adresa na sběrnici, bajty řádků) a srovnání znaku
 * se stejným znakem CG-ROM. Převod display kódu na ASCII dělá knihovna sharpmz_ascii
 * (inverze tabulky monitoru, sharpmz_display_cnv_from()).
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
#include <stdio.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/sharpmz_ascii/sharpmz_ascii.h"

#include "i18n.h"
#include "ui-imgui/debugger/cg/cg_view_internal.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
#endif

/** @brief Velikost náhledu výběru (čtverec) v logických px. */
#define CG_PREVIEW_SIDE 288.0f
/** @brief Největší strana výběru ve znacích, kterou náhled ještě kreslí. */
#define CG_PREVIEW_MAX_CHARS 8u
/** @brief Nejmenší šířka znaku v náhledu (px), od které se do rohu znaku píše jeho kód. */
#define CG_PREVIEW_LABEL_MIN_PX 48.0f
/** @brief Strana náhledu znaku v kartě COMPARE v logických px. */
#define CG_COMPARE_SIDE 136.0f

/* ================================================================
 * Pomocníci
 * ================================================================ */

/**
 * @brief Začne kartu pravého sloupce: plocha UI_COL_CARD, nadpis verzálkami, vpravo údaj písmem mono.
 * @param id      ID podřízeného okna karty.
 * @param caption Přeložený nadpis.
 * @param info    Údaj vpravo v nadpisu; NULL nebo prázdný = nic.
 * @return true = obsah karty se má kreslit; cv_card_end() se volá vždy.
 */
static bool cv_card_begin(const char *id, const char *caption, const char *info)
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui_col(UI_COL_CARD));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ui_px(UI_RADIUS_CARD));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui_px2(12.0f, 10.0f));
    const bool vis = ImGui::BeginChild(id, ImVec2(ImGui::GetContentRegionAvail().x, 0.0f),
                                       ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    if (!vis) return false;
    char upper[64];
    ui_text_upper(upper, (int)sizeof(upper), caption);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::PushFont(ui_font_bold(), UI_FONT_SMALL);
    const ImVec2 ts = ImGui::CalcTextSize(upper);
    dl->AddText(p, ui_col(UI_COL_TEXT_SECONDARY), upper);
    ImGui::PopFont();
    if (info && *info) {
        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
        const ImVec2 is = ImGui::CalcTextSize(info);
        dl->AddText(ImVec2(floorf(p.x + w - is.x), p.y), ui_col(UI_COL_TEXT_SECONDARY), info);
        ImGui::PopFont();
    }
    ImGui::Dummy(ImVec2(w, ceilf(ts.y) + ui_px(UI_ROW_GAP)));
    return true;
}

/** @brief Ukončí kartu z cv_card_begin() a nechá pod ní mezeru. */
static void cv_card_end(void)
{
    ImGui::EndChild();
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP)));
}

/**
 * @brief Text vedlejší barvou na výšku ovládacího prvku (popisek řádku karty).
 * @param text Text.
 */
static void cv_label(const char *text)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const float ch = ui_px(UI_CONTROL_H);
    ImGui::GetWindowDrawList()->AddText(ImVec2(p.x, floorf(p.y + (ch - ts.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), text);
    ImGui::Dummy(ImVec2(ceilf(ts.x), ch));
}

/**
 * @brief Hodnota řádku karty písmem mono na výšku ovládacího prvku.
 * @param text Text.
 */
static void cv_value(const char *text)
{
    ImGui::PushFont(ui_font_mono(), 0.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const float ch = ui_px(UI_CONTROL_H);
    ImGui::GetWindowDrawList()->AddText(ImVec2(p.x, floorf(p.y + (ch - ts.y) * 0.5f)), ui_col(UI_COL_TEXT), text);
    ImGui::Dummy(ImVec2(ceilf(ts.x), ch));
    ImGui::PopFont();
}

/**
 * @brief Nakreslí znak jako čtverce bodů v barvách ink a paper.
 * @param dl    Seznam kreslení.
 * @param f     Sada.
 * @param ch    Index znaku.
 * @param a     Levý horní roh.
 * @param ps    Velikost bodu v px.
 * @param ink   Barva bodu.
 * @param paper Barva pozadí.
 */
static void cv_draw_char(ImDrawList *dl, const st_CG_FONT *f, unsigned ch, ImVec2 a, float ps, const uint8_t ink[4], const uint8_t paper[4])
{
    dl->AddRectFilled(a, ImVec2(a.x + ps * 8.0f, a.y + ps * 8.0f), IM_COL32(paper[0], paper[1], paper[2], 0xFF));
    const ImU32 ic = IM_COL32(ink[0], ink[1], ink[2], 0xFF);
    for (unsigned y = 0; y < 8u; y++)
        for (unsigned x = 0; x < 8u; x++)
            if (cg_glyph_dot(f, ch, x, y)) {
                const ImVec2 b(a.x + (float)x * ps, a.y + (float)y * ps);
                dl->AddRectFilled(b, ImVec2(b.x + ps, b.y + ps), ic);
            }
}

/**
 * @brief Kód znaku v sadě (u jedné sady pořadí) a sada.
 * @param src Zdroj.
 * @param s   Rozvržení.
 * @param ch  Index znaku.
 * @param[out] set Sada 1 nebo 2; u jedné sady 0.
 * @return Kód.
 */
static unsigned cv_char_code(const st_CG_SOURCE_INFO *src, const st_CG_SHEET *s, unsigned ch, unsigned *set)
{
    if (s->sets == 2u) {
        *set = ch / s->per_set + 1u;
        return src->first_code + ch % s->per_set;
    }
    *set = 0;
    return ch;
}

void cv_select_char(const st_CG_SHEET *s, unsigned ch)
{
    st_CG_VIEW_UI *v = cv_ui();
    unsigned c = 0, r = 0;
    if (!cg_sheet_pos_of(s, ch, &c, &r)) return;
    v->anc_c = v->cur_c = c;
    v->anc_r = v->cur_r = r;
    v->scroll_req = true;
}

unsigned cv_rom_offset(const st_CG_SOURCE_INFO *src, const st_CG_SHEET *s, unsigned ch)
{
    const unsigned per_set = s->per_set ? s->per_set : 1u;
    return (ch / per_set) * 0x800u + (src->first_code + ch % per_set) * CG_CHAR_BYTES;
}

void cv_copy_bytes(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    static char buf[CG_CHARS_MAX * 40];
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    unsigned c0, r0, c1, r1;
    cv_sel_rect(&c0, &r0, &c1, &r1);
    size_t len = 0;
    unsigned n = 0;
    buf[0] = 0;
    for (unsigned r = r0; r <= r1; r++) {
        for (unsigned c = c0; c <= c1; c++) {
            const int ch = cg_sheet_char_at(s, c, r);
            if (ch < 0 || (unsigned)ch * CG_CHAR_BYTES + CG_CHAR_BYTES > src->bytes) continue;
            char line[48];
            char code[16];
            cv_code_text(src, s, (unsigned)ch, code, sizeof(code));
            int k = snprintf(line, sizeof(line), "%s:", code);
            for (unsigned y = 0; y < CG_CHAR_BYTES; y++) k += snprintf(line + k, sizeof(line) - (size_t)k, " %02X", src->data[ch * CG_CHAR_BYTES + y]);
            k += snprintf(line + k, sizeof(line) - (size_t)k, "\n");
            if (len + (size_t)k + 1u > sizeof(buf)) break;
            memcpy(buf + len, line, (size_t)k + 1u);
            len += (size_t)k;
            n++;
        }
    }
    ImGui::SetClipboardText(buf);
    char msg[96];
    snprintf(msg, sizeof(msg), ngettext("Copied %u character.", "Copied %u characters.", n), n);
    cv_status_message(msg, UI_STATUS_OK);
}

/* ================================================================
 * Karta SELECTION
 * ================================================================ */

/**
 * @brief Karta SELECTION: náhled výběru (nejvýš 8 x 8 znaků), Copy bytes, Show in Memory Browser.
 * @param snap Snímek.
 * @param f    Sada.
 * @param s    Rozvržení.
 */
static void cv_card_selection(const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s)
{
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    unsigned c0, r0, c1, r1;
    cv_sel_rect(&c0, &r0, &c1, &r1);
    const unsigned sw = c1 - c0 + 1u, sh = r1 - r0 + 1u;
    const int first = cv_sel_first(s);
    char info[48];
    if (first >= 0) {
        char code[16];
        cv_code_text(src, s, (unsigned)first, code, sizeof(code));
        snprintf(info, sizeof(info), "%s  %u x %u", code, sw, sh);
    } else {
        snprintf(info, sizeof(info), "%u x %u", sw, sh);
    }
    if (cv_card_begin("##cg_card_sel", _("Selection"), info)) {
        const float avail = ImGui::GetContentRegionAvail().x;
        const unsigned n = sw > sh ? sw : sh;
        if (n > CG_PREVIEW_MAX_CHARS) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
            ImGui::TextWrapped("%s", _("Selection is too large to preview."));
            ImGui::PopStyleColor();
        } else {
            float side = ui_px(CG_PREVIEW_SIDE);
            if (side > avail) side = floorf(avail);
            float ps = floorf(side / (float)(8u * n));
            if (ps < 1.0f) ps = 1.0f;
            const float cw = ps * 8.0f;
            uint8_t ink[4], paper[4];
            cv_colors(snap, ink, paper);
            ImDrawList *dl = ImGui::GetWindowDrawList();
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const ImVec2 o(floorf(p0.x + (avail - cw * (float)sw) * 0.5f), p0.y);
            for (unsigned r = 0; r < sh; r++) {
                for (unsigned c = 0; c < sw; c++) {
                    const ImVec2 a(o.x + (float)c * cw, o.y + (float)r * cw);
                    const int ch = cg_sheet_char_at(s, c0 + c, r0 + r);
                    if (ch < 0) {
                        dl->AddRectFilled(a, ImVec2(a.x + cw, a.y + cw), ui_col(UI_COL_PANEL));
                        continue;
                    }
                    cv_draw_char(dl, f, (unsigned)ch, a, ps, ink, paper);
                    if (cw >= CG_PREVIEW_LABEL_MIN_PX) {
                        char t[16];
                        cv_code_text(src, s, (unsigned)ch, t, sizeof(t));
                        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
                        dl->AddText(ImVec2(a.x + 3.0f, a.y + 2.0f), ui_col(UI_COL_TEXT_SECONDARY), t);
                        ImGui::PopFont();
                    }
                }
            }
            for (unsigned c = 1; c < sw; c++) {
                const float x = o.x + (float)c * cw + 0.5f;
                dl->AddLine(ImVec2(x, o.y), ImVec2(x, o.y + cw * (float)sh), ui_col(UI_COL_BORDER));
            }
            for (unsigned r = 1; r < sh; r++) {
                const float y = o.y + (float)r * cw + 0.5f;
                dl->AddLine(ImVec2(o.x, y), ImVec2(o.x + cw * (float)sw, y), ui_col(UI_COL_BORDER));
            }
            dl->AddRect(o, ImVec2(o.x + cw * (float)sw, o.y + cw * (float)sh), ui_col(UI_COL_BORDER));
            ImGui::Dummy(ImVec2(avail, cw * (float)sh));
        }

        ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
        ImGui::BeginDisabled(first < 0);
        if (ui_button(_L("Copy bytes##cg_copy_bytes"), UI_BUTTON_DEFAULT) && first >= 0) cv_copy_bytes(snap, s);
        ui_test_mark("cg.copy_bytes");
        ImGui::EndDisabled();
        if (first >= 0) ui_tooltip(_("Copy the bytes of the selected characters (Ctrl+C)"));
        ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
        const bool no_region = src->region_kind < 0;
        ImGui::BeginDisabled(first < 0 || no_region);
        if (ui_button(_L("Show in Memory Browser##cg_show_mem"), UI_BUTTON_DEFAULT) && first >= 0 && !no_region) {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            membrowser_window_show_at(src->region_kind, src->region_sub_id, src->region_offset + (uint32_t)first * CG_CHAR_BYTES);
#endif
        }
        ui_test_mark("cg.show_mem");
        ImGui::EndDisabled();
        if (no_region && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui_tooltip_show(_("This source is not a memory region."));
    }
    cv_card_end();
}

/* ================================================================
 * Karta CHARACTER
 * ================================================================ */

int cv_ascii_of(unsigned code, bool jp)
{
    const sharpmz_charset_t cs = jp ? SHARPMZ_CHARSET_DISPLAY_JP : SHARPMZ_CHARSET_DISPLAY_EU;
    const uint8_t a = sharpmz_display_cnv_from((uint8_t)code, cs);
    /* bez ekvivalentu vrací funkce mezeru; skutečný ekvivalent se převede zpět na týž kód */
    if (sharpmz_display_cnv_to(a, cs) != (uint8_t)code) return -1;
    return (int)a;
}

/**
 * @brief Karta CHARACTER (první znak výběru): pole Character a sada, Display code, ASCII, Set, Offset, Address,
 *        On screen (počet buněk obrazovky se znakem), tabulka bajtů.
 *
 * Pole se při úpravě nemění podle výběru; skok proběhne až po dokončení úpravy (Enter, Tab, klik
 * jinam). Ctrl+G v archu dá poli fokus. U surového zdroje se Display code a ASCII nekreslí.
 * Při výběru jen z prázdných míst ukazuje karta "-".
 *
 * @param snap Snímek.
 * @param s    Rozvržení.
 */
static void cv_card_character(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    st_CG_VIEW_UI *v = cv_ui();
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    const bool raw = v->opts.source == CG_SOURCE_RAW;
    const int first = cv_sel_first(s);
    unsigned set = 0;
    const unsigned code = first >= 0 ? cv_char_code(src, s, (unsigned)first, &set) : 0u;
    int ascii = -1;
    uint32_t bus = 0xFFFFFFFFu;
#ifdef MZTEST_HEADLESS
    st_CG_VIEW_UI_TEST *t = cv_test();
    t->char_code = -1;
    t->char_set = 0;
    t->char_offset = -1;
    t->char_bus = 0xFFFFFFFFu;
    t->char_ascii = -1;
    t->char_use = -1;
#endif
    if (cv_card_begin("##cg_card_char", _("Character"), NULL)) {
        /* "Character set", ne "Set": msgid "Set" má v katalozích význam slovesa (nastavit) */
        const char *labels[7] = {_("Character"), _("Display code"), _("ASCII"), _("Character set"), _("Offset"), _("Address"), _("On screen")};
        float lw = 0.0f;
        for (int i = 0; i < 7; i++) {
            const float w = ImGui::CalcTextSize(labels[i]).x;
            if (w > lw) lw = w;
        }
        lw = ceilf(lw + ui_px(UI_GROUP_GAP));
        const float x0 = ImGui::GetCursorPosX();
        char text[64];

        /* Character: kód v sadě (hex + dekadicky); skok po dokončení úpravy */
        cv_label(labels[0]);
        ImGui::SameLine(x0 + lw, 0.0f);
        if (first >= 0 || v->char_edit || v->focus_char_field) {
            const unsigned lo = (s->sets == 2u) ? src->first_code : 0u;
            const unsigned hi = (s->sets == 2u) ? src->first_code + s->per_set - 1u : s->sets * s->per_set - 1u;
            unsigned val = v->char_edit ? v->char_field_val : code;
            if (v->focus_char_field) {
                ImGui::SetKeyboardFocusHere(0);
                v->focus_char_field = false;
            }
            (void)ui_hexdec_field("##cg_char", &val, hi);
            ui_test_mark("cg.char_field");
            if (ImGui::IsItemActive()) {
                v->char_edit = true;
                v->char_field_val = val;
            } else if (v->char_edit) {
                v->char_edit = false;
                if (val < lo) val = lo;
                if (val > hi) val = hi;
                const unsigned target_set = (s->sets == 2u) ? (set ? set : 1u) : 0u;
                const unsigned ch = (s->sets == 2u) ? (target_set - 1u) * s->per_set + (val - lo) : val;
                if ((int)ch != first) cv_select_char(s, ch);
            }
            if (s->sets == 2u && first >= 0) {
                /* přepínač sady: týž kód v druhé sadě */
                ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
                const char *sets[2] = {_("Set 1"), _("Set 2")};
                int sv = (int)set - 1;
                ImGui::SetNextItemWidth(ui_px(120.0f));
                if (ui_segmented("##cg_char_set", sets, 2, &sv) && sv >= 0 && sv <= 1)
                    cv_select_char(s, (unsigned)sv * s->per_set + (code - src->first_code));
            }
        } else {
            cv_value("-");
        }

        if (!raw) {
            cv_label(labels[1]);
            ImGui::SameLine(x0 + lw, 0.0f);
            if (first >= 0) snprintf(text, sizeof(text), "0x%02X (%u)", code, code);
            else snprintf(text, sizeof(text), "-");
            cv_value(text);

            cv_label(labels[2]);
            ImGui::SameLine(x0 + lw, 0.0f);
            if (first >= 0) ascii = cv_ascii_of(code, v->opts.ascii_jp != 0);
            if (ascii < 0) snprintf(text, sizeof(text), "-");
            else if (ascii >= 0x21 && ascii <= 0x7E) snprintf(text, sizeof(text), "0x%02X '%c'", (unsigned)ascii, (char)ascii);
            else snprintf(text, sizeof(text), "0x%02X", (unsigned)ascii);
            cv_value(text);
            ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
            const char *tables[2] = {"EU", "JP"};
            int jp = v->opts.ascii_jp ? 1 : 0;
            ImGui::SetNextItemWidth(ui_px(80.0f));
            if (ui_segmented("##cg_ascii_table", tables, 2, &jp)) v->opts.ascii_jp = jp ? 1 : 0;
            ui_tooltip(_("Table for converting the display code to ASCII"));
        }

        if (s->sets == 2u) {
            cv_label(labels[3]);
            ImGui::SameLine(x0 + lw, 0.0f);
            if (first >= 0) snprintf(text, sizeof(text), "%u", set);
            else snprintf(text, sizeof(text), "-");
            cv_value(text);
        }

        cv_label(labels[4]);
        ImGui::SameLine(x0 + lw, 0.0f);
        const uint32_t off = first >= 0 ? src->region_offset + (uint32_t)first * CG_CHAR_BYTES : 0u;
        if (first >= 0) snprintf(text, sizeof(text), "0x%04X", (unsigned)off);
        else snprintf(text, sizeof(text), "-");
        cv_value(text);

        cv_label(labels[5]);
        ImGui::SameLine(x0 + lw, 0.0f);
        if (first >= 0 && src->bus_base != 0xFFFFFFFFu) {
            bus = src->bus_base + (uint32_t)first * CG_CHAR_BYTES;
            snprintf(text, sizeof(text), "0x%04X", (unsigned)bus);
        } else {
            snprintf(text, sizeof(text), "-");
        }
        cv_value(text);
        if (bus != 0xFFFFFFFFu && v->opts.source == CG_SOURCE_CGRAM) {
            ui_tooltip(_("Address when the CG-RAM is mapped (MZ-700 mode, after IN from port 0xE0)."));
        } else if (bus != 0xFFFFFFFFu && v->opts.source == CG_SOURCE_CGROM && snap->machine == CG_MACHINE_MZ1500) {
            ui_tooltip(_("Address when the CG-ROM window is mapped; the processor reads the bytes bit-reversed."));
        }

        /* On screen: počet buněk obrazovky se znakem (podle kódu a sady) */
        cv_label(labels[6]);
        ImGui::SameLine(x0 + lw, 0.0f);
        const int use = first >= 0 ? cv_screen_char_use(snap, s, (unsigned)first) : -1;
        if (use > 0) snprintf(text, sizeof(text), ngettext("%d cell", "%d cells", (unsigned long)use), use);
        else if (use == 0) snprintf(text, sizeof(text), "%s", _("Not used"));
        else snprintf(text, sizeof(text), "-");
        cv_value(text);
        if (use >= 0 && snap->scr.gen_source != v->opts.source) ui_tooltip(_("Counted by character code; the screen is drawn from another source."));
#ifdef MZTEST_HEADLESS
        t->char_use = use;
#endif

        /* bajty řádků: jak jsou uložené (bit 7 vlevo) */
        if (first >= 0 && (unsigned)first * CG_CHAR_BYTES + CG_CHAR_BYTES <= src->bytes) {
            ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
            if (ui_table_begin("##cg_char_bytes", 3)) {
                ImGui::TableSetupColumn(_("Row"));
                ImGui::TableSetupColumn(_("Hex"));
                ImGui::TableSetupColumn(_("Bits 7-0"), ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
                for (int col = 0; col < 3; col++) {
                    ImGui::TableSetColumnIndex(col);
                    ImGui::TableHeader(ImGui::TableGetColumnName(col));
                    if (col == 2) ui_tooltip(_("Stored bit order; with bit 0 as the left dot the picture is mirrored."));
                }
                for (unsigned y = 0; y < CG_CHAR_BYTES; y++) {
                    const uint8_t b = src->data[(unsigned)first * CG_CHAR_BYTES + y];
                    ui_table_row();
                    ImGui::TableSetColumnIndex(0);
                    snprintf(text, sizeof(text), "%u", y);
                    ui_table_text(text, true, true);
                    ImGui::TableSetColumnIndex(1);
                    snprintf(text, sizeof(text), "%02X", b);
                    ui_table_text(text, true, false);
                    ImGui::TableSetColumnIndex(2);
                    for (int i = 0; i < 8; i++) text[i] = ((b >> (7 - i)) & 1) ? '1' : '0';
                    text[8] = 0;
                    ui_table_text(text, true, false);
                }
                ui_table_end();
            }
        }
#ifdef MZTEST_HEADLESS
        if (first >= 0) {
            t->char_code = (int)code;
            t->char_set = (int)set;
            t->char_offset = (int)off;
            t->char_bus = bus;
            t->char_ascii = raw ? -1 : ascii;
        }
#endif
    }
    cv_card_end();
}

/* ================================================================
 * Karta COMPARE
 * ================================================================ */

/**
 * @brief Řádek "Compare with" karty COMPARE: rozbalovací pole předlohy (CG-ROM, Installed ROM, vestavěné varianty).
 *
 * U zdroje CG-ROM chybí položka CG-ROM (srovnání sama se sebou) a výchozí je Installed ROM.
 *
 * @param snap Snímek.
 */
static void cv_cmp_ref_combo(const st_CG_SNAPSHOT *snap)
{
    st_CG_VIEW_UI *v = cv_ui();
    const st_CG_ROM_VARIANT *vars = NULL;
    const unsigned nv = cg_window_rom_variants(&vars);
    const bool self = v->opts.source == CG_SOURCE_CGROM;
    const int eff = cv_ref_effective(snap);
    const int first_item = self ? CV_CMP_REF_INSTALLED : CV_CMP_REF_CGROM;
    const int count = CV_CMP_REF_VARIANT + (int)nv;
    /* jméno položky i (CG-ROM, Installed ROM, popis varianty) */
    auto item_name = [&](int i) -> const char * {
        if (i == CV_CMP_REF_CGROM) return _("CG-ROM");
        if (i == CV_CMP_REF_INSTALLED) return _("Installed ROM");
        return _(vars[i - CV_CMP_REF_VARIANT].name);
    };
    cv_label(_("Compare with"));
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ui_combo_begin("##cg_cmp_ref", (eff >= 0 && eff < count) ? item_name(eff) : "-")) {
        for (int i = first_item; i < count; i++) {
            ImGui::PushID(i);
            if (ImGui::Selectable(item_name(i), i == eff)) v->cmp_ref = i;
            ImGui::PopID();
        }
        ui_combo_end();
    }
    ui_test_mark("cg.cmp_ref");
}

/**
 * @brief Karta COMPARE: znak zdroje vedle téhož znaku předlohy (volba "Compare with") a počet lišících se bodů.
 *
 * U zdroje bez protějšků v CG-ROM ukáže jen text; u zdroje CG-ROM je výchozí předlohou
 * původní CG-ROM nainstalované ROM.
 *
 * @param snap Snímek.
 * @param f    Sada.
 * @param s    Rozvržení.
 */
static void cv_card_compare(const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s)
{
    const st_CG_VIEW_UI *v = cv_ui();
    const st_CG_SOURCE_INFO *src = cv_source(snap);
#ifdef MZTEST_HEADLESS
    cv_test()->cmp_shown = false;
    cv_test()->cmp_dots = -1;
    cv_test()->cmp_ref = v->cmp_ref;
    cv_test()->cmp_ref_count = 0;
#endif
    if (!cv_ref_source_ok(snap)) {
        if (cv_card_begin("##cg_card_cmp", _("Compare"), NULL)) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
            ImGui::TextWrapped("%s", _("This source has no CG-ROM counterpart."));
            ImGui::PopStyleColor();
        }
        cv_card_end();
        return;
    }
#ifdef MZTEST_HEADLESS
    /* háčky i když je karta mimo viditelnou část sloupce: počet položek jako v nabídce Compare with */
    cv_test()->cmp_ref = cv_ref_effective(snap);
    cv_test()->cmp_ref_count = (v->opts.source == CG_SOURCE_CGROM ? 1 : 2) + (int)cg_window_rom_variants(NULL);
#endif
    st_CV_REF ref;
    const bool have_ref = cv_ref(snap, &ref);
    const int first = cv_sel_first(s);
    const unsigned roff = first >= 0 ? cv_rom_offset(src, s, (unsigned)first) : 0u;
    const bool both = have_ref && first >= 0 && roff + CG_CHAR_BYTES <= ref.bytes && (unsigned)first * CG_CHAR_BYTES + CG_CHAR_BYTES <= src->bytes;
    const unsigned dots = both ? cg_glyph_diff_dots(src->data + (unsigned)first * CG_CHAR_BYTES, ref.data + roff) : 0u;
#ifdef MZTEST_HEADLESS
    /* háčky i když je karta mimo viditelnou část sloupce (sloupec se roluje) */
    cv_test()->cmp_shown = both;
    cv_test()->cmp_dots = both ? (int)dots : -1;
#endif
    if (cv_card_begin("##cg_card_cmp", _("Compare"), NULL)) {
        cv_cmp_ref_combo(snap);
        if (!have_ref) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
            ImGui::TextWrapped("%s", _("The reference is not available."));
            ImGui::PopStyleColor();
        } else if (first < 0) {
            cv_value("-");
        } else {
            if (both) {
                const st_CG_FONT rf = {ref.data + roff, 1u, ref.order};
                uint8_t ink[4], paper[4];
                cv_colors(snap, ink, paper);
                const float avail = ImGui::GetContentRegionAvail().x;
                float side = ui_px(CG_COMPARE_SIDE);
                const float gap = ui_px(UI_GROUP_GAP);
                if (2.0f * side + gap > avail) side = floorf((avail - gap) * 0.5f);
                const float ps = floorf(side / 8.0f) > 1.0f ? floorf(side / 8.0f) : 1.0f;
                ImDrawList *dl = ImGui::GetWindowDrawList();
                const ImVec2 p0 = ImGui::GetCursorScreenPos();
                const float fh = ImGui::GetFontSize();
                dl->AddText(p0, ui_col(UI_COL_TEXT_SECONDARY), _(cv_source_name(v->opts.source)));
                /* jméno předlohy oříznuté na šířku pravého náhledu */
                ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
                ImGui::RenderTextEllipsis(dl, ImVec2(p0.x + side + gap, p0.y), ImVec2(p0.x + 2.0f * side + gap, p0.y + fh),
                                          p0.x + 2.0f * side + gap, ref.name, NULL, NULL);
                ImGui::PopStyleColor();
                const ImVec2 la(p0.x, p0.y + fh + ui_px(4.0f));
                const ImVec2 lb(p0.x + side + gap, la.y);
                cv_draw_char(dl, f, (unsigned)first, la, ps, ink, paper);
                cv_draw_char(dl, &rf, 0u, lb, ps, ink, paper);
                /* lišící se body v pravém náhledu obrysem */
                for (unsigned y = 0; y < 8u; y++)
                    for (unsigned x = 0; x < 8u; x++)
                        if (cg_glyph_dot(f, (unsigned)first, x, y) != cg_glyph_dot(&rf, 0u, x, y)) {
                            const ImVec2 b(lb.x + (float)x * ps, lb.y + (float)y * ps);
                            dl->AddRect(b, ImVec2(b.x + ps, b.y + ps), ui_col(UI_COL_AMBER), 0.0f, 0, 2.0f);
                        }
                dl->AddRect(la, ImVec2(la.x + ps * 8.0f, la.y + ps * 8.0f), ui_col(UI_COL_BORDER));
                dl->AddRect(lb, ImVec2(lb.x + ps * 8.0f, lb.y + ps * 8.0f), ui_col(UI_COL_BORDER));
                ImGui::Dummy(ImVec2(avail, fh + ui_px(4.0f) + ps * 8.0f + ui_px(UI_ROW_GAP) * 0.5f));
                char text[64];
                if (dots == 0) snprintf(text, sizeof(text), "%s", _("Identical"));
                else snprintf(text, sizeof(text), ngettext("Differs in %u dot", "Differs in %u dots", dots), dots);
                ImGui::TextUnformatted(text);
            }
        }
    }
    cv_card_end();
}

/* ================================================================
 * Karta CELL (pohled Screen)
 * ================================================================ */

/**
 * @brief Políčko barvy stroje se jménem na výšku ovládacího prvku.
 * @param snap  Snímek (tabulka barev).
 * @param color Barva stroje 0 až 7.
 */
static void cv_color_swatch(const st_CG_SNAPSHOT *snap, unsigned color)
{
    uint8_t c[4];
    cg_glyph_color_rgba(snap->color_rgb, color, c);
    const float sw = ImGui::GetFontSize();
    const float ch = ui_px(UI_CONTROL_H);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 a(p.x, floorf(p.y + (ch - sw) * 0.5f));
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, ImVec2(a.x + sw, a.y + sw), IM_COL32(c[0], c[1], c[2], 0xFF));
    dl->AddRect(a, ImVec2(a.x + sw, a.y + sw), ui_col(UI_COL_BORDER_CONTROL));
    ImGui::Dummy(ImVec2(sw, ch));
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP) * 0.5f);
    cv_value(cv_color_name(color));
}

void cv_card_cell(const st_CG_SNAPSHOT *snap, const st_CG_SCREEN_CELL *ci)
{
    const st_CG_SCREEN_SNAP *scr = &snap->scr;
    const bool mz800 = snap->machine == CG_MACHINE_MZ800;
    char info[32];
    info[0] = 0;
    if (ci) snprintf(info, sizeof(info), "x %u  y %u", ci->col, ci->row);
    /* barvy na obrazovce: na MZ-1500 přes paletu 0F1h (jako vykreslovač), jinde barvy atributu */
    unsigned fg_shown = 0, bg_shown = 0;
    const bool palette = ci && scr->palette_on;
    if (ci) {
        st_CG_SCREEN_SRC src;
        cv_scr_src(snap, &src);
        fg_shown = cg_screen_color(&src, ci->fg);
        bg_shown = cg_screen_color(&src, ci->bg);
    }
#ifdef MZTEST_HEADLESS
    st_CG_VIEW_UI_TEST *t = cv_test();
    t->cell_offset = ci ? (int)ci->vram_off : -1;
    t->cell_bus = ci ? scr->chr_bus + ci->vram_off : 0xFFFFFFFFu;
    t->cell_code = ci ? (int)ci->code : -1;
    t->cell_set = ci ? (int)ci->set : -1;
    t->cell_attr = ci ? (int)ci->attr : -1;
    t->cell_fg = ci ? (int)ci->fg : -1;
    t->cell_bg = ci ? (int)ci->bg : -1;
    t->cell_fg_shown = ci ? (int)fg_shown : -1;
    t->cell_bg_shown = ci ? (int)bg_shown : -1;
    t->cell_gen_source = ci ? scr->gen_source : -1;
#endif
    if (cv_card_begin("##cg_card_cell", _("Cell"), info)) {
        /* "Character set", ne "Set": msgid "Set" má v katalozích význam slovesa (nastavit) */
        const char *labels[10] = {_("Cell"),      _("Address"), _("Attribute address"), _("Character"), _("Character set"),
                                  _("Attribute"), _("Colors"),  _("Drawn from"),        _("Palette"),   NULL};
        float lw = 0.0f;
        for (int i = 0; labels[i]; i++) {
            const float w = ImGui::CalcTextSize(labels[i]).x;
            if (w > lw) lw = w;
        }
        lw = ceilf(lw + ui_px(UI_GROUP_GAP));
        const float x0 = ImGui::GetCursorPosX();
        char text[64];

        cv_label(labels[0]);
        ImGui::SameLine(x0 + lw, 0.0f);
        if (ci) snprintf(text, sizeof(text), "%u", ci->cell);
        else snprintf(text, sizeof(text), "-");
        cv_value(text);

        cv_label(labels[1]);
        ImGui::SameLine(x0 + lw, 0.0f);
        if (ci) snprintf(text, sizeof(text), "0x%04X", (unsigned)(scr->chr_bus + ci->vram_off));
        else snprintf(text, sizeof(text), "-");
        cv_value(text);
        if (ci && mz800) ui_tooltip(_("Address when the VRAM is mapped in MZ-700 mode."));

        cv_label(labels[2]);
        ImGui::SameLine(x0 + lw, 0.0f);
        if (ci) snprintf(text, sizeof(text), "0x%04X", (unsigned)(scr->attr_bus + ci->vram_off));
        else snprintf(text, sizeof(text), "-");
        cv_value(text);

        cv_label(labels[3]);
        ImGui::SameLine(x0 + lw, 0.0f);
        if (ci) snprintf(text, sizeof(text), "0x%02X", (unsigned)ci->code);
        else snprintf(text, sizeof(text), "-");
        cv_value(text);

        cv_label(labels[4]);
        ImGui::SameLine(x0 + lw, 0.0f);
        if (ci) snprintf(text, sizeof(text), "%u", ci->set + 1u);
        else snprintf(text, sizeof(text), "-");
        cv_value(text);

        cv_label(labels[5]);
        ImGui::SameLine(x0 + lw, 0.0f);
        if (ci) snprintf(text, sizeof(text), "0x%02X", (unsigned)ci->attr);
        else snprintf(text, sizeof(text), "-");
        cv_value(text);

        /* barvy z atributu: popředí a pozadí (barvy stroje, ne volby Ink a Paper) */
        cv_label(labels[6]);
        ImGui::SameLine(x0 + lw, 0.0f);
        if (ci) {
            cv_color_swatch(snap, ci->fg);
            ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
            cv_color_swatch(snap, ci->bg);
        } else {
            cv_value("-");
        }

        /* MZ-1500: barvy na obrazovce po paletě portu 0F1h (stroj kreslí paleta[barva atributu]) */
        if (palette) {
            cv_label(labels[8]);
            ImGui::SameLine(x0 + lw, 0.0f);
            cv_color_swatch(snap, fg_shown);
            ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
            cv_color_swatch(snap, bg_shown);
            ui_tooltip(_("Port 0xF1"));
        }

        cv_label(labels[7]);
        ImGui::SameLine(x0 + lw, 0.0f);
        if (ci && scr->gen_source >= 0) cv_value(_(cv_source_name(scr->gen_source)));
        else cv_value("-");

        ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
        const bool no_region = scr->chr_kind < 0;
        ImGui::BeginDisabled(!ci || no_region);
        if (ui_button(_L("Show in Memory Browser##cg_cell_show_mem"), UI_BUTTON_DEFAULT) && ci && !no_region) {
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
            membrowser_window_show_at(scr->chr_kind, scr->chr_sub_id, ci->vram_off);
#endif
        }
        ui_test_mark("cg.cell_show_mem");
        ImGui::EndDisabled();
        if (ci && !no_region) ui_tooltip(_("Show the character byte of the cell in the Memory Browser"));
    }
    cv_card_end();
}

void cv_cards(const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s)
{
    cv_card_selection(snap, f, s);
    cv_card_character(snap, s);
    cv_card_compare(snap, f, s);
}

void cv_cards_canvas(const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s)
{
    if (cv_card_begin("##cg_card_mini", _("Characters"), NULL)) cv_mini_sheet(snap, f, s);
    cv_card_end();
    cv_card_character(snap, s);
    cv_card_compare(snap, f, s);
}

#endif /* defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS) */
