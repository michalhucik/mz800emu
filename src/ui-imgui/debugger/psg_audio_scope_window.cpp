/**
 * @file psg_audio_scope_window.cpp
 * @brief Debugger: okno PSG Audio Scope - slyšitelný výstup PSG SN76489 (pásy kanálů, piano roll, export, logy).
 *
 * Sourozenec okna PSG State (psg_window.cpp, okamžitý stav čipu). Audio
 * Scope sleduje výstup v čase:
 *
 *  - Sběr: psg_audio_scope_tick() volá hlavní okno každý snímek UI (i se
 *    zavřeným oknem, v pauze emulace nic): přečte zrcadla `psg_mirror_*`
 *    (bez vedlejších účinků), uloží vzorek do ringu kanálu (600 vzorků,
 *    jeden na snímek UI) a detektor not zapíše přechody ticho / hraje,
 *    změnu výšky tónu a typu kanálu do záznamu not (1024 not na kanál).
 *    Výška tónu: f = GDGCLK_REAL_TICKS_PER_SEC / (32 * dělič * GDGCLK2CPU_DIVIDER) ->
 *    MIDI 0..127 a centy (audio_analysis.h); šum má pitch -1. Velocity
 *    round(127 * (1 - útlum / 15)). Časová osa je pxCLK
 *    (gdg_get_total_ticks()), nezávislá na snímkové frekvenci okna.
 *  - Okno (krok 12b redesignu): rám ui_window_begin() s Esc a globálními
 *    zkratkami; lišta Export MIDI..., Export CSV..., Tempo BPM, vpravo
 *    Clear... (se záznamem not s dotazem); vnitřní oblast se sbalovacími
 *    oddíly čipů (popisek kanálu, pás průběhu ze sdílené kresby
 *    psg_wave_draw() jako v PSG State, pás obálky) a piano rollu (rozsah,
 *    legenda, pruhy not, pruh šumu, bublina noty jen nad oknem); pevně dole
 *    oddíl LOGS (zaškrtávátko, kontrolka, soubor, velikost a řádky každého
 *    logu, složka s tlačítkem "otevřít") a stavový řádek (sběr nebo
 *    výsledek exportu, doba záznamu, počet not). Výšky pásů a piano rollu
 *    se počítají z výšky vnitřní oblasti (psg_scope_layout()).
 *  - Export: CSV (`time_s,channel,chip,pitch_midi,note_name,duration_s,
 *    velocity,cents,attn_changes`, `%.3f` přes g_ascii_formatd()) a MIDI
 *    (Standard MIDI File typ 1, 480 PPQN, stopa tempa a stopa na kanál,
 *    tóny Program Change 80 Square Lead, šum na bicím kanálu 9 notou 38).
 *    Souborové dialogy přes ui_file_dialog_display(); výsledek zeleně ve
 *    stavovém řádku, chyba (otevření, zápis, zavření) v modálu.
 *  - Logy (offline analýza, TSV v pracovním adresáři): Log samples (vzorek
 *    na snímek UI a kanál, asi 100 MB/h), Log events (přechody detektoru)
 *    a Log writes (každý zápis do PSG z jádra, psg_write_log_*()). Píší
 *    podle zaškrtávátka i se zavřeným oknem (rozhodnutí D12 bod 9);
 *    selhání otevření souboru log vypne a ukáže modál.
 *  - Volby v INI [PSG_SCOPE_UI]: tempo MIDI a rozsah piano rollu.
 *
 * Arch guard: tělo `#if HAVE_PSG >= 1` (MZ-700 PSG nemá; tam jen prázdné
 * imgui_psg_audio_scope_window_cfg_init()).
 *
 * License: GPLv3.
 */

#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "libs/imgui/imgui.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "ui-imgui/overlay/res/IconsLucide.h"

#include "i18n.h"

#include "mzarch/mzarch_config.h"

#include "ui-imgui/debugger/psg_audio_scope_window.h"
#include "ui-imgui/open_folder.h"

#if HAVE_PSG >= 1

#include <SDL3/SDL.h>
#include "ui-imgui/debugger/psg_wave_draw.h"
#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgroot.h"

extern "C"
{
#include "hw-generic/psg/psg.h"
#include "hw-generic/gdg/gdgclk.h"
#include "hw-generic/gdg/gdg.h"  /* gdg_get_total_ticks() - reálná pxCLK timebase */
#include "emulator/emulator.h"   /* EMULATOR_TEST_PAUSED - gate samplingu v pauze */
#include "emulator/audio_analysis.h" /* sdílený výpočet výšky tónu a not (i MCP souhrn zvuku) */

    void imgui_psg_audio_scope_window(bool *p_open);
    void psg_audio_scope_tick(void);
    unsigned psg_audio_scope_total_notes(void);
}

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <algorithm>
#include <vector>

#include <glib.h>
#include <glib/gstdio.h>

/* ===================================================================== */
/* Ring buffer per (chip, channel)                                        */
/* ===================================================================== */

/**
 * @brief Počet vzorků v ring bufferu per (chip, channel).
 *
 * Vzorek se bere jednou za snímek UI (psg_audio_scope_tick() z hlavní
 * smyčky okna), v pauze emulace žádný. 600 vzorků je tedy 600 snímků
 * okna: při 60 snímcích za sekundu asi 10 s, při 144 Hz asi 4,2 s; při
 * emulaci rychlejší nebo pomalejší než 100 % neodpovídá stejné době
 * emulovaného času. Obálka (psg_audio_scope_render_envelope()) kreslí
 * vzorky po indexu, ne po čase. Převod na časovou osu by nepomohl: kapacita
 * ringu i vzorkování po snímcích UI zůstávají (vzorkování v emu vlákně by
 * byl zásah do jádra). Volba je kompromis mezi pamětí (8 ringů × 600 × 8 B
 * = ~38 kB total stereo) a délkou viditelné historie.
 */
#define PSG_SCOPE_RING_CAPACITY 600

/**
 * @brief Jeden vzorek PSG stavu pro pozdější analýzu (envelope, note events).
 *
 * Časový údaj `t_frame` je hodnota `gdg_get_total_ticks()` v okamžiku
 * snapshotu - tj. monotónní pxCLK time base (= 17.7345 MHz pro MZ-800).
 * Tato volba zaručuje, že derivace času v sekundách (`t_frame / GDGCLK_REAL_TICKS_PER_SEC`)
 * odpovídá reálnému emu času bez ohledu na frekvenci UI render loopu
 * (60 Hz / 75 Hz / 144 Hz monitor, vsync mode, atd.). Driftu sampling
 * rastr nepřímo ovlivňuje jen rozlišení snapshotů, ne časové známky.
 *
 * Invarianty:
 *  - `attn` v rozsahu 0..15.
 *  - `divider` v rozsahu 0..1023 (10-bit, irelevantní pro NOISE).
 *  - `channel_type` jeden z `en_PSG_CHTYPE` (TONE=0, NOISE=1).
 */
typedef struct st_PSG_SCOPE_SAMPLE
{
    uint64_t t_frame;     /**< pxCLK total ticks v okamžiku snapshotu (gdg timebase). */
    uint16_t divider;     /**< 10-bit tone divider (TONE), nepoužité pro NOISE. */
    uint8_t  attn;        /**< 4-bit attenuation 0..15 (0 = max, 15 = silent). */
    uint8_t  channel_type; /**< Hodnota `en_PSG_CHTYPE` (TONE / NOISE). */
} st_PSG_SCOPE_SAMPLE;

/**
 * @brief Ring buffer per (chip, channel).
 *
 * `head` ukazuje na **další** zápisovou pozici (= modulo arithmetic).
 * Při `count < capacity` se buffer plní, jakmile dosáhne kapacity,
 * nejstarší vzorky se přepisují (oldest dropped). `count` po dosažení
 * kapacity zůstává `PSG_SCOPE_RING_CAPACITY`.
 *
 * Lifetime: globální statické instance v tomto překladu, nealokuje se
 * dynamicky.
 */
typedef struct st_PSG_SCOPE_RING
{
    st_PSG_SCOPE_SAMPLE samples[PSG_SCOPE_RING_CAPACITY];
    unsigned head;   /**< Index dalšího zápisu (0..PSG_SCOPE_RING_CAPACITY-1). */
    unsigned count;  /**< Aktuální naplnění (0..PSG_SCOPE_RING_CAPACITY). */
} st_PSG_SCOPE_RING;

/**
 * @brief Globální ring buffery pro všechny (chip, channel) kombinace.
 *
 * `g_psg_scope[chip][channel]`:
 *  - chip 0 = mono PSG (MZ-800) nebo levý kanál (MZ-1500 stereo),
 *  - chip 1 = pravý kanál (MZ-1500 stereo); pro MZ-800 mono se nepoužívá.
 *
 * V mono režimu se zapisuje jen do `g_psg_scope[0][*]`. Stereo detekce
 * běhěm tick callbacku přes `g_psg_module.stereo`.
 */
static st_PSG_SCOPE_RING g_psg_scope[PSG_MAX_COUNT][PSG_CHANNELS_COUNT];

/**
 * @brief Aktuální pxCLK timestamp (= gdg_get_total_ticks() snapshot).
 *
 * Aktualizuje se v `psg_audio_scope_tick()` z `gdg_get_total_ticks()`. Slouží
 * jako monotonní pxCLK časová známka pro envelope / piano roll renderery a
 * pro derivaci doby v sekundách (`t / GDGCLK_REAL_TICKS_PER_SEC`). Hodnota neroste lineárně
 * (delta mezi po sobě jdoucími tickny ~ GDGCLK_REAL_TICKS_PER_SEC / UI_render_hz).
 * Pauza emulátoru gate-uje update, takže paused interval nepřetváří t_frame.
 *
 * Historický název `frame_counter` zachován kvůli inkrementální refaktorizaci -
 * sémantika se ale změnila z "UI render frame counter" na "pxCLK timestamp".
 */
static uint64_t g_psg_scope_frame_counter = 0;

/**
 * @brief Časová známka (osa `g_psg_scope_frame_counter`) začátku záznamu: první tick nebo Clear.
 *
 * Stavový řádek ukazuje dobu záznamu jako rozdíl `g_psg_scope_frame_counter`
 * a této hodnoty. UINT64_MAX = ještě neproběhl žádný tick. Klesne-li osa
 * (gdg_get_total_ticks() začne znovu), tick začátek posune na novou
 * hodnotu.
 *
 * @invariant Po prvním ticku `g_psg_scope_time_base <= g_psg_scope_frame_counter`.
 */
static uint64_t g_psg_scope_time_base = UINT64_MAX;

/**
 * @brief Push jednoho vzorku do ring bufferu (ring overwrite semantics).
 *
 * Side effect: posune `head` a zvýší `count` (max-clamped na kapacitu).
 *
 * @param r        Ring buffer (NESMÍ být NULL).
 * @param sample   Vzorek k uložení.
 */
static inline void psg_scope_ring_push(st_PSG_SCOPE_RING *r,
                                       const st_PSG_SCOPE_SAMPLE *sample)
{
    r->samples[r->head] = *sample;
    r->head = (r->head + 1u) % PSG_SCOPE_RING_CAPACITY;
    if (r->count < PSG_SCOPE_RING_CAPACITY)
        r->count++;
}

/**
 * @brief Vrátí ukazatel na nejnovější (head-1) vzorek ringu, nebo NULL.
 *
 * @param r  Ring buffer (NESMÍ být NULL).
 * @return Ukazatel na poslední vzorek (vlastní r), nebo NULL pokud
 *         ring prázdný (count == 0).
 */
static inline const st_PSG_SCOPE_SAMPLE *psg_scope_ring_latest(const st_PSG_SCOPE_RING *r)
{
    if (r->count == 0u)
        return NULL;
    unsigned idx = (r->head + PSG_SCOPE_RING_CAPACITY - 1u) % PSG_SCOPE_RING_CAPACITY;
    return &r->samples[idx];
}

/* ===================================================================== */
/* Note event detector (F3) - per-(chip, channel) state machine            */
/* ===================================================================== */

/**
 * @brief Kapacita events ring bufferu per (chip, channel).
 *
 * 1024 not vystačí na cca 10-20 min hudby při tempu 120 BPM @ 4 noty/s.
 * Při překročení = oldest dropped (ring overwrite). Plánovaný F5 export
 * pošle aktuální obsah ringu (= ne všechno co kdy hrálo).
 */
#define PSG_SCOPE_EVENTS_CAPACITY 1024

/**
 * @brief Events ring buffer + state machine per (chip, channel).
 *
 * Drží uzavřené note eventy (`events[]`) i právě probíhající aktivní notu
 * (`active_note`, platná pokud `note_active == true`). State machine v
 * `psg_audio_scope_tick()` určuje přechody:
 *   - `!was_playing && is_playing` → note_on (active_note = new, note_active=true)
 *   - `was_playing && !is_playing` → note_off (push active_note, note_active=false)
 *   - channel type swap během aktivní noty → ukončit + start nová (pokud splňuje is_playing)
 *   - pitch change během aktivní TONE noty (V1.5): pokud nový divider
 *     odpovídá jinému MIDI integer pitch než starý → split (note_off
 *     staré + note_on s novým pitch). Drobný cents drift ve stejném
 *     semitonu se ignoruje. Volume modulation (attn během noty)
 *     se ignoruje - follow-up scope.
 *
 * `is_playing` def: `(attn < 15) AND (divider >= 2)` pro TONE,
 *                   `(attn < 15)` pro NOISE.
 *
 * Lifetime: globální statická instance per (chip, channel), nealokuje se
 * dynamicky.
 *
 * Invarianty:
 *  - `count <= PSG_SCOPE_EVENTS_CAPACITY`
 *  - `head` < kapacita
 *  - `active_note.t_off == 0` dokud není note_off (= ne validní)
 */
typedef struct st_PSG_SCOPE_EVENTS
{
    st_PSG_SCOPE_NOTE_EVENT events[PSG_SCOPE_EVENTS_CAPACITY];
    unsigned                head;          /**< Index dalšího zápisu. */
    unsigned                count;         /**< Aktuální naplnění 0..capacity. */
    bool                    note_active;   /**< true = běží note (čeká note_off). */
    st_PSG_SCOPE_NOTE_EVENT active_note;   /**< Probíhající nota (t_off vyplníme při note_off). */
} st_PSG_SCOPE_EVENTS;

/**
 * @brief Globální events ringy per (chip, channel).
 *
 * V mono režimu se používá jen `g_psg_events[0][*]`. Stereo detekce přes
 * `g_psg_module.stereo` ve stejném sampling tickem jako sample ring.
 */
static st_PSG_SCOPE_EVENTS g_psg_events[PSG_MAX_COUNT][PSG_CHANNELS_COUNT];

/**
 * @brief Push uzavřené noty do events ring bufferu (overwrite oldest).
 *
 * @param ev      Events buffer (NESMÍ být NULL).
 * @param note    Notu k zapsání (kompletně vyplněnou včetně `t_off`).
 */
static inline void psg_events_push(st_PSG_SCOPE_EVENTS *ev,
                                   const st_PSG_SCOPE_NOTE_EVENT *note)
{
    ev->events[ev->head] = *note;
    ev->head = (ev->head + 1u) % PSG_SCOPE_EVENTS_CAPACITY;
    if (ev->count < PSG_SCOPE_EVENTS_CAPACITY)
        ev->count++;
}

/**
 * @brief Frekvence v Hz pro TONE divider.
 *
 * Vzorec: `f = GDGCLK_REAL_TICKS_PER_SEC / (32 * divider * GDGCLK2CPU_DIVIDER)`,
 * ekvivalentní `CPU_CLOCK / (32 * divider)` (standardní SN76489 formule
 * s input clock = CPU clock + interní /16 prescaler + 2x toggle).
 *
 * Divider 0 se počítá jako 1024. Pro `divider == 1` vrací 0 (DC případ,
 * stálá úroveň 0,49 plné výchylky, není to slyšitelná oscilace). `GDGCLK_REAL_TICKS_PER_SEC` a `GDGCLK2CPU_DIVIDER` jsou per-arch
 * makra (krystal, okno ukazuje Hz skutečného stroje): MZ-800 (17 734 475 Hz, /5 → 3,5469 MHz CPU),
 * MZ-700 NTSC a MZ-1500 (14 318 180 Hz, /4 → 3,5795 MHz CPU).
 *
 * Odvození: `PSG_DIVIDER = 16 * GDGCLK2CPU_DIVIDER` GDG ticků mezi
 * `psg_step()` voláními (psg.h), per step se interní timer dekrementuje
 * o 1, toggle output při dosažení 0. Full period = 2 * divider * PSG_DIVIDER
 * GDG ticků → f_out = GDGCLK_REAL_TICKS_PER_SEC / (2 * divider * PSG_DIVIDER)
 * = GDGCLK_REAL_TICKS_PER_SEC / (32 * divider * GDGCLK2CPU_DIVIDER).
 *
 * Počítá sdílená audio_psg_tone_hz() (audio_analysis.h), stejně jako
 * `psg_window.cpp::psg_tone_frequency_hz` a MCP souhrn zachyceného zvuku.
 *
 * @param divider  10-bit hodnota 0..1023.
 * @return Frekvence v Hz, 0 pro DC případ.
 */
static double psg_scope_tone_frequency_hz(unsigned divider)
{
    return audio_psg_tone_hz(divider, GDGCLK_REAL_TICKS_PER_SEC, (unsigned)GDGCLK2CPU_DIVIDER);
}

/**
 * @brief Detekuje, zda kanál právě "hraje" slyšitelný tón.
 *
 * Definice pro state machine: kanál hraje pokud
 *  - `attn < 15` (= attenuator nepuštěný do silent),
 *  - a pro TONE platí `divider != 1` (DC případ = silent; divider 0 = 1024),
 *  - pro NOISE druhá podmínka neplatí (= NOISE generátor hraje vždy
 *    pokud není attn=15).
 *
 * @param s  Vzorek k vyhodnocení.
 * @return true = hraje, false = ticho.
 */
static inline bool psg_sample_is_playing(const st_PSG_SCOPE_SAMPLE *s)
{
    if (s->attn >= 15u)
        return false;
    if ((en_PSG_CHTYPE)s->channel_type == PSG_CHTYPE_TONE && s->divider == 1u)
        return false;
    return true;
}

/**
 * @brief Spočte MIDI pitch (0..127) + cents detune pro daný TONE divider.
 *
 * Postup:
 *   1) frekvence Hz = GDGCLK_REAL_TICKS_PER_SEC / (32 * divider * GDGCLK2CPU_DIVIDER)
 *   2) midi_float = 12 * log2(f/440) + 69
 *   3) nearest MIDI = round(midi_float), cents = round((midi_float - nearest) * 100)
 *   4) clamp MIDI do 0..127, cents do -50..+50
 *
 * Pro `divider == 1` (= DC) by se sem nemělo dostat (volá se jen pokud
 * `psg_sample_is_playing == true`), defenzivně vrací pitch=0, cents=0.
 * Kroky 2-4 dělá sdílená audio_hz_to_midi() (audio_analysis.h).
 *
 * @param divider     10-bit divider 0..1023.
 * @param out_pitch   Out: MIDI pitch 0..127 (NESMÍ být NULL).
 * @param out_cents   Out: cents -50..+50 (NESMÍ být NULL).
 */
static void psg_tone_to_midi(unsigned divider, int *out_pitch, int *out_cents)
{
    (void)audio_hz_to_midi(psg_scope_tone_frequency_hz(divider), out_pitch, out_cents);
}

/**
 * @brief Spustí novou aktivní notu (note_on) podle aktuálního vzorku.
 *
 * Vyplní `ev->active_note` z `cur` a nastaví `ev->note_active = true`.
 * Velocity z attn jako MIDI standard: `v = round(127 * (1 - attn/15))`.
 * Pro NOISE pitch = -1, cents = 0.
 *
 * @param ev    Events struktura kanálu (NESMÍ být NULL).
 * @param cur   Aktuální vzorek (předpoklad: `psg_sample_is_playing(cur) == true`).
 * @param chip  Index chipu.
 * @param ch    Index kanálu.
 */
static void psg_events_note_on(st_PSG_SCOPE_EVENTS *ev,
                               const st_PSG_SCOPE_SAMPLE *cur,
                               unsigned chip, unsigned ch)
{
    st_PSG_SCOPE_NOTE_EVENT *n = &ev->active_note;
    n->t_on = cur->t_frame;
    n->t_off = 0u; /* vyplní note_off */
    if ((en_PSG_CHTYPE)cur->channel_type == PSG_CHTYPE_NOISE)
    {
        n->midi_pitch = -1;
        n->cents_detune = 0;
    }
    else
    {
        psg_tone_to_midi(cur->divider, &n->midi_pitch, &n->cents_detune);
    }
    double v = 127.0 * (1.0 - (double)cur->attn / 15.0);
    int vi = (int)lround(v);
    if (vi < 0)   vi = 0;
    if (vi > 127) vi = 127;
    n->velocity = (uint8_t)vi;
    n->channel  = (uint8_t)ch;
    n->chip     = (uint8_t)chip;
    n->reserved = 0u;

    /* Volume envelope tracking - inicializace na začátku noty.
     * Počáteční attn je implicitně přítomno přes `velocity`, takže
     * `attn_history` zde zůstává prázdná. `attn_last_seen` se použije
     * v `psg_events_append_attn_point` k detekci skutečné změny. */
    n->attn_history_count      = 0u;
    n->attn_history_head       = 0u;
    n->attn_history_overflowed = false;
    n->attn_last_seen          = cur->attn;

    ev->note_active = true;
}

/**
 * @brief Připojí attn change point do aktivní noty (volume envelope tracking).
 *
 * Volá se ze sampling ticku pokud:
 *  - `ev->note_active == true` (= běží nota),
 *  - aktuální `attn` se liší od `active_note.attn_last_seen`,
 *  - a `attn < 15` (= attn=15 je rezervováno pro note_off, ne přidávat
 *    jako envelope point).
 *
 * Při překročení kapacity `PSG_SCOPE_MAX_ATTN_POINTS` se nejstarší point
 * přepíše (ring overwrite) a `attn_history_overflowed` nastavuje true.
 *
 * Side effect: aktualizuje `active_note.attn_last_seen` na nově přidanou
 * hodnotu (= další stejné `attn` v dalším ticku se ignoruje).
 *
 * @param ev    Events struktura kanálu (NESMÍ být NULL, předpoklad: note_active).
 * @param cur   Aktuální vzorek (`t_frame` + `attn` použité).
 */
static void psg_events_append_attn_point(st_PSG_SCOPE_EVENTS *ev,
                                         const st_PSG_SCOPE_SAMPLE *cur)
{
    st_PSG_SCOPE_NOTE_EVENT *n = &ev->active_note;
    st_PSG_SCOPE_ATTN_POINT *p = &n->attn_history[n->attn_history_head];
    p->t_ticks = cur->t_frame;
    p->attn = cur->attn;
    p->reserved[0] = p->reserved[1] = p->reserved[2] = 0u;

    n->attn_history_head = (uint8_t)((n->attn_history_head + 1u) % PSG_SCOPE_MAX_ATTN_POINTS);
    if (n->attn_history_count < (uint8_t)PSG_SCOPE_MAX_ATTN_POINTS)
        n->attn_history_count++;
    else
        n->attn_history_overflowed = true;

    n->attn_last_seen = cur->attn;
}

/**
 * @brief Uzavře právě probíhající notu (note_off), zapíše do ringu.
 *
 * Použije `cur->t_frame` jako `t_off`. Pokud `ev->note_active == false`,
 * je no-op (= defensivní).
 *
 * @param ev   Events struktura kanálu (NESMÍ být NULL).
 * @param cur  Aktuální vzorek (use jen pro `t_frame`).
 */
static void psg_events_note_off(st_PSG_SCOPE_EVENTS *ev,
                                const st_PSG_SCOPE_SAMPLE *cur)
{
    if (!ev->note_active)
        return;
    ev->active_note.t_off = cur->t_frame;
    psg_events_push(ev, &ev->active_note);
    ev->note_active = false;
}

/* TODO: hystereze pokud potřebná - viz README "Note_off threshold".
 * V1 detekuje raw přechod is_playing == false; pokud melodie cyklí
 * attn 14↔15 pro vibrato/tremolo, mohlo by generovat falešné note_off.
 * Případný helper: per-(chip, ch) counter silent_streak, note_off až po
 * N=3 po sobě jdoucích silent vzorcích. */

unsigned psg_audio_scope_total_notes(void)
{
    unsigned sum = 0u;
    for (unsigned chip = 0; chip < PSG_MAX_COUNT; ++chip)
        for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
            sum += g_psg_events[chip][ch].count;
    return sum;
}

/**
 * @brief Vynuluje všechny buffery scope - sample ringy + events + counter.
 *
 * Použito Clear tlačítkem v toolbaru. Reset je úplný:
 *   - sample ring per (chip, channel) -> count=0, head=0
 *   - events ring per (chip, channel) -> count=0, head=0
 *   - aktivní nota se zruší (note_active=false)
 *   - začátek záznamu (`g_psg_scope_time_base`) se posune na aktuální
 *     čas osy, doba záznamu ve stavovém řádku začíná od nuly
 *
 * Časová osa `g_psg_scope_frame_counter` zůstává absolutní (další tick ji
 * stejně přepíše hodnotou gdg_get_total_ticks()); nastaví se na aktuální
 * hodnotu, aby doba záznamu hned po Clear ukazovala nulu.
 * Data jsou pouze v RAM, žádný persistent state se nevyhazuje.
 *
 * Side effects: zápis do globálních `g_psg_scope[][]`, `g_psg_events[][]`,
 * `g_psg_scope_frame_counter`, `g_psg_scope_time_base`. Voláno z UI vlákna.
 */
static void psg_audio_scope_clear_all(void)
{
    for (unsigned chip = 0; chip < PSG_MAX_COUNT; ++chip)
    {
        for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
        {
            g_psg_scope[chip][ch].head  = 0u;
            g_psg_scope[chip][ch].count = 0u;
            g_psg_events[chip][ch].head        = 0u;
            g_psg_events[chip][ch].count       = 0u;
            g_psg_events[chip][ch].note_active = false;
        }
    }
    g_psg_scope_frame_counter = gdg_get_total_ticks ( );
    g_psg_scope_time_base = g_psg_scope_frame_counter;
}

extern "C" void psg_audio_scope_demo_fill ( unsigned per_channel, double span_s )
{
    if ( per_channel > PSG_SCOPE_EVENTS_CAPACITY ) per_channel = PSG_SCOPE_EVENTS_CAPACITY;
    if ( !( span_s > 0.0 ) ) span_s = 10.0;
    /* sekundy na takty stejně jako časová osa okna (PSG_SCOPE_FRAMES_PER_SECOND, krystal) */
    const uint64_t span = (uint64_t) ( span_s * (double) GDGCLK_REAL_TICKS_PER_SEC );
    uint64_t now = gdg_get_total_ticks ( );
    if ( now < span ) now = span;
    g_psg_scope_frame_counter = now;
    if ( g_psg_scope_time_base == UINT64_MAX || g_psg_scope_time_base > now - span )
        g_psg_scope_time_base = now - span;

    const unsigned chip_count = g_psg_module.stereo ? 2u : 1u;
    for ( unsigned chip = 0; chip < PSG_MAX_COUNT; ++chip )
    {
        for ( unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch )
        {
            st_PSG_SCOPE_EVENTS *ev = &g_psg_events[ chip ][ ch ];
            ev->head = 0u;
            ev->count = 0u;
            ev->note_active = false;
            if ( chip >= chip_count || per_channel == 0u ) continue;
            const uint64_t slot = span / per_channel;
            for ( unsigned i = 0; i < per_channel; ++i )
            {
                st_PSG_SCOPE_NOTE_EVENT n;
                memset ( &n, 0, sizeof ( n ) );
                /* kanály mírně posunuté, aby se pruhy nekryly */
                n.t_on = now - span + (uint64_t) i * slot + ( slot / 8u ) * ch;
                n.t_off = n.t_on + ( slot * 6u ) / 10u;
                if ( n.t_off > now ) n.t_off = now;
                if ( ch == 3u )
                {
                    n.midi_pitch = -1;
                }
                else
                {
                    static const int base[ 3 ] = { 72, 60, 48 };
                    static const int step[ 3 ] = { 5, 7, 3 };
                    n.midi_pitch = base[ ch ] + (int) ( ( i * (unsigned) step[ ch ] ) % 12u ) + (int) chip * 2;
                }
                n.cents_detune = ( ch == 3u ) ? 0 : (int) ( i % 7u ) - 3;
                n.velocity = (uint8_t) ( 127u - ( i % 4u ) * 16u );
                n.channel = (uint8_t) ch;
                n.chip = (uint8_t) chip;
                n.attn_last_seen = 2u;
                if ( ( i % 4u ) == 0u )
                {
                    /* každá čtvrtá nota má dvě změny hlasitosti (čárky v pruhu) */
                    for ( unsigned k = 0; k < 2u; ++k )
                    {
                        n.attn_history[ k ].t_ticks = n.t_on + ( n.t_off - n.t_on ) * ( k + 1u ) / 3u;
                        n.attn_history[ k ].attn = (uint8_t) ( 4u + k * 4u );
                    }
                    n.attn_history_count = 2u;
                    n.attn_history_head = 2u;
                }
                psg_events_push ( ev, &n );
            }
        }
    }
}

/* ===================================================================== */
/* Debug log - sample-level + event-level (post-polish offline analysis)  */
/* ===================================================================== */

/**
 * @brief TSV hlavička sample logu.
 *
 * Tab-separated, jeden řádek per (chip, channel, frame). Sloupce:
 *  - frame: pxCLK total ticks (= `g_psg_scope_frame_counter`, gdg timebase)
 *  - t_sec: čas v sekundách (frame / GDGCLK_REAL_TICKS_PER_SEC), `.` decimal separator (locale-safe)
 *  - chip: 0 nebo 1
 *  - channel: 0..3
 *  - attn: 0..15 raw z mirror
 *  - divider: 0..1023 raw z mirror (TONE), 0 pro NOISE
 *  - type: 0=TONE, 1=NOISE (en_PSG_CHTYPE)
 *  - is_playing: 0/1 dle state machine kritéria
 *  - freq_hz: vypočítaná frekvence v Hz (0 pokud silent nebo NOISE)
 *  - midi_pitch: -1 (NOISE/silent) nebo 0..127
 */
#define PSG_LOG_SAMPLES_HEADER \
    "frame\tt_sec\tchip\tchannel\tattn\tdivider\ttype\tis_playing\tfreq_hz\tmidi_pitch\n"

/**
 * @brief TSV hlavička event logu.
 *
 * Tab-separated, jeden řádek per state transition. Sloupce:
 *  - frame, t_sec: stejné jako sample log
 *  - chip, channel: 0..1, 0..3
 *  - event: START / NOTE_ON / NOTE_OFF / TYPE_CHANGE / PITCH_CHANGE / PAUSE / RESUME
 *  - pitch_or_attn: MIDI pitch (NOTE_ON / PITCH_CHANGE TONE), nebo "-" jinak
 *  - divider: divider hodnota (NOTE_ON / PITCH_CHANGE TONE), "-" jinak
 *  - type: 0/1 channel type pro NOTE_ON / PITCH_CHANGE / TYPE_CHANGE, "-" jinak
 *  - notes: volná diagnostická poznámka (cents, velocity, duration,
 *           prev_pitch / new_pitch u PITCH_CHANGE, ...)
 */
#define PSG_LOG_EVENTS_HEADER \
    "frame\tt_sec\tchip\tchannel\tevent\tpitch_or_attn\tdivider\ttype\tnotes\n"

/**
 * @brief Stav debug log subsystému (= UI toggle, file handles, counters).
 *
 * Lazy init: soubor se otevře při prvním enable checkboxu, nový timestamp
 * v názvu se generuje při každé re-enable transition. Při disable se file
 * handle uzavře, ale path se zachová pro tooltip / status display.
 *
 * Lifetime: globální statická instance v překladu, nealokuje se dynamicky.
 *
 * Invarianty:
 *  - `samples_fp != NULL` ⇒ soubor je otevřen pro append text mode
 *  - `samples_enabled == false` ⇒ `samples_fp == NULL` (po disable cleanup)
 *  - stejně pro events
 *  - `*_row_count` se inkrementuje při každém úspěšném zápisu řádku
 *
 * Thread: voláno z UI vlákna (= stejné jako tick()).
 */
typedef struct st_PSG_SCOPE_LOG
{
    bool      samples_enabled;       /**< UI toggle stav. */
    bool      events_enabled;        /**< UI toggle stav. */
    FILE     *samples_fp;            /**< NULL = uzavřeno / ještě neotevřeno. */
    FILE     *events_fp;             /**< NULL = uzavřeno / ještě neotevřeno. */
    char      samples_path[512];     /**< Cesta k aktuálnímu sample logu (UTF-8). */
    char      events_path[512];      /**< Cesta k aktuálnímu event logu (UTF-8). */
    unsigned  samples_row_count;     /**< Počet řádků zapsaných od posledního open. */
    unsigned  events_row_count;      /**< Počet řádků zapsaných od posledního open. */
    bool      was_paused_last_tick;  /**< Detekce pause/resume přechodu pro event log. */
    char      writes_path[512];      /**< Cesta k logu zápisů (Log writes; soubor otevírá jádro, cestu volí okno). */
    bool      error_open;            /**< Modál chyby logu je otevřený (ui_message_modal()). */
    char      error_text[768];       /**< Přeložený text modálu chyby logu: příčina, soubor a systémová chyba. */
} st_PSG_SCOPE_LOG;

/**
 * @brief Globální stav debug log subsystému.
 *
 * Inicializovaný na nuly (= oboje vypnuto, fp=NULL, prázdné path).
 */
static st_PSG_SCOPE_LOG g_psg_log = { false, false, NULL, NULL, "", "", 0u, 0u, false, "", false, "" };

/**
 * @brief Připraví modál chyby logu: soubor nejde vytvořit (otevřít pro zápis).
 *
 * Volá se z ticku (log se otevírá líně při prvním zápisu, i se zavřeným
 * oknem) i z okna (Log writes); modál ukáže okno, až bude otevřené.
 *
 * @param path   Cesta souboru, který se nepodařilo otevřít.
 * @param err_no errno v okamžiku chyby (0 = neznámé).
 * @post g_psg_log.error_open == true, error_text popisuje chybu.
 * @pre UI vlákno.
 */
static void psg_log_report_open_error(const char *path, int err_no)
{
    char file_line[ 600 ];
    snprintf(file_line, sizeof(file_line), _("File: %s"), path);
    char sys_line[ 160 ];
    snprintf(sys_line, sizeof(sys_line), _("System error: %s"), err_no ? g_strerror(err_no) : "-");
    snprintf(g_psg_log.error_text, sizeof(g_psg_log.error_text), "%s\n\n%s\n%s",
             _("Cannot create the log file; the log was turned off."), file_line, sys_line);
    g_psg_log.error_open = true;
}

/**
 * @brief Naformátuje double s `.` decimal separatorem nezávisle na locale.
 *
 * Zabaluje `g_ascii_formatd` z GLib (= ekvivalent F5 CSV exportu). Buffer
 * musí mít kapacitu pro výsledek (typicky 32 B stačí pro %.3f).
 *
 * @param val   Hodnota k formátování.
 * @param buf   Cílový buffer (NESMÍ být NULL).
 * @param sz    Velikost bufferu.
 * @return     `buf` (= chainable do fprintf).
 */
static inline const char *psg_log_format_double(double val, char *buf, size_t sz)
{
    return g_ascii_formatd(buf, (int)sz, "%.3f", val);
}

/**
 * @brief Vygeneruje cestu logu s timestamp suffixem `psg_scope_<kind>_YYYYMMDD_HHMMSS.tsv`.
 *
 * Pracovní adresář = current working directory emulátoru (= stejně jako
 * F5 CSV/MIDI export). Pokud `g_get_current_time` neuspěje nebo formát
 * selže, fallback `<kind>.tsv` bez timestampu.
 *
 * @param kind     Identifikátor podtřídy logu (= "samples" / "events").
 * @param out      Cílový buffer (NESMÍ být NULL).
 * @param out_sz   Velikost bufferu (doporučeno >= 64).
 */
static void psg_log_make_path(const char *kind, char *out, size_t out_sz)
{
    time_t now = time(NULL);
    struct tm tm_buf;
#ifdef _WIN32
    localtime_s(&tm_buf, &now);
#else
    localtime_r(&now, &tm_buf);
#endif
    char ts[32];
    if (strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tm_buf) == 0)
    {
        snprintf(out, out_sz, "psg_scope_%s.tsv", kind);
        return;
    }
    snprintf(out, out_sz, "psg_scope_%s_%s.tsv", kind, ts);
}

/**
 * @brief Lazy open log souboru s headerem.
 *
 * Volá se před prvním write. Pokud je `*fp != NULL`, no-op. Jinak vytvoří
 * cestu přes `psg_log_make_path`, otevře pro write (`"w"`), zapíše TSV
 * header a nastaví `*fp`. Při selhání ponechá `*fp == NULL` a path
 * vyplní pro diagnostiku.
 *
 * @param fp        Cíl - adresa file pointeru (NESMÍ být NULL).
 * @param path      Cíl - cesta (NESMÍ být NULL, kapacita >= 64).
 * @param path_sz   Velikost path bufferu.
 * @param kind      "samples" / "events" - vstup do `psg_log_make_path`.
 * @param header    TSV header string k zapsání (NESMÍ být NULL).
 * @return  true = soubor otevřen a header zapsán; false = open selhal.
 */
static bool psg_log_ensure_open(FILE **fp, char *path, size_t path_sz,
                                const char *kind, const char *header)
{
    if (*fp != NULL)
        return true;
    psg_log_make_path(kind, path, path_sz);
    /* g_fopen je MSYS2/Windows aware (= UTF-8 cesty fungují). */
    *fp = g_fopen(path, "w");
    if (*fp == NULL)
        return false;
    fputs(header, *fp);
    fflush(*fp);
    return true;
}

/**
 * @brief Uzavře log soubor (= disable transition).
 *
 * Pokud `*fp != NULL`, zavolá fclose + nastaví na NULL. Path se nemaže
 * (= zůstává viditelná v UI pro referenci posledního logu). Row count
 * se resetuje, aby další enable začal od nuly.
 *
 * @param fp         Cíl - adresa file pointeru (NESMÍ být NULL).
 * @param row_count  Cíl - row counter (NESMÍ být NULL).
 */
static void psg_log_close(FILE **fp, unsigned *row_count)
{
    if (*fp != NULL)
    {
        fclose(*fp);
        *fp = NULL;
    }
    *row_count = 0u;
}

/**
 * @brief Zapíše jeden řádek do sample logu pro daný (chip, channel) vzorek.
 *
 * No-op pokud `g_psg_log.samples_enabled == false`. Po prvním zápisu
 * v session otevře soubor (lazy). Per řádek volá fflush pro odolnost
 * proti crash emulátoru.
 *
 * Výpočet `is_playing` / `freq_hz` / `midi_pitch` se dělá tady (= ne v
 * `tick()` aby nezatěžovalo no-log hot path). Volá se po naplnění
 * sample struktury, ale NEZÁVISÍ na ring push (= bere data z `s`).
 *
 * @param chip  Index chipu 0..1.
 * @param ch    Index kanálu 0..3.
 * @param s     Vzorek (NESMÍ být NULL).
 */
static void psg_log_write_sample(unsigned chip, unsigned ch,
                                 const st_PSG_SCOPE_SAMPLE *s)
{
    if (!g_psg_log.samples_enabled)
        return;
    if (!psg_log_ensure_open(&g_psg_log.samples_fp,
                             g_psg_log.samples_path,
                             sizeof(g_psg_log.samples_path),
                             "samples",
                             PSG_LOG_SAMPLES_HEADER))
    {
        /* Open selhal - vypni aby se neopakoval try-open per frame. */
        g_psg_log.samples_enabled = false;
        psg_log_report_open_error(g_psg_log.samples_path, errno);
        return;
    }

    bool is_playing = psg_sample_is_playing(s);
    double freq_hz  = 0.0;
    int midi_pitch  = -1;
    if (is_playing && (en_PSG_CHTYPE)s->channel_type == PSG_CHTYPE_TONE)
    {
        freq_hz = psg_scope_tone_frequency_hz(s->divider);
        int cents_unused = 0;
        psg_tone_to_midi(s->divider, &midi_pitch, &cents_unused);
    }

    char t_buf[32], f_buf[32];
    /* t_frame je pxCLK total (gdg ticks); převod na sekundy = / GDGCLK_REAL_TICKS_PER_SEC. */
    psg_log_format_double((double)s->t_frame / (double)GDGCLK_REAL_TICKS_PER_SEC, t_buf, sizeof(t_buf));
    psg_log_format_double(freq_hz, f_buf, sizeof(f_buf));

    fprintf(g_psg_log.samples_fp,
            "%llu\t%s\t%u\t%u\t%u\t%u\t%u\t%u\t%s\t%d\n",
            (unsigned long long)s->t_frame,
            t_buf,
            chip, ch,
            (unsigned)s->attn,
            (unsigned)s->divider,
            (unsigned)s->channel_type,
            (unsigned)(is_playing ? 1u : 0u),
            f_buf,
            midi_pitch);
    fflush(g_psg_log.samples_fp);
    g_psg_log.samples_row_count++;
}

/**
 * @brief Zapíše jeden řádek do event logu.
 *
 * No-op pokud `g_psg_log.events_enabled == false`. Lazy open. Per řádek
 * fflush. Pole `event` je krátký identifikátor (START/NOTE_ON/...), `notes`
 * volná diagnostika.
 *
 * @param frame          Frame counter v okamžiku eventu.
 * @param chip           Index chipu (= 0 pokud globální event jako PAUSE).
 * @param ch             Index kanálu (= 0 pokud globální event jako PAUSE).
 * @param event_name     Krátký identifikátor (= "NOTE_ON", "PAUSE", ...).
 * @param pitch_or_attn  String "-" nebo decimal hodnota (= MIDI pitch).
 * @param divider        String "-" nebo decimal hodnota.
 * @param type           String "-" nebo "0"/"1" (TONE/NOISE).
 * @param notes          Volná diagnostická poznámka (může být "").
 */
static void psg_log_write_event(uint64_t frame, unsigned chip, unsigned ch,
                                const char *event_name,
                                const char *pitch_or_attn,
                                const char *divider,
                                const char *type,
                                const char *notes)
{
    if (!g_psg_log.events_enabled)
        return;
    if (!psg_log_ensure_open(&g_psg_log.events_fp,
                             g_psg_log.events_path,
                             sizeof(g_psg_log.events_path),
                             "events",
                             PSG_LOG_EVENTS_HEADER))
    {
        g_psg_log.events_enabled = false;
        psg_log_report_open_error(g_psg_log.events_path, errno);
        return;
    }

    char t_buf[32];
    /* `frame` je pxCLK total (gdg ticks); převod na sekundy = / GDGCLK_REAL_TICKS_PER_SEC. */
    psg_log_format_double((double)frame / (double)GDGCLK_REAL_TICKS_PER_SEC, t_buf, sizeof(t_buf));

    fprintf(g_psg_log.events_fp,
            "%llu\t%s\t%u\t%u\t%s\t%s\t%s\t%s\t%s\n",
            (unsigned long long)frame,
            t_buf,
            chip, ch,
            event_name,
            pitch_or_attn,
            divider,
            type,
            notes);
    fflush(g_psg_log.events_fp);
    g_psg_log.events_row_count++;
}

/**
 * @brief Emit NOTE_ON event pro právě nastavenou aktivní notu.
 *
 * Volá se hned po `psg_events_note_on`. `ev->active_note` je platná
 * a obsahuje pitch + velocity + cents. Pro NOISE pitch="-" a `notes`
 * obsahuje "NOISE". Pro TONE pitch=MIDI + notes="cents=±N vel=M".
 */
static void psg_log_emit_note_on(const st_PSG_SCOPE_EVENTS *ev,
                                 const st_PSG_SCOPE_SAMPLE *s,
                                 unsigned chip, unsigned ch)
{
    if (!g_psg_log.events_enabled)
        return;
    const st_PSG_SCOPE_NOTE_EVENT *n = &ev->active_note;
    char pitch_buf[16], div_buf[16], type_buf[8], notes_buf[64];
    if (n->midi_pitch < 0)
    {
        snprintf(pitch_buf, sizeof(pitch_buf), "-");
        snprintf(div_buf,   sizeof(div_buf),   "-");
        snprintf(type_buf,  sizeof(type_buf),  "1"); /* NOISE */
        snprintf(notes_buf, sizeof(notes_buf), "NOISE vel=%u", (unsigned)n->velocity);
    }
    else
    {
        snprintf(pitch_buf, sizeof(pitch_buf), "%d", n->midi_pitch);
        snprintf(div_buf,   sizeof(div_buf),   "%u", (unsigned)s->divider);
        snprintf(type_buf,  sizeof(type_buf),  "0"); /* TONE */
        snprintf(notes_buf, sizeof(notes_buf), "cents=%+d vel=%u",
                 n->cents_detune, (unsigned)n->velocity);
    }
    psg_log_write_event(s->t_frame, chip, ch, "NOTE_ON",
                        pitch_buf, div_buf, type_buf, notes_buf);
}

/**
 * @brief Emit NOTE_OFF event pro právě uzavřenou notu.
 *
 * Volá se hned PŘED `psg_events_note_off` (= aby active_note byla ještě
 * platná pro získání t_on a duration). Duration ve frame jednotkách
 * převedeno na sekundy přes / GDGCLK_REAL_TICKS_PER_SEC (pxCLK timebase).
 */
static void psg_log_emit_note_off(const st_PSG_SCOPE_EVENTS *ev,
                                  const st_PSG_SCOPE_SAMPLE *s,
                                  unsigned chip, unsigned ch)
{
    if (!g_psg_log.events_enabled)
        return;
    if (!ev->note_active)
        return;
    char dur_buf[32], notes_buf[64];
    /* t_frame / t_on jsou pxCLK total ticks; sekundy = delta / GDGCLK_REAL_TICKS_PER_SEC. */
    double dur_s = (double)(s->t_frame - ev->active_note.t_on) / (double)GDGCLK_REAL_TICKS_PER_SEC;
    psg_log_format_double(dur_s, dur_buf, sizeof(dur_buf));
    snprintf(notes_buf, sizeof(notes_buf), "dur=%ss", dur_buf);
    psg_log_write_event(s->t_frame, chip, ch, "NOTE_OFF",
                        "-", "-", "-", notes_buf);
}

/**
 * @brief Emit TYPE_CHANGE event při swapu TONE↔NOISE během aktivní noty.
 *
 * Volá se mezi note_off a note_on dvojicí v `tick()` při type_changed
 * větvi. `s->channel_type` = nový typ; předchozí typ z prev sample
 * není dostupný v parametrech, takže notes obsahuje jen nový typ.
 */
static void psg_log_emit_type_change(const st_PSG_SCOPE_SAMPLE *prev,
                                     const st_PSG_SCOPE_SAMPLE *s,
                                     unsigned chip, unsigned ch)
{
    if (!g_psg_log.events_enabled)
        return;
    char type_buf[8], notes_buf[32];
    snprintf(type_buf, sizeof(type_buf), "%u", (unsigned)s->channel_type);
    const char *from = (prev->channel_type == (uint8_t)PSG_CHTYPE_TONE) ? "TONE" : "NOISE";
    const char *to   = (s->channel_type    == (uint8_t)PSG_CHTYPE_TONE) ? "TONE" : "NOISE";
    snprintf(notes_buf, sizeof(notes_buf), "%s->%s", from, to);
    psg_log_write_event(s->t_frame, chip, ch, "TYPE_CHANGE",
                        "-", "-", type_buf, notes_buf);
}

/**
 * @brief Emit PITCH_CHANGE event při změně MIDI integer pitch během noty.
 *
 * Volá se z `tick()` mezi note_off (uzavírá starou notu se starým pitch)
 * a note_on (otevírá novou notu s novým pitch). `notes` obsahuje
 * `prev_pitch=X new_pitch=Y` pro snadnou offline analýzu split bodu.
 *
 * Sloupec `pitch_or_attn` drží **nový** MIDI pitch (= konzistentní s
 * následujícím NOTE_ON), `divider` drží **nový** divider.
 *
 * @param s            Aktuální vzorek s novým dividerem (NESMÍ být NULL).
 * @param chip         Index chipu.
 * @param ch           Index kanálu.
 * @param prev_pitch   Pitch staré (uzavřené) noty 0..127.
 * @param new_pitch    Pitch nové (otevírané) noty 0..127.
 */
static void psg_log_emit_pitch_change(const st_PSG_SCOPE_SAMPLE *s,
                                      unsigned chip, unsigned ch,
                                      int prev_pitch, int new_pitch)
{
    if (!g_psg_log.events_enabled)
        return;
    char pitch_buf[16], div_buf[16], notes_buf[64];
    snprintf(pitch_buf, sizeof(pitch_buf), "%d", new_pitch);
    snprintf(div_buf,   sizeof(div_buf),   "%u", (unsigned)s->divider);
    snprintf(notes_buf, sizeof(notes_buf), "prev_pitch=%d new_pitch=%d",
             prev_pitch, new_pitch);
    psg_log_write_event(s->t_frame, chip, ch, "PITCH_CHANGE",
                        pitch_buf, div_buf, "0", notes_buf);
}

/* ===================================================================== */
/* Sampling tick - UI thread, side-effect free vůči emu                  */
/* ===================================================================== */

void psg_audio_scope_tick(void)
{
    /* Pause/resume detekce pro event log - PŘED early return na pause.
     * Frame counter v okamžiku eventu = aktuální g_psg_scope_frame_counter
     * (= poslední validní non-paused tick). */
    bool is_paused_now = EMULATOR_TEST_PAUSED;
    if (g_psg_log.events_enabled)
    {
        if (!g_psg_log.was_paused_last_tick && is_paused_now)
        {
            psg_log_write_event(g_psg_scope_frame_counter, 0u, 0u,
                                "PAUSE", "-", "-", "-",
                                "emulator paused");
        }
        else if (g_psg_log.was_paused_last_tick && !is_paused_now)
        {
            psg_log_write_event(g_psg_scope_frame_counter, 0u, 0u,
                                "RESUME", "-", "-", "-",
                                "emulator resumed");
        }
    }
    g_psg_log.was_paused_last_tick = is_paused_now;

    /* Pauza emulátoru: neukládáme phantom samples ani neinkrementujeme
     * frame counter. Po unpause sampling pokračuje od kde skončil (= žádný
     * velký delta gap pro existující noty). Pokud byla v okamžiku pauzy
     * aktivní nota, po unpause buď PSG mirror vrátí stejný attn/divider
     * (state machine nic nezmění, nota pokračuje), nebo se změní a nastane
     * note_off + případně new note_on - správné chování pause/resume. */
    if (is_paused_now)
        return;

    /* Stereo detekce - mono = jen psg[0], stereo = psg[0]+psg[1]. */
    unsigned chip_count = g_psg_module.stereo ? 2u : 1u;

    /* Časová známka = aktuální pxCLK total (gdg_get_total_ticks). Hodnota je
     * monotonní a roste ~17.7M tiků/s reálného času emulátoru bez ohledu na
     * UI render frekvenci. Pauza emu je gate-ovaná výše (early return). */
    g_psg_scope_frame_counter = gdg_get_total_ticks ( );
    if ( g_psg_scope_time_base == UINT64_MAX || g_psg_scope_frame_counter < g_psg_scope_time_base )
        g_psg_scope_time_base = g_psg_scope_frame_counter;

    for (unsigned chip = 0; chip < chip_count; ++chip)
    {
        const st_PSG *psg = &g_psg_module.psg[chip];
        for (unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch)
        {
            st_PSG_SCOPE_SAMPLE s;
            s.t_frame      = g_psg_scope_frame_counter;
            s.attn         = (uint8_t)psg_mirror_channel_attn(psg, ch);
            s.channel_type = (uint8_t)psg_mirror_channel_type(psg, ch);
            /* Divider má smysl jen pro TONE; pro NOISE čteme 0 (irelevantní). */
            if ((en_PSG_CHTYPE)s.channel_type == PSG_CHTYPE_TONE)
                s.divider = psg_mirror_channel_tone_divider(psg, ch);
            else
                s.divider = 0u;

            /* State machine F3: porovnání předchozího (latest před pushem)
             * s aktuálním vzorkem. Detekuje přechody silent ↔ playing a
             * channel type swap během aktivní noty. */
            st_PSG_SCOPE_EVENTS *ev = &g_psg_events[chip][ch];
            const st_PSG_SCOPE_SAMPLE *prev = psg_scope_ring_latest(&g_psg_scope[chip][ch]);

            bool was_playing = (prev != NULL) && psg_sample_is_playing(prev);
            bool is_playing  = psg_sample_is_playing(&s);

            /* Channel type swap během aktivní noty (CH3 TONE↔NOISE).
             * Strategie (a) z F3 briefu: ukončit + start nová, pokud nový
             * vzorek splňuje is_playing. */
            bool type_changed = ev->note_active &&
                                prev != NULL &&
                                prev->channel_type != s.channel_type;

            if (type_changed)
            {
                psg_log_emit_type_change(prev, &s, chip, ch);
                psg_log_emit_note_off(ev, &s, chip, ch);
                psg_events_note_off(ev, &s);
                if (is_playing)
                {
                    psg_events_note_on(ev, &s, chip, ch);
                    psg_log_emit_note_on(ev, &s, chip, ch);
                }
            }
            else if (!was_playing && is_playing)
            {
                psg_events_note_on(ev, &s, chip, ch);
                psg_log_emit_note_on(ev, &s, chip, ch);
            }
            else if (was_playing && !is_playing)
            {
                psg_log_emit_note_off(ev, &s, chip, ch);
                psg_events_note_off(ev, &s);
            }
            else if (was_playing && is_playing && ev->note_active)
            {
                /* Pitch change detection (V1.5):
                 * Pokud se divider během TONE noty změní natolik, že
                 * nový MIDI integer pitch je jiný než původní, rozdělíme
                 * notu: note_off staré + note_on s novým pitch. Drobný
                 * cents drift (= stejný integer pitch) ignorujeme - to je
                 * jen vibrato / mikroladění.
                 *
                 * Důvod: chiptune programy (Flappy a podobné) mění
                 * divider mid-note pro melodii bez attn resetu - V1
                 * exportovala 52 s sustained noty namísto reálné melodie.
                 *
                 * Po pitch_change je nota nová, attn_history začíná
                 * znovu. Pokud k pitch_change nedošlo, kontrolujeme
                 * volume envelope change (= attn modulace během noty) a
                 * případně zapisujeme do `attn_history`. */
                bool pitch_changed = false;
                if ((en_PSG_CHTYPE)s.channel_type == PSG_CHTYPE_TONE &&
                    ev->active_note.midi_pitch >= 0)
                {
                    int new_pitch = 0, new_cents = 0;
                    psg_tone_to_midi(s.divider, &new_pitch, &new_cents);
                    if (new_pitch != ev->active_note.midi_pitch)
                    {
                        int prev_pitch = ev->active_note.midi_pitch;
                        psg_log_emit_note_off(ev, &s, chip, ch);
                        psg_events_note_off(ev, &s);
                        psg_log_emit_pitch_change(&s, chip, ch, prev_pitch, new_pitch);
                        psg_events_note_on(ev, &s, chip, ch);
                        psg_log_emit_note_on(ev, &s, chip, ch);
                        pitch_changed = true;
                    }
                }

                /* Volume envelope tracking - zachytí attn modulaci během
                 * běžící noty (vibrato, fade, 1-bit PCM). Filtruje:
                 *  - attn == 15: rezervováno pro note_off, neukládat,
                 *  - stejný attn jako poslední: žádná změna, neukládat. */
                if (!pitch_changed && ev->note_active &&
                    s.attn < 15u &&
                    s.attn != ev->active_note.attn_last_seen)
                {
                    psg_events_append_attn_point(ev, &s);
                }
            }

            psg_scope_ring_push(&g_psg_scope[chip][ch], &s);

            /* Sample-level log - po push (= struktura `s` validní). */
            psg_log_write_sample(chip, ch, &s);
        }
    }
}

/* ===================================================================== */
/* Rozměry okna, barvy kanálů, časová osa                                 */
/* ===================================================================== */

/** @brief Výchozí šířka okna v logických px. */
#define PSG_SCOPE_WIN_W 720.0f
/** @brief Výchozí výška okna (jeden čip) v logických px: pásy čtyř kanálů, piano roll, logy a stavový řádek bez posuvníku. */
#define PSG_SCOPE_WIN_H 860.0f
/** @brief Výchozí výška okna se dvěma čipy (stereo) v logických px. */
#define PSG_SCOPE_WIN_H_STEREO 1000.0f
/** @brief Nejmenší šířka okna v logických px (celá lišta s anglickými popisky). */
#define PSG_SCOPE_WIN_MIN_W 560.0f
/** @brief Nejmenší výška okna v logických px. */
#define PSG_SCOPE_WIN_MIN_H 600.0f
/** @brief Výška sbalovací hlavičky oddílu (čip, piano roll) v logických px. */
#define PSG_SCOPE_SECTION_H 24.0f
/** @brief Mezera mezi popiskem kanálu, pásem průběhu a pásem obálky v logických px. */
#define PSG_SCOPE_STRIP_GAP 2.0f
/** @brief Mezera za kanálem (pod pásem obálky) v logických px. */
#define PSG_SCOPE_CHANNEL_GAP 8.0f
/** @brief Nejmenší výška pásu průběhu v logických px (menší okno roluje). */
#define PSG_SCOPE_WAVE_MIN_H 20.0f
/** @brief Největší výška pásu průběhu v logických px. */
#define PSG_SCOPE_WAVE_MAX_H 96.0f
/** @brief Nejmenší výška pásu obálky v logických px. */
#define PSG_SCOPE_ENV_MIN_H 10.0f
/** @brief Největší výška pásu obálky v logických px. */
#define PSG_SCOPE_ENV_MAX_H 40.0f
/** @brief Podíl výšky pásu průběhu na výšce kanálu (zbytek pás obálky). */
#define PSG_SCOPE_WAVE_SHARE 0.7f
/** @brief Nejmenší výška plochy piano rollu v logických px. */
#define PSG_SCOPE_ROLL_MIN_H 120.0f
/** @brief Největší výška plochy piano rollu v logických px, dokud jsou otevřené pásy kanálů. */
#define PSG_SCOPE_ROLL_MAX_H 360.0f
/** @brief Podíl piano rollu na volné výšce oddílů (zbytek pásy kanálů). */
#define PSG_SCOPE_ROLL_SHARE 0.35f
/** @brief Nejmenší výška pruhu šumu pod piano rollem v logických px (vejde se do něj popisek). */
#define PSG_SCOPE_NOISE_LANE_H 12.0f
/** @brief Strana vzorku barvy v legendě kanálů v logických px. */
#define PSG_SCOPE_SWATCH 10.0f
/** @brief Mezera mezi sloupci řádku logu v logických px. */
#define PSG_SCOPE_LOG_COL_GAP 16.0f
/** @brief Jak dlouho stavový řádek ukazuje výsledek exportu (s). */
#define PSG_SCOPE_STATUS_SHOW_S 5.0
/** @brief Jak často okno znovu zjistí velikost souborů logů a pracovní adresář (s). */
#define PSG_SCOPE_LOG_STAT_S 0.5

/**
 * @brief Časový dělitel pro převod `t_frame` (pxCLK ticks) na sekundy.
 *
 * `t_frame` je hodnota `gdg_get_total_ticks()` (pxCLK, 17,7345 MHz pro
 * MZ-800), dělitel je tedy `GDGCLK_REAL_TICKS_PER_SEC` taktů za sekundu
 * (skutečné takty za sekundu podle krystalu, stejně jako zvukový výstup).
 * Snímková frekvence okna mění jen rozlišení vzorkování, ne časovou
 * známku. Název je historický.
 */
static const double PSG_SCOPE_FRAMES_PER_SECOND = (double) GDGCLK_REAL_TICKS_PER_SEC;

/**
 * @brief Časový rozsah piano rollu (index segmentu a hodnota v INI).
 */
enum
{
    PSG_SCOPE_RANGE_10S = 0, /**< posledních 10 s emulovaného času (výchozí) */
    PSG_SCOPE_RANGE_30S = 1, /**< posledních 30 s */
    PSG_SCOPE_RANGE_ALL = 2, /**< vše, co je v záznamu not */
    PSG_SCOPE_RANGE_COUNT    /**< počet voleb */
};

/** @brief Zvolený časový rozsah piano rollu (PSG_SCOPE_RANGE_*); ukládá se v INI (range). */
static int s_range_idx = PSG_SCOPE_RANGE_10S;

/**
 * @brief Základní barvy kanálů (čip 0; čip 1 je světlejší, psg_scope_channel_color()).
 *
 * Datové barvy (průběh, obálka, pruhy not, legenda), ne tokeny UI: tokeny
 * nesou roli (akcent, stav, nebezpečí) a čtyři rozlišitelné odstíny nemají.
 * CH0 je akcent UI, ostatní podle návrhu okna (concepts/d12-psgscope).
 */
static const ImU32 PSG_SCOPE_CHANNEL_BASE[ PSG_CHANNELS_COUNT ] = {
    UI_COL_ACCENT,                    /* CH0 modrá (akcent UI) */
    IM_COL32 ( 0x3D, 0xB9, 0xCF, 0xFF ), /* CH1 tyrkysová */
    IM_COL32 ( 0xF7, 0x6B, 0x15, 0xFF ), /* CH2 oranžová */
    IM_COL32 ( 0x8E, 0x7C, 0xC3, 0xFF ), /* CH3 (šum) fialová */
};

/**
 * @brief Barva kanálu s průhledností stylu.
 * @param chip  Index čipu (1 = pravý: barva o 40 % zesvětlená k bílé).
 * @param ch    Index kanálu 0..3.
 * @param alpha Krytí 0..1.
 * @return Barva pro ImDrawList (přes ui_col(): zakázaný stav ji zeslabí).
 */
static ImU32 psg_scope_channel_color ( unsigned chip, unsigned ch, float alpha )
{
    ImVec4 c = ImGui::ColorConvertU32ToFloat4 ( PSG_SCOPE_CHANNEL_BASE[ ch & 3u ] );
    if ( chip > 0u )
    {
        c.x += ( 1.0f - c.x ) * 0.4f;
        c.y += ( 1.0f - c.y ) * 0.4f;
        c.z += ( 1.0f - c.z ) * 0.4f;
    }
    c.w = alpha;
    return ui_col ( ImGui::ColorConvertFloat4ToU32 ( c ) );
}

/**
 * @brief Token barvy s jiným krytím.
 * @param token Token UI_COL_*.
 * @param alpha Krytí 0..1.
 * @return Barva pro ImDrawList (přes ui_col()).
 */
static ImU32 psg_scope_token_alpha ( ImU32 token, float alpha )
{
    ImVec4 c = ImGui::ColorConvertU32ToFloat4 ( token );
    c.w = alpha;
    return ui_col ( ImGui::ColorConvertFloat4ToU32 ( c ) );
}

/**
 * @brief Naformátuje MIDI pitch na jméno noty ("C4", "A#4"; -1 = "noise", nad 127 "?").
 *
 * Jména dává sdílená audio_midi_note_name() (standardní MIDI jména, záměrně
 * bez `_()`).
 *
 * @param pitch  MIDI pitch (0..127), -1 = šum.
 * @param buf    Výstup, ASCII ukončený nulou.
 * @param buflen Velikost bufferu (doporučeno >= 8).
 */
static void psg_scope_midi_pitch_to_name ( int pitch, char *buf, size_t buflen )
{
    audio_midi_note_name ( pitch, buf, buflen );
}

/**
 * @brief Počet taktů pxCLK, které pokrývá zvolený rozsah piano rollu.
 * @param range_idx PSG_SCOPE_RANGE_*.
 * @return Délka rozsahu; 0 = neomezený (PSG_SCOPE_RANGE_ALL).
 */
static uint64_t psg_scope_range_frames ( int range_idx )
{
    switch ( range_idx )
    {
    case PSG_SCOPE_RANGE_10S: return (uint64_t) ( PSG_SCOPE_FRAMES_PER_SECOND * 10.0 );
    case PSG_SCOPE_RANGE_30S: return (uint64_t) ( PSG_SCOPE_FRAMES_PER_SECOND * 30.0 );
    default:                  return 0u;
    }
}

/**
 * @brief i-tá uzavřená nota záznamu kanálu v chronologickém pořadí.
 * @param ev Záznam kanálu (nesmí být NULL).
 * @param i  Logický index 0..ev->count-1 (0 = nejstarší).
 * @return Ukazatel do záznamu (platí do dalšího ticku).
 */
static inline const st_PSG_SCOPE_NOTE_EVENT *psg_events_at ( const st_PSG_SCOPE_EVENTS *ev, unsigned i )
{
    unsigned idx = ( ev->head + PSG_SCOPE_EVENTS_CAPACITY - ev->count + i ) % PSG_SCOPE_EVENTS_CAPACITY;
    return &ev->events[ idx ];
}

/**
 * @brief Je v záznamu nějaká nota (uzavřená nebo právě hrající)?
 * @return true = export a dotaz před smazáním mají co dělat.
 */
static bool psg_scope_has_notes ( void )
{
    if ( psg_audio_scope_total_notes ( ) > 0u ) return true;
    for ( unsigned chip = 0; chip < PSG_MAX_COUNT; ++chip )
        for ( unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch )
            if ( g_psg_events[ chip ][ ch ].note_active ) return true;
    return false;
}

/* ===================================================================== */
/* Stav okna jen pro kreslení a testy                                     */
/* ===================================================================== */

/** @brief Oddíl čipu je rozbalený (index čipu). Neukládá se (jako dřív stav sbalovacích hlaviček). */
static bool s_open_chip[ PSG_MAX_COUNT ] = { true, true };
/** @brief Oddíl piano rollu je rozbalený. */
static bool s_open_roll = true;

#ifdef MZTEST_HEADLESS
/** @brief Jen testy: bublina noty se v posledním snímku okna ukázala. */
static bool s_test_tooltip_shown = false;
/** @brief Jen testy: obdélník prvního pruhu noty posledního snímku (x0, y0, x1, y1). */
static float s_test_bar[ 4 ] = { 0.0f, 0.0f, 0.0f, 0.0f };
/** @brief Jen testy: s_test_bar platí. */
static bool s_test_bar_valid = false;
/** @brief Jen testy: co oddíl LOGS ukázal v posledním snímku (složka, soubory, velikosti). */
static st_PSG_SCOPE_TEST_LOGS s_test_logs;
/** @brief Jen testy: modál Export error se v některém snímku od posledního exportu nakreslil. */
static bool s_test_error_shown = false;
/** @brief Jen testy: popisek kanálu ("Channel 3 (NOISE)") naposledy nakreslený oknem, [čip][kanál]. */
static char s_test_channel_label[ PSG_MAX_COUNT ][ PSG_CHANNELS_COUNT ][ 96 ];
#endif

/* ===================================================================== */
/* Sbalovací hlavička oddílu                                              */
/* ===================================================================== */

/**
 * @brief Sbalovací hlavička oddílu: šipka, nadpis verzálkami malým písmem a linka do pravého okraje.
 *
 * Klik kamkoli na hlavičku oddíl sbalí nebo rozbalí. Výška
 * PSG_SCOPE_SECTION_H; pod ukazatelem se šipka a nadpis kreslí hlavní
 * barvou, jinak vedlejší.
 *
 * @param id      ID prvku (s "##").
 * @param caption Přeložený nadpis.
 * @param open    Stav oddílu; klik ho obrátí. Nesmí být NULL.
 * @pre Uvnitř okna.
 */
static void psg_scope_section ( const char *id, const char *caption, bool *open )
{
    const float h = floorf ( ui_px ( PSG_SCOPE_SECTION_H ) );
    const float w = ImGui::GetContentRegionAvail ( ).x;
    const ImVec2 pos = ImGui::GetCursorScreenPos ( );
    if ( ImGui::InvisibleButton ( id, ImVec2 ( w > 1.0f ? w : 1.0f, h ) ) ) *open = !*open;
    const bool hovered = ImGui::IsItemHovered ( );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    const ImU32 col = ui_col ( hovered ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY );
    const float icon = floorf ( ui_px ( 14.0f ) );
    const ImVec2 ip ( pos.x, floorf ( pos.y + ( h - icon ) * 0.5f ) );
    if ( !ui_draw_icon ( dl, ip, icon, *open ? ICON_LC_CHEVRON_DOWN : ICON_LC_CHEVRON_RIGHT, col ) )
        dl->AddText ( ip, col, *open ? "v" : ">" );
    char upper[ 128 ];
    ui_text_upper ( upper, sizeof ( upper ), caption );
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    const float fs = ImGui::GetFontSize ( );
    const float tx = pos.x + icon + floorf ( ui_px ( 6.0f ) );
    dl->AddText ( ImVec2 ( tx, floorf ( pos.y + ( h - fs ) * 0.5f ) ), col, upper );
    const float tw = ImGui::CalcTextSize ( upper ).x;
    ImGui::PopFont ( );
    const float lx = tx + tw + floorf ( ui_px ( 8.0f ) );
    const float ly = floorf ( pos.y + h * 0.5f );
    if ( lx < pos.x + w )
        dl->AddRectFilled ( ImVec2 ( lx, ly ), ImVec2 ( pos.x + w, ly + ui_border_px ( ) ), ui_col ( UI_COL_BORDER ) );
}

/* ===================================================================== */
/* Pásy kanálu: průběh (sdílená kresba s PSG State) a obálka              */
/* ===================================================================== */

/**
 * @brief Vykreslí pás obálky kanálu: útlum posledních vzorků (jeden na snímek okna) jako sloupce.
 *
 * Vzorky jdou chronologicky zleva doprava (nejnovější u pravého okraje);
 * výška sloupce lineárně (15 - útlum) / 15. Je-li vzorků víc než pixelů,
 * sloupec pixelu ukazuje nejhlasitější vzorek (špičky nezmizí). Neúplný
 * ring nechá levou část prázdnou. Svislá čára vpravo (UI_COL_AMBER) značí
 * okamžik "teď". Barva sloupců je barva kanálu s krytím 55 %.
 *
 * @param chip Index čipu.
 * @param ch   Index kanálu.
 * @param id   ID prvku (s "##").
 * @param w    Šířka pásu v px.
 * @param h    Výška pásu v px.
 * @pre Uvnitř okna.
 */
static void psg_scope_render_envelope ( unsigned chip, unsigned ch, const char *id, float w, float h )
{
    const st_PSG_SCOPE_RING *r = &g_psg_scope[ chip ][ ch ];
    ImGui::InvisibleButton ( id, ImVec2 ( w, h ) );
    const ImVec2 p0 = ImGui::GetItemRectMin ( );
    const ImVec2 p1 = ImGui::GetItemRectMax ( );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    const float rounding = ui_px ( 2.0f );
    dl->AddRectFilled ( p0, p1, ui_col ( UI_COL_PANEL ), rounding );
    dl->AddRect ( p0, p1, ui_col ( UI_COL_BORDER ), rounding, ui_border_px ( ));

    if ( r->count == 0u )
    {
        ImGui::PushFont ( NULL, UI_BIT_CAPTION_FONT );
        dl->AddText ( ImVec2 ( p0.x + floorf ( ui_px ( 6.0f ) ), p0.y + ui_px ( 1.0f ) ), ui_col ( UI_COL_MUTED ), _( "no data" ) );
        ImGui::PopFont ( );
        return;
    }

    const ImU32 fill_col = psg_scope_channel_color ( chip, ch, 0.55f );
    const float inner_w = ( p1.x - p0.x ) - 2.0f; /* 1 px okraj na každé straně */
    const float bar_max = ( p1.y - p0.y ) - 2.0f;
    if ( inner_w < 1.0f || bar_max < 1.0f ) return;
    const float base_y = p1.y - 1.0f;
    const unsigned cap = PSG_SCOPE_RING_CAPACITY;
    const unsigned start = ( r->head + cap - r->count ) % cap;
    const unsigned valid_from = cap - r->count;
    const float slot_w = inner_w / (float) cap;

    if ( slot_w >= 1.0f )
    {
        /* dost místa: sloupec na vzorek */
        for ( unsigned i = 0; i < r->count; ++i )
        {
            const unsigned attn = r->samples[ ( start + i ) % cap ].attn;
            if ( attn >= 15u ) continue;
            const float bar_h = bar_max * ( 15.0f - (float) attn ) / 15.0f;
            const float x = p0.x + 1.0f + (float) ( valid_from + i ) * slot_w;
            float x_end = x + slot_w;
            if ( x_end > p1.x - 1.0f ) x_end = p1.x - 1.0f;
            dl->AddRectFilled ( ImVec2 ( x, base_y - bar_h ), ImVec2 ( x_end, base_y ), fill_col );
        }
    }
    else
    {
        /* víc vzorků než pixelů: sloupec pixelu = nejhlasitější vzorek (nejmenší útlum) */
        const int pixels = (int) inner_w;
        for ( int px = 0; px < pixels; ++px )
        {
            unsigned slot_a = (unsigned) ( (uint64_t) px * cap / (unsigned) pixels );
            unsigned slot_b = (unsigned) ( (uint64_t) ( px + 1 ) * cap / (unsigned) pixels );
            if ( slot_b <= slot_a ) slot_b = slot_a + 1u;
            if ( slot_b <= valid_from ) continue; /* mimo platnou historii */
            const unsigned a = slot_a < valid_from ? valid_from : slot_a;
            const unsigned b = slot_b > cap ? cap : slot_b;
            unsigned best = 15u;
            for ( unsigned slot = a; slot < b; ++slot )
            {
                const unsigned attn = r->samples[ ( start + ( slot - valid_from ) ) % cap ].attn;
                if ( attn < best ) best = attn;
            }
            if ( best >= 15u ) continue;
            const float bar_h = bar_max * ( 15.0f - (float) best ) / 15.0f;
            const float x = p0.x + 1.0f + (float) px;
            dl->AddRectFilled ( ImVec2 ( x, base_y - bar_h ), ImVec2 ( x + 1.0f, base_y ), fill_col );
        }
    }

    const float now_x = p1.x - 1.0f - ui_border_px ( );
    dl->AddLine ( ImVec2 ( now_x, p0.y + 1.0f ), ImVec2 ( now_x, p1.y - 1.0f ), ui_col ( UI_COL_AMBER ), ui_border_px ( ) );
}

/**
 * @brief Vykreslí jeden kanál: popisek, pás průběhu (psg_wave_draw(), jako PSG State) a pás obálky.
 *
 * Průběh je schéma SOUČASNÉHO nastavení kanálu podle nejnovějšího vzorku
 * okna (barva kanálu); bez vzorku "no data". Typ v popisku (TONE / NOISE)
 * bere z nejnovějšího vzorku, bez vzorku z čísla kanálu (kanál 3 = šum).
 *
 * @param chip   Index čipu.
 * @param ch     Index kanálu.
 * @param wave_h Výška pásu průběhu v px.
 * @param env_h  Výška pásu obálky v px.
 * @pre Uvnitř okna, svislá mezera prvků (ItemSpacing.y) 0.
 */
static void psg_scope_render_channel ( unsigned chip, unsigned ch, float wave_h, float env_h )
{
    const st_PSG_SCOPE_SAMPLE *latest = psg_scope_ring_latest ( &g_psg_scope[ chip ][ ch ] );
    /* bez vzorku (po otevření okna, po Clear) rozhoduje číslo kanálu: u SN76489 je kanál 3 šumový
     * a kanály 0 až 2 tónové (psg.c, inicializace typů kanálů) */
    const bool noise = latest ? ( (en_PSG_CHTYPE) latest->channel_type == PSG_CHTYPE_NOISE ) : ( ch == PSG_CHANNEL_3 );
    char label[ 96 ];
    snprintf ( label, sizeof ( label ), _( "Channel %u (%s)" ), ch, noise ? _( "NOISE" ) : _( "TONE" ) );
    ImGui::TextUnformatted ( label );
#ifdef MZTEST_HEADLESS
    g_strlcpy ( s_test_channel_label[ chip ][ ch ], label, sizeof ( s_test_channel_label[ chip ][ ch ] ) );
#endif

    const float gap = floorf ( ui_px ( PSG_SCOPE_STRIP_GAP ) );
    float w = ImGui::GetContentRegionAvail ( ).x;
    if ( w < ui_px ( 46.0f ) ) w = ui_px ( 46.0f );
    ImGui::Dummy ( ImVec2 ( 0.0f, gap ) );

    char id[ 40 ];
    snprintf ( id, sizeof ( id ), "##scope_c%u_ch%u", chip, ch );
    ImGui::InvisibleButton ( id, ImVec2 ( w, wave_h ) );
    st_PSG_WAVE_STATE st;
    st.has_data = ( latest != NULL );
    st.type = noise ? PSG_CHTYPE_NOISE : PSG_CHTYPE_TONE;
    st.attn = latest ? latest->attn : 15u;
    st.divider = latest ? latest->divider : 0u;
    psg_wave_draw ( ImGui::GetWindowDrawList ( ), ImGui::GetItemRectMin ( ), ImGui::GetItemRectMax ( ), &st,
                    0x9E3779B1u * ( chip * 4u + ch + 1u ), psg_scope_channel_color ( chip, ch, 1.0f ) );
    ImGui::Dummy ( ImVec2 ( 0.0f, gap ) );

    snprintf ( id, sizeof ( id ), "##envelope_c%u_ch%u", chip, ch );
    psg_scope_render_envelope ( chip, ch, id, w, env_h );
    ImGui::Dummy ( ImVec2 ( 0.0f, floorf ( ui_px ( PSG_SCOPE_CHANNEL_GAP ) ) ) );
}

/* ===================================================================== */
/* Piano roll                                                             */
/* ===================================================================== */

/**
 * @brief Lišta piano rollu: rozsah (Last 10s / Last 30s / All) a vpravo legenda barev kanálů.
 *
 * Ve stereu má každý vzorek legendy levou půlku v barvě levého čipu
 * a pravou v barvě pravého čipu (bublina to vysvětluje).
 *
 * @post Změna rozsahu se zapíše do s_range_idx a do hodnoty pro INI.
 * @pre Uvnitř okna.
 */
static void psg_scope_render_roll_bar ( void );

/**
 * @brief Vykreslí plochu piano rollu: pruhy not v čase podle výšky tónu, pruh šumu, mřížka, bublina noty.
 *
 * Časová osa: pravý okraj = teď (`g_psg_scope_frame_counter`), levý podle
 * rozsahu (u "All" nejstarší nota). Výška tónu se přizpůsobí notám v rozsahu
 * (±2 půltóny, nejméně 6 půltónů; bez not C3 až C5). Kanál 3 (šum) má
 * vlastní pruh dole rozdělený na 4 řádky podle kanálu. Právě hrající nota
 * sahá do "teď" a má obrys. Noty mimo rozsah se nečtou: z každého záznamu
 * kanálu se projde jen konec od první noty, která do rozsahu zasahuje (noty
 * přibývají v pořadí konce). Bublina noty se ukáže jen, když je myš nad
 * plochou piano rollu v tomto okně (ne skrz jiné okno, nabídku nebo dialog);
 * při překryvu pruhů patří pruhu nakreslenému nahoře (poslednímu).
 *
 * @param roll_h Výška plochy v px.
 * @pre Uvnitř okna.
 */
static void psg_scope_render_piano_roll ( float roll_h )
{
    const unsigned chip_count = g_psg_module.stereo ? 2u : 1u;
    const uint64_t now = g_psg_scope_frame_counter;
    const uint64_t range_frames = psg_scope_range_frames ( s_range_idx );

    /* časový rozsah */
    uint64_t t_min;
    uint64_t t_max = now;
    if ( range_frames == 0u )
    {
        uint64_t oldest = now;
        bool has_any = false;
        for ( unsigned chip = 0; chip < chip_count; ++chip )
            for ( unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch )
            {
                const st_PSG_SCOPE_EVENTS *ev = &g_psg_events[ chip ][ ch ];
                if ( ev->count > 0u && psg_events_at ( ev, 0 )->t_on < oldest )
                {
                    oldest = psg_events_at ( ev, 0 )->t_on;
                    has_any = true;
                }
                if ( ev->note_active && ev->active_note.t_on < oldest )
                {
                    oldest = ev->active_note.t_on;
                    has_any = true;
                }
            }
        const uint64_t ten_s = (uint64_t) ( PSG_SCOPE_FRAMES_PER_SECOND * 10.0 );
        if ( !has_any ) oldest = ( now > ten_s ) ? ( now - ten_s ) : 0u;
        t_min = oldest;
    }
    else
    {
        t_min = ( now > range_frames ) ? ( now - range_frames ) : 0u;
    }
    if ( t_max <= t_min ) t_max = t_min + 1u;
    const double total_frames = (double) ( t_max - t_min );

    /* V247: z každého záznamu jen konec od první noty, která do rozsahu zasahuje (t_off >= t_min) */
    unsigned first[ PSG_MAX_COUNT ][ PSG_CHANNELS_COUNT ];
    int pitch_min = 127, pitch_max = 0;
    bool found_tone = false;
    for ( unsigned chip = 0; chip < chip_count; ++chip )
        for ( unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch )
        {
            const st_PSG_SCOPE_EVENTS *ev = &g_psg_events[ chip ][ ch ];
            unsigned i = ev->count;
            while ( i > 0u && psg_events_at ( ev, i - 1u )->t_off >= t_min ) --i;
            first[ chip ][ ch ] = i;
            for ( unsigned k = i; k < ev->count; ++k )
            {
                const int p = psg_events_at ( ev, k )->midi_pitch;
                if ( p < 0 ) continue;
                if ( p < pitch_min ) pitch_min = p;
                if ( p > pitch_max ) pitch_max = p;
                found_tone = true;
            }
            if ( ev->note_active && ev->active_note.midi_pitch >= 0 )
            {
                const int p = ev->active_note.midi_pitch;
                if ( p < pitch_min ) pitch_min = p;
                if ( p > pitch_max ) pitch_max = p;
                found_tone = true;
            }
        }
    if ( !found_tone )
    {
        pitch_min = 48; /* C3 */
        pitch_max = 72; /* C5 */
    }
    else
    {
        pitch_min -= 2;
        pitch_max += 2;
        if ( pitch_min < 0 ) pitch_min = 0;
        if ( pitch_max > 127 ) pitch_max = 127;
        if ( pitch_max - pitch_min < 6 ) pitch_max = pitch_min + 6;
    }

    /* plocha */
    float avail_w = ImGui::GetContentRegionAvail ( ).x;
    if ( avail_w < ui_px ( 69.0f ) ) avail_w = ui_px ( 69.0f );
    ImGui::InvisibleButton ( "##psg_scope_roll", ImVec2 ( avail_w, roll_h ) );
    const bool roll_hovered = ImGui::IsItemHovered ( );
    ui_test_mark ( "psg.roll" );
    const ImVec2 p0 = ImGui::GetItemRectMin ( );
    const ImVec2 p1 = ImGui::GetItemRectMax ( );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    const float rounding = ui_px ( 4.0f );
    dl->AddRectFilled ( p0, p1, ui_col ( UI_COL_PANEL ), rounding );
    dl->AddRect ( p0, p1, ui_col ( UI_COL_BORDER ), rounding, ui_border_px ( ));

    if ( !psg_scope_has_notes ( ) )
    {
        const char *msg = _( "No notes recorded yet. Play some audio to populate the piano roll." );
        const float wrap = ( p1.x - p0.x ) - 2.0f * ui_px ( UI_GROUP_GAP );
        const ImVec2 ts = ImGui::CalcTextSize ( msg, NULL, false, wrap );
        dl->AddText ( NULL, 0.0f, ImVec2 ( floorf ( p0.x + ( p1.x - p0.x - ts.x ) * 0.5f ), floorf ( p0.y + ( p1.y - p0.y - ts.y ) * 0.5f ) ),
                      ui_col ( UI_COL_TEXT_SECONDARY ), msg, NULL, wrap );
        return;
    }

    /* popisky oktáv a pruhu šumu: neproporcionální malé písmo */
    ImGui::PushFont ( ui_font_mono ( ), UI_FONT_SMALL );
    const float fs = ImGui::GetFontSize ( );
    float label_w = ImGui::CalcTextSize ( "C-1" ).x;
    const char *noise_label = C_( "piano roll", "NS" ); /* krátké označení pruhu šumu vlevo dole */
    const float nw = ImGui::CalcTextSize ( noise_label ).x;
    if ( nw > label_w ) label_w = nw;
    const float pad = floorf ( ui_px ( 4.0f ) );
    const float plot_x0 = p0.x + pad + label_w + pad;
    const float plot_x1 = p1.x - 1.0f;
    const float plot_y0 = p0.y + 1.0f;
    const float plot_y1 = p1.y - 1.0f;
    float lane_h = floorf ( ui_px ( PSG_SCOPE_NOISE_LANE_H ) );
    if ( lane_h < ceilf ( fs ) + 2.0f ) lane_h = ceilf ( fs ) + 2.0f;
    float pitch_y1 = plot_y1 - lane_h;
    if ( pitch_y1 < plot_y0 + 2.0f ) pitch_y1 = plot_y0 + 2.0f;
    const int pitch_rows = pitch_max - pitch_min + 1;
    float row_h = ( pitch_y1 - plot_y0 ) / (float) pitch_rows;
    if ( row_h < 1.0f ) row_h = 1.0f;
    /* V244: řádek kanálu v pruhu šumu nejméně 1 px i při malém měřítku */
    float sub_h = floorf ( ( plot_y1 - pitch_y1 - 1.0f ) / 4.0f );
    if ( sub_h < 1.0f ) sub_h = 1.0f;

    const ImU32 col_label = ui_col ( UI_COL_TEXT_SECONDARY );
    const ImU32 col_grid = ui_col ( UI_COL_RAISED );
    const ImU32 col_oct = ui_col ( UI_COL_BORDER );
    const float line_w = ui_border_px ( );

    for ( int p = pitch_min; p <= pitch_max; ++p )
    {
        const float y = floorf ( plot_y0 + (float) ( pitch_max - p ) * row_h );
        if ( p % 12 == 0 ) /* C */
        {
            dl->AddLine ( ImVec2 ( plot_x0, y ), ImVec2 ( plot_x1, y ), col_oct, line_w );
            char label[ 16 ];
            snprintf ( label, sizeof ( label ), "C%d", p / 12 - 1 );
            float ly = floorf ( y - fs * 0.5f );
            if ( ly < p0.y + 1.0f ) ly = p0.y + 1.0f;
            dl->AddText ( ImVec2 ( p0.x + pad, ly ), col_label, label );
        }
        else if ( p % 12 == 5 ) /* F: vedlejší mřížka */
        {
            dl->AddLine ( ImVec2 ( plot_x0, y ), ImVec2 ( plot_x1, y ), col_grid, line_w );
        }
    }
    dl->AddLine ( ImVec2 ( plot_x0, pitch_y1 ), ImVec2 ( plot_x1, pitch_y1 ), ui_col ( UI_COL_BORDER_STRONG ), line_w );
    dl->AddText ( ImVec2 ( p0.x + pad, floorf ( pitch_y1 + ( plot_y1 - pitch_y1 - fs ) * 0.5f ) ), col_label, noise_label );
    ImGui::PopFont ( );

    /* svislá mřížka po 1, 5 nebo 10 s od "teď" zpět */
    {
        const double total_s = total_frames / PSG_SCOPE_FRAMES_PER_SECOND;
        double step_s = 5.0;
        if ( total_s > 60.0 ) step_s = 10.0;
        else if ( total_s < 12.0 ) step_s = 1.0;
        int n_lines = (int) ( total_s / step_s );
        if ( n_lines > 60 ) n_lines = 60;
        for ( int i = 1; i <= n_lines; ++i )
        {
            const double frac = 1.0 - (double) i * step_s / total_s;
            if ( frac <= 0.0 || frac >= 1.0 ) continue;
            const float x = floorf ( plot_x0 + (float) ( frac * ( plot_x1 - plot_x0 ) ) );
            dl->AddLine ( ImVec2 ( x, plot_y0 ), ImVec2 ( x, plot_y1 ), col_grid, line_w );
        }
    }

    /* pruhy not */
    const ImVec2 mp = ImGui::GetMousePos ( );
    const st_PSG_SCOPE_NOTE_EVENT *hover_note = NULL;
    bool hover_active = false;
    const ImU32 col_outline = ui_col ( UI_COL_TEXT );
    const ImU32 col_tick = psg_scope_token_alpha ( UI_COL_TEXT, 0.7f );
    const float plot_w = plot_x1 - plot_x0;
    dl->PushClipRect ( ImVec2 ( plot_x0, plot_y0 ), ImVec2 ( plot_x1, plot_y1 ), true );
    for ( unsigned chip = 0; chip < chip_count; ++chip )
    {
        for ( unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch )
        {
            const st_PSG_SCOPE_EVENTS *ev = &g_psg_events[ chip ][ ch ];
            const ImU32 col = psg_scope_channel_color ( chip, ch, 0.9f );
            const unsigned n_total = ev->count + ( ev->note_active ? 1u : 0u );
            for ( unsigned k = first[ chip ][ ch ]; k < n_total; ++k )
            {
                const bool active = ( k == ev->count );
                const st_PSG_SCOPE_NOTE_EVENT *n = active ? &ev->active_note : psg_events_at ( ev, k );
                const uint64_t t_off = active ? t_max : n->t_off;
                if ( t_off < t_min || n->t_on > t_max ) continue;
                const uint64_t a = n->t_on < t_min ? t_min : n->t_on;
                const uint64_t b = t_off > t_max ? t_max : t_off;
                const float x0 = plot_x0 + (float) ( (double) ( a - t_min ) / total_frames * plot_w );
                float x1 = plot_x0 + (float) ( (double) ( b - t_min ) / total_frames * plot_w );
                if ( x1 < x0 + 1.0f ) x1 = x0 + 1.0f;
                float y0, y1;
                if ( n->midi_pitch < 0 )
                {
                    y0 = pitch_y1 + 1.0f + sub_h * (float) ch;
                    y1 = y0 + ( sub_h > 1.0f ? sub_h - 1.0f : 1.0f );
                }
                else
                {
                    if ( n->midi_pitch < pitch_min || n->midi_pitch > pitch_max ) continue;
                    y0 = plot_y0 + (float) ( pitch_max - n->midi_pitch ) * row_h;
                    y1 = y0 + ( row_h >= 3.0f ? row_h - 1.0f : row_h );
                }
                dl->AddRectFilled ( ImVec2 ( x0, y0 ), ImVec2 ( x1, y1 ), col );
                if ( active ) dl->AddRect ( ImVec2 ( x0, y0 ), ImVec2 ( x1, y1 ), col_outline, 0.0f, 1.0f);
                /* čárky změn hlasitosti; u hrající noty proti poslední změně (konec ještě není) */
                if ( n->attn_history_count > 0u && x1 - x0 >= 2.0f )
                {
                    uint64_t span_off = n->t_off;
                    if ( span_off <= n->t_on )
                    {
                        const uint8_t last = (uint8_t) ( ( n->attn_history_head + PSG_SCOPE_MAX_ATTN_POINTS - 1u ) % PSG_SCOPE_MAX_ATTN_POINTS );
                        span_off = n->attn_history[ last ].t_ticks;
                        if ( span_off <= n->t_on ) span_off = n->t_on + 1u;
                    }
                    const double span = (double) ( span_off - n->t_on );
                    for ( unsigned i = 0; i < n->attn_history_count; ++i )
                    {
                        const st_PSG_SCOPE_ATTN_POINT *pt = &n->attn_history[ i ];
                        if ( pt->t_ticks < n->t_on || pt->t_ticks > span_off ) continue;
                        const float tx = x0 + (float) ( (double) ( pt->t_ticks - n->t_on ) / span ) * ( x1 - x0 );
                        dl->AddLine ( ImVec2 ( tx, y0 ), ImVec2 ( tx, y1 ), col_tick, 1.0f );
                    }
                }
#ifdef MZTEST_HEADLESS
                if ( !s_test_bar_valid )
                {
                    s_test_bar[ 0 ] = x0; s_test_bar[ 1 ] = y0; s_test_bar[ 2 ] = x1; s_test_bar[ 3 ] = y1;
                    s_test_bar_valid = true;
                }
#endif
                if ( roll_hovered && mp.x >= x0 && mp.x <= x1 && mp.y >= y0 && mp.y <= y1 )
                {
                    hover_note = n;
                    hover_active = active;
                }
            }
        }
    }
    dl->PopClipRect ( );

    /* "teď": pravý okraj */
    dl->AddLine ( ImVec2 ( plot_x1 - 1.0f, plot_y0 ), ImVec2 ( plot_x1 - 1.0f, plot_y1 ), ui_col ( UI_COL_AMBER ), line_w );

    if ( hover_note )
    {
        const st_PSG_SCOPE_NOTE_EVENT *n = hover_note;
        char lines[ 6 ][ 128 ];
        int nl = 0;
        snprintf ( lines[ nl++ ], sizeof ( lines[ 0 ] ), _( "Channel %u, chip %u" ), (unsigned) n->channel, (unsigned) n->chip );
        if ( n->midi_pitch < 0 )
        {
            snprintf ( lines[ nl++ ], sizeof ( lines[ 0 ] ), "%s", _( "Pitch: Noise" ) );
        }
        else
        {
            char name[ 8 ];
            psg_scope_midi_pitch_to_name ( n->midi_pitch, name, sizeof ( name ) );
            snprintf ( lines[ nl++ ], sizeof ( lines[ 0 ] ), _( "Pitch: %s (MIDI %d), %+d cents" ), name, n->midi_pitch, n->cents_detune );
        }
        const uint64_t t_off = hover_active ? now : n->t_off;
        const double dur_s = (double) ( t_off > n->t_on ? t_off - n->t_on : 0u ) / PSG_SCOPE_FRAMES_PER_SECOND;
        snprintf ( lines[ nl++ ], sizeof ( lines[ 0 ] ), _( "Duration: %.3f s" ), dur_s );
        snprintf ( lines[ nl++ ], sizeof ( lines[ 0 ] ), _( "Velocity: %u" ), (unsigned) n->velocity );
        if ( n->attn_history_count > 0u )
        {
            unsigned a_min = 15u, a_max = 0u;
            for ( unsigned i = 0; i < n->attn_history_count; ++i )
            {
                if ( n->attn_history[ i ].attn < a_min ) a_min = n->attn_history[ i ].attn;
                if ( n->attn_history[ i ].attn > a_max ) a_max = n->attn_history[ i ].attn;
            }
            snprintf ( lines[ nl++ ], sizeof ( lines[ 0 ] ), _( "Volume changes: %u (attenuation %u to %u)" ),
                       (unsigned) n->attn_history_count, a_min, a_max );
            if ( n->attn_history_overflowed )
                snprintf ( lines[ nl - 1 ] + strlen ( lines[ nl - 1 ] ), sizeof ( lines[ 0 ] ) - strlen ( lines[ nl - 1 ] ), " (%s)",
                           _( "overflowed" ) );
        }
        if ( hover_active ) snprintf ( lines[ nl++ ], sizeof ( lines[ 0 ] ), "(%s)", _( "active" ) );
        char text[ 6 * 130 ];
        text[ 0 ] = 0;
        for ( int i = 0; i < nl; ++i )
        {
            if ( i ) g_strlcat ( text, "\n", sizeof ( text ) );
            g_strlcat ( text, lines[ i ], sizeof ( text ) );
        }
        ui_tooltip_show (text );
#ifdef MZTEST_HEADLESS
        s_test_tooltip_shown = true;
#endif
    }
}

/* ===================================================================== */
/* F5 - MIDI + CSV export                                                 */
/* ===================================================================== */

/**
 * @brief Krok zápisu souboru exportu, ve kterém export selhal.
 */
typedef enum en_PSG_EXPORT_STAGE
{
    PSG_EXPORT_STAGE_NONE  = 0, /**< Bez chyby. */
    PSG_EXPORT_STAGE_OPEN  = 1, /**< Soubor nejde otevřít (vytvořit) pro zápis. */
    PSG_EXPORT_STAGE_WRITE = 2, /**< Zápis dat selhal (soubor může zůstat neúplný). */
    PSG_EXPORT_STAGE_CLOSE = 3, /**< Zavření souboru selhalo (data nemusí být celá na disku). */
} en_PSG_EXPORT_STAGE;

#ifdef MZTEST_HEADLESS
/** @brief Jen testy: krok, ve kterém export napodobí chybu (en_PSG_EXPORT_STAGE; NONE = žádná). */
static int s_psg_export_test_fail = PSG_EXPORT_STAGE_NONE;
/** @brief Jen testy: má export v kroku @p stage napodobit chybu? */
#define PSG_EXPORT_TEST_FAIL( stage ) ( s_psg_export_test_fail == ( stage ) )
#else
/** @brief Mimo testy export chybu nikdy nenapodobuje. */
#define PSG_EXPORT_TEST_FAIL( stage ) ( false )
#endif

/**
 * @brief Výsledek chyby zápisu souboru exportu: krok a systémová chyba.
 */
typedef struct st_PSG_EXPORT_ERROR
{
    en_PSG_EXPORT_STAGE stage; /**< Krok, ve kterém export selhal (NONE = bez chyby). */
    int err_no;                /**< errno v okamžiku chyby (0 = neznámé). */
} st_PSG_EXPORT_ERROR;

/**
 * @brief Zaznamená chybu exportu v daném kroku i s aktuálním errno.
 * @param err   Výstup (nesmí být NULL).
 * @param stage Krok, ve kterém zápis selhal.
 * @post err->stage == stage; err->err_no = errno (napodobená chyba testu errno nemá: EIO).
 */
static void psg_export_error_set ( st_PSG_EXPORT_ERROR *err, en_PSG_EXPORT_STAGE stage )
{
    err->stage = stage;
    err->err_no = errno;
    if ( PSG_EXPORT_TEST_FAIL ( stage ) ) err->err_no = EIO;
}

/**
 * @brief Persistentní stav exportního subsystému (F5).
 *
 * UI thread only - dialog open flagy, výsledek posledního exportu,
 * konfigurace tempa pro MIDI export. Tempo persistuje mezi otevřeními
 * dialogu (= uživatel nemusí přenastavovat při každém exportu).
 *
 * @invariant `tempo_bpm` v rozsahu 40..300 (UI input clamp).
 * @invariant `err_text` a `status` jsou ukončené nulou.
 */
struct st_PSG_SCOPE_EXPORT_STATE
{
    bool  csv_dialog_open;       /**< IGFD CSV save dialog je otevřený. */
    bool  midi_dialog_open;      /**< IGFD MIDI save dialog je otevřený. */
    int   tempo_bpm;             /**< MIDI tempo (BPM), 40..300, default 120. */
    bool  error_open;            /**< Modál Export error je otevřený (ui_message_modal()). */
    char  err_text[ 768 ];       /**< Přeložený text modálu: příčina, prázdný řádek, soubor a systémová chyba. */
    char  status[ 300 ];         /**< Přeložená hláška úspěchu posledního exportu do stavového řádku ("" = žádná). */
    double status_until;         /**< Čas ImGui (s), do kdy stavový řádek hlášku úspěchu ukazuje (5 s od exportu). */
    bool  confirm_clear;         /**< Dotaz před smazáním záznamu (Clear...) je otevřený (ui_confirm_modal()). */
};

/**
 * @brief Globální instance export state.
 *
 * Default: dialogy zavřené, tempo 120 BPM, žádná chyba ani hláška.
 * UI thread only.
 */
static st_PSG_SCOPE_EXPORT_STATE g_psg_export = {
    false, false, 120, false, { 0 }, { 0 }, 0.0, false
};

/**
 * @brief Reprezentace jedné note události pro export (closed + active).
 *
 * Sjednocuje uzavřené noty z `g_psg_events[*][*].events[]` a případně
 * aktivní notu (`active_note` pokud `note_active == true`). Aktivní nota
 * dostane `t_off = g_psg_scope_frame_counter` (= virtuálně uzavřená v
 * okamžiku exportu).
 *
 * Lifetime: dočasná struktura naplněná `psg_scope_collect_notes`, žádný
 * pointer dovnitř `g_psg_events`.
 */
struct st_PSG_SCOPE_EXPORT_NOTE
{
    uint64_t t_on;        /**< Frame counter note_on. */
    uint64_t t_off;       /**< Frame counter note_off (synthetic pro aktivní). */
    int      midi_pitch;  /**< 0..127 nebo -1 pro NOISE. */
    int      cents_detune;/**< -50..+50 pro TONE, 0 pro NOISE. */
    uint8_t  velocity;    /**< 0..127. */
    uint8_t  channel;     /**< 0..3. */
    uint8_t  chip;        /**< 0..1. */

    /* Volume envelope - kopie attn_history seřazená chronologicky od oldest
     * k newest (= ne raw ring s wrap). attn_overflowed signalizuje že došlo
     * k drop nejstarších pointů (= UI tooltip + případný export marker). */
    st_PSG_SCOPE_ATTN_POINT attn_history[PSG_SCOPE_MAX_ATTN_POINTS];
    uint8_t                 attn_history_count;
    bool                    attn_overflowed;
};

/**
 * @brief Linearizuje ring `attn_history` ze zdrojové noty do export struktury.
 *
 * Ring `n->attn_history` má `head` jako index next-write; oldest valid
 * point je při `count < CAP` na indexu 0 a `head == count`, jinak na
 * indexu `head` (= těsně po wrap). Funkce zkopíruje pointy v
 * chronologickém pořadí (oldest first) do `dst`.
 *
 * @param n             Zdrojová nota (NESMÍ být NULL).
 * @param dst           Cíl - export note (NESMÍ být NULL).
 */
static void psg_scope_linearize_attn_history(const st_PSG_SCOPE_NOTE_EVENT *n,
                                             st_PSG_SCOPE_EXPORT_NOTE *dst)
{
    dst->attn_history_count = n->attn_history_count;
    dst->attn_overflowed    = n->attn_history_overflowed;
    if (n->attn_history_count == 0u)
        return;

    unsigned start;
    if (n->attn_history_count < PSG_SCOPE_MAX_ATTN_POINTS)
        start = 0u;
    else
        start = n->attn_history_head; /* po overflow je oldest na head */

    for (unsigned i = 0; i < n->attn_history_count; ++i)
    {
        unsigned idx = (start + i) % PSG_SCOPE_MAX_ATTN_POINTS;
        dst->attn_history[i] = n->attn_history[idx];
    }
}

/**
 * @brief Posbírá všechny noty (closed + active) napříč (chip, channel).
 *
 * Iteruje per (chip, ch) ring buffer events. Aktivní noty získají synthetic
 * `t_off = g_psg_scope_frame_counter`. Výsledek je seřazen vzestupně podle
 * `t_on` (= stable pořadí pro CSV i MIDI tracky).
 *
 * @param out  Cílový vektor (vyprázdněn na začátku).
 */
static void psg_scope_collect_notes ( std::vector< st_PSG_SCOPE_EXPORT_NOTE > &out )
{
    out.clear ( );
    for ( unsigned chip = 0; chip < PSG_MAX_COUNT; ++chip )
    {
        for ( unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch )
        {
            const st_PSG_SCOPE_EVENTS *ev = &g_psg_events[ chip ][ ch ];
            /* Uzavřené noty - iterujeme od oldest k newest přes
             * (head - count) mod capacity. */
            unsigned start = ( ev->head + PSG_SCOPE_EVENTS_CAPACITY - ev->count )
                             % PSG_SCOPE_EVENTS_CAPACITY;
            for ( unsigned i = 0; i < ev->count; ++i )
            {
                unsigned idx = ( start + i ) % PSG_SCOPE_EVENTS_CAPACITY;
                const st_PSG_SCOPE_NOTE_EVENT &n = ev->events[ idx ];
                st_PSG_SCOPE_EXPORT_NOTE e;
                e.t_on         = n.t_on;
                e.t_off        = n.t_off;
                e.midi_pitch   = n.midi_pitch;
                e.cents_detune = n.cents_detune;
                e.velocity     = n.velocity;
                e.channel      = n.channel;
                e.chip         = n.chip;
                psg_scope_linearize_attn_history ( &n, &e );
                out.push_back ( e );
            }
            /* Aktivní nota - synthetic t_off = now. */
            if ( ev->note_active )
            {
                const st_PSG_SCOPE_NOTE_EVENT &n = ev->active_note;
                st_PSG_SCOPE_EXPORT_NOTE e;
                e.t_on         = n.t_on;
                e.t_off        = g_psg_scope_frame_counter;
                if ( e.t_off < e.t_on ) e.t_off = e.t_on;
                e.midi_pitch   = n.midi_pitch;
                e.cents_detune = n.cents_detune;
                e.velocity     = n.velocity;
                e.channel      = n.channel;
                e.chip         = n.chip;
                psg_scope_linearize_attn_history ( &n, &e );
                out.push_back ( e );
            }
        }
    }
    std::sort ( out.begin ( ), out.end ( ),
                []( const st_PSG_SCOPE_EXPORT_NOTE &a,
                    const st_PSG_SCOPE_EXPORT_NOTE &b )
                {
                    if ( a.t_on != b.t_on ) return a.t_on < b.t_on;
                    if ( a.chip != b.chip ) return a.chip < b.chip;
                    return a.channel < b.channel;
                } );
}

/* --------------------------------------------------------------------- */
/* CSV export                                                            */
/* --------------------------------------------------------------------- */

/**
 * @brief Zapíše posbírané noty do CSV souboru.
 *
 * Formát:
 *   header `time_s,channel,chip,pitch_midi,note_name,duration_s,velocity,cents,attn_changes`
 *   per nota: `<t_on/GDGCLK_REAL_TICKS_PER_SEC>,<ch>,<chip>,<pitch | -1>,<name | NOISE>,<dur>,<vel>,<cents>,<attn_history_count>`
 *
 * Sloupec `attn_changes` (0..PSG_SCOPE_MAX_ATTN_POINTS) = počet volume
 * envelope změn během noty (= MIDI CC 7 eventů v ekvivalentním MIDI
 * exportu). 0 = nota se nemodulovala (constant volume), > 0 = vibrato /
 * fade / 1-bit PCM atd. Pokud `attn_overflowed`, count je clipped na
 * kapacitu - důsledek pro CSV uživatele: ta hodnota je dolní hranice.
 *
 * Floats jsou formátované přes `g_ascii_formatd("%.3f", ...)` (= zaručené
 * `.` jako desetinný oddělovač, locale-safe).
 *
 * UTF-8 bez BOM, LF line endings (`\n`). `fopen(..., "wb")` zabrání
 * Windows automatickému CRLF rewrite.
 *
 * @param path        Cesta k cílovému souboru.
 * @param notes       Sebrané noty (sorted by t_on).
 * @param err         Výstup: krok, ve kterém export selhal, a errno (při false; nesmí být NULL).
 * @return true při úspěchu, false při I/O chybě.
 */
static bool psg_scope_export_csv ( const char *path,
                                   const std::vector< st_PSG_SCOPE_EXPORT_NOTE > &notes,
                                   st_PSG_EXPORT_ERROR *err )
{
    err->stage = PSG_EXPORT_STAGE_NONE;
    err->err_no = 0;

    FILE *f = PSG_EXPORT_TEST_FAIL ( PSG_EXPORT_STAGE_OPEN ) ? NULL : g_fopen ( path, "wb" );
    if ( !f )
    {
        psg_export_error_set ( err, PSG_EXPORT_STAGE_OPEN );
        return false;
    }

    if ( fputs ( "time_s,channel,chip,pitch_midi,note_name,duration_s,velocity,cents,attn_changes\n",
                 f ) < 0 || PSG_EXPORT_TEST_FAIL ( PSG_EXPORT_STAGE_WRITE ) ) goto write_err;

    for ( const st_PSG_SCOPE_EXPORT_NOTE &n : notes )
    {
        double t_s   = (double) n.t_on / PSG_SCOPE_FRAMES_PER_SECOND;
        uint64_t dur_frames = ( n.t_off >= n.t_on ) ? ( n.t_off - n.t_on ) : 0ULL;
        double dur_s = (double) dur_frames / PSG_SCOPE_FRAMES_PER_SECOND;

        char t_buf[ G_ASCII_DTOSTR_BUF_SIZE ];
        char dur_buf[ G_ASCII_DTOSTR_BUF_SIZE ];
        /* %.3f = 1 ms rozlišení, dostatečné pro typický UI polling rate. */
        g_ascii_formatd ( t_buf,   sizeof ( t_buf ),   "%.3f", t_s );
        g_ascii_formatd ( dur_buf, sizeof ( dur_buf ), "%.3f", dur_s );

        char name_buf[ 16 ];
        if ( n.midi_pitch < 0 )
        {
            snprintf ( name_buf, sizeof ( name_buf ), "NOISE" );
        }
        else
        {
            psg_scope_midi_pitch_to_name ( n.midi_pitch, name_buf, sizeof ( name_buf ) );
        }

        if ( fprintf ( f, "%s,%u,%u,%d,%s,%s,%u,%d,%u\n",
                       t_buf,
                       (unsigned) n.channel,
                       (unsigned) n.chip,
                       n.midi_pitch,
                       name_buf,
                       dur_buf,
                       (unsigned) n.velocity,
                       n.cents_detune,
                       (unsigned) n.attn_history_count ) < 0 )
        {
            goto write_err;
        }
    }

    if ( fclose ( f ) != 0 || PSG_EXPORT_TEST_FAIL ( PSG_EXPORT_STAGE_CLOSE ) )
    {
        f = NULL;
        psg_export_error_set ( err, PSG_EXPORT_STAGE_CLOSE );
        return false;
    }
    return true;

write_err:
    psg_export_error_set ( err, PSG_EXPORT_STAGE_WRITE );
    if ( f ) fclose ( f );
    return false;
}

/* --------------------------------------------------------------------- */
/* MIDI export                                                           */
/* --------------------------------------------------------------------- */

/**
 * @brief Pulses Per Quarter Note pro SMF division pole.
 *
 * Standardní hodnota 480 PPQN dává dostatečné rozlišení pro běžnou
 * hudební notaci (= 1/128 nota přesnost při čtyřtaktovém metru).
 */
#define PSG_MIDI_PPQN 480

/**
 * @brief MIDI drum kanál (= "channel 10" v 1-based notaci, 9 v 0-based).
 *
 * NOISE eventy se mapují sem podle MIDI standardu (perkuse). Pitch
 * `PSG_MIDI_NOISE_DRUM_NOTE` = 38 (Acoustic Snare).
 */
#define PSG_MIDI_DRUM_CHANNEL_0BASED 9

/**
 * @brief MIDI pitch pro NOISE eventy v drum kanálu.
 *
 * 38 = Acoustic Snare (General MIDI drum kit). Volba placeholder - PSG
 * NOISE generuje pseudo-random pattern, který nemá pevný pitch ekvivalent.
 */
#define PSG_MIDI_NOISE_DRUM_NOTE 38

/**
 * @brief General MIDI program pro TONE tracky - 80 = Lead 1 (Square wave).
 *
 * PSG SN76489 generuje square wave, takže Square Lead je nejvěrnější
 * GM patch. Důvod existence: Windows MediaPlayer default GM synth =
 * Acoustic Grand Piano (program 0) má piano range A0..C8 (pitch
 * 21..108). PSG produkuje typicky vysoké tóny (min freq při div=1023
 * je 541 Hz = C5, ale běžně E7..C#9 = pitch 100..121). Pitch > 108
 * piano synth NEUMÍ → ticho. Explicitní Program Change na 80 zajistí
 * že player použije patch s plným rozsahem.
 *
 * Drum tracky (NOISE = MIDI ch 9) Program Change NEdostávají - drum
 * channel má implicit drum kit nezávisle na PC.
 */
#define PSG_MIDI_TONE_PROGRAM 80

/**
 * @brief Zapíše variable-length quantity do bufferu (MIDI VLQ encoding).
 *
 * Standardní MIDI delta-time formát: 7 bitů per byte, MSB = continuation
 * (=1 v non-poslední byte, =0 v posledním). Rozsah 0..0x0FFFFFFF (= 28
 * bitů payload, max 4 bytes).
 *
 * [neověřeno - VLQ algoritmus opsán z běžných MIDI 1.0 spec
 * implementací; cross-check s `mido` / fluidsynth ne, manual smoke
 * test až mimo F5 scope.]
 *
 * @param buf    Output buffer (alespoň 4 bytes).
 * @param value  Hodnota k zapsání (0..0x0FFFFFFF).
 * @return Počet zapsaných bytů (1..4).
 */
static int psg_midi_write_vlq ( uint8_t *buf, uint32_t value )
{
    uint8_t tmp[ 4 ];
    int n = 0;
    tmp[ n++ ] = (uint8_t) ( value & 0x7Fu );
    value >>= 7;
    while ( value > 0u && n < 4 )
    {
        tmp[ n++ ] = (uint8_t) ( ( value & 0x7Fu ) | 0x80u );
        value >>= 7;
    }
    /* Reverz: nejvyšší skupina musí jít první (= big-endian semantika). */
    for ( int i = 0; i < n; ++i )
    {
        buf[ i ] = tmp[ n - 1 - i ];
    }
    return n;
}

/**
 * @brief Zapíše 32-bit big-endian hodnotu na pozici v souboru.
 *
 * Slouží pro zpětné vyplnění MTrk length pole po napsání obsahu tracku.
 *
 * @param f      Soubor (otevřený "wb", musí podporovat fseek).
 * @param pos    Pozice (byte offset) k seek.
 * @param value  32-bit hodnota.
 * @return true při úspěšném zápisu, false při I/O chybě.
 */
static bool psg_midi_patch_be32 ( FILE *f, long pos, uint32_t value )
{
    long cur = ftell ( f );
    if ( cur < 0 ) return false;
    if ( fseek ( f, pos, SEEK_SET ) != 0 ) return false;
    uint8_t b[ 4 ] = {
        (uint8_t) ( ( value >> 24 ) & 0xFFu ),
        (uint8_t) ( ( value >> 16 ) & 0xFFu ),
        (uint8_t) ( ( value >>  8 ) & 0xFFu ),
        (uint8_t) (   value         & 0xFFu )
    };
    if ( fwrite ( b, 1, 4, f ) != 4 ) return false;
    if ( fseek ( f, cur, SEEK_SET ) != 0 ) return false;
    return true;
}

/**
 * @brief Zkonvertuje pxCLK total ticks na MIDI ticks @ PPQN.
 *
 * Postup:
 *   seconds   = frames / GDGCLK_REAL_TICKS_PER_SEC      (= 17.7345 MHz pro MZ-800)
 *   quarters  = seconds * (tempo_bpm / 60)
 *   ticks     = quarters * PPQN
 *
 * Vstup `frames` má sémantiku `gdg_get_total_ticks()` - pxCLK monotonní
 * timebase. Konverze nezávisí na UI render frekvenci.
 *
 * @param frames     pxCLK total ticks (sémantika `g_psg_scope_frame_counter`).
 * @param tempo_bpm  Tempo v BPM (40..300).
 * @return Tick počet (zaokrouhlený).
 */
static uint32_t psg_midi_frames_to_ticks ( uint64_t frames, int tempo_bpm )
{
    if ( tempo_bpm <= 0 ) tempo_bpm = 120;
    double sec      = (double) frames / PSG_SCOPE_FRAMES_PER_SECOND;
    double quarters = sec * ( (double) tempo_bpm / 60.0 );
    double ticks    = quarters * (double) PSG_MIDI_PPQN;
    if ( ticks < 0.0 ) ticks = 0.0;
    return (uint32_t) llround ( ticks );
}

/**
 * @brief Jednoduchá MIDI track-event reprezentace pro mezivýpočet.
 *
 * Drží absolute tick (= ne delta) + raw bytes events bez delta prefixu.
 * Po seřazení podle `abs_tick` se delta dopočítají při zápisu do souboru.
 */
struct st_PSG_MIDI_EVT
{
    uint32_t  abs_tick;  /**< Absolutní tick events. */
    uint8_t   data[ 4 ]; /**< Event bytes (status + 1-2 data; bez delta). */
    uint8_t   len;       /**< Počet validních bytů v `data`. */
    uint8_t   order;     /**< Tie-break: 0=note_off před 1=note_on při stejném ticku. */
};

/**
 * @brief Zapíše posbírané noty do MIDI Standard File (SMF) type 1.
 *
 * Track layout:
 *   Track 0 = conductor (tempo meta + time signature 4/4 + EoT)
 *   Track 1..N = per (chip, channel) - 4 nebo 8 tracků dle stereo runtime
 *
 * Note events:
 *   delta=ticks: Note On  (90+ch_0base) <pitch> <velocity>
 *   delta=dur:   Note Off (80+ch_0base) <pitch> 0
 *
 * NOISE → MIDI drum channel (9 v 0-based = "kanál 10" v 1-based), pitch
 * 38 (Acoustic Snare).
 *
 * Header (MThd):
 *   "MThd" 0x00000006 (length) format=1 ntracks PPQN(BE)
 *
 * Track (MTrk):
 *   "MTrk" <length placeholder, patchnuto po dopsání obsahu> <events>
 *
 * Encoding:
 *   - Delta-time = VLQ
 *   - Tempo meta = FF 51 03 <us_per_quarter:24-bit BE>
 *   - Time signature = FF 58 04 04 02 18 08 (= 4/4, 24 MIDI clocks/click,
 *     8 32nd-notes/quarter)
 *   - Track name = FF 03 <vlq-len> <ascii>
 *   - End of Track = FF 2F 00
 *
 * [neověřeno - SMF byte encoding opsán z MIDI 1.0 spec a běžných
 * implementací; manual smoke test playerem mimo F5 scope.]
 *
 * @param path        Cesta k cílovému souboru.
 * @param notes       Sebrané noty.
 * @param tempo_bpm   Tempo v BPM (UI input, 40..300).
 * @param err         Výstup: krok, ve kterém export selhal, a errno (při false; nesmí být NULL).
 * @return true při úspěchu, false při I/O / encoding chybě.
 */
static bool psg_scope_export_midi ( const char *path,
                                    const std::vector< st_PSG_SCOPE_EXPORT_NOTE > &notes,
                                    int tempo_bpm,
                                    st_PSG_EXPORT_ERROR *err )
{
    err->stage = PSG_EXPORT_STAGE_NONE;
    err->err_no = 0;
    if ( tempo_bpm < 40 )  tempo_bpm = 40;
    if ( tempo_bpm > 300 ) tempo_bpm = 300;

    FILE *f = PSG_EXPORT_TEST_FAIL ( PSG_EXPORT_STAGE_OPEN ) ? NULL : g_fopen ( path, "wb" );
    if ( !f )
    {
        psg_export_error_set ( err, PSG_EXPORT_STAGE_OPEN );
        return false;
    }

    /* Rozhodnutí o počtu trackových (mono = 4 channels, stereo = 8). */
    bool is_stereo = g_psg_module.stereo;
    unsigned chip_count = is_stereo ? 2u : 1u;
    unsigned per_ch_track_count = chip_count * PSG_CHANNELS_COUNT;
    unsigned total_tracks = 1u + per_ch_track_count; /* + conductor */

    /* Časová normalizace - odečteme nejmenší t_on napříč všemi notami,
     * aby první nota začínala na ticku 0 (jinak by VLQ delta první noty
     * obsahovala celý frame counter od startu emu = stovky tisíc ticků,
     * a MediaPlayer by nikdy nezahrál).
     *
     * Také spočteme max t_off (= délka songu v frames), abychom mohli
     * conductor track EoT umístit aspoň na konec songu - jinak by player
     * zastavil playback na ticku 0 (= ticho). */
    uint64_t t_origin = UINT64_MAX;
    uint64_t t_end    = 0u;
    for ( const st_PSG_SCOPE_EXPORT_NOTE &n : notes )
    {
        if ( n.t_off <= n.t_on ) continue;
        if ( n.t_on  < t_origin ) t_origin = n.t_on;
        if ( n.t_off > t_end )    t_end    = n.t_off;
    }
    if ( t_origin == UINT64_MAX ) t_origin = 0u;
    uint64_t song_frames = ( t_end > t_origin ) ? ( t_end - t_origin ) : 0u;
    uint32_t song_end_tick = psg_midi_frames_to_ticks ( song_frames, tempo_bpm );

    /* --- MThd --- */
    uint8_t mthd[ 14 ] = {
        'M','T','h','d',
        0x00, 0x00, 0x00, 0x06,           /* length = 6 */
        0x00, 0x01,                        /* format = 1 */
        (uint8_t) ( ( total_tracks >> 8 ) & 0xFFu ),
        (uint8_t) (   total_tracks        & 0xFFu ),
        (uint8_t) ( ( PSG_MIDI_PPQN >> 8 ) & 0xFFu ),
        (uint8_t) (   PSG_MIDI_PPQN        & 0xFFu )
    };
    if ( fwrite ( mthd, 1, sizeof ( mthd ), f ) != sizeof ( mthd ) || PSG_EXPORT_TEST_FAIL ( PSG_EXPORT_STAGE_WRITE ) ) goto write_err;

    /* --- Track 0: conductor --- */
    {
        if ( fwrite ( "MTrk", 1, 4, f ) != 4 ) goto write_err;
        long len_pos = ftell ( f );
        if ( len_pos < 0 ) goto write_err;
        uint8_t zeros[ 4 ] = { 0, 0, 0, 0 };
        if ( fwrite ( zeros, 1, 4, f ) != 4 ) goto write_err;
        long content_begin = ftell ( f );
        if ( content_begin < 0 ) goto write_err;

        /* Tempo: FF 51 03 <us_per_quarter:24bit BE>. */
        uint32_t us_per_quarter = (uint32_t) ( 60000000.0 / (double) tempo_bpm );
        uint8_t buf[ 16 ];
        int idx = 0;
        idx += psg_midi_write_vlq ( buf + idx, 0u ); /* delta=0 */
        buf[ idx++ ] = 0xFF;
        buf[ idx++ ] = 0x51;
        buf[ idx++ ] = 0x03;
        buf[ idx++ ] = (uint8_t) ( ( us_per_quarter >> 16 ) & 0xFFu );
        buf[ idx++ ] = (uint8_t) ( ( us_per_quarter >>  8 ) & 0xFFu );
        buf[ idx++ ] = (uint8_t) (   us_per_quarter         & 0xFFu );
        if ( fwrite ( buf, 1, (size_t) idx, f ) != (size_t) idx ) goto write_err;

        /* Time signature: 4/4, 24 MIDI clocks/click, 8 32nd-notes per quarter. */
        uint8_t ts[] = {
            0x00,                           /* delta=0 (VLQ 1B) */
            0xFF, 0x58, 0x04, 0x04, 0x02, 0x18, 0x08
        };
        if ( fwrite ( ts, 1, sizeof ( ts ), f ) != sizeof ( ts ) ) goto write_err;

        /* End of Track na ticku song_end_tick. SMF type 1 vyžaduje aby
         * conductor track byl aspoň tak dlouhý jako per-track tracks -
         * jinak některé playery (Windows MediaPlayer) zastaví playback
         * na conductor EoT (= ticho po prvním ticku). */
        {
            uint8_t vlq[ 4 ];
            int vlen = psg_midi_write_vlq ( vlq, song_end_tick );
            if ( fwrite ( vlq, 1, (size_t) vlen, f ) != (size_t) vlen ) goto write_err;
            uint8_t eot[] = { 0xFF, 0x2F, 0x00 };
            if ( fwrite ( eot, 1, sizeof ( eot ), f ) != sizeof ( eot ) ) goto write_err;
        }

        long content_end = ftell ( f );
        if ( content_end < 0 ) goto write_err;
        uint32_t track_len = (uint32_t) ( content_end - content_begin );
        if ( !psg_midi_patch_be32 ( f, len_pos, track_len ) ) goto write_err;
    }

    /* --- Track 1..N: per (chip, channel) --- */
    for ( unsigned chip = 0; chip < chip_count; ++chip )
    {
        for ( unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch )
        {
            /* Posbírej eventy pro tento (chip, ch). */
            std::vector< st_PSG_MIDI_EVT > evs;
            for ( const st_PSG_SCOPE_EXPORT_NOTE &n : notes )
            {
                if ( n.chip != chip || n.channel != ch ) continue;
                if ( n.t_off <= n.t_on ) continue; /* zero-length skip */

                bool is_noise = ( n.midi_pitch < 0 );
                uint8_t midi_ch_0base = is_noise
                                        ? (uint8_t) PSG_MIDI_DRUM_CHANNEL_0BASED
                                        : (uint8_t) ( ch & 0x0Fu );
                uint8_t pitch = is_noise
                                ? (uint8_t) PSG_MIDI_NOISE_DRUM_NOTE
                                : (uint8_t) ( n.midi_pitch & 0x7F );
                uint8_t vel = (uint8_t) ( n.velocity & 0x7F );

                /* Normalizace - odečteme t_origin aby první nota celého
                 * exportu začínala na ticku 0 (= player nezahrabe čekáním
                 * na ticku 753000+ frame counter). */
                uint64_t t_on_rel  = ( n.t_on  > t_origin ) ? ( n.t_on  - t_origin ) : 0u;
                uint64_t t_off_rel = ( n.t_off > t_origin ) ? ( n.t_off - t_origin ) : 0u;
                uint32_t t_on_ticks  = psg_midi_frames_to_ticks ( t_on_rel,  tempo_bpm );
                uint32_t t_off_ticks = psg_midi_frames_to_ticks ( t_off_rel, tempo_bpm );
                if ( t_off_ticks <= t_on_ticks )
                {
                    /* Po zaokrouhlení může mít nota duration < 1 tick;
                     * vynutit alespoň 1 aby Note Off nepřepadl pres Note On. */
                    t_off_ticks = t_on_ticks + 1u;
                }

                st_PSG_MIDI_EVT non;
                non.abs_tick = t_on_ticks;
                non.data[ 0 ] = (uint8_t) ( 0x90u | midi_ch_0base );
                non.data[ 1 ] = pitch;
                non.data[ 2 ] = vel;
                non.len   = 3;
                non.order = 1; /* Note On po Note Off při stejném ticku. */
                evs.push_back ( non );

                st_PSG_MIDI_EVT noff;
                noff.abs_tick = t_off_ticks;
                noff.data[ 0 ] = (uint8_t) ( 0x80u | midi_ch_0base );
                noff.data[ 1 ] = pitch;
                noff.data[ 2 ] = 0;
                noff.len   = 3;
                noff.order = 0; /* Note Off před Note On při stejném ticku. */
                evs.push_back ( noff );

                /* Volume envelope - emit CC 7 (Channel Volume) na každý
                 * attn change point mezi note_on a note_off. Mapování:
                 *   value = round(127 * (15 - attn) / 15)
                 *   (= stejný vztah jako velocity z attn).
                 *
                 * `order = 2` (po Note On) zajistí, že CC při shodném
                 * ticku přijde až po note_on. Pro NOISE drum kanál
                 * (channel 9) by CC 7 ovlivnil drum volume - export
                 * je tu emituje shodně (= konzistentní envelope; pokud
                 * uživatel chce drum bez expression, CC ignoruje
                 * většina drum patchů). */
                for ( unsigned i = 0; i < n.attn_history_count; ++i )
                {
                    const st_PSG_SCOPE_ATTN_POINT &ap = n.attn_history[ i ];
                    if ( ap.t_ticks < t_origin ) continue;
                    uint64_t ap_rel = ap.t_ticks - t_origin;
                    uint32_t ap_ticks = psg_midi_frames_to_ticks ( ap_rel, tempo_bpm );
                    if ( ap_ticks <= t_on_ticks ) ap_ticks = t_on_ticks + 1u;
                    if ( ap_ticks >= t_off_ticks ) continue; /* po note_off skip */

                    int v = (int) lround ( 127.0 * ( 15.0 - (double) ap.attn ) / 15.0 );
                    if ( v < 0 )   v = 0;
                    if ( v > 127 ) v = 127;

                    st_PSG_MIDI_EVT cc;
                    cc.abs_tick = ap_ticks;
                    cc.data[ 0 ] = (uint8_t) ( 0xB0u | midi_ch_0base );
                    cc.data[ 1 ] = 7u; /* CC 7 = Channel Volume MSB */
                    cc.data[ 2 ] = (uint8_t) v;
                    cc.len   = 3;
                    cc.order = 2; /* CC po Note On / před Note Off při shodném ticku */
                    evs.push_back ( cc );
                }
            }
            std::sort ( evs.begin ( ), evs.end ( ),
                        []( const st_PSG_MIDI_EVT &a, const st_PSG_MIDI_EVT &b )
                        {
                            if ( a.abs_tick != b.abs_tick ) return a.abs_tick < b.abs_tick;
                            return a.order < b.order;
                        } );

            /* MTrk hlavička + placeholder length. */
            if ( fwrite ( "MTrk", 1, 4, f ) != 4 ) goto write_err;
            long len_pos = ftell ( f );
            if ( len_pos < 0 ) goto write_err;
            uint8_t zeros[ 4 ] = { 0, 0, 0, 0 };
            if ( fwrite ( zeros, 1, 4, f ) != 4 ) goto write_err;
            long content_begin = ftell ( f );
            if ( content_begin < 0 ) goto write_err;

            /* Track name meta: FF 03 <vlq-len> <ascii>. */
            char tn_buf[ 48 ];
            if ( is_stereo )
            {
                snprintf ( tn_buf, sizeof ( tn_buf ),
                           "CH%u %s chip %u", ch,
                           ( ch == 3u ) ? "NOISE" : "TONE",
                           chip );
            }
            else
            {
                snprintf ( tn_buf, sizeof ( tn_buf ),
                           "CH%u %s", ch,
                           ( ch == 3u ) ? "NOISE" : "TONE" );
            }
            size_t tn_len = strlen ( tn_buf );
            if ( tn_len > 127u ) tn_len = 127u; /* VLQ 1B bez problémů */

            uint8_t hdr[ 8 ];
            int hi = 0;
            hi += psg_midi_write_vlq ( hdr + hi, 0u ); /* delta=0 */
            hdr[ hi++ ] = 0xFF;
            hdr[ hi++ ] = 0x03;
            hi += psg_midi_write_vlq ( hdr + hi, (uint32_t) tn_len );
            if ( fwrite ( hdr, 1, (size_t) hi, f ) != (size_t) hi ) goto write_err;
            if ( tn_len > 0
                 && fwrite ( tn_buf, 1, tn_len, f ) != tn_len ) goto write_err;

            /* Program Change na Lead 1 (Square wave) pro TONE tracky.
             * Drum tracky (= všechny eventy v tracku míří na drum channel)
             * Program Change nedostávají - drum channel ignoruje PC a
             * používá implicit drum kit. CH3 v MIX TONE+NOISE režimu má
             * v evs jak tone tak drum eventy; v tom případě PC na MIDI
             * channel 3 nastaví patch pro tone podčást, drum eventy na
             * ch 9 zůstanou perkusivní.
             *
             * Detekce drum-only: žádná z evs nemá Note On opcode `0x90`
             * pro tone channel (= bez bitu drum kanálu). Stačí mrknout na
             * status nibble = `evs[i].data[0] >> 4 == 0x9` && low nibble
             * != drum channel. */
            bool has_tone_event = false;
            for ( const st_PSG_MIDI_EVT &e : evs )
            {
                uint8_t st = e.data[ 0 ];
                if ( ( st & 0xF0u ) == 0x90u
                     && ( st & 0x0Fu ) != (uint8_t) PSG_MIDI_DRUM_CHANNEL_0BASED )
                {
                    has_tone_event = true;
                    break;
                }
            }
            if ( has_tone_event )
            {
                /* PC = delta(0) + status(0xC0 | ch) + program byte. */
                uint8_t pc[ 3 ];
                pc[ 0 ] = 0x00;                                  /* delta=0 VLQ */
                pc[ 1 ] = (uint8_t) ( 0xC0u | ( ch & 0x0Fu ) );  /* Program Change */
                pc[ 2 ] = (uint8_t) PSG_MIDI_TONE_PROGRAM;       /* 80 = Square Lead */
                if ( fwrite ( pc, 1, sizeof ( pc ), f ) != sizeof ( pc ) ) goto write_err;
            }

            /* Note events. */
            uint32_t prev_tick = 0u;
            for ( const st_PSG_MIDI_EVT &e : evs )
            {
                uint32_t delta = e.abs_tick - prev_tick;
                prev_tick = e.abs_tick;
                uint8_t vlq[ 4 ];
                int vlen = psg_midi_write_vlq ( vlq, delta );
                if ( fwrite ( vlq,    1, (size_t) vlen, f ) != (size_t) vlen ) goto write_err;
                if ( fwrite ( e.data, 1, e.len,         f ) != e.len )         goto write_err;
            }

            /* End of Track. */
            uint8_t eot[] = { 0x00, 0xFF, 0x2F, 0x00 };
            if ( fwrite ( eot, 1, sizeof ( eot ), f ) != sizeof ( eot ) ) goto write_err;

            long content_end = ftell ( f );
            if ( content_end < 0 ) goto write_err;
            uint32_t track_len = (uint32_t) ( content_end - content_begin );
            if ( !psg_midi_patch_be32 ( f, len_pos, track_len ) ) goto write_err;
        }
    }

    if ( fclose ( f ) != 0 || PSG_EXPORT_TEST_FAIL ( PSG_EXPORT_STAGE_CLOSE ) )
    {
        f = NULL;
        psg_export_error_set ( err, PSG_EXPORT_STAGE_CLOSE );
        return false;
    }
    return true;

write_err:
    psg_export_error_set ( err, PSG_EXPORT_STAGE_WRITE );
    if ( f ) fclose ( f );
    return false;
}

/* --------------------------------------------------------------------- */
/* Otevření dialogů + render handlerů                                    */
/* --------------------------------------------------------------------- */

/**
 * @brief Vytvoří default filename s timestampem pro export.
 *
 * Formát: `psg_audio_scope_YYYYMMDD_hhmmss.<ext>`.
 *
 * @param buf     Output buffer.
 * @param buflen  Velikost bufferu.
 * @param ext     Přípona bez tečky ("csv" / "mid").
 */
static void psg_scope_make_default_name ( char *buf, size_t buflen, const char *ext )
{
    time_t now = time ( NULL );
    struct tm *tmv = localtime ( &now );
    if ( tmv )
    {
        snprintf ( buf, buflen,
                   "psg_audio_scope_%04d%02d%02d_%02d%02d%02d.%s",
                   tmv->tm_year + 1900,
                   tmv->tm_mon + 1,
                   tmv->tm_mday,
                   tmv->tm_hour,
                   tmv->tm_min,
                   tmv->tm_sec,
                   ext );
    }
    else
    {
        snprintf ( buf, buflen, "psg_audio_scope.%s", ext );
    }
}

/**
 * @brief Otevře IGFD dialog pro export CSV.
 *
 * Side effect: nastaví `g_psg_export.csv_dialog_open = true`. Default
 * filename obsahuje timestamp aby uživatel nepřepisoval předchozí export.
 */
static void psg_scope_open_csv_dialog ( void )
{
    static char default_name[ 96 ];
    psg_scope_make_default_name ( default_name, sizeof ( default_name ), "csv" );

    IGFD::FileDialogConfig config;
    config.path              = ".";
    config.fileName          = default_name;
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal
                 | ImGuiFileDialogFlags_DontShowHiddenFiles
                 | ImGuiFileDialogFlags_ShowDevicesButton
                 | ImGuiFileDialogFlags_ConfirmOverwrite;

    imgui_filechooser_prepare_config ( BASEUI_FCHOOSER_CAT_DBG_EXPORT, config );
    ImGuiFileDialog::Instance ( )->OpenDialog (
        "PSGScopeExportCSV",
        _( "Export PSG notes as CSV" ),
        ".csv,.*",
        config );
    g_psg_export.csv_dialog_open = true;
}

/**
 * @brief Otevře IGFD dialog pro export MIDI.
 *
 * Side effect: nastaví `g_psg_export.midi_dialog_open = true`.
 */
static void psg_scope_open_midi_dialog ( void )
{
    static char default_name[ 96 ];
    psg_scope_make_default_name ( default_name, sizeof ( default_name ), "mid" );

    IGFD::FileDialogConfig config;
    config.path              = ".";
    config.fileName          = default_name;
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal
                 | ImGuiFileDialogFlags_DontShowHiddenFiles
                 | ImGuiFileDialogFlags_ShowDevicesButton
                 | ImGuiFileDialogFlags_ConfirmOverwrite;

    imgui_filechooser_prepare_config ( BASEUI_FCHOOSER_CAT_DBG_EXPORT, config );
    ImGuiFileDialog::Instance ( )->OpenDialog (
        "PSGScopeExportMIDI",
        _( "Export PSG notes as MIDI" ),
        ".mid,.midi,.*",
        config );
    g_psg_export.midi_dialog_open = true;
}

/**
 * @brief Vykoná export do souboru a připraví výsledek pro uživatele.
 *
 * Sebere noty (psg_scope_collect_notes()), zapíše soubor CSV nebo MIDI
 * a podle výsledku nastaví hlášku úspěchu ve stavovém řádku
 * (`g_psg_export.status`: jméno souboru a počet not), nebo otevře modál
 * Export error s příčinou podle kroku, který selhal (otevření, zápis,
 * zavření), se souborem a systémovou chybou (g_strerror()).
 *
 * @param midi true = MIDI, false = CSV.
 * @param path Cílový soubor (UTF-8, z dialogu).
 * @post Buď `status` neprázdný a `error_open` false, nebo `status` prázdný,
 *       `error_open` true a `err_text` popisuje chybu.
 * @pre UI vlákno.
 */
static void psg_scope_export_run ( bool midi, const char *path )
{
    std::vector< st_PSG_SCOPE_EXPORT_NOTE > notes;
    psg_scope_collect_notes ( notes );
    st_PSG_EXPORT_ERROR err = { PSG_EXPORT_STAGE_NONE, 0 };
    bool ok = midi ? psg_scope_export_midi ( path, notes, g_psg_export.tempo_bpm, &err )
                   : psg_scope_export_csv ( path, notes, &err );
    g_psg_export.status[ 0 ] = 0;
    if ( ok )
    {
        gchar *base = g_path_get_basename ( path );
        snprintf ( g_psg_export.status, sizeof ( g_psg_export.status ),
                   _( "Exported to %s, notes: %u" ), base, (unsigned) notes.size ( ) );
        g_psg_export.status_until = ImGui::GetTime ( ) + 5.0;
        g_free ( base );
        return;
    }
    const char *cause = ( err.stage == PSG_EXPORT_STAGE_WRITE )
                        ? _( "Writing to the file failed; the file may be incomplete." )
                        : ( err.stage == PSG_EXPORT_STAGE_CLOSE )
                          ? _( "Closing the file failed; the data may not be complete on the disk." )
                          : _( "Cannot open the file for writing." );
    char file_line[ 400 ];
    snprintf ( file_line, sizeof ( file_line ), _( "File: %s" ), path );
    char sys_line[ 200 ];
    snprintf ( sys_line, sizeof ( sys_line ), _( "System error: %s" ),
               err.err_no ? g_strerror ( err.err_no ) : "-" );
    snprintf ( g_psg_export.err_text, sizeof ( g_psg_export.err_text ),
               "%s\n\n%s\n%s", cause, file_line, sys_line );
    g_psg_export.error_open = true;
}

/* ===================================================================== */
/* Volby v INI ([PSG_SCOPE_UI])                                           */
/* ===================================================================== */

/** @brief Tempo MIDI exportu pro INI (tempo_bpm, 40..300); drží ho okno při změně. */
static unsigned s_cfg_tempo = 120u;
/** @brief Rozsah piano rollu pro INI (range, PSG_SCOPE_RANGE_*); drží ho okno při změně. */
static unsigned s_cfg_range = PSG_SCOPE_RANGE_10S;
/** @brief INI sekce už je zaregistrovaná (imgui_psg_audio_scope_window_cfg_init()). */
static bool s_cfg_registered = false;

/**
 * @brief Převezme hodnoty voleb z INI do stavu okna (tempo a rozsah s oříznutím do rozsahu).
 * @post g_psg_export.tempo_bpm 40..300, s_range_idx 0..PSG_SCOPE_RANGE_COUNT-1.
 */
static void psg_scope_cfg_apply ( void )
{
    int t = (int) s_cfg_tempo;
    if ( t < 40 ) t = 40;
    if ( t > 300 ) t = 300;
    g_psg_export.tempo_bpm = t;
    s_range_idx = ( s_cfg_range < (unsigned) PSG_SCOPE_RANGE_COUNT ) ? (int) s_cfg_range : PSG_SCOPE_RANGE_10S;
}

extern "C" void psg_audio_scope_register_persistence ( void *cmod_void )
{
    if ( !cmod_void ) return;
    st_CFGMODULE *cmod = (st_CFGMODULE *) cmod_void;
    CFGELM *elm = cfgmodule_register_new_element ( cmod, (char *) "tempo_bpm", CFGENTYPE_UNSIGNED, 120, 40, 300 );
    cfgelement_set_handlers ( elm, (void *) &s_cfg_tempo, (void *) &s_cfg_tempo );
    elm = cfgmodule_register_new_element ( cmod, (char *) "range", CFGENTYPE_UNSIGNED, (unsigned) PSG_SCOPE_RANGE_10S, 0,
                                           (unsigned) PSG_SCOPE_RANGE_COUNT - 1u );
    cfgelement_set_handlers ( elm, (void *) &s_cfg_range, (void *) &s_cfg_range );
    psg_scope_cfg_apply ( );
}

extern "C" void psg_audio_scope_request_confirm_clear ( bool open )
{
    g_psg_export.confirm_clear = open;
}

extern "C" void psg_audio_scope_cfg_reload ( void )
{
    psg_scope_cfg_apply ( );
}

extern "C" void imgui_psg_audio_scope_window_cfg_init ( void )
{
    if ( s_cfg_registered ) return;
    s_cfg_registered = true;
    CFGMOD *cmod = cfgroot_register_new_module ( g_cfgmain, (char *) "PSG_SCOPE_UI" );
    if ( !cmod ) return; /* duplicitní modul: okno pojede bez persistence */
    cfgmodule_set_registration_owner ( cmod, CFGOWNER_UI ); /* sekce UI: háčky volá jen vlákno UI */
    psg_audio_scope_register_persistence ( cmod );
    cfgmodule_parse ( cmod );
    cfgmodule_propagate ( cmod );
    psg_scope_cfg_apply ( );
}

/* ===================================================================== */
/* Logy: soubor, velikost, složka                                         */
/* ===================================================================== */

/** @brief Index logu v oddílu LOGS. */
enum
{
    PSG_SCOPE_LOG_SAMPLES = 0, /**< Log samples (vzorky po snímcích okna) */
    PSG_SCOPE_LOG_EVENTS,      /**< Log events (přechody detekce not) */
    PSG_SCOPE_LOG_WRITES,      /**< Log writes (každý zápis do PSG, píše jádro) */
    PSG_SCOPE_LOG_COUNT        /**< počet logů */
};

/**
 * @brief Mezipaměť toho, co oddíl LOGS ukazuje o souborech (zjišťuje se nejvýš jednou za PSG_SCOPE_LOG_STAT_S).
 *
 * @invariant Řetězce ukončené nulou.
 */
typedef struct st_PSG_SCOPE_LOG_VIEW
{
    double next_check;                                  /**< Čas ImGui (s) příštího zjištění. */
    char   folder[ 512 ];                               /**< Pracovní adresář (složka logů), "" = nezjištěn. */
    char   size[ PSG_SCOPE_LOG_COUNT ][ 48 ];           /**< Velikost souboru logu ("" = soubor neexistuje). */
} st_PSG_SCOPE_LOG_VIEW;

/** @brief Mezipaměť oddílu LOGS. */
static st_PSG_SCOPE_LOG_VIEW s_log_view;

#ifdef MZTEST_HEADLESS
/** @brief Jen testy: URI poslední žádosti "otevřít složku" (okno systému se v testu neotevírá). */
static char s_test_open_uri[ 600 ] = "";
#endif

/**
 * @brief Cesta souboru logu (jak ji okno ukazuje; relativní k pracovnímu adresáři).
 * @param i PSG_SCOPE_LOG_*.
 * @return Cesta ukončená nulou ("" = log ještě nebyl zapnutý).
 */
static const char *psg_scope_log_path ( int i )
{
    if ( i == PSG_SCOPE_LOG_SAMPLES ) return g_psg_log.samples_path;
    if ( i == PSG_SCOPE_LOG_EVENTS ) return g_psg_log.events_path;
    return g_psg_log.writes_path;
}

/**
 * @brief Počet řádků zapsaných do logu od jeho zapnutí.
 * @param i PSG_SCOPE_LOG_*.
 * @return Počet řádků (0 u vypnutého logu).
 */
static unsigned psg_scope_log_rows ( int i )
{
    if ( i == PSG_SCOPE_LOG_SAMPLES ) return g_psg_log.samples_row_count;
    if ( i == PSG_SCOPE_LOG_EVENTS ) return g_psg_log.events_row_count;
    return psg_write_log_is_enabled ( ) ? psg_write_log_row_count ( ) : 0u;
}

/**
 * @brief Stav logu pro kontrolku: zapisuje, čeká na první zápis, vypnutý.
 * @param i PSG_SCOPE_LOG_*.
 * @return UI_STATUS_REC = soubor je otevřený a log zapisuje; UI_STATUS_WARN = zaškrtnutý, soubor se
 *         vytvoří při prvním vzorku (emulace stojí); UI_STATUS_IDLE = vypnutý.
 */
static en_UI_STATUS psg_scope_log_state ( int i )
{
    if ( i == PSG_SCOPE_LOG_SAMPLES )
        return g_psg_log.samples_fp ? UI_STATUS_REC : ( g_psg_log.samples_enabled ? UI_STATUS_WARN : UI_STATUS_IDLE );
    if ( i == PSG_SCOPE_LOG_EVENTS )
        return g_psg_log.events_fp ? UI_STATUS_REC : ( g_psg_log.events_enabled ? UI_STATUS_WARN : UI_STATUS_IDLE );
    return psg_write_log_is_enabled ( ) ? UI_STATUS_REC : UI_STATUS_IDLE;
}

/**
 * @brief Obnoví mezipaměť oddílu LOGS (velikosti souborů a pracovní adresář), nejvýš jednou za PSG_SCOPE_LOG_STAT_S.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
static void psg_scope_log_view_update ( void )
{
    const double now = ImGui::GetTime ( );
    if ( now < s_log_view.next_check ) return;
    s_log_view.next_check = now + PSG_SCOPE_LOG_STAT_S;
    gchar *cwd = g_get_current_dir ( );
    g_strlcpy ( s_log_view.folder, cwd ? cwd : "", sizeof ( s_log_view.folder ) );
    g_free ( cwd );
    for ( int i = 0; i < PSG_SCOPE_LOG_COUNT; ++i )
    {
        s_log_view.size[ i ][ 0 ] = 0;
        const char *path = psg_scope_log_path ( i );
        GStatBuf sb;
        if ( path[ 0 ] && g_stat ( path, &sb ) == 0 )
        {
            gchar *sz = g_format_size ( (guint64) sb.st_size );
            g_strlcpy ( s_log_view.size[ i ], sz, sizeof ( s_log_view.size[ i ] ) );
            g_free ( sz );
        }
    }
}

/**
 * @brief Otevře složku logů (pracovní adresář) ve správci souborů systému (open_folder_in_file_manager()).
 *
 * Stejný postup jako otevření výstupní složky snímků obrazovky a záznamu
 * videa. Nepovede-li se, ukáže modál chyby logů s cestou.
 *
 * @pre UI vlákno.
 */
static void psg_scope_open_log_folder ( void )
{
    gchar *cwd = g_get_current_dir ( );
    char *abs = g_canonicalize_filename ( cwd ? cwd : ".", NULL );
#ifdef MZTEST_HEADLESS
    char *uri = open_folder_uri ( abs );
    g_strlcpy ( s_test_open_uri, uri ? uri : "", sizeof ( s_test_open_uri ) );
    const bool ok = ( uri != NULL );
    g_free ( uri );
#else
    const bool ok = open_folder_in_file_manager ( abs );
#endif
    if ( !ok )
    {
        snprintf ( g_psg_log.error_text, sizeof ( g_psg_log.error_text ), _( "Cannot open folder: %s" ), abs );
        g_psg_log.error_open = true;
    }
    g_free ( abs );
    g_free ( cwd );
}

/**
 * @brief Zapne nebo vypne log podle zaškrtávátka (ze stavového řádku přesunuto do oddílu LOGS).
 *
 * Log samples a Log events otevírají soubor líně při prvním zápisu (tick,
 * i se zavřeným oknem); vypnutí soubor zavře, cesta zůstává vidět. Log
 * writes otevírá jádro hned (psg_write_log_enable()) se jménem
 * psg_writes_YYYYMMDD_HHMMSS.tsv; selhání ukáže modál chyby logů.
 *
 * @param i  PSG_SCOPE_LOG_*.
 * @param on Nový stav zaškrtávátka.
 * @pre UI vlákno.
 */
static void psg_scope_log_set ( int i, bool on )
{
    if ( i == PSG_SCOPE_LOG_SAMPLES )
    {
        g_psg_log.samples_enabled = on;
        if ( !on ) psg_log_close ( &g_psg_log.samples_fp, &g_psg_log.samples_row_count );
    }
    else if ( i == PSG_SCOPE_LOG_EVENTS )
    {
        g_psg_log.events_enabled = on;
        if ( !on ) psg_log_close ( &g_psg_log.events_fp, &g_psg_log.events_row_count );
    }
    else if ( on && !psg_write_log_is_enabled ( ) )
    {
        char path[ 512 ];
        time_t now = time ( NULL );
        struct tm tm_buf;
#ifdef _WIN32
        localtime_s ( &tm_buf, &now );
#else
        localtime_r ( &now, &tm_buf );
#endif
        char ts[ 32 ];
        if ( strftime ( ts, sizeof ( ts ), "%Y%m%d_%H%M%S", &tm_buf ) == 0 )
            snprintf ( path, sizeof ( path ), "psg_writes.tsv" );
        else
            snprintf ( path, sizeof ( path ), "psg_writes_%s.tsv", ts );
        g_strlcpy ( g_psg_log.writes_path, path, sizeof ( g_psg_log.writes_path ) );
        if ( !psg_write_log_enable ( path ) ) psg_log_report_open_error ( path, errno );
    }
    else if ( !on && psg_write_log_is_enabled ( ) )
    {
        psg_write_log_disable ( );
    }
    s_log_view.next_check = 0.0; /* velikost a soubor hned znovu */
}

/**
 * @brief Výška oddílu LOGS v px (mezera nad ním, nadpis, tři řádky logů a řádek složky).
 * @return Výška v px.
 * @pre Uvnitř snímku ImGui; musí odpovídat psg_scope_render_logs().
 */
static float psg_scope_logs_height ( void )
{
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    const float cap_h = ceilf ( ImGui::GetFontSize ( ) ) + floorf ( ui_px ( 6.0f ) ); /* ui_chip_section() */
    ImGui::PopFont ( );
    return floorf ( ui_px ( UI_ROW_GAP ) ) + cap_h + 4.0f * ui_px ( UI_CONTROL_H );
}

/**
 * @brief Oddíl LOGS: zaškrtávátko, kontrolka, soubor, velikost a řádky každého logu; složka s tlačítkem "otevřít".
 *
 * Logy píší podle zaškrtávátka i se zavřeným oknem (rozhodnutí D12 bod 9);
 * oddíl jen ukazuje stav. Kontrolka: červená REC = zapisuje, jantarová =
 * čeká na běh emulace (soubor ještě nevznikl), dutý kroužek "off" =
 * vypnutý. Jméno souboru vypnutého logu (poslední soubor) je zašedlé.
 *
 * @pre Uvnitř okna, svislá mezera prvků (ItemSpacing.y) 0; výška psg_scope_logs_height().
 */
static void psg_scope_render_logs ( void )
{
    psg_scope_log_view_update ( );
    ImGui::Dummy ( ImVec2 ( 0.0f, floorf ( ui_px ( UI_ROW_GAP ) ) ) );
    ui_chip_section ( _( "Logs" ) );

    static const char *const labels[ PSG_SCOPE_LOG_COUNT ] = { N_( "Log samples" ), N_( "Log events" ), N_( "Log writes" ) };
    static const char *const ids[ PSG_SCOPE_LOG_COUNT ] = { "###PSGScopeLogSamples", "###PSGScopeLogEvents", "###PSGScopeLogWrites" };
    static const char *const marks[ PSG_SCOPE_LOG_COUNT ] = { "psg.log_samples", "psg.log_events", "psg.log_writes" };
    static const char *const tips[ PSG_SCOPE_LOG_COUNT ] = {
        N_( "Write per-frame sample log to TSV file" ),
        N_( "Write state machine event log to TSV file" ),
        N_( "Log every PSG register write to file (1:1 reconstruction)" ),
    };

    const float row_h = ui_px ( UI_CONTROL_H );
    const float gap = floorf ( ui_px ( PSG_SCOPE_LOG_COL_GAP ) );
    const float x0 = ImGui::GetCursorScreenPos ( ).x;
    const float right = x0 + ImGui::GetContentRegionAvail ( ).x;

    /* sloupce: zaškrtávátka podle nejdelšího přeloženého popisku, pak stav, soubor a vpravo velikost */
    float col_state = 0.0f;
    for ( int i = 0; i < PSG_SCOPE_LOG_COUNT; ++i )
    {
        const float w = ImGui::CalcTextSize ( _( labels[ i ] ) ).x;
        if ( w > col_state ) col_state = w;
    }
    col_state = x0 + ui_px ( UI_CONTROL_H ) + col_state + gap; /* čtverec zaškrtávátka + mezera + popisek */
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    float state_w = ImGui::CalcTextSize ( _( "REC" ) ).x;
    if ( ImGui::CalcTextSize ( _( "off" ) ).x > state_w ) state_w = ImGui::CalcTextSize ( _( "off" ) ).x;
    if ( ImGui::CalcTextSize ( _( "waiting" ) ).x > state_w ) state_w = ImGui::CalcTextSize ( _( "waiting" ) ).x;
    const float fs_small = ImGui::GetFontSize ( );
    ImGui::PopFont ( );
    const float led = ui_px ( UI_LED_SIZE );
    const float col_file = col_state + led + floorf ( ui_px ( 6.0f ) ) + state_w + gap;

    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    for ( int i = 0; i < PSG_SCOPE_LOG_COUNT; ++i )
    {
        const float row_y = ImGui::GetCursorScreenPos ( ).y;
        const en_UI_STATUS st = psg_scope_log_state ( i );
        bool on = ( st != UI_STATUS_IDLE );
        char label[ 160 ];
        snprintf ( label, sizeof ( label ), "%s%s", _( labels[ i ] ), ids[ i ] );
        if ( ui_checkbox ( label, &on ) ) psg_scope_log_set ( i, on );
        ui_test_mark ( marks[ i ] );
        ui_tooltip ( _( tips[ i ] ) );

        /* kontrolka a stav */
        const float cy = row_y + row_h * 0.5f;
        ui_led_draw ( dl, ImVec2 ( col_state, floorf ( cy - led * 0.5f ) ), led, st );
        ImGui::PushFont ( NULL, UI_FONT_SMALL );
        const char *state_txt = ( st == UI_STATUS_REC ) ? _( "REC" ) : ( st == UI_STATUS_WARN ) ? _( "waiting" ) : _( "off" );
        const ImU32 state_col = ui_col ( st == UI_STATUS_REC ? UI_COL_RED_TEXT : st == UI_STATUS_WARN ? UI_COL_AMBER : UI_COL_TEXT_SECONDARY );
        dl->AddText ( ImVec2 ( col_state + led + floorf ( ui_px ( 6.0f ) ), floorf ( cy - fs_small * 0.5f ) ), state_col, state_txt );
        ImGui::PopFont ( );

        /* velikost a řádky vpravo */
        char size_txt[ 128 ] = "";
        const unsigned rows = psg_scope_log_rows ( i );
        if ( s_log_view.size[ i ][ 0 ] && rows > 0u )
        {
            char rows_txt[ 48 ];
            snprintf ( rows_txt, sizeof ( rows_txt ), _( "%u rows" ), rows );
            snprintf ( size_txt, sizeof ( size_txt ), "%s   %s", s_log_view.size[ i ], rows_txt );
        }
        else
        {
            g_strlcpy ( size_txt, s_log_view.size[ i ], sizeof ( size_txt ) );
        }
        ImGui::PushFont ( ui_font_mono ( ), UI_FONT_SMALL );
        const float size_w = size_txt[ 0 ] ? ImGui::CalcTextSize ( size_txt ).x : 0.0f;
        if ( size_txt[ 0 ] )
            dl->AddText ( ImVec2 ( floorf ( right - size_w ), floorf ( cy - ImGui::GetFontSize ( ) * 0.5f ) ),
                          ui_col ( st == UI_STATUS_IDLE ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT ), size_txt );

        /* soubor (zkrácený uprostřed, celý v bublině) */
        const char *path = psg_scope_log_path ( i );
        const float file_max = right - size_w - gap - col_file;
        if ( path[ 0 ] && file_max > ui_px ( 24.0f ) )
        {
            ImGui::SetCursorScreenPos ( ImVec2 ( col_file, floorf ( cy - ImGui::GetTextLineHeight ( ) * 0.5f ) ) );
            ui_path_text_colored ( path, file_max, st == UI_STATUS_IDLE ? UI_COL_TEXT_DISABLED : UI_COL_TEXT_SECONDARY );
        }
        ImGui::PopFont ( );
#ifdef MZTEST_HEADLESS
        g_strlcpy ( s_test_logs.file[ i ], path, sizeof ( s_test_logs.file[ i ] ) );
        g_strlcpy ( s_test_logs.size[ i ], s_log_view.size[ i ], sizeof ( s_test_logs.size[ i ] ) );
#endif
        ImGui::SetCursorScreenPos ( ImVec2 ( x0, row_y + row_h ) );
    }

    /* složka logů a tlačítko "otevřít" */
    {
        const float row_y = ImGui::GetCursorScreenPos ( ).y;
        const float cy = row_y + row_h * 0.5f;
        ImGui::PushFont ( NULL, UI_FONT_SMALL );
        const char *cap = _( "Folder" );
        dl->AddText ( ImVec2 ( x0, floorf ( cy - ImGui::GetFontSize ( ) * 0.5f ) ), ui_col ( UI_COL_TEXT_SECONDARY ), cap );
        const float cap_w = ImGui::CalcTextSize ( cap ).x;
        ImGui::PopFont ( );
        const float btn = ui_px ( UI_CONTROL_H );
        const float px = x0 + cap_w + gap;
        ImGui::PushFont ( ui_font_mono ( ), UI_FONT_SMALL );
        ImGui::SetCursorScreenPos ( ImVec2 ( px, floorf ( cy - ImGui::GetTextLineHeight ( ) * 0.5f ) ) );
        ui_path_text ( s_log_view.folder, right - btn - gap - px );
        ImGui::PopFont ( );
        ImGui::SetCursorScreenPos ( ImVec2 ( right - btn, row_y ) );
        if ( ui_tool_icon_button ( "##psg_open_folder", ICON_LC_FOLDER_OPEN, "...", _( "Open the folder with the logs in the file manager" ) ) )
            psg_scope_open_log_folder ( );
        ui_test_mark ( "psg.open_folder" );
#ifdef MZTEST_HEADLESS
        g_strlcpy ( s_test_logs.folder, s_log_view.folder, sizeof ( s_test_logs.folder ) );
#endif
    }
}

/* ===================================================================== */
/* Lišta, piano roll, stavový řádek, dialogy, okno                        */
/* ===================================================================== */

/**
 * @brief Lišta okna: Export MIDI..., Export CSV..., Tempo BPM; vpravo Clear....
 *
 * Export je zakázaný bez not (bublina řekne proč). Clear... se záznamem not
 * otevře dotaz, bez not maže hned (vzorky obálky a doba záznamu).
 *
 * @pre Uvnitř okna.
 */
static void psg_scope_render_toolbar ( void )
{
    const bool has_notes = psg_scope_has_notes ( );
    ui_toolbar_begin ( "psg_scope_toolbar" );
    if ( ui_toolbar_button ( _L ( "Export MIDI...###PSGScopeExportMidiBtn" ), ICON_LC_MUSIC, has_notes,
                             has_notes ? _( "Save the recorded notes as a MIDI file" ) : _( "No notes recorded yet" ) ) )
        psg_scope_open_midi_dialog ( );
    ui_test_mark ( "psg.export_midi" );
    if ( ui_toolbar_button ( _L ( "Export CSV...###PSGScopeExportCsvBtn" ), ICON_LC_SHEET, has_notes,
                             has_notes ? _( "Save the recorded notes as a CSV table" ) : _( "No notes recorded yet" ) ) )
        psg_scope_open_csv_dialog ( );
    ui_test_mark ( "psg.export_csv" );

    /* tempo jen pro MIDI (metadata); časování not se počítá ze sekund */
    ui_toolbar_text ( _( "Tempo BPM" ) );
    ui_toolbar_item ( );
    if ( ui_stepper_int_ex ( "##psg_tempo", &g_psg_export.tempo_bpm, 40, 300, 1, 10, 0.0f, NULL ) )
        s_cfg_tempo = (unsigned) g_psg_export.tempo_bpm;
    ui_tooltip ( _( "Tempo written into the MIDI file (40 to 300 BPM); the timing of the notes does not change" ) );
    ui_test_mark ( "psg.tempo" );

    ui_toolbar_right ( );
    if ( ui_toolbar_button ( _L ( "Clear...###PSGScopeClearBtn" ), ICON_LC_TRASH_2, true, _( "Reset scope sample buffer and recorded notes" ) ) )
    {
        if ( has_notes ) g_psg_export.confirm_clear = true;
        else psg_audio_scope_clear_all ( );
    }
    ui_test_mark ( "psg.clear" );
    ui_toolbar_end ( );
}

static void psg_scope_render_roll_bar ( void )
{
    ui_toolbar_begin ( "psg_roll_bar" );
    ui_toolbar_text ( _( "Range" ) );
    ui_toolbar_item ( );
    const char *labels[ PSG_SCOPE_RANGE_COUNT ] = { _( "Last 10s" ), _( "Last 30s" ), _( "All" ) };
    if ( ui_segmented ( "##psg_range", labels, PSG_SCOPE_RANGE_COUNT, &s_range_idx ) ) s_cfg_range = (unsigned) s_range_idx;
    ui_test_mark ( "psg.range" );

    /* legenda: vzorek a jméno kanálu malým písmem */
    ui_toolbar_right ( );
    ui_toolbar_item ( );
    const bool stereo = g_psg_module.stereo;
    char names[ PSG_CHANNELS_COUNT ][ 48 ];
    for ( unsigned ch = 0; ch < 3u; ++ch ) snprintf ( names[ ch ], sizeof ( names[ ch ] ), _( "CH%u" ), ch );
    g_strlcpy ( names[ 3 ], _( "CH3 (Noise)" ), sizeof ( names[ 3 ] ) );
    ImGui::PushFont ( NULL, UI_FONT_SMALL );
    const float sw = floorf ( ui_px ( PSG_SCOPE_SWATCH ) );
    const float in_gap = floorf ( ui_px ( 6.0f ) );
    const float item_gap = floorf ( ui_px ( 12.0f ) );
    float total = 0.0f;
    for ( unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch )
        total += sw + in_gap + ImGui::CalcTextSize ( names[ ch ] ).x + ( ch + 1u < PSG_CHANNELS_COUNT ? item_gap : 0.0f );
    const float h = ui_px ( UI_CONTROL_H );
    const ImVec2 pos = ImGui::GetCursorScreenPos ( );
    ImGui::Dummy ( ImVec2 ( ceilf ( total ), h ) );
    if ( stereo )
        ui_tooltip ( _( "Stereo: the left half of a swatch is the left chip, the right half the right chip" ) );
    ImDrawList *dl = ImGui::GetWindowDrawList ( );
    float x = pos.x;
    const float fs = ImGui::GetFontSize ( );
    for ( unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch )
    {
        const float sy = floorf ( pos.y + ( h - sw ) * 0.5f );
        if ( stereo )
        {
            const float half = floorf ( sw * 0.5f );
            dl->AddRectFilled ( ImVec2 ( x, sy ), ImVec2 ( x + half, sy + sw ), psg_scope_channel_color ( 0u, ch, 1.0f ) );
            dl->AddRectFilled ( ImVec2 ( x + half, sy ), ImVec2 ( x + sw, sy + sw ), psg_scope_channel_color ( 1u, ch, 1.0f ) );
        }
        else
        {
            dl->AddRectFilled ( ImVec2 ( x, sy ), ImVec2 ( x + sw, sy + sw ), psg_scope_channel_color ( 0u, ch, 1.0f ) );
        }
        x += sw + in_gap;
        dl->AddText ( ImVec2 ( x, floorf ( pos.y + ( h - fs ) * 0.5f ) ), ui_col ( UI_COL_TEXT_SECONDARY ), names[ ch ] );
        x += ImGui::CalcTextSize ( names[ ch ] ).x + item_gap;
    }
    ImGui::PopFont ( );
    ui_toolbar_end ( );
}

/** @brief Text prvního údaje stavového řádku (doba záznamu) z posledního snímku okna. */
static char s_status_time[ 64 ] = "";

/**
 * @brief Stavový řádek: kontrolka sběru (nebo výsledek exportu) vlevo, vpravo doba záznamu a počet not.
 *
 * Kontrolka zelená a "Capturing" za běhu emulace; dutý kroužek a věta, že
 * se nic nesbírá, v pauze (tick v pauze nevzorkuje). Výsledek úspěšného
 * exportu se ukáže zeleně na PSG_SCOPE_STATUS_SHOW_S. Doba záznamu je
 * emulovaný čas od začátku vzorkování nebo od Clear (krok 12-0, V241).
 *
 * @pre Uvnitř okna; nad řádkem zbývá ui_statusline_height().
 */
static void psg_scope_render_statusline ( void )
{
    const uint64_t rec_ticks = ( g_psg_scope_frame_counter > g_psg_scope_time_base )
                               ? ( g_psg_scope_frame_counter - g_psg_scope_time_base ) : 0u;
    snprintf ( s_status_time, sizeof ( s_status_time ), "%s: %.2f s", _( "Time" ), (double) rec_ticks / PSG_SCOPE_FRAMES_PER_SECOND );
    char notes[ 64 ];
    snprintf ( notes, sizeof ( notes ), _( "Notes: %u" ), psg_audio_scope_total_notes ( ) );
    char right[ 160 ];
    snprintf ( right, sizeof ( right ), "%s   %s", s_status_time, notes );

    const bool paused = EMULATOR_TEST_PAUSED;
    const char *left = paused ? _( "Emulation paused, nothing is captured" ) : _( "Capturing" );
    en_UI_STATUS tone = UI_STATUS_IDLE;
    if ( g_psg_export.status[ 0 ] && ImGui::GetTime ( ) < g_psg_export.status_until )
    {
        left = g_psg_export.status;
        tone = UI_STATUS_OK;
    }
    ui_statusline_led ( paused ? UI_STATUS_IDLE : UI_STATUS_OK, left, tone, right );
    ui_test_mark ( "psg.status" );
    ui_statusline_right_tooltip ( _( "Emulated time recorded by the scope since it started or since Clear" ) );
}

/**
 * @brief Souborové dialogy exportu, modál Export error, modál chyby logů a dotaz před smazáním záznamu.
 *
 * Potvrzený dialog vykoná export (psg_scope_export_run()); dotaz Clear
 * potvrzený tlačítkem nebo Enterem smaže záznam, Esc a Cancel nic.
 *
 * @pre Uvnitř okna, každý snímek na stejné úrovni zásobníku ID.
 */
static void psg_scope_render_dialogs ( void )
{
    if ( ui_file_dialog_display ( "PSGScopeExportCSV" ) )
    {
        if ( ImGuiFileDialog::Instance ( )->IsOk ( ) )
        {
            const std::string file_path = ImGuiFileDialog::Instance ( )->GetFilePathName ( );
            psg_scope_export_run ( false, file_path.c_str ( ) );
        }
        ImGuiFileDialog::Instance ( )->Close ( );
        g_psg_export.csv_dialog_open = false;
    }
    if ( ui_file_dialog_display ( "PSGScopeExportMIDI" ) )
    {
        if ( ImGuiFileDialog::Instance ( )->IsOk ( ) )
        {
            const std::string file_path = ImGuiFileDialog::Instance ( )->GetFilePathName ( );
            psg_scope_export_run ( true, file_path.c_str ( ) );
        }
        ImGuiFileDialog::Instance ( )->Close ( );
        g_psg_export.midi_dialog_open = false;
    }

#ifdef MZTEST_HEADLESS
    if ( g_psg_export.error_open ) s_test_error_shown = true;
#endif
    (void) ui_message_modal ( "PSGScopeExportError", &g_psg_export.error_open, _( "Export error" ), g_psg_export.err_text );
    (void) ui_message_modal ( "PSGScopeLogError", &g_psg_log.error_open, _( "Log error" ), g_psg_log.error_text );

    char text[ 320 ];
    snprintf ( text, sizeof ( text ),
               _( "The %u recorded notes and the history of the strips are deleted. Logs and exported files stay." ),
               psg_audio_scope_total_notes ( ) );
    if ( ui_confirm_modal ( "psg_scope_confirm_clear", &g_psg_export.confirm_clear, _( "Clear Recorded Notes?" ), text,
                            _L ( "Clear###PSGScopeClearConfirm" ), true ) == 1 )
        psg_audio_scope_clear_all ( );
}

/**
 * @brief Výška plochy piano rollu a pásů kanálů pro výšku obsahu oddílů.
 *
 * Pevné části (hlavičky oddílů, popisky kanálů, mezery, lišta rozsahu) se
 * odečtou; piano roll dostane PSG_SCOPE_ROLL_SHARE zbytku (v mezích
 * PSG_SCOPE_ROLL_MIN_H až PSG_SCOPE_ROLL_MAX_H, bez otevřených kanálů vše),
 * kanály se rozdělí o zbytek (průběh PSG_SCOPE_WAVE_SHARE, obálka zbytek)
 * v mezích min a max. Nevejdou-li se ani minima, oblast oddílů roluje.
 *
 * @param avail_h     Výška oblasti oddílů v px.
 * @param chips       Počet čipů (1 nebo 2).
 * @param open_ch     Počet kanálů v rozbalených oddílech čipů.
 * @param roll_open   Oddíl piano rollu je rozbalený.
 * @param[out] wave_h Výška pásu průběhu v px.
 * @param[out] env_h  Výška pásu obálky v px.
 * @param[out] roll_h Výška plochy piano rollu v px (0 = sbalený).
 * @pre Uvnitř snímku ImGui (výška řádku textu).
 */
static void psg_scope_layout ( float avail_h, unsigned chips, unsigned open_ch, bool roll_open, float *wave_h, float *env_h, float *roll_h )
{
    const float sec_h = floorf ( ui_px ( PSG_SCOPE_SECTION_H ) );
    const float ch_fixed = ImGui::GetTextLineHeight ( ) + 2.0f * floorf ( ui_px ( PSG_SCOPE_STRIP_GAP ) ) + floorf ( ui_px ( PSG_SCOPE_CHANNEL_GAP ) );
    float fixed = (float) ( chips + 1u ) * sec_h + (float) open_ch * ch_fixed;
    if ( roll_open ) fixed += ui_px ( UI_CONTROL_H ) + floorf ( ui_px ( UI_ROW_GAP ) );
    float rest = avail_h - fixed;
    if ( rest < 0.0f ) rest = 0.0f;
    float roll = 0.0f;
    if ( roll_open )
    {
        roll = ( open_ch == 0u ) ? rest : rest * PSG_SCOPE_ROLL_SHARE;
        if ( roll < ui_px ( PSG_SCOPE_ROLL_MIN_H ) ) roll = ui_px ( PSG_SCOPE_ROLL_MIN_H );
        if ( open_ch > 0u && roll > ui_px ( PSG_SCOPE_ROLL_MAX_H ) ) roll = ui_px ( PSG_SCOPE_ROLL_MAX_H );
    }
    const float per = ( open_ch > 0u ) ? ( rest - roll ) / (float) open_ch : 0.0f;
    float w = floorf ( per * PSG_SCOPE_WAVE_SHARE );
    float e = floorf ( per - w );
    if ( w < ui_px ( PSG_SCOPE_WAVE_MIN_H ) ) w = floorf ( ui_px ( PSG_SCOPE_WAVE_MIN_H ) );
    if ( w > ui_px ( PSG_SCOPE_WAVE_MAX_H ) ) w = floorf ( ui_px ( PSG_SCOPE_WAVE_MAX_H ) );
    if ( e < ui_px ( PSG_SCOPE_ENV_MIN_H ) ) e = floorf ( ui_px ( PSG_SCOPE_ENV_MIN_H ) );
    if ( e > ui_px ( PSG_SCOPE_ENV_MAX_H ) ) e = floorf ( ui_px ( PSG_SCOPE_ENV_MAX_H ) );
    *wave_h = w;
    *env_h = e;
    *roll_h = roll;
}

void imgui_psg_audio_scope_window ( bool *p_open )
{
#ifdef MZTEST_HEADLESS
    s_test_tooltip_shown = false;
    s_test_bar_valid = false;
#endif
    const bool stereo = g_psg_module.stereo;
    const unsigned chips = stereo ? 2u : 1u;
    const st_UI_WINDOW_SPEC spec = { _( "PSG Audio Scope###PSGAudioScope" ), "PSGAudioScope", PSG_SCOPE_WIN_W,
                                     stereo ? PSG_SCOPE_WIN_H_STEREO : PSG_SCOPE_WIN_H, PSG_SCOPE_WIN_MIN_W, PSG_SCOPE_WIN_MIN_H,
                                     ImGuiWindowFlags_NoCollapse, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_TOOL };
    if ( !ui_window_begin ( &spec, p_open ) )
    {
        ui_window_end ( );
        return;
    }
    /* Esc zavře okno (ne pod dotazem, dialogem ani při psaní tempa); logy píší dál podle zaškrtávátek */
    if ( ui_window_escape_pressed ( ) )
    {
        if ( p_open ) *p_open = false;
        ui_window_end ( );
        return;
    }

    psg_scope_render_toolbar ( );

    ImGui::PushStyleVar ( ImGuiStyleVar_ItemSpacing, ImVec2 ( ImGui::GetStyle ( ).ItemSpacing.x, 0.0f ) );
    const float bottom_h = psg_scope_logs_height ( ) + ui_statusline_height ( );
    if ( ImGui::BeginChild ( "##PSGScopeContent", ImVec2 ( 0.0f, -bottom_h ), ImGuiChildFlags_None, ImGuiWindowFlags_None ) )
    {
        unsigned open_ch = 0u;
        for ( unsigned chip = 0; chip < chips; ++chip )
            if ( s_open_chip[ chip ] ) open_ch += PSG_CHANNELS_COUNT;
        float wave_h, env_h, roll_h;
        psg_scope_layout ( ImGui::GetContentRegionAvail ( ).y, chips, open_ch, s_open_roll, &wave_h, &env_h, &roll_h );

        static const char *const chip_ids[ PSG_MAX_COUNT ] = { "##psg_sec_chip0", "##psg_sec_chip1" };
        for ( unsigned chip = 0; chip < chips; ++chip )
        {
            const char *caption = !stereo ? _( "PSG (chip 0)" ) : ( chip == 0u ? _( "PSG Left (chip 0)" ) : _( "PSG Right (chip 1)" ) );
            psg_scope_section ( chip_ids[ chip ], caption, &s_open_chip[ chip ] );
            if ( !s_open_chip[ chip ] ) continue;
            for ( unsigned ch = 0; ch < PSG_CHANNELS_COUNT; ++ch ) psg_scope_render_channel ( chip, ch, wave_h, env_h );
        }

        psg_scope_section ( "##psg_sec_roll", _( "Piano roll" ), &s_open_roll );
        if ( s_open_roll )
        {
            psg_scope_render_roll_bar ( );
            /* plocha dostane, co ve vnitřní oblasti zbylo (dorovná zaokrouhlení rozvržení i pásy kanálů
             * na své největší výšce), nejméně výšku z rozvržení */
            float h = ImGui::GetContentRegionAvail ( ).y;
            if ( h < roll_h ) h = roll_h;
            psg_scope_render_piano_roll ( floorf ( h ) );
        }
    }
    ImGui::EndChild ( );
    ui_test_mark ( "psg.content" );
    psg_scope_render_logs ( );
    ImGui::PopStyleVar ( );

    psg_scope_render_statusline ( );
    psg_scope_render_dialogs ( );
    ui_window_end ( );
}

/* ===================================================================== */
/* Přístup pro testy                                                      */
/* ===================================================================== */

#ifdef MZTEST_HEADLESS
extern "C" const char *psg_audio_scope_test_status_time ( void )
{
    return s_status_time;
}

extern "C" void psg_audio_scope_test_export ( bool midi, const char *path )
{
    s_test_error_shown = false;
    psg_scope_export_run ( midi, path );
}

extern "C" void psg_audio_scope_test_fail_stage ( int stage )
{
    s_psg_export_test_fail = stage;
}

extern "C" void psg_audio_scope_test_export_report ( st_PSG_SCOPE_TEST_EXPORT *out )
{
    memset ( out, 0, sizeof ( *out ) );
    out->error_shown = s_test_error_shown;
    /* první řádek textu modálu = příčina, zbytek = soubor a systémová chyba */
    const char *nl = strchr ( g_psg_export.err_text, '\n' );
    const size_t first = nl ? (size_t) ( nl - g_psg_export.err_text ) : strlen ( g_psg_export.err_text );
    g_strlcpy ( out->error_line, g_psg_export.err_text,
                first + 1 < sizeof ( out->error_line ) ? first + 1 : sizeof ( out->error_line ) );
    g_strlcpy ( out->error_detail, nl ? nl : "", sizeof ( out->error_detail ) );
    g_strlcpy ( out->status, g_psg_export.status, sizeof ( out->status ) );
}

extern "C" void psg_audio_scope_test_set_range ( int range )
{
    s_range_idx = range;
}

extern "C" void psg_audio_scope_test_logs ( st_PSG_SCOPE_TEST_LOGS *out )
{
    *out = s_test_logs;
    for ( int i = 0; i < PSG_SCOPE_LOG_COUNT; ++i )
    {
        out->rec[ i ] = ( psg_scope_log_state ( i ) == UI_STATUS_REC );
        out->rows[ i ] = psg_scope_log_rows ( i );
    }
    g_strlcpy ( out->open_uri, s_test_open_uri, sizeof ( out->open_uri ) );
}

extern "C" bool psg_audio_scope_test_confirm_open ( void )
{
    return g_psg_export.confirm_clear;
}

extern "C" bool psg_audio_scope_test_tooltip_shown ( void )
{
    return s_test_tooltip_shown;
}

extern "C" const char *psg_audio_scope_test_channel_label ( unsigned chip, unsigned ch )
{
    if ( chip >= PSG_MAX_COUNT || ch >= PSG_CHANNELS_COUNT ) return "";
    return s_test_channel_label[ chip ][ ch ];
}

extern "C" bool psg_audio_scope_test_bar_rect ( float out[ 4 ] )
{
    for ( int i = 0; i < 4; i++ ) out[ i ] = s_test_bar[ i ];
    return s_test_bar_valid;
}

extern "C" void psg_audio_scope_test_get_ui ( int *tempo, int *range )
{
    *tempo = g_psg_export.tempo_bpm;
    *range = s_range_idx;
}
#endif

#else /* HAVE_PSG == 0: MZ-700 PSG nemá, volby okna nejsou */

extern "C" void imgui_psg_audio_scope_window_cfg_init ( void )
{
}

#endif /* HAVE_PSG >= 1 */
