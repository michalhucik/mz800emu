/**
 * @file   videorec_remote_window.cpp
 * @brief  Okno dálkového ovládání nahrávání videa (`###VideorecRemote`) a persistence jeho viditelnosti.
 *
 * Plovoucí okno pevné šířky UI_CONTROLLER_W složené ze sdílených prvků
 * ovladačů (ui_widgets.h): stavový pruh (stav nahrávání a čas), informační
 * řádky (počet snímků videa, velikost souborů, aktuální segment, časová
 * základna - skutečná, v realtime i činnost vzorkovače - a poslední událost),
 * oddíl Controls s tlačítky Start/Stop, Pause/Resume a Add Marker
 * (s volitelným popiskem) a oddíl Options (přepínač časové základny emulační
 * čas / podle reality, platí hned i během nahrávání, a rychlý přepínač režimu
 * retake). U každého tlačítka je v klávesovém štítku vypsaná zkratka - text
 * pochází z tabulky zkratek ve videorec_menu.cpp (videorec_ui_shortcut_label()),
 * takže se nemůže rozejít s obsluhou zkratek ani s menu. V patičce je zkratka
 * okna a tlačítka Open Output Folder a Settings...
 *
 * Stav se čte jen přes videorec_get_status() (zveřejněná kopie pod listovým
 * zámkem), takže okno nikdy nečeká na emu vlákno. Akce volají stejné funkce
 * jako zkratky a menu (videorec_ui_*()).
 *
 * Viditelnost se ukládá do INI (sekce `[VIDEOREC_UI]`, klíč `remote_window`);
 * vzor dbg_stack_panel.cpp (propagate/save callbacky do g_gui) doplněný o
 * cache pro headless běh, kde g_gui je jen nulový stub.
 *
 * @par Vlákna
 * Vše volá UI (hlavní) vlákno; persistence i z inicializace videa (také
 * hlavní vlákno, před první ImGui frame).
 *
 * @par Licence: GPLv3
 */

#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include <glib.h>
#include <stdio.h>
#include <float.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/videorec/videorec_menu.h"

// Lokalizace
#include "i18n.h"

#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"

/** Rozpracovaný popisek markeru (pole v okně); po vložení markeru se vymaže. */
static char s_marker_label[128] = "";

/** Viditelnost okna načtená z INI (cache do vzniku g_gui, a v headless trvale). */
static bool s_cfg_remote_open = false;
/** Cache byla aplikovaná do g_gui (GUI režim) - od té doby je zdrojem pravdy g_gui. */
static bool s_cfg_applied = false;
/** Modul `[VIDEOREC_UI]` je zaregistrovaný. */
static bool s_cfg_registered = false;

/*******************************************************************************
 *
 *                  Persistence viditelnosti
 *
 ******************************************************************************/

/**
 * @brief INI -> cache viditelnosti (případně rovnou do g_gui, pokud už byla aplikovaná).
 * @param e    Prvek `remote_window` (st_CFGELEMENT*).
 * @param data Nepoužito.
 */
static void vr_cfg_propagate_remote_window(void *e, void *data)
{
    (void)data;
    s_cfg_remote_open = cfgelement_get_bool_value((st_CFGELEMENT *)e) ? true : false;
    if (s_cfg_applied && g_gui) g_gui->showVideorecRemoteWindow = s_cfg_remote_open;
}

/**
 * @brief Viditelnost -> INI: z g_gui po aplikaci cache, jinak hodnota cache (headless ji nepřepíše).
 * @param e    Prvek `remote_window` (st_CFGELEMENT*).
 * @param data Nepoužito.
 */
static void vr_cfg_save_remote_window(void *e, void *data)
{
    (void)data;
    bool open = (s_cfg_applied && g_gui) ? g_gui->showVideorecRemoteWindow : s_cfg_remote_open;
    cfgelement_set_bool_value((st_CFGELEMENT *)e, open ? 1 : 0);
}

void imgui_videorec_remote_cfg_init(void)
{
    if (s_cfg_registered) return;
    s_cfg_registered = true;

    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, (char *)"VIDEOREC_UI");
    if (!cmod) return; /* duplicitní modul - okno pojede bez persistence */
    cfgmodule_set_registration_owner(cmod, CFGOWNER_UI); /* sekce UI: háčky volá jen vlákno UI */

    CFGELM *elm = cfgmodule_register_new_element(cmod, (char *)"remote_window", CFGENTYPE_BOOL, 0);
    cfgelement_set_propagate_cb(elm, vr_cfg_propagate_remote_window, NULL);
    cfgelement_set_save_cb(elm, vr_cfg_save_remote_window, NULL);

    /* Globální propagace se v emulátoru nevolá - modul si sekci načte sám
     * (vzor videorec_config_init(), dbg_stack_panel_cfg_init()). */
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
}

void imgui_videorec_remote_apply_persisted(void)
{
    if (!g_gui) return;
    g_gui->showVideorecRemoteWindow = s_cfg_remote_open;
    s_cfg_applied = true;
}

/*******************************************************************************
 *
 *                  Okno
 *
 ******************************************************************************/

/** @brief Indexy popisků formuláře oddílu Options. */
enum {
    VR_RC_L_TIMEBASE = 0, /**< "Time base" */
    VR_RC_L_RETAKE,       /**< "Retake mode" */
    VR_RC_L_COUNT         /**< počet popisků */
};

/**
 * @brief Stav nahrávání pro stavový pruh.
 *
 * Kopíruje větvení videorec_ui_remote_model() (popisek `state_label`):
 * nahrávání = UI_STATUS_REC, pauza = UI_STATUS_WARN, čekající start =
 * UI_STATUS_WARN, klid = UI_STATUS_IDLE.
 *
 * @param state         Stav nahrávání (videorec_get_status()).
 * @param start_pending UI čeká na start nahrávání (videorec_ui_is_start_pending()).
 * @return Stav pro ui_status_strip().
 */
static en_UI_STATUS vr_rc_status(en_VIDEOREC_STATE state, bool start_pending)
{
    switch (state) {
    case VIDEOREC_STATE_RECORDING: return UI_STATUS_REC;
    case VIDEOREC_STATE_PAUSED: return UI_STATUS_WARN;
    default: break;
    }
    return start_pending ? UI_STATUS_WARN : UI_STATUS_IDLE;
}

void imgui_videorec_remote_window(void)
{
    if (!g_gui->showVideorecRemoteWindow) return;

    /* První zobrazení: levý horní roh hlavního okna (souřadnice jsou absolutní -
     * při multi-viewport by pevná pozice skončila mimo hlavní okno). */
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + ui_px(23.0f), vp->WorkPos.y + ui_px(23.0f)), ImGuiCond_FirstUseEver);
    const st_UI_WINDOW_SPEC win_spec = { _("Recording Remote Control"), "VideorecRemote", UI_CONTROLLER_W, 0.0f,
                                         UI_CONTROLLER_W, 0.0f, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse,
                                         UI_WINDOW_PLACE_NONE, UI_WINDOW_KIND_FORM };
    if (!ui_window_begin(&win_spec, &g_gui->showVideorecRemoteWindow)) {
        ui_window_end();
        return;
    }

    st_VIDEOREC_STATUS st;
    videorec_get_status(&st);
    const bool start_pending = videorec_ui_is_start_pending();
    st_VIDEOREC_UI_REMOTE_MODEL m = videorec_ui_remote_model(&st, start_pending);
    bool active = (st.state != VIDEOREC_STATE_IDLE);

    /* Stavový pruh: stav a čas nahrávky */
    char buf[128];
    {
        char state[64];
        ui_text_upper(state, sizeof(state), _(m.state_label));
        videorec_ui_format_time(active ? st.frames : 0, videorec_get_fps(), buf, sizeof(buf));
        ui_status_strip(vr_rc_status(st.state, start_pending), state, buf);
    }

    /* Údaje */
    ui_gap(UI_STATUS_STRIP_GAP);
    g_snprintf(buf, sizeof(buf), "%" G_GUINT64_FORMAT, active ? st.frames : (uint64_t)0);
    ui_info_row_wrapped(_("Video frames"), buf, true, UI_STATUS_IDLE);

    if (active && st.bytes > 0) {
        char *sz = g_format_size(st.bytes);
        if (st.parts > 1) {
            g_snprintf(buf, sizeof(buf), _("%s (%u files)"), sz, st.parts);
        } else {
            g_strlcpy(buf, sz, sizeof(buf));
        }
        g_free(sz);
    } else {
        g_strlcpy(buf, "-", sizeof(buf));
    }
    ui_info_row_wrapped(_("File size"), buf, false, UI_STATUS_IDLE);

    if (active) {
        if (st.segment_open) {
            g_snprintf(buf, sizeof(buf), "%u", st.segment);
        } else {
            g_snprintf(buf, sizeof(buf), _("%u (paused)"), st.segment);
        }
    } else {
        g_strlcpy(buf, "-", sizeof(buf));
    }
    ui_info_row_wrapped(_("Segment"), buf, false, UI_STATUS_IDLE);

    ui_info_row_wrapped(_("Time base"), _(videorec_ui_timebase_status_msgid(&st, active)), false, UI_STATUS_IDLE);

    bool ev_error = false;
    const char *ev = videorec_ui_last_event(&ev_error);
    ui_info_row_wrapped(_("Last event"), ev[0] ? ev : "-", false, (ev[0] && ev_error) ? UI_STATUS_ERROR : UI_STATUS_IDLE);

    const char *labels[VR_RC_L_COUNT];
    labels[VR_RC_L_TIMEBASE] = _("Time base");
    labels[VR_RC_L_RETAKE] = _("Retake mode");

    /* Oddíl Options: přepínač časové základny se zkratkou a roleta režimu retake se mají vejít celé;
     * sloupec popisků dostane zbytek pevné šířky okna (delší popisek se zalomí). */
    const char *timebase_items[2] = { _(videorec_ui_timebase_msgid(VIDEOREC_TIMEBASE_EMULATED)),
                                      _(videorec_ui_timebase_msgid(VIDEOREC_TIMEBASE_REALTIME)) };
    const char *retake_items[VIDEOREC_UI_RETAKE_MODES];
    for (int i = 0; i < VIDEOREC_UI_RETAKE_MODES; i++) retake_items[i] = _(videorec_ui_retake_mode_msgid(i));
    const char *timebase_shortcut = videorec_ui_shortcut_label(VIDEOREC_SHORTCUT_TOGGLE_TIMEBASE);
    const float timebase_cap_w = ui_keycap_width(timebase_shortcut);
    {
        float need = ui_segmented_fit_width(timebase_items, 2);
        if (timebase_cap_w > 0.0f) need += timebase_cap_w + ui_px(UI_ROW_GAP);
        const float combo_need = ui_combo_fit_width(retake_items, VIDEOREC_UI_RETAKE_MODES);
        ui_form_set_next_control_need((combo_need > need) ? combo_need : need);
    }

    ui_gap(UI_GROUP_GAP);
    if (ui_form_begin("vr_rc", labels, VR_RC_L_COUNT)) {
        /* Akce: tlačítko + viditelná zkratka (ze sdílené tabulky zkratek). */
        ui_form_section(_("Controls"));
        const char *const widest[] = { _(m.actions.start_stop_label), _("Start Recording"), _("Stop Recording"),
                                       _("Pause Recording"), _("Resume Recording"), _("Add Marker") };
        const char *const keys[] = { videorec_ui_shortcut_label(VIDEOREC_SHORTCUT_TOGGLE_RECORDING),
                                     videorec_ui_shortcut_label(VIDEOREC_SHORTCUT_TOGGLE_PAUSE),
                                     videorec_ui_shortcut_label(VIDEOREC_SHORTCUT_ADD_MARKER) };
        ui_form_row_wide();
        const float btn_w = ui_action_row_width(widest, (int)G_N_ELEMENTS(widest), keys, (int)G_N_ELEMENTS(keys));
        char label[128];

        g_snprintf(label, sizeof(label), "%s###vr_rc_start", _(m.actions.start_stop_label));
        ImGui::BeginDisabled(!m.actions.start_stop_enabled);
        if (ui_action_button(label, UI_BUTTON_PRIMARY, btn_w, keys[0])) videorec_ui_toggle_recording();
        ImGui::EndDisabled();

        ui_form_row_wide();
        g_snprintf(label, sizeof(label), "%s###vr_rc_pause", _(m.pause_label));
        ImGui::BeginDisabled(!m.actions.pause_enabled);
        if (ui_action_button(label, UI_BUTTON_DEFAULT, btn_w, keys[1])) videorec_ui_toggle_pause();
        ImGui::EndDisabled();

        ui_form_row_wide();
        ImGui::BeginDisabled(!m.actions.marker_enabled);
        bool add = ui_action_button(_L("Add Marker"), UI_BUTTON_DEFAULT, btn_w, keys[2]);
        ImGui::EndDisabled();

        /* Pole popisku přes celou šířku okna (nápověda: prázdné pole dá "Marker N"). */
        ui_form_row_wide();
        ImGui::BeginDisabled(!m.actions.marker_enabled);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputTextWithHint("##vr_rc_marker_label", _("Marker label (empty = Marker N)"), s_marker_label,
                                     sizeof(s_marker_label), ImGuiInputTextFlags_EnterReturnsTrue)) {
            add = true;
        }
        ImGui::EndDisabled();
        if (add && m.actions.marker_enabled) {
            videorec_ui_add_marker_label(s_marker_label);
            s_marker_label[0] = '\0';
        }

        ui_form_section(_("Options"));

        /* Časová základna: přepíná se hned, i během nahrávání (hranice segmentu);
         * bez nahrávání platí pro příští start. Zkratka viditelně vedle přepínače. */
        ui_form_row(labels[VR_RC_L_TIMEBASE]);
        {
            const char *shortcut = timebase_shortcut;
            const float cap_w = timebase_cap_w;
            const float gap = ui_px(UI_ROW_GAP);
            if (cap_w > 0.0f) ImGui::SetNextItemWidth(ui_form_control_width() - cap_w - gap);
            const bool rt = (st.timebase == VIDEOREC_TIMEBASE_REALTIME);
            int tb = rt ? 1 : 0;
            if (ui_segmented("##vr_rc_tb", timebase_items, 2, &tb) && (tb == 1) != rt) {
                videorec_ui_set_timebase((tb == 1) ? VIDEOREC_TIMEBASE_REALTIME : VIDEOREC_TIMEBASE_EMULATED);
            }
            if (cap_w > 0.0f) {
                ImGui::SameLine(0.0f, gap);
                ui_keycap(shortcut);
            }
        }
        ui_form_hint(_("Switches immediately, also while recording (starts a new segment)."));

        /* Rychlé přepnutí režimu retake (zapisuje přímo g_videorec_settings, ukládá se do INI). */
        ui_form_row(labels[VR_RC_L_RETAKE]);
        {
            int rm = (int)g_videorec_settings.retake_mode;
            if (ui_combo("##vr_rc_retake", &rm, retake_items, VIDEOREC_UI_RETAKE_MODES)) {
                g_videorec_settings.retake_mode = (en_VIDEOREC_RETAKE)rm;
            }
        }
        ui_form_hint(_("Applies from the next recording."));
        if (active && st.retake_mode != g_videorec_settings.retake_mode) {
            char cur[160];
            g_snprintf(cur, sizeof(cur), _("Current recording: %s"), _(videorec_ui_retake_mode_msgid((int)st.retake_mode)));
            ui_form_hint(cur);
        }
        ui_form_end();
    }

    /* Patička: zkratka okna vlevo, složka a nastavení vpravo */
    const char *buttons[] = { _L("Open Output Folder"), _L("Settings...") };
    ui_dialog_footer_begin_keycap(videorec_ui_shortcut_label(VIDEOREC_SHORTCUT_REMOTE_WINDOW), _("show or hide"), buttons, 2);
    if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) videorec_ui_open_output_folder();
    if (ui_dialog_footer_button(buttons[1], UI_BUTTON_DEFAULT)) g_gui->showVideorecSetupWindow = true;
    ui_dialog_footer_end();

    ui_window_end();
}
