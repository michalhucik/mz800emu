/**
 * @file chip_window_helpers.cpp
 * @brief Sdílená bublina řádku a text ochrany médií oken stavu čipů a zařízení - implementace.
 *
 * Viz `chip_window_helpers.h`.
 *
 * License: GPLv3.
 */

#include "libs/imgui/imgui.h"
#include "i18n.h"
#include "chip_window_helpers.h"
#include "ui-imgui/uikit/ui_widgets.h"

#include <stdio.h>

void chip_tooltip(const char *text, const char *internal)
{
    const bool has_text = text && *text;
    const bool has_internal = internal && *internal;
    if (!has_text && !has_internal) return;
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
    char buf[1536];
    if (has_text && has_internal)
        snprintf(buf, sizeof(buf), "%s\n\n%s", text, internal);
    else
        snprintf(buf, sizeof(buf), "%s", has_text ? text : internal);
    ui_tooltip(buf);
}

void chip_protection_text(bool readonly, const char *own, const char *own2, bool replay, char *buf, size_t size)
{
    const char *const reasons[] = { own, own2, replay ? _("input replay") : NULL };
    size_t used = (size_t)snprintf(buf, size, "%s", readonly ? _("yes") : _("no"));
    const char *sep = " (";
    for (const char *r : reasons) {
        if (!r || used >= size) continue;
        used += (size_t)snprintf(buf + used, size - used, "%s%s", sep, r);
        sep = ", ";
    }
    if (sep[0] == ',' && used < size) snprintf(buf + used, size - used, ")");
}
