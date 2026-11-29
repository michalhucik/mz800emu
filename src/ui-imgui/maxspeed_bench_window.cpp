/*
 * File:   maxspeed_bench_window.cpp
 *
 * ImGui okno MAX SPEED benchmarku - živé zobrazení efektivity emulace
 * v MAX SPEED (vrstva A kumulativ + vrstva B distribuce) s tlačítky Reset
 * a Print to console.
 *
 * Okno je ZÁMĚRNĚ mimo debugger modul (src/ui-imgui/, ne ui-imgui/debugger/),
 * aby bylo dostupné i v buildu MZ800EMU_NO_DEBUGGER - benchmark koncepčně
 * není debugger feature. Čte data přes emulator_measuring_maxspeed_report,
 * který je thread-safe.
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

#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"
#include "libs/imgui/imgui.h"
#include <stdio.h>
#include <inttypes.h>

// Lokalizace
#include "i18n.h"

#include "emulator.h"
#include "emulator_measuring.h"

extern "C"
{
    void imgui_maxspeed_bench(bool *p_open);
};

/**
 * @brief Okno MAX SPEED Benchmark: stav měření, souhrn a rozdělení efektivity, tlačítka Reset a Print to console.
 *
 * Stav říká kontrolka s textem: mimo MAX SPEED (klid), měří se (zelená),
 * MAX SPEED je pozastavený nebo stojí (jantarová). Hodnoty čte přes
 * emulator_measuring_maxspeed_report(), který je bezpečný mezi vlákny.
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_maxspeed_bench(bool *p_open)
{
    if (!*p_open)
        return;

    const st_UI_WINDOW_SPEC win_spec = { _("MAX SPEED Benchmark"), "MAX SPEED Benchmark##MAX SPEED Benchmark", UI_MEASURE_W, 0.0f, UI_MEASURE_W, 0.0f, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();

        st_MAXSPEED_BENCH_RESULT r;
        emulator_measuring_maxspeed_report(&r);

        /* Stavový řádek - zda se právě měří: kontrolka a text */
        {
            en_UI_STATUS status = UI_STATUS_WARN;
            const char *text = _("MAX SPEED paused / stalled");
            if (!EMULATOR_TEST_MAX_SPEED)
            {
                status = UI_STATUS_IDLE;
                text = _("Not in MAX SPEED (Alt+M to enable)");
            }
            else if (r.segment_active)
            {
                status = UI_STATUS_OK;
                text = _("Measuring (MAX SPEED active)");
            };
            ui_led(status);
            ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
            ImGui::PushTextWrapPos(0.0f);
            if (status == UI_STATUS_IDLE) ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
            ImGui::TextUnformatted(text);
            if (status == UI_STATUS_IDLE) ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
        };

        ui_divider();

        if (!r.valid)
        {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(_("No MAX SPEED time measured yet."));
            ImGui::PopTextWrapPos();
        }
        else
        {
            /* hvězdička u jednotky času: úsek měření právě běží */
            const char *unit_s = "s";
            char unit_s_active[32];
            snprintf(unit_s_active, sizeof(unit_s_active), "%s *", unit_s);
            const char *unit_rate = "pxCLK/s";
            const char *unit_pct = "%";
            const char *units[] = { unit_s, unit_s_active, unit_rate, unit_pct };
            if (ui_value_table_begin("maxspeed", units, 4))
            {
                char buf[64];

                snprintf(buf, sizeof(buf), "%.2f", r.total_wall_sec);
                ui_value_row(_("Measured time"), buf, r.segment_active ? unit_s_active : unit_s);

                snprintf(buf, sizeof(buf), "%" PRIu64, r.total_ticks);
                ui_value_row(_("Emulated pxCLK"), buf, NULL);

                snprintf(buf, sizeof(buf), "%.0f", r.pxclk_per_sec);
                ui_value_row(_("Throughput"), buf, unit_rate);

                snprintf(buf, sizeof(buf), "%.2f", r.efficiency_percent);
                ui_value_row(_("Efficiency"), buf, unit_pct);

                snprintf(buf, sizeof(buf), "%.2f", r.fps);
                ui_value_row(_("FB-FPS"), buf, NULL);

                if (r.dist_samples > 0)
                {
                    ui_value_table_divider();

                    snprintf(buf, sizeof(buf), "%u", r.dist_samples);
                    ui_value_row(_("Samples"), buf, NULL);

                    snprintf(buf, sizeof(buf), "%.2f / %.2f", r.eff_min, r.eff_max);
                    ui_value_row(_("Eff. min / max"), buf, unit_pct);

                    snprintf(buf, sizeof(buf), "%.2f / %.2f", r.eff_mean, r.eff_median);
                    ui_value_row(_("Eff. mean / median"), buf, unit_pct);

                    snprintf(buf, sizeof(buf), "%.2f", r.eff_stddev);
                    ui_value_row(_("Eff. stddev"), buf, unit_pct);
                };
                ui_value_table_end();
            };
        };

        /* řada tlačítek pod hodnotami */
        ui_gap(UI_GROUP_GAP);
        if (ui_button(_L("Reset"), UI_BUTTON_DEFAULT))
        {
            emulator_measuring_maxspeed_reset();
        };
        ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
        if (ui_button(_L("Print to console"), UI_BUTTON_DEFAULT))
        {
            emulator_measuring_maxspeed_print();
        };

        if (do_close)
        {
            *p_open = false;
        };
    }
    ui_window_end();
}
