/**
 * @file open_files.c
 * @brief Soubory k otevření v GUI: implementace open_files.h.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#include "open_files.h"

#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "main.h" /* g_sdlapp */
#include "instance_link.h"
#include "libs/sdlapp/sdlapp.h"
#include "libs/sdlapp/sdlapp_options.h"
#include "libs/sdlapp/sdlapp_paths.h"

/** @brief Začátek zprávy mezi procesy (i s ukončovací nulou). */
#define OPEN_FILES_MSG_MAGIC "MZEMU-OPEN-1"

/** @brief Jak často se vyzvedávají soubory z dalších spuštění (ms). */
#define OPEN_FILES_POLL_MS 100

/** @brief Volba, která vynechá předání běžícímu emulátoru. */
#define OPEN_FILES_OPT_NEW_PROCESS "--new-process"

/** @brief Fronta kroků (st_OPEN_FILES_STEP, vlastní ji modul). */
static GQueue s_queue = G_QUEUE_INIT;

/** @brief Příjem souborů z dalších spuštění; NULL = tento proces nepřijímá. */
static st_INSTANCE_LINK *s_link = NULL;

/** @brief Smí se soubory z dalších spuštění přijímat (open_files_set_accept())? */
static bool s_accept = true;

/** @brief Přišly soubory a hlavní okno se má přenést do popředí. */
static bool s_raise = false;


en_OPEN_FILE_KIND open_files_kind(const char *path)
{
    /** @brief Přípona a druh. */
    static const struct {
        const char *ext;        /**< přípona s tečkou, malými písmeny */
        en_OPEN_FILE_KIND kind; /**< druh */
    } map[] = {
        { ".dsk", OPEN_FILE_DSK },
        { ".mzq", OPEN_FILE_QD },       { ".qdf", OPEN_FILE_QD },
        { ".qd", OPEN_FILE_QD },
        { ".tmz", OPEN_FILE_TAPE },     { ".tzx", OPEN_FILE_TAPE },
        { ".mzt", OPEN_FILE_TAPE },     { ".m12", OPEN_FILE_TAPE },
        { ".tap", OPEN_FILE_TAPE },     { ".wav", OPEN_FILE_TAPE },
        { ".wave", OPEN_FILE_TAPE },
        { ".lep", OPEN_FILE_TAPE },     { ".l16", OPEN_FILE_TAPE },
        { ".mzf", OPEN_FILE_MZF },
        { ".mzs", OPEN_FILE_SNAPSHOT },
        { ".mzr", OPEN_FILE_REPLAY },
    };
    const char *dot = path ? strrchr(path, '.') : NULL;
    if (!dot) return OPEN_FILE_UNKNOWN;
    for (size_t i = 0; i < G_N_ELEMENTS(map); i++)
    {
        if (g_ascii_strcasecmp(dot, map[i].ext) == 0) return map[i].kind;
    }
    return OPEN_FILE_UNKNOWN;
}


void open_files_step_free(void *step)
{
    st_OPEN_FILES_STEP *s = step;
    if (!s) return;
    g_ptr_array_unref(s->paths);
    g_free(s);
}


/**
 * @brief Nový krok s jednou cestou.
 * @param kind Druh. @param path Cesta (zkopíruje se).
 * @return Krok (open_files_step_free()).
 */
static st_OPEN_FILES_STEP *open_files_step_new(en_OPEN_FILE_KIND kind, const char *path)
{
    st_OPEN_FILES_STEP *s = g_new0(st_OPEN_FILES_STEP, 1);
    s->kind = kind;
    s->paths = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(s->paths, g_strdup(path));
    return s;
}


GPtrArray *open_files_plan(const char *const *paths, int count, bool run_mzf)
{
    GPtrArray *steps = g_ptr_array_new_with_free_func(open_files_step_free);
    st_OPEN_FILES_STEP *tape = NULL;
    int drive = 0;
    for (int i = 0; paths && i < count; i++)
    {
        if (!paths[i] || !paths[i][0]) continue;
        const en_OPEN_FILE_KIND kind = open_files_kind(paths[i]);
        if (kind == OPEN_FILE_TAPE || kind == OPEN_FILE_MZF)
        {
            if (tape)
            {
                tape->kind = OPEN_FILE_TAPE;
                g_ptr_array_add(tape->paths, g_strdup(paths[i]));
            }
            else
            {
                tape = open_files_step_new((kind == OPEN_FILE_MZF && run_mzf) ? OPEN_FILE_MZF : OPEN_FILE_TAPE, paths[i]);
            }
            continue;
        }
        st_OPEN_FILES_STEP *s = open_files_step_new(kind, paths[i]);
        if (kind == OPEN_FILE_DSK) s->drive = drive++;
        g_ptr_array_add(steps, s);
    }
    if (tape) g_ptr_array_add(steps, tape);
    return steps;
}


void open_files_push(const char *const *paths, int count, bool run_mzf)
{
    GPtrArray *steps = open_files_plan(paths, count, run_mzf);
    g_ptr_array_set_free_func(steps, NULL); /* kroky přebírá fronta */
    for (guint i = 0; i < steps->len; i++) g_queue_push_tail(&s_queue, g_ptr_array_index(steps, i));
    g_ptr_array_unref(steps);
}


st_OPEN_FILES_STEP *open_files_take(void)
{
    return g_queue_pop_head(&s_queue);
}


void open_files_put_back(st_OPEN_FILES_STEP *step)
{
    if (step) g_queue_push_head(&s_queue, step);
}


bool open_files_pending(void)
{
    return !g_queue_is_empty(&s_queue);
}


char *open_files_msg_encode(const char *const *paths, int count, size_t *size)
{
    GString *msg = g_string_new_len(OPEN_FILES_MSG_MAGIC, sizeof(OPEN_FILES_MSG_MAGIC));
    bool ok = (count > 0);
    for (int i = 0; ok && i < count; i++)
    {
        ok = paths[i] && g_path_is_absolute(paths[i]);
        if (ok) g_string_append_len(msg, paths[i], (gssize)strlen(paths[i]) + 1);
    }
    if (!ok || msg->len > OPEN_FILES_MSG_MAX)
    {
        g_string_free(msg, TRUE);
        return NULL;
    }
    *size = msg->len;
    return g_string_free(msg, FALSE);
}


char **open_files_msg_decode(const void *data, size_t size)
{
    const char *p = data;
    const size_t head = sizeof(OPEN_FILES_MSG_MAGIC);
    if (!p || size <= head || size > OPEN_FILES_MSG_MAX || p[size - 1] != '\0') return NULL;
    if (memcmp(p, OPEN_FILES_MSG_MAGIC, head) != 0) return NULL;
    GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
    for (size_t at = head; at < size; at += strlen(p + at) + 1)
    {
        if (!g_path_is_absolute(p + at) || !g_utf8_validate(p + at, -1, NULL))
        {
            g_ptr_array_unref(out);
            return NULL;
        }
        g_ptr_array_add(out, g_strdup(p + at));
    }
    g_ptr_array_add(out, NULL);
    g_ptr_array_set_free_func(out, NULL);
    return (char **)g_ptr_array_free(out, FALSE);
}


/**
 * @brief Příjem zprávy jiného procesu (instance_message_cb_t): jen zařadí soubory.
 * @param data Zpráva. @param size Délka. @param user Nepoužito.
 * @return true = přijato; false = cizí zpráva, nebo se emulátor ukončuje.
 */
static bool open_files_on_message(const void *data, size_t size, void *user)
{
    (void)user;
    if (!s_accept) return false;
    char **paths = open_files_msg_decode(data, size);
    if (!paths) return false;
    open_files_push((const char *const *)paths, (int)g_strv_length(paths), true);
    g_strfreev(paths);
    s_raise = true;
    return true;
}


/**
 * @brief Klíč běžícího programu: emulátory různých strojů si soubory nepředávají.
 * @return Jméno programu bez přípony.
 */
static const char *open_files_program(void)
{
#if MZARCH == 700 && MZTVSYS == MZTVSYS_NTSC
    return "mz700emu-ntsc";
#elif MZARCH == 700
    return "mz700emu-pal";
#else
    return MZARCH_NAME "emu";
#endif
}


bool open_files_startup(void)
{
    const int count = sdlapp_option_file_count();
    const bool new_process = sdlapp_option_present(OPEN_FILES_OPT_NEW_PROCESS);
    /* jiná volba = emulátor s vlastním nastavením: nepředává a nepřijímá */
    const bool plain = sdlapp_options_only_files(OPEN_FILES_OPT_NEW_PROCESS);

    GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
    for (int i = 0; i < count; i++) g_ptr_array_add(paths, g_canonicalize_filename(sdlapp_option_file(i), NULL));

    bool handed = false;
    if (plain)
    {
        SdlAppPaths *dirs = sdlapp_paths_new();
        size_t size = 0;
        char *msg = new_process ? NULL : open_files_msg_encode((const char *const *)paths->pdata, count, &size);
        /* druhý pokus: běžící emulátor mohl mezi zjištěním a zprávou skončit */
        for (int attempt = 0; attempt < 2 && !handed; attempt++)
        {
            if (instance_link_open(dirs->cfg_dir, open_files_program(), open_files_on_message, NULL, &s_link) != INSTANCE_LINK_OTHER) break;
            if (!msg) break;
            handed = instance_link_send(dirs->cfg_dir, open_files_program(), msg, size, INSTANCE_LINK_TIMEOUT_MS);
        }
        g_free(msg);
        sdlapp_paths_destroy(dirs);
    }
    if (handed) printf("Files opened in the running emulator.\n");
    else open_files_push((const char *const *)paths->pdata, count, true);
    g_ptr_array_unref(paths);
    return handed;
}


/**
 * @brief Časovač hlavního vlákna: příjem zpráv (na Windows je doručí smyčka SDL) a zvednutí hlavního okna po přijetí souborů.
 *
 * Časovač, ne snímek GUI: zminimalizované okno snímky kreslit nemusí.
 * @param timer_id Nepoužito. @param user_data Nepoužito.
 * @return TRUE (běží do konce programu).
 */
static gboolean open_files_poll(guint timer_id, gpointer user_data)
{
    (void)timer_id;
    (void)user_data;
    instance_link_poll(s_link);
    if (!s_raise) return TRUE;
    SdlAppWindowManager *wm = sdlapp_get_winmanager(g_sdlapp);
    SdlAppWindow *win = wm ? sdlapp_winmanager_get_window_by_name(wm, "main_window") : NULL;
    if (!win || !win->sdl_window) return TRUE; /* okno teprve vzniká */
    s_raise = false;
    if (SDL_GetWindowFlags(win->sdl_window) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(win->sdl_window);
    SDL_RaiseWindow(win->sdl_window);
    return TRUE;
}


void open_files_listen(void)
{
    if (s_link) (void)sdlapp_add_timer(g_sdlapp, OPEN_FILES_POLL_MS, open_files_poll, NULL);
}


void open_files_set_accept(bool accept)
{
    s_accept = accept;
}


void open_files_exit(void)
{
    instance_link_close(s_link);
    s_link = NULL;
    g_queue_clear_full(&s_queue, open_files_step_free);
}
