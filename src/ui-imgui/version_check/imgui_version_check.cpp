/**
 * @file   imgui_version_check.cpp
 * @brief  Okna kontroly verze: Version Check Setup (nastavení) a Version Check Report (výsledek).
 *
 * Okno Setup je formulář ze sdílených prvků (ui_form.h, ui_widgets.h):
 * volby drží ve statických proměnných a do jádra (version_check.h) je zapíše
 * až tlačítko Apply (nebo Enter). Křížek a Esc okno zavřou bez zápisu.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"
#include "libs/imgui/imgui.h"
#include <stdio.h>
#include <glib.h>
#include <algorithm> // pro std::max
#include <string>
#include <cstdint>
#include <cstdio>  // std::snprintf
#include <sstream> // std::ostringstream fallback formatter

// Lokalizace
#include "i18n.h"

#include "ui/version_check/ui_version_check.h"
#include "version_check/version_check.h"
#include "cfgmain.h"
#include "build_revision/build_revision.h"

extern "C"
{
    void imgui_version_check_setup_window(bool *p_open);
    void imgui_version_check_result_window(bool *p_open);
    void imgui_version_check_report_done(st_VERSION_BRANCH *branch);
};

st_VERSION_BRANCH *g_ui_version_check_branch = NULL;
GMutex g_ui_version_check_branch_mutex;

void imgui_version_check_report_done(st_VERSION_BRANCH *branch)
{
    if (branch == NULL)
        return;

    g_mutex_lock(&g_ui_version_check_branch_mutex);

    g_gui->showVersionCheckResultWindow = true;
    g_ui_version_check_branch = version_check_copy_branch(branch);
    if (g_ui_version_check_branch == NULL)
    {
        fprintf(stderr, "%s():%d - ERROR: g_ui_version_check_branch == NULL\n", __func__, __LINE__);
    };

    g_mutex_unlock(&g_ui_version_check_branch_mutex);
}

/** @brief Výchozí šířka okna Version Check Setup v logických px (delší překlad ji zvětší). */
#define VERSION_CHECK_SETUP_WIN_W 440.0f
/** @brief Odhad výšky okna Version Check Setup v logických px pro první umístění. */
#define VERSION_CHECK_SETUP_WIN_H 220.0f

/**
 * @brief Vykreslí okno Version Check Setup.
 *
 * Při prvním volání načte periodu a nastavení proxy z jádra do statických
 * proměnných okna. Apply (i Enter) okno zavře, zapíše nastavení proxy
 * (version_check_set_proxy_settings(), u ruční proxy i
 * version_check_set_proxy_server()) a při změně periody ji zapíše
 * (version_check_set_period()) a případně hned spustí kontrolu
 * (version_check_run_test()). Křížek a Esc okno zavřou bez zápisu.
 *
 * @param p_open Příznak otevření okna; nesmí být NULL. Apply, Esc a křížek ho shodí.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_version_check_setup_window(bool *p_open)
{
    static en_VERSION_CHECK_PERIOD selected_period = VERSION_CHECK_DEFAULT_PERIOD;
    static en_VERSION_CHECK_PROXY selected_proxy = VERSION_CHECK_PROXY_NONE;
    static char proxy_buffer[256] = {0};

    /* Počítadlo framů pro jednorázový OS-level raise okna po jeho zobrazení
     * (viz blok za Begin). 0 = neaktivní. */
    static int s_raise_pending_frames = 0;

    static bool initialized = false;
    if (!initialized)
    {
        selected_period = version_check_get_period();
        selected_proxy = version_check_get_proxy_settings();

        if (selected_period == VERSION_CHECK_PERIOD_UNKNOWN)
        {
            selected_period = VERSION_CHECK_DEFAULT_PERIOD;
        };

        // g_print("selected_period: %d\n", selected_period);
        // g_print("selected_proxy: %d\n", selected_proxy);

        const char *current_proxy = version_check_get_proxy_server();
        if (current_proxy)
        {
            strncpy(proxy_buffer, current_proxy, sizeof(proxy_buffer) - 1);
            proxy_buffer[sizeof(proxy_buffer) - 1] = '\0';
        };
        initialized = true;
    };

    /* přeložené texty; popisky řádků určují šířku sloupce popisků */
    const char *labels[] = { _("Check period"), _("Proxy server (optional)") };
    const char *period_items[] = {
        _("never"),
        _("daily"),
        _("weekly"),
        _("monthly"),
        _("sometimes")};
    const char *proxy_items[] = {
        _("none"),
        _("from system environment"),
        _("manual")};

    float control_px = ui_combo_fit_width(period_items, IM_ARRAYSIZE(period_items));
    const float proxy_px = ui_combo_fit_width(proxy_items, IM_ARRAYSIZE(proxy_items));
    if (proxy_px > control_px) control_px = proxy_px;
    const float win_w = ui_form_fit_window_width(VERSION_CHECK_SETUP_WIN_W, labels, IM_ARRAYSIZE(labels), control_px);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize;

    const st_UI_WINDOW_SPEC version_check_setup_spec = { _("Version Check Setup"), "mz800emu - Version Check Setup##mz800emu - Version Check Setup", win_w, VERSION_CHECK_SETUP_WIN_H,
                                                         win_w, 0.0f, flags, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (!ui_window_begin(&version_check_setup_spec, p_open))
    {
        ui_window_end();
        return;
    };

    /* Esc zavře okno stejně jako křížek (bez zápisu nastavení) */
    if (ui_window_escape_pressed())
    {
        *p_open = false;
    };

    /* Při prvním zobrazení okna (Appearing) ho dostaneme do popředí
     * (otevření z menu Tools > Version Check nebo tlačítkem Setup okna
     * s výsledkem kontroly), aby se neotevřelo za main oknem/terminálem.
     *
     * Dříve se to řešilo permanentním ImGuiViewportFlags_TopMost na window
     * class (= SDL_WINDOW_ALWAYS_ON_TOP). To ale rozbíjelo combo roletky:
     * dropdown, který přesáhne obrys okna, vznikne v multi-viewport ImGui
     * jako separátní NE-topmost OS viewport a always-on-top rodič ho překryl
     * (roletka se "otevřela pod oknem"). ImGui popupům TopMost záměrně nedává
     * (imgui.cpp - auto-TopMost jen pro Tooltip), takže to nešlo obejít přes
     * window class popupu.
     *
     * Místo toho okno jednorázově raisneme na OS úrovni přes
     * Platform_SetWindowFocus (= SDL_RaiseWindow) - stejný vzor jako Stack
     * Monitor okno. SetWindowFocus mění jen ImGui-interní z-order, NE OS
     * window order, proto je nutný ještě platform raise. Platform window
     * separátního viewportu nemusí existovat hned na prvním Appearing framu,
     * proto raise zkoušíme po několik framů, dokud se nepovede. */
    if (ImGui::IsWindowAppearing())
    {
        ImGui::SetWindowFocus();
        s_raise_pending_frames = 5;
    };
    if (s_raise_pending_frames > 0)
    {
        s_raise_pending_frames--;
        ImGuiViewport *vp = ImGui::GetWindowViewport();
        ImGuiViewport *main_vp = ImGui::GetMainViewport();
        ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
        if (vp && (vp != main_vp) && vp->PlatformWindowCreated && pio.Platform_SetWindowFocus)
        {
            pio.Platform_SetWindowFocus(vp);
            s_raise_pending_frames = 0;
        };
    };

    /* úvodní odstavec vedlejší barvou, zalomený na šířku obsahu okna */
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(_("Check online for the latest version of the emulator. If a new version is found, an information window is shown."));
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ui_gap(UI_GROUP_GAP);

    int period_index = 0;
    switch (selected_period)
    {
    case VERSION_CHECK_PERIOD_DAILY:
        period_index = 1;
        break;
    case VERSION_CHECK_PERIOD_WEEKLY:
        period_index = 2;
        break;
    case VERSION_CHECK_PERIOD_MONTHLY:
        period_index = 3;
        break;
    case VERSION_CHECK_PERIOD_SOMETIMES:
        period_index = 4;
        break;
    case VERSION_CHECK_PERIOD_NEVER:
    default:
        period_index = 0;
        break;
    };

    int proxy_index = (int)selected_proxy;

    if (ui_form_begin("version_check_setup", labels, IM_ARRAYSIZE(labels)))
    {
        ui_form_row(labels[0]);
        if (ui_combo("##period_option", &period_index, period_items, IM_ARRAYSIZE(period_items)))
        {
            switch (period_index)
            {
            case 1:
                selected_period = VERSION_CHECK_PERIOD_DAILY;
                break;
            case 2:
                selected_period = VERSION_CHECK_PERIOD_WEEKLY;
                break;
            case 3:
                selected_period = VERSION_CHECK_PERIOD_MONTHLY;
                break;
            case 4:
                selected_period = VERSION_CHECK_PERIOD_SOMETIMES;
                break;
            case 0:
            default:
                selected_period = VERSION_CHECK_PERIOD_NEVER;
                break;
            };
        };

        ui_form_row(labels[1]);
        if (ui_combo("##proxy_option", &proxy_index, proxy_items, IM_ARRAYSIZE(proxy_items)))
        {
            selected_proxy = (en_VERSION_CHECK_PROXY)proxy_index;
        };

        /* adresa proxy jen při ruční volbě; jinak řádek zůstává prázdný, aby okno neměnilo výšku */
        ui_form_row_nolabel();
        if (selected_proxy == VERSION_CHECK_PROXY_MANUAL)
        {
            ImGui::InputText("##proxy_input", proxy_buffer, sizeof(proxy_buffer));
        }
        else
        {
            ImGui::Dummy(ImVec2(ui_form_control_width(), ui_px(UI_CONTROL_H)));
        };

        ui_form_end();
    };

    const char *buttons[] = { _L("Apply") };
    /* Patička bez nápovědy: okno se otevírá jen z menu Tools > Version Check
     * nebo tlačítkem Setup okna s výsledkem, odkaz na menu by byl navíc. */
    ui_dialog_footer_begin(NULL, buttons, 1);
    const bool do_apply = ui_dialog_footer_button(buttons[0], UI_BUTTON_PRIMARY);
    ui_dialog_footer_end();

    if (do_apply)
    {
        *p_open = false;
        version_check_set_proxy_settings(selected_proxy);
        if (selected_proxy == VERSION_CHECK_PROXY_MANUAL)
        {
            version_check_set_proxy_server(proxy_buffer);
        };

        en_VERSION_CHECK_PERIOD old_period = version_check_get_period();

        if (old_period != selected_period)
        {
            version_check_set_period(selected_period);

            /* stejné pravidlo jako při startu (version_check_is_due()): perioda
             * never kontrolu nespouští, jinak rozhoduje den poslední kontroly */
            uint32_t last_check = version_check_get_last_check();
            uint32_t unix_days = version_check_get_unix_days();
            if (version_check_is_due(selected_period, last_check, unix_days))
            {
                g_print("Version check: %d days since last check\n", unix_days - last_check);
                version_check_run_test(false);
            };
        };
    };

    ui_window_end();
};

static void CenteredTextLinkOpenURL(const char *label, const char *url)
{
    float window_width = ImGui::GetWindowSize().x;
    float text_width = ImGui::CalcTextSize(label).x;

    ImGui::SetCursorPosX((window_width - text_width) * 0.5f);
    ImGui::TextLinkOpenURL(label, url);
}

void imgui_version_check_result_window(bool *p_open)
{
    if (p_open && !*p_open)
        return;

    const uint32_t running_revision = build_revision_get_int();
    const uint32_t running_version = cfgmain_get_version_uint32();

    const bool new_version_available = (g_ui_version_check_branch &&
                                        (g_ui_version_check_branch->version > running_version ||
                                         g_ui_version_check_branch->revision > running_revision));

    ImGuiWindowFlags win_flags = ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_NoCollapse |
                                 ImGuiWindowFlags_AlwaysAutoResize;

    const st_UI_WINDOW_SPEC version_check_report_spec = { _("MZ800 Emulator Version Check Report"), "MZ800 Emulator Version Check Report##MZ800 Emulator Version Check Report", 286.0f, 229.0f, 0.0f, 0.0f, win_flags, UI_WINDOW_PLACE_PORTRAIT };
    if (!ui_window_begin(&version_check_report_spec, p_open))
    {
        ui_window_end();
        return;
    }

    g_mutex_lock(&g_ui_version_check_branch_mutex);

    // ── Headline ────────────────────────────────────────────────────────────
    ImGui::Text("%s", new_version_available ? _("A new version of the mz800emu software is available") : _("Your mz800emu software version is up to date"));

    ImGui::Spacing();
    ImGui::Text(" ");

    // ── Dynamic‑width table ────────────────────────────────────────────────
    const ImGuiTableFlags table_flags = ImGuiTableFlags_BordersInnerV |
                                        ImGuiTableFlags_BordersOuter |
                                        ImGuiTableFlags_RowBg |
                                        ImGuiTableFlags_SizingFixedFit; // NEW: auto‑fit columns

    if (ImGui::BeginTable("##verchecktbl", 3, table_flags))
    {
        // No hard‑coded widths – let ImGui size things based on content.
        ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoHide);
        ImGui::TableSetupColumn(_("Running"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(_("Available"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        auto row = [](const char *label, const std::string &running, const std::string &available)
        {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(label);
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(running.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(available.c_str());
        };

        char *branch_version_txt = g_ui_version_check_branch ? ui_version_check_create_version_string(g_ui_version_check_branch->version) : NULL;

        row(_("Tag"), CFGMAIN_EMULATOR_VERSION_TAG, g_ui_version_check_branch ? g_ui_version_check_branch->tag->str : "―");
        row(_("Version"), CFGMAIN_EMULATOR_VERSION_NUM_STRING, branch_version_txt ? branch_version_txt : "―");
        row(_("Revision"), std::to_string(running_revision), g_ui_version_check_branch ? std::to_string(g_ui_version_check_branch->revision) : "―");
        row(_("Build date"), cfgmain_get_build_date(), g_ui_version_check_branch ? g_ui_version_check_branch->date->str : "―");

        if (branch_version_txt != NULL)
        {
            g_free(branch_version_txt);
            branch_version_txt = NULL;
        };

        ImGui::EndTable();
    }

    if (g_ui_version_check_branch->msg != NULL)
    {
        ImGui::Text(" ");
        ImGui::TextUnformatted(g_ui_version_check_branch->msg->str);
    };

    const char *url = ui_version_check_get_url_by_tag(g_ui_version_check_branch->tag->str);
    if (url != NULL)
    {
        ImGui::Text(" ");
        CenteredTextLinkOpenURL(url, url);
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Text(" ");

    // ── Buttons ────────────────────────────────────────────────────────────
    const float button_w = ui_px(57.0f);

    if (ImGui::Button(_L("Setup"), ImVec2(button_w, 0)))
    {
        g_gui->showVersionCheckSetupWindow = true;
    };

    ImGui::SameLine();
    if (ImGui::Button(_L("Close"), ImVec2(button_w, 0)) && p_open)
    {
        *p_open = false;
        version_check_branch_free(g_ui_version_check_branch);
        g_ui_version_check_branch = NULL;
    };

    g_mutex_unlock(&g_ui_version_check_branch_mutex);

    ui_window_end();
}
