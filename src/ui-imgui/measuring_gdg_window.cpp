/**
 * @file   measuring_gdg_window.cpp
 * @brief  Okno Accuracy of GDG: změřená frekvence hodin GDG, CPU a snímků proti skutečnému počítači.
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

extern "C"
{
    void imgui_measuring_gdg(bool *p_open);
};

/**
 * @brief Zformátuje číslo s oddělením tisíců mezerou.
 * @param number Číslo.
 * @return Nový řetězec; uvolní volající přes g_string_free().
 */
static GString *format_uint32_with_thousands(uint32_t number)
{
    GString *str1 = g_string_new(NULL);
    g_string_printf(str1, "%'u", number);

    GString *formatted = g_string_new(NULL);
    gchar *p = str1->str;

    while (*p)
    {
        gunichar ch = g_utf8_get_char(p);

        if (g_ascii_isdigit(ch))
        {
            g_string_append_unichar(formatted, ch);
        }
        else
        {
            // Nahradíme oddělovač mezerou
            g_string_append_c(formatted, ' ');
        }

        p = g_utf8_next_char(p);
    }

    g_string_free(str1, TRUE);
    return formatted;
}

/**
 * @brief Snímková frekvence skutečného stroje podle krystalu.
 *
 * Emulace běží podle krystalu (GDGCLK_REAL_TICKS_PER_SEC), takže je to
 * zároveň cílové tempo emulace při 100 %; okno proto už nemá zvláštní
 * řádky "Simulated" (jmenovitý takt GDGCLK_BASE by tempu emulace
 * neodpovídal a krystal by jen opakovaly).
 */
#define NATIVE_FPS ((float)GDGCLK_REAL_FPS)

/**
 * @brief Nejkratší změřený úsek v sekundách, jehož výsledek se zobrazí.
 *
 * První volání emulator_measuring_gdg_event() po startu vlákna měření teprve
 * zakládá časovač: uplynulý čas je nulový (nebo zlomek milisekundy)
 * a počet taktů GDG se bere od startu emulace, takže podíl vychází
 * nekonečný nebo nesmyslně velký. Takový výsledek okno neukazuje.
 */
#define GDG_MIN_MEASURED_SEC 0.001f

/**
 * @brief Řádek tabulky hodnot s celým číslem odděleným po tisících mezerou a jednotkou.
 * @param name  Přeložené jméno.
 * @param value Hodnota.
 * @param unit  Jednotka.
 * @pre Uvnitř otevřené tabulky hodnot.
 */
static void gdg_row_uint(const char *name, uint32_t value, const char *unit)
{
    GString *str = format_uint32_with_thousands(value);
    ui_value_row(name, str->str, unit);
    g_string_free(str, TRUE);
}

/**
 * @brief Řádek tabulky hodnot s desetinným číslem na čtyři místa a jednotkou.
 * @param name  Přeložené jméno.
 * @param value Hodnota.
 * @param unit  Jednotka.
 * @pre Uvnitř otevřené tabulky hodnot.
 */
static void gdg_row_float(const char *name, float value, const char *unit)
{
    char buf[48];
    snprintf(buf, sizeof(buf), "%.4f", (double)value);
    ui_value_row(name, buf, unit);
}

/**
 * @brief Okno Accuracy of GDG: změřená frekvence hodin GDG proti skutečnému počítači (podle krystalu).
 *
 * Hodnoty měření se čtou pod čtecím zámkem vlákna měření do místní kopie
 * a kreslí se až po jeho uvolnění. Dokud vlákno nezměřilo první úsek
 * (viz GDG_MIN_MEASURED_SEC), mají měřené řádky hodnotu "-".
 *
 * Řádek "Current vs. native" je změřená frekvence GDG jako procento
 * frekvence skutečného počítače (current_gdg_frequency / GDGCLK_REAL_BASE
 * x 100), tedy rychlost emulace proti skutečnému stroji.
 *
 * @param p_open Příznak otevření okna (zároveň příznak zapnutého měření); křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 * @post Po zavření okna se vlákno měření zastaví.
 */
void imgui_measuring_gdg(bool *p_open)
{
    if (!*p_open)
        return;

    const st_UI_WINDOW_SPEC win_spec = { _("Accuracy of GDG"), "Accuracy of GDG##Accuracy of GDG", UI_MEASURE_W, 0.0f, UI_MEASURE_W, 0.0f, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();

        /* kopie změřených hodnot pod zámkem */
        st_EMULATOR_MEASURING_GDG *msgdg = &g_emulator_measuring.gdg;
        g_rw_lock_reader_lock(&msgdg->rwlock);
        const float elapsed_time = msgdg->elapsed_time;
        const float cur_freq = msgdg->current_gdg_frequency;
        const float cur_fps = msgdg->current_fps;
        const float cur_percent = msgdg->current_gdg_frequency_percent;
        g_rw_lock_reader_unlock(&msgdg->rwlock);
        const bool measured = elapsed_time >= GDG_MIN_MEASURED_SEC && isfinite(cur_freq) && isfinite(cur_fps) && isfinite(cur_percent);

        const char *unit_s = "s";
        const char *unit_hz = "Hz";
        const char *unit_pct = "%";
        const char *units[] = { unit_s, unit_hz, unit_pct };
        if (ui_value_table_begin("gdg", units, 3))
        {
            if (measured) gdg_row_float(_("Measured time"), elapsed_time, unit_s);
            else ui_value_row(_("Measured time"), "-", unit_s);

            ui_value_table_divider();
            gdg_row_uint(_("Native GDG freq."), GDGCLK_REAL_BASE, unit_hz);
            gdg_row_uint(_("Native CPU freq."), GDGCLK_REAL_BASE / GDGCLK2CPU_DIVIDER, unit_hz);
            gdg_row_float(_("Native FPS"), NATIVE_FPS, unit_hz);

            ui_value_table_divider();
            if (measured)
            {
                gdg_row_uint(_("Current GDG freq."), (uint32_t)cur_freq, unit_hz);
                gdg_row_uint(_("Current CPU freq."), (uint32_t)(cur_freq / GDGCLK2CPU_DIVIDER), unit_hz);
                gdg_row_float(_("Current FPS"), cur_fps, unit_hz);
                gdg_row_float(_("Current vs. native"), cur_percent, unit_pct);
            }
            else
            {
                ui_value_row(_("Current GDG freq."), "-", unit_hz);
                ui_value_row(_("Current CPU freq."), "-", unit_hz);
                ui_value_row(_("Current FPS"), "-", unit_hz);
                ui_value_row(_("Current vs. native"), "-", unit_pct);
            };
            ui_value_table_end();
        };

        const char *labels[] = { _("Update interval") };
        ui_gap(UI_GROUP_GAP);
        ui_form_set_next_control_need(ui_px(UI_MEASURE_SLIDER_W));
        if (ui_form_begin("gdg_settings", labels, 1))
        {
            ui_form_section(_("Settings"));
            ui_form_row(labels[0]);
            int updateInterval = EMULATOR_MEASURING_GET_GDG_UPDATE_TIME_SEC();
            float v = (float)updateInterval;
            if (ui_slider_float("##gdg_update_interval", &v, 1.0f, (float)MAX_MEASURING_GDG_IN_SECS, "%.0f s", UI_SLIDER_NO_RESET) && (int)lroundf(v) != updateInterval)
            {
                EMULATOR_MEASURING_SET_GDG_ENABLED_AND_UPDATE_TIME_SEC(true, (int)lroundf(v));
            };
            ui_form_end();
        };

        if (do_close)
        {
            *p_open = false;
        };
    }
    ui_window_end();

    if (!*p_open)
    {
        EMULATOR_MEASURING_SET_GDG_ENABLED_AND_UPDATE_TIME_SEC(false, EMULATOR_MEASURING_GET_GDG_UPDATE_TIME_SEC());
    }
}
