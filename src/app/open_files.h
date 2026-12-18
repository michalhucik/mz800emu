/**
 * @file open_files.h
 * @brief Soubory k otevření v GUI: druh podle přípony, plán dávky, fronta a předání běžícímu emulátoru.
 *
 * Soubory přicházejí ze tří míst: parametry příkazové řádky bez volby, druhé
 * spuštění emulátoru (instance_link.h) a puštění na hlavní okno. Každá dávka
 * se převede na kroky (open_files_plan()) a ty čekají ve frontě, kterou po
 * jednom vyřizuje GUI (ui-imgui/open_files_ui.h).
 *
 * Všechny funkce volá hlavní vlákno; modul nemá zámky.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#ifndef OPEN_FILES_H
#define OPEN_FILES_H

#include <stdbool.h>
#include <stddef.h>
#include <glib.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Počet mechanik, do kterých se rozdělí diskety jedné dávky (řadič FDC0). */
#define OPEN_FILES_DRIVES 4

/** @brief Největší zpráva mezi procesy v bajtech (pojistka proti cizím datům). */
#define OPEN_FILES_MSG_MAX (1024u * 1024u)

/** @brief Druh souboru podle přípony. */
typedef enum en_OPEN_FILE_KIND {
    OPEN_FILE_UNKNOWN = 0,  /**< Přípona, kterou emulátor neotevírá. */
    OPEN_FILE_DSK,          /**< Obraz diskety (.dsk). */
    OPEN_FILE_QD,           /**< Obraz Quick Disku (.mzq, .qdf). */
    OPEN_FILE_TAPE,         /**< Páska (.tmz .tzx .mzt .m12 .tap .wav .wave). */
    OPEN_FILE_MZF,          /**< Program MZF (.mzf): spustit, nebo vložit jako páska. */
    OPEN_FILE_SNAPSHOT,     /**< Snapshot (.mzs). */
    OPEN_FILE_REPLAY,       /**< Záznam vstupů (.mzr). */
} en_OPEN_FILE_KIND;

/**
 * @brief Jeden krok otevření.
 *
 * Vlastnictví: @c paths vlastní krok, uvolní ho open_files_step_free().
 * @invariant @c paths má aspoň jednu cestu; víc jen u OPEN_FILE_TAPE.
 */
typedef struct st_OPEN_FILES_STEP {
    en_OPEN_FILE_KIND kind; /**< Co se souborem; OPEN_FILE_MZF = spustit program. */
    GPtrArray *paths;       /**< Cesty v UTF-8 (g_free), v pořadí dávky. */
    int drive;              /**< OPEN_FILE_DSK: mechanika FDC0 od 0 (>= OPEN_FILES_DRIVES = žádná nezbyla); jinak 0. */
    bool qd_switched;       /**< OPEN_FILE_QD: GUI už požádalo o přepnutí mechaniky na obraz. */
} st_OPEN_FILES_STEP;

/**
 * @brief Druh souboru podle přípony bez ohledu na velikost písmen.
 * @param path Cesta (UTF-8); NULL = OPEN_FILE_UNKNOWN.
 * @return en_OPEN_FILE_KIND.
 */
en_OPEN_FILE_KIND open_files_kind(const char *path);

/**
 * @brief Rozdělí dávku souborů na kroky.
 *
 * Diskety dostanou postupně mechaniky 0 až 3. Pásky se spojí do jednoho kroku
 * na konci dávky. Jediný MZF bez jiné pásky se s @p run_mzf spustí; jinak je
 * MZF páska jako ostatní.
 *
 * @param paths   Cesty (UTF-8); NULL a "" se vynechají.
 * @param count   Počet.
 * @param run_mzf true = příkazová řádka (MZF spustit), false = puštění na okno (MZF je páska).
 * @return Kroky (st_OPEN_FILES_STEP, uvolní g_ptr_array_unref()); prázdné pole, když není co otevřít.
 */
GPtrArray *open_files_plan(const char *const *paths, int count, bool run_mzf);

/** @brief Uvolní krok. @param step st_OPEN_FILES_STEP z open_files_take(); NULL = nic. */
void open_files_step_free(void *step);

/**
 * @brief Přidá dávku na konec fronty.
 * @param paths Cesty (UTF-8, zkopírují se). @param count Počet.
 * @param run_mzf Viz open_files_plan().
 */
void open_files_push(const char *const *paths, int count, bool run_mzf);

/**
 * @brief Vyjme první krok fronty.
 * @return Krok (uvolní volající open_files_step_free()), nebo NULL.
 */
st_OPEN_FILES_STEP *open_files_take(void);

/** @brief Vrátí krok na začátek fronty (převezme vlastnictví). @param step Krok. */
void open_files_put_back(st_OPEN_FILES_STEP *step);

/** @brief Čeká něco ve frontě? @return true = ano. */
bool open_files_pending(void);

/**
 * @brief Složí zprávu pro běžící emulátor.
 * @param paths Absolutní cesty (UTF-8). @param count Počet (> 0). @param[out] size Délka zprávy.
 * @return Zpráva (g_free()), nebo NULL: žádná cesta, relativní cesta nebo zpráva nad OPEN_FILES_MSG_MAX.
 */
char *open_files_msg_encode(const char *const *paths, int count, size_t *size);

/**
 * @brief Rozebere zprávu z open_files_msg_encode().
 * @param data Data (nemusí končit nulou). @param size Délka.
 * @return Cesty (g_strfreev()), nebo NULL: cizí nebo poškozená zpráva.
 */
char **open_files_msg_decode(const void *data, size_t size);

/**
 * @brief Zpracuje soubory z příkazové řádky při startu GUI.
 *
 * Emulátor spuštěný bez voleb (jen se soubory a s `--new-process`) se uchází
 * o příjem souborů dalších spuštění téhož programu nad týmž adresářem
 * nastavení. Když už takový běží, předá mu soubory. Bez souborů, s jinou
 * volbou nebo s `--new-process` se nepředává nic. Soubory, které nikdo
 * nepřevzal, se zařadí do vlastní fronty.
 *
 * @return true = soubory převzal běžící emulátor, proces má skončit; false = pokračovat ve startu.
 * @pre sdlapp_options_validate() uspěla; ne v režimu bez okna.
 */
bool open_files_startup(void);

/**
 * @brief Zahájí pravidelný příjem souborů z dalších spuštění (časovač sdlapp).
 * @pre g_sdlapp existuje; open_files_startup() vrátila false. Bez příjmu z open_files_startup() nic.
 */
void open_files_listen(void);

/**
 * @brief Povolí nebo zakáže příjem souborů z dalších spuštění.
 *
 * Při zákazu (emulátor se ukončuje) odesílatel dostane odmítnutí a spustí se
 * samostatně.
 * @param accept true = přijímat (výchozí).
 */
void open_files_set_accept(bool accept);

/** @brief Ukončí příjem a vyprázdní frontu. Volat hned po skončení hlavní smyčky. */
void open_files_exit(void);

#ifdef __cplusplus
}
#endif

#endif /* OPEN_FILES_H */
