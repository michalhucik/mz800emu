/**
 * @file dsk_create_window.cpp
 * @brief Okno DSK Tools - mzdisk: oznámení, že nástroje pro obrazy DSK jsou v samostatné aplikaci mzdisk.
 *
 * Původní implementace DSK Create dialog (= GUI pro vytváření Extended CPC
 * DSK image souborů s předdefinovanými geometriemi) byla odstraněna. Funkce
 * je nyní v samostatné aplikaci mzdisk: https://github.com/michalhucik/mzdisk
 *
 * Okno se otevírá rámem uikit (ui_window_begin() / ui_window_end(): stabilní
 * ID "dsk_info_window", globální zkratky při fokusu, Esc zavře). Šířka
 * textu je pevná v logických px (DSK_TEXT_W), výška podle obsahu, takže se
 * vejde i delší překlad. Pod textem URL neproporcionálním písmem v barvě
 * akcentu a patička dialogu: Copy URL, Open URL a hlavní tlačítko Close
 * (Enter).
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "main.h"
#include "libs/imgui/imgui.h"
#include "i18n.h"

#include "dsk_create_window.h"

/* URL na samostatnou aplikaci mzdisk - definováno jako konstanta pro
 * konzistentní použití v Copy URL + Open URL handlerech. */
static const char *DSK_MZDISK_URL = "https://github.com/michalhucik/mzdisk";

/**
 * @brief Šířka textu okna v logických px (zalamuje se na ni; okno je o okraje širší).
 *
 * Dřívější okno mělo pevně 434 x 150 logických px s okrajem stylu, tedy
 * obsah asi 418 px; šířka zůstává, výška se teď řídí obsahem.
 */
#define DSK_TEXT_W 418.0f

/**
 * @brief Open URL se nepodařilo (chybí obsluha systému nebo vrátila neúspěch): okno ukazuje zprávu.
 *
 * Nastaví ho tlačítko Open URL, vynuluje ui_message_modal() po zavření
 * zprávy a zavření okna (zpráva nepřejde do dalšího otevření).
 */
static bool s_open_failed = false;

extern "C" void imgui_dsk_create_window(bool *p_open)
{
    if (!p_open || !*p_open)
    {
        s_open_failed = false;
        return;
    };

    /* Multi-viewport ImGui aktivní - TopMost flag zajistí, že SDL platform
     * window bude vždy nahoře v OS Z-orderu (= nezakryjí ho main / terminál). */
    {
        ImGuiWindowClass wc;
        wc.ViewportFlagsOverrideSet = ImGuiViewportFlags_TopMost;
        ImGui::SetNextWindowClass(&wc);
    }

    /* velikost z obsahu (šířku drží text DSK_TEXT_W, výška roste s překladem);
     * ID "dsk_info_window" je ID dřívějšího jména okna, uložená poloha platí */
    const st_UI_WINDOW_SPEC spec = {_("DSK Tools - mzdisk"), "dsk_info_window", 0.0f, 0.0f, 0.0f, 0.0f,
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_AlwaysAutoResize,
                                    UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_TOOL};
    if (!ui_window_begin(&spec, p_open))
    {
        ui_window_end();
        return;
    };

    /* Esc rámu uikit: ne ten, který zavírá zprávu o neúspěšném Open URL */
    const bool esc = ui_window_escape_pressed();

    const float text_w = ui_px(DSK_TEXT_W);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + text_w);
    ImGui::TextUnformatted(_("DSK image tools have moved to a separate standalone application "
                             "called mzdisk."));
    ui_gap(UI_ROW_GAP);
    ImGui::TextUnformatted(_("Project page:"));
    ImGui::PopTextWrapPos();
    ui_gap(UI_ROW_GAP);

    /* URL neproporcionálním písmem (snadnější čtení a opis) v barvě akcentu */
    {
        UiMonoFontScope mono;
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_ACCENT_TEXT));
        ImGui::TextUnformatted(DSK_MZDISK_URL);
        ImGui::PopStyleColor();
    }
    ui_test_mark("dsk.url");
    /* šířka obsahu: text okna (i když je URL nebo překlad kratší) */
    ImGui::Dummy(ImVec2(text_w, 0.0f));

    /* patička: Copy URL a Open URL vlevo od hlavního Close (Enter) */
    const char *buttons[3] = {_L("Copy URL"), _L("Open URL"), _L("Close")};
    ui_dialog_footer_begin(NULL, buttons, 3);
    if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT))
    {
        ImGui::SetClipboardText(DSK_MZDISK_URL);
        /* Okno NEzavírat - uživatel může pak ještě kliknout Open URL nebo Close. */
    };
    ui_test_mark("dsk.copy_url");
    if (ui_dialog_footer_button(buttons[1], UI_BUTTON_DEFAULT))
    {
        /* ImGui platform helper - na Windows volá ShellExecuteW open,
         * na Linux xdg-open. Default implementace registrovaná v
         * ImGuiContext při init. Okno se zavře jen po úspěšném otevření;
         * chybějící obsluha nebo neúspěch ukáže zprávu a okno zůstane
         * (uživatel může URL zkopírovat, V275). */
        ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
        const bool opened = pio.Platform_OpenInShellFn
                            && pio.Platform_OpenInShellFn(ImGui::GetCurrentContext(), DSK_MZDISK_URL);
        if (opened)
            *p_open = false;
        else
            s_open_failed = true;
    };
    ui_test_mark("dsk.open_url");
    if (ui_dialog_footer_button(buttons[2], UI_BUTTON_PRIMARY))
    {
        *p_open = false;
    };
    ui_test_mark("dsk.close");
    ui_dialog_footer_end();

    /* zpráva o neúspěšném Open URL; Enter nebo Esc, který ji zavřel, okno nezavře
     * (ui_message_modal() klávesu zamkne a Esc rámu v tomto snímku testoval popup) */
    (void)ui_message_modal("dsk_open_url_failed", &s_open_failed, _("Open URL"),
                           _("The web browser could not be opened. Use Copy URL and paste the address into the browser."));

    /* Esc zavře okno (= jako Close) */
    if (esc)
    {
        *p_open = false;
    };

    ui_window_end();
}
