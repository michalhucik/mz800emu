/**
 * @file media_exit_dialog.h
 * @brief Ukončení GUI s neuloženými obrazy FDD a Quick Disku: příprava a dialog "Disk images not saved" (rc-save E2c).
 *
 * Než aplikace z GUI skončí (sdlapp_quit()), zkusí emu vlákno uložit
 * obrazy disket a Quick Disku se změnami, dokud jsou média ještě živá
 * (media_exit_request(), devdoc/media-exit.md). Vstupy:
 *
 * - zavření hlavního okna (callback close_requested v
 *   iface-video/sdlapp/sdlapp_imgui_video.cpp): nejdřív dotaz Virtual CMT
 *   na neuloženou pásku (imgui_cmt_quit_requested()), pak
 *   imgui_media_exit_quit_requested();
 * - pokračování dialogu kazety po Save / Discard (akce
 *   IMGUI_CMT_TAPE_ACTION_QUIT v cmt_tape_actions.cpp): imgui_media_exit_quit().
 *
 * Jiná cesta ukončení z UI (položka menu, overlay F10, zkratka) v GUI není.
 * Bez dialogu končí přes úklid (media_exit_at_exit(), výpis na stderr,
 * kód 5) všechno, co SDL ohlásí jako SDL_EVENT_QUIT (smyčka událostí
 * v libs/sdlapp/sdlapp.c): SIGINT; zda i konec sezení systému,
 * [neověřeno]; na macOS Cmd+Q a položka Quit v menu aplikace, které SDL
 * podle všeho převádí na SDL_EVENT_QUIT, [neověřeno] (odloženo, na macOS
 * nevyzkoušeno).
 *
 * Tok:
 *
 * 1. Bez neuložených změn (media_exit_has_unsaved()) a bez přehrávání záznamu
 *    se aplikace ukončí hned jako dřív. Jinak se zavření odloží a zařadí
 *    příprava (media_exit_request()); emulace se pozastaví.
 * 2. Dokud výsledek nepřijde, nic se nekreslí; trvá-li čekání déle než
 *    MEDIA_EXIT_DIALOG_WAIT_SHOW_US, ukáže se modál "Saving disk images..."
 *    s tlačítkem Cancel quit (zrušení: zásah doběhne, výsledek se zahodí,
 *    media_exit_cancel() vrátí pauzu). Opakované zavření okna pokračuje
 *    v témže požadavku (nový nevzniká).
 * 3. Výsledek bez neuložených médií: sdlapp_quit(). Přehrávání záznamu
 *    (při zavření nebo odmítnutí přípravy kvůli němu): přehrávání se
 *    zastaví (replay_request_stop(), hostitelská média se vrátí) a příprava
 *    se zařadí až potom; mezitím modál "Stopping replay playback..."
 *    s Cancel quit. Vyřídí-li modul replay zastavení, ale přehrávání běží
 *    dál (např. "nothing to stop"), nebo neodpoví do 10 s, modál ukáže
 *    důvod s tlačítky Retry (zastavit znovu) a Cancel quit; ukončení
 *    neuvázne.
 * 4. Jinak modál "Disk images not saved": u každého média mechanika, soubor,
 *    důvod a kde jsou data (úplná obnovovací kopie, starší kopie, žádná
 *    kopie, uloženo jinam). Volby:
 *    - **Save as...** (u média): souborový dialog, pak uložení celého obrazu
 *      do zvoleného souboru na emu vlákně (media_exit_request_save_as():
 *      zápis přes dočasný soubor, ověření čtením zpět,
 *      odmítnutí kolize s originálem, jiným médiem, obnovovací kopií,
 *      dalšími otevřenými soubory a cílem Save as jiného média; cesta média
 *      v INI se nemění). Během zápisu modál "Saving the disk image..."
 *      s Cancel quit. Úspěch: položka je vyřízená a dialog ukáže soubor,
 *      který otevřít příště;
 *    - **Retry**: nová příprava (pauza trvá); vše uloženo = konec;
 *    - **Cancel quit** (Esc): media_exit_cancel(), emulace se vrátí do
 *      stavu před pauzou, média zůstanou vložená;
 *    - **Quit anyway** (červeně, bez Enteru), po vyřízení všech médií
 *      **Quit** (hlavní): media_exit_set_final() s ukázaným výsledkem
 *      a sdlapp_quit(); úklid tato média neukládá (žádný druhý pokus, který
 *      by přepsal výsledek), kód procesu 0. Médium, do kterého emulace
 *      mezitím zapsala (rozběhnutá z MCP, skriptu nebo Alt+P), úklid uloží
 *      jako jindy (chyba = kód 5).
 *
 * Řádky `[EXIT]` na stderr ohlásí ukázání dialogu, zrušení a konečnou volbu
 * (diagnostika a synchronizace GUI testů).
 *
 * Testovací ovládání skutečného okna (jen pro GUI testy): proměnná prostředí
 * MEDIA_EXIT_DIALOG_TEST_ENV s cestou k souboru příkazu. Dokud je dialog
 * otevřený a soubor existuje, dialog přečte první řádek, soubor smaže
 * a provede ho: `cancel`, `retry`, `quit` (Quit anyway / Quit) nebo
 * `saveas <číslo položky> <cesta>` (Save as... bez souborového dialogu).
 * Ovládání je zkompilované jen s definicí MZ800EMU_TEST_HOOKS (volba CMake
 * MZ_TEST_HOOKS, výchozí zapnutá; `make dist` ji vypíná).
 *
 * @par Vlákna
 * Jen UI vlákno (uvnitř snímku ImGui u imgui_media_exit_dialog(), callback
 * SDL u imgui_media_exit_quit_requested()). Zámek stavu zařízení volající
 * držet nemusí.
 */

#ifndef MEDIA_EXIT_DIALOG_H
#define MEDIA_EXIT_DIALOG_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Jak dlouho (µs) čekat na výsledek přípravy, než se ukáže modál "Saving disk images...". */
#define MEDIA_EXIT_DIALOG_WAIT_SHOW_US 300000

/** @brief Proměnná prostředí s cestou k souboru příkazu pro GUI testy (viz popis souboru). */
#define MEDIA_EXIT_DIALOG_TEST_ENV "MZ800EMU_TEST_EXIT_DIALOG"

/**
 * @brief Požadavek na ukončení z GUI po dotazu na pásku (zavření hlavního okna).
 *
 * @return true = ukončit hned (nic neuloženého, emulace ještě neběží);
 *         false = ukončení odloženo: běží příprava nebo dialog (aplikace
 *         skončí přes sdlapp_quit() později, nebo vůbec po Cancel quit).
 *         Při již běžícím ukončení vrací false a nový požadavek nezakládá.
 * @pre UI vlákno.
 */
bool imgui_media_exit_quit_requested(void);

/**
 * @brief Ukončení z pokračování dialogu kazety: jako imgui_media_exit_quit_requested(), při true sdlapp_quit().
 * @pre UI vlákno.
 */
void imgui_media_exit_quit(void);

/**
 * @brief Běží ukončení (příprava, dialog, souborový dialog Save as, nebo už sdlapp_quit())?
 * @return true = ano; zavření okna pak jen pokračuje v témže požadavku.
 */
bool imgui_media_exit_active(void);

/**
 * @brief Krok toku a kreslení dialogu (každý snímek, za imgui_media_unsaved_dialog()).
 * @pre UI vlákno uvnitř snímku ImGui, mimo jiné okno.
 */
void imgui_media_exit_dialog(void);

#ifdef MZTEST_HEADLESS
/** @brief [test] Volba tlačítka dialogu pro imgui_media_exit_test_pick(). */
typedef enum en_MEDIA_EXIT_TEST_PICK {
    MEDIA_EXIT_TEST_PICK_NONE = 0, /**< Nic. */
    MEDIA_EXIT_TEST_PICK_CANCEL,   /**< Cancel quit (i v modálu čekání). */
    MEDIA_EXIT_TEST_PICK_RETRY,    /**< Retry (i v modálu chyby zastavení přehrávání). */
    MEDIA_EXIT_TEST_PICK_QUIT,     /**< Quit anyway / Quit. */
    MEDIA_EXIT_TEST_PICK_OVERWRITE, /**< Overwrite the file u položky se změněným souborem. */
    MEDIA_EXIT_TEST_PICK_SAVE_AS   /**< Save as... u položky (souborový dialog se neotevře, otevře se "test"). */
} en_MEDIA_EXIT_TEST_PICK;

/**
 * @brief [test] Vybere tlačítko dialogu při příštím kreslení.
 * @param pick Tlačítko.
 * @param item Položka pro MEDIA_EXIT_TEST_PICK_SAVE_AS a _OVERWRITE (jinak nepoužito).
 */
void imgui_media_exit_test_pick(en_MEDIA_EXIT_TEST_PICK pick, int item);

/**
 * @brief [test] Dokončí "otevřený" souborový dialog Save as.
 * @param path Zvolená cesta, NULL = zrušeno.
 */
void imgui_media_exit_test_chooser_finish(const char *path);

/** @brief [test] Je dialog (modál s položkami) právě zobrazený? @return true = ano. */
bool imgui_media_exit_test_dialog_shown(void);

/** @brief [test] Počet volání sdlapp_quit() z modulu od posledního imgui_media_exit_test_reset(). @return Počet. */
int imgui_media_exit_test_quit_count(void);

/** @brief [test] Počet položek ukázaného výsledku (0 bez dialogu). @return Počet. */
int imgui_media_exit_test_item_count(void);

/**
 * @brief [test] Cesta "Save as" vyřízené položky.
 * @param item Položka.
 * @return Cesta, "" = položka nevyřízená.
 */
const char *imgui_media_exit_test_saved_as(int item);

/**
 * @brief [test] Poslední chyba "Save as" u položky.
 * @param item Položka.
 * @return Anglický důvod, "" = žádná.
 */
const char *imgui_media_exit_test_item_error(int item);

/** @brief [test] Popisek tlačítka konečné volby z posledního kreslení ("Quit anyway" / "Quit", přeložený s ID). @return Popisek. */
const char *imgui_media_exit_test_quit_label(void);

/**
 * @brief [test] Považovat emulaci za rozběhnutou (emulator_is_initialized() test nenastaví)?
 * @param running true = tok ukončení jako za běhu emulace; false (výchozí) =
 *        jako před rozběhem: imgui_media_exit_quit_requested() vrací hned true.
 */
void imgui_media_exit_test_set_running(bool running);

/** @brief [test] Je otevřený modál čekání (příprava, zastavení přehrávání, Save as, chyba zastavení)? @return true = ano. */
bool imgui_media_exit_test_waiting(void);

/**
 * @brief [test] Proč zastavení přehrávání nedopadlo.
 * @return Anglický důvod, "" = zastavení neselhalo (nebo se právě opakuje).
 */
const char *imgui_media_exit_test_replay_error(void);

/** @brief [test] Vrátí modul do výchozího stavu (mezi testy; volbu running nemění). */
void imgui_media_exit_test_reset(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* MEDIA_EXIT_DIALOG_H */
