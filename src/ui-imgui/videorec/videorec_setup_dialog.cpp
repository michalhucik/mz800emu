/**
 * @file   videorec_setup_dialog.cpp
 * @brief  Dialog nastavení video záznamu (okno `###VideorecSetup`).
 *
 * Formulář ze sdílených prvků (ui_form.h, ui_widgets.h) ve třech záložkách:
 * General (výstupní adresář, zvuk, retake, značky), Transitions (výchozí
 * přechod) a Time base (předvolby, časová základna a režim podle reality).
 * Všechny záložky upravují jednu lokální kopii nastavení; přepnutí záložky
 * nic neukládá.
 *
 * Při otevření se zkopíruje g_videorec_settings do lokální kopie, OK (i Enter)
 * ji aplikuje (videorec_ui_settings_apply()), Cancel, Esc nebo zavření křížkem
 * ji zahodí. Do INI se nastavení dostane save callbacky modulu `[VIDEOREC]`
 * (videorec_config.c) při ukládání konfigurace. Změny platí od dalšího startu
 * nahrávání (běžící nahrávka si parametry zkopírovala při startu) - kromě
 * časové základny, která se po OK přepne hned (jen když na ni uživatel
 * v dialogu sáhl přepínačem nebo předvolbou; do té doby kopie sleduje
 * přepnutí za běhu přes Alt+U a OK ho nepřepíše).
 *
 * Záložka Time base nese všechny klíče režimu podle reality z INI sekce
 * `[VIDEOREC]` (realtime_pause, realtime_pause_cap_s, realtime_speed,
 * realtime_turbo_audio, record_debugger_steps); state_marks a auto_markers
 * jsou v záložce General.
 *
 * @par Licence: GPLv3
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include <glib.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/videorec/videorec_menu.h"

// Lokalizace
#include "i18n.h"

/** @brief Výchozí šířka okna v logických px (delší překlad ji zvětší). */
#define VIDEOREC_SETUP_WIN_W 560.0f
/** @brief Odhad výšky okna v logických px pro první umístění (okno má velikost podle obsahu). */
#define VIDEOREC_SETUP_WIN_H 400.0f
/** @brief Největší hodnota posuvníku délky přechodu [ms]. */
#define VIDEOREC_SETUP_TRANSITION_MAX_MS 5000

/** Lokální kopie nastavení pro editaci (aplikuje se po OK). */
static st_VIDEOREC_SETTINGS s_settings;
/** Lokální kopie je platná (dialog je otevřený a zkopíroval nastavení). */
static bool s_initialized = false;
/** Je otevřený výběr adresáře (IGFD). */
static bool s_dir_chooser_open = false;

/** Volby vzorkovací frekvence [Hz]. */
static const unsigned s_audio_rates[] = { 44100, 48000 };

/** Volitelné výchozí přechody (bez VIDEOREC_TRANS_NONE - ten patří jen prvnímu segmentu). */
static const en_VIDEOREC_TRANSITION s_transitions[] = {
    VIDEOREC_TRANS_CUT,
    VIDEOREC_TRANS_FADE,
    VIDEOREC_TRANS_CROSSFADE,
    VIDEOREC_TRANS_CARD,
};

/** Popisky přechodů (stejné pořadí jako s_transitions), anglické msgid. */
static const char *const s_transition_labels[] = {
    N_("Cut"),
    N_("Fade through black"),
    N_("Crossfade"),
    N_("Title card"),
};

/**
 * Uživatel v dialogu sáhl na časovou základnu (přepínač nebo předvolba).
 * Do té doby kopie sleduje aktuální hodnotu (videorec_ui_setup_sync_timebase()),
 * OK ji pak nemění (videorec_ui_settings_apply()).
 */
static bool s_timebase_touched = false;

/** Popisky `realtime_pause` (index = en_VIDEOREC_RT_PAUSE), anglické msgid. */
static const char *const s_rt_pause_labels[] = {
    N_("Skip (do not record the pause)"),
    N_("Frozen picture and silence"),
    N_("Frozen picture, at most the limit below"),
};

/** Popisky `realtime_speed` (index = en_VIDEOREC_RT_SPEED), anglické msgid. */
static const char *const s_rt_speed_labels[] = {
    N_("Record as seen (faster or slower)"),
    N_("Switch to emulated time"),
};

/** Popisky `realtime_turbo_audio` (index = en_VIDEOREC_TURBO_AUDIO), anglické msgid. */
static const char *const s_turbo_audio_labels[] = {
    N_("As heard"),
    N_("Silence"),
    N_("Attenuated (-12 dB)"),
};
static_assert(G_N_ELEMENTS(s_rt_pause_labels) == VIDEOREC_RT_PAUSE_FREEZE_CAPPED + 1, "realtime_pause labels out of sync");
static_assert(G_N_ELEMENTS(s_rt_speed_labels) == VIDEOREC_RT_SPEED_EMULATED_WHEN_FAST + 1, "realtime_speed labels out of sync");
static_assert(G_N_ELEMENTS(s_turbo_audio_labels) == VIDEOREC_TURBO_AUDIO_ATTENUATE + 1, "turbo audio labels out of sync");

/** @brief Indexy popisků řádků formuláře (pořadí pole labels v imgui_videorec_setup_dialog()). */
enum en_VR_LABEL {
    VR_L_DIR,       /**< Output folder */
    VR_L_RATE,      /**< Audio sample rate */
    VR_L_RETAKE,    /**< Retake mode */
    VR_L_TRANS,     /**< Default transition */
    VR_L_TRANS_MS,  /**< Transition length (ms) */
    VR_L_PRESET,    /**< Preset */
    VR_L_TIMEBASE,  /**< Time base */
    VR_L_PAUSE,     /**< Emulation paused */
    VR_L_CAP,       /**< Frozen pause limit (s) */
    VR_L_SPEED,     /**< Other speed */
    VR_L_TURBO,     /**< Sound when faster */
    VR_L_COUNT      /**< Počet popisků. */
};

/** @brief Největší počet položek jedné rolety dialogu (velikost pomocných polí přeložených textů). */
#define VR_COMBO_MAX 4

/**
 * @brief Přeloží pole anglických msgid do pole ukazatelů na přeložené texty.
 * @param[out] out   Přeložené texty (platné po dobu běhu, řetězce vlastní gettext).
 * @param      msgid Anglická msgid.
 * @param      count Počet položek, nejvýš VR_COMBO_MAX.
 */
static void vr_translate(const char *out[VR_COMBO_MAX], const char *const *msgid, int count)
{
    for (int i = 0; i < count && i < VR_COMBO_MAX; i++) out[i] = _(msgid[i]);
}

/**
 * @brief Roleta nad výčtem s popisky (index = hodnota výčtu).
 * @param id     Stabilní ImGui ID (např. "##videorec_rt_pause").
 * @param items  Přeložené popisky.
 * @param count  Počet položek.
 * @param value  Hodnota (vstup/výstup); mimo rozsah se zobrazí jako 0.
 * @return true při změně hodnoty.
 */
static bool vr_enum_combo(const char *id, const char *const *items, int count, int *value)
{
    int cur = (*value >= 0 && *value < count) ? *value : 0;
    if (!ui_combo(id, &cur, items, count)) return false;
    *value = cur;
    return true;
}

/**
 * @brief Začne řádek formuláře, jehož popisek má tooltip (plné znění zkráceného popisku).
 * @param label Přeložený popisek řádku.
 * @param tip   Přeložený text tooltipu.
 * @pre Uvnitř otevřeného formuláře.
 * @post Další prvek dostane šířku sloupce prvků jako po ui_form_row().
 */
static void vr_row_with_tip(const char *label, const char *tip)
{
    ui_form_row(label);
    ui_tooltip(tip);
    /* tooltip je okno s vlastními položkami: šířku příští položky nastavit znovu */
    ImGui::SetNextItemWidth(ui_form_control_width());
}

/**
 * @brief Index přechodu v s_transitions.
 * @param t Přechod.
 * @return Index, nebo index FADE pro přechod mimo seznam.
 */
static int vr_transition_index(en_VIDEOREC_TRANSITION t)
{
    for (int i = 0; i < (int)G_N_ELEMENTS(s_transitions); i++) {
        if (s_transitions[i] == t) return i;
    }
    return 1; /* FADE */
}

/**
 * @brief Šířka klávesového štítku (ui_keycap()) s daným textem.
 * @param keys Text zkratky; NULL nebo prázdný = 0.
 * @return Šířka v pixelech.
 */
static float vr_keycap_width(const char *keys)
{
    if (!keys || !*keys) return 0.0f;
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    const float h = floorf(ImGui::GetFontSize() + 2.0f * ui_px(UI_KEYCAP_PAD_Y));
    float w = ceilf(ImGui::CalcTextSize(keys, NULL, false).x) + 2.0f * ui_px(UI_KEYCAP_PAD_X);
    ImGui::PopFont();
    return (w < h) ? h : w;
}

/**
 * @brief Otevře modální výběr výstupního adresáře.
 * @post s_dir_chooser_open je true; výsledek zpracuje imgui_videorec_setup_dialog().
 */
static void vr_open_dir_chooser(void)
{
    IGFD::FileDialogConfig config;
    config.path = s_settings.output_dir[0] ? s_settings.output_dir : ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles |
                   ImGuiFileDialogFlags_ShowDevicesButton;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_VIDEO, config);
    ImGuiFileDialog::Instance()->OpenDialog("VideorecDirChooser", _("Select Directory"), nullptr, config);
    s_dir_chooser_open = true;
}

/**
 * @brief Tělo záložky General: výstupní adresář, zvuk, retake a značky.
 * @param labels Přeložené popisky řádků (VR_L_COUNT položek).
 * @pre Uvnitř ui_tabs_body_begin() / ui_tabs_body_end().
 */
static void vr_tab_general(const char *const *labels)
{
    if (!ui_form_begin("general", labels, VR_L_COUNT)) return;

    ui_form_row(labels[VR_L_DIR]);
    bool browse = false;
    ui_path_field("videorec_dir", s_settings.output_dir, (int)sizeof(s_settings.output_dir), _("Default (videos folder)"), &browse);
    if (browse) vr_open_dir_chooser();

    /* Zvuk */
    ui_form_row(labels[VR_L_RATE]);
    char rate_text[G_N_ELEMENTS(s_audio_rates)][32];
    const char *rate_items[G_N_ELEMENTS(s_audio_rates)];
    for (size_t i = 0; i < G_N_ELEMENTS(s_audio_rates); i++) {
        g_snprintf(rate_text[i], sizeof(rate_text[i]), "%u Hz", s_audio_rates[i]);
        rate_items[i] = rate_text[i];
    }
    int rate = (s_settings.audio_rate == 44100) ? 0 : 1;
    if (ui_combo("##videorec_rate", &rate, rate_items, (int)G_N_ELEMENTS(s_audio_rates))) s_settings.audio_rate = s_audio_rates[rate];

    /* Snapshoty během nahrávání */
    ui_form_section(_("Snapshot loaded while recording"));
    ui_form_row(labels[VR_L_RETAKE]);
    const char *retake_items[VIDEOREC_UI_RETAKE_MODES];
    for (int i = 0; i < VIDEOREC_UI_RETAKE_MODES; i++) retake_items[i] = _(videorec_ui_retake_mode_msgid(i));
    int rm = (int)s_settings.retake_mode;
    if (rm < 0 || rm >= VIDEOREC_UI_RETAKE_MODES) rm = VIDEOREC_RETAKE_DISCARD;
    if (ui_combo("##videorec_retake", &rm, retake_items, VIDEOREC_UI_RETAKE_MODES)) s_settings.retake_mode = (en_VIDEOREC_RETAKE)rm;

    /* Značky a markery (obě základny) */
    ui_form_section(_("Markers"));
    ui_form_row_nolabel();
    bool marks = (s_settings.state_marks == VIDEOREC_STATE_MARKS_SIDECAR);
    if (ui_checkbox(_L("Save state marks for export"), &marks)) {
        s_settings.state_marks = marks ? VIDEOREC_STATE_MARKS_SIDECAR : VIDEOREC_STATE_MARKS_NONE;
    }
    ui_tooltip(_("Writes pause, speed and time base changes into the cuts file; "
                 "the export can show them as icons in the video."));
    ui_form_row_nolabel();
    ui_checkbox(_L("Automatic markers"), &s_settings.auto_markers);
    /* Odpovídá lepidlu: "Reset" v obou základnách, Speed / Snapshot loaded / Pause (jen pauza
     * uživatele) jen v efektivní realtime (vr_observe_speed_reset(), vr_observe_pause(), vr_rt_snapshot()). */
    ui_tooltip(_("Adds a marker (chapter) on reset; in real time also on a speed change, "
                 "a snapshot load and a pause made by the user."));

    ui_form_end();
}

/**
 * @brief Tělo záložky Transitions: výchozí přechod a jeho délka (zapisují se do sidecaru, aplikuje je export).
 * @param labels Přeložené popisky řádků (VR_L_COUNT položek).
 * @pre Uvnitř ui_tabs_body_begin() / ui_tabs_body_end().
 */
static void vr_tab_transitions(const char *const *labels)
{
    if (!ui_form_begin("transitions", labels, VR_L_COUNT)) return;

    ui_form_row(labels[VR_L_TRANS]);
    const char *items[VR_COMBO_MAX];
    vr_translate(items, s_transition_labels, (int)G_N_ELEMENTS(s_transitions));
    int ti = vr_transition_index(s_settings.default_transition);
    if (ui_combo("##videorec_transition", &ti, items, (int)G_N_ELEMENTS(s_transitions))) s_settings.default_transition = s_transitions[ti];

    ui_form_row(labels[VR_L_TRANS_MS]);
    int ms = (int)s_settings.transition_ms;
    if (ui_slider_int("##videorec_transition_ms", &ms, 0, VIDEOREC_SETUP_TRANSITION_MAX_MS)) s_settings.transition_ms = (unsigned)ms;

    ui_form_end();
}

/**
 * @brief Tělo záložky Time base: předvolby, časová základna a nastavení režimu podle reality.
 *
 * Edituje lokální kopii s_settings (aplikuje se až po OK). Předvolba nastaví
 * jen své klíče, ostatní hodnoty zůstávají upravitelné; přepínač předvoleb
 * ukazuje tu, které nastavení právě odpovídá (žádnou u vlastního nastavení).
 *
 * @param labels Přeložené popisky řádků (VR_L_COUNT položek).
 * @pre Uvnitř ui_tabs_body_begin() / ui_tabs_body_end().
 */
static void vr_tab_timebase(const char *const *labels)
{
    if (!ui_form_begin("timebase", labels, VR_L_COUNT)) return;
    const float gap = ui_px(UI_ROW_GAP);

    /* Předvolby */
    ui_form_row(labels[VR_L_PRESET]);
    const char *preset_items[VIDEOREC_UI_PRESET_COUNT];
    int preset = -1;
    for (int p = 0; p < VIDEOREC_UI_PRESET_COUNT; p++) {
        preset_items[p] = _(videorec_ui_preset_msgid((en_VIDEOREC_UI_PRESET)p));
        if (videorec_ui_preset_matches(&s_settings, (en_VIDEOREC_UI_PRESET)p)) preset = p;
    }
    const int preset_before = preset;
    if (ui_segmented("##videorec_preset", preset_items, VIDEOREC_UI_PRESET_COUNT, &preset) && preset >= 0 && preset != preset_before) {
        videorec_ui_apply_preset(&s_settings, (en_VIDEOREC_UI_PRESET)preset);
        s_timebase_touched = true;
    }
    if (videorec_ui_preset_matches(&s_settings, VIDEOREC_UI_PRESET_LIVE)) {
        ui_tooltip(_("Export with --state-overlay icons to show pause, speed and real time in the video."));
    }
    if (preset_before >= 0) {
        char current[160];
        g_snprintf(current, sizeof(current), _("Current settings: %s"), preset_items[preset_before]);
        ui_form_hint(current);
    } else {
        ui_form_hint(_("Current settings: custom"));
    }

    /* Časová základna; vpravo zkratka přepnutí za běhu */
    ui_form_row(labels[VR_L_TIMEBASE]);
    const char *timebase_items[2] = { _("Emulated time"), _("Real time") };
    const char *shortcut = videorec_ui_shortcut_label(VIDEOREC_SHORTCUT_TOGGLE_TIMEBASE);
    const float cap_w = vr_keycap_width(shortcut);
    if (cap_w > 0.0f) ImGui::SetNextItemWidth(ui_form_control_width() - cap_w - gap);
    int tb = (s_settings.timebase == VIDEOREC_TIMEBASE_REALTIME) ? 1 : 0;
    if (ui_segmented("##videorec_timebase", timebase_items, 2, &tb)) {
        s_settings.timebase = (tb == 1) ? VIDEOREC_TIMEBASE_REALTIME : VIDEOREC_TIMEBASE_EMULATED;
        s_timebase_touched = true;
    }
    ui_tooltip(_("Time base switches on OK, also while recording."));
    if (cap_w > 0.0f) {
        ImGui::SameLine(0.0f, gap);
        ui_keycap(shortcut);
    }

    /* Chování v režimu podle reality */
    ui_form_section(_("In real time mode"));
    const char *items[VR_COMBO_MAX];

    vr_row_with_tip(labels[VR_L_PAUSE], _("Emulation paused (real time)"));
    vr_translate(items, s_rt_pause_labels, (int)G_N_ELEMENTS(s_rt_pause_labels));
    int v = (int)s_settings.realtime_pause;
    if (vr_enum_combo("##videorec_rt_pause", items, (int)G_N_ELEMENTS(s_rt_pause_labels), &v)) {
        s_settings.realtime_pause = (en_VIDEOREC_RT_PAUSE)v;
    }
    ui_tooltip(_("Emulation paused (real time)"));

    int cap = (int)s_settings.realtime_pause_cap_s;
    if (cap < (int)VIDEOREC_RT_PAUSE_CAP_MIN_S || cap > (int)VIDEOREC_RT_PAUSE_CAP_MAX_S) cap = (int)VIDEOREC_RT_PAUSE_CAP_DEFAULT_S;
    ui_form_disabled_begin(s_settings.realtime_pause != VIDEOREC_RT_PAUSE_FREEZE_CAPPED);
    ui_form_row(labels[VR_L_CAP]);
    if (ui_slider_int("##videorec_rt_cap", &cap, (int)VIDEOREC_RT_PAUSE_CAP_MIN_S, (int)VIDEOREC_RT_PAUSE_CAP_MAX_S)) {
        s_settings.realtime_pause_cap_s = (unsigned)cap;
    }
    ui_form_disabled_end();

    vr_row_with_tip(labels[VR_L_SPEED], _("Speed other than normal (real time)"));
    vr_translate(items, s_rt_speed_labels, (int)G_N_ELEMENTS(s_rt_speed_labels));
    v = (int)s_settings.realtime_speed;
    if (vr_enum_combo("##videorec_rt_speed", items, (int)G_N_ELEMENTS(s_rt_speed_labels), &v)) {
        s_settings.realtime_speed = (en_VIDEOREC_RT_SPEED)v;
    }
    ui_tooltip(_("Speed other than normal (real time)"));

    ui_form_disabled_begin(s_settings.realtime_speed != VIDEOREC_RT_SPEED_AS_SEEN);
    vr_row_with_tip(labels[VR_L_TURBO], _("Sound when faster than normal (real time)"));
    vr_translate(items, s_turbo_audio_labels, (int)G_N_ELEMENTS(s_turbo_audio_labels));
    v = (int)s_settings.realtime_turbo_audio;
    if (vr_enum_combo("##videorec_rt_turbo", items, (int)G_N_ELEMENTS(s_turbo_audio_labels), &v)) {
        s_settings.realtime_turbo_audio = (en_VIDEOREC_TURBO_AUDIO)v;
    }
    ui_tooltip(_("Sound when faster than normal (real time)"));
    ui_form_disabled_end();

    ui_form_row_nolabel();
    ui_checkbox(_L("Record debugger steps"), &s_settings.record_debugger_steps);
    {
        char tip[512];
        g_snprintf(tip, sizeof(tip), "%s\n%s", _("Record debugger steps (real time)"),
                   _("Checked: stepping in the debugger is recorded as a frozen picture. "
                     "Unchecked: stepping is left out of the recording."));
        ui_tooltip(tip);
    }

    ui_form_end();
}

/**
 * @brief Šířka okna, při které se nezkrátí žádný prvek žádné záložky.
 * @param labels Přeložené popisky řádků (VR_L_COUNT položek).
 * @return Šířka okna v logických px.
 * @pre Uvnitř snímku ImGui.
 */
static float vr_window_width(const char *const *labels)
{
    const char *items[VR_COMBO_MAX];
    float control_px = ui_path_field_fit_width(_("Default (videos folder)"));
    const char *retake_items[VIDEOREC_UI_RETAKE_MODES];
    for (int i = 0; i < VIDEOREC_UI_RETAKE_MODES; i++) retake_items[i] = _(videorec_ui_retake_mode_msgid(i));
    control_px = ImMax(control_px, ui_combo_fit_width(retake_items, VIDEOREC_UI_RETAKE_MODES));
    vr_translate(items, s_transition_labels, (int)G_N_ELEMENTS(s_transition_labels));
    control_px = ImMax(control_px, ui_combo_fit_width(items, (int)G_N_ELEMENTS(s_transition_labels)));
    vr_translate(items, s_rt_pause_labels, (int)G_N_ELEMENTS(s_rt_pause_labels));
    control_px = ImMax(control_px, ui_combo_fit_width(items, (int)G_N_ELEMENTS(s_rt_pause_labels)));
    vr_translate(items, s_rt_speed_labels, (int)G_N_ELEMENTS(s_rt_speed_labels));
    control_px = ImMax(control_px, ui_combo_fit_width(items, (int)G_N_ELEMENTS(s_rt_speed_labels)));
    vr_translate(items, s_turbo_audio_labels, (int)G_N_ELEMENTS(s_turbo_audio_labels));
    control_px = ImMax(control_px, ui_combo_fit_width(items, (int)G_N_ELEMENTS(s_turbo_audio_labels)));
    const char *preset_items[VIDEOREC_UI_PRESET_COUNT];
    for (int p = 0; p < VIDEOREC_UI_PRESET_COUNT; p++) preset_items[p] = _(videorec_ui_preset_msgid((en_VIDEOREC_UI_PRESET)p));
    control_px = ImMax(control_px, ui_segmented_fit_width(preset_items, VIDEOREC_UI_PRESET_COUNT));
    const char *timebase_items[2] = { _("Emulated time"), _("Real time") };
    const float cap_w = vr_keycap_width(videorec_ui_shortcut_label(VIDEOREC_SHORTCUT_TOGGLE_TIMEBASE));
    control_px = ImMax(control_px, ui_segmented_fit_width(timebase_items, 2) + ((cap_w > 0.0f) ? cap_w + ui_px(UI_ROW_GAP) : 0.0f));
    return ui_form_fit_window_width(VIDEOREC_SETUP_WIN_W, labels, VR_L_COUNT, control_px);
}

/**
 * @brief Vykreslí dialog nastavení video záznamu a případný výběr adresáře.
 *
 * Volá se každý snímek; kreslí jen při g_gui->showVideorecSetupWindow.
 * OK (i Enter) zavolá videorec_ui_settings_apply() s lokální kopií a okno
 * zavře; Cancel, Esc a křížek okno zavřou beze změny.
 *
 * @pre UI vlákno, uvnitř snímku ImGui; g_gui je platné.
 */
void imgui_videorec_setup_dialog(void)
{
    if (!g_gui->showVideorecSetupWindow) {
        s_initialized = false;
        return;
    }

    if (!s_initialized) {
        s_settings = g_videorec_settings;
        s_timebase_touched = false;
        s_initialized = true;
    }
    /* Nedotčená časová základna sleduje přepnutí za běhu (Alt+U, okno, MCP). */
    videorec_ui_setup_sync_timebase(&s_settings, s_timebase_touched);

    /* přeložené popisky všech záložek: jeden sloupec popisků pro celé okno */
    const char *labels[VR_L_COUNT];
    labels[VR_L_DIR] = _("Output folder");
    labels[VR_L_RATE] = _("Audio sample rate");
    labels[VR_L_RETAKE] = _("Retake mode");
    labels[VR_L_TRANS] = _("Default transition");
    labels[VR_L_TRANS_MS] = _("Transition length (ms)");
    labels[VR_L_PRESET] = _("Preset");
    labels[VR_L_TIMEBASE] = _("Time base");
    labels[VR_L_PAUSE] = _("Emulation paused");
    labels[VR_L_CAP] = _("Frozen pause limit (s)");
    labels[VR_L_SPEED] = _("Other speed");
    labels[VR_L_TURBO] = _("Sound when faster");
    const float win_w = vr_window_width(labels);

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse;
    const st_UI_WINDOW_SPEC win_spec = { _("Video Recording Settings"), "VideorecSetup", win_w, VIDEOREC_SETUP_WIN_H,
                                         win_w, 0.0f, flags, UI_WINDOW_PLACE_NONE, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, &g_gui->showVideorecSetupWindow)) {
        bool do_ok = false;
        bool do_cancel = ui_window_escape_pressed();

        if (ui_tabs_begin("videorec_tabs")) {
            if (ui_tab(_L("General"))) {
                ui_tabs_body_begin("general");
                vr_tab_general(labels);
                ui_tabs_body_end();
            }
            if (ui_tab(_L("Transitions"))) {
                ui_tabs_body_begin("transitions");
                vr_tab_transitions(labels);
                ui_tabs_body_end();
            }
            if (ui_tab(_L("Time base"))) {
                ui_tabs_body_begin("timebase");
                vr_tab_timebase(labels);
                ui_tabs_body_end();
            }
            ui_tabs_end();
        }

        const char *buttons[] = { _L("Cancel"), _L("OK") };
        ui_dialog_footer_begin(_("Changes apply to the next recording."), buttons, 2);
        if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) do_cancel = true;
        if (ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY)) do_ok = true;
        ui_dialog_footer_end();

        if (do_ok) {
            videorec_ui_settings_apply(&s_settings, s_timebase_touched);
            g_gui->showVideorecSetupWindow = false;
        } else if (do_cancel) {
            g_gui->showVideorecSetupWindow = false;
        }
    }
    ui_window_end();

    /* Zavření (OK, Cancel, křížek) - příště znovu zkopírovat aktuální nastavení. */
    if (!g_gui->showVideorecSetupWindow) s_initialized = false;

    /* Výběr adresáře (modální, nad dialogem) */
    if (s_dir_chooser_open) {
        ImGui::SetNextWindowSize(ui_px2(457, 286), ImGuiCond_FirstUseEver);
        if (ImGuiFileDialog::Instance()->Display("VideorecDirChooser")) {
            if (ImGuiFileDialog::Instance()->IsOk()) {
                std::string dir = ImGuiFileDialog::Instance()->GetCurrentPath();
                g_strlcpy(s_settings.output_dir, dir.c_str(), sizeof(s_settings.output_dir));
            }
            ImGuiFileDialog::Instance()->Close();
            s_dir_chooser_open = false;
        }
    }
}
