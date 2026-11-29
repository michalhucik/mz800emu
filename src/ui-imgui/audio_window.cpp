/**
 * @file   audio_window.cpp
 * @brief  Okno Audio Mixer: hlavní hlasitost poslechu a ztlumení, hlasitosti kanálů, ukazatele úrovní a výstupní propust.
 *
 * Formulář ze sdílených prvků (ui_form.h, ui_widgets.h), bez patičky;
 * změny platí hned.
 *
 * Oddíl Output má posuvník Master volume a přepínací tlačítko ztlumení
 * s ikonou reproduktoru: stejné veličiny zvukového rozhraní jako tab Sound
 * overlay menu (iface_audio_set_mute(), iface_audio_set_master_gain()).
 * Násobí hotový mix těsně před zvukovým zařízením, hlasitosti kanálů ani
 * záznam nemění; ztlumení se neukládá. Master volume má rozsah 0 až 200 %
 * se značkou na 100 %: tažení myší se u 100 % přichytí a dvojklik vrátí 100 %.
 * Oddíl Channels má na řádek kanálu posuvník hlasitosti a ukazatel úrovně
 * (g_iface_audio.gain[], level[]); počet kanálů je podle stroje (1, 5 nebo
 * 9). Řádek All channels zapíše všem kanálům stejnou hlasitost a vedle má
 * ukazatel celkové úrovně (total_level, špička výstupu před hlavní
 * hlasitostí a ztlumením). Ukazatele ukazují špičku: kanál hrající naplno
 * s hlasitostí 0 dB rozsvítí všechny segmenty. Pod nimi je volba věrné
 * výstupní propusti (jen na stroji, který ji má).
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"
#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <stdio.h>
#include <glib.h>
#include <math.h>
#include <string.h>

// Lokalizace
#include "i18n.h"

#include "iface/iface_audio.h"

extern "C"
{
    void imgui_audio(bool *p_open);
};

#if HAVE_PSG == 0
/* MZ-700: pouze CTC0, zadny PSG */
static const char *channel_names_ctc_only[] = {
    N_("CTC0")
};
#endif
#if HAVE_PSG >= 1
/* Mono PSG (MZ-800 nativne, MZ-1500 nikdy) */
static const char *channel_names_mono[] = {
    N_("CTC0"), N_("PSG tone1"), N_("PSG tone2"), N_("PSG tone3"), N_("PSG noise")
};
#endif
#if HAVE_PSG == 2
/* Stereo (MZ-1500 nativne, MZ-800 pres allow_psg1) */
static const char *channel_names_stereo[] = {
    N_("CTC0"),
    N_("PSG0 tone1"), N_("PSG0 tone2"), N_("PSG0 tone3"), N_("PSG0 noise"),
    N_("PSG1 tone1"), N_("PSG1 tone2"), N_("PSG1 tone3"), N_("PSG1 noise")
};
#endif

/**
 * @brief Tabulka jmen kanálů (anglická msgid) pro současný stroj a stav PSG.
 * @return Pole o get_num_channels() položkách.
 */
static inline const char **get_channel_names(void) {
#if HAVE_PSG == 0
    return channel_names_ctc_only;
#elif HAVE_PSG == 2
    /* Runtime rozhodnuti: MZ-1500 vzdy stereo, MZ-800 dle allow_psg1 */
    return g_psg_module.stereo ? channel_names_stereo : channel_names_mono;
#else
    return channel_names_mono;
#endif
}

/**
 * @brief Počet zvukových kanálů současného stroje (1, 5 nebo 9).
 * @return Počet kanálů; nejvýš AUDIO_SRC_CHANNELS_COUNT.
 */
static inline int get_num_channels(void) {
#if HAVE_PSG == 2
    /* Runtime: 5 kanalu (CTC0 + PSG0) nebo 9 kanalu (+ PSG1) */
    return g_psg_module.stereo ? 9 : 5;
#else
    return AUDIO_SRC_CHANNELS_COUNT;
#endif
}

/** @brief Výchozí šířka okna v logických px (delší překlad ji zvětší). */
#define AUDIO_WIN_W 520.0f
/** @brief Odhad výšky okna v logických px pro první umístění (okno má velikost podle obsahu). */
#define AUDIO_WIN_H 400.0f
/** @brief Nejmenší hlasitost kanálu na posuvníku [dB]. */
#define AUDIO_GAIN_MIN_DB (-60.0f)
/** @brief Podíl šířky ukazatele úrovně, od kterého segmenty svítí jantarově (horní tři šestnáctiny, dřív červené diody). */
#define AUDIO_METER_WARN_FROM (13.0f / 16.0f)

/** @brief Největší hodnota posuvníku Master volume v procentech (AUDIO_MASTER_GAIN_MAX). */
static const float MASTER_PERCENT_MAX = AUDIO_MASTER_GAIN_MAX * 100.0f;
/** @brief Šířka pásma kolem 100 %, ve kterém se tažení posuvníku Master volume myší přichytí na 100 % [procenta]. */
static const float MASTER_DETENT_PERCENT = 4.0f;

/**
 * @brief Nejvyšší současná hlasitost ze všech kanálů.
 * @return Hlasitost v dB, nejméně -60.
 */
float get_max_channel_db()
{
    int num_channels = get_num_channels();
    float maxGain = AUDIO_GAIN_MIN_DB; // Nejnižší hodnota dB
    for (int i = 0; i < num_channels; i++)
    {
        float dbGain = 20.0f * log10(g_iface_audio.gain[i] + 0.0001f);
        if (dbGain > maxGain)
        {
            maxGain = dbGain;
        }
    }
    return maxGain;
}

/**
 * @brief Šířka pole hodnoty, do které se vejdou hodnoty všech posuvníků okna.
 *
 * Posuvníky okna mají různé formáty (procenta, decibely); se společnou
 * šířkou pole hodnoty mají drážky i pole společné hrany.
 *
 * @param db_fmt Přeložený formát hlasitosti kanálu.
 * @return Šířka v pixelech.
 */
static float audio_value_box_width(const char *db_fmt)
{
    char text[48];
    UiMonoFontScope mono;
    snprintf(text, sizeof(text), "%.0f %%", (double)MASTER_PERCENT_MAX);
    float w = ImGui::CalcTextSize(text).x;
    snprintf(text, sizeof(text), db_fmt, (double)AUDIO_GAIN_MIN_DB);
    w = ImMax(w, ImGui::CalcTextSize(text).x);
    return ceilf(w) + 2.0f * ui_px(UI_CONTROL_PAD_X);
}

/**
 * @brief Vykreslí okno Audio Mixer.
 *
 * Změny se uplatní hned: ztlumení a Master volume přes zvukové rozhraní
 * (iface_audio_set_mute(), iface_audio_set_master_gain(); stav čte každý
 * snímek, takže souhlasí s tabem Sound overlay menu), posuvníky kanálů
 * zápisem g_iface_audio.gain[], propust přes iface_audio_set_output_filter().
 * Posuvník All channels přepíše hlasitosti všech kanálů jednou hodnotou; jeho
 * poloha se po otevření okna sama neobnovuje podle kanálů (výchozí hodnotu
 * bere jen při prvním vykreslení v běhu programu). Dvojklik na Master volume
 * nastaví 100 % a drží je do puštění tlačítka myši. Esc při fokusu okno zavře.
 *
 * Úrovně (g_iface_audio.level[], total_level) a hlasitosti čte přímo ze
 * struktury zvukového rozhraní, stejně jako dřívější podoba okna.
 *
 * @param p_open Příznak zobrazení okna; false = nic se nekreslí. Zavření okna ho shodí.
 * @pre UI vlákno, mezi ImGui::NewFrame() a ImGui::Render(); p_open není NULL.
 */
void imgui_audio(bool *p_open)
{
    if (!*p_open)
        return;

    // Runtime výběr názvů kanálů a jejich počtu podle stavu PSG modulu
    const char **names = get_channel_names();
    int num_channels = get_num_channels();

    /* přeložené popisky řádků: Master volume, kanály, All channels */
    const char *labels[AUDIO_SRC_CHANNELS_COUNT + 2];
    int label_count = 0;
    const char *label_master = labels[label_count++] = _("Master volume");
    const char *label_all = labels[label_count++] = _("All channels");
    for (int i = 0; i < num_channels && label_count < (int)G_N_ELEMENTS(labels); i++) labels[label_count++] = _(names[i]);

    const char *db_fmt = _("%.1f dB");
    const float box_w = audio_value_box_width(db_fmt);
    const float gap = ui_px(UI_ROW_GAP);
    /* vpravo od posuvníku: ukazatel úrovně (u Master volume přepínač ztlumení) */
    const float side_w = ui_px(UI_METER_DEFAULT_W);
    const float control_px = ui_px(UI_SLIDER_TRACK_MIN_W) * 3.0f + 2.0f * ui_px(UI_SLIDER_KNOB_R) + ui_px(UI_SLIDER_VALUE_GAP) + box_w + gap + side_w;
    const float win_w = ui_form_fit_window_width(AUDIO_WIN_W, labels, label_count, control_px);

    const st_UI_WINDOW_SPEC win_spec = { _("Audio Mixer"), "Audio Mixer##Audio Mixer", win_w, AUDIO_WIN_H, win_w, 0.0f,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    ui_window_begin(&win_spec, p_open);

    // Správná inicializace globálního slideru podle nejvyšší aktuální hlasitosti
    static float globalDbGain = get_max_channel_db();

    if (ui_form_begin("audio_mixer", labels, label_count))
    {
        const float slider_w = ui_form_control_width() - gap - side_w;

        /* Výstup: hlavní hlasitost poslechu a ztlumení (stejné veličiny jako tab Sound overlay menu) */
        ui_form_section(_("Output"));
        ui_form_row(label_master);
        float masterPercent = floorf(iface_audio_get_master_gain() * 100.0f + 0.5f);
        ImGui::SetNextItemWidth(slider_w);
        ui_slider_set_next_value_width(box_w);
        /* tažení myší se u 100 % přichytí (klávesnice krokuje volně); dvojklik vrátí 100 % */
        if (ui_slider_float_mark("##master", &masterPercent, 0.0f, MASTER_PERCENT_MAX, "%.0f %%", 100.0f, 100.0f, MASTER_DETENT_PERCENT))
        {
            iface_audio_set_master_gain(masterPercent / 100.0f);
        }
        {
            char tip[512];
            g_snprintf(tip, sizeof(tip), "%s\n%s", _("Listening volume of the whole mix. The channel volumes and recordings are not affected."),
                       _("The range is 0 to 200 %; values above 100 amplify the sound. Double-click to reset to 100."));
            ui_tooltip(tip);
        }
        ImGui::SameLine(0.0f, gap);
        bool mute = iface_audio_get_mute();
        if (ui_icon_toggle("##mute", ICON_LC_VOLUME_2, ICON_LC_VOLUME_X, &mute,
                           _("Silences the sound output; the volumes are kept. Not saved: the emulator always starts unmuted.")))
        {
            iface_audio_set_mute(mute);
        }

        /* Kanály: posuvník hlasitosti a ukazatel úrovně na řádek */
        ui_form_section(_("Channels"));
        for (int i = 0; i < num_channels; i++)
        {
            ImGui::PushID(i);
            ui_form_row(_(names[i]));
            float dbGain = 20.0f * log10(g_iface_audio.gain[i] + 0.0001f);
            ImGui::SetNextItemWidth(slider_w);
            ui_slider_set_next_value_width(box_w);
            if (ui_slider_float("##gain", &dbGain, AUDIO_GAIN_MIN_DB, 0.0f, db_fmt, UI_SLIDER_NO_RESET))
            {
                g_iface_audio.gain[i] = powf(10.0f, dbGain / 20.0f);
            }
            ImGui::SameLine(0.0f, gap);
            /* špička kanálu: kanál naplno s hlasitostí 0 dB rozsvítí všechny segmenty */
            ui_level_meter("##level", g_iface_audio.level[i], AUDIO_METER_WARN_FROM, UI_METER_DEFAULT_W);
            ImGui::PopID();
        }

        /* Všechny kanály najednou; vedle úroveň mixu */
        ui_form_section(NULL);
        ui_form_row(label_all);
        ImGui::SetNextItemWidth(slider_w);
        ui_slider_set_next_value_width(box_w);
        if (ui_slider_float("##global", &globalDbGain, AUDIO_GAIN_MIN_DB, 0.0f, db_fmt, UI_SLIDER_NO_RESET))
        {
            float globalGain = powf(10.0f, globalDbGain / 20.0f);
            for (int i = 0; i < num_channels; i++)
            {
                g_iface_audio.gain[i] = globalGain;
            }
        }
        ui_tooltip(_("All channels: sets every channel to the same volume."));
        ImGui::SameLine(0.0f, gap);
        /* špička výstupu za omezovačem, před hlavní hlasitostí a ztlumením */
        ui_level_meter("##mix_level", g_iface_audio.total_level, AUDIO_METER_WARN_FROM, UI_METER_DEFAULT_W);
        ui_tooltip(_("Level of the mix before the master volume and mute."));

#if AUDIO_HAVE_OUTPUT_FILTER
        /* Věrná výstupní propust (INI [AUDIO] output_filter); přepnutí platí hned.
         * Samostatný MZ-700 propust nemá, volba se tam nenabízí. */
        ui_form_row_wide();
        bool output_filter = iface_audio_output_filter_enabled();
        if (ui_checkbox(_L("Hardware output filter"), &output_filter))
        {
            iface_audio_set_output_filter(output_filter);
        }
        ui_tooltip(_("Low-pass filter of the real MZ-800 audio output (346 Hz). Off = the previous, brighter sound."));
#endif /* AUDIO_HAVE_OUTPUT_FILTER */

        ui_form_end();
    }

    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        *p_open = false;
    };

    ui_window_end();
}
