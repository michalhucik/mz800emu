/**
 * @file   event_viewer_window.h
 * @brief  Okno Events: pohled na ring událostí z emulator/debugger/trace/eventlog.c.
 *
 * Okno má nabídky File a View, jednu řadu nástrojů (režim záznamu, filtr
 * výrazem, Presets, záložky událostí, Follow), záložky Log, Strip,
 * Triggers a Recording a stavový řádek; popis rozvržení je v hlavičce
 * event_viewer_window.cpp.
 *
 * Životní cyklus: při otevření a zavření okno volá
 * eventlog_notify_window_open(), což v režimu
 * EVENTLOG_MODE_WHEN_WINDOW_OPEN spouští a zastavuje záznam do ringu.
 * Viditelnost drží g_gui->showEventViewerWindow.
 *
 * Konfigurace: sekce [EVENT_VIEWER_WINDOW] (window_open,
 * filter_expression, follow_tail, row_coloring, group_by, heatmap,
 * strip_show_prev, strip_grid, strip_legend) a [EVENT_LOG_FILTERS]
 * (32 dvojic preset_NN_name a preset_NN_expr). Sekce registruje UI
 * vrstva, aby jádro o příznaku okna nemuselo vědět.
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GPL-3.0-or-later.
 */

#ifndef EVENT_VIEWER_WINDOW_H
#define EVENT_VIEWER_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif


/**
 * @brief Render Events okna.
 *
 * Volá se z @c main_window každý frame, i se zavřeným oknem
 * (@c *p_open == @c false).
 * Pokud uživatel okno zavře přes (X), ImGui vynuluje @c *p_open na
 * @c false - caller drží @c p_open ve své persistent struktuře
 * (typicky @c &g_gui->showEventViewerWindow).
 *
 * Side effects:
 *   - První volání za běh programu uplatní @c window_open načtené z INI:
 *     je-li 1, okno otevře (nastaví @c *p_open), jinak @c *p_open nemění
 *     (okno nikdy nezavře). Pak už se hodnota z INI neuplatní.
 *   - Detekuje open / close edge a volá @c eventlog_notify_window_open().
 *   - Quick filter button nebo Clear button mutuje interní UI stav
 *     (filter expression, ring obsah).
 *
 * Thread safety: jen UI vlákno. Čtení ringu přes
 * @c eventlog_get_event() je read-only proti hot-path emu vláknu;
 * krátký data race vůči souběžnému zápisu má za následek nejvýše
 * "ulomek" eventu zobrazený jeden frame.
 *
 * @param p_open  Pointer na bool řídící viditelnost; NULL = nic.
 * @pre V aplikaci jen při @c debugger_is_initialized() != 0 (blok
 *      v @c main_window.cpp), aby @c debugger_init() hodnotu z INI už
 *      načetl (zápis před nastavením příznaku, čtení po jeho atomickém
 *      čtení).
 */
extern void event_viewer_window_render ( bool *p_open );


/**
 * @brief Cross-window: vyžádá fokus Events okna v příštím framu.
 *
 * Nastaví interní pending flag - příští render volání provede
 * @c ImGui::SetNextWindowFocus() PŘED @c ImGui::Begin (= z-order raise
 * + ImGui Platform_SetWindowFocus pro OS-level raise v multi-viewport
 * režimu). Po aplikaci se flag clearuje.
 *
 * Idempotentní v rámci framu. Thread safety: pouze UI vlákno.
 */
extern void event_viewer_window_request_focus ( void );


/**
 * @brief Registrace cfgelementů Events okna do daného CFGMOD.
 *
 * Volá se z @c debugger_init() po
 * @c cfgroot_register_new_module("EVENT_VIEWER_WINDOW"). Vnitřně
 * inicializuje UI defaulty a registruje cfg klíče
 * (@c window_open, @c filter_expression).
 *
 * @param cmod_void  Pointer na @c st_CFGMODULE (cast přes @c void* aby
 *                   header nemusel includovat cfgfile interní typy).
 */
extern void event_viewer_window_register_persistence ( void *cmod_void );


/**
 * @brief Otevře okno Events, je-li načtená hodnota @c window_open 1.
 *
 * Aplikace ji nevolá: hodnotu z INI (načte ji @c ui_debugger_cfg_init()
 * při startu) uplatní první volání @ref event_viewer_window_render.
 * Dřív ji volalo @c iface_init() hned po vzniku @c g_gui; zůstává pro
 * testy, které tím napodobují start, a pro volajícího, který chce okno
 * otevřít podle načtené hodnoty dřív než první kreslení. Jen otevírá:
 * @c g_gui->showEventViewerWindow nikdy nenuluje. Bezpečné pro
 * @c g_gui == NULL (no-op).
 *
 * @pre Vlákno UI.
 */
extern void event_viewer_window_apply_persisted ( void );


/**
 * @brief Registrace cfgelementů [EVENT_LOG_FILTERS] sekce (Commit 15).
 *
 * Samostatná sekce pro user-defined saved filter presets. Klíče jsou
 * předregistrované jako fixní pole @c preset_NN_name a @c preset_NN_expr
 * pro @c NN = 00..31 (= max 32 presetů per session, viz
 * @ref EVW_SAVED_PRESET_MAX_COUNT). Prázdný @c name = slot nepoužitý.
 *
 * Volá se z @c debugger_init() po
 * @c cfgroot_register_new_module("EVENT_LOG_FILTERS"). Defaulty
 * presetů = prázdné (= žádná pre-seed library; user si naplní sám).
 *
 * @param cmod_void  Pointer na @c st_CFGMODULE.
 */
extern void event_viewer_window_register_filters_persistence ( void *cmod_void );


/**
 * @brief Aplikuje načtené @c preset_NN_name / @c preset_NN_expr z cfg
 *        do interní @c std::vector saved presetů.
 *
 * Volá se z @c debugger_init() po @c cfgmodule_propagate() sekce
 * @c [EVENT_LOG_FILTERS]. Cfg-vlastněné string buffery po propagate
 * obsahují uložené hodnoty - tato funkce je zkopíruje do
 * @c st_EVW_SAVED_PRESET vektoru. Prázdné name slotů přeskočí.
 *
 * Idempotentní - opakované volání zahodí starý obsah vektoru a načte
 * znovu.
 */
extern void event_viewer_window_apply_filters_persisted ( void );


/**
 * @brief Před cfg save serialize aktuální in-memory presetový vektor
 *        zpět do cfg-vlastněných stringů.
 *
 * Volá se z UI před @c cfgroot_save_to_file(). UI vrstva nemá hook
 * "before save", takže serializace běží přímo z handleru "Save current
 * as..." popupu + "Delete" + při shutdown. Pro bezpečnost také před
 * každým re-save (= idempotentní stav cfg).
 */
extern void event_viewer_window_sync_filters_to_cfg ( void );


/* ---------------------------------------------------------------------------
 *  Rozhraní pro testy (tests/ui/test_d9b_events.cpp). Jen UI vlákno.
 * --------------------------------------------------------------------------- */

/**
 * @brief [test] Stav přepínače Follow.
 * @return true = tabulka Log drží konec.
 */
extern bool event_viewer_window_test_follow ( void );

/**
 * @brief [test] Payload vybrané události tabulky Log.
 * @return Payload, nebo -1, když není vybraná žádná událost (nebo vybraná z ringu vypadla).
 */
extern long long event_viewer_window_test_selected_payload ( void );

/**
 * @brief [test] Počet událostí, které prošly maskou kategorií, filtrem a volbou Show Only Bookmarked.
 * @return Počet řádků tabulky Log po posledním vykreslení okna.
 */
extern size_t event_viewer_window_test_shown ( void );

/**
 * @brief [test] Počet záložek událostí.
 * @return Počet.
 */
extern size_t event_viewer_window_test_bookmarks ( void );

/**
 * @brief [test] Text filtru.
 * @return Buffer pole filtru (vlastní okno; platí do další změny).
 */
extern const char *event_viewer_window_test_filter ( void );

/**
 * @brief [test] Zpráva stavového řádku.
 * @return Text poslední zprávy ("" = žádná); vlastní okno.
 */
extern const char *event_viewer_window_test_status ( void );

/**
 * @brief [test] Režim skupin tabulky Log.
 * @return 0 = None, 1 = Frame, 2 = Category, 3 = PC.
 */
extern int event_viewer_window_test_group_by ( void );

/**
 * @brief [test] Počet neprázdných skupin po posledním vykreslení tabulky v režimu skupin.
 * @return Počet skupin.
 */
extern size_t event_viewer_window_test_group_count ( void );

/**
 * @brief [test] Záložka zvolená v naposledy vykresleném snímku okna.
 * @return 0 = Log, 1 = Strip, 2 = Triggers, 3 = Recording.
 */
extern int event_viewer_window_test_tab ( void );

/**
 * @brief [test] Vrátí stav okna do výchozího stavu (jako po startu programu bez uložené konfigurace).
 *
 * Zruší filtr, výběr, záložky událostí, uložené filtry, rozepsané
 * spouštěče a seznam viditelných událostí; Follow a Color Rows zapne,
 * záložku přepne na Log; window_open vynuluje a další render ho znovu
 * uplatní (jako první snímek po startu). Stav jádra (ring, režim, maska,
 * spouštěče) nemění.
 */
extern void event_viewer_window_test_reset ( void );


#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* EVENT_VIEWER_WINDOW_H */
