/**
 * @file   measuring_frame_timing_window.cpp
 * @brief  Okno Frame Timing Accuracy: statistika dob emulovaných snímků.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"
#include "libs/imgui/imgui.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <stdio.h>
#include <glib.h>
#include <math.h>
#include <string.h>

// Lokalizace
#include "i18n.h"

#include "emulator.h"
#include "emulator_measuring.h"
#include "hw-generic/gdg/video.h"
#include "hw-generic/gdg/gdgclk.h"

extern "C"
{
    void imgui_measuring_frame_timing(bool *p_open);
};

/**
 * @brief Posuvník celých sekund s hodnotou a jednotkou "s" v poli vpravo.
 * @param id    ID prvku.
 * @param value Hodnota v sekundách; mění se na místě.
 * @param min   Nejmenší hodnota.
 * @param max   Největší hodnota; je-li <= min, posuvník je zakázaný a hodnotu nemění.
 * @return true = hodnota se změnila.
 * @pre Uvnitř okna (řádek formuláře).
 */
static bool frame_timing_seconds_slider(const char *id, int *value, int min, int max)
{
    /* jediná možná hodnota: posuvník jen ukazuje */
    const bool fixed = (max <= min);
    if (fixed) min = max - 1;
    float v = (float)*value;
    ImGui::BeginDisabled(fixed);
    const bool changed = ui_slider_float(id, &v, (float)min, (float)max, "%.0f s", UI_SLIDER_NO_RESET);
    ImGui::EndDisabled();
    if (!changed || fixed) return false;
    const int nv = (int)lroundf(v);
    if (nv == *value) return false;
    *value = nv;
    return true;
}

/**
 * @brief Okno Frame Timing Accuracy: statistika dob emulovaných snímků a nastavení měření.
 *
 * Při běhu emulátoru na nejvyšší rychlost (MAX SPEED) se neměří a okno
 * ukazuje jen větu s vysvětlením. Jinak tabulku hodnot (referenční doba
 * snímku, průměr, největší, nejmenší, medián a směrodatná odchylka v ms;
 * počet snímků a šířka měřeného okna v s) a oddíl Settings: interval
 * aktualizace statistiky a délka úseku, ze kterého se počítá (nejméně
 * interval aktualizace).
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 * @post Po zavření okna se měření vynuluje (emulator_measuring_frame_timing_reset()).
 */
void imgui_measuring_frame_timing(bool *p_open)
{
    if (!*p_open)
        return;

    const st_UI_WINDOW_SPEC win_spec = { _("Frame Timing Accuracy"), "Frame Timing Accuracy##Frame Timing Accuracy", UI_MEASURE_W, 0.0f, UI_MEASURE_W, 0.0f, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();

        if (EMULATOR_TEST_MAX_SPEED)
        {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(_("Frame timing measurement is disabled when the emulator is running at max speed."));
            ImGui::PopTextWrapPos();
        }
        else
        {
            const char *units[] = { "ms", "s" };
            if (ui_value_table_begin("frame_timing", units, 2))
            {
                char buffer[32];
                st_EMULATOR_MEASURING_FRAME_TIMING_STATS *stats = &g_emulator_measuring.frame_timing.stats;
                const struct
                {
                    const char *name;
                    double value;
                } ms_rows[] = {
                    /* skutečná délka snímku podle krystalu (PAL 19,985 ms, NTSC 16,688 ms) */
                    { _("Reference frame time"), 1000.0 / GDGCLK_REAL_FPS },
                    { _("Average time"), stats->mean },
                    { _("Max time"), stats->max },
                    { _("Min time"), stats->min },
                    { _("Median"), stats->median },
                    { _("Std. deviation"), stats->stddev },
                };
                for (size_t i = 0; i < G_N_ELEMENTS(ms_rows); i++)
                {
                    snprintf(buffer, sizeof(buffer), "%.4f", (double)(float)ms_rows[i].value);
                    ui_value_row(ms_rows[i].name, buffer, units[0]);
                };

                ui_value_table_divider();

                snprintf(buffer, sizeof(buffer), "%.0f", (double)(float)stats->samples_count);
                ui_value_row(_("Frames count"), buffer, NULL);
                snprintf(buffer, sizeof(buffer), "%.2f", (double)(float)stats->total_width);
                ui_value_row(_("Total width"), buffer, units[1]);
                snprintf(buffer, sizeof(buffer), "%.4f", (double)(float)stats->real_total_width);
                ui_value_row(_("Real total width"), buffer, units[1]);
                ui_value_table_end();
            };

            const char *labels[] = { _("Update interval"), _("Statistics from last") };
            ui_gap(UI_GROUP_GAP);
            ui_form_set_next_control_need(ui_px(UI_MEASURE_SLIDER_W));
            if (ui_form_begin("frame_timing_settings", labels, 2))
            {
                ui_form_section(_("Settings"));

                ui_form_row(labels[0]);
                int updateInterval = EMULATOR_MEASURING_FRAME_TIMING_GET_PREDEF_TIME_IN_SEC();
                if (frame_timing_seconds_slider("##ft_update_interval", &updateInterval, 1, MAX_MEASURING_FRAME_TIMING_IN_SECS))
                {
                    EMULATOR_MEASURING_FRAME_TIMING_SET_PREDEF_TIME_IN_SEC(updateInterval);
                };

                ui_form_row(labels[1]);
                int measuringWidth = EMULATOR_MEASURING_FRAME_TIMING_GET_MEASURING_WIDTH_IN_SEC();
                if (frame_timing_seconds_slider("##ft_measuring_width", &measuringWidth, updateInterval, MAX_MEASURING_FRAME_TIMING_IN_SECS))
                {
                    if (measuringWidth < updateInterval)
                        EMULATOR_MEASURING_FRAME_TIMING_SET_PREDEF_TIME_IN_SEC(measuringWidth);

                    EMULATOR_MEASURING_FRAME_TIMING_SET_MEASURING_WIDTH_IN_SEC(measuringWidth);
                };
                ui_form_end();
            };
        };

        if (do_close)
        {
            *p_open = false;
        };
    }
    ui_window_end();

    if (!*p_open)
    {
        emulator_measuring_frame_timing_reset();
    }
}
