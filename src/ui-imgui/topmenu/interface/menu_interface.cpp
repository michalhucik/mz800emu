#include "main.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <glib.h>

#include "libs/imgui/imgui.h"
#include "ui-imgui/bootstrap/myimgui.h"

// Lokalizace
#include "i18n.h"

extern "C"
{
#include "emulator/i18n_lang.h"
    void imgui_menu_interface(void);
}

#include "ui-imgui/topmenu/topmenu.h"
#include "ui-imgui/mywidgets/mywidgets.h"
#include "ui-imgui/uikit/ui_scale.h"

/** @brief Hodnoty ručního měřítka UI nabízené v menu Interface > UI Scale (procenta, vzestupně). */
static const int s_ui_scale_choices[] = {75, 90, 100, 110, 125, 150};

/**
 * @brief Podmenu Interface > UI Scale: ruční měřítko UI (velikost písma a prvků všech oken a menu).
 *
 * Vybraná hodnota se uloží do modulu ui_scale a do ImGui se přenese na
 * začátku dalšího snímku (ui_scale_request_apply()), tedy hned a bez
 * restartu; do INI ji zapíše ui_scale_cfg při ukládání konfigurace.
 * Hodnota z INI, která není mezi nabízenými, nemá označenou žádnou položku.
 *
 * @pre UI vlákno, uvnitř otevřeného menu Interface.
 */
static void imgui_menu_ui_scale(void)
{
    if (!ImGui::BeginMenu(_L("UI Scale"))) return;
    const int current = ui_scale_get_user_percent();
    for (size_t i = 0; i < G_N_ELEMENTS(s_ui_scale_choices); i++)
    {
        const int percent = s_ui_scale_choices[i];
        char label[16];
        snprintf(label, sizeof(label), "%d %%", percent);
        if (MenuRadioItem(label, current == percent) && current != percent)
        {
            ui_scale_set_user_percent(percent);
            ui_scale_request_apply();
        };
    };
    ImGui::EndMenu();
}

void imgui_menu_interface(void)
{
    if (ImGui::BeginMenu(_L("Interface")))
    {

        imgui_menu_display();

        if (ImGui::MenuItem(_L("Audio..."), NULL))
        {
            g_gui->showAudioWindow = true;
        };

        imgui_menu_keyjoy();

        imgui_menu_ui_scale();

        ImGui::Separator();

        /* Položka jazyk: v neangličtině přidáme "(Language)" za lokalizovaný název */
        {
            const char *lang_label = _("Language...");
            char lang_buf[128];
            if (strcmp(lang_label, "Language...") != 0)
            {
                /* Lokalizovaný název + anglický v závorce: "Jazyk... (Language)" */
                /* Odstraníme "..." z konce pro závorku */
                char base[64];
                snprintf(base, sizeof(base), "%s", lang_label);
                char *dots = strstr(base, "...");
                if (dots) *dots = '\0';
                snprintf(lang_buf, sizeof(lang_buf), "%s (Language)...", base);
                lang_label = lang_buf;
            }

            if (ImGui::MenuItem(lang_label, NULL))
            {
                g_gui->showLanguageWindow = true;
            };
        }

        ImGui::EndMenu();
    };
}
