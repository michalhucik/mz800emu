/**
 * @file   replay_window.cpp
 * @brief  Okno Replay Control (`###ReplayRemote`): stav záznamu a přehrání
 *         vstupů a jejich ovládání, persistence viditelnosti okna.
 *
 * Plovoucí okno jako dálkové ovládání nahrávání videa
 * (videorec_remote_window.cpp), složené ze sdílených prvků ovladačů
 * (ui_widgets.h): stavový pruh (režim a čas), informační řádky (soubor,
 * snímek, události, checkpointy, návraty, odchýlení, poslední výsledek),
 * tlačítka Record Inputs..., Play Replay..., Stop Replay a Rewind ve dvou
 * řadách po dvou, oddíl Seek (cílový snímek přímo v okně) a v buildu
 * s debuggerem oddíl Step-Back History (historie kroku zpět: nastavení,
 * stav, začátek, délka, paměť, řezy, Go to end a Resume live here;
 * koncept E3-gui R1). U tlačítka se
 * zkratkou je zkratka v klávesovém štítku za ním (IMGUI_REPLAY_SHORTCUT_*
 * z topmenu.h, stejný text jako v nabídce).
 *
 * Stav se čte jen přes replay_get_status() (kopie pod zámkem modulu
 * záznamu), okno tedy nikdy nečeká na emu vlákno. Akce posílají požadavky
 * (replay_request_*()) stejně jako nabídka Replay; souborové dialogy
 * a oznámení výsledku obsluhuje menu_replay.cpp.
 *
 * Viditelnost se ukládá do INI (sekce `[REPLAY_UI]`, klíč `window`); vzor
 * videorec_remote_window.cpp včetně cache pro headless běh, kde g_gui je jen
 * nulový stub.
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
#include <string.h>

#include "libs/imgui/imgui.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/topmenu/topmenu.h"
#include "ui-imgui/videorec/videorec_menu.h"

// Lokalizace
#include "i18n.h"

#include "emulator/replay.h"
#include "emulator/emulator.h"
#include "mzarch/mzarch_config.h"
#include "emulator/videorec/videorec.h"
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "ui-imgui/debugger/dbgapi_helpers.h"
#endif
#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"

/** Viditelnost okna načtená z INI (cache do vzniku g_gui, a v headless trvale). */
static bool s_cfg_open = false;
/** Cache byla aplikovaná do g_gui (GUI režim) - od té doby je zdrojem pravdy g_gui. */
static bool s_cfg_applied = false;
/** Modul `[REPLAY_UI]` je zaregistrovaný. */
static bool s_cfg_registered = false;
/** Cílový snímek v poli Seek (nastaví se na aktuální snímek při otevření přehrávání). */
static int s_seek_frame = 0;
/** Přehrávání, pro které je pole Seek naplněné (cesta souboru), "" = žádné. */
static char s_seek_for[REPLAY_STATUS_PATH_MAX] = "";

/*******************************************************************************
 *
 *                  Persistence viditelnosti
 *
 ******************************************************************************/

/**
 * @brief INI -> cache viditelnosti (případně rovnou do g_gui, pokud už byla aplikovaná).
 * @param e    Prvek `window` (st_CFGELEMENT*).
 * @param data Nepoužito.
 */
static void rp_cfg_propagate_window(void *e, void *data)
{
    (void)data;
    s_cfg_open = cfgelement_get_bool_value((st_CFGELEMENT *)e) ? true : false;
    if (s_cfg_applied && g_gui) g_gui->showReplayWindow = s_cfg_open;
}

/**
 * @brief Viditelnost -> INI: z g_gui po aplikaci cache, jinak hodnota cache (headless ji nepřepíše).
 * @param e    Prvek `window` (st_CFGELEMENT*).
 * @param data Nepoužito.
 */
static void rp_cfg_save_window(void *e, void *data)
{
    (void)data;
    bool open = (s_cfg_applied && g_gui) ? g_gui->showReplayWindow : s_cfg_open;
    cfgelement_set_bool_value((st_CFGELEMENT *)e, open ? 1 : 0);
}

void imgui_replay_window_cfg_init(void)
{
    if (s_cfg_registered) return;
    s_cfg_registered = true;

    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, (char *)"REPLAY_UI");
    if (!cmod) return; /* duplicitní modul - okno pojede bez persistence */
    cfgmodule_set_registration_owner(cmod, CFGOWNER_UI); /* sekce UI: háčky volá jen vlákno UI */

    CFGELM *elm = cfgmodule_register_new_element(cmod, (char *)"window", CFGENTYPE_BOOL, 0);
    cfgelement_set_propagate_cb(elm, rp_cfg_propagate_window, NULL);
    cfgelement_set_save_cb(elm, rp_cfg_save_window, NULL);

    /* Globální propagace se v emulátoru nevolá - modul si sekci načte sám. */
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
}

void imgui_replay_window_apply_persisted(void)
{
    if (!g_gui) return;
    g_gui->showReplayWindow = s_cfg_open;
    s_cfg_applied = true;
}

/*******************************************************************************
 *
 *                  Okno
 *
 ******************************************************************************/

/** @brief Největší hodnota, podle které se počítá šířka pole cílového snímku (pole se stavem přehrávání šířku nemění). */
#define RP_SEEK_LAYOUT_MAX 9999999

/**
 * @brief Tlačítko akce dané šířky; stisk se počítá jen u dostupné akce.
 * @param label    Popisek s ImGui ID (`_L()`).
 * @param enabled  Akce je dostupná (jinak je tlačítko zakázané).
 * @param width    Šířka tlačítka v pixelech.
 * @param shortcut Text zkratky za tlačítkem nebo NULL.
 * @return true = stisknuto a akce je dostupná.
 */
static bool rp_action(const char *label, bool enabled, float width, const char *shortcut)
{
    ImGui::BeginDisabled(!enabled);
    bool pressed = ui_action_button(label, UI_BUTTON_DEFAULT, width, shortcut);
    ImGui::EndDisabled();
    return pressed && enabled;
}

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
/**
 * @brief Oddíl Step-Back History okna Replay Control (historie kroku zpět, replay.h).
 *
 * Řádky formuláře: History (volba Off / While debugging / Always =
 * INI `[REPLAY] history`, změna přes dbg_ui_history_set_setting()), State
 * (kontrolka a text dbg_ui_history_state_text()), a když osa běží, Started
 * (důvod začátku), Length (snímky a čas od začátku po konec osy), Memory
 * (tenký ukazatel paměti checkpointů proti rozpočtu, MiB a počet
 * checkpointů) a Cuts; pod nimi tlačítka Go to end a Resume live here
 * (jen v minulosti a v pauze) a nápověda podle nastavení.
 *
 * @param st  Stav replay (replay_get_status()).
 * @param fps Snímky za sekundu pro převod délky na čas.
 * @pre Uvnitř formuláře okna (ui_form_begin()).
 */
static void rp_history_section(const st_REPLAY_STATUS *st, unsigned fps)
{
    const st_REPLAY_HIST_STATUS *hs = &st->hist;
    char buf[160];
    ui_form_section(_("Step-Back History"));

    ui_form_row(_("History"));
    const char *const items[] = { _("Off"), _("While debugging"), _("Always") };
    int sel = hs->setting;
    if (ui_combo("##rp_hist_setting", &sel, items, (int)G_N_ELEMENTS(items)) && sel != hs->setting)
    {
        (void)dbg_ui_history_set_setting(sel);
    };

    ui_form_row(_("State"));
    ui_led(hs->active ? UI_STATUS_OK : (strcmp(hs->reason, "waiting") == 0 ? UI_STATUS_WARN : UI_STATUS_IDLE));
    ImGui::SameLine();
    ImGui::TextUnformatted(dbg_ui_history_state_text(hs));

    if (hs->active)
    {
        ui_form_row(_("Started"));
        ImGui::TextUnformatted(dbg_ui_history_reason_text(hs->begin_reason));

        ui_form_row(_("Length"));
        const uint32_t frames = (hs->end_frame > hs->begin_frame) ? hs->end_frame - hs->begin_frame : 0;
        char t[64];
        videorec_ui_format_time(frames, fps, t, sizeof(t));
        g_snprintf(buf, sizeof(buf), _("%s (frames: %u)"), t, (unsigned)frames);
        ImGui::TextUnformatted(buf);

        ui_form_row(_("Memory"));
        ImGui::BeginGroup();
        ui_progress_thin(hs->budget ? (float)((double)hs->bytes / (double)hs->budget) : 0.0f);
        g_snprintf(buf, sizeof(buf), _("%.1f / %.1f MiB, checkpoints: %u"), (double)hs->bytes / (1024.0 * 1024.0),
                   (double)hs->budget / (1024.0 * 1024.0), (unsigned)hs->checkpoints);
        ImGui::TextUnformatted(buf);
        ImGui::EndGroup();

        ui_form_row(_("Cuts"));
        g_snprintf(buf, sizeof(buf), "%u", (unsigned)hs->cuts);
        ImGui::TextUnformatted(buf);
    };

    /* Akce v minulosti: tytéž jako v pruhu okna Debugger */
    const bool paused = EMULATOR_TEST_PAUSED;
    const bool past = hs->active && hs->past;
    const char *const labels[] = { _("Go to end"), _("Resume live here") };
    const float btn_w = ui_action_fit_width(labels, (int)G_N_ELEMENTS(labels));
    ui_form_row_wide();
    ImGui::BeginDisabled(!(past && paused && !hs->at_end));
    if (ui_action_button(_L("Go to end"), UI_BUTTON_DEFAULT, btn_w, NULL))
    {
        const uint32_t seq = dbg_ui_history_go_to_end();
        if (seq) imgui_replay_request(seq);
    };
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    ImGui::BeginDisabled(!(past && paused));
    if (ui_action_button(_L("Resume live here"), UI_BUTTON_DEFAULT, btn_w, NULL)) (void)dbg_ui_history_resume_live();
    ImGui::EndDisabled();

    if (hs->setting == REPLAY_HIST_ALWAYS)
        ui_form_hint_wide(_("The history runs all the time; a change it cannot repeat starts a new one."));
    else if (hs->setting == REPLAY_HIST_DEBUGGER)
        ui_form_hint_wide(_("The history runs while the debugger is open; a change it cannot repeat starts a new one."));
    else
        ui_form_hint_wide(_("The history is off; Step Back then works only while an input replay plays."));
}
#endif


void imgui_replay_window(void)
{
    if (!g_gui->showReplayWindow) return;

    const ImGuiViewport *vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + ui_px(34.0f), vp->WorkPos.y + ui_px(34.0f)), ImGuiCond_FirstUseEver);
    const st_UI_WINDOW_SPEC win_spec = { _("Replay Control"), "ReplayRemote", UI_CONTROLLER_W, 0.0f,
                                         UI_CONTROLLER_W, 0.0f,
                                         ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse,
                                         UI_WINDOW_PLACE_NONE, UI_WINDOW_KIND_FORM };
    if (!ui_window_begin(&win_spec, &g_gui->showReplayWindow))
    {
        ui_window_end();
        return;
    };

    st_REPLAY_STATUS st;
    replay_get_status(&st);
    bool off = (st.mode == REPLAY_MODE_OFF);
    bool playing = (st.mode == REPLAY_MODE_PLAYING);
    unsigned fps = videorec_get_fps();

    /* Pole Seek: při novém přehrávání začni od aktuálního snímku. */
    if (playing && strcmp(s_seek_for, st.path) != 0)
    {
        g_strlcpy(s_seek_for, st.path, sizeof(s_seek_for));
        s_seek_frame = (int)st.frame;
    }
    else if (!playing)
    {
        s_seek_for[0] = '\0';
    };

    char buf[REPLAY_STATUS_PATH_MAX + 64];

    /* Stavový pruh: stav a čas (při přehrávání "čas / délka", při nahrávání čas) */
    {
        char state[64];
        en_UI_STATUS status = UI_STATUS_IDLE;
        const char *text = _("Off");
        if (st.mode == REPLAY_MODE_RECORDING)
        {
            status = UI_STATUS_REC;
            text = _("Recording");
        }
        else if (playing && st.seeking)
        {
            status = UI_STATUS_WARN;
            text = _("Seeking");
        }
        else if (playing)
        {
            status = UI_STATUS_OK;
            text = _("Playing");
        };
        ui_text_upper(state, sizeof(state), text);
        buf[0] = '\0';
        if (!off)
        {
            char t1[64], t2[64];
            videorec_ui_format_time(st.frame, fps, t1, sizeof(t1));
            if (playing)
            {
                videorec_ui_format_time(st.frames, fps, t2, sizeof(t2));
                g_snprintf(buf, sizeof(buf), "%s / %s", t1, t2);
            }
            else
            {
                g_strlcpy(buf, t1, sizeof(buf));
            };
        };
        ui_status_strip(status, state, buf);
    };

    /* Údaje */
    ui_gap(UI_STATUS_STRIP_GAP);
    if (st.path[0])
    {
        char *base = g_path_get_basename(st.path);
        ui_info_row_wrapped(_("File"), base, true, UI_STATUS_IDLE);
        g_free(base);
        ui_tooltip(st.path);
    }
    else
    {
        ui_info_row_wrapped(_("File"), "-", false, UI_STATUS_IDLE);
    };

    if (!off)
    {
        if (playing)
        {
            g_snprintf(buf, sizeof(buf), "%u / %u", st.frame, st.frames);
        }
        else
        {
            g_snprintf(buf, sizeof(buf), "%u", st.frame);
        };
        ui_info_row_wrapped(_("Frame"), buf, true, UI_STATUS_IDLE);

        g_snprintf(buf, sizeof(buf), "%u", st.events);
        ui_info_row_wrapped(_("Events"), buf, true, UI_STATUS_IDLE);

        if (st.checkpoint_interval == 0)
        {
            g_strlcpy(buf, _("off"), sizeof(buf));
        }
        else if (st.checkpoints)
        {
            g_snprintf(buf, sizeof(buf), _("%u (frames %u - %u, %u kB)"), st.checkpoints, st.checkpoint_first,
                       st.checkpoint_last, (unsigned)((st.checkpoint_bytes + 1023) / 1024));
        }
        else
        {
            g_strlcpy(buf, "0", sizeof(buf));
        };
        ui_info_row_wrapped(_("Checkpoints"), buf, false, UI_STATUS_IDLE);

        if (st.mode == REPLAY_MODE_RECORDING || st.rerecord_count)
        {
            g_snprintf(buf, sizeof(buf), "%u", st.rerecord_count);
            ui_info_row_wrapped(_("Rewinds"), buf, true, UI_STATUS_IDLE);
        };
        if (playing && st.seeking)
        {
            g_snprintf(buf, sizeof(buf), "%u", st.seek_target);
            ui_info_row_wrapped(_("Seek target"), buf, true, UI_STATUS_IDLE);
        };
        if (playing && st.deviated)
        {
            ui_info_row_wrapped(_("Deviated"), st.deviation, false, UI_STATUS_WARN);
        };
    }
    else if (st.outcome != REPLAY_OUTCOME_NONE)
    {
        const bool failed = (st.outcome == REPLAY_OUTCOME_DESYNC || st.outcome == REPLAY_OUTCOME_ERROR);
        ui_info_row_wrapped(_("Last result"), st.outcome_message, false, failed ? UI_STATUS_ERROR : UI_STATUS_IDLE);
    };

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    const char *labels[] = { _("Frame"), _("History"), _("State"), _("Started"), _("Length"), _("Memory"), _("Cuts") };
#else
    const char *labels[] = { _("Frame") };
#endif

    ui_gap(UI_GROUP_GAP);
    if (ui_form_begin("rp", labels, (int)G_N_ELEMENTS(labels)))
    {
        /* Akce: čtyři tlačítka ve dvou řadách po dvou, zkratka Rewind za druhým sloupcem.
         * Když se popisky do sloupců nevejdou (dlouhý překlad), jsou tlačítka pod sebou. */
        ui_form_section(_("Controls"));
        const char *const widest[] = { _("Record Inputs..."), _("Play Replay..."), _("Stop Replay"), _("Rewind") };
        const char *const keys[] = { IMGUI_REPLAY_SHORTCUT_REWIND };
        const bool can_rewind = !off && st.checkpoints > 0 && !st.seeking;
        const float gap = ui_px(UI_ROW_GAP);
        ui_form_row_wide();
        const float avail = floorf(ImGui::GetContentRegionAvail().x);
        float need = 0.0f;
        for (size_t i = 0; i < G_N_ELEMENTS(widest); i++)
        {
            const float w = ceilf(ImGui::CalcTextSize(widest[i]).x) + 2.0f * ui_px(UI_BUTTON_PAD_X);
            if (w > need) need = w;
        };
        const float col_w = floorf((avail - 2.0f * gap - ui_keycap_width(keys[0])) * 0.5f);
        if (need <= col_w)
        {
            if (rp_action(_L("Record Inputs..."), off, col_w, NULL)) imgui_replay_open_record_dialog();
            ImGui::SameLine(0.0f, gap);
            if (rp_action(_L("Play Replay..."), off, col_w, NULL)) imgui_replay_open_play_dialog();
            ui_form_row_wide();
            if (rp_action(_L("Stop Replay"), !off, col_w, NULL)) imgui_replay_request(replay_request_stop());
            ImGui::SameLine(0.0f, gap);
            if (rp_action(_L("Rewind"), can_rewind, col_w, keys[0])) imgui_replay_rewind();
        }
        else
        {
            const float btn_w = ui_action_row_width(widest, (int)G_N_ELEMENTS(widest), keys, 1);
            if (rp_action(_L("Record Inputs..."), off, btn_w, NULL)) imgui_replay_open_record_dialog();
            ui_form_row_wide();
            if (rp_action(_L("Play Replay..."), off, btn_w, NULL)) imgui_replay_open_play_dialog();
            ui_form_row_wide();
            if (rp_action(_L("Stop Replay"), !off, btn_w, NULL)) imgui_replay_request(replay_request_stop());
            ui_form_row_wide();
            if (rp_action(_L("Rewind"), can_rewind, btn_w, keys[0])) imgui_replay_rewind();
        };
        ui_form_hint_wide(_("Rewind goes back to the previous checkpoint; while recording the inputs after it are dropped."));

        /* Seek: jen při přehrávání. */
        ui_form_section(_("Seek"));
        ui_form_row(labels[0]);
        ImGui::BeginDisabled(!playing || st.seeking);
        ui_stepper_int_ex("##rp_seek_frame", &s_seek_frame, 0, playing ? (int)st.frames : G_MAXINT, 50,
                          (int)(fps ? fps * 10 : 500), ui_stepper_field_width(0, RP_SEEK_LAYOUT_MAX), NULL);
        if (s_seek_frame < 0) s_seek_frame = 0;
        if (playing && s_seek_frame > (int)st.frames) s_seek_frame = (int)st.frames;
        ImGui::SameLine(0.0f, gap);
        if (ui_button(_L("Seek"), UI_BUTTON_DEFAULT) && playing && !st.seeking)
        {
            imgui_replay_request(replay_request_seek((uint32_t)s_seek_frame));
        };
        ImGui::SameLine(0.0f, gap);
        if (ui_button(_L("Current"), UI_BUTTON_DEFAULT) && playing)
        {
            s_seek_frame = (int)st.frame;
        };
        ImGui::EndDisabled();
        if (playing)
        {
            char t[64], hint[256];
            videorec_ui_format_time((uint64_t)s_seek_frame, fps, t, sizeof(t));
            g_snprintf(hint, sizeof(hint), _("Frame %d = %s; back via a checkpoint, forward at maximum speed."), s_seek_frame, t);
            ui_form_hint(hint);
        }
        else
        {
            ui_form_hint(_("Available while playing a replay."));
        };
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
        rp_history_section(&st, fps);
#endif
        ui_form_end();
    };

    /* Patička: zkratka okna */
    ui_dialog_footer_begin_keycap(IMGUI_REPLAY_SHORTCUT_WINDOW, _("show or hide"), NULL, 0);
    ui_dialog_footer_end();

    ui_window_end();
}
