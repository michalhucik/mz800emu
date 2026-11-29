#include "main.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <glib.h>

// Lokalizace
#include "i18n.h"

#include "baseui_filechooser.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#include "libs/sdlapp/sdlapp.h"
#include "libs/sdlapp/sdlapp_options.h"

/**
 * @brief Destrukce struktury filechooseru. Vse co není NULL je uvolněno.
 * @param fch Ukazatel na strukturu filechooseru
 * @return void
 */
void baseui_filechooser_destroy(baseui_fchooser_t *fch)
{
    if (fch == NULL)
    {
        return;
    };
    g_mutex_lock(&fch->mutex);
    if (fch->selected_filePathName != NULL)
    {
        free(fch->selected_filePathName);
        fch->selected_filePathName = NULL;
    };
    if (fch->selected_path != NULL)
    {
        free(fch->selected_path);
        fch->selected_path = NULL;
    };
    g_strfreev(fch->selected_paths);
    fch->selected_paths = NULL;
    if (fch->title != NULL)
    {
        g_free(fch->title);
        fch->title = NULL;
    };
    if (fch->filter != NULL)
    {
        g_free(fch->filter);
        fch->filter = NULL;
    };
    if (fch->filePathName != NULL)
    {
        g_free(fch->filePathName);
        fch->filePathName = NULL;
    };
    if (fch->path != NULL)
    {
        g_free(fch->path);
        fch->path = NULL;
    };
    if (fch->fileName != NULL)
    {
        g_free(fch->fileName);
        fch->fileName = NULL;
    };
    g_mutex_unlock(&fch->mutex);
    g_mutex_clear(&fch->mutex);
    g_cond_clear(&fch->cond);
    free(fch);
}

/**
 * @brief Alokuje a naplní strukturu filechooseru (dialog ještě neotevře).
 *
 * Řetězce si kopíruje (g_strdup). Výchozí umístění dialogu se zde neurčuje,
 * to dělá až imgui_filechooser_new() podle kategorie a paměti adresářů.
 *
 * @param category Kategorie souboru pro paměť posledního adresáře
 * @param title Titulek dialogu; NULL = výchozí podle typu
 * @param filter Filtr souborů, nebo NULL
 * @param path Výchozí adresář, nebo NULL (uloží se ".")
 * @param fileName Výchozí název souboru, nebo NULL
 * @param filePathName Plná cesta k souboru, nebo NULL (pak se použije path + fileName)
 * @param cb Callback po zavření dialogu, nebo NULL
 * @param user_data Data pro callback
 * @param type Typ dialogu
 * @return Nová struktura (uvolnit baseui_filechooser_destroy()), nebo NULL při chybě alokace
 */
static baseui_fchooser_t *baseui_filechooser_create_new(baseui_fchooser_category_t category,const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, BaseuiFchooserCb cb, gpointer user_data, baseui_fchooser_type_t type)
{
    baseui_fchooser_t *fch = g_new0(baseui_fchooser_t, 1);
    if (fch == NULL)
    {
        return NULL;
    };
    fch->state = BASEUI_FCHOOSER_STATE_CREATED;

    const char *default_title = NULL;
    switch (type)
    {
    case BASEUI_FCHOOSER_TYPE_OPEN_FILE:
        default_title = _("Open File");
        break;
    case BASEUI_FCHOOSER_TYPE_SAVE_FILE:
        default_title = _("Save File");
        break;
    case BASEUI_FCHOOSER_TYPE_RW_FILE:
        default_title = _("Open RW File");
        break;
    case BASEUI_FCHOOSER_TYPE_OPEN_DIR:
        default_title = _("Open Directory");
        break;
    case BASEUI_FCHOOSER_TYPE_OPEN_FILES:
        default_title = _("Open Files");
        break;
    default:
        default_title = _("Untitled File Chooser");
        break;
    }

    fch->title = (title != NULL) ? g_strdup(title) : g_strdup(default_title);
    fch->filter = (filter != NULL) ? g_strdup(filter) : NULL;

    if (filePathName != NULL)
    {
        fch->filePathName = g_strdup(filePathName);
    }
    else
    {
        fch->path = (path != NULL) ? g_strdup(path) : g_strdup(".");
        fch->fileName = (fileName != NULL) ? g_strdup(fileName) : NULL;
    };

    fch->selected_filePathName = NULL;
    fch->selected_path = NULL;
    fch->selected_paths = NULL;
    fch->cb = cb;
    fch->user_data = user_data;
    fch->type = type;
    fch->category = category;
    g_mutex_init(&fch->mutex);
    g_cond_init(&fch->cond);
    return fch;
}

/**
 * @brief Otevře dialog pro výběr souboru pro čtení.
 * @param category Kategorie souboru pro paměť posledního adresáře (baseui_fchooser_lastdir.h)
 * @param title Titulek dialogu
 * @param filter Filtr souborů
 * @param path Výchozí adresář; NULL nebo "." = zapamatovaný adresář kategorie (viz baseui_fchooser_lastdir_resolve())
 * @param fileName Výchozí název souboru
 * @param filePathName Plná cesta a název souboru k otevření; má přednost před path, pokud jeho adresář existuje
 * @param cb Callback funkce
 * @param user_data Data pro callback funkci
 * @return Ukazatel na strukturu filechooseru
 */
baseui_fchooser_t *baseui_filechooser_open_file(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, BaseuiFchooserCb cb, gpointer user_data)
{
    baseui_fchooser_t *fch = baseui_filechooser_create_new(category, title, filter, path, fileName, filePathName, cb, user_data, BASEUI_FCHOOSER_TYPE_OPEN_FILE);
    if (fch == NULL)
    {
        return NULL;
    };
    imgui_filechooser_new(fch);
    return fch;
}

/* Doxygen viz baseui_filechooser.h. */
baseui_fchooser_t *baseui_filechooser_open_files(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, BaseuiFchooserCb cb, gpointer user_data)
{
    baseui_fchooser_t *fch = baseui_filechooser_create_new(category, title, filter, path, NULL, NULL, cb, user_data, BASEUI_FCHOOSER_TYPE_OPEN_FILES);
    if (fch == NULL)
    {
        return NULL;
    };
    imgui_filechooser_new(fch);
    return fch;
}

/**
 * @brief Otevře dialog pro výběr adresáře.
 * @param category Kategorie souboru pro paměť posledního adresáře (baseui_fchooser_lastdir.h)
 * @param title Titulek dialogu
 * @param path Výchozí adresář; NULL nebo "." = zapamatovaný adresář kategorie (viz baseui_fchooser_lastdir_resolve())
 * @param fileName Výchozí název souboru
 * @param filePathName Plná cesta a název souboru k otevření; má přednost před path, pokud jeho adresář existuje
 * @param cb Callback funkce
 * @param user_data Data pro callback funkci
 * @return Ukazatel na strukturu filechooseru
 */
baseui_fchooser_t *baseui_filechooser_open_dir(baseui_fchooser_category_t category, const char *title, const char *path, const char *fileName, const char *filePathName, BaseuiFchooserCb cb, gpointer user_data)
{
    baseui_fchooser_t *fch = baseui_filechooser_create_new(category, title, NULL, path, fileName, filePathName, cb, user_data, BASEUI_FCHOOSER_TYPE_OPEN_DIR);
    if (fch == NULL)
    {
        return NULL;
    };
    imgui_filechooser_new(fch);
    return fch;
}

/**
 * @brief Otevře dialog pro výběr souboru pro čtení a zápis, nebo vytvoření nového souboru. Pokud soubor existuje, nezeptá se na přepsání.
 * @param category Kategorie souboru pro paměť posledního adresáře (baseui_fchooser_lastdir.h)
 * @param title Titulek dialogu
 * @param filter Filtr souborů
 * @param path Výchozí adresář; NULL nebo "." = zapamatovaný adresář kategorie (viz baseui_fchooser_lastdir_resolve())
 * @param fileName Výchozí název souboru
 * @param filePathName Plná cesta a název souboru k otevření; má přednost před path, pokud jeho adresář existuje
 * @param cb Callback funkce
 * @param user_data Data pro callback funkci
 * @return Ukazatel na strukturu filechooseru
 */
baseui_fchooser_t *baseui_filechooser_open_rw_file(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, BaseuiFchooserCb cb, gpointer user_data)
{
    baseui_fchooser_t *fch = baseui_filechooser_create_new(category, title, filter, path, fileName, filePathName, cb, user_data, BASEUI_FCHOOSER_TYPE_RW_FILE);
    if (fch == NULL)
    {
        return NULL;
    };
    imgui_filechooser_new(fch);
    return fch;
}

/**
 * @brief Otevře dialog pro výběr souboru pro zápis (vytvoření). Pokud soubor existuje, zeptá se na přepsání.
 * @param category Kategorie souboru pro paměť posledního adresáře (baseui_fchooser_lastdir.h)
 * @param title Titulek dialogu
 * @param filter Filtr souborů
 * @param path Výchozí adresář; NULL nebo "." = zapamatovaný adresář kategorie (viz baseui_fchooser_lastdir_resolve())
 * @param fileName Výchozí název souboru
 * @param filePathName Plná cesta a název souboru k otevření; má přednost před path, pokud jeho adresář existuje
 * @param cb Callback funkce
 * @param user_data Data pro callback funkci
 * @return Ukazatel na strukturu filechooseru
 */
baseui_fchooser_t *baseui_filechooser_save_file(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, BaseuiFchooserCb cb, gpointer user_data)
{
    baseui_fchooser_t *fch = baseui_filechooser_create_new(category, title, filter, path, fileName, filePathName, cb, user_data, BASEUI_FCHOOSER_TYPE_SAVE_FILE);
    if (fch == NULL)
    {
        return NULL;
    };
    imgui_filechooser_new(fch);
    return fch;
}

/**
 * @brief Zjistí, zda může blokující dialog vůbec někdo zavřít.
 *
 * V režimu --headless (včetně --mcp-pipe, které --headless vkládá do argv)
 * neběží okno ani uživatel, který by dialog potvrdil nebo zrušil. Blokující
 * varianta (*_wait) by pak čekala, dokud běží sdlapp, tedy navždy. Když ji
 * volá EMU vlákno (CMT hack z instrukce OUT), zastaví se emulace i vyřizování
 * příkazů dbgapi a MCP odpovídá jen "Emulator busy".
 *
 * @return true, pokud je k dispozici interaktivní GUI; false v --headless.
 *
 * @note Hledá v argv (O(n)), volat jen mimo hot path.
 */
bool baseui_filechooser_can_wait(void)
{
    return !sdlapp_option_present("--headless");
}

/**
 * @brief Čeká na dokončení dialogu a vrátí vybraný soubor, nebo adresář.
 * @param fch Ukazatel na strukturu filechooseru
 * @param selected_path Ukazatel na proměnnou, kam se uloží vybraný adresář (pouze pokud neni NULL)
 * @return Vybraný soubor, nebo NULL
 */
static char *baseui_filechooser_wait(baseui_fchooser_t *fch, char **selected_path)
{
    if (selected_path != NULL)
    {
        *selected_path = NULL;
    };

    g_mutex_lock(&fch->mutex);
    // Cekame na dokonceni dialogu, nebo na ukonceni sdlapp (1s)
    while ((fch->state == BASEUI_FCHOOSER_STATE_OPENED) && (sdlapp_is_running(g_sdlapp)))
    {
        g_cond_wait_until(&fch->cond, &fch->mutex, g_get_monotonic_time() + 1000000);
    };
    g_mutex_unlock(&fch->mutex);

    if (!sdlapp_is_running(g_sdlapp))
    {
        baseui_filechooser_destroy(fch);
        return NULL;
    };

    char *selected = NULL;

    if (fch->state == BASEUI_FCHOOSER_STATE_CLOSED_OK)
    {
        switch (fch->type)
        {
        case BASEUI_FCHOOSER_TYPE_OPEN_FILE:
        case BASEUI_FCHOOSER_TYPE_OPEN_FILES: /* blokující varianta nemá; vrátila by první soubor */
        case BASEUI_FCHOOSER_TYPE_SAVE_FILE:
        case BASEUI_FCHOOSER_TYPE_RW_FILE:
            if (selected_path != NULL)
            {
                *selected_path = fch->selected_path;
                fch->selected_path = NULL;
            };
            selected = fch->selected_filePathName;
            fch->selected_filePathName = NULL;
            break;

        case BASEUI_FCHOOSER_TYPE_OPEN_DIR:
            selected = fch->selected_path;
            fch->selected_path = NULL;
            break;

        default:
            break;
        };
    };

    baseui_filechooser_destroy(fch);
    return selected;
}

/**
 * @brief Otevře dialog pro výběr souboru pro čtení a vrátí vybraný soubor. Čeká na dokončení dialogu.
 * @param category Kategorie souboru pro paměť posledního adresáře (baseui_fchooser_lastdir.h)
 * @param title Titulek dialogu
 * @param filter Filtr souborů
 * @param path Výchozí adresář; NULL nebo "." = zapamatovaný adresář kategorie (viz baseui_fchooser_lastdir_resolve())
 * @param fileName Výchozí název souboru
 * @param filePathName Plná cesta a název souboru k otevření; má přednost před path, pokud jeho adresář existuje
 * @param selected_path Ukazatel na proměnnou, kam se uloží vybraný adresář (pouze pokud neni NULL)
 * @return Vybraný soubor (vlastní ho volající, uvolnit g_free()), nebo NULL
 *         při zrušení dialogu, ukončení aplikace nebo bez GUI.
 *
 * @note Bez interaktivního GUI (--headless, --mcp-pipe) dialog vůbec
 *       neotevře a hned vrátí NULL (viz baseui_filechooser_can_wait()),
 *       jinak by volající vlákno čekalo navždy.
 * @pre Nevolat z UI vlákna (blokuje do zavření dialogu).
 */
char *baseui_filechooser_open_file_wait(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, char **selected_path)
{
    /* Bez GUI by dialog nikdo nezavřel - vrátit "zrušeno" hned. */
    if (!baseui_filechooser_can_wait())
    {
        if (selected_path != NULL)
            *selected_path = NULL;
        return NULL;
    };
    baseui_fchooser_t *fch = baseui_filechooser_open_file(category, title, filter, path, fileName, filePathName, NULL, NULL);
    if (fch == NULL)
    {
        if (selected_path != NULL)
            *selected_path = NULL;
        return NULL;
    };
    return baseui_filechooser_wait(fch, selected_path);
}

/**
 * @brief Otevře dialog pro výběr adresáře a vrátí vybraný adresář. Čeká na dokončení dialogu.
 * @param category Kategorie souboru pro paměť posledního adresáře (baseui_fchooser_lastdir.h)
 * @param title Titulek dialogu
 * @param path Výchozí adresář; NULL nebo "." = zapamatovaný adresář kategorie (viz baseui_fchooser_lastdir_resolve())
 * @param fileName Výchozí název souboru
 * @param filePathName Plná cesta a název souboru k otevření; má přednost před path, pokud jeho adresář existuje
 * @return Vybraný adresář (vlastní ho volající, uvolnit g_free()), nebo NULL
 *         při zrušení dialogu, ukončení aplikace nebo bez GUI.
 *
 * @note Bez interaktivního GUI (--headless, --mcp-pipe) dialog vůbec
 *       neotevře a hned vrátí NULL (viz baseui_filechooser_can_wait()),
 *       jinak by volající vlákno čekalo navždy.
 * @pre Nevolat z UI vlákna (blokuje do zavření dialogu).
 */
char *baseui_filechooser_open_dir_wait(baseui_fchooser_category_t category, const char *title, const char *path, const char *fileName, const char *filePathName)
{
    /* Bez GUI by dialog nikdo nezavřel - vrátit "zrušeno" hned. */
    if (!baseui_filechooser_can_wait())
    {
        return NULL;
    };
    baseui_fchooser_t *fch = baseui_filechooser_open_dir(category, title, path, fileName, filePathName, NULL, NULL);
    if (fch == NULL)
    {
        return NULL;
    };
    return baseui_filechooser_wait(fch, NULL);
}

/**
 * @brief Otevře dialog pro výběr souboru pro čtení a zápis, nebo vytvoření nového souboru a vrátí vybraný soubor. Čeká na dokončení dialog
 * @param category Kategorie souboru pro paměť posledního adresáře (baseui_fchooser_lastdir.h)
 * @param title Titulek dialogu
 * @param filter Filtr souborů
 * @param path Výchozí adresář; NULL nebo "." = zapamatovaný adresář kategorie (viz baseui_fchooser_lastdir_resolve())
 * @param fileName Výchozí název souboru
 * @param filePathName Plná cesta a název souboru k otevření; má přednost před path, pokud jeho adresář existuje
 * @param selected_path Ukazatel na proměnnou, kam se uloží vybraný adresář (pouze pokud neni NULL)
 * @return Vybraný soubor (vlastní ho volající, uvolnit g_free()), nebo NULL
 *         při zrušení dialogu, ukončení aplikace nebo bez GUI.
 *
 * @note Bez interaktivního GUI (--headless, --mcp-pipe) dialog vůbec
 *       neotevře a hned vrátí NULL (viz baseui_filechooser_can_wait()),
 *       jinak by volající vlákno čekalo navždy.
 * @pre Nevolat z UI vlákna (blokuje do zavření dialogu).
 */
char *baseui_filechooser_open_rw_file_wait(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, char **selected_path)
{
    /* Bez GUI by dialog nikdo nezavřel - vrátit "zrušeno" hned. */
    if (!baseui_filechooser_can_wait())
    {
        if (selected_path != NULL)
            *selected_path = NULL;
        return NULL;
    };
    baseui_fchooser_t *fch = baseui_filechooser_open_rw_file(category, title, filter, path, fileName, filePathName, NULL, NULL);
    if (fch == NULL)
    {
        if (selected_path != NULL)
            *selected_path = NULL;
        return NULL;
    };
    return baseui_filechooser_wait(fch, selected_path);
}

/**
 * @brief Otevře dialog pro výběr souboru pro zápis (vytvoření) a vrátí vybraný soubor. Čeká na dokončení dialogu.
 * @param category Kategorie souboru pro paměť posledního adresáře (baseui_fchooser_lastdir.h)
 * @param title Titulek dialogu
 * @param filter Filtr souborů
 * @param path Výchozí adresář; NULL nebo "." = zapamatovaný adresář kategorie (viz baseui_fchooser_lastdir_resolve())
 * @param fileName Výchozí název souboru
 * @param filePathName Plná cesta a název souboru k otevření; má přednost před path, pokud jeho adresář existuje
 * @param selected_path Ukazatel na proměnnou, kam se uloží vybraný adresář (pouze pokud neni NULL)
 * @return Vybraný soubor (vlastní ho volající, uvolnit g_free()), nebo NULL
 *         při zrušení dialogu, ukončení aplikace nebo bez GUI.
 *
 * @note Bez interaktivního GUI (--headless, --mcp-pipe) dialog vůbec
 *       neotevře a hned vrátí NULL (viz baseui_filechooser_can_wait()),
 *       jinak by volající vlákno čekalo navždy.
 * @pre Nevolat z UI vlákna (blokuje do zavření dialogu).
 */
char *baseui_filechooser_save_file_wait(baseui_fchooser_category_t category, const char *title, const char *filter, const char *path, const char *fileName, const char *filePathName, char **selected_path)
{
    /* Bez GUI by dialog nikdo nezavřel - vrátit "zrušeno" hned. */
    if (!baseui_filechooser_can_wait())
    {
        if (selected_path != NULL)
            *selected_path = NULL;
        return NULL;
    };
    baseui_fchooser_t *fch = baseui_filechooser_save_file(category, title, filter, path, fileName, filePathName, NULL, NULL);
    if (fch == NULL)
    {
        if (selected_path != NULL)
            *selected_path = NULL;
        return NULL;
    };
    return baseui_filechooser_wait(fch, selected_path);
}

/**
 * @brief Získá příponu souboru z cesty k souboru. Pozor, vrací i tečku před příponou.
 * @param filepath Cesta k souboru
 * @return Ukazatel na příponu souboru, nebo NULL pokud není nalezena
 */
const char *baseui_filechooser_get_extension_ptr(const char *filepath)
{
    if (filepath == NULL)
        return NULL;

    const char *dot = NULL;
    const char *p = filepath;

    while (*p)
    {
        if (*p == '.')
        {
            dot = p;
        }

        p = g_utf8_next_char(p);
    }

    return dot;
};
