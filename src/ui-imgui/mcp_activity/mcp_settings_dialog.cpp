/**
 * @file   mcp_settings_dialog.cpp
 * @brief  Okno MCP Server Settings: konfigurace MCP backendu (V0.B.4).
 *
 * Formulář ze sdílených prvků (ui_form.h, ui_widgets.h) ve dvou záložkách:
 * Server (port, adresa, bezpečnostní profil, automatický start) a Wrapper
 * log (log Python wrapperu mcp_server.py). Obě záložky upravují jednu
 * editační kopii; přepnutí záložky nic neukládá.
 *
 * Pravidla z INSTRUKCE V0.B.4:
 *  - Při otevření se z g_mcp_config nakopíruje lokální editační kopie.
 *  - Save (i Enter): zapíše s_local zpět do g_mcp_config, uloží INI
 *    (dbgapi_ui_cfg_save_runtime(): moduly jádra sebere vlákno emulátoru,
 *    moduly UI a zápis toto vlákno); pokud TCP server běží, restartuje ho
 *    s novými hodnotami.
 *  - Cancel, Esc a zavření křížkem: zahodí dočasný stav.
 *  - Bind != LOCALHOST a Profile != WILD ukazují varování.
 *
 * ----------------------------- License -------------------------------------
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
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "main.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"

#include "i18n.h"
#include "mcp_settings_dialog.h"

#include "emulator/mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_MCP_TCP_ENABLED
extern "C" {
#include "emulator/mcp/mcp_config.h"
#include "emulator/mcp/tcp_server.h"
#include "emulator/cfgmain.h"
#include "emulator/debugger/dbgapi_ui.h"
}
#endif


#ifdef MZ800EMU_CFG_MCP_TCP_ENABLED

/**
 * @brief Lokální editační kopie konfigurace.
 *
 * Při fresh open (s_initialized == false) se z g_mcp_config nakopíruje
 * aktuální stav. Save kopíruje zpět; Cancel jen resetuje s_initialized.
 */
static st_MCP_CONFIG s_local;
/** @brief Editační kopie je načtená z g_mcp_config (do zavření okna). */
static bool s_initialized = false;

/** @brief Výchozí šířka okna v logických px (delší překlad ji zvětší). */
#define MCP_SETTINGS_WIN_W 560.0f
/** @brief Odhad výšky okna v logických px pro první umístění (okno má velikost podle obsahu). */
#define MCP_SETTINGS_WIN_H 400.0f


/* Položky combo boxů. Texty jsou UI-facing v angličtině. N_() je
 * značkovací makro - registruje string do .pot pro extrakci xgettextem,
 * ale nepřekládá za běhu. Runtime překlad zajistí _() / _L() na callsite
 * (viz _(s_bind_items[idx]) v renderu). Bez N_() by xgettext stringy ve
 * statickém poli neviděl a combo by se nikdy nepřeložilo.
 *
 * Konvence tokenů: kanonické identifikátory (IP adresy, názvy profilů
 * wild/confined/sandboxed/observer, log úrovně OFF/ERROR/WARNING/INFO/
 * DEBUG) zůstávají v originále i v překladu; lokalizuje se jen popisná
 * část v závorce. */
/** @brief Položky rolety Bind address - musí odpovídat pořadí en_MCP_BIND_ADDR. */
static const char *const s_bind_items[] = {
    N_("127.0.0.1 (localhost only)"),
    N_("0.0.0.0 (all interfaces - RISKY)")
};

/** @brief Položky rolety Security profile - musí odpovídat pořadí en_MCP_PROFILE. */
static const char *const s_profile_items[] = {
    N_("wild (no restrictions, dev default)"),
    N_("confined (workspace write-only) [V1.A]"),
    N_("sandboxed (whitelist + auth) [V1.A]"),
    N_("observer (read-only) [V1.A]")
};

/**
 * @brief Položky combo Log Level - musí odpovídat pořadí
 * en_MCP_WRAPPER_LOG_LEVEL.
 */
static const char *const s_wrapper_log_level_items[] = {
    N_("OFF (no log file)"),
    N_("ERROR"),
    N_("WARNING"),
    N_("INFO"),
    N_("DEBUG")
};

/**
 * @brief Položky combo Rotation Kind - musí odpovídat pořadí
 * en_MCP_WRAPPER_LOG_ROTATE_KIND.
 */
static const char *const s_wrapper_log_rotate_items[] = {
    N_("none (single append-only file)"),
    N_("size (rotate at max bytes)"),
    N_("time (rotate on time interval)")
};

/**
 * @brief Lokální editační bufery pro InputText polí.
 *
 * Sync s `s_local.wrapper_log_path` / `s_local.wrapper_log_rotate_when`
 * při fresh open dialogu. Save kopíruje zpět přes g_strdup.
 *
 * 1024 znaků pro cestu (Windows MAX_PATH = 260, ale s long path
 * podporou klidně víc). 64 pro when token (S/M/H/D/midnight/W0-W6).
 */
static char s_wrapper_log_path_buf[1024];
static char s_wrapper_log_when_buf[64];


/**
 * @brief Aplikuje editační kopii do globální konfigurace + persistuje.
 *
 * Volá se z Save tlačítka. Pokud TCP server právě běží, restartuje
 * ho s novými hodnotami (= uživatel okamžitě uvidí změnu v Tools menu).
 *
 * @pre Vlákno UI. Čeká na vlákno emulátoru (sběr konfigurace jádra,
 *      dbgapi_ui_cfg_save_runtime()), nejdéle DBGAPI_UI_CFG_SAVE_TIMEOUT_MS
 *      na vyzvednutí příkazu.
 */
static void apply_and_save(void)
{
    /* Před přepsáním globálu uvolnit jeho heap stringy. s_local drží
     * vlastní heap kopie (g_strdup'nuté při fresh open + edit) - po
     * tomto přiřazení vlastnictví přechází na g_mcp_config. */
    g_free(g_mcp_config.action_log_path);
    g_free(g_mcp_config.wrapper_log_path);
    g_free(g_mcp_config.wrapper_log_rotate_when);

    g_mcp_config = s_local;

    /* s_local stringy jsou teď ve vlastnictví g_mcp_config; pro jistotu
     * vynulujeme lokální pointery, aby je další fresh open nedouble-freenul. */
    s_local.action_log_path = NULL;
    s_local.wrapper_log_path = NULL;
    s_local.wrapper_log_rotate_when = NULL;

    /* Uložení do INI ve dvou fázích (dbgapi_ui_cfg_save_runtime()): háčky
     * save modulů jádra (i sekce [MCP], čte g_mcp_config) zavolá vlákno
     * emulátoru na požádání, toto vlákno zatím čeká; pak zde proběhnou
     * háčky modulů UI a zápis na disk. Když sběr nejde (emulátor se
     * ukončuje), hodnoty z g_mcp_config uloží ukončení. */
    (void) dbgapi_ui_cfg_save_runtime();

    /* Pokud TCP server běží, graceful restart s novými hodnotami.
     * Pokud server neběží, nic - příští Start už vezme novou config. */
    if (g_mcp_tcp_server && mcp_tcp_server_is_running(g_mcp_tcp_server))
    {
        mcp_tcp_server_stop(g_mcp_tcp_server);
        const char *bind = mcp_config_bind_addr_str(g_mcp_config.bind_addr);
        en_MCP_TCP_START_RESULT r = mcp_tcp_server_start(
            g_mcp_tcp_server, g_mcp_config.tcp_port, bind);
        if (r != MCP_TCP_START_OK)
        {
            fprintf(stderr,
                "[MCP] settings: TCP restart on %s:%d failed (rc=%d)\n",
                bind, g_mcp_config.tcp_port, (int)r);
        }
    }
}


/** @brief Indexy popisků řádků formuláře (pořadí pole labels v imgui_mcp_settings_dialog()). */
enum en_MCP_LABEL {
    MCP_L_PORT,     /**< TCP port */
    MCP_L_BIND,     /**< Bind address */
    MCP_L_PROFILE,  /**< Security profile */
    MCP_L_LEVEL,    /**< Log level */
    MCP_L_PATH,     /**< Log path */
    MCP_L_ROTATION, /**< Rotation */
    MCP_L_SIZE,     /**< Max size (MB) */
    MCP_L_WHEN,     /**< Time when */
    MCP_L_KEEP,     /**< Keep files */
    MCP_L_COUNT     /**< Počet popisků. */
};

/** @brief Největší počet položek jedné rolety dialogu (velikost pomocných polí přeložených textů). */
#define MCP_COMBO_MAX 8

/**
 * @brief Přeloží pole anglických msgid do pole ukazatelů na přeložené texty.
 * @param[out] out   Přeložené texty (řetězce vlastní gettext).
 * @param      msgid Anglická msgid.
 * @param      count Počet položek, nejvýš MCP_COMBO_MAX.
 */
static void mcp_translate(const char *out[MCP_COMBO_MAX], const char *const *msgid, int count)
{
    for (int i = 0; i < count && i < MCP_COMBO_MAX; i++) out[i] = _(msgid[i]);
}

/**
 * @brief Uvolní heap řetězce editační kopie a zneplatní ji.
 *
 * Volá se při zavření bez uložení (Cancel, Esc, křížek); při Save řetězce
 * převezme g_mcp_config (apply_and_save()).
 *
 * @post s_initialized je false, ukazatele v s_local jsou NULL.
 */
static void mcp_discard_local(void)
{
    g_free(s_local.action_log_path);
    g_free(s_local.wrapper_log_path);
    g_free(s_local.wrapper_log_rotate_when);
    s_local.action_log_path = NULL;
    s_local.wrapper_log_path = NULL;
    s_local.wrapper_log_rotate_when = NULL;
    s_initialized = false;
}

/**
 * @brief Tělo záložky Server: port, adresa, bezpečnostní profil a automatický start.
 *
 * Varování k adrese 0.0.0.0 a k profilu jinému než wild leží pod
 * zaškrtávátkem, aby jejich zobrazení neposouvalo řádky formuláře.
 *
 * @param labels Přeložené popisky řádků (MCP_L_COUNT položek).
 * @pre Uvnitř ui_tabs_body_begin() / ui_tabs_body_end().
 */
static void mcp_tab_server(const char *const *labels)
{
    if (!ui_form_begin("server", labels, MCP_L_COUNT)) return;
    const char *items[MCP_COMBO_MAX];

    /* TCP port 1024 až 65535 (privilegované porty pod 1024 vyžadují na Linuxu roota) */
    ui_form_row(labels[MCP_L_PORT]);
    int port = s_local.tcp_port;
    if (ui_stepper_int("mcp_port", &port, 1024, 65535, 1, "1024 - 65535")) s_local.tcp_port = port;

    /* Bind address - dva pevné výběry */
    ui_form_row(labels[MCP_L_BIND]);
    mcp_translate(items, s_bind_items, (int)MCP_BIND__COUNT);
    int bind_idx = (int)s_local.bind_addr;
    if (bind_idx < 0 || bind_idx >= (int)MCP_BIND__COUNT) bind_idx = 0;
    if (ui_combo("##mcp_bind", &bind_idx, items, (int)MCP_BIND__COUNT)) s_local.bind_addr = (en_MCP_BIND_ADDR)bind_idx;

    /* Security profile - jen persistuje, plné enforcement v V1.A */
    ui_form_row(labels[MCP_L_PROFILE]);
    mcp_translate(items, s_profile_items, (int)MCP_PROFILE__COUNT);
    int prof_idx = (int)s_local.profile;
    if (prof_idx < 0 || prof_idx >= (int)MCP_PROFILE__COUNT) prof_idx = 0;
    if (ui_combo("##mcp_profile", &prof_idx, items, (int)MCP_PROFILE__COUNT)) s_local.profile = (en_MCP_PROFILE)prof_idx;

    ui_form_row_nolabel();
    bool auto_start = s_local.auto_start_tcp;
    if (ui_checkbox(_L("Auto-start TCP server on emulator startup##mcp_auto_start"), &auto_start)) s_local.auto_start_tcp = auto_start;

    /* varování přes šířku formuláře */
    const float wrap_x = ImGui::GetCursorPosX() + floorf(ImGui::GetContentRegionAvail().x);
    if (s_local.bind_addr == MCP_BIND_ALL_INTERFACES) {
        ui_form_row_wide();
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_RED_TEXT);
        ImGui::PushTextWrapPos(wrap_x);
        ImGui::TextUnformatted(_("WARNING: 0.0.0.0 exposes the server to any network "
                                 "client. V0 has no authentication."));
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    if (s_local.profile != MCP_PROFILE_WILD) {
        ui_form_row_wide();
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_AMBER);
        ImGui::PushTextWrapPos(wrap_x);
        ImGui::TextUnformatted(_("Note: profile enforcement (file whitelist, capability "
                                 "gating, tool restrictions) lands in V1.A. V0 only "
                                 "persists the selected value."));
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

    ui_form_end();
}

/**
 * @brief Tělo záložky Wrapper log: úroveň, cesta a rotace logu Python wrapperu mcp_server.py.
 *
 * Řádky pod úrovní logu jsou při úrovni OFF zakázané; Max size platí jen
 * pro rotaci podle velikosti, Time when jen podle času a Keep files pro
 * obě. Neplatné řádky zůstávají vidět zakázané.
 *
 * @param labels Přeložené popisky řádků (MCP_L_COUNT položek).
 * @pre Uvnitř ui_tabs_body_begin() / ui_tabs_body_end().
 */
static void mcp_tab_wrapper_log(const char *const *labels)
{
    /* úvodní věta přes šířku okna */
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + floorf(ImGui::GetContentRegionAvail().x));
    ImGui::TextUnformatted(_("Log of the Python wrapper mcp_server.py. Changes apply on its next startup."));
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ui_gap(UI_ROW_GAP);

    if (!ui_form_begin("wrapper_log", labels, MCP_L_COUNT)) return;
    const char *items[MCP_COMBO_MAX];

    ui_form_row(labels[MCP_L_LEVEL]);
    mcp_translate(items, s_wrapper_log_level_items, (int)MCP_WRAPPER_LOG_LEVEL__COUNT);
    int level_idx = (int)s_local.wrapper_log_level;
    if (level_idx < 0 || level_idx >= (int)MCP_WRAPPER_LOG_LEVEL__COUNT) level_idx = 0;
    if (ui_combo("##mcp_wrapper_log_level", &level_idx, items, (int)MCP_WRAPPER_LOG_LEVEL__COUNT)) {
        s_local.wrapper_log_level = (en_MCP_WRAPPER_LOG_LEVEL)level_idx;
    }

    /* zbývající řádky jsou zakázané, když se log nepíše */
    ui_form_disabled_begin(s_local.wrapper_log_level == MCP_WRAPPER_LOG_LEVEL_OFF);

    ui_form_row(labels[MCP_L_PATH]);
    if (ui_path_field("mcp_wrapper_log_path", s_wrapper_log_path_buf, (int)sizeof(s_wrapper_log_path_buf), NULL, NULL)) {
        g_free(s_local.wrapper_log_path);
        s_local.wrapper_log_path = (s_wrapper_log_path_buf[0] != '\0') ? g_strdup(s_wrapper_log_path_buf) : NULL;
    }
    ui_tooltip(_("Empty = default mcp-server/mcp_server.log. "
                 "Absolute path recommended."));

    ui_form_row(labels[MCP_L_ROTATION]);
    mcp_translate(items, s_wrapper_log_rotate_items, (int)MCP_WRAPPER_LOG_ROTATE_KIND__COUNT);
    int kind_idx = (int)s_local.wrapper_log_rotate_kind;
    if (kind_idx < 0 || kind_idx >= (int)MCP_WRAPPER_LOG_ROTATE_KIND__COUNT) kind_idx = 0;
    if (ui_combo("##mcp_wrapper_log_rotate_kind", &kind_idx, items, (int)MCP_WRAPPER_LOG_ROTATE_KIND__COUNT)) {
        s_local.wrapper_log_rotate_kind = (en_MCP_WRAPPER_LOG_ROTATE_KIND)kind_idx;
    }

    /* velikost jen pro rotaci podle velikosti */
    ui_form_disabled_begin(s_local.wrapper_log_rotate_kind != MCP_WRAPPER_LOG_ROTATE_SIZE);
    ui_form_row(labels[MCP_L_SIZE]);
    int size_mb = s_local.wrapper_log_rotate_size_mb;
    if (ui_stepper_int("mcp_wrapper_log_size_mb", &size_mb, 1, 10240, 1, "1 - 10240")) s_local.wrapper_log_rotate_size_mb = size_mb;
    ui_form_disabled_end();

    /* token času jen pro rotaci podle času */
    ui_form_disabled_begin(s_local.wrapper_log_rotate_kind != MCP_WRAPPER_LOG_ROTATE_TIME);
    ui_form_row(labels[MCP_L_WHEN]);
    if (ImGui::InputText("##mcp_wrapper_log_when", s_wrapper_log_when_buf, sizeof(s_wrapper_log_when_buf))) {
        g_free(s_local.wrapper_log_rotate_when);
        s_local.wrapper_log_rotate_when = (s_wrapper_log_when_buf[0] != '\0') ? g_strdup(s_wrapper_log_when_buf) : NULL;
    }
    ui_tooltip(_("Python TimedRotatingFileHandler 'when' token: "
                 "S (seconds), M (minutes), H (hours), D (days), "
                 "midnight, W0-W6 (weekday)."));
    ui_form_disabled_end();

    /* počet souborů pro rotaci podle velikosti i času */
    ui_form_disabled_begin(s_local.wrapper_log_rotate_kind == MCP_WRAPPER_LOG_ROTATE_NONE);
    ui_form_row(labels[MCP_L_KEEP]);
    int keep = s_local.wrapper_log_rotate_keep;
    if (ui_stepper_int("mcp_wrapper_log_keep", &keep, 0, 1000, 1, "0 - 1000")) s_local.wrapper_log_rotate_keep = keep;
    ui_form_disabled_end();

    ui_form_disabled_end();
    ui_form_end();
}

/**
 * @brief Vykreslí okno MCP Server Settings.
 *
 * Volá se každý snímek; kreslí jen při g_gui->showMcpSettingsWindow. Při
 * otevření zkopíruje g_mcp_config do editační kopie (řetězce duplikuje).
 * Obě záložky upravují tutéž kopii; přepnutí záložky nic neukládá. Save
 * (i Enter) zavolá apply_and_save() a okno zavře; Cancel, Esc a křížek
 * kopii zahodí.
 *
 * @pre UI vlákno, uvnitř snímku ImGui; g_gui je platné.
 */
extern "C" void imgui_mcp_settings_dialog(void)
{
    if (!g_gui->showMcpSettingsWindow)
    {
        /* Příště fresh open - znovu nakopírovat aktuální g_mcp_config. */
        s_initialized = false;
        return;
    }

    /* Fresh open -> kopie aktuální konfigurace do edit bufferu.
     * Heap stringy klonujeme přes g_strdup, aby s_local měl vlastní
     * kopie (apply_and_save je předá zpět g_mcp_config; Cancel je
     * uvolní). InputText buffer naplníme z aktuální hodnoty. */
    if (!s_initialized)
    {
        s_local = g_mcp_config;
        if (g_mcp_config.action_log_path) {
            s_local.action_log_path = g_strdup(g_mcp_config.action_log_path);
        }
        if (g_mcp_config.wrapper_log_path) {
            s_local.wrapper_log_path = g_strdup(g_mcp_config.wrapper_log_path);
            g_strlcpy(s_wrapper_log_path_buf,
                      g_mcp_config.wrapper_log_path,
                      sizeof(s_wrapper_log_path_buf));
        } else {
            s_wrapper_log_path_buf[0] = '\0';
        }
        if (g_mcp_config.wrapper_log_rotate_when) {
            s_local.wrapper_log_rotate_when =
                g_strdup(g_mcp_config.wrapper_log_rotate_when);
            g_strlcpy(s_wrapper_log_when_buf,
                      g_mcp_config.wrapper_log_rotate_when,
                      sizeof(s_wrapper_log_when_buf));
        } else {
            g_strlcpy(s_wrapper_log_when_buf, "midnight",
                      sizeof(s_wrapper_log_when_buf));
        }
        s_initialized = true;
    }

    /* přeložené popisky obou záložek: jeden sloupec popisků pro celé okno */
    const char *labels[MCP_L_COUNT];
    labels[MCP_L_PORT] = _("TCP port");
    labels[MCP_L_BIND] = _("Bind address");
    labels[MCP_L_PROFILE] = _("Security profile");
    labels[MCP_L_LEVEL] = _("Log level");
    labels[MCP_L_PATH] = _("Log path");
    labels[MCP_L_ROTATION] = _("Rotation");
    labels[MCP_L_SIZE] = _("Max size (MB)");
    labels[MCP_L_WHEN] = _("Time when");
    labels[MCP_L_KEEP] = _("Keep files");

    const char *items[MCP_COMBO_MAX];
    mcp_translate(items, s_bind_items, (int)MCP_BIND__COUNT);
    float control_px = ui_combo_fit_width(items, (int)MCP_BIND__COUNT);
    mcp_translate(items, s_profile_items, (int)MCP_PROFILE__COUNT);
    control_px = ImMax(control_px, ui_combo_fit_width(items, (int)MCP_PROFILE__COUNT));
    mcp_translate(items, s_wrapper_log_level_items, (int)MCP_WRAPPER_LOG_LEVEL__COUNT);
    control_px = ImMax(control_px, ui_combo_fit_width(items, (int)MCP_WRAPPER_LOG_LEVEL__COUNT));
    mcp_translate(items, s_wrapper_log_rotate_items, (int)MCP_WRAPPER_LOG_ROTATE_KIND__COUNT);
    control_px = ImMax(control_px, ui_combo_fit_width(items, (int)MCP_WRAPPER_LOG_ROTATE_KIND__COUNT));
    const float win_w = ui_form_fit_window_width(MCP_SETTINGS_WIN_W, labels, MCP_L_COUNT, control_px);

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoCollapse;
    const st_UI_WINDOW_SPEC win_spec = { _("MCP Server Settings"), "mcp_settings_window", win_w, MCP_SETTINGS_WIN_H,
                                         win_w, 0.0f, flags, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, &g_gui->showMcpSettingsWindow))
    {
        bool do_save = false;
        bool do_cancel = ui_window_escape_pressed();

        if (ui_tabs_begin("mcp_tabs")) {
            if (ui_tab(_L("Server"))) {
                ui_tabs_body_begin("server");
                mcp_tab_server(labels);
                ui_tabs_body_end();
            }
            if (ui_tab(_L("Wrapper log"))) {
                ui_tabs_body_begin("wrapper_log");
                mcp_tab_wrapper_log(labels);
                ui_tabs_body_end();
            }
            ui_tabs_end();
        }

        const char *buttons[] = { _L("Cancel"), _L("Save") };
        ui_dialog_footer_begin(NULL, buttons, 2);
        if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) do_cancel = true;
        if (ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY)) do_save = true;
        ui_dialog_footer_end();

        if (do_save)
        {
            apply_and_save();
            s_initialized = false;
            g_gui->showMcpSettingsWindow = false;
        }
        else if (do_cancel)
        {
            /* Uvolnit heap stringy lokální kopie - apply_and_save je
             * převede do g_mcp_config jen při Save. */
            mcp_discard_local();
            g_gui->showMcpSettingsWindow = false;
        }
    }
    ui_window_end();

    /* Zavření křížkem -> zahodit dočasný stav včetně heap kopií. */
    if (!g_gui->showMcpSettingsWindow)
    {
        if (s_initialized) mcp_discard_local();
        s_initialized = false;
    }
}

#else /* !MZ800EMU_CFG_MCP_TCP_ENABLED */

/** @brief MCP TCP backend je vypnutý (NO_MCP_TCP=1 nebo NO_MCP=1): okno neexistuje, funkce nic nedělá. */
extern "C" void imgui_mcp_settings_dialog(void)
{
}

#endif /* MZ800EMU_CFG_MCP_TCP_ENABLED */
