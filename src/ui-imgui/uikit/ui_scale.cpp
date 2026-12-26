/**
 * @file   ui_scale.cpp
 * @brief  Měřítko UI: stav obou složek měřítka, převod logických pixelů a přenos měřítka do ImGui.
 *
 * Kontrakty jsou v ui_scale.h.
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

#include <math.h>

#include <atomic>

#include "libs/imgui/imgui.h"

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_theme.h"
#include "ui-imgui/uikit/ui_tokens.h"

/** @brief Uložené měřítko monitoru; vždy platná hodnota (viz ui_scale_sanitize_monitor()). */
static float s_monitor_scale = 1.0f;
/**
 * @brief Uložené ruční měřítko v procentech; vždy v UI_SCALE_USER_MIN až UI_SCALE_USER_MAX.
 *
 * Atomické: hodnotu smí zapsat i jiné než UI vlákno (propagace z INI).
 */
static std::atomic<int> s_user_percent(UI_SCALE_USER_DEFAULT);
/** @brief Čeká žádost o přenesení měřítka do ImGui (ui_scale_request_apply()). */
static std::atomic<bool> s_apply_requested(false);

/**
 * @brief Nahradí neplatné měřítko monitoru hodnotou 1,0.
 * @param monitor_scale Měřítko monitoru z vnějšku.
 * @return monitor_scale, je-li konečné a v UI_SCALE_MONITOR_MIN až UI_SCALE_MONITOR_MAX; jinak 1,0.
 */
static float ui_scale_sanitize_monitor(float monitor_scale)
{
    /* porovnání s NaN je vždy nepravdivé, podmínka tedy NaN vyřadí */
    if (!(monitor_scale >= UI_SCALE_MONITOR_MIN && monitor_scale <= UI_SCALE_MONITOR_MAX)) return 1.0f;
    return monitor_scale;
}

/**
 * @brief Ořízne ruční měřítko do povoleného rozsahu.
 * @param percent Procenta z vnějšku.
 * @return Hodnota v UI_SCALE_USER_MIN až UI_SCALE_USER_MAX.
 */
static int ui_scale_clamp_user(int percent)
{
    if (percent < UI_SCALE_USER_MIN) return UI_SCALE_USER_MIN;
    if (percent > UI_SCALE_USER_MAX) return UI_SCALE_USER_MAX;
    return percent;
}

float ui_scale_compute(float monitor_scale, int user_percent)
{
    return ui_scale_sanitize_monitor(monitor_scale) * ((float)ui_scale_clamp_user(user_percent) / 100.0f);
}

float ui_scale_monitor_from_window(float display_scale, float pixel_density)
{
    if (!isfinite(display_scale) || display_scale <= 0.0f) return display_scale;
    if (!isfinite(pixel_density) || pixel_density <= 0.0f) return display_scale;
    return display_scale / pixel_density;
}

void ui_scale_set_monitor(float monitor_scale)
{
    s_monitor_scale = ui_scale_sanitize_monitor(monitor_scale);
}

float ui_scale_get_monitor(void)
{
    return s_monitor_scale;
}

void ui_scale_set_user_percent(int percent)
{
    s_user_percent = ui_scale_clamp_user(percent);
}

int ui_scale_get_user_percent(void)
{
    return s_user_percent;
}

float ui_scale_get(void)
{
    return ui_scale_compute(s_monitor_scale, s_user_percent);
}

float ui_px(float logical_px)
{
    if (logical_px == 0.0f) return 0.0f;
    const float sign = (logical_px < 0.0f) ? -1.0f : 1.0f;
    float px = floorf(fabsf(logical_px) * ui_scale_get() + 0.5f);
    if (px < 1.0f) px = 1.0f;
    return sign * px;
}

void ui_scale_apply_to_imgui(void)
{
    if (!ImGui::GetCurrentContext()) return;
    /* barvy a rozměry stylu z čerstvého základu v novém měřítku (nenásobí se opakovaně) */
    ui_theme_apply(ui_scale_get());
    ImGuiStyle &style = ImGui::GetStyle();
    /* ImGui počítá velikost písma jako FontSizeBase * FontScaleMain * FontScaleDpi (ImGui::UpdateCurrentFontSize()) */
    style.FontSizeBase = UI_FONT_BASE;
    /* uvnitř snímku ImGui přepisuje style.FontSizeBase velikostí právě platného písma (PushFont / PopFont);
     * tahle hodnota se uplatní na začátku dalšího snímku (ImGui::UpdateFontsNewFrame()) */
    style._NextFrameFontSizeBase = UI_FONT_BASE;
    style.FontScaleDpi = s_monitor_scale;
    style.FontScaleMain = (float)s_user_percent.load() / 100.0f;
}

float ui_field_width(const char *sample)
{
    const float text_w = (sample && *sample) ? ImGui::CalcTextSize(sample).x : 0.0f;
    return ceilf(text_w + 2.0f * ImGui::GetStyle().FramePadding.x + ui_px(2.0f));
}

void ui_scale_request_apply(void)
{
    s_apply_requested.store(true);
}

bool ui_scale_apply_pending(void)
{
    if (!s_apply_requested.exchange(false)) return false;
    ui_scale_apply_to_imgui();
    return true;
}

ImVec2 ui_px2(float logical_w, float logical_h)
{
    return ImVec2(ui_px(logical_w), ui_px(logical_h));
}
