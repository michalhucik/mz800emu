/**
 * @file gdg_window_mz700.cpp
 * @brief Debugger: okno stavu GDG - tělo pro MZ-700.
 *
 * GDG na MZ-700 nemá žádný vlastní stav, který by okno ukazovalo
 * (atributová RAM, generátor znaků a blikání kurzoru nejsou součást GDG).
 * Tělo okna je proto věta, která to říká, a společný oddíl Raster.
 *
 * Soubor se překládá jen pro MZARCH == 700; v buildu MZ-800 a MZ-1500 je
 * celé tělo vyřazené, takže ho CMake smí sbírat pro všechny stroje.
 *
 * License: GPLv3.
 */

#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "mzarch/mzarch_config.h"

#if MZARCH == 700

#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "libs/imgui/imgui.h"

#include "i18n.h"

#include "ui-imgui/debugger/gdg_window.h"

/**
 * @brief Vykreslí tělo okna GDG State pro MZ-700: informační větu a společný oddíl Raster.
 *
 * Volá se z `gdg_window.cpp` uvnitř otevřeného okna. Stav GDG nemění.
 */
void gdg_window_render_mz700(void)
{
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(_("MZ-700 GDG has no platform-specific state."));
    ImGui::TextUnformatted(_("See common Raster section below for live timing info."));
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ui_gap(UI_ROW_GAP);

    gdg_window_render_raster(-1);
}

#endif /* MZARCH == 700 */
