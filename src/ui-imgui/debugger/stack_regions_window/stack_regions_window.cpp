/**
 * @file   stack_regions_window.cpp
 * @brief  Okno Stack Regions: lišta, tabulka regionů zásobníku a dotaz před smazáním (viz stack_regions_window.h).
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
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdio.h>
#include <stdint.h>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "i18n.h"

#include "stack_regions_window.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/debugger/sections/dbg_stack_panel.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

extern "C" {
#include "emulator/debugger/dbgapi_cmdrq.h"
}


/** @brief Žádost o přenesení okna do popředí v příštím snímku (stack_regions_window_request_focus()). */
static bool s_focus_pending = false;
/** @brief Dotaz před smazáním regionu je otevřený. */
static bool s_confirm_delete = false;
/** @brief Jméno regionu, na který se dotaz ptá (identita: index se mezitím může posunout). */
static char s_delete_name[32] = "";

/** @brief Sloupce tabulky regionů. */
enum StackRegCol {
    REG_COL_NAME = 0, /**< Jméno regionu. */
    REG_COL_BASE,     /**< Horní mez. */
    REG_COL_LIMIT,    /**< Dolní mez. */
    REG_COL_PCT,      /**< Zaplnění, když je SP v regionu. */
    REG_COL_MIN,      /**< Nejnižší dosažený SP. */
    REG_COL_PUSH,     /**< Čítač poklesů SP o 2. */
    REG_COL_POP,      /**< Čítač vzrůstů SP o 2. */
    REG_COL_TREND,    /**< Malý graf posledních vzorků historie v regionu. */
    REG_COL_ACTIONS,  /**< Ikonová tlačítka Edit, Reset Watermark, Delete (bez záhlaví). */
    REG_COL_COUNT     /**< Počet sloupců. */
};

/** @brief [test] Značky řádků (ui_test_mark() porovnává ukazatel na literál). */
static const char *const k_mark_row[DBGAPI_STACK_REGIONS_MAX] = {"regions.row0", "regions.row1", "regions.row2", "regions.row3",
                                                                 "regions.row4", "regions.row5", "regions.row6", "regions.row7"};
/** @brief [test] Značky tlačítek Edit. */
static const char *const k_mark_edit[DBGAPI_STACK_REGIONS_MAX] = {"regions.edit0", "regions.edit1", "regions.edit2", "regions.edit3",
                                                                  "regions.edit4", "regions.edit5", "regions.edit6", "regions.edit7"};
/** @brief [test] Značky tlačítek Reset Watermark. */
static const char *const k_mark_reset[DBGAPI_STACK_REGIONS_MAX] = {"regions.reset0", "regions.reset1", "regions.reset2", "regions.reset3",
                                                                   "regions.reset4", "regions.reset5", "regions.reset6", "regions.reset7"};
/** @brief [test] Značky tlačítek Delete. */
static const char *const k_mark_delete[DBGAPI_STACK_REGIONS_MAX] = {"regions.delete0", "regions.delete1", "regions.delete2", "regions.delete3",
                                                                    "regions.delete4", "regions.delete5", "regions.delete6", "regions.delete7"};


extern "C" void stack_regions_window_request_focus(void)
{
    s_focus_pending = true;
}


/**
 * @brief Šířka sloupce tabulky z šířky vzorku (neproporcionálně) a ze šířky záhlaví (verzálky malým písmem).
 * @param header Záhlaví (tvar z _L(), část od "##" se nepočítá).
 * @param sample Vzorek nejširší hodnoty.
 * @return Šířka v pixelech bez vnitřních okrajů buňky.
 */
static float reg_col_w(const char *header, const char *sample)
{
    float w;
    {
        UiMonoFontScope mono;
        w = ImGui::CalcTextSize(sample).x;
    }
    char shown[64], up[64];
    snprintf(shown, sizeof(shown), "%.*s", (int)(ImGui::FindRenderedTextEnd(header) - header), header);
    ui_text_upper(up, sizeof(up), shown);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float hw = ImGui::CalcTextSize(up).x;
    ImGui::PopFont();
    return (hw > w) ? hw : w;
}


/**
 * @brief Lišta: Add Region... (otevře modál Add region nad tímto oknem).
 */
static void regions_render_toolbar(void)
{
    const bool full = dbg_stack_panel_regions_count() >= DBGAPI_STACK_REGIONS_MAX;
    ui_toolbar_begin("stack_reg_toolbar");
    if (ui_toolbar_button(_L("Add Region...##stack_reg_add"), ICON_LC_PLUS, !full,
                          full ? _("All regions are in use. Delete one first.")
                               : _("Define a new stack region. Base is preset to the current SP and Limit to Base - 256; when that range "
                                   "overlaps a region, a free range is preset.")))
        dbg_stack_panel_request_add_modal(DBG_STACK_OWNER_REGIONS);
    ui_test_mark("regions.add");
    ui_toolbar_end();
}


/**
 * @brief Tabulka regionů, nebo prázdný stav s tlačítkem Add Region....
 *
 * Klik na řádek vybere region pro Stack Monitor (a otevře ho, je-li
 * zavřený). Akce řádku se provedou až po tabulce (index platí v kopii
 * z tohoto snímku); Delete se nejdřív zeptá.
 */
static void regions_render_body(void)
{
    const int count = dbg_stack_panel_regions_count();
    if (count == 0) {
        if (ui_empty_state(ICON_LC_LAYERS, _("No stack regions yet"),
                           _("A region names an area of the stack (from Base down to Limit). The Stack Monitor then shows the depth "
                             "and the lowest SP in it."),
                           _L("Add Region...##stack_reg_empty_add")))
            dbg_stack_panel_request_add_modal(DBG_STACK_OWNER_REGIONS);
        ui_test_mark("regions.empty_action");
        return;
    }

    if (!ui_tool_table_begin("##stack_regions", REG_COL_COUNT, ImGuiTableFlags_None)) return;
    const char *h_name = _L("Name##stack_reg_col_name");
    const char *h_base = _L("Base##stack_reg_col_base");
    const char *h_limit = _L("Limit##stack_reg_col_limit");
    const char *h_pct = _L("SP %##stack_reg_col_pct");
    const char *h_min = _L("Min##stack_reg_col_min");
    const char *h_push = _L("Push##stack_reg_col_push");
    const char *h_pop = _L("Pop##stack_reg_col_pop");
    const char *h_trend = _L("Trend##stack_reg_col_trend");
    const float pad = 2.0f * ui_px(UI_TOOL_CELL_PAD_X);
    const float trend_w = ui_px(120.0f);
    const float actions_w = 3.0f * ui_px(UI_CONTROL_H) + 2.0f * ui_px(UI_ROW_GAP * 0.5f);
    ImGui::TableSetupColumn(h_name, ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn(h_base, ImGuiTableColumnFlags_WidthFixed, reg_col_w(h_base, "0x0000") + pad);
    ImGui::TableSetupColumn(h_limit, ImGuiTableColumnFlags_WidthFixed, reg_col_w(h_limit, "0x0000") + pad);
    ImGui::TableSetupColumn(h_pct, ImGuiTableColumnFlags_WidthFixed, reg_col_w(h_pct, "100 %") + pad);
    ImGui::TableSetupColumn(h_min, ImGuiTableColumnFlags_WidthFixed, reg_col_w(h_min, "0x0000") + pad);
    ImGui::TableSetupColumn(h_push, ImGuiTableColumnFlags_WidthFixed, reg_col_w(h_push, "99999999") + pad);
    ImGui::TableSetupColumn(h_pop, ImGuiTableColumnFlags_WidthFixed, reg_col_w(h_pop, "99999999") + pad);
    ImGui::TableSetupColumn(h_trend, ImGuiTableColumnFlags_WidthFixed, trend_w + pad);
    ImGui::TableSetupColumn("##stack_reg_col_actions", ImGuiTableColumnFlags_WidthFixed, actions_w + pad);
    const char *tips[REG_COL_COUNT] = {
        _("Name of the region. Click a row to use the region in the Stack Monitor."),
        _("Highest address of the region; the stack grows down from it."),
        _("Lowest address of the region."),
        _("How full the region is: (Base - SP) / (Base - Limit). Only when SP lies in the region."),
        _("Lowest SP reached in the region since it was added, edited or reset (watermark)."),
        _("How many times SP went down by 2 inside the region (PUSH, CALL, RST, interrupt)."),
        _("How many times SP went up by 2 inside the region (POP, RET)."),
        _("The last samples of the SP history that fall into the region (needs History on)."),
        NULL,
    };
    ui_tool_table_headers_tips(tips);

    const uint16_t sp = dbg_stack_panel_sp_now();
    const int selected = dbg_stack_panel_get_selected();
    int request_edit = -1, request_reset = -1, request_delete = -1;
    const float row_h = ui_px(UI_TOOL_ROW_H);
    for (int i = 0; i < count; i++) {
        const st_DBGAPI_STACK_REGION_INFO *r = dbg_stack_panel_get_region(i);
        if (!r) continue;
        const bool is_sel = (selected == i);
        ImGui::PushID(i);
        ui_tool_table_row(is_sel);

        /* položka přes celý řádek nese výběr; tlačítka akcí ji překrývají (AllowOverlap) */
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        if (ImGui::Selectable("##row", is_sel, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap, ImVec2(0.0f, row_h))) {
            dbg_stack_panel_set_selected(i);
            if (g_gui && !g_gui->showStackWindow) g_gui->showStackWindow = true;
        }
        ImGui::PopStyleColor();
        if (i < DBGAPI_STACK_REGIONS_MAX) ui_test_mark(k_mark_row[i]);
        ui_tooltip(_("Click: use this region in the Stack Monitor (Depth, the min mark, the row tint)."));
        ImGui::SetCursorScreenPos(pos);

        ui_tool_cell_static(r->name, UI_COL_TEXT, false, false);
        ImGui::TableSetColumnIndex(REG_COL_BASE);
        ui_tool_cell_static_hex(r->base, 4, UI_COL_TEXT);
        ImGui::TableSetColumnIndex(REG_COL_LIMIT);
        ui_tool_cell_static_hex(r->limit, 4, UI_COL_TEXT);
        ImGui::TableSetColumnIndex(REG_COL_PCT);
        char num[32];
        if (sp >= r->limit && sp <= r->base && r->base > r->limit) {
            const int range = (int)r->base - (int)r->limit;
            const int used = (int)r->base - (int)sp;
            snprintf(num, sizeof(num), "%d %%", (range > 0) ? (used * 100 / range) : 0);
            ui_tool_cell_static(num, UI_COL_TEXT, true, true);
        } else {
            ui_tool_cell_static("-", UI_COL_TEXT_SECONDARY, true, true);
        }
        ImGui::TableSetColumnIndex(REG_COL_MIN);
        ui_tool_cell_static_hex(r->watermark, 4, UI_COL_TEXT);
        ImGui::TableSetColumnIndex(REG_COL_PUSH);
        snprintf(num, sizeof(num), "%llu", (unsigned long long)r->push_count);
        ui_tool_cell_static(num, UI_COL_TEXT, true, true);
        ImGui::TableSetColumnIndex(REG_COL_POP);
        snprintf(num, sizeof(num), "%llu", (unsigned long long)r->pop_count);
        ui_tool_cell_static(num, UI_COL_TEXT, true, true);
        ImGui::TableSetColumnIndex(REG_COL_TREND);
        dbg_stack_panel_render_region_trend(i, trend_w, ImGui::GetTextLineHeight());
        ImGui::TableSetColumnIndex(REG_COL_ACTIONS);
        if (ui_tool_icon_button("##edit", ICON_LC_PENCIL, "E", _("Edit the name, Base and Limit of the region."))) request_edit = i;
        if (i < DBGAPI_STACK_REGIONS_MAX) ui_test_mark(k_mark_edit[i]);
        ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP * 0.5f));
        if (ui_tool_icon_button("##reset", ICON_LC_ROTATE_CCW, "R", _("Reset Watermark: reset Min and the Push and Pop counters of the region.")))
            request_reset = i;
        if (i < DBGAPI_STACK_REGIONS_MAX) ui_test_mark(k_mark_reset[i]);
        ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP * 0.5f));
        if (ui_tool_icon_button("##delete", ICON_LC_TRASH_2, "X", _("Delete the region (asks first)."))) request_delete = i;
        if (i < DBGAPI_STACK_REGIONS_MAX) ui_test_mark(k_mark_delete[i]);
        ImGui::PopID();
    }
    ui_tool_table_end();

    if (request_edit >= 0) dbg_stack_panel_request_edit_modal(DBG_STACK_OWNER_REGIONS, request_edit);
    if (request_reset >= 0) dbg_stack_panel_reset_region(DBG_STACK_OWNER_REGIONS, request_reset);
    if (request_delete >= 0) {
        const st_DBGAPI_STACK_REGION_INFO *r = dbg_stack_panel_get_region(request_delete);
        if (r) {
            g_strlcpy(s_delete_name, r->name, sizeof(s_delete_name));
            s_confirm_delete = true;
        }
    }
}


extern "C" void stack_regions_window_render(bool *p_open)
{
    if (!p_open || !*p_open) return;

    /* takt obnovy debuggeru i bez hlavního okna Debugger (idempotentní v rámci snímku) */
    dbg_disassembled_frame_init();

    const bool was_pending = dbg_stack_window_focus_begin(&s_focus_pending);
    const st_UI_WINDOW_SPEC spec = {_L("Stack Regions###stack_regions_window"), "stack_regions_window", STACK_REGIONS_WIN_W,
                                    STACK_REGIONS_WIN_H, STACK_REGIONS_WIN_MIN_W, STACK_REGIONS_WIN_MIN_H, ImGuiWindowFlags_NoCollapse,
                                    UI_WINDOW_PLACE_NONE, UI_WINDOW_KIND_TOOL};
    if (ui_window_begin(&spec, p_open)) {
        dbg_stack_window_focus_raise(was_pending);
        dbg_stack_panel_frame_refresh();
        regions_render_toolbar();
        if (ImGui::BeginChild("##stack_reg_body", ImVec2(0.0f, 0.0f))) regions_render_body();
        ImGui::EndChild();

        char ask[192];
        snprintf(ask, sizeof(ask), _("Delete the stack region %s? Its Min and the Push and Pop counters are lost."), s_delete_name);
        if (ui_confirm_modal("stack_reg_confirm_delete", &s_confirm_delete, _("Delete Region?"), ask, _L("Delete##stack_reg_delete_yes"), true) ==
            1)
            (void)dbg_stack_panel_remove_region(DBG_STACK_OWNER_REGIONS, s_delete_name);
        dbg_stack_panel_render_modals(DBG_STACK_OWNER_REGIONS);
    }
    ui_window_end();
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
