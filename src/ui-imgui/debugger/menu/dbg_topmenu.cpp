/*
 * dbg_topmenu.cpp - Nabídková lišta okna Debugger
 *
 * Lišta (ui_tool_menubar_begin()) má čtyři nabídky:
 *
 * FILE
 * ----
 * - Load MZF into RAM... - souborový dialog MZF, načtení do RAM bez
 *   spuštění (dbg_load_mzf.cpp, DBGAPI_CMD_MEDIA_LOAD_MZF).
 * - Hide (Alt+D) - zavře okno Debugger (jako Esc nebo křížek).
 *
 * WINDOWS
 * -------
 * Nabídka Debugger hlavního okna bez první položky (imgui_menu_debugger()
 * s DBG_MENU_CALLER_DEBUGGER_WINDOW, menu_debugger.cpp): DBG Workplace
 * a položky, které otevírají okna ladění. Dřív se jmenovala DbgTool.
 *
 * EMULATION
 * ---------
 * - Reset (F12), Max Speed (Alt+M), Pause Emulation (Alt+P)
 * - Forced Full Screen Refresh (Ctrl+R) - vynutí překreslení obrazovky
 *   emulátoru (při krokování se jinak neaktualizuje po každém kroku).
 *
 * SETTINGS
 * --------
 * - CPU Instruction History, CDL, Trace Suite (kanály a jejich pole),
 *   Disassembled (šipky skoků, pokrytí kódu), Screen (automatické
 *   překreslení obrazovky po úpravě a po každém kroku CPU).
 * Číselná pole v nabídce (Max size, Chunk, filtr PC) platí hned při psaní,
 * Enter není potřeba: zavřením nabídky se hodnota neztratí.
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
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "libs/imgui/imgui.h"
#include "ui-imgui/uikit/ui_widgets.h" /* ui_tooltip_show(): bubliny se zalamováním */
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "i18n.h"
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <glib.h>                 /* g_strdup / g_free pro trace dir (g_-spravovaný) */
#include "emulator/emulator.h"
#include "debugger/debugger.h"
#include "debugger/mhmap.h"
#include "debugger/trace/cputrack.h"
#include "debugger/trace/iorqlog.h"
#include "debugger/trace/intlog.h"
#include "debugger/trace/hwlog.h"
#include "debugger/trace/marklog.h"
#include "iface/iface_video.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/heatmap/mhmap_window.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
#include "ui-imgui/topmenu/topmenu.h"
#include "ui-imgui/uikit/ui_shortcut.h"

#include "dbg_topmenu.h"
#include "dbg_load_mzf.h"
#include "ui-imgui/uikit/ui_table_tool.h" /* ui_tool_menubar_begin(), ui_test_mark() */
#include "ui-imgui/uikit/ui_window.h"     /* ui_file_dialog_display() */

/* Stav otevření dialogu pro výběr CDL exportního adresáře.
 * Drží se mimo menu callback, aby se dialog mohl renderovat i po zavření menu. */
static bool s_cdl_dir_dialog_open = false;

/* Stav sdíleného dialogu "Set directory..." pro trace-suite kanály. Při kliknutí
 * v menu se naplní seznam cílových `char**` (dir polí configu, která se mají
 * přepsat) a otevře se IGFD; vlastní Display + zápis je v dbg_render_trace_dir_dialog
 * (mimo menu, aby dialog přežil zavření menu). Pro "All channels" je targets více. */
static bool   s_trace_dir_dialog_open = false;
static char **s_trace_dir_targets[5];
static int    s_trace_dir_target_count = 0;


/*
 * Menu "File":
 * - Load MZF into RAM... - souborový dialog MZF, načtení do RAM bez
 *   spuštění (dbg_load_mzf.cpp, DBGAPI_CMD_MEDIA_LOAD_MZF)
 * - Hide — zavře okno debuggeru (nastaví *p_open na false)
 */
static void dbg_menu_file(bool *p_open)
{
    (void)p_open;
    const bool open = ImGui::BeginMenu(_L("File"));
    ui_test_mark("dbg.menu_file");
    if (open)
    {
        /* Dialog a modál výsledku kreslí dbg_load_mzf_render() v okně Debugger */
        if (ImGui::MenuItem(_L("Load MZF into RAM...")))
        {
            dbg_load_mzf_open_dialog();
        };
        ui_test_mark("dbg.file_load_mzf");
        if (ImGui::IsItemHovered())
            ui_tooltip_show(_("Load the program into memory at its load address without starting it"));

        ImGui::Separator();

        /*
         * Hide - skryje okno debuggeru přes debugger_hide_main_window_request()
         * (swap CPU callbacků provede emu vlákno přes CMDRQ frontu).
         * Stejný efekt jako Alt+D nebo ESC.
         */
        if (ImGui::MenuItem(_L("Hide"), "Alt+D"))
        {
            debugger_hide_main_window_request();
        };
        ui_test_mark("dbg.file_hide");

        ImGui::EndMenu();
    };
}


/*
 * Menu "Emulation":
 * - Reset (F12) — reset emulátoru
 * - Max Speed (Alt+M) — toggle maximální rychlost
 * - Pause/Resume (Alt+P) — toggle pauza emulace
 *
 * Tyto položky jsou záměrně duplicitní s hlavním menu emulátoru,
 * protože debugger okno může být aktivní místo hlavního okna.
 */
static void dbg_menu_emulation(void)
{
    const bool open = ImGui::BeginMenu(_L("Emulation"));
    ui_test_mark("dbg.menu_emulation");
    if (open)
    {
        if (ImGui::MenuItem(_L("Reset"), "F12"))
        {
            dbg_ui_reset();
        };

        ImGui::Separator();

        if (ImGui::MenuItem(_L("Max Speed"), "Alt+M", EMULATOR_TEST_MAX_SPEED))
        {
            emulator_max_speed(!EMULATOR_TEST_MAX_SPEED);
        };

        if (ImGui::MenuItem(_L("Pause Emulation"), "Alt+P", EMULATOR_TEST_PAUSED))
        {
            dbg_ui_pause_toggle();
        };

        ImGui::Separator();

        /* Forced Full Screen Refresh: vynutí překreslení obrazovky
         * emulátoru (při krokování se jinak neaktualizuje). Framebuffer
         * plní emu vlákno, refresh proto vykoná ono
         * (DBGAPI_CMD_SCREEN_REFRESH, ui-thread-writes T6d). */
        if (ImGui::MenuItem(_L("Forced Full Screen Refresh"), ui_shortcut_text("Ctrl+R").c_str()))
        {
            (void)dbg_ui_screen_refresh();
        };

        ImGui::EndMenu();
    };
}


/**
 * @brief Číselné pole v nabídce Settings: hodnota platí hned při psaní (V220).
 *
 * Pole se potvrzovalo jen Enterem (ImGuiInputTextFlags_EnterReturnsTrue);
 * kdo nabídku zavřel bez Enteru (klik jinam, přejetí na jinou nabídku),
 * hodnotu ztratil, protože prvek v zavřené nabídce už nedostane snímek, ve
 * kterém by se deaktivoval. Teď vrací true při každé změně textu a text
 * v @p buf je už nový: volající ho přečte a zapíše do configu. Esc vrátí
 * text z doby před úpravou (chování ImGui) a tím i hodnotu.
 *
 * Při @p mixed je pole prázdné se zástupným textem "mixed" (různé hodnoty
 * kanálů u All channels); zápis čísla je pak sjednotí.
 *
 * @param label    Popisek (tvar z _L()).
 * @param buf      Buffer textu; volající ho každý snímek naplní z configu.
 * @param buf_size Velikost bufferu.
 * @param width    Šířka pole v logických px.
 * @param flags    Další příznaky InputText (filtr znaků).
 * @param mixed    true = hodnoty se liší, ukázat zástupný text místo čísla.
 * @return true = text se v tomto snímku změnil (hodnotu zapsat).
 */
static bool dbg_settings_field(const char *label, char *buf, size_t buf_size, float width, ImGuiInputTextFlags flags, bool mixed)
{
    if (mixed) buf[0] = '\0';
    ImGui::SetNextItemWidth(ui_px(width));
    return ImGui::InputTextWithHint(label, mixed ? _("mixed") : "", buf, buf_size, flags);
}


/**
 * @brief Pole "Max size [MB]" trace kanálu (max_total_mb) s bublinou.
 *
 * Hodnota je v MB (0 = bez omezení) a platí hned při psaní (dbg_settings_field()).
 * Writer ji čte až při (znovu)spuštění záznamu kanálu; zápis configu je
 * prostý zápis čísla bez přepočtu a bez fronty emu vlákna.
 *
 * @param p_max_total_mb Ukazatel na pole max_total_mb v configu kanálu.
 * @param mixed          true = kanály mají různé hodnoty (All channels).
 * @return true = uživatel hodnotu změnil; je už zapsaná v @p *p_max_total_mb
 *         (u "All channels" ji volající rozkopíruje do všech).
 */
static bool dbg_trace_max_size_input ( unsigned *p_max_total_mb, bool mixed )
{
    char buf[ 16 ];
    snprintf ( buf, sizeof ( buf ), "%u", *p_max_total_mb );
    bool changed = dbg_settings_field ( _L ( "Max size [MB]" ), buf, sizeof ( buf ), 46.0f,
                                        ImGuiInputTextFlags_CharsDecimal, mixed );
    ui_test_mark ( "dbg.trace_max_size" );
    if ( ImGui::IsItemHovered ( ) )
        ui_tooltip_show (_ ( "Maximum recording size per channel in MB. "
                                      "0 = unlimited. Takes effect when recording "
                                      "(re)starts." ) );
    if ( changed )
        *p_max_total_mb = (unsigned) strtoul ( buf, NULL, 10 );
    return changed;
}


/**
 * @brief Pole "Chunk [MB]" trace kanálu (chunk_mb) s bublinou.
 *
 * Chunk = RAM buffer na kanál; po naplnění se zapíše na disk jako další
 * `<name>.NNN.bin`. Hodnota v MB, ořezaná do rozsahu 1 až 4096 (shodně
 * s cfg), platí hned při psaní; writer ji čte při (znovu)spuštění záznamu.
 * Prázdné pole při psaní dá 1 (dolní mez).
 *
 * @param p_chunk_mb Ukazatel na pole chunk_mb v configu kanálu.
 * @param mixed      true = kanály mají různé hodnoty (All channels).
 * @return true = uživatel hodnotu změnil.
 */
static bool dbg_trace_chunk_mb_input ( unsigned *p_chunk_mb, bool mixed )
{
    char buf[ 16 ];
    snprintf ( buf, sizeof ( buf ), "%u", *p_chunk_mb );
    bool changed = dbg_settings_field ( _L ( "Chunk [MB]" ), buf, sizeof ( buf ), 46.0f,
                                        ImGuiInputTextFlags_CharsDecimal, mixed );
    ui_test_mark ( "dbg.trace_chunk" );
    if ( ImGui::IsItemHovered ( ) )
        ui_tooltip_show (_ ( "RAM buffer size per chunk in MB before it is "
                                      "flushed to disk. Takes effect when recording "
                                      "(re)starts." ) );
    if ( changed ) {
        unsigned v = (unsigned) strtoul ( buf, NULL, 10 );
        if ( v < 1u ) v = 1u;
        if ( v > 4096u ) v = 4096u;
        *p_chunk_mb = v;
    }
    return changed;
}


/**
 * @brief Otevře sdílený IGFD dialog "Set directory..." pro trace kanály.
 *
 * Cílová `dir` pole se naplní volajícím do @ref s_trace_dir_targets před voláním.
 * Display + zápis vybrané cesty řeší @ref dbg_render_trace_dir_dialog (mimo menu).
 *
 * @param current Aktuální cesta (výchozí pozice prohlížeče); NULL/prázdné -> ".".
 */
static void dbg_trace_open_dir_dialog ( const char *current )
{
    s_trace_dir_dialog_open = true;
    IGFD::FileDialogConfig config;
    config.path = ( current && current[ 0 ] ) ? current : ".";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal |
                   ImGuiFileDialogFlags_DontShowHiddenFiles |
                   ImGuiFileDialogFlags_ShowDevicesButton;
    imgui_filechooser_prepare_config ( BASEUI_FCHOOSER_CAT_DBG_EXPORT, config );
    ImGuiFileDialog::Instance ( )->OpenDialog ( "TraceSetDir",
                                                _ ( "Select trace output directory" ),
                                                nullptr, config );
}


/**
 * @brief Vykreslí společné položky submenu jednoho trace kanálu.
 *
 * mode radio (Off / With Window / Always; With Window = jen při otevřeném okně
 * Debugger, popisek jako v CDL a v liště okna Memory Heatmap) -> při změně recompute na
 * emu vlákně (dbg_ui_debugger_state_recompute), Save on Exit, Max size [MB],
 * Chunk [MB] a "Set directory...". Kanálově specifické položky (cputrack PC range,
 * marklog Stdout) přidává volající kolem tohoto helperu.
 */
static void dbg_trace_channel_common_items ( en_TLOG_MODE *mode, char **dir,
                                             unsigned *chunk_mb, unsigned *max_total_mb,
                                             unsigned *save_on_exit )
{
    bool m_off = ( *mode == TLOG_MODE_OFF );
    bool m_win = ( *mode == TLOG_MODE_WITH_WINDOW );
    bool m_alw = ( *mode == TLOG_MODE_ALWAYS );
    if ( ImGui::MenuItem ( _L ( "Off" ), NULL, m_off ) ) {
        *mode = TLOG_MODE_OFF; dbg_ui_debugger_state_recompute ( ); }
    if ( ImGui::MenuItem ( _L ( "With Window" ), NULL, m_win ) ) {
        *mode = TLOG_MODE_WITH_WINDOW; dbg_ui_debugger_state_recompute ( ); }
    if ( ImGui::MenuItem ( _L ( "Always" ), NULL, m_alw ) ) {
        *mode = TLOG_MODE_ALWAYS; dbg_ui_debugger_state_recompute ( ); }

    ImGui::Separator ( );

    bool save = ( *save_on_exit != 0 );
    if ( ImGui::MenuItem ( _L ( "Save on Exit" ), NULL, save ) ) {
        *save_on_exit = save ? 0u : 1u; }
    dbg_trace_max_size_input ( max_total_mb, false );
    dbg_trace_chunk_mb_input ( chunk_mb, false );
    if ( ImGui::MenuItem ( _L ( "Set directory..." ) ) ) {
        s_trace_dir_targets[ 0 ] = dir;
        s_trace_dir_target_count = 1;
        dbg_trace_open_dir_dialog ( *dir );
    }
}

static void dbg_menu_settings(void)
{
    const bool open = ImGui::BeginMenu(_L("Settings"));
    ui_test_mark("dbg.menu_settings");
    if (open)
    {
        /* Podmenu: CPU Instruction History
         * Řídí, kdy běží zaznamenávání instrukční historie (32-instr ring
         * zobrazený v horní části Debugger okna).
         *  - Off: vůbec nezaznamenávat.
         *  - With Window: jen pokud je debug okno otevřené (popisek jako v CDL
         *    a Trace Suite, dřív "Only With Debug Window").
         *  - With Debug Window or Breakpoints (default, debugger.c): debug okno
         *    otevřené, nebo aspoň jeden zapnutý breakpoint.
         *  - Always: trvale, nezávisle na stavu debug okna.
         *
         * Pozn.: Toto je informativní instrukční historie. Pro plnohodnotné
         * tracking logy s timestampy a RAM dumpem viz subsystém cputrack
         * (Debugger Settings -> Trace Suite). */
        if (ImGui::BeginMenu(_L("CPU Instruction History")))
        {
            bool tl_off         = (g_debugger.cpuhist_mode == DEBUGGER_CPUHIST_MODE_OFF);
            bool tl_with_window = (g_debugger.cpuhist_mode == DEBUGGER_CPUHIST_MODE_WITH_WINDOW);
            bool tl_window_or_bp = (g_debugger.cpuhist_mode == DEBUGGER_CPUHIST_MODE_WITH_WINDOW_OR_BP);
            bool tl_always      = (g_debugger.cpuhist_mode == DEBUGGER_CPUHIST_MODE_ALWAYS);

            if (ImGui::MenuItem(_L("Off"), NULL, tl_off))
            {
                g_debugger.cpuhist_mode = DEBUGGER_CPUHIST_MODE_OFF;
                dbg_ui_debugger_state_recompute();
            };

            if (ImGui::MenuItem(_L("With Window"), NULL, tl_with_window))
            {
                g_debugger.cpuhist_mode = DEBUGGER_CPUHIST_MODE_WITH_WINDOW;
                dbg_ui_debugger_state_recompute();
            };

            if (ImGui::MenuItem(_L("With Debug Window or Breakpoints"), NULL, tl_window_or_bp))
            {
                g_debugger.cpuhist_mode = DEBUGGER_CPUHIST_MODE_WITH_WINDOW_OR_BP;
                dbg_ui_debugger_state_recompute();
            };

            if (ImGui::MenuItem(_L("Always"), NULL, tl_always))
            {
                g_debugger.cpuhist_mode = DEBUGGER_CPUHIST_MODE_ALWAYS;
                dbg_ui_debugger_state_recompute();
            };

            ImGui::EndMenu();
        };

        /* Podmenu: CDL (Code/Data Logger)
         * Řídí, kdy běží zaznamenávání access counterů (R/W/X) do paměťových buněk.
         *  - Off (default): vůbec nezaznamenává, žádná režie.
         *  - With Window: jen pokud je debug okno otevřené. Popisek je stejný jako
         *    u přepínače režimu v liště okna Memory Heatmap (mhmap_window.cpp,
         *    render_toolbar()): obě místa řídí tentýž stav a mají týž překlad.
         *  - Always: trvale.
         * Recording je drahý (per-access counter inkrement), proto default OFF.
         *
         * Dále:
         *  - Export on Exit: při ukončení emulátoru exportovat CDL data.
         *  - Set directory...: vybrat cílový adresář pro export. */
        if (ImGui::BeginMenu(_L("CDL")))
        {
            bool mh_off         = (g_debugger.mhmap_mode == DEBUGGER_MHMAP_MODE_OFF);
            bool mh_with_window = (g_debugger.mhmap_mode == DEBUGGER_MHMAP_MODE_WITH_WINDOW);
            bool mh_always      = (g_debugger.mhmap_mode == DEBUGGER_MHMAP_MODE_ALWAYS);

            if (ImGui::MenuItem(_L("Off"), NULL, mh_off))
            {
                dbg_ui_mhmap_set_mode(DEBUGGER_MHMAP_MODE_OFF);
            };

            if (ImGui::MenuItem(_L("With Window"), NULL, mh_with_window))
            {
                dbg_ui_mhmap_set_mode(DEBUGGER_MHMAP_MODE_WITH_WINDOW);
            };

            if (ImGui::MenuItem(_L("Always"), NULL, mh_always))
            {
                dbg_ui_mhmap_set_mode(DEBUGGER_MHMAP_MODE_ALWAYS);
            };

            ImGui::Separator();

            bool export_on_exit = (g_debugger.cdl_export_on_exit != 0);
            if (ImGui::MenuItem(_L("Export on Exit"), NULL, export_on_exit))
            {
                g_debugger.cdl_export_on_exit = export_on_exit ? 0 : 1;
            };

            ImGui::Separator();

            /* Show heatmap window - otevře samostatné Memory Heatmap okno
             * (vizualizace counterů, filtry, import). Toggle stejnou flag
             * jako menu Debugger > Memory Heatmap. */
            if (ImGui::MenuItem(_L("Show heatmap window"), NULL, g_gui->showMemoryHeatmapWindow))
            {
                mhmap_window_show_hide();
            };

            ImGui::Separator();

            /* Set directory... — otevře file browser pro výběr cílového adresáře. */
            if (ImGui::MenuItem(_L("Set directory...")))
            {
                s_cdl_dir_dialog_open = true;
                IGFD::FileDialogConfig config;
                config.path = (g_debugger.cdl_export_dir && g_debugger.cdl_export_dir[0])
                              ? g_debugger.cdl_export_dir : ".";
                config.countSelectionMax = 1;
                config.flags = ImGuiFileDialogFlags_Modal |
                               ImGuiFileDialogFlags_DontShowHiddenFiles |
                               ImGuiFileDialogFlags_ShowDevicesButton;
                imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_EXPORT, config);
                ImGuiFileDialog::Instance()->OpenDialog("CdlExportDir",
                                                        _("Select CDL export directory"),
                                                        nullptr, config);
            };

            ImGui::EndMenu();
        };

        /* Podmenu: Trace Suite (cputrack/iorqlog/intlog/hwlog/marklog).
         * Per-subsystém: mode radio (Off/Window/Always) + Save on Exit +
         * Max size [MB] + Chunk [MB] + Set directory; CPU Track navíc PC range,
         * Marker Log navíc Stdout toggle. "All channels" ovládá všech 5 najednou.
         * Plné GUI viewer = V2.
         *
         * Recording start trigger viz mode:
         *  - Off: nikdy nezaznamenává
         *  - With Window: aktivní jen pokud je debug okno otevřené
         *  - Always: trvale, nezávisle na stavu okna
         *
         * Soubory v <trace-dir>/<basename>.json + <basename>.NNN.bin chunky.
         * Detail v docs/cz/debugger/Trace_Suite.md. */
        const bool trace_open = ImGui::BeginMenu(_L("Trace Suite"));
        ui_test_mark("dbg.set_trace");
        if (trace_open)
        {
            /* Globální ovládání všech 5 trace kanálů (cputrack/iorqlog/intlog/
             * hwlog/marklog) najednou - mode / Save on Exit / Max size / Chunk /
             * Set directory jedním kliknutím (změna mode přes jediný recompute
             * na emu vlákně). Položky sdílí překlad s per-kanálovými menu (jiný
             * BeginMenu scope = žádná kolize ImGui ID). */
            if (ImGui::BeginMenu(_L("All channels")))
            {
                /* Lokální pole 5 kanálů - společná pole (mode/dir/chunk/max/save).
                 * Smyčky drží All channels v synci s per-kanálovými submenu. */
                struct { en_TLOG_MODE *mode; char **dir; unsigned *chunk_mb;
                         unsigned *max_total_mb; unsigned *save_on_exit; } ch[5] = {
                    { &g_cputrack_config.mode, &g_cputrack_config.dir, &g_cputrack_config.chunk_mb, &g_cputrack_config.max_total_mb, &g_cputrack_config.save_on_exit },
                    { &g_iorqlog_config.mode,  &g_iorqlog_config.dir,  &g_iorqlog_config.chunk_mb,  &g_iorqlog_config.max_total_mb,  &g_iorqlog_config.save_on_exit },
                    { &g_intlog_config.mode,   &g_intlog_config.dir,   &g_intlog_config.chunk_mb,   &g_intlog_config.max_total_mb,   &g_intlog_config.save_on_exit },
                    { &g_hwlog_config.mode,    &g_hwlog_config.dir,    &g_hwlog_config.chunk_mb,    &g_hwlog_config.max_total_mb,    &g_hwlog_config.save_on_exit },
                    { &g_marklog_config.mode,  &g_marklog_config.dir,  &g_marklog_config.chunk_mb,  &g_marklog_config.max_total_mb,  &g_marklog_config.save_on_exit },
                };

                /* Checkmark/agregace jen pokud VŠECH 5 kanálů sdílí daný stav. */
                bool all_off = true, all_win = true, all_alw = true, all_save = true;
                for (auto &c : ch) {
                    all_off  &= (*c.mode == TLOG_MODE_OFF);
                    all_win  &= (*c.mode == TLOG_MODE_WITH_WINDOW);
                    all_alw  &= (*c.mode == TLOG_MODE_ALWAYS);
                    all_save &= (*c.save_on_exit != 0);
                }

                if (ImGui::MenuItem(_L("Off"), NULL, all_off)) {
                    for (auto &c : ch) *c.mode = TLOG_MODE_OFF;
                    dbg_ui_debugger_state_recompute();
                }
                if (ImGui::MenuItem(_L("With Window"), NULL, all_win)) {
                    for (auto &c : ch) *c.mode = TLOG_MODE_WITH_WINDOW;
                    dbg_ui_debugger_state_recompute();
                }
                if (ImGui::MenuItem(_L("Always"), NULL, all_alw)) {
                    for (auto &c : ch) *c.mode = TLOG_MODE_ALWAYS;
                    dbg_ui_debugger_state_recompute();
                }

                ImGui::Separator();

                /* Save on Exit pro všech 5: checked jen když mají VŠECHNY zapnuto;
                 * klik přepne všechny na opačný stav. */
                if (ImGui::MenuItem(_L("Save on Exit"), NULL, all_save)) {
                    unsigned v = all_save ? 0u : 1u;
                    for (auto &c : ch) *c.save_on_exit = v;
                }

                /* Max size / Chunk: společná hodnota, nebo prázdné pole se
                 * zástupným textem "mixed", když se kanály liší (dřív pole
                 * ukazovalo hodnotu prvního kanálu, V220); změna se rozkopíruje
                 * do všech 5. */
                bool mt_mixed = false, chunk_mixed = false;
                for (auto &c : ch) {
                    mt_mixed    |= (*c.max_total_mb != *ch[0].max_total_mb);
                    chunk_mixed |= (*c.chunk_mb != *ch[0].chunk_mb);
                }
                unsigned all_mt = *ch[0].max_total_mb;
                if (dbg_trace_max_size_input(&all_mt, mt_mixed))
                    for (auto &c : ch) *c.max_total_mb = all_mt;
                unsigned all_chunk = *ch[0].chunk_mb;
                if (dbg_trace_chunk_mb_input(&all_chunk, chunk_mixed))
                    for (auto &c : ch) *c.chunk_mb = all_chunk;

                /* Set directory pro všech 5 kanálů najednou. */
                if (ImGui::MenuItem(_L("Set directory..."))) {
                    for (int i = 0; i < 5; i++) s_trace_dir_targets[i] = ch[i].dir;
                    s_trace_dir_target_count = 5;
                    dbg_trace_open_dir_dialog(*ch[0].dir);
                }

                ImGui::EndMenu();
            }

            ImGui::Separator();

            /* CPU Track: společné položky (mode / Save on Exit / Max size /
             * Chunk / Set directory) + navíc Z17b range-scope PC filtr. */
            const bool cputrack_open = ImGui::BeginMenu(_L("CPU Track"));
            ui_test_mark("dbg.set_cputrack");
            if (cputrack_open)
            {
                dbg_trace_channel_common_items(&g_cputrack_config.mode,
                                               &g_cputrack_config.dir,
                                               &g_cputrack_config.chunk_mb,
                                               &g_cputrack_config.max_total_mb,
                                               &g_cputrack_config.save_on_exit);

                ImGui::Separator();
                /* Formát v3 s registry: prostý zápis configu jako u filtru PC
                 * níže, cputrack ho čte až při startu segmentu. */
                bool regs = (g_cputrack_config.regs != 0);
                if (ImGui::MenuItem(_L("Record registers"), NULL, regs)) {
                    g_cputrack_config.regs = regs ? 0u : 1u;
                }
                if (ImGui::IsItemHovered())
                    ui_tooltip_show(_("Store CPU registers after each instruction "
                                              "(32 bytes per record instead of 12). Takes "
                                              "effect when recording (re)starts."));

                ImGui::Separator();
                /* Range-scope PC filtr. Buffery se plní z configu každý snímek
                 * (aktivní pole drží rozepsaný text samo); hodnota platí hned
                 * při psaní (V220, dbg_settings_field()). Hex přes strtoul,
                 * ořezané na 16 bitů; prázdné pole = 0. */
                ImGui::TextDisabled("%s", _("PC range filter [lo,hi]:"));
                char lo_buf[8];
                char hi_buf[8];
                snprintf(lo_buf, sizeof(lo_buf), "%04X", (unsigned)g_cputrack_config.pc_range_lo);
                snprintf(hi_buf, sizeof(hi_buf), "%04X", (unsigned)g_cputrack_config.pc_range_hi);
                const ImGuiInputTextFlags hex_flags = ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase;
                if (dbg_settings_field(_L("lo (hex)"), lo_buf, sizeof(lo_buf), 37.0f, hex_flags, false)) {
                    g_cputrack_config.pc_range_lo = (uint16_t)(strtoul(lo_buf, NULL, 16) & 0xFFFF);
                }
                ui_test_mark("dbg.cputrack_lo");
                if (dbg_settings_field(_L("hi (hex)"), hi_buf, sizeof(hi_buf), 37.0f, hex_flags, false)) {
                    g_cputrack_config.pc_range_hi = (uint16_t)(strtoul(hi_buf, NULL, 16) & 0xFFFF);
                }
                ui_test_mark("dbg.cputrack_hi");
                if (ImGui::MenuItem(_L("Reset range (whole space)"))) {
                    g_cputrack_config.pc_range_lo = 0x0000;
                    g_cputrack_config.pc_range_hi = 0xFFFF;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(_L("IORQ Log")))
            {
                dbg_trace_channel_common_items(&g_iorqlog_config.mode,
                                               &g_iorqlog_config.dir,
                                               &g_iorqlog_config.chunk_mb,
                                               &g_iorqlog_config.max_total_mb,
                                               &g_iorqlog_config.save_on_exit);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(_L("Interrupt Log")))
            {
                dbg_trace_channel_common_items(&g_intlog_config.mode,
                                               &g_intlog_config.dir,
                                               &g_intlog_config.chunk_mb,
                                               &g_intlog_config.max_total_mb,
                                               &g_intlog_config.save_on_exit);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(_L("HW Log")))
            {
                dbg_trace_channel_common_items(&g_hwlog_config.mode,
                                               &g_hwlog_config.dir,
                                               &g_hwlog_config.chunk_mb,
                                               &g_hwlog_config.max_total_mb,
                                               &g_hwlog_config.save_on_exit);
                ImGui::EndMenu();
            }
            /* Marker Log (marklog) - 5. trace-suite kanál. Společné položky +
             * navíc Stdout toggle (back-compat [BP-MARK] na stdout, nezávislý
             * na binárním logu). */
            if (ImGui::BeginMenu(_L("Marker Log")))
            {
                dbg_trace_channel_common_items(&g_marklog_config.mode,
                                               &g_marklog_config.dir,
                                               &g_marklog_config.chunk_mb,
                                               &g_marklog_config.max_total_mb,
                                               &g_marklog_config.save_on_exit);
                ImGui::Separator();
                bool md_stdout = (g_marklog_config.stdout_enabled != 0);
                if (ImGui::MenuItem(_L("Print marks to stdout"), NULL, md_stdout)) {
                    g_marklog_config.stdout_enabled = md_stdout ? 0u : 1u;
                }
                if (ImGui::IsItemHovered())
                    ui_tooltip_show(_("Print [BP-MARK] <name> to stdout when a "
                                              "mark fires; independent of the binary log."));
                ImGui::EndMenu();
            }

            ImGui::EndMenu();
        }

        ImGui::Separator();

        /* Podmenu: Disassembled
         * UI volby pro dolní tabulku Disassembled (sekce hlavního okna).
         * Hodnoty perzistovány v cfgmain (sekce DEBUGGER) přes
         * cfgelement_set_handlers - viz debugger.c.
         *
         * Show T-states column - per uživatel přesunuto z globálního menu
         * na per-instance flag v hlavičce každého disasm view (krok 5).
         * Globální flag g_debugger.disasm_show_tstates_col byl odstraněn. */
        if (ImGui::BeginMenu(_L("Disassembled")))
        {
            /* Show branch arrows - vizualizace skoků v ICONS gutteru
             * (rozšířený o ~16 px pro arrow svislé čáry, BPT/PC ikony
             * zůstanou napravo). Default ON. Šipky pro CALL = modré,
             * pro JP/JR/DJNZ = šedé. Stub se symbolem se kreslí pokud
             * cíl skoku leží mimo viditelné okno.
             *
             * Pozn: Show branch arrows zůstává globální (per uživatel
             * přání); jen Show T-states column se zpřístupnil per-instance. */
            bool show_arrows = (g_debugger.disasm_show_branch_arrows != 0);
            if (ImGui::MenuItem(_L("Show branch arrows"), NULL, show_arrows))
            {
                g_debugger.disasm_show_branch_arrows = show_arrows ? 0 : 1;
            };

            /* Značky pokrytí kódu (proužek v ICONS gutteru, sekce
             * v tooltipu řádku). Globální jako branch arrows; bez dat
             * pokrytí se nic nekreslí. */
            bool show_coverage = (g_debugger.disasm_show_coverage != 0);
            if (ImGui::MenuItem(_L("Show code coverage"), NULL, show_coverage))
            {
                g_debugger.disasm_show_coverage = show_coverage ? 0 : 1;
            };

            ImGui::EndMenu();
        };

        /* Podmenu: Screen */
        if (ImGui::BeginMenu(_L("Screen")))
        {
            /*
             * Oba přepínače jsou prosté unsigned příznaky, které emu vlákno jen
             * čte při rozhodnutí, zda po editaci / kroku zavolat refresh.
             * Zápis z UI vlákna je proto bez fronty v pořádku: nic
             * nealokuje ani nepřepíná callbacky, souběh nejvýš o jeden
             * krok / zápis posune, kdy se nová hodnota projeví.
             */
            /*
             * Auto refresh on edit — checkbox.
             * Při editaci VRAM (inline assembler, memory browser) automaticky
             * překreslit obrazovku emulátoru. Hodnota v g_debugger.screen_refresh_on_edit.
             */
            bool screen_refresh_on_edit = (g_debugger.screen_refresh_on_edit != 0);
            if (ImGui::MenuItem(_L("Auto refresh on edit"), NULL, screen_refresh_on_edit))
            {
                g_debugger.screen_refresh_on_edit = screen_refresh_on_edit ? 0 : 1;
            };

            /*
             * Auto refresh at every CPU step — checkbox.
             * Po každém kroku CPU (Step Into/Step Over) překreslit obrazovku.
             * Hodnota v g_debugger.screen_refresh_at_step.
             */
            bool screen_refresh_at_step = (g_debugger.screen_refresh_at_step != 0);
            if (ImGui::MenuItem(_L("Auto refresh at every CPU step"), NULL, screen_refresh_at_step))
            {
                g_debugger.screen_refresh_at_step = screen_refresh_at_step ? 0 : 1;
            };

            ImGui::EndMenu();
        };

        ImGui::EndMenu();
    };
}


/**
 * @brief Nakreslí dialog výběru adresáře exportu CDL (Settings > CDL > Set directory...).
 *
 * Kreslí se mimo nabídku (ta se po kliknutí zavře) přes
 * ui_file_dialog_display(): výchozí a nejmenší velikost, na střed okna
 * Debugger. Po potvrzení se cesta zapíše do g_debugger.cdl_export_dir
 * (alokovaná malloc() jako v cfgmodule, stará hodnota se uvolní).
 *
 * @pre UI vlákno, uvnitř okna Debugger.
 */
static void dbg_render_cdl_dir_dialog(void)
{
    if (!s_cdl_dir_dialog_open)
        return;

    if (ui_file_dialog_display("CdlExportDir"))
    {
        if (ImGuiFileDialog::Instance()->IsOk())
        {
            std::string dir = ImGuiFileDialog::Instance()->GetCurrentPath();
            /* Uvolnit starou hodnotu (alokovanou cfgmodule_*) a nahradit novou.
             * cfgmodule používá strdup, takže i my musíme alokovat na heap. */
            char *new_dir = (char *)malloc(dir.size() + 1);
            if (new_dir)
            {
                memcpy(new_dir, dir.c_str(), dir.size() + 1);
                free(g_debugger.cdl_export_dir);
                g_debugger.cdl_export_dir = new_dir;
            };
        };
        ImGuiFileDialog::Instance()->Close();
        s_cdl_dir_dialog_open = false;
    };
}


/**
 * @brief Nakreslí sdílený dialog "Set directory..." kanálů Trace Suite.
 *
 * Otevírá se z nabídky (Trace Suite > kanál nebo All channels > Set
 * directory...), kreslí se mimo ni přes ui_file_dialog_display(). Po
 * potvrzení se cesta zapíše do všech cílových polí s_trace_dir_targets
 * (g_free() starého, g_strdup() nového, shodně s
 * cputrack_apply_cli_options() a reclife_redirect_path()).
 *
 * @pre UI vlákno, uvnitř okna Debugger.
 */
static void dbg_render_trace_dir_dialog(void)
{
    if (!s_trace_dir_dialog_open)
        return;

    if (ui_file_dialog_display("TraceSetDir"))
    {
        if (ImGuiFileDialog::Instance()->IsOk())
        {
            std::string dir = ImGuiFileDialog::Instance()->GetCurrentPath();
            for (int i = 0; i < s_trace_dir_target_count; i++)
            {
                if (!s_trace_dir_targets[i])
                    continue;
                char *new_dir = g_strdup(dir.c_str());
                g_free(*s_trace_dir_targets[i]);
                *s_trace_dir_targets[i] = new_dir;
            };
        };
        ImGuiFileDialog::Instance()->Close();
        s_trace_dir_dialog_open = false;
        s_trace_dir_target_count = 0;
    };
}


/** @brief Nabídka, kterou má dbg_topmenu_render() držet otevřenou (-1 = žádná; dbg_topmenu_request_open()). */
static int s_request_open_menu = -1;


void dbg_topmenu_request_open(int index)
{
    s_request_open_menu = index;
}


/**
 * @brief Drží otevřenou nabídku lišty, o kterou požádala dbg_topmenu_request_open().
 *
 * Volá se v liště těsně před BeginMenu() téže nabídky se stejným popiskem:
 * ID popupu nabídky je ID popisku v zásobníku lišty, takže ho OpenPopup()
 * otevře stejně jako klik. Otevírá znovu každý snímek, kdy je nabídka
 * zavřená: prohlídka oken bere okno systému do popředí a fokus okna
 * Debugger nabídku (jeho popup) zavře dřív, než se vyfotí.
 *
 * @param index Index nabídky (0 File, 1 Windows, 2 Emulation, 3 Settings).
 * @param label Popisek nabídky přesně jako v BeginMenu() (tvar z _L()).
 */
static void dbg_topmenu_open_if_requested(int index, const char *label)
{
    if (s_request_open_menu != index)
        return;
    if (!ImGui::IsPopupOpen(label))
        ImGui::OpenPopup(label);
}


void dbg_topmenu_render(bool *p_open)
{
    if (ui_tool_menubar_begin())
    {
        dbg_topmenu_open_if_requested(0, _L("File"));
        dbg_menu_file(p_open);
        /* Windows (dřív DbgTool): nabídka Debugger hlavního okna bez první
         * položky (imgui_menu_debugger(), menu_debugger.cpp) */
        dbg_topmenu_open_if_requested(1, _L("Windows"));
        imgui_menu_debugger(DBG_MENU_CALLER_DEBUGGER_WINDOW);
        dbg_topmenu_open_if_requested(2, _L("Emulation"));
        dbg_menu_emulation();
        dbg_topmenu_open_if_requested(3, _L("Settings"));
        dbg_menu_settings();
        ui_tool_menubar_end();
    };

    /* Dialogy mimo nabídkovou lištu: kreslí se každý snímek, i když je nabídka zavřená. */
    dbg_render_cdl_dir_dialog();
    dbg_render_trace_dir_dialog();
}


void dbg_topmenu_close_dialogs(void)
{
    /* IGFD je jedna instance: zavírá se jen dialog s klíčem okna Debugger */
    ImGuiFileDialog *fd = ImGuiFileDialog::Instance();
    if (fd->IsOpened("CdlExportDir") || fd->IsOpened("TraceSetDir") || fd->IsOpened("DbgLoadMzfFch"))
        fd->Close();
    s_cdl_dir_dialog_open = false;
    s_trace_dir_dialog_open = false;
    s_trace_dir_target_count = 0;
    s_request_open_menu = -1;
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
