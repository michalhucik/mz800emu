/*
 * debugger_window.cpp - Okno Debugger (ImGui)
 *
 * PŘEHLED
 * =======
 * Hlavní okno ladění MZ-800 / MZ-700 / MZ-1500 s výpisem Disassembly #1.
 * Shora dolů:
 *
 *  ┌──────────────────────────────────────────────────┐
 *  │ File  Windows  Emulation  Settings               │ ← nabídková lišta (dbg_topmenu.cpp)
 *  │ [>][||] | [F8][F7][F4] | [BP][MEM][DASM]         │ ← lišta ikon (dbg_iconbar.cpp)
 *  │ hlavička výpisu, historie, výpis, šoupátko       │ ← dbg_disassembled.cpp
 *  │ ● Paused | Loaded GAME.MZF: ...                  │ ← stavový řádek
 *  └──────────────────────────────────────────────────┘
 *
 * Rám okna je sdílený ui_window_begin() / ui_window_end(): stabilní ID
 * (dřívější anglické jméno okna, poloha z imgui.ini platí dál), přeložený
 * titulek, nejmenší velikost, strop podle monitoru, Esc a globální zkratky.
 *
 * SYNCHRONIZACE S EMULÁTOREM
 * ==========================
 * - Stav emulace: EMULATOR_TEST_PAUSED (g_emulator.paused)
 * - Viditelnost okna: g_gui->showDebuggerWindow (zapisuje jen vlákno UI)
 * - Zásah breakpointu (vlákno emulátoru): jen čekající požadavek
 *   ui_debugger_request_show_main_window(); okno a okna pracoviště otevře
 *   vlákno UI na začátku snímku (ui_debugger_take_show_request())
 * - Aktivita v jádru: g_debugger.active - drží se s viditelností okna
 * - UI stav: g_dbg_ui (DebuggerUIState) - focus, výběr, obnova dat
 *
 * Při prvním otevření okna (initialized == false) se zavolá
 * debugger_ui_state_init() a výpis jde na PC (dbg_disassembled_cpu_sync(),
 * rozhoduje dbg_focus_sync_frame(); čekající skok z jiného okna má před
 * adresou PC přednost).
 *
 * Při každém snímku otevřeného okna: když g_debugger.active == 0 (rozjetí
 * příznaku a okna, např. po MCP debugger_deactivate), nastaví se
 * g_debugger.active = 1 a přepočet callbacků se pošle emu vláknu
 * (dbg_ui_debugger_state_recompute).
 *
 * Při zavření okna: debugger_hide_main_window_request() (g_debugger.active
 * = 0 a přepočet callbacků na emu vlákně) a zavření souborových dialogů okna.
 *
 * KLÁVESOVÉ ZKRATKY
 * =================
 * - Esc: zavře okno (ne při psaní do pole a ne Esc, který zavírá nabídku)
 * - F5 Continue, Ctrl+F5 Pause, F7 Step Into, F8 Step Over, F4 Run to Cursor
 *   (dbg_iconbar_step_keys(): bez Alt, ne pod popupem)
 * - Ctrl+R: Forced Full Screen Refresh
 * - globální zkratky emulátoru (Alt+P, Alt+M, Alt+B, Alt+D, F12, ...) přes
 *   ui_window_end()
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
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdio.h>

#include "libs/imgui/imgui.h"
#include "i18n.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "emulator/emulator.h"
#include "debugger/debugger.h"
#include "ui-imgui/topmenu/topmenu.h"
#include "mzarch/mzarch.h"
#include "libs/cpu-z80/z80.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"

#include "debugger_window.h"
#include "debugger_state.h"
#include "dbg_focus_sync.h"
#include "menu/dbg_topmenu.h"
#include "menu/dbg_load_mzf.h"
#include "iconbar/dbg_iconbar.h"
#include "sections/dbg_disassembled.h"
#include "dbgapi_helpers.h"


/**
 * @brief Výchozí výška okna v logických px (jen okno bez záznamu v imgui.ini).
 *
 * Dřív 517 s lištou ikon dole (rezerva 43 px při 1,0); lišta nahoře a
 * stavový řádek berou 36 + 28 px, o 21 px víc, výpis tak má stejnou výšku
 * jako dřív (změřeno testem ui-d12e-debugger, MZTEST_D12E_MARKS=1).
 */
#define DBG_WINDOW_DEFAULT_H 538.0f
/** @brief Nejmenší výška okna v logických px (lišty, pár řádků výpisu, stavový řádek). */
#define DBG_WINDOW_MIN_H 240.0f


/*
 * DBG Workplace - aplikuje persistované workplace flagy g_debugger.wp_*
 * na g_gui->show* flagy. Volá se ze show/hide hlavního okna debuggeru:
 *  - show: open=true → pro každý wp_* flag = 1 nastavit odpovídající
 *    show* = true.
 *  - hide: open=false → pro každý wp_* flag = 1 nastavit show* = false.
 *
 * Pokud user mezitím okno otevřel/zavřel mimo workplace logiku, příští
 * toggle hlavního okna ho zarovná zpět dle workplace preference.
 */
static void dbg_workplace_apply(bool open)
{
    if (g_debugger.wp_cpu_registers)   g_gui->showCpuWindow         = open;
    if (g_debugger.wp_memory_map)      g_gui->showMemoryMapWindow   = open;
    if (g_debugger.wp_stack_monitor)   g_gui->showStackWindow       = open;
    if (g_debugger.wp_callstack)       g_gui->showCallstackWindow   = open;
    if (g_debugger.wp_breakpoints)     g_gui->showBreakpointsWindow = open;
    if (g_debugger.wp_watch)           g_gui->showWatchWindow       = open;
    if (g_debugger.wp_membrowser)      g_gui->showMemoryBrowserWindow = open;
    /* V3 multi-view: workplace příznaky pro sekundární okna Memory Browser. */
    for (int i = 0; i < 4; i++)
    {
        if (g_debugger.wp_membrowser_extra[i])
            g_gui->showMemoryBrowserWindowExtra[i] = open;
    };
    if (g_debugger.wp_profiler)        g_gui->showProfilerWindow    = open;
    if (g_debugger.wp_bookmarks)       g_gui->showBookmarksWindow   = open;
    if (g_debugger.wp_symbols)         g_gui->showSymbolsWindow     = open;
    if (g_debugger.wp_variables)       g_gui->showVarsWindow        = open;
    /* Per-chip-panels: per-chip detail okna do workplace. CTC + PPI ve
     * všech archech, Z80 PIO + PSG jen MZ-800 / MZ-1500. */
    if (g_debugger.wp_show_ctc)        g_gui->showCtcStateWindow    = open;
    if (g_debugger.wp_show_ppi)        g_gui->showPpiStateWindow    = open;
#if HAVE_PIOZ80
    if (g_debugger.wp_show_pioz80)     g_gui->showPiozStateWindow   = open;
#endif
#if HAVE_PSG >= 1
    if (g_debugger.wp_show_psg)            g_gui->showPsgStateWindow         = open;
    if (g_debugger.wp_show_psg_audio_scope) g_gui->showPsgAudioScopeWindow   = open;
#endif
    /* gdg-panel F1 scaffold: GDG je ve všech 3 archech, žádný guard. */
    if (g_debugger.wp_show_gdg)        g_gui->showGdgStateWindow    = open;
    for (int i = 0; i < 4; i++)
    {
        if (g_debugger.wp_disasm_extra[i])
            g_gui->showDisasmExtraWindow[i] = open;
    };
}


/**
 * @brief Čekající požadavek jádra na otevření okna debuggeru (0 = žádný, 1 = čeká).
 *
 * Nastavuje ho vlákno emulátoru (ui_debugger_request_show_main_window() ze
 * zásahu breakpointu), vyřizuje vlákno UI na začátku snímku
 * (ui_debugger_take_show_request()). Přístup jen atomicky (g_atomic_int_*).
 */
static gint s_show_request = 0;


/**
 * @brief Otevře okno debuggeru a okna pracoviště (příznaky wp_*).
 *
 * Nastaví g_gui->showDebuggerWindow a příznaky oken pracoviště
 * (dbg_workplace_apply()). Aktivitu jádra (g_debugger.active, přepočet
 * callbacků) neřeší - to dělá volající (debugger_show_main_window_request()).
 *
 * @pre Vlákno UI (zapisuje g_gui); g_gui platný.
 * @post g_gui->showDebuggerWindow == true.
 */
void ui_debugger_show_main_window(void)
{
    g_gui->showDebuggerWindow = true;
    dbg_workplace_apply(true);
}

/**
 * @brief Zavře okno debuggeru a okna pracoviště (příznaky wp_*).
 *
 * Volá ho debugger_hide_main_window_request() (Esc, Alt+D, File > Hide,
 * zavření okna).
 *
 * @pre Vlákno UI (zapisuje g_gui); g_gui platný.
 * @post g_gui->showDebuggerWindow == false.
 */
void ui_debugger_hide_main_window(void)
{
    g_gui->showDebuggerWindow = false;
    dbg_workplace_apply(false);
}


void ui_debugger_request_show_main_window(void)
{
    g_atomic_int_set(&s_show_request, 1);
}


bool ui_debugger_take_show_request(void)
{
    if (!g_atomic_int_compare_and_exchange(&s_show_request, 1, 0))
        return false;
    ui_debugger_show_main_window();
    return true;
}


/**
 * @brief Stav srovnávání focusu disassembleru se stavem CPU mezi snímky okna.
 *
 * Drží stav pauzy, čítač resetů a PC z minulého vykresleného snímku a
 * čekající žádost o skok na adresu (debugger_window_request_disasm_focus()).
 * Vyhodnocuje ho imgui_debugger_window() přes dbg_disassembled_cpu_sync()
 * (pravidla dbg_focus_sync_frame()).
 */
static st_DBG_FOCUS_SYNC s_focus_sync = { false, 0, 0, false, 0 };


/**
 * @brief V9.3 pattern: pending flag pro bring-to-front request hlavního
 *        debug okna.
 *
 * Nastaven přes `debugger_window_request_focus()` (typicky z
 * `dbg_disasm_show_in_slot(0, ..)` při kliku na decode adresu ve stack
 * monitoru / bookmarks / CPU panelu). Konzumován v `imgui_debugger_window`
 * dual-step patternem - viz V9.3 analýza v stack_window.cpp.
 */
static bool s_focus_pending = false;


extern "C" void debugger_window_request_focus(void)
{
    s_focus_pending = true;
}


extern "C" void debugger_window_request_disasm_focus(uint16_t addr)
{
    dbg_focus_sync_request(&s_focus_sync, addr);
}


/**
 * @brief Stabilní ID okna Debugger: dřívější anglické jméno okna podle architektury.
 *
 * Okno se dřív jmenovalo jen titulkem (bez "###"); pod tímto textem má
 * záznam polohy a velikosti v imgui.ini. Rám ui_window_begin() skládá jméno
 * "<přeložený titulek>###<ID>" a ImGui počítá ID i záznam jen z části za
 * "###", takže uložená poloha platí dál (ui_window.h).
 *
 * @return Řetězec ID (statický).
 */
static const char *dbg_window_id(void)
{
#if MZARCH == 800
    return "MZ-800 Debugger - Disassembly #1";
#elif MZARCH == 1500
    return "MZ-1500 Debugger - Disassembly #1";
#elif MZARCH == 700
    return "MZ-700 Debugger - Disassembly #1";
#else
    return "MZ Debugger - Disassembly #1";
#endif
}


/**
 * @brief Přeložený titulek okna Debugger podle architektury.
 *
 * Celý titulek je jeden text k překladu (slovosled jde přeložit; V223).
 * Suffix "Disassembly #1" odkazuje na hlavní výpis v okně (#2 až #5 jsou
 * samostatná okna).
 *
 * @return Přeložený text (platí do další změny jazyka).
 */
static const char *dbg_window_title(void)
{
#if MZARCH == 800
    return _("MZ-800 Debugger - Disassembly #1");
#elif MZARCH == 1500
    return _("MZ-1500 Debugger - Disassembly #1");
#elif MZARCH == 700
    return _("MZ-700 Debugger - Disassembly #1");
#else
    return _("MZ Debugger - Disassembly #1");
#endif
}


/**
 * @brief Stavový řádek okna: stav emulace a výsledek posledního File > Load MZF into RAM.
 *
 * Vlevo kontrolka a "Paused" (jantarová) nebo "Running" / "Running at max
 * speed" (zelená), za svislou čarou výsledek načtení MZF
 * (dbg_load_mzf_status_text()). Text, který se nevejde, zkrátí
 * ui_statusline_led() výpustkou. Po načtení MZF je v bublině levé části
 * celá hláška výsledku (dbg_load_mzf_detail_text()); úspěch jiný ohlas nemá.
 *
 * @pre Uvnitř okna Debugger, na jeho konci (nad řádkem zbývá ui_statusline_height()).
 */
static void dbg_statusline_render(void)
{
    const bool paused = EMULATOR_TEST_PAUSED;
    const char *state = paused ? _("Paused") : (EMULATOR_TEST_MAX_SPEED ? _("Running at max speed") : _("Running"));
    char left[512];
    const char *load = dbg_load_mzf_status_text(NULL);
    if (load)
        snprintf(left, sizeof(left), "%s  |  %s", state, load);
    else
        snprintf(left, sizeof(left), "%s", state);
    ui_statusline_set_next_left_tooltip(dbg_load_mzf_detail_text());
    ui_statusline_led(paused ? UI_STATUS_WARN : UI_STATUS_OK, left, UI_STATUS_IDLE, NULL);
}


void imgui_debugger_window(bool *p_open)
{
    /* Focus-on-open: detekce false -> true transition. Při otevření okna
     * (Alt+D, File menu, ...) zavoláme SetNextWindowFocus jen jednou,
     * aby se okno vykreslilo nad ostatními. Žádné OS-level always-on-top
     * = standardní z-order, klik na jiné okno funguje normálně. */
    static bool s_prev_open = false;
    bool focus_on_open = (*p_open && !s_prev_open);
    s_prev_open = *p_open;

    if (!*p_open)
    {
        /*
         * Okno je zavřené — zajistíme korektní deaktivaci debuggeru.
         * Sem se dostaneme buď po debugger_hide_main_window_request() (z Esc,
         * Alt+D, File > Hide), nebo po kliknutí na křížek v titulku (ImGui
         * nastaví *p_open = false interně).
         *
         * Kontrola g_debugger.active zabraňuje duplicitnímu volání
         * v případě, že debugger_hide_main_window_request() již proběhl.
         */
        if (g_debugger.active)
        {
            debugger_hide_main_window_request();
        };
        /* dialogy okna se kreslí jen v otevřeném okně: nenechat je viset */
        dbg_topmenu_close_dialogs();
        return;
    };

    /*
     * Inicializace při prvním otevření.
     * Provedeme pouze jednou — stav přetrvává po dobu života okna.
     */
    const bool first_open = !g_dbg_ui.initialized;
    if (first_open)
        debugger_ui_state_init();

    /*
     * Synchronizace g_debugger.active s viditelností okna.
     * Jádro debuggeru potřebuje vědět, že je debugger aktivní,
     * aby provádělo záznam historie instrukcí atd.
     *
     * Normálně flag nastavila už cesta, která okno otevřela
     * (debugger_show_main_window[_request] = flag + přepočet callbacků).
     * Sem se dostaneme jen při rozjetí flagu a okna, typicky po MCP
     * debugger_deactivate při otevřeném okně. Samotný zápis flagu dřív
     * nestačil: TEST_DEBUGGER_NEED_DEBUG_CALLBACKS (cpuhist / heatmapa
     * v režimu "s oknem") se vyhodnocuje jen při přepočtu, takže CPU
     * mohlo zůstat na rychlých callbackách bez záznamu. Proto flag +
     * DBGAPI_CMD_DEBUGGER_STATE_RECOMPUTE na emu vlákně (vzor cpuhist,
     * ui-thread-writes T6e). Při timeoutu přepočtu srovná callbacky
     * nejbližší další přepočet.
     */
    if (!g_debugger.active)
    {
        g_debugger.active = 1;
        (void)dbg_ui_debugger_state_recompute();
    };

    /*
     * Srovnání adresy focusu disassembleru se stavem CPU (pravidla a jejich
     * pořadí viz dbg_focus_sync.h):
     *  - první otevření okna: focus na PC;
     *  - přechod z běhu do pauzy: focus na PC + okamžitý refresh dat;
     *  - reset (i z pauzy, kde přechod z běhu do pauzy nenastane): UI by
     *    jinak ukazovalo starý focus i po změně PC na 0000;
     *  - změna PC v pauze (krokování F7/F8, dokončení Run To Cursor,
     *    dočasný BP): když je nové PC mezi zobrazenými řádky, jen refresh
     *    (zvýraznění na správném řádku), jinak focus na PC. Příklad: BP na
     *    0000 obsahuje JP E800; po Step Into je PC = E800, ale focus by
     *    zůstal na 0000 a značka PC by nebyla vidět;
     *  - žádost o skok z jiného okna (dbg_disasm_show_in_slot(0, ..)): po
     *    všech předchozích krocích focus na adresu žádosti. Bez toho skok
     *    do zavřeného (nebo poprvé otevíraného) okna přepsala srovnání výše
     *    adresou PC, protože proběhnou až v prvním vykresleném snímku okna.
     */
    /* Stejná cesta jako okna Disassembly #2 až #5 (dbg_disasm_view_cpu_sync(),
     * S8 Z2); hlavní výpis jde na PC i bez zapnutého Follow PC. */
    dbg_disassembled_cpu_sync(&s_focus_sync, first_open);

    /*
     * Centralizované řízení refreshe dat — vyhodnotí pravidla a nastaví
     * g_dbg_ui.refresh.should_refresh pro všechny sekce v tomto framu.
     * Musí být voláno PŘED renderingem sekcí (dbg_disassembled_render atd.).
     *
     * Volá se přes dbg_disassembled_frame_init() (idempotentní per frame
     * přes guard ImGui::GetFrameCount()). Stejnou funkci volá i
     * dbg_extra_disasm_render_all() na svém začátku - díky guardu se
     * tick provede přesně 1× per frame, ať už je otevřené hlavní okno,
     * extra okno, nebo obojí současně.
     */
    dbg_disassembled_frame_init();

    /*
     * Rám okna: stabilní ID (dřívější jméno okna, poloha z imgui.ini platí
     * dál), přeložený titulek, výchozí šířka z obsahu (hlavička výpisu
     * z přeložených textů a tabulka bez sloupce T-states), nejmenší šířka
     * podle hlavičky, první umístění podél boků hlavního okna
     * (auto_layout_first_use_portrait()). Výchozí velikost jen pro okno bez
     * záznamu v imgui.ini.
     */
    /* px -> logické px: přesné měřítko (ui_px(1.0f) je zaokrouhlené na celé px) */
    const float scale = ui_scale_get();
    st_UI_WINDOW_SPEC spec = {};
    spec.title = dbg_window_title();
    spec.id = dbg_window_id();
    spec.w = dbg_disasm_view_compute_default_width(false /* without T-states */) / scale;
    spec.h = DBG_WINDOW_DEFAULT_H;
    spec.min_w = dbg_disasm_view_compute_min_width() / scale;
    spec.min_h = DBG_WINDOW_MIN_H;
    spec.flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar;
    spec.place = UI_WINDOW_PLACE_PORTRAIT;

    /* V9.3 dual-step bring-to-front (krok 1 ze 2): konzumace pending flagu
     * z `debugger_window_request_focus()` PŘED Begin. ImGui-internal
     * z-order zvedne, ale v multi-viewport módu nestačí - krok 2 následuje
     * po Begin (= explicitní Platform_SetWindowFocus na cílový viewport).
     * focus_on_open (= jednorázový focus při otevření) se aplikuje
     * paralelně. */
    bool was_focus_pending = s_focus_pending;
    if (focus_on_open || s_focus_pending)
        ImGui::SetNextWindowFocus();
    s_focus_pending = false;

    const bool visible = ui_window_begin(&spec, p_open);

    /* Esc zavře okno jen tehdy, když ho nevzalo textové pole (Address or
     * symbol, pole nabídky Settings) ani popup: posuzuje se PŘED kreslením
     * prvků (pole by Esc zpracovalo dřív a přestalo být aktivní) a Esc,
     * kterým navigace ImGui zavřela nabídku, se nepočítá (ui_window_end()
     * si otevřený popup zapamatuje). */
    const bool esc_close = ui_window_escape_pressed();

    if (visible)
    {
        /* V9.3 dual-step bring-to-front (krok 2 ze 2): po Begin víme, do
         * kterého platform viewportu okno patří. Pokud je v separate
         * viewportu (multi-viewport mode + okno mimo main window obrys),
         * volej explicit Platform_SetWindowFocus (= SDL_RaiseWindow) pro
         * OS-level bring-to-front. Bez tohoto by SetNextWindowFocus jen
         * blikl title bez reálného raise OS okna nad ostatní.
         * focus_on_open NEpotřebuje krok 2 - při otevření okna ImGui samo
         * platform raise provede; krok 2 je čistě pro request_focus cestu. */
        if (was_focus_pending)
        {
            ImGuiViewport *vp = ImGui::GetWindowViewport();
            ImGuiViewport *main_vp = ImGui::GetMainViewport();
            ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
            if (vp && vp != main_vp && vp->PlatformWindowCreated
                && pio.Platform_SetWindowFocus)
            {
                pio.Platform_SetWindowFocus(vp);
            };
        };

        /* Nabídková lišta: File, Windows, Emulation, Settings (+ dialogy jejích položek) */
        dbg_topmenu_render(p_open);

        /* File > Load MZF into RAM...: souborový dialog a modál výsledku
         * (středí se na okno Debugger) */
        dbg_load_mzf_render();

        /* Lišta ikon nahoře: řízení emulace, krokování, okna */
        dbg_iconbar_render();

        /* Výpis (hlavička, historie, výpis, šoupátko) dostane výšku až ke
         * stavovému řádku. Okna CPU Registers, Memory Map a další jsou
         * samostatná (workplace). */
        float content_height = ImGui::GetContentRegionAvail().y - ui_statusline_height();
        if (content_height < ui_px(57.0f)) content_height = ui_px(57.0f);
        dbg_disassembled_render(content_height);

        /* Klávesy F4, F5, Ctrl+F5, F7, F8 po výpisu (F4 cílí na výběr z tohoto
         * snímku), jedno místo pro okno Debugger i okna #2 až #5 */
        dbg_iconbar_step_keys(g_dbg_ui.selected_addr);

        dbg_statusline_render();

        /* Výchozí fokus navigace bez skutečného kandidáta nesmí skončit na
         * Continue (náhrada ImGui; po zavření nabídky nebo modálu klávesnicí
         * by na něm byl rámeček a Space by rozběhl emulaci, V4). Až po všech
         * položkách okna. */
        dbg_iconbar_drop_nav_fallback();

        /* Ctrl+R: Forced Full Screen Refresh. Framebuffer plní emu vlákno,
         * refresh proto vykoná ono (DBGAPI_CMD_SCREEN_REFRESH). Jen při
         * fokusu okna a bez otevřeného popupu. */
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)
            && !ImGui::IsPopupOpen(NULL, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        {
            if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R, false))
            {
                (void)dbg_ui_screen_refresh();
            };
        };
    };

    /* Inline Assembler a Focus To se kreslí z main_window.cpp (i bez okna
     * Debugger; otevírají je i okna Disassembly #2 až #5). */

    if (esc_close)
    {
        debugger_hide_main_window_request();
    };

    /*
     * Globální zkratky (Alt+P, Alt+M, Alt+B, Alt+D, F12, ...) vykoná rám
     * ui_window_end() stejně jako v oknech nástrojů: při fokusu okna, bez
     * otevřeného popupu, bez aktivního prvku (psaní do pole) a nejvýš jednou
     * za snímek. Zároveň si zapamatuje otevřený popup pro
     * ui_window_escape_pressed() v příštím snímku.
     */
    ui_window_end();

    /* Křížek v titulku: ImGui nastavil *p_open = false v Begin() */
    if (!*p_open && g_debugger.active)
        debugger_hide_main_window_request();
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
