/**
 * @file   fps_measurement_window.cpp
 * @brief  Okno FPS Measurement: měření snímkové frekvence UI a její statistika.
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

extern "C"
{
    void imgui_fps_measurement(bool *p_open);
};

#define FRAME_HISTORY 500
static float updateInterval = 2.0f; /**< Interval aktualizace zobrazovaných hodnot v sekundách. */

/**
 * @brief Struktura pro uchování dat o FPS.
 */
typedef struct
{
    float frameTimes[FRAME_HISTORY]; /**< Pole pro uchování časů jednotlivých snímků. */
    int frameCount;                  /**< Počet zaznamenaných snímků. */
    int currentIndex;                /**< Aktuální index v poli frameTimes. */
    float lastFrameTime;             /**< Čas posledního snímku. */
    float lastUpdateTime;            /**< Čas poslední aktualizace zobrazených hodnot. */
    float displayFPS;                /**< Zobrazená hodnota FPS. */
    float displayMin;
    float displayMax;
    float displayMedian;
    float displayDeviation;
} FPSCounter;

static FPSCounter fpsCounter = {{0}, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};

/**
 * @brief Porovnávací funkce pro qsort.
 */
int compare_floats(const void *a, const void *b)
{
    float fa = *(const float *)a;
    float fb = *(const float *)b;
    return (fa > fb) - (fa < fb);
}

/**
 * @brief Spočítá statistické hodnoty FPS.
 */
void calculate_fps_stats(float *fps, float *min, float *max, float *median, float *deviation)
{
    if (fpsCounter.frameCount == 0)
    {
        *fps = 0.0f;
        *min = 0.0f;
        *max = 0.0f;
        *median = 0.0f;
        *deviation = 0.0f;
        return;
    }

    float times[FRAME_HISTORY];
    memcpy(times, fpsCounter.frameTimes, sizeof(float) * fpsCounter.frameCount);

    float totalTime = 0.0f;
    for (int i = 0; i < fpsCounter.frameCount; i++)
    {
        totalTime += times[i];
    }

    *fps = fpsCounter.frameCount / totalTime;

    qsort(times, fpsCounter.frameCount, sizeof(float), compare_floats);

    *min = 1.0f / times[fpsCounter.frameCount - 1];
    *max = 1.0f / times[0];

    if (fpsCounter.frameCount % 2 == 0)
        *median = 1.0f / ((times[fpsCounter.frameCount / 2 - 1] + times[fpsCounter.frameCount / 2]) / 2.0f);
    else
        *median = 1.0f / times[fpsCounter.frameCount / 2];

    float mean = totalTime / fpsCounter.frameCount;
    float variance = 0.0f;
    for (int i = 0; i < fpsCounter.frameCount; i++)
    {
        variance += (times[i] - mean) * (times[i] - mean);
    }
    *deviation = sqrt(variance / fpsCounter.frameCount);
}

/**
 * @brief Aktualizuje FPS měření.
 */
void update_fps_measurement()
{
    float currentTime = SDL_GetTicks() / 1000.0f;
    float deltaTime = currentTime - fpsCounter.lastFrameTime;
    fpsCounter.lastFrameTime = currentTime;

    if (deltaTime > 0)
    {
        fpsCounter.frameTimes[fpsCounter.currentIndex] = deltaTime;
        fpsCounter.currentIndex = (fpsCounter.currentIndex + 1) % FRAME_HISTORY;
        if (fpsCounter.frameCount < FRAME_HISTORY)
        {
            fpsCounter.frameCount++;
        }
    }

    if (currentTime - fpsCounter.lastUpdateTime >= updateInterval)
    {
        fpsCounter.lastUpdateTime = currentTime;
        calculate_fps_stats(&fpsCounter.displayFPS, &fpsCounter.displayMin, &fpsCounter.displayMax, &fpsCounter.displayMedian, &fpsCounter.displayDeviation);
    }
}

/** @brief Nejmenší interval aktualizace zobrazených hodnot v sekundách. */
#define FPS_UPDATE_INTERVAL_MIN 0.1f
/** @brief Největší interval aktualizace zobrazených hodnot v sekundách. */
#define FPS_UPDATE_INTERVAL_MAX 5.0f

/**
 * @brief Okno FPS Measurement: měří snímky UI a ukazuje jejich statistiku.
 *
 * Měření (update_fps_measurement()) běží při každém volání, i když je okno
 * zavřené. Okno ukazuje tabulku hodnot (FPS, nejmenší, největší, medián
 * a směrodatnou odchylku doby snímku v sekundách) a v oddílu Settings
 * interval aktualizace hodnot.
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_fps_measurement(bool *p_open)
{
    update_fps_measurement();

    if (!*p_open)
        return;

    const st_UI_WINDOW_SPEC win_spec = { _("FPS Measurement"), "FPS Measurement##FPS Measurement", UI_MEASURE_W, 0.0f, UI_MEASURE_W, 0.0f, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();

        /* směrodatná odchylka se počítá z dob snímků, je tedy v sekundách */
        const char *units[] = { "s" };
        if (ui_value_table_begin("fps", units, 1))
        {
            char buffer[32];
            snprintf(buffer, sizeof(buffer), "%.2f", fpsCounter.displayFPS);
            ui_value_row(_("FPS"), buffer, NULL);
            snprintf(buffer, sizeof(buffer), "%.2f", fpsCounter.displayMin);
            ui_value_row(_("Min FPS"), buffer, NULL);
            snprintf(buffer, sizeof(buffer), "%.2f", fpsCounter.displayMax);
            ui_value_row(_("Max FPS"), buffer, NULL);
            snprintf(buffer, sizeof(buffer), "%.2f", fpsCounter.displayMedian);
            ui_value_row(_("Median FPS"), buffer, NULL);
            snprintf(buffer, sizeof(buffer), "%.5f", fpsCounter.displayDeviation);
            ui_value_row(_("Deviation"), buffer, units[0]);
            ui_value_table_end();
        }

        const char *labels[] = { _("Update interval") };
        ui_gap(UI_GROUP_GAP);
        ui_form_set_next_control_need(ui_px(UI_MEASURE_SLIDER_W));
        if (ui_form_begin("fps_settings", labels, 1))
        {
            ui_form_section(_("Settings"));
            ui_form_row(labels[0]);
            ui_slider_float("##fps_update_interval", &updateInterval, FPS_UPDATE_INTERVAL_MIN, FPS_UPDATE_INTERVAL_MAX, "%.1f s", UI_SLIDER_NO_RESET);
            ui_form_end();
        }

        if (do_close)
        {
            *p_open = false;
        };
    }
    ui_window_end();
}
