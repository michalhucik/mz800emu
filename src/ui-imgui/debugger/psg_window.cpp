/**
 * @file psg_window.cpp
 * @brief Debugger: okno stavu zvukového čipu SN76489 (PSG SN76489 State).
 *
 * Živý pohled na vnitřní stav PSG, obnovovaný každý snímek:
 *  - pruh Latch: zvolený kanál (CS) a kam půjde další datový bajt;
 *  - porovnávací tabulka čtyř kanálů vedle sebe: útlum a úroveň v dB,
 *    dělič tónu, odvozená frekvence a nota, u šumového kanálu typ děliče
 *    a zpětná vazba, v posledním řádku schéma průběhu.
 *
 * MZ-800 má jeden čip (mono), MZ-1500 dva (stereo: levý a pravý); stereo
 * ukazuje dvě tabulky pod sebou. MZ-700 PSG nemá - celé tělo souboru je
 * vyřazené při překladu a funkce okna neexistuje. Stereo se čte
 * z `g_psg_module.stereo`.
 *
 * Data jdou výhradně přes zrcadlové funkce `psg_mirror_*` z
 * `hw-generic/psg/psg.h` (bez vedlejších účinků, bez zámku). Okno nevolá
 * `psg_write_byte()` ani `psg_step()`. Surový bajt čipu zrcadlo nenese,
 * proto okno nemá pás registru.
 *
 * Frekvence tónu (SN76489): f = GDGCLK_REAL_TICKS_PER_SEC / (32 * dělič * GDGCLK2CPU_DIVIDER),
 * tedy takt CPU / (32 * dělič), v Hz skutečného stroje (takty se na sekundy
 * převádějí podle krystalu). Dělič 0 se chová jako 1024, dělič 1 dává
 * v emulátoru stálou úroveň 0,49 plné výchylky (obojí změřeno na HW; viz
 * `psg.c` psg_tone_effective_divider(), psg_instance_step()
 * a AUDIO_LEVEL_HALF_FACTOR).
 *
 * Nota: `12 * log2(f / 440) + 69`, A4 = 69 = 440 Hz.
 *
 * License: GPLv3.
 */

#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "libs/imgui/imgui.h"

#include "i18n.h"

#include "mzarch/mzarch_config.h"

#include "ui-imgui/debugger/chip_window_helpers.h"
#include "ui-imgui/debugger/psg_window.h"
#include "ui-imgui/debugger/psg_wave_draw.h"

#if HAVE_PSG >= 1

extern "C"
{
#include "hw-generic/psg/psg.h"
#include "hw-generic/gdg/gdgclk.h"
#include "emulator/audio_analysis.h" /* sdílený výpočet výšky tónu */

    void imgui_psg_state_window(bool *p_open);
}

#include <math.h>
#include <stdio.h>
#include <string.h>

/** @brief Logická šířka okna PSG SN76489 State (čtyři sloupce kanálů vedle sebe). */
#define PSG_WINDOW_W 720.0f
/** @brief Výška řádku se schématem průběhu v logických px. */
#define PSG_WAVE_ROW_H 40.0f
/** @brief Největší počet čipů (mono 1, stereo 2). */
#define PSG_CHIPS_MAX 2

/* ===================================================================== */
/* Texty výčtů a pomocné výpočty                                         */
/* ===================================================================== */

/**
 * @brief Texty `en_PSG_CHTYPE`.
 *
 * Označené N_() pro extrakci do .pot; překládají se při kreslení.
 */
static const char *const psg_chtype_names[] = {
    N_("TONE"),  /* PSG_CHTYPE_TONE = 0 */
    N_("NOISE"), /* PSG_CHTYPE_NOISE = 1 */
};

/**
 * @brief Texty `en_NOISE_DIV_TYPE`.
 *
 * 0..2 = pevné děliče šumu, 3 = podle děliče tónu kanálu 2.
 */
static const char *const psg_noise_div_type_names[] = {
    N_("DIV /16 (fast)"),
    N_("DIV /32 (mid)"),
    N_("DIV /64 (slow)"),
    N_("DIV from CH2 tone"),
};

/** @brief Texty `en_NOISE_TYPE`. */
static const char *const psg_noise_type_names[] = {
    N_("PERIODIC"),
    N_("WHITE"),
};

/** @brief Jména not v oktávě (rovnoměrně temperované ladění). */
static const char *const midi_note_names[12] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
};

/** @brief Počet položek pole. */
#define PSG_COUNTOF(a) ((unsigned)(sizeof(a) / sizeof((a)[0])))

/**
 * @brief Převede útlum (0..15) na text s hodnotou v dB.
 *
 * SN76489: každý krok je -2 dB, 0 = 0 dB (nejvyšší hlasitost), 15 = výstup
 * vypnutý.
 *
 * @param attn  Hodnota 0..15 (en_ATTENUATOR).
 * @param out   Výstupní buffer.
 * @param sz    Velikost bufferu.
 */
static void format_attn_db(unsigned attn, char *out, size_t sz)
{
    if (attn == 0)
        snprintf(out, sz, "%s", _("0 dB (max)"));
    else if (attn >= 15)
        snprintf(out, sz, "%s", _("silent (off)"));
    else
        snprintf(out, sz, "-%u dB", attn * 2u);
}

/**
 * @brief Frekvence obdélníkového výstupu tónového kanálu.
 *
 * f = GDGCLK_REAL_TICKS_PER_SEC / (32 * dělič * GDGCLK2CPU_DIVIDER), v Hz
 * skutečného stroje: GDGCLK_REAL_TICKS_PER_SEC (krystal) a GDGCLK2CPU_DIVIDER
 * jsou per-arch makra, emulátor běží a hraje podle krystalu (takt CPU MZ-800
 * = 17 734 475 / 5 = 3,5469 MHz, MZ-700 NTSC a MZ-1500 = 14 318 180 / 4
 * = 3,5795 MHz). Dělič 0 se počítá jako 1024, pro dělič 1 vrací 0 (stálá
 * úroveň, žádný tón). Počítá sdílená audio_psg_tone_hz() (audio_analysis.h),
 * stejně jako PSG Audio Scope a souhrn zachyceného zvuku v MCP.
 *
 * @param divider  Desetibitový dělič tónu (0..1023).
 * @return Frekvence v Hz, nebo 0.0 pro stálou úroveň.
 */
static double psg_tone_frequency_hz(unsigned divider)
{
    return audio_psg_tone_hz(divider, GDGCLK_REAL_TICKS_PER_SEC, (unsigned)GDGCLK2CPU_DIVIDER);
}

/**
 * @brief Převede frekvenci na notu s odchylkou v centech a s číslem MIDI.
 *
 * `midi = 12 * log2(f / 440) + 69` (A4 = 69 = 440 Hz). Centy jsou odchylka
 * od nejbližší rovnoměrně temperované noty.
 *
 * @param freq_hz  Frekvence (> 0; jinak výstup "-").
 * @param out      Výstup, tvar "A4 +5c (69.05)".
 * @param sz       Velikost výstupu.
 */
static void format_midi_note(double freq_hz, char *out, size_t sz)
{
    if (freq_hz <= 0.0)
    {
        snprintf(out, sz, "-");
        return;
    }

    double midi = 12.0 * log2(freq_hz / 440.0) + 69.0;
    int nearest = (int)lround(midi);
    int cents = (int)lround((midi - (double)nearest) * 100.0);

    /* MIDI 0 = C-1, MIDI 12 = C0, MIDI 60 = C4, ... */
    int octave = (nearest / 12) - 1;
    int idx = nearest % 12;
    if (idx < 0)
    {
        idx += 12;
        octave -= 1;
    }

    if (cents == 0)
        snprintf(out, sz, "%s%d (%.2f)", midi_note_names[idx], octave, midi);
    else
        snprintf(out, sz, "%s%d %+dc (%.2f)", midi_note_names[idx], octave, cents, midi);
}

/* ===================================================================== */
/* Paměť zvýraznění změn                                                 */
/* ===================================================================== */

/** @brief Paměť zvýraznění změn jednoho čipu. */
struct st_PSG_CHIP_CHG
{
    st_UI_CHANGE latch_cs;                       /**< zvolený kanál */
    st_UI_CHANGE latch_attn;                     /**< cíl dalšího datového bajtu */
    st_UI_CHANGE attn[PSG_CHANNELS_COUNT];       /**< útlum */
    st_UI_CHANGE level[PSG_CHANNELS_COUNT];      /**< úroveň v dB */
    st_UI_CHANGE divider[PSG_CHANNELS_COUNT];    /**< dělič tónu */
    st_UI_CHANGE freq[PSG_CHANNELS_COUNT];       /**< frekvence */
    st_UI_CHANGE note[PSG_CHANNELS_COUNT];       /**< nota */
    st_UI_CHANGE noise_div[PSG_CHANNELS_COUNT];  /**< typ děliče šumu */
    st_UI_CHANGE noise_type[PSG_CHANNELS_COUNT]; /**< zpětná vazba šumu */
};

/**
 * @brief Paměť zvýraznění změn okna.
 *
 * Nuluje se, když se okno minulý snímek nekreslilo (po otevření začíná bez historie).
 */
static st_PSG_CHIP_CHG s_chg[PSG_CHIPS_MAX];

/** @brief Číslo snímku, ve kterém se okno naposledy kreslilo. */
static int s_last_frame = -100;

/* ===================================================================== */
/* Schéma průběhu kanálu                                                 */
/* ===================================================================== */

/**
 * @brief Nakreslí schéma průběhu jednoho kanálu PSG do daného obdélníku (sdílená kresba psg_wave_draw()).
 *
 * Čte jen zrcadlové funkce (bez vedlejších účinků). Kresba je schéma
 * SOUČASNÉHO nastavení čipu, ne záznam zvuku (viz psg_wave_draw.h);
 * průběh barvou akcentu.
 *
 * @param psg  Instance PSG (nesmí být NULL).
 * @param ch   Index kanálu (0..3).
 * @param seed Semínko vzoru šumu (liší se podle čipu a kanálu).
 * @param p0   Levý horní roh plochy.
 * @param p1   Pravý dolní roh plochy.
 */
static void render_channel_waveform(const st_PSG *psg, unsigned ch, unsigned seed, ImVec2 p0, ImVec2 p1)
{
    st_PSG_WAVE_STATE st;
    st.has_data = true;
    st.type = psg_mirror_channel_type(psg, ch);
    st.attn = psg_mirror_channel_attn(psg, ch);
    st.divider = (st.type == PSG_CHTYPE_TONE) ? psg_mirror_channel_tone_divider(psg, ch) : 0u;
    psg_wave_draw(ImGui::GetWindowDrawList(), p0, p1, &st, seed, ui_col(UI_COL_ACCENT));
}

/* ===================================================================== */
/* Jeden čip                                                             */
/* ===================================================================== */

/**
 * @brief Vykreslí stav jednoho čipu: pruh Latch a porovnávací tabulku čtyř kanálů.
 *
 * @param psg     Instance PSG (nesmí být NULL).
 * @param chip    Index čipu (0 nebo 1); určuje ID prvků a semínko vzoru šumu.
 * @param chg     Paměť zvýraznění změn čipu.
 */
static void render_psg_chip(const st_PSG *psg, unsigned chip, st_PSG_CHIP_CHG *chg)
{
    char buf[96];
    ImGui::PushID((int)chip);

    /* pruh Latch */
    {
        const unsigned cs = psg_mirror_latch_cs(psg);
        const unsigned attn_flag = psg_mirror_latch_attn(psg);
        ui_strip_begin();
        snprintf(buf, sizeof(buf), "%u", cs);
        ui_strip_text(_("Latched channel (CS)"), buf, true, UI_STATUS_REC, &chg->latch_cs, cs);
        chip_tooltip(_("Index of the channel (0..3) that receives the next DATA byte."), "psg_mirror_latch_cs()");
        ui_strip_text(_("Next DATA byte targets"), attn_flag ? _("attenuation") : _("tone / noise cfg"), false, UI_STATUS_REC, &chg->latch_attn,
                      attn_flag ? 1u : 0u);
        chip_tooltip(_("Bit 4 of the last LATCH byte: 1 = attenuation, 0 = tone divider (tone channel) or noise configuration (channel 3)."),
                     "psg_mirror_latch_attn()");
        ui_strip_end();
    }

    /* záhlaví sloupců z typu kanálu */
    char head[PSG_CHANNELS_COUNT][48];
    const char *columns[PSG_CHANNELS_COUNT];
    en_PSG_CHTYPE type[PSG_CHANNELS_COUNT];
    unsigned attn[PSG_CHANNELS_COUNT];
    unsigned divider[PSG_CHANNELS_COUNT];
    double freq[PSG_CHANNELS_COUNT];
    for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
    {
        type[ch] = psg_mirror_channel_type(psg, ch);
        attn[ch] = psg_mirror_channel_attn(psg, ch);
        divider[ch] = (type[ch] == PSG_CHTYPE_TONE) ? psg_mirror_channel_tone_divider(psg, ch) : 0u;
        freq[ch] = (type[ch] == PSG_CHTYPE_TONE) ? psg_tone_frequency_hz(divider[ch]) : 0.0;
        snprintf(head[ch], sizeof(head[ch]), "CH %u %s", ch, _(psg_chtype_names[type[ch] == PSG_CHTYPE_TONE ? PSG_CHTYPE_TONE : PSG_CHTYPE_NOISE]));
        columns[ch] = head[ch];
    }

    if (ui_cmp_table_begin("psg_channels", columns, PSG_CHANNELS_COUNT))
    {
        ui_cmp_row(_("Attenuation"));
        chip_tooltip(_("4-bit volume: 0 = maximum (0 dB), each step is -2 dB, 15 = silent (channel off)."), "psg_mirror_channel_attn()");
        for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
        {
            snprintf(buf, sizeof(buf), "%u", attn[ch]);
            ui_cmp_cell_text(buf, false, &chg->attn[ch], attn[ch]);
        }

        ui_cmp_row(_("Level"));
        chip_tooltip(_("4-bit volume: 0 = maximum (0 dB), each step is -2 dB, 15 = silent (channel off)."), NULL);
        for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
        {
            format_attn_db(attn[ch], buf, sizeof(buf));
            ui_cmp_cell_text(buf, attn[ch] >= 15, &chg->level[ch], attn[ch]);
        }

        ui_cmp_row(_("Divider"));
        chip_tooltip(_("10-bit value 0..1023. f_out = CPU_CLOCK / (32 * divider). 0 behaves as 1024, 1 gives a constant level (no tone)."),
                     "psg_mirror_channel_tone_divider()");
        for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
        {
            if (type[ch] == PSG_CHTYPE_TONE) ui_cmp_cell_hexdec(divider[ch], 3, &chg->divider[ch]);
            else ui_cmp_cell_text("-", true, NULL, 0);
        }

        ui_cmp_row(_("Frequency"));
        {
            /* hodiny CPU této sestavy z krystalu (gdgclk.h), ne natvrdo */
            char tip[192];
            snprintf(tip, sizeof(tip), _("CPU_CLOCK / (32 * divider). CPU clock: %.4f MHz (crystal %.6f MHz / %u)."),
                     (double)GDGCLK_REAL_TICKS_PER_SEC / (double)GDGCLK2CPU_DIVIDER / 1e6,
                     (double)GDGCLK_REAL_TICKS_PER_SEC / 1e6, (unsigned)GDGCLK2CPU_DIVIDER);
            chip_tooltip(tip, "audio_psg_tone_hz()");
        }
        for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
        {
            if (type[ch] != PSG_CHTYPE_TONE)
            {
                ui_cmp_cell_text("-", true, NULL, 0);
                continue;
            }
            if (freq[ch] <= 0.0) snprintf(buf, sizeof(buf), "%s", _("DC (no oscillation)"));
            else if (freq[ch] >= 1000.0) snprintf(buf, sizeof(buf), "%.3f kHz", freq[ch] / 1000.0);
            else snprintf(buf, sizeof(buf), "%.2f Hz", freq[ch]);
            ui_cmp_cell_text(buf, freq[ch] <= 0.0, &chg->freq[ch], divider[ch]);
        }

        ui_cmp_row(C_("psg", "Note")); /* nota, ne poznámka: jiný překlad než obecné "Note" */
        chip_tooltip(_("12 * log2(f / 440) + 69. A4 = 440 Hz = 69. Cents = deviation from equal temperament."), NULL);
        for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
        {
            if (type[ch] != PSG_CHTYPE_TONE || freq[ch] <= 0.0)
            {
                ui_cmp_cell_text("-", true, NULL, 0);
                continue;
            }
            format_midi_note(freq[ch], buf, sizeof(buf));
            ui_cmp_cell_text(buf, false, &chg->note[ch], divider[ch]);
        }

        ui_cmp_row(_("Noise divider"));
        chip_tooltip(_("0..2 = fixed shift rates, 3 = one shift per tone period of channel 2."), "psg_mirror_channel_noise_div_type()");
        for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
        {
            if (type[ch] != PSG_CHTYPE_NOISE)
            {
                ui_cmp_cell_text("-", true, NULL, 0);
                continue;
            }
            const unsigned v = (unsigned)psg_mirror_channel_noise_div_type(psg, ch);
            ui_cmp_cell_text(v < PSG_COUNTOF(psg_noise_div_type_names) ? _(psg_noise_div_type_names[v]) : "???", false, &chg->noise_div[ch], v);
        }

        ui_cmp_row(_("Noise feedback"));
        chip_tooltip(_("PERIODIC = feedback from the top LFSR bit only, WHITE = XOR feedback (wider spectrum)."), "psg_mirror_channel_noise_type()");
        for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
        {
            if (type[ch] != PSG_CHTYPE_NOISE)
            {
                ui_cmp_cell_text("-", true, NULL, 0);
                continue;
            }
            const unsigned v = (unsigned)psg_mirror_channel_noise_type(psg, ch);
            ui_cmp_cell_text(v < PSG_COUNTOF(psg_noise_type_names) ? _(psg_noise_type_names[v]) : "???", false, &chg->noise_type[ch], v);
        }

        ui_cmp_row_ex(_("Waveform"), PSG_WAVE_ROW_H);
        chip_tooltip(_("Oscilloscope view: TONE = square wave (4 periods fixed), NOISE = pseudo-random pattern. Amplitude scaled by attenuation."),
                     NULL);
        for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
        {
            ImVec2 mn, mx;
            if (!ui_cmp_cell_custom(&mn, &mx)) continue;
            const float inset = floorf(ui_px(4.0f));
            render_channel_waveform(psg, ch, 0x9E3779B1u * (chip * 4u + ch + 1u), ImVec2(mn.x, mn.y + inset), ImVec2(mx.x, mx.y - inset));
        }

        ui_cmp_table_end();
    }
    ImGui::PopID();
}

/* ===================================================================== */
/* Okno                                                                  */
/* ===================================================================== */

/**
 * @brief Okno PSG SN76489 State: pruh Latch a tabulka kanálů; ve stereu pro levý i pravý čip.
 *
 * Okno má pevnou šířku PSG_WINDOW_W a výšku podle obsahu. Funkce existuje
 * jen v buildech s `HAVE_PSG >= 1` (MZ-800, MZ-1500).
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_psg_state_window(bool *p_open)
{
    const st_UI_WINDOW_SPEC win_spec = { _("PSG SN76489 State###PSGState"), "PSGState", PSG_WINDOW_W, 0.0f, PSG_WINDOW_W, 0.0f,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();
        if (ui_change_frame_gap(&s_last_frame)) memset(s_chg, 0, sizeof(s_chg));

        /* MZ-1500 má stereo vždy, MZ-800 podle nastavení; MZ-700 se sem nedostane (soubor je vyřazený) */
        if (g_psg_module.stereo)
        {
            ui_chip_section(_("Left (chip 0)"));
            render_psg_chip(&g_psg_module.psg[0], 0, &s_chg[0]);
            ui_gap(UI_GROUP_GAP);
            ui_chip_section(_("Right (chip 1)"));
            render_psg_chip(&g_psg_module.psg[1], 1, &s_chg[1]);
        }
        else
        {
            render_psg_chip(&g_psg_module.psg[0], 0, &s_chg[0]);
        }

        if (do_close) *p_open = false;
    }
    ui_window_end();
}

#endif /* HAVE_PSG >= 1 */
