/**
 * @file membrowser_char_inserter.h
 * @brief Char Inserter okno - paleta znaků pro vkládání do Memory Browseru.
 *
 * Singleton okno otevřené z context menu hexview ("Insert character...")
 * nebo z menu Debugger. Drží identitu zdrojové MB instance (index
 * @c source_instance_idx, nikdy ukazatel na její stav: instance #2 až #5
 * zaniká se zavřením okna) - klik na cell v gridu zapíše příslušný byte
 * na aktuální cursor pos zdrojové MB + posune cursor + push undo + mark
 * edited (identicky s ASCII typing dispatchem).
 *
 * Tři záložky kódových tabulek:
 *   - ASCII EU (kódování @c MB_CHARSET_SHARPMZ_EU_CG1: kód Sharp MZ ASCII, glyf z CG-ROM)
 *   - ASCII JP (kódování @c MB_CHARSET_SHARPMZ_JP_CG1)
 *   - KOI8-CS  (kódování @c MB_CHARSET_KOI8CS)
 *
 * Mřížka 16 x 16 (kódy 0x00 až 0xFF) se záhlavími sloupců a řádků, glyf
 * z @c membrowser_encoding_byte_to_utf8 základním písmem. Kód znaku pod
 * myší ukazuje stavový řádek. Klik zapíše a posune kurzor; okno zůstane
 * otevřené. Esc okno zavře.
 *
 * Backend cesta: ne direct, ale přes @c membrowser_window_write_byte_at_cursor
 * v membrowser_window.cpp (zapouzdřuje backend lifecycle + undo + edited).
 *
 * Persistence: jen poloha a velikost okna přes imgui.ini; viditelnost ani
 * zvolená záložka se neukládají (záložka platí po dobu běhu).
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef MEMBROWSER_CHAR_INSERTER_H
#define MEMBROWSER_CHAR_INSERTER_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>
#include <stdint.h>

/** @brief Výchozí šířka okna Char Inserter (logické px; mřížka s buňkami 26 px a karta cíle). */
#define CI_WIN_W 520.0f
/** @brief Výchozí výška okna Char Inserter (logické px). */
#define CI_WIN_H 640.0f
/** @brief Nejmenší šířka okna (logické px; mřížka s buňkami CI_CELL_MIN). */
#define CI_WIN_MIN_W 380.0f
/** @brief Nejmenší výška okna (logické px). */
#define CI_WIN_MIN_H 500.0f
/** @brief Nejmenší strana buňky mřížky (logické px); menší okno se roluje. */
#define CI_CELL_MIN 18.0f
/** @brief Největší strana buňky mřížky (logické px). */
#define CI_CELL_MAX 48.0f
/** @brief Mezera mezi buňkami mřížky (logické px). */
#define CI_CELL_GAP 2.0f

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Otevři Char Inserter okno pro zdrojovou MB instanci.
 *
 * Nastaví @c g_gui->showMembrowserCharInserter = true a uloží zdrojovou
 * instanci. Pokud je @p source_instance_idx mimo rozsah, nastaví no-target
 * stav (klik do mřížky nic nezapíše, karta cíle říká "No target").
 *
 * @param source_instance_idx 0..MB_INSTANCE_COUNT-1 (-1 = no target).
 */
void membrowser_char_inserter_open ( int source_instance_idx );

/**
 * @brief Render Char Inserter okna do current ImGui frame.
 *
 * Volá se per frame z main_window.cpp. No-op pokud
 * @c g_gui->showMembrowserCharInserter je false.
 *
 * @pre Volat pouze z UI vlákna mezi NewFrame a EndFrame.
 */
void membrowser_char_inserter_render ( void );

/**
 * @brief Toggle viditelnosti okna (pro menu Debugger; zkratku okno nemá).
 *
 * Otevře / zavře okno. Pokud otevírá a poprvé v session, target zůstane
 * defaultní 0 (main MB instance).
 */
void membrowser_char_inserter_toggle ( void );


/**
 * @brief Callback typ pro emisi bytu z Char Inserter do volajícího
 *        v "pattern build" módu.
 *
 * Voláno z UI vlákna v render frame Char Inserter okna při kliku na cell
 * v gridu. Caller je odpovědný za thread-safe handling (storage update,
 * eventuální re-render volajícího okna v dalším frame).
 *
 * @param byte     Byte odpovídající kliknutému cell v gridu (0x00..0xFF).
 * @param userdata Opaque pointer předaný při @ref membrowser_char_inserter_open_for_callback.
 */
typedef void ( *membrowser_char_emit_cb_t ) ( uint8_t byte, void *userdata );


/**
 * @brief Otevři Char Inserter v "pattern build" módu - emise bytů jde do
 *        callback volajícího místo do Memory Browser instance.
 *
 * Místo zápisu na cursor pos MB instance (= výchozí chování po @ref
 * membrowser_char_inserter_open), v tomto módu click na cell zavolá
 * @p cb(byte, userdata). Volající typicky appende byte do svého pattern
 * bufferu (např. search pattern v search panelu).
 *
 * Status řádek okna ukazuje @p label místo info o MB instanci (= jasná
 * indikace že target = nepaměť ale např. "Search pattern").
 *
 * Mode přetrvá dokud volající znovu nezavolá @ref membrowser_char_inserter_open
 * (= návrat na MB cursor mode) nebo @ref membrowser_char_inserter_open_for_callback
 * s jiným callbackem, nebo dokud nezanikne instance @p owner_instance_idx
 * (@ref membrowser_char_inserter_instance_closed odpojí callback).
 *
 * @param cb        Callback volaný při click na cell (NESmí být NULL).
 * @param userdata  Opaque kontext pro callback (NULL OK). Nesmí ukazovat do
 *                  stavu instance Memory Browseru, která může zaniknout
 *                  (instance #2 až #5 se zavřením okna smažou); volající
 *                  předává identitu (index instance) a callback si instanci
 *                  dohledá.
 * @param label     UTF-8 popis target pro status řádek (NULL = default
 *                  "Pattern buffer"). Caller drží lifetime; Char Inserter
 *                  si interně kopíruje do statického bufferu.
 * @param owner_instance_idx Instance Memory Browseru (0..MB_INSTANCE_COUNT-1),
 *                  se kterou cíl zaniká; -1 = cíl na žádné instanci nezávisí.
 * @post Okno je otevřené, membrowser_char_inserter_is_attached() vrací true.
 */
void membrowser_char_inserter_open_for_callback (
    membrowser_char_emit_cb_t cb,
    void *userdata,
    const char *label,
    int owner_instance_idx );

/**
 * @brief Oznámí zánik instance Memory Browseru; je-li cílem Char Inserteru, odpojí ho.
 *
 * Volá membrowser_view_destroy() před smazáním instance. Je-li instance
 * cílem režimu kurzoru (@ref membrowser_char_inserter_open) nebo vlastníkem
 * cíle režimu zpětného volání, Char Inserter zapomene cíl i callback,
 * mřížku zakáže a řádek cíle oznámí, které okno se zavřelo. Nové otevření
 * okna z Memory Browseru stav odpojení smaže.
 *
 * @param instance_idx Index zanikající instance (0..MB_INSTANCE_COUNT-1); záporný = nic.
 * @pre Jen UI vlákno.
 * @post Žádný callback ani index Char Inserteru neukazuje na zanikající instanci.
 */
void membrowser_char_inserter_instance_closed ( int instance_idx );

/**
 * @brief Je Char Inserter navázaný na cíl, kam může klik do mřížky zapsat?
 *
 * V režimu kurzoru nezkoumá, zda instance zrovna existuje (to řeší dotaz
 * okna každý snímek); jen zda cíl nebyl odpojen.
 *
 * @return true = cíl je nastavený; false = žádný cíl nebo cíl zanikl se
 *         zavřeným oknem (membrowser_char_inserter_instance_closed()).
 * @pre Jen UI vlákno.
 */
bool membrowser_char_inserter_is_attached ( void );

#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* MEMBROWSER_CHAR_INSERTER_H */
