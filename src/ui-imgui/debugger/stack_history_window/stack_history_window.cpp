/**
 * @file   stack_history_window.cpp
 * @brief  Okno Stack History: nabídka, lišta, graf historie SP a stavový řádek (viz stack_history_window.h).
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
#include <string.h>
#include <stdint.h>

#include "libs/imgui/imgui.h"
#include "i18n.h"

#include "emulator/emulator.h"

#include "stack_history_window.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/debugger/sections/dbg_stack_panel.h"
#include "ui-imgui/debugger/stack_window/stack_window.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"


/** @brief Žádost o přenesení okna do popředí v příštím snímku (stack_history_window_request_focus()). */
static bool s_focus_pending = false;


extern "C" void stack_history_window_request_focus(void)
{
    s_focus_pending = true;
}


/**
 * @brief Nabídka View: Stack Monitor (otevře a přenese do popředí).
 */
static void history_render_menubar(void)
{
    if (!ui_tool_menubar_begin()) return;
    if (ImGui::BeginMenu(_L("View##stack_hist_menu_view"))) {
        if (ImGui::MenuItem(_L("Stack Monitor"), "Alt+S") && g_gui) {
            g_gui->showStackWindow = true;
            stack_window_request_focus();
        }
        ImGui::EndMenu();
    }
    ui_test_mark("history.menu_view");
    ui_tool_menubar_end();
}


/**
 * @brief Lišta: History (záznam historie SP) a Events (značky změn nad grafem).
 */
static void history_render_toolbar(void)
{
    ui_toolbar_begin("stack_hist_toolbar");
    bool rec = dbg_stack_panel_history_enabled();
    if (ui_toolbar_toggle(_L("History##stack_hist_record"), ICON_LC_ACTIVITY, &rec,
                          _("Record every change of SP for the history chart and the stack creep warning. Switching it off discards the "
                            "recorded samples.")))
        dbg_stack_panel_set_history_enabled(DBG_STACK_OWNER_HISTORY, rec);
    ui_test_mark("history.record");
    ui_toolbar_toggle(_L("Events##stack_hist_events"), ICON_LC_CHART_LINE, dbg_stack_panel_show_events(),
                      _("Marks above the chart: red = PUSH, green = POP, amber = LD SP or interrupt dispatch. When the data is dense "
                        "(more samples than twice the width), only the amber marks are shown."));
    ui_test_mark("history.events");
    ui_toolbar_end();
}


/**
 * @brief Tělo okna: prázdný stav (záznam vypnutý; bez vzorků, v pauze emulace s větou, že vzorky přibývají jen za běhu), jinak řádky údajů a graf přes zbytek plochy.
 */
static void history_render_body(void)
{
    if (!dbg_stack_panel_history_enabled()) {
        if (ui_empty_state_ex(ICON_LC_ACTIVITY, _("SP history is off"),
                              _("Switch History on to record every change of SP for the chart and the stack creep warning."),
                              _L("Turn History On##stack_hist_empty_on"), ICON_LC_ACTIVITY))
            dbg_stack_panel_set_history_enabled(DBG_STACK_OWNER_HISTORY, true);
        ui_test_mark("history.empty_action");
        return;
    }
    if (dbg_stack_panel_history_count() == 0) {
        /* jádro zapisuje vzorek při každé změně SP za běhu emulace; v pauze nepřibude žádný */
        if (EMULATOR_TEST_PAUSED)
            ui_empty_state(ICON_LC_PAUSE, _("The emulation is paused"),
                           _("SP samples are recorded only while the emulation runs. Run it with Alt+P."), NULL);
        else
            ui_empty_state(ICON_LC_ACTIVITY, _("No samples yet"), _("Samples appear while the emulation runs."), NULL);
        return;
    }
    dbg_stack_panel_render_history_info("win", false);
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    dbg_stack_panel_render_history_plot(avail.x, avail.y);
}


/**
 * @brief Stavový řádek: vlevo stav záznamu (a jantarově "stack creep"), vpravo počet vzorků a sklon.
 */
static void history_render_statusline(void)
{
    const bool on = dbg_stack_panel_history_enabled();
    bool creep = false;
    const float slope = dbg_stack_panel_history_slope(&creep);
    char left[128];
    snprintf(left, sizeof(left), "%s", on ? _("Recording is on") : _("Recording is off"));
    if (creep) {
        const size_t used = strlen(left);
        snprintf(left + used, sizeof(left) - used, "   %s", _("stack creep"));
    }
    char right[160] = "";
    if (on) {
        char samples[64], sl[64];
        snprintf(samples, sizeof(samples), _("Samples: %u"), (unsigned)dbg_stack_panel_history_count());
        snprintf(sl, sizeof(sl), _("Slope: %.6f SP/cycle"), (double)slope);
        snprintf(right, sizeof(right), "%s   %s", samples, sl);
    }
    ui_statusline_led(on ? UI_STATUS_OK : UI_STATUS_IDLE, left, creep ? UI_STATUS_WARN : UI_STATUS_IDLE, right);
    ui_statusline_right_tooltip(_("Slope = linear regression of SP over the last 256 samples; a slope below -0.0001 SP/cycle shows the stack creep "
                                  "warning (SP keeps going down)."));
}


extern "C" void stack_history_window_render(bool *p_open)
{
    if (!p_open || !*p_open) return;

    /* takt obnovy debuggeru i bez hlavního okna Debugger (idempotentní v rámci snímku) */
    dbg_disassembled_frame_init();

    const bool was_pending = dbg_stack_window_focus_begin(&s_focus_pending);
    const st_UI_WINDOW_SPEC spec = {_L("Stack History###stack_history_window"), "stack_history_window", STACK_HISTORY_WIN_W,
                                    STACK_HISTORY_WIN_H, STACK_HISTORY_WIN_MIN_W, STACK_HISTORY_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar, UI_WINDOW_PLACE_NONE, UI_WINDOW_KIND_TOOL};
    if (ui_window_begin(&spec, p_open)) {
        dbg_stack_window_focus_raise(was_pending);
        dbg_stack_panel_frame_refresh();
        history_render_menubar();
        history_render_toolbar();
        if (ImGui::BeginChild("##stack_hist_body", ImVec2(0.0f, -ui_statusline_height()), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar))
            history_render_body();
        ImGui::EndChild();
        history_render_statusline();
        dbg_stack_panel_render_modals(DBG_STACK_OWNER_HISTORY);
    }
    ui_window_end();
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
