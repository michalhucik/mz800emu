/**
 * @file baseui_filechooser.h
 * @brief Souborové dialogy aplikace nezávislé na GUI (backend imgui_filechooser.cpp nad ImGuiFileDialog).
 *
 * Asynchronní varianty (baseui_filechooser_open_file(), _open_files(), ...)
 * otevřou dialog a po jeho zavření zavolají callback se strukturou
 * baseui_fchooser_t; blokující varianty (*_wait) čekají na zavření dialogu.
 */

#ifndef BASEUI_FILECHOOSER_H
#define BASEUI_FILECHOOSER_H

#include <stdint.h>
#include <stdbool.h>
#include <glib.h>

#include "baseui_fchooser_lastdir.h"

typedef enum baseui_fchooser_state_t
{
    BASEUI_FCHOOSER_STATE_CREATED,
    BASEUI_FCHOOSER_STATE_OPENED,
    BASEUI_FCHOOSER_STATE_CLOSED_OK,
    BASEUI_FCHOOSER_STATE_CLOSED_CANCEL,
    BASEUI_FCHOOSER_STATE_CLOSED_ERROR
} baseui_fchooser_state_t;

typedef enum baseui_fchooser_type_t
{
    BASEUI_FCHOOSER_TYPE_OPEN_FILE, // otevrit pro cteni
    BASEUI_FCHOOSER_TYPE_SAVE_FILE, // otevrit pro zapis (vytvoreni) - pokud soubor existuje, zepta se na prepis
    BASEUI_FCHOOSER_TYPE_RW_FILE,   // otevrit pro cteni a zapis (existujici soubor, nebo novy) - pokud soubor existuje, nezepta se na prepis
    BASEUI_FCHOOSER_TYPE_OPEN_DIR,  // otevrit adresar
    /** Otevřít jeden nebo více souborů pro čtení (baseui_filechooser_open_files()): výběr Ctrl+klik, Shift
     *  a Ctrl+A; výsledek v baseui_fchooser_t::selected_paths v pořadí, v jakém soubory do výběru přibyly. */
    BASEUI_FCHOOSER_TYPE_OPEN_FILES
} baseui_fchooser_type_t;

typedef struct baseui_fchooser_t baseui_fchooser_t;
typedef void (*BaseuiFchooserCb)(baseui_fchooser_t *fch);

typedef struct baseui_fchooser_t
{
    baseui_fchooser_state_t state;
    baseui_fchooser_type_t type;
    baseui_fchooser_category_t category; // kategorie pro paměť posledního adresáře
    char *title;
    char *filter;
    char *path;         // implicitni cesta
    char *fileName;     // implicitni nazev souboru pro ulozeni
    char *filePathName; // cesta a nazev souboru
    char *selected_filePathName;
    char *selected_path;
    /**
     * Vybrané soubory dialogu BASEUI_FCHOOSER_TYPE_OPEN_FILES po potvrzení (stav
     * BASEUI_FCHOOSER_STATE_CLOSED_OK): celé cesty (UTF-8) v pořadí, v jakém do výběru
     * přibyly, pole zakončené NULL. Jinak (ostatní typy, zrušení) NULL. selected_filePathName
     * je pak kopie první položky (kód, který čte jen jednu cestu, dostane první vybraný soubor).
     * Vlastní ho struktura: baseui_filechooser_destroy() ho uvolní (g_strfreev); kdo si ho
     * převezme, nastaví pole na NULL.
     */
    char **selected_paths;
    BaseuiFchooserCb cb;
    gpointer user_data;
    GMutex mutex;
    GCond cond;
} baseui_fchooser_t;

#ifdef __cplusplus
extern "C"
{
#endif

    baseui_fchooser_t *baseui_filechooser_open_file(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, BaseuiFchooserCb cb, gpointer user_data);

    /**
     * @brief Otevře dialog pro výběr jednoho nebo více souborů pro čtení (asynchronně).
     *
     * Jako baseui_filechooser_open_file(), ale dialog dovolí vybrat víc souborů
     * (Ctrl+klik přidá nebo odebere soubor, Shift rozsah, Ctrl+A vše) a po potvrzení
     * vyplní baseui_fchooser_t::selected_paths v pořadí, v jakém soubory do výběru
     * přibyly (rozsah a Ctrl+A v pořadí zobrazení); selected_filePathName = první
     * položka. Pole jména souboru je jen pro čtení (ukazuje jméno nebo počet
     * vybraných souborů).
     *
     * @param category Kategorie souboru pro paměť posledního adresáře (baseui_fchooser_lastdir.h).
     * @param title Titulek dialogu; NULL = výchozí "Open Files".
     * @param filter Filtr souborů (syntaxe ImGuiFileDialog); NULL = všechny soubory.
     * @param path Výchozí adresář; NULL nebo "." = zapamatovaný adresář kategorie.
     * @param cb Callback po zavření dialogu (UI vlákno); dostane strukturu a uvolní ji
     *        baseui_filechooser_destroy(). Smí být NULL.
     * @param user_data Data pro callback.
     * @return Struktura dialogu, nebo NULL při chybě alokace. Je-li jiný dialog už
     *         otevřený, stav je BASEUI_FCHOOSER_STATE_CLOSED_ERROR a callback se zavolá hned.
     * @pre UI vlákno (callback běží v UI vlákně).
     */
    baseui_fchooser_t *baseui_filechooser_open_files(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, BaseuiFchooserCb cb, gpointer user_data);
    baseui_fchooser_t *baseui_filechooser_open_dir(baseui_fchooser_category_t category, const char *title, const char *path, const char *fileName, const char *filePathName, BaseuiFchooserCb cb, gpointer user_data);
    baseui_fchooser_t *baseui_filechooser_open_rw_file(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, BaseuiFchooserCb cb, gpointer user_data);
    baseui_fchooser_t *baseui_filechooser_save_file(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, BaseuiFchooserCb cb, gpointer user_data);
    void baseui_filechooser_destroy(baseui_fchooser_t *fch);

    /**
     * @brief Zjistí, zda může blokující dialog (*_wait) někdo zavřít.
     *
     * @return true s interaktivním GUI; false v --headless (i --mcp-pipe),
     *         kde blokující varianty dialog neotevřou a hned vrátí NULL.
     *
     * @note Hledá v argv (O(n)), volat jen mimo hot path. Bez vedlejších efektů.
     */
    bool baseui_filechooser_can_wait(void);

    char *baseui_filechooser_open_file_wait(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, char **selected_path);
    char *baseui_filechooser_open_dir_wait(baseui_fchooser_category_t category, const char *title, const char *path, const char *fileName, const char *filePathName);
    char *baseui_filechooser_open_rw_file_wait(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, char **selected_path);
    char *baseui_filechooser_save_file_wait(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, char **selected_path);

    const char *baseui_filechooser_get_extension_ptr(const char *filepath);

#ifdef __cplusplus
}
#endif

#endif /* BASEUI_FILECHOOSER_H */
