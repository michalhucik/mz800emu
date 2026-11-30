/**
 * @file   audio_capture_ui.cpp
 * @brief  Zachycení zvuku z GUI (viz audio_capture_ui.h).
 *
 * Okno Audio Capture Control (`###AudioCaptureRemote`, Alt+Shift+Q) je
 * obdoba dálkového ovládání nahrávání videa: stav, délka, složka, soubory
 * k zápisu, počty zapsaných řádků a vzorků, poslední výsledek a tlačítka
 * s viditelnými zkratkami. Viditelnost se ukládá do INI (sekce
 * `[AUDIOCAP_UI]`, klíč `window`, vzor videorec_remote_window.cpp včetně
 * cache pro headless).
 *
 * @par Licence: GPLv3
 */

#include "ui-imgui/uikit/ui_scale.h"
#include <glib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <string>
#include <SDL3/SDL.h>

#include "libs/imgui/imgui.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "mzarch/mzarch_config.h"
#include "gdg/video.h"
#include "hw-generic/gdg/gdgclk.h"
#include "ui-imgui/audiocap/audio_capture_ui.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "emulator/audio_capture.h"
#include "emulator/screenshot/screenshot_series.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"

#include "i18n.h"

/* Implementace v snapshot/snapshot_notification.cpp. */
extern "C" void snapshot_notification_show_ex(const char *message, bool is_error, const char *error_title);

/** @brief Zobrazovaný popisek zkratky startu / stopu. */
#define AUDIO_CAPTURE_SHORTCUT_LABEL "Alt+Q"
/** @brief Zobrazovaný popisek zkratky okna Audio Capture Control. */
#define AUDIO_CAPTURE_WINDOW_SHORTCUT_LABEL "Alt+Shift+Q"

/** @brief Výchozí šířka okna nastavení v logických px (delší překlad ji zvětší). */
#define AUDIO_CAPTURE_SETUP_WIN_W 460.0f
/** @brief Odhad výšky okna nastavení v logických px (okno má velikost podle obsahu). */
#define AUDIO_CAPTURE_SETUP_WIN_H 360.0f
/** @brief Počet souborů, které zachycení umí zapsat (řádků oddílu "Files to write"). */
#define AUDIO_CAPTURE_SETUP_FILES 4
/** @brief Mezera mezi sloupcem jmen souborů a sloupcem popisů v logických px. */
#define AUDIO_CAPTURE_SETUP_COL_GAP 16.0f

/** @brief GUI spustilo zachycení a ještě neohlásilo jeho konec. */
static bool s_pending_report = false;
/** @brief Dialog nastavení je otevřený. */
static bool s_setup_open = false;


/** @brief Délka zachycení ve skutečných sekundách (snímky podle krystalu, PAL 50,036 za sekundu). */
static double ac_ui_seconds(uint64_t frames)
{
    return (double) frames / GDGCLK_REAL_FPS;
}


/** @brief Otevře výstupní složku zachycení v systémovém prohlížeči souborů. */
static void ac_ui_open_output_folder(void)
{
    char dir[AUDIO_CAPTURE_PATH_MAX];
    audio_capture_resolve_output_dir(dir, sizeof(dir));
    char *abs = g_canonicalize_filename(dir, NULL);
    char *uri = g_filename_to_uri(abs, NULL, NULL);
    if (!uri || !SDL_OpenURL(uri)) {
        char *msg = g_strdup_printf(_("Cannot open folder: %s"), abs);
        snapshot_notification_show_ex(msg, true, _("Audio Capture Error"));
        g_free(msg);
    }
    g_free(uri);
    g_free(abs);
}


void audio_capture_ui_toggle(void)
{
    if (audio_capture_stop()) return; /* běželo - konec ohlásí imgui_audio_capture_poll() */

    st_AUDIO_CAPTURE_PARAMS p;
    audio_capture_params_from_settings(&p);
    char err[AUDIO_CAPTURE_TEXT_MAX] = "";
    if (audio_capture_start(&p, err, sizeof(err))) {
        s_pending_report = true;
    } else {
        char *msg = g_strdup_printf(_("Cannot start the audio capture: %s"), err);
        snapshot_notification_show_ex(msg, true, _("Audio Capture Error"));
        g_free(msg);
    }
}


void imgui_audio_capture_menu(void)
{
    if (!ImGui::BeginMenu(_L("Audio Capture"))) return;
    st_AUDIO_CAPTURE_STATUS st;
    audio_capture_get_status(&st);
    if (ImGui::MenuItem(_L("Record Audio Capture"), AUDIO_CAPTURE_SHORTCUT_LABEL, st.active || st.pending)) {
        audio_capture_ui_toggle();
    }
    if (ImGui::IsItemHovered()) {
        ui_tooltip_show(_("Records what the sound hardware does into a new folder until you stop it:\n"
                                  "changes of the channel levels, PSG writes, the exact sound (reference.wav)\n"
                                  "and the sound you hear (sdl.wav). For finding sound bugs."));
    }
    ImGui::Separator();
    if (ImGui::MenuItem(_L("Audio Capture Control..."), AUDIO_CAPTURE_WINDOW_SHORTCUT_LABEL,
                        g_gui->showAudioCaptureWindow)) {
        g_gui->showAudioCaptureWindow = !g_gui->showAudioCaptureWindow;
    }
    if (ImGui::MenuItem(_L("Settings..."))) {
        s_setup_open = true;
    }
    if (ImGui::MenuItem(_L("Open Output Folder"))) {
        ac_ui_open_output_folder();
    }
    ImGui::EndMenu();
}


void imgui_audio_capture_shortcuts(void)
{
    ImGuiIO &io = ImGui::GetIO();
    if (!io.KeyAlt || io.KeyCtrl || !ImGui::IsKeyPressed(ImGuiKey_Q, false)) return;
    if (io.KeyShift) {
        g_gui->showAudioCaptureWindow = !g_gui->showAudioCaptureWindow;
    } else {
        audio_capture_ui_toggle();
    }
}


void imgui_audio_capture_poll(void)
{
    if (!s_pending_report) return;
    st_AUDIO_CAPTURE_STATUS st;
    audio_capture_get_status(&st);
    if (st.active || st.pending) return;
    s_pending_report = false;
    if (st.last_error[0]) {
        char *msg = g_strdup_printf(_("Audio capture stopped after %.1f s: %s"), ac_ui_seconds(st.frames), st.last_error);
        snapshot_notification_show_ex(msg, true, _("Audio Capture Error"));
        g_free(msg);
    } else if (strcmp(st.stop_reason, "Stopped") != 0 && strcmp(st.stop_reason, "Emulator exit") != 0) {
        /* Konec bez stisku stop: reset nebo snapshot (skok času), pojistka. */
        char *msg = g_strdup_printf(_("Audio capture ended (%s): %.1f s saved to %s"),
                                    st.stop_reason, ac_ui_seconds(st.frames), st.dir);
        snapshot_notification_show_ex(msg, false, NULL);
        g_free(msg);
    } else {
        char *msg = g_strdup_printf(_("Audio capture saved: %.1f s to %s"), ac_ui_seconds(st.frames), st.dir);
        snapshot_notification_show_ex(msg, false, NULL);
        g_free(msg);
    }
}


void imgui_audio_capture_overlay(void)
{
    st_AUDIO_CAPTURE_STATUS st;
    audio_capture_get_status(&st);
    if (!st.active && !st.pending) return;

    char text[128];
    if (st.active) {
        g_snprintf(text, sizeof(text), _("AUDIO %.1f s"), ac_ui_seconds(st.frames));
    } else {
        g_snprintf(text, sizeof(text), "%s", _("AUDIO starting"));
    }

    ImVec2 img_min = ImGui::GetItemRectMin();
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    const float pad = ui_px(3.0f);
    const float margin = ui_px(6.0f);
    ImVec2 ts = ImGui::CalcTextSize(text);
    float r = ts.y * 0.4f;
    float w = pad + 2.0f * r + pad + ts.x + pad;
    float h = ts.y + 2.0f * pad;
    /* Pod indikátorem série snímků, pokud běží (stejná výška boxu). */
    st_SCREENSHOT_SERIES_STATUS ss;
    screenshot_series_get_status(&ss);
    float y0 = img_min.y + margin + (ss.active ? h + margin * 0.5f : 0.0f);
    ImVec2 box_min(img_min.x + margin, y0);
    ImVec2 box_max(img_min.x + margin + w, y0 + h);
    dl->AddRectFilled(box_min, box_max, IM_COL32(0, 0, 0, 160), ui_px(2.0f));
    /* Symbol: tři svislé pruhy (úrovně zvuku). */
    ImVec2 c(box_min.x + pad + r, box_min.y + h * 0.5f);
    ImU32 col = st.active ? IM_COL32(120, 230, 120, 255) : IM_COL32(200, 200, 200, 255);
    float bw = r * 0.5f;
    dl->AddRectFilled(ImVec2(c.x - r, c.y - r * 0.3f), ImVec2(c.x - r + bw, c.y + r), col);
    dl->AddRectFilled(ImVec2(c.x - bw * 0.5f, c.y - r), ImVec2(c.x + bw * 0.5f, c.y + r), col);
    dl->AddRectFilled(ImVec2(c.x + r - bw, c.y - r * 0.6f), ImVec2(c.x + r, c.y + r), col);
    dl->AddText(ImVec2(c.x + r + pad, box_min.y + pad), IM_COL32(255, 255, 255, 255), text);
}


void imgui_audio_capture_setup_dialog(void)
{
    static bool s_initialized = false;
    static bool s_dir_chooser_open = false;
    static st_AUDIO_CAPTURE_SETTINGS s_settings;
    if (!s_setup_open) {
        s_initialized = false;
        return;
    }
    if (!s_initialized) {
        s_settings = g_audio_capture_settings;
        s_initialized = true;
    }

    /* řádky oddílu "Files to write": jméno souboru (nepřekládá se), popis, volba v pracovní kopii */
    const struct {
        const char *name;  /* jméno souboru; slouží i jako ID zaškrtávátka */
        const char *desc;  /* přeložený popis */
        bool *value;       /* volba v s_settings */
    } files[AUDIO_CAPTURE_SETUP_FILES] = {
        { "events.csv", _("Changes of the channel levels"), &s_settings.events },
        { "psg_writes.csv", _("PSG writes, decoded"), &s_settings.psg_writes },
        { "reference.wav", _("Exact sound in emulated time"), &s_settings.reference_wav },
        { "sdl.wav", _("Sound of the audio output (what you hear)"), &s_settings.sdl_wav },
    };
    const char *labels[] = { _("Output folder") };
    const char *dir_placeholder = _("Default (audio_captures folder)");

    /* sloupec jmen má šířku nejdelšího jména (neproporcionálně), sloupec popisů nejdelšího popisu */
    float name_w = 0.0f, desc_w = 0.0f;
    {
        UiMonoFontScope mono;
        for (int i = 0; i < AUDIO_CAPTURE_SETUP_FILES; i++) {
            const float w = ImGui::CalcTextSize(files[i].name).x;
            if (w > name_w) name_w = w;
        }
    }
    for (int i = 0; i < AUDIO_CAPTURE_SETUP_FILES; i++) {
        const float w = ImGui::CalcTextSize(files[i].desc).x;
        if (w > desc_w) desc_w = w;
    }
    name_w = ceilf(name_w);
    desc_w = ceilf(desc_w);
    const float box_w = ui_px(UI_CHECKBOX_SIZE);
    const float gap = ui_px(UI_ROW_GAP);
    const float col_gap = ui_px(AUDIO_CAPTURE_SETUP_COL_GAP);
    const float files_px = box_w + gap + name_w + col_gap + desc_w;

    /* šířka okna: řádek formuláře se složkou, nebo řádky souborů přes celou šířku */
    float win_w = ui_form_fit_window_width(AUDIO_CAPTURE_SETUP_WIN_W, labels, 1, ui_path_field_fit_width(dir_placeholder));
    {
        const float scale = ui_px(1000.0f) / 1000.0f;
        const float files_w = ceilf((files_px + 2.0f * ui_px(UI_WINDOW_PAD)) / scale) + 1.0f;
        if (files_w > win_w) win_w = (files_w < UI_FORM_WINDOW_MAX_W) ? files_w : UI_FORM_WINDOW_MAX_W;
    }

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse;
    const st_UI_WINDOW_SPEC win_spec = { _("Audio Capture Settings"), "AudioCaptureSetup", win_w, AUDIO_CAPTURE_SETUP_WIN_H,
                                         win_w, 0.0f, flags, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };

    if (ui_window_begin(&win_spec, &s_setup_open)) {
        bool do_ok = false;
        bool do_cancel = ui_window_escape_pressed();

        if (ui_form_begin("audio_capture_setup", labels, 1)) {
            ui_form_section(_("Files to write"));
            for (int i = 0; i < AUDIO_CAPTURE_SETUP_FILES; i++) {
                /* řádky seznamu na sebe navazují bez mezery */
                if (i > 0) ui_gap(0.0f);
                ui_form_row_wide();
                const float x0 = ImGui::GetCursorScreenPos().x;
                const float wrap_x = x0 + ImGui::GetContentRegionAvail().x;
                bool toggle = false;
                ImGui::PushID(files[i].name);
                ui_checkbox("##file", files[i].value);
                ImGui::SameLine(0.0f, 0.0f);
                ImGui::SetCursorScreenPos(ImVec2(x0 + box_w + gap, ImGui::GetCursorScreenPos().y));
                {
                    UiMonoFontScope mono;
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(files[i].name);
                }
                toggle = toggle || ImGui::IsItemClicked();
                ImGui::SameLine(0.0f, 0.0f);
                ImGui::SetCursorScreenPos(ImVec2(x0 + box_w + gap + name_w + col_gap, ImGui::GetCursorScreenPos().y));
                ImGui::AlignTextToFramePadding();
                ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
                ImGui::PushTextWrapPos(wrap_x - ImGui::GetWindowPos().x + ImGui::GetScrollX());
                ImGui::TextUnformatted(files[i].desc);
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
                toggle = toggle || ImGui::IsItemClicked();
                ImGui::PopID();
                /* klik na jméno nebo popis přepne volbu stejně jako klik na zaškrtávátko */
                if (toggle) *files[i].value = !*files[i].value;
            }

            /* Výstupní složka */
            ui_form_section(_("Output"));
            ui_form_row(labels[0]);
            bool browse = false;
            ui_path_field("audio_capture_dir", s_settings.output_dir, (int)sizeof(s_settings.output_dir), dir_placeholder, &browse);
            if (browse) {
                IGFD::FileDialogConfig config;
                config.path = s_settings.output_dir[0] ? s_settings.output_dir : ".";
                config.countSelectionMax = 1;
                config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles |
                               ImGuiFileDialogFlags_ShowDevicesButton;
                imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_AUDIO_CAPTURE, config);
                ImGuiFileDialog::Instance()->OpenDialog("AudioCaptureDirChooser", _("Select Directory"), nullptr, config);
                s_dir_chooser_open = true;
            }
            ui_form_hint(_("Each capture creates a new folder in the output folder."));
            ui_form_end();
        }

        /* nápověda ke zkratce */
        ui_divider();
        ui_hint_keycap(AUDIO_CAPTURE_SHORTCUT_LABEL, _("Record Audio Capture starts and stops the capture."));

        /* bez jediného souboru nejde nastavení potvrdit */
        bool any = s_settings.events || s_settings.psg_writes || s_settings.reference_wav || s_settings.sdl_wav;
        const char *buttons[] = { _L("Cancel"), _L("OK") };
        ui_dialog_footer_begin(NULL, buttons, 2);
        if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) do_cancel = true;
        ImGui::BeginDisabled(!any);
        if (ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY)) do_ok = true;
        ImGui::EndDisabled();
        ui_dialog_footer_end();

        if (do_ok) {
            g_audio_capture_settings = s_settings;
            s_setup_open = false;
        } else if (do_cancel) {
            s_setup_open = false;
        }
    }
    ui_window_end();
    if (!s_setup_open) s_initialized = false;

    /* Výběr adresáře (modální, nad dialogem) */
    if (s_dir_chooser_open) {
        ImGui::SetNextWindowSize(ui_px2(457, 286), ImGuiCond_FirstUseEver);
        if (ImGuiFileDialog::Instance()->Display("AudioCaptureDirChooser")) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string dir = ImGuiFileDialog::Instance()->GetCurrentPath();
                g_strlcpy(s_settings.output_dir, dir.c_str(), sizeof(s_settings.output_dir));
            }
            ImGuiFileDialog::Instance()->Close();
            s_dir_chooser_open = false;
        }
    }
}


/*******************************************************************************
 *
 *                  Okno Audio Capture Control
 *
 ******************************************************************************/

/** @brief Viditelnost okna načtená z INI (cache do vzniku g_gui, a v headless trvale). */
static bool s_cfg_window_open = false;
/** @brief Cache byla aplikovaná do g_gui - od té doby je zdrojem pravdy g_gui. */
static bool s_cfg_window_applied = false;
/** @brief Modul `[AUDIOCAP_UI]` je zaregistrovaný. */
static bool s_cfg_window_registered = false;

/**
 * @brief INI -> cache viditelnosti okna (případně rovnou do g_gui po aplikaci).
 * @param e    Prvek `window` (st_CFGELEMENT*).
 * @param data Nepoužito.
 */
static void ac_cfg_propagate_window(void *e, void *data)
{
    (void)data;
    s_cfg_window_open = cfgelement_get_bool_value((st_CFGELEMENT *)e) ? true : false;
    if (s_cfg_window_applied && g_gui) g_gui->showAudioCaptureWindow = s_cfg_window_open;
}

/**
 * @brief Viditelnost okna -> INI: z g_gui po aplikaci cache, jinak hodnota cache.
 * @param e    Prvek `window` (st_CFGELEMENT*).
 * @param data Nepoužito.
 */
static void ac_cfg_save_window(void *e, void *data)
{
    (void)data;
    bool open = (s_cfg_window_applied && g_gui) ? g_gui->showAudioCaptureWindow : s_cfg_window_open;
    cfgelement_set_bool_value((st_CFGELEMENT *)e, open ? 1 : 0);
}

void imgui_audio_capture_window_cfg_init(void)
{
    if (s_cfg_window_registered) return;
    s_cfg_window_registered = true;
    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, (char *)"AUDIOCAP_UI");
    if (!cmod) return; /* duplicitní modul - okno pojede bez persistence */
    cfgmodule_set_registration_owner(cmod, CFGOWNER_UI); /* sekce UI: háčky volá jen vlákno UI */
    CFGELM *elm = cfgmodule_register_new_element(cmod, (char *)"window", CFGENTYPE_BOOL, 0);
    cfgelement_set_propagate_cb(elm, ac_cfg_propagate_window, NULL);
    cfgelement_set_save_cb(elm, ac_cfg_save_window, NULL);
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
}

void imgui_audio_capture_window_apply_persisted(void)
{
    if (!g_gui) return;
    g_gui->showAudioCaptureWindow = s_cfg_window_open;
    s_cfg_window_applied = true;
}

void imgui_audio_capture_window(void)
{
    if (!g_gui->showAudioCaptureWindow) return;

    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + ui_px(57.0f), vp->WorkPos.y + ui_px(57.0f)), ImGuiCond_FirstUseEver);
    const st_UI_WINDOW_SPEC win_spec = { _("Audio Capture Control"), "AudioCaptureRemote", UI_CONTROLLER_W, 0.0f,
                                         UI_CONTROLLER_W, 0.0f, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse,
                                         UI_WINDOW_PLACE_NONE, UI_WINDOW_KIND_FORM };
    if (!ui_window_begin(&win_spec, &g_gui->showAudioCaptureWindow)) {
        ui_window_end();
        return;
    }

    st_AUDIO_CAPTURE_STATUS st;
    audio_capture_get_status(&st);
    bool running = st.active || st.pending;
    char buf[AUDIO_CAPTURE_PATH_MAX + 64];

    /* Stavový pruh: stav a při běhu délka zachycení */
    {
        char state[64];
        en_UI_STATUS status = UI_STATUS_IDLE;
        const char *text = _("Off");
        if (st.active) {
            status = UI_STATUS_OK;
            text = _("Capturing");
        } else if (st.pending) {
            status = UI_STATUS_WARN;
            text = _("Starting");
        }
        ui_text_upper(state, sizeof(state), text);
        g_snprintf(buf, sizeof(buf), "%.1f s", ac_ui_seconds(st.frames));
        ui_status_strip(status, state, running ? buf : NULL);
    }

    /* Údaje */
    ui_gap(UI_STATUS_STRIP_GAP);
    if (running || st.dir[0]) {
        if (!running) {
            g_snprintf(buf, sizeof(buf), "%.1f s", ac_ui_seconds(st.frames));
            ui_info_row_wrapped(_("Last length"), buf, true, UI_STATUS_IDLE);
        }
        if (st.dir[0]) {
            ui_info_row_path(_("Folder"), st.dir);
        } else {
            ui_info_row_wrapped(_("Folder"), "-", false, UI_STATUS_IDLE);
        }
        g_snprintf(buf, sizeof(buf), _("%llu level changes, %llu PSG writes"), (unsigned long long)st.events,
                   (unsigned long long)st.psg_writes);
        ui_info_row_wrapped(_("Recorded"), buf, false, UI_STATUS_IDLE);
    }
    if (!running && st.last_error[0]) {
        ui_info_row_wrapped(_("Last result"), st.last_error, false, UI_STATUS_ERROR);
    } else if (!running && st.stop_reason[0]) {
        ui_info_row_wrapped(_("Last result"), st.stop_reason, false, UI_STATUS_IDLE);
    }

    GString *files = g_string_new(NULL);
    if (g_audio_capture_settings.events) g_string_append(files, "events.csv ");
    if (g_audio_capture_settings.psg_writes) g_string_append(files, "psg_writes.csv ");
    if (g_audio_capture_settings.reference_wav) g_string_append(files, "reference.wav ");
    if (g_audio_capture_settings.sdl_wav) g_string_append(files, "sdl.wav");
    ui_info_row_wrapped(_("Files"), files->len ? files->str : "-", true, UI_STATUS_IDLE);
    g_string_free(files, TRUE);

    char dir[AUDIO_CAPTURE_PATH_MAX];
    audio_capture_resolve_output_dir(dir, sizeof(dir));
    ui_info_row_path(_("Output folder"), dir);

    ui_gap(UI_GROUP_GAP);
    if (ui_form_begin("ac_rc", NULL, 0)) {
        ui_form_section(_("Controls"));
        const char *const widest[] = { _("Start Audio Capture"), _("Stop Audio Capture") };
        const char *const keys[] = { AUDIO_CAPTURE_SHORTCUT_LABEL };
        ui_form_row_wide();
        const float btn_w = ui_action_row_width(widest, (int)G_N_ELEMENTS(widest), keys, (int)G_N_ELEMENTS(keys));
        char label[128];
        g_snprintf(label, sizeof(label), "%s###ac_rc_toggle", running ? _("Stop Audio Capture") : _("Start Audio Capture"));
        if (ui_action_button(label, UI_BUTTON_PRIMARY, btn_w, AUDIO_CAPTURE_SHORTCUT_LABEL)) audio_capture_ui_toggle();
        ui_form_hint(_("Each capture creates a new folder in the output folder."));
        ui_form_end();
    }

    /* Patička: zkratka okna vlevo, složka a nastavení vpravo */
    const char *buttons[] = { _L("Open Output Folder"), _L("Settings...") };
    ui_dialog_footer_begin_keycap(AUDIO_CAPTURE_WINDOW_SHORTCUT_LABEL, _("show or hide"), buttons, 2);
    if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) ac_ui_open_output_folder();
    if (ui_dialog_footer_button(buttons[1], UI_BUTTON_DEFAULT)) s_setup_open = true;
    ui_dialog_footer_end();

    ui_window_end();
}
