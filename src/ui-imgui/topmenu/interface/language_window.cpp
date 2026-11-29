/**
 * @file language_window.cpp
 * @brief Okno Language: výběr jazyka UI ze seznamu.
 *
 * Menu -> Interface -> Language...
 *
 * Seznam řádků ui_list_row() (ui_widgets.h): vlaječka, nativní jméno jazyka,
 * zvolený jazyk je zvýrazněný. Volba platí hned po kliknutí (i18n_lang_set()),
 * okno nemá potvrzovací tlačítko. Křížek a Esc okno zavřou.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "main.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>

#include "libs/imgui/imgui.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/bootstrap/images.h"
#include "ui-imgui/auto_layout.h"

// Lokalizace
#include "i18n.h"

extern "C"
{
#include "emulator/i18n_lang.h"
#include "emulator/cfgmain.h"
    void imgui_language_window(void);
}

/** @brief Nejmenší šířka okna v logických px (delší překlad volby podle systému ji zvětší). */
#define LANGUAGE_WIN_W 280.0f
/** @brief Odhad výšky okna v logických px pro první umístění (okno má velikost podle obsahu). */
#define LANGUAGE_WIN_H 460.0f
/** @brief Šířka vlaječky v řádku seznamu v logických px. */
#define LANGUAGE_FLAG_W 24.0f
/** @brief Výška vlaječky v řádku seznamu v logických px (poměr stran 3:2). */
#define LANGUAGE_FLAG_H 16.0f

/**
 * @brief Vykreslí okno Language.
 *
 * Volá se každý snímek; kreslí jen při g_gui->showLanguageWindow. Klik na
 * řádek (nebo Enter / mezerník na řádku s fokusem) jiného než současného
 * jazyka zavolá i18n_lang_set(); okno zůstává otevřené.
 *
 * @pre UI vlákno, uvnitř snímku ImGui; g_gui je platné.
 */
void imgui_language_window(void)
{
    if (!g_gui->showLanguageWindow)
        return;

    const char *title = _("Language");

    /* text volby podle systému (jediný překládaný řádek) určuje, zda okno potřebuje víc než nejmenší šířku */
    char auto_label[128];
    snprintf(auto_label, sizeof(auto_label), "%s (auto)", _("System default"));
    float win_w = LANGUAGE_WIN_W;
    {
        float row_px = ui_list_row_fit_width(LANGUAGE_FLAG_W, auto_label);
        for (int i = 0; i < I18N_LANG_COUNT; i++)
        {
            if (g_i18n_lang_info[i].id == I18N_LANG_AUTO) continue;
            const float w = ui_list_row_fit_width(LANGUAGE_FLAG_W, g_i18n_lang_info[i].native_name);
            if (w > row_px) row_px = w;
        }
        const float scale = ui_px(1000.0f) / 1000.0f;
        const float need = ceilf((row_px + 2.0f * ui_px(UI_WINDOW_PAD)) / scale) + 1.0f;
        if (need > win_w) win_w = need;
    }

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse;
    const st_UI_WINDOW_SPEC win_spec = { title, "Language", win_w, LANGUAGE_WIN_H, win_w, 0.0f, flags, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (!ui_window_begin(&win_spec, &g_gui->showLanguageWindow))
    {
        ui_window_end();
        return;
    }

    /* Esc zavře okno stejně jako křížek */
    if (ui_window_escape_pressed())
        g_gui->showLanguageWindow = false;

    en_I18N_LANG current = g_i18n_lang_settings.language;
    bool changed = false;

    for (int i = 0; i < I18N_LANG_COUNT; i++)
    {
        const st_I18N_LANG_INFO *info = &g_i18n_lang_info[i];

        /* Vlaječka (bitmapa z images.h); chybí-li, zůstane místo prázdné */
        ImTextureID icon = ImTextureID_Invalid;
        if (info->flag_image)
        {
            ui_glimage_t *flag = imgui_images_get_image_by_name(info->flag_image);
            if (flag)
                icon = (ImTextureID)flag->texture;
        }

        /* Popisek: pro AUTO je speciální, pro ostatní nativní název */
        const char *label = (info->id == I18N_LANG_AUTO) ? auto_label : info->native_name;

        if (ui_list_row(info->code, icon, LANGUAGE_FLAG_W, LANGUAGE_FLAG_H, label, current == info->id))
        {
            if (current != info->id)
            {
                current = info->id;
                changed = true;
            }
        }

        /* volba podle systému je od jazyků oddělená linkou */
        if (info->id == I18N_LANG_AUTO && i + 1 < I18N_LANG_COUNT)
        {
            ImDrawList *dl = ImGui::GetWindowDrawList();
            const float gap = ui_px(UI_ROW_GAP * 0.5f);
            const float bw = ui_border_px();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float w = ImGui::GetContentRegionAvail().x;
            dl->AddRectFilled(ImVec2(p.x, p.y + gap), ImVec2(p.x + w, p.y + gap + bw), ui_col(UI_COL_BORDER));
            ImGui::Dummy(ImVec2(w, 2.0f * gap + bw));
        }
    }

    if (changed)
    {
        i18n_lang_set(current);
    }

    ui_window_end();
}
