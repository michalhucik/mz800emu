/**
 * @file psg_audio_scope_window.h
 * @brief Debugger: okno PSG Audio Scope - slyšitelný výstup PSG SN76489 v čase (veřejné API).
 *
 * Samostatné okno (rozhodnutí D12 bod 9); liší se od PSG State
 * (`psg_window.h`, okamžitý stav čipu). Sběr dat dělá psg_audio_scope_tick()
 * každý snímek UI i se zavřeným oknem: ring 600 vzorků na kanál (obálka)
 * a záznam not (1024 not na kanál; piano roll, export CSV a MIDI). Okno
 * ukazuje pásy kanálů (schéma průběhu a obálka), piano roll, oddíl LOGS
 * (logy píší podle zaškrtávátek i se zavřeným oknem) a stavový řádek.
 * Popis kreslení a exportu je v psg_audio_scope_window.cpp.
 *
 * Viditelnost drží `g_gui->showPsgAudioScopeWindow`.
 *
 * Arch guard: funkce okna a sběru existují jen pro `HAVE_PSG >= 1` (MZ-700
 * PSG nemá; imgui_psg_audio_scope_window_cfg_init() je tam prázdná).
 *
 * License: GPLv3.
 */

#ifndef PSG_AUDIO_SCOPE_WINDOW_H
#define PSG_AUDIO_SCOPE_WINDOW_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * @brief Kapacita ring bufferu attn change pointů per nota.
 *
 * Drží absolutní pxCLK timestamp + attn hodnotu vždy, když se attn během
 * běžící noty změní (= mimo note_on a note_off, ty jsou implicitní).
 * Při překročení se nejstarší pointy přepisují (ring overwrite) a flag
 * `attn_history_overflowed` je nastaven na true.
 *
 * Volba 32: pokrývá běžné případy (vibrato 4-6 cyklů, fade-out ramp 8-16
 * kroků). Pro 1-bit PCM modulaci (Picture Show, ~4-8 kHz) tato kapacita
 * pokrývá posledních ~4 ms aktivity, zbytek se ztrácí (overflowed flag).
 */
#define PSG_SCOPE_MAX_ATTN_POINTS  32u

/**
 * @brief Jeden bod volume envelope (attn change během noty).
 *
 * Snapshot okamžiku, kdy state machine detekovala změnu attn na běžícím
 * kanále. Zachycen v `psg_audio_scope_tick()` mezi note_on a note_off.
 *
 * Časový základ shodný s `st_PSG_SCOPE_NOTE_EVENT::t_on/t_off`
 * (pxCLK total ticks, gdg timebase).
 */
typedef struct st_PSG_SCOPE_ATTN_POINT
{
    uint64_t t_ticks;     /**< Absolutní pxCLK tick okamžiku změny. */
    uint8_t  attn;        /**< Nová hodnota attn (0..15). */
    uint8_t  reserved[3]; /**< Padding na 16 B, future use. */
} st_PSG_SCOPE_ATTN_POINT;

/**
 * @brief Záznam jedné detekované noty (note on/off pár) z PSG kanálu.
 *
 * Vyplňuje state machine v `psg_audio_scope_tick()` při přechodu z hraní
 * do ticha (= note_off uzavře záznam zahájený předchozím note_on).
 *
 * Časové údaje `t_on` / `t_off` jsou hodnoty `gdg_get_total_ticks()` v
 * okamžiku přechodu (= pxCLK monotonní timebase, 17.7345 MHz pro MZ-800).
 * Pro MIDI/CSV export se konvertují na sekundy přes dělení `GDGCLK_REAL_TICKS_PER_SEC`,
 * což je nezávislé na frekvenci UI render loopu (60/75/144 Hz monitor).
 *
 * Invarianty:
 *  - `t_off >= t_on` (note_off vždy nastane po note_on).
 *  - `midi_pitch` v rozsahu 0..127 pro TONE, -1 pro NOISE.
 *  - `cents_detune` v rozsahu -50..+50 (zaokrouhleno k nejbližší
 *    rovnoměrně temperované notě).
 *  - `velocity` v rozsahu 0..127 (MIDI standard) odvozená z `attn`
 *    na okamžiku note_on jako `round(127 * (1 - attn/15))`.
 *  - `channel` 0..3, `chip` 0..1 (0 = mono/levý, 1 = pravý).
 */
typedef struct st_PSG_SCOPE_NOTE_EVENT
{
    uint64_t t_on;          /**< pxCLK total ticks v okamžiku note_on (gdg timebase). */
    uint64_t t_off;         /**< pxCLK total ticks v okamžiku note_off (gdg timebase). */
    int      midi_pitch;    /**< 0..127 MIDI, -1 = NOISE kanál. */
    int      cents_detune;  /**< -50..+50 cents od nejbližší noty (TONE), 0 pro NOISE. */
    uint8_t  velocity;      /**< 0..127 MIDI velocity z attn na note_on. */
    uint8_t  channel;       /**< Index kanálu 0..3. */
    uint8_t  chip;          /**< Index chipu 0..1 (0 = mono/levý). */
    uint8_t  reserved;      /**< Padding, future use. */

    /* Volume envelope tracking (CC 7 export + piano roll vizualizace). */

    /**
     * @brief Ring buffer attn change pointů během běžící noty.
     *
     * Pole se plní pouze pokud se attn během běhu noty mění (= mimo
     * note_on/note_off, ty jsou implicitní). Pořadí v poli odpovídá
     * pořadí příchodu (ring s wrap-around přes `attn_history_head`).
     */
    st_PSG_SCOPE_ATTN_POINT attn_history[PSG_SCOPE_MAX_ATTN_POINTS];

    uint8_t  attn_history_count;     /**< Aktuální plnost ringu (0..PSG_SCOPE_MAX_ATTN_POINTS). */
    uint8_t  attn_history_head;      /**< Index dalšího zápisu (po overflow se točí). */
    bool     attn_history_overflowed;/**< true = od note_on jsme přepsali aspoň jeden starý point. */
    uint8_t  attn_last_seen;         /**< Poslední pozorovaný attn pro detekci změny (0..15). */
} st_PSG_SCOPE_NOTE_EVENT;

/**
 * @brief Vrátí celkový počet uzavřených note eventů přes všechny (chip, ch).
 *
 * Pomocná funkce pro status display ("Notes recorded: N"). Suma per-kanál
 * `count` ring bufferů. Pro detail per kanál je interní API .cpp (F4
 * piano roll bude číst přímo přes interní API).
 *
 * @return Suma uzavřených notu přes všechny kanály (0 pokud nic).
 */
unsigned psg_audio_scope_total_notes(void);

/**
 * @brief Vykreslí okno PSG Audio Scope (rám ui_window_begin() s ID `PSGAudioScope`).
 *
 * Lišta (Export MIDI..., Export CSV..., Tempo BPM, Clear...), sbalovací
 * oddíly čipů a piano rollu, oddíl LOGS a stavový řádek; Esc okno zavře
 * (ne pod dotazem, dialogem ani při psaní tempa), globální zkratky platí
 * i při fokusu okna (ui_window_end()). Výchozí velikost 720 x 860 logických
 * px (stereo 720 x 1000), nejmenší 560 x 600. Volá se jen pro otevřené okno;
 * sběr dat obstarává psg_audio_scope_tick() zvlášť.
 *
 * Pokud build je MZ-700 (HAVE_PSG == 0), funkce se vůbec nedefinuje a
 * volání odjinud musí být guardované shodným `#if HAVE_PSG >= 1`.
 *
 * @param p_open  Příznak otevření (typicky `&g_gui->showPsgAudioScopeWindow`);
 *                křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_psg_audio_scope_window(bool *p_open);

/**
 * @brief Snapshot tick - uloží aktuální PSG mirror hodnoty do ring bufferu.
 *
 * Volá se z UI render loopu (`main_window.cpp`) jednou per ImGui frame.
 * Side-effect free vůči emulátoru - čte pouze přes `psg_mirror_*` gettery.
 *
 * Volá se z UI loopu **bezpodmínečně** (= i když je okno zavřené), aby
 * ring buffer průběžně obsahoval posledních 600 snímků UI (při 60 Hz asi 10 s). Vnitřně
 * funkce dělá no-op pokud je emulátor v pauze (`EMULATOR_TEST_PAUSED`)
 * - jinak by se push do ring bufferu vyrobil phantom samples (stejný
 * attn/divider opakovaně, ale frame counter běží), což by po unpause
 * vyrobilo nepravdivé note durations. Po unpause sampling pokračuje od
 * kde skončil (bez time gap).
 *
 * Okno samotné jen renderuje aktuální stav ringu. Overhead 4-8 vzorků
 * per frame je zanedbatelný.
 *
 * V MZ-700 buildu se funkce nedefinuje (HAVE_PSG == 0).
 */
void psg_audio_scope_tick(void);

/**
 * @brief Naplní záznam not ukázkovými notami (prohlídka oken, testy, měření výkonu piano rollu).
 *
 * Smaže dosavadní noty všech kanálů a do každého kanálu každého čipu
 * (MZ-800 mono jeden čip, stereo dva) zapíše @p per_channel uzavřených not
 * rovnoměrně rozložených v posledních @p span_s sekundách emulovaného času:
 * kanály 0 až 2 tóny v různých výškách, kanál 3 šum, každá čtvrtá nota se
 * dvěma změnami hlasitosti. Časová osa okna se posune na konec rozsahu
 * (nejméně na @p span_s, když emulace ještě neběžela).
 *
 * @param per_channel Počet not na kanál (nejvýš kapacita záznamu 1024; 0 = jen smazat).
 * @param span_s      Rozsah v sekundách (<= 0 = 10 s).
 * @post Vzorky obálky se nemění; další tick pokračuje od skutečného času emulace.
 * @pre UI vlákno.
 */
void psg_audio_scope_demo_fill(unsigned per_channel, double span_s);

/**
 * @brief Otevře nebo zavře dotaz před smazáním záznamu (jako Clear... se záznamem not); prohlídka oken.
 * @param open true = otevřít dotaz (zobrazí se v příštím snímku otevřeného okna), false = zavřít bez smazání.
 * @pre UI vlákno.
 */
void psg_audio_scope_request_confirm_clear(bool open);

/**
 * @brief Zaregistruje INI sekci okna [PSG_SCOPE_UI] v hlavní konfiguraci a načte z ní volby.
 *
 * Volby: tempo MIDI exportu (`tempo_bpm`) a rozsah piano rollu (`range`).
 * Volá se jednou při startu UI (sdlapp_imgui_video.cpp), i v režimu
 * --headless, aby uložení INI sekci nepřepsalo. Druhé volání nic nedělá.
 * V sestavě bez PSG (MZ-700) nedělá nic.
 *
 * @pre g_cfgmain existuje (cfgmain proběhl).
 * @post Tempo a rozsah mají hodnoty z INI (nebo výchozí 120 BPM a posledních 10 s).
 */
void imgui_psg_audio_scope_window_cfg_init(void);

/**
 * @brief Zaregistruje prvky voleb okna do daného modulu konfigurace (testy, imgui_psg_audio_scope_window_cfg_init()).
 *
 * Prvky: `tempo_bpm` (UNSIGNED 40 až 300, výchozí 120) a `range`
 * (UNSIGNED 0 až 2: posledních 10 s, posledních 30 s, vše; výchozí 0).
 * Registrace propaguje výchozí hodnoty a převezme je do okna.
 *
 * @param cmod Modul konfigurace (st_CFGMODULE*); NULL = nic.
 * @post Volby okna jsou svázané s prvky modulu (propagace a uložení).
 */
void psg_audio_scope_register_persistence(void *cmod);

/**
 * @brief Převezme do okna hodnoty voleb po propagaci modulu (cfgmodule_propagate()), testy.
 * @post Tempo a rozsah okna odpovídají hodnotám prvků (oříznuté do rozsahu).
 */
void psg_audio_scope_cfg_reload(void);

#ifdef MZTEST_HEADLESS
/**
 * @brief Jen testy: zvolí časový rozsah piano rollu.
 * @param range 0 = posledních 10 s, 1 = posledních 30 s, 2 = vše.
 */
void psg_audio_scope_test_set_range(int range);

/** @brief Jen testy: počet logů okna (Log samples, Log events, Log writes). */
#define PSG_SCOPE_TEST_LOGS 3

/**
 * @brief Jen testy: co oddíl LOGS okna ukázal v posledním nakresleném snímku.
 *
 * Index logu: 0 = Log samples, 1 = Log events, 2 = Log writes.
 *
 * @invariant Všechny řetězce ukončené nulou.
 */
typedef struct st_PSG_SCOPE_TEST_LOGS
{
    char folder[ 512 ];                       /**< Ukázaná složka logů ("" = žádná). */
    char file[ PSG_SCOPE_TEST_LOGS ][ 256 ];  /**< Ukázané jméno souboru logu ("" = žádné). */
    char size[ PSG_SCOPE_TEST_LOGS ][ 48 ];   /**< Ukázaná velikost souboru ("" = žádná). */
    bool rec[ PSG_SCOPE_TEST_LOGS ];          /**< Kontrolka záznamu svítí (log zapisuje). */
    unsigned rows[ PSG_SCOPE_TEST_LOGS ];     /**< Řádky zapsané od zapnutí logu (stav logu, i se zavřeným oknem). */
    char open_uri[ 600 ];                     /**< URI poslední žádosti "otevřít složku" ("" = žádná). */
} st_PSG_SCOPE_TEST_LOGS;

/**
 * @brief Jen testy: stav oddílu LOGS (viz st_PSG_SCOPE_TEST_LOGS).
 * @param out Výstup (nesmí být NULL).
 */
void psg_audio_scope_test_logs(st_PSG_SCOPE_TEST_LOGS *out);

/**
 * @brief Jen testy: je otevřený dotaz před smazáním záznamu (Clear)?
 * @return true = ano.
 */
bool psg_audio_scope_test_confirm_open(void);

/**
 * @brief Jen testy: ukázala se v posledním snímku okna bublina noty piano rollu?
 * @return true = ano.
 */
bool psg_audio_scope_test_tooltip_shown(void);

/**
 * @brief Jen testy: popisek kanálu, jak ho okno naposledy nakreslilo (např. "Channel 3 (NOISE)").
 * @param chip Index čipu (0 nebo 1).
 * @param ch   Index kanálu (0 až 3).
 * @return Text popisku; "" = kanál se ještě nekreslil nebo index mimo rozsah. Platí do dalšího kreslení okna.
 */
const char *psg_audio_scope_test_channel_label(unsigned chip, unsigned ch);

/**
 * @brief Jen testy: obdélník prvního pruhu noty nakresleného v posledním snímku okna.
 * @param out Výstup x0, y0, x1, y1 v px obrazovky (nesmí být NULL).
 * @return true = nějaký pruh se nakreslil.
 */
bool psg_audio_scope_test_bar_rect(float out[ 4 ]);

/**
 * @brief Jen testy: tempo MIDI a rozsah piano rollu, jak je okno právě má.
 * @param tempo Výstup BPM (nesmí být NULL).
 * @param range Výstup rozsahu 0..2 (nesmí být NULL).
 */
void psg_audio_scope_test_get_ui(int *tempo, int *range);

/**
 * @brief Jen testy (MZTEST_HEADLESS): první údaj stavového řádku z posledního nakresleného snímku okna.
 * @return Text ukončený nulou (prázdný, dokud se okno nenakreslilo); platí do dalšího snímku.
 * @pre UI vlákno.
 */
const char *psg_audio_scope_test_status_time(void);

/**
 * @brief Jen testy: výsledek exportu, jak ho okno ukázalo uživateli.
 *
 * @invariant Všechny řetězce ukončené nulou.
 */
typedef struct st_PSG_SCOPE_TEST_EXPORT
{
    bool error_shown;        /**< Modál Export error se nakreslil. */
    char error_line[ 160 ];  /**< První řádek modálu (příčina). */
    char error_detail[ 600 ]; /**< Podrobnost modálu (soubor, systémová chyba). */
    char status[ 300 ];      /**< Hláška úspěchu ve stavovém řádku ("" = žádná). */
} st_PSG_SCOPE_TEST_EXPORT;

/**
 * @brief Jen testy: vykoná export do souboru jako potvrzený souborový dialog.
 * @param midi true = MIDI, false = CSV.
 * @param path Cílový soubor (UTF-8).
 * @pre UI vlákno; výsledek ukáže okno v dalších snímcích.
 */
void psg_audio_scope_test_export(bool midi, const char *path);

/**
 * @brief Jen testy: export napodobí chybu v daném kroku zápisu.
 * @param stage 0 = žádná, 1 = otevření, 2 = zápis, 3 = zavření.
 */
void psg_audio_scope_test_fail_stage(int stage);

/**
 * @brief Jen testy: co okno ukázalo k poslednímu exportu (modál chyby, hláška úspěchu).
 * @param out Výstup (nesmí být NULL).
 */
void psg_audio_scope_test_export_report(st_PSG_SCOPE_TEST_EXPORT *out);
#endif

#ifdef __cplusplus
}
#endif

#endif /* PSG_AUDIO_SCOPE_WINDOW_H */
