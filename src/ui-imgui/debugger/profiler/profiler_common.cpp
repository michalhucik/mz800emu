/**
 * @file   profiler_common.cpp
 * @brief  Společné části tří záložek okna CPU Profiler (viz profiler_common.h).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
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

#include <math.h>
#include <stdio.h>
#include <time.h>

#include <algorithm>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "i18n.h"

#include "profiler_common.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"


bool profiler_run_button(bool active, const char *tooltip)
{
    const char *start = _L("Start##profiler_run");
    const char *stop = _L("Stop##profiler_run");
    const float w = ImMax(ui_button_icon_fit_width(start, ICON_LC_PLAY), ui_button_icon_fit_width(stop, ICON_LC_SQUARE));
    ui_toolbar_item();
    const bool pressed = ui_button_icon(active ? stop : start, active ? ICON_LC_SQUARE : ICON_LC_PLAY, UI_BUTTON_PRIMARY, w);
    ui_tooltip(tooltip);
    return pressed;
}


float profiler_col_w(const char *header, const char *sample, bool mono)
{
    char shown[64], upper[64];
    const char *end = ImGui::FindRenderedTextEnd(header);
    snprintf(shown, sizeof(shown), "%.*s", (int)(end - header), header);
    ui_text_upper(upper, sizeof(upper), shown);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float hw = ImGui::CalcTextSize(upper, NULL, false).x;
    ImGui::PopFont();
    float cw;
    {
        ImFont *font = mono ? ui_font_mono() : NULL;
        if (font) ImGui::PushFont(font, 0.0f);
        cw = ImGui::CalcTextSize(sample, NULL, false).x;
        if (font) ImGui::PopFont();
    }
    return ceilf(hw > cw ? hw : cw);
}


void profiler_open_export_dialog(const char *key, const char *title, const char *filter, const char *prefix, const char *ext)
{
    char name[96];
    time_t now = time(NULL);
    struct tm *tmv = localtime(&now);
    if (tmv) {
        snprintf(name, sizeof(name), "%s_%04d%02d%02d_%02d%02d%02d.%s", prefix, tmv->tm_year + 1900, tmv->tm_mon + 1, tmv->tm_mday,
                 tmv->tm_hour, tmv->tm_min, tmv->tm_sec, ext);
    } else {
        snprintf(name, sizeof(name), "%s.%s", prefix, ext);
    }
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.fileName = name;
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton |
                   ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_EXPORT, config);
    ImGuiFileDialog::Instance()->OpenDialog(key, title, filter, config);
}


void ProfilerSymCache::update(void)
{
    const unsigned ver = sym_db_get_version();
    if (ver == version) return;
    version = ver;
    addrs.clear();
    st_SYM_DB_ITER it;
    sym_db_iter_init(&it);
    const st_SYMBOL *s;
    while ((s = sym_db_iter_next(&it)) != NULL) {
        if (s->bank_id != 0 || s->addr > 0xFFFFu || !s->name) continue;
        addrs.push_back((uint16_t)s->addr);
    }
    std::sort(addrs.begin(), addrs.end());
    addrs.erase(std::unique(addrs.begin(), addrs.end()), addrs.end());
}


const st_SYMBOL *ProfilerSymCache::nearest(uint16_t pc, unsigned *off) const
{
    auto it = std::upper_bound(addrs.begin(), addrs.end(), pc);
    if (it == addrs.begin()) return NULL;
    const uint16_t sa = *(it - 1);
    if (off) *off = (unsigned)(pc - sa);
    return sym_db_lookup_by_addr(sa, 0);
}


void profiler_symbol_text(const ProfilerSymCache &cache, uint16_t pc, char *buf, size_t size)
{
    if (!buf || size == 0) return;
    buf[0] = '\0';
    unsigned off = 0;
    const st_SYMBOL *sym = cache.nearest(pc, &off);
    if (!sym || !sym->name) return;
    if (off) snprintf(buf, size, "%s+%u", sym->name, off);
    else snprintf(buf, size, "%s", sym->name);
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
