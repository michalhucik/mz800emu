/**
 * @file sdl_backend.c
 * @brief Implementace SDL backendu
 */

#include <SDL3/SDL.h>
#include <SDL3/SDL_revision.h>
#include <glib.h>
#include <stdio.h>

#include "../sdlapp_options.h"
#include "sdl3_backend.h"

/**
 * @brief Vrátí TRUE pokud byl emulátor spuštěn s CLI volbou @c --headless.
 *
 * Helper pro no-op brány v audio init (a případně dalších bodech, kde
 * je potřeba úplně vynechat SDL device otevření). Video subsystém musí
 * být inicializovaný i v headless režimu, protože hlavní smyčka
 * @ref sdlapp_run() používá @c SDL_PollEvent (= vyžaduje SDL events,
 * které SDL3 váže na SDL_INIT_VIDEO inicializaci).
 *
 * @return TRUE pokud @c --headless je přítomný v argv, jinak FALSE.
 *
 * @note Lookup do argv je O(n) - jen volat z init cest, ne z hot path.
 */
static gboolean sdl3_backend_is_headless(void)
{
    return sdlapp_option_present("--headless") ? TRUE : FALSE;
}

static gboolean sdl3_main_check_version(void)
{
    SDL_Log("Compiled SDL version: %d.%d.%d\n", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_MICRO_VERSION);
    SDL_Log("Compiled SDL rev: %s\n", SDL_REVISION);
    SDL_Log("Compiled SDL ver: %x\n", SDL_VERSION);

    SDL_GetVersion();
    SDL_GetRevision();

    if (!SDL_VERSION_ATLEAST(3, 0, 0))
    {
        SDL_Log("SDL_VERSION is less than 3.0.0");
        return false;
    };

    SDL_Log("Linked SDL ver.: %x", SDL_GetVersion());
    SDL_Log("Linked SDL rev.: %s", SDL_GetRevision());

    return true;
}

static SDL_AssertState sdl3_main_CustomAssertHandler(const SDL_AssertData *data, void *userdata)
{
    (void)userdata;
    fprintf(stderr, "Assert failed: %s, file %s, line %d\n", data->condition, data->filename, data->linenum);
    SDL_TriggerBreakpoint();

    // Můžete vrátit SDL_ASSERTION_RETRY nebo SDL_ASSERTION_BREAK podle potřeby
    return SDL_ASSERTION_ABORT; // nebo jiný stav, např. SDL_ASSERTION_IGNORE, SDL_ASSERTION_RETRY
}

static gboolean global_sdl3_backend_initialized = false;

static gboolean sdl3_main_init(void)
{
    if (global_sdl3_backend_initialized)
    {
        return true;
    };

    global_sdl3_backend_initialized = true;

    SDL_SetLogPriority(
        (SDL_LOG_CATEGORY_APPLICATION |
         SDL_LOG_CATEGORY_ERROR |
         SDL_LOG_CATEGORY_ASSERT |
         SDL_LOG_CATEGORY_SYSTEM |
         SDL_LOG_CATEGORY_AUDIO |
         SDL_LOG_CATEGORY_VIDEO |
         SDL_LOG_CATEGORY_RENDER |
         SDL_LOG_CATEGORY_INPUT |
         SDL_LOG_CATEGORY_TEST),
        SDL_LOG_PRIORITY_VERBOSE);

    if (!sdl3_main_check_version())
        return false;

    SDL_SetAssertionHandler(sdl3_main_CustomAssertHandler, NULL);

    return true;
}

/** @brief Ovladač videa vyžádaný v auto režimu na Linuxu a BSD (X11 přes XWayland, záloha Wayland). */
#define SDL3_BACKEND_VIDEO_DRIVER_AUTO_UNIX "x11,wayland"

st_SDL3_BACKEND_VIDEO_DRIVER_CHOICE sdl3_backend_video_driver_choose(const char *requested, gboolean headless,
                                                                     gboolean unix_desktop, gboolean driver_already_set,
                                                                     gboolean x11_display_set)
{
    st_SDL3_BACKEND_VIDEO_DRIVER_CHOICE choice = {NULL, FALSE};

    if (requested && requested[0] && g_strcmp0(requested, "auto") != 0)
    {
        choice.hint = requested;
        choice.override = TRUE;
        return choice;
    };

    if (headless || !unix_desktop || driver_already_set || !x11_display_set)
    {
        return choice;
    };

    choice.hint = SDL3_BACKEND_VIDEO_DRIVER_AUTO_UNIX;
    return choice;
}

/** @brief Náhradní ovladač videa pro běh bez okna. */
#define SDL3_BACKEND_VIDEO_DRIVER_HEADLESS_FALLBACK "dummy"

const char *sdl3_backend_video_driver_fallback(const char *requested, gboolean headless)
{
    if (!headless)
    {
        return NULL;
    };

    if (requested && requested[0] && g_strcmp0(requested, "auto") != 0)
    {
        return NULL;
    };

    return SDL3_BACKEND_VIDEO_DRIVER_HEADLESS_FALLBACK;
}

/** @brief TRUE, když je proměnná prostředí nastavená a neprázdná. */
static gboolean sdl3_backend_env_set(const char *name)
{
    const char *v = g_getenv(name);
    return (v && v[0]) ? TRUE : FALSE;
}

/**
 * @brief Před první inicializací videa požádá SDL o ovladač podle sdl3_backend_video_driver_choose().
 *
 * Hodnotu volby --video-driver čte přímo z argv (sdlapp_option_value()), takže pravidlo platí
 * i v aplikaci, která volbu nemá v seznamu svých voleb (pak jen auto).
 *
 * @return Výslovně zadaný ovladač (hodnota --video-driver jiná než "auto"), jinak NULL. Pro hlášení chyby.
 */
static const char *sdl3_backend_video_driver_apply(void)
{
#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
    const gboolean unix_desktop = TRUE;
#else
    const gboolean unix_desktop = FALSE;
#endif
    const char *requested = sdlapp_option_value("--video-driver");
    /* SDL_GetHint() vrací i hodnotu proměnné SDL_VIDEO_DRIVER; starší SDL_VIDEODRIVER čte SDL zvlášť. */
    const char *hint_now = SDL_GetHint(SDL_HINT_VIDEO_DRIVER);
    const gboolean driver_already_set = (hint_now && hint_now[0]) || sdl3_backend_env_set("SDL_VIDEODRIVER");

    st_SDL3_BACKEND_VIDEO_DRIVER_CHOICE choice = sdl3_backend_video_driver_choose(
        requested, sdl3_backend_is_headless(), unix_desktop, driver_already_set, sdl3_backend_env_set("DISPLAY"));

    if (choice.hint)
    {
        if (!SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, choice.hint,
                                     choice.override ? SDL_HINT_OVERRIDE : SDL_HINT_NORMAL))
        {
            g_printerr("Can't set SDL video driver hint '%s': %s\n", choice.hint, SDL_GetError());
        };
    };

    return choice.override ? choice.hint : NULL;
}

gboolean sdl3_backend_video_init(void)
{
    if (!sdl3_main_init())
    {
        return false;
    };

    /* Každé volání přičte SDL referenci videa a událostí a každé sdl3_backend_video_quit() ji ubere
     * (SDL_InitSubSystem() a SDL_QuitSubSystem() počítají reference). Volající na tom stojí:
     * sdlapp_new() i inicializace rozhraní videa volají init, iface_exit() ukončuje video dřív, než
     * sdlapp_destroy() zničí hlavní okno. Do 2026-12 tu stálo "už inicializované přeskoč" podle
     * výsledku SDL_InitSubSystem(0), ten je ale v SDL3 bool, ne maska, takže se nepřeskakovalo nikdy. */
    const gboolean first_video_init = (SDL_WasInit(SDL_INIT_VIDEO) == 0) ? TRUE : FALSE;
    const char *requested_driver = NULL;
    if (first_video_init)
    {
        requested_driver = sdl3_backend_video_driver_apply();
    };

    gboolean result = SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);

    /* Běh bez okna na stroji bez zobrazovacího serveru: zkusit náhradní ovladač. */
    const char *fallback = NULL;
    if (!result && first_video_init)
    {
        fallback = sdl3_backend_video_driver_fallback(sdlapp_option_value("--video-driver"),
                                                      sdl3_backend_is_headless());
    };

    if (fallback)
    {
        g_printerr("SDL video: %s; running without a window, trying the SDL video driver %s\n", SDL_GetError(),
                   fallback);
        SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, fallback, SDL_HINT_OVERRIDE);
        result = SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
    };

    if (!result)
    {
        if (requested_driver)
        {
            g_printerr("Can't initialize SDL VIDEO with --video-driver %s: %s\n", requested_driver, SDL_GetError());
        }
        else if (fallback)
        {
            g_printerr("Can't initialize SDL VIDEO with the driver %s: %s\n", fallback, SDL_GetError());
        }
        else
        {
            g_printerr("Can't initialize SDL VIDEO: %s\n", SDL_GetError());
        };
        return FALSE;
    };

    if (first_video_init)
    {
        const char *driver = SDL_GetCurrentVideoDriver();
        SDL_Log("SDL video driver: %s", driver ? driver : "(none)");
    };

    return TRUE;
}

void sdl3_backend_video_quit(void)
{
    if (SDL_WasInit(SDL_INIT_VIDEO | SDL_INIT_EVENTS))
    {
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS);
    };
}

gboolean sdl3_backend_video_opengl_init(void)
{
    if (!sdl3_backend_video_init())
    {
        return false;
    };

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);

    // Create window with graphics context
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);

    return TRUE;
}

gboolean sdl3_backend_joy_init(void)
{
    if (!sdl3_backend_video_init())
    {
        return false;
    };

    if (SDL_WasInit(SDL_INIT_JOYSTICK))
    {
        return true;
    };

    /* SDL_InitSubSystem() vrací v SDL3 true při úspěchu (do 2026-12 tu byla podmínka obráceně:
     * úspěch se hlásil jako chyba a první inicializace vracela FALSE). */
    if (!SDL_InitSubSystem(SDL_INIT_JOYSTICK))
    {
        g_printerr("Can't initialize SDL JOYSTICK: %s\n", SDL_GetError());
        return FALSE;
    };

    return TRUE;
}

void sdl3_backend_joy_quit(void)
{
    if (SDL_WasInit(SDL_INIT_JOYSTICK))
    {
        SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
    };
}

gboolean sdl3_backend_audio_init(void)
{
    if (!sdl3_main_init())
    {
        return false;
    };

    /* Headless režim: žádný audio device se neotevírá. Vrátíme TRUE,
     * aby vyšší vrstvy (iface_audio) pokračovaly v inicializaci svých
     * interních bufferů a state machine, ale samotný SDL_OpenAudioDeviceStream
     * je gated v iface-audio/sdl3/sdl3_audio.c::iface_audio_lowlevel_init. */
    if (sdl3_backend_is_headless())
    {
        return TRUE;
    };

    /* Počítání referencí jako u videa (sdl3_backend_video_init()): každé volání přičte, každé
     * sdl3_backend_audio_quit() ubere. */
    const gboolean first_audio_init = (SDL_WasInit(SDL_INIT_AUDIO) == 0) ? TRUE : FALSE;

    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
    {
        g_printerr("Can't initialize SDL AUDIO: %s\n", SDL_GetError());
        return FALSE;
    }

    if (first_audio_init)
    {
        const char *driver = SDL_GetCurrentAudioDriver();
        SDL_Log("SDL audio driver: %s", driver ? driver : "(none)");
    };

    return TRUE;
}

void sdl3_backend_audio_quit(void)
{
    /* V headless režimu jsme SDL_INIT_AUDIO nikdy nealokovali (viz
     * @ref sdl3_backend_audio_init), proto není co ukončovat. */
    if (sdl3_backend_is_headless())
    {
        return;
    };

    if (SDL_WasInit(SDL_INIT_AUDIO))
    {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    };
}

void sdl3_backend_quit(void)
{
    if (!global_sdl3_backend_initialized)
    {
        return;
    };

    global_sdl3_backend_initialized = false;

    if (SDL_WasInit(0))
    {
        SDL_Quit();
    };
}