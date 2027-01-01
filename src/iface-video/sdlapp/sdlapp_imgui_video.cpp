#include "main.h"
#ifdef WINDOWS
#include <windows.h>
#endif
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include "libs/imgui/imgui.h"
#include "libs/sdlapp/sdlapp.h"
#include "libs/sdlapp/sdlapp_options.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/bootstrap/images.h"
#include "iface/iface_video.h"
#include "emulator/display.h"
#include "iface-video/sdl3/iface_video_sdl3.h"
#include "iface-video/sdl3/iface_sdl3_events.h"
#include "ui-imgui/imgui_windows.h"
#include "emulator/cfgmain.h"
#include "mzarch/mzarch_config.h"
#include "ui-imgui/videorec/videorec_menu.h"
#include "ui-imgui/topmenu/topmenu.h"
#include "ui-imgui/screenshot/screenshot_ui.h"
#include "ui-imgui/audiocap/audio_capture_ui.h"
#include "ui-imgui/cmt/imgui_cmt.h"
#include "ui-imgui/devices/media_exit_dialog.h"
#include "ui-imgui/cmt/cmt_window.h"
#include "ui-imgui/plotter/plotter_window.h"
#include "ui-imgui/debugger/psg_audio_scope_window.h"
#include "ui-imgui/debugger/pcg/pcg_window.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_window.h"
#include "ui-imgui/cmt/cmt_analyze_dialog.h"
#if MZARCH == 700
#include "ui-imgui/mz700/devices/kp80/kp80_window.h"
#endif
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
#include "ui-imgui/debugger/debugger_cfg.h"
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
#endif
/* ui_scale_cfg_register(): ruční měřítko UI ([UI]) platí i v buildu bez debuggeru */
#include "ui-imgui/uikit/ui_scale_cfg.h"
/* žádost o fokus hlavního okna (main_window_focus_request()) */
#include "ui-imgui/main_window_focus.h"

/* Příznak neúplných řádků obrazu musí být znám: nedefinované makro by se v #if tiše vyhodnotilo jako 0. */
#ifndef VIDEO_DISPLAY_PARTIAL_EDGE_ROWS
#error "VIDEO_DISPLAY_PARTIAL_EDGE_ROWS is not defined (hw-generic/gdg/video.h)"
#endif

// #include "imgui_impl_sdl3.h"
// #include "imgui_impl_sdlrenderer3.h"
// #include "imgui_impl_opengl3.h"
// #include <stdio.h>
// #if defined(IMGUI_IMPL_OPENGL_ES2)
// #include <SDL3/SDL_opengles2.h>
// #else
// #endif

//#define IFACE_WINDOW_SCALE DISPLAY_DEFAULT_SCALE
#define IFACE_WINDOW_SCALE 1.0f

#define IFACE_WINDOW_WIDTH VIDEO_DISPLAY_WIDTH
/** @brief Základní výška okna s celým obrazem; výšku pro zobrazený výřez řádků dává iface_window_base_height(). */
#define IFACE_WINDOW_HEIGHT (VIDEO_DISPLAY_HEIGHT * 2)
#define IFACE_SCREEN_ASPECT_RATIO ((float)IFACE_WINDOW_WIDTH / IFACE_WINDOW_HEIGHT)

/* Poměr stran předávaný okennímu systému při zamčeném poměru (SDL_SetWindowAspectRatio()).
 * Není to přímo IFACE_SCREEN_ASPECT_RATIO: SDL z něj pod X11 pošle zkrácený zlomek (MZ-800 29/18,
 * MZ-700 a MZ-1500 44/29) a Mutter (GNOME 50, scale_size_hints()) při měřítku monitoru 200 % oba členy
 * vydělí a zaokrouhlí, z 29/18 je 15/9 a okno má poměr 1,667 místo 1,611. Zlomky níže pošle SDL beze
 * změny a po vydělení 2, 3 i 4 se od poměru okna liší nejvýš o 0,05 % (pod 1 px na 1400 px). Násobky
 * základní velikosti okna SDL_SetWindowSize() s nimi nemění. Výběr: emu-experiments,
 * window-resize/work/aspect_fraction.c. */
#if MZARCH == 800 /* okno 928 x 576 */
#define IFACE_ASPECT_LOCK_NUM 1487
#define IFACE_ASPECT_LOCK_DEN 923
#else /* MZ-700, MZ-1500: okno 704 x 464 */
#define IFACE_ASPECT_LOCK_NUM 1091
#define IFACE_ASPECT_LOCK_DEN 719
#endif
#define IFACE_ASPECT_LOCK_RATIO ((float)IFACE_ASPECT_LOCK_NUM / IFACE_ASPECT_LOCK_DEN)
#define IFACE_ASPECT_LOCK_DIFF (IFACE_WINDOW_WIDTH * IFACE_ASPECT_LOCK_DEN - IFACE_WINDOW_HEIGHT * IFACE_ASPECT_LOCK_NUM)
static_assert(((IFACE_ASPECT_LOCK_DIFF < 0) ? -IFACE_ASPECT_LOCK_DIFF : IFACE_ASPECT_LOCK_DIFF) * 10000 < IFACE_WINDOW_HEIGHT * IFACE_ASPECT_LOCK_NUM,
              "IFACE_ASPECT_LOCK_NUM / IFACE_ASPECT_LOCK_DEN neodpovídá poměru stran okna (tolerance 0,01 %)");

/**
 * @brief Základní výška hlavního okna (měřítko 1) pro právě zobrazený výřez řádků obrazu.
 *
 * Dva body okna na jeden zobrazený řádek framebufferu (display_get_visible_rows()):
 * IFACE_WINDOW_HEIGHT, u stroje s neúplnými řádky obrazu a vypnuté volbě
 * partial_border_rows o čtyři body méně.
 *
 * @return Výška v bodech, kladná.
 * @par Vlákna Čte nastavení displeje bez zámku; volá UI vlákno.
 */
static int iface_window_base_height(void)
{
    int row_count = VIDEO_DISPLAY_HEIGHT;
    display_get_visible_rows(NULL, &row_count, NULL);
    return row_count * 2;
}

/**
 * @brief Poměr stran obrazu v hlavním okně (šířka / výška) pro právě zobrazený výřez řádků.
 * @return IFACE_WINDOW_WIDTH / iface_window_base_height().
 */
static float iface_screen_aspect_ratio(void)
{
    return (float)IFACE_WINDOW_WIDTH / (float)iface_window_base_height();
}

/**
 * @brief Poměr stran předávaný okennímu systému při zamčeném poměru.
 *
 * Pro celý obraz IFACE_ASPECT_LOCK_RATIO (zlomek vybraný kvůli Mutteru, viz
 * výše). Pro obraz bez neúplných řádků (MZ-800, okno 928 x 572) přesný poměr
 * 232/143: zlomek, který by vydržel dělení měřítkem a neměnil násobky základní
 * velikosti okna, pro tento rozměr není (emu-experiments,
 * border-edge-rows/README.md). Pod X11 s Mutterem při měřítku monitoru 200 %
 * a víc se tak poměr zamčeného okna může lišit až o 1,1 % [neověřeno na Linuxu].
 *
 * @return Poměr stran pro SDL_SetWindowAspectRatio().
 */
static float iface_aspect_lock_ratio(void)
{
    if (iface_window_base_height() == IFACE_WINDOW_HEIGHT)
        return IFACE_ASPECT_LOCK_RATIO;
    return iface_screen_aspect_ratio();
}

typedef struct SdlappMyImGuiVideo_t
{
    SDL_Surface *surface;
    guint update_title_timer; /**< sdlapp timer id periodické aktualizace titulku okna (0 = neběží, headless) */
    Uint64 lastPictureTime;
    int TARGET_FPS;
    int FRAME_TIME;
    int raise_pending_frames; /* počet framů do pokusu o raise okna */
} SdlappMyImGuiVideo_t;

SdlappMyImGuiVideo_t *g_sdlapp_myimgui_video = NULL;

MyImGui *g_gui = NULL;

static inline void sdlapp_myimgui_video_reset_fps_timer(void)
{
    g_sdlapp_myimgui_video->lastPictureTime = SDL_GetTicks();
    g_sdlapp_myimgui_video->TARGET_FPS = (g_display.custom_fps) ? g_display.custom_fps : 100;
    g_sdlapp_myimgui_video->FRAME_TIME = 1000 / g_sdlapp_myimgui_video->TARGET_FPS;
}

#ifdef WINDOWS
/**
 * Vynutí foreground focus pro SDL okno na Windows.
 * Používá AttachThreadInput trik k obejití Windows omezení na SetForegroundWindow.
 */
static void sdlapp_win32_force_foreground(SDL_Window *sdl_window)
{
    HWND hwnd = (HWND)SDL_GetPointerProperty(
        SDL_GetWindowProperties(sdl_window),
        SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    if (!hwnd)
        return;
    DWORD foreground_tid = GetWindowThreadProcessId(GetForegroundWindow(), NULL);
    DWORD our_tid = GetCurrentThreadId();
    if (foreground_tid != our_tid)
    {
        AttachThreadInput(foreground_tid, our_tid, TRUE);
        BringWindowToTop(hwnd);
        SetForegroundWindow(hwnd);
        AttachThreadInput(foreground_tid, our_tid, FALSE);
    }
    else
    {
        BringWindowToTop(hwnd);
        SetForegroundWindow(hwnd);
    }
}
#endif

#if VIDEO_DISPLAY_PARTIAL_EDGE_ROWS
static void sdlapp_imgui_video_visible_rows_changed_cb(SdlAppWindow *win, SDL_Event *event);

/**
 * @brief Přepíše v textuře obrazu neúplný první a poslední řádek kopií sousedního řádku.
 *
 * Hlavní okno bez neúplných řádků kreslí výřez textury od řádku 1 do řádku
 * VIDEO_DISPLAY_HEIGHT - 2 (display_get_visible_rows()). Textura se zvětšuje
 * s GL_LINEAR, takže krajní body výřezu by se mísily s řádky za jeho hranou;
 * ty proto dostanou obsah krajního zobrazeného řádku (stejný účinek jako
 * GL_CLAMP_TO_EDGE na hraně textury). Mění jen texturu: surface, framebuffer
 * emulátoru, snímky obrazovky ani nahrávání videa se nemění.
 *
 * @param texture Textura obrazu z SDL_SurfaceToTexture() (RGBA, rozměr surface); 0 = nic.
 * @param surface Surface obrazu INDEX8 s paletou, VIDEO_DISPLAY_WIDTH x VIDEO_DISPLAY_HEIGHT.
 * @pre Vlákno UI, aktivní OpenGL kontext hlavního okna.
 * @post Řádek 0 textury je kopie řádku 1, řádek VIDEO_DISPLAY_HEIGHT - 1 kopie
 *       řádku VIDEO_DISPLAY_HEIGHT - 2; vázaná textura GL_TEXTURE_2D je 0.
 *       Bez palety nebo při jiném rozměru surface nedělá nic.
 */
static void video_sdlapp_imgui_pad_cropped_rows(GLuint texture, SDL_Surface *surface)
{
    if ((!texture) || (!surface) || (surface->w != VIDEO_DISPLAY_WIDTH) || (surface->h != VIDEO_DISPLAY_HEIGHT))
        return;
    SDL_Palette *palette = SDL_GetSurfacePalette(surface);
    if (!palette)
        return;

    static Uint8 row[VIDEO_DISPLAY_WIDTH * 4];
    /* dvojice: řádek surface, který se kopíruje, a řádek textury, který se přepíše */
    const int rows[2][2] = {{1, 0}, {VIDEO_DISPLAY_HEIGHT - 2, VIDEO_DISPLAY_HEIGHT - 1}};

    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    for (int i = 0; i < 2; i++)
    {
        const Uint8 *src = (const Uint8 *)surface->pixels + (size_t)rows[i][0] * surface->pitch;
        for (int x = 0; x < VIDEO_DISPLAY_WIDTH; x++)
        {
            SDL_Color c = {0, 0, 0, 255};
            if (src[x] < palette->ncolors)
                c = palette->colors[src[x]];
            row[x * 4 + 0] = c.r;
            row[x * 4 + 1] = c.g;
            row[x * 4 + 2] = c.b;
            row[x * 4 + 3] = 255;
        };
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, rows[i][1], VIDEO_DISPLAY_WIDTH, 1, GL_RGBA, GL_UNSIGNED_BYTE, row);
    };
    glBindTexture(GL_TEXTURE_2D, 0);
}
#endif

/**
 * @brief Obsah snímku ImGui hlavního okna: odložené zvednutí okna po startu, textura obrazu, UI, Custom FPS.
 *
 * Textura obrazu se vyrábí znovu při novém snímku emulátoru, při vynuceném
 * překreslování a po změně volby neúplných řádků (DISPLAY_TEST_PARTIAL_BORDER_ROWS);
 * je-li volba vypnutá, první a poslední řádek textury dostane obsah sousedního
 * (video_sdlapp_imgui_pad_cropped_rows()). Změna volby za běhu navíc pošle oknu
 * žádost o úpravu výšky a zámku poměru stran
 * (sdlapp_imgui_video_visible_rows_changed_cb()).
 *
 * Třetí snímek po vytvoření okna (raise_pending_frames) okno systému zvedne
 * a zapíše žádost o fokus hlavního okna (main_window_focus_request()), kterou
 * imgui_main_window() vyřídí v témže snímku před Begin hlavního okna.
 *
 * @param win Hlavní okno sdlapp. @param user_data Nepoužité.
 * @pre Vlákno UI, uvnitř snímku ImGui (volá myimgui_render_cb() mezi NewFrame() a Render()).
 */
static void video_sdlapp_imgui_render_cb(SdlAppWindow *win, gpointer user_data)
{
    (void)user_data;

    // SDL_Window *window = win->sdl_window;
    // SDL_Renderer *renderer = win->sdl_renderer;
    SDL_Surface *surface = g_sdlapp_myimgui_video->surface;

    /* Odložený raise okna po startu hlavní smyčky; fokus ImGui přesune hlavní
     * okno v tomto snímku před svým Begin (main_window_focus_request_apply()) */
    if (g_sdlapp_myimgui_video->raise_pending_frames > 0)
    {
        g_sdlapp_myimgui_video->raise_pending_frames--;
        if (g_sdlapp_myimgui_video->raise_pending_frames == 0)
        {
            SDL_RaiseWindow(win->sdl_window);
#ifdef WINDOWS
            sdlapp_win32_force_foreground(win->sdl_window);
#endif
            main_window_focus_request();
        }
    }

    gboolean have_new_screen = video_sdl3_update_surface_from_framebuffer(surface);

#if 0 // SDL_RENDERER_SDL
    video_sdl3_render_surface_as_background(surface, renderer, IFACE_SCREEN_ASPECT_RATIO, have_new_screen);
#endif

    static GLuint imageTexture = 0;
    /* stav volby neúplných řádků, se kterým vznikla současná textura (-1 = žádná textura) */
    static int texture_partial_rows = -1;
    const int partial_rows = DISPLAY_TEST_PARTIAL_BORDER_ROWS ? 1 : 0;
    if ((have_new_screen) || (DISPLAY_TEST_FORCED_FULL_SCREEN_REDRAWING) || (partial_rows != texture_partial_rows))
    {
        // g_print("Redrawing screen fb: %u, ren_id: %u\n", g_iface_video->fbsnapshot_screen_id, g_iface_video->renderer_screen_id);
        if (imageTexture)
            glDeleteTextures(1, &imageTexture);
        imageTexture = SDL_SurfaceToTexture(surface);
#if VIDEO_DISPLAY_PARTIAL_EDGE_ROWS
        if (!partial_rows)
            video_sdlapp_imgui_pad_cropped_rows(imageTexture, surface);
        /* volba se změnila za běhu: okno dostane výšku a poměr stran nového výřezu (mimo snímek ImGui) */
        if ((texture_partial_rows >= 0) && (partial_rows != texture_partial_rows))
        {
            const int old_base_h = (VIDEO_DISPLAY_HEIGHT - (texture_partial_rows ? 0 : 2)) * 2;
            sdlapp_send_message_for_SDL_windowID(SDL_GetWindowID(win->sdl_window), SDLAPP_WINDOW_EVENT_WINDOW_CALLBACK_REQUEST, 1, (gpointer)sdlapp_imgui_video_visible_rows_changed_cb, GINT_TO_POINTER(old_base_h));
        };
#endif
        texture_partial_rows = partial_rows;
    };

    imgui_main_window(imageTexture);

    // TODO: chtelo by to merit presneji a az po vyrenderovani obrazu
    // Pokud je nastaveno Custom FPS, tak pockame pozadovanou dobu
    if (DISPLAY_TEST_FRAMERATE_MODE_CUSTOM)
    {
        Uint64 currentTime = SDL_GetTicks();
        int deltaTime = currentTime - g_sdlapp_myimgui_video->lastPictureTime;

        if (deltaTime < g_sdlapp_myimgui_video->FRAME_TIME)
        {
            SDL_Delay(g_sdlapp_myimgui_video->FRAME_TIME - deltaTime);
        };

        sdlapp_myimgui_video_reset_fps_timer();
    };
}

static void sdlapp_myimgui_video_set_colormap(uint32_t *colormap)
{
    video_sdl3_set_surface_colormap(colormap, g_sdlapp_myimgui_video->surface);
}

static SDL_Window *getSDL_Window_by_name(const char *name);

/**
 * @brief Timer callback (hlavní vlákno) - aktualizuje titulek hlavního okna.
 *
 * Registrován přes @ref sdlapp_add_timer, takže běží v hlavním vlákně -
 * SDL timer vlákno jen pushne event do fronty hlavní smyčky.
 * @c SDL_SetWindowTitle se smí volat pouze z hlavního vlákna; na macOS
 * (Cocoa) volání z timer vlákna končí pádem na neošetřené
 * NSInternalInconsistencyException (GitHub issue #2).
 *
 * Vedlejší efekt: @ref iface_video_create_window_title_text uvnitř
 * aktualizuje měření GDG (@c emulator_measuring_gdg_event) - i tato
 * mutace tedy probíhá v hlavním vlákně.
 *
 * @param timer_id Identifikátor sdlapp timeru (nepoužito).
 * @param user_data Nepoužito - okno se resolvuje podle jména, aby callback
 *                  nedržel potenciálně dangling ukazatel.
 * @return TRUE - timer pokračuje.
 */
static gboolean sdlapp_mygui_video_update_status_line(guint timer_id, gpointer user_data)
{
    (void)timer_id;
    (void)user_data;
    SDL_Window *window = getSDL_Window_by_name("main_window");
    if (!window)
        return TRUE;
    char *title_text = iface_video_create_window_title_text();
    SDL_SetWindowTitle(window, title_text);
    g_free(title_text);
    return TRUE;
}

/**
 * @brief Callback close_requested hlavního okna: neuložená páska a neuložené obrazy disket nejdřív.
 *
 * Pořadí (rc-save E2c):
 * 1. Běží-li už ukončení (příprava médií nebo dialog "Disk images not
 *    saved", imgui_media_exit_active()), zavření jen pokračuje v témže
 *    požadavku.
 * 2. Při nahrávání na kazetu nebo u pásky Modified ukončení odloží a otevře
 *    dialog Virtual CMT (imgui_cmt_quit_requested()); po Save / Discard
 *    pokračuje imgui_media_exit_quit(), Cancel ukončení zruší.
 * 3. Neuložené obrazy FDD a Quick Disku (imgui_media_exit_quit_requested()):
 *    emu vlákno je zkusí uložit, při chybě dialog; aplikace skončí přes
 *    sdlapp_quit(). Bez nich se okno zavře hned jako dřív.
 *
 * @param win Okno (nepoužito). @param user_data Nepoužito.
 * @return TRUE = okno zavřít (a ukončit), FALSE = zavření odložit nebo zrušit.
 * @pre UI vlákno (zpracování SDL eventů v sdlapp).
 */
static gboolean sdlapp_myimgui_video_close_requested_cb(SdlAppWindow *win, gpointer user_data)
{
    (void)win;
    (void)user_data;
    if (imgui_media_exit_active())
        return FALSE;
    if (!imgui_cmt_quit_requested())
        return FALSE;
    return imgui_media_exit_quit_requested() ? TRUE : FALSE;
}

#ifdef __APPLE__
/**
 * @brief Callback události konce na macOS (Cmd+Q, Quit z nabídky aplikace nebo z Docku).
 *
 * Ptá se stejně jako zavření hlavního okna. Když se konec odloží, okno se
 * obnoví a zvedne: minimalizované nebo skryté okno by dotaz neukázalo.
 * SDL posílá stejnou událost i při SIGINT a SIGTERM, na macOS se proto ptá
 * i po nich (jen v GUI; bez neuložených dat končí hned).
 *
 * @param user_data Hlavní okno (SdlAppWindow).
 * @return TRUE = ukončit, FALSE = konec odložit nebo zrušit.
 * @pre UI vlákno (zpracování SDL eventů v sdlapp).
 */
static gboolean sdlapp_myimgui_video_quit_event_cb(gpointer user_data)
{
    SdlAppWindow *win = (SdlAppWindow *)user_data;
    if (sdlapp_myimgui_video_close_requested_cb(win, NULL))
        return TRUE;
    SDL_Window *window = sdlapp_window_get_sdl_window(win);
    if (window)
    {
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)
            SDL_RestoreWindow(window);
        SDL_RaiseWindow(window);
    }
    return FALSE;
}
#endif

static gboolean sdlapp_myimgui_video_init(void)
{
    /* Persistence viditelnosti okna dálkového ovládání nahrávání - registrace
     * i v headless režimu, aby uložení INI sekci [VIDEOREC_UI] nepřepsalo
     * (cfgmain už proběhl; do g_gui se hodnota aplikuje až níže v GUI větvi). */
    imgui_videorec_remote_cfg_init();
    /* Totéž pro okno Replay Control ([REPLAY_UI]). */
    imgui_replay_window_cfg_init();
    /* Totéž pro okna Screenshot Control ([SCREENSHOT_UI]) a Audio Capture
     * Control ([AUDIOCAP_UI]). */
    imgui_screenshot_window_cfg_init();
    imgui_audio_capture_window_cfg_init();
    /* Rozvržení a velikosti nového okna Virtual CMT ([VIRTUAL_CMT_UI]). */
    imgui_cmt_window_cfg_init();
    /* Zoom a Show carriage okna plotteru MZ-1P16 ([PLOTTER_UI]); v sestavě
     * bez plotteru (MZ-700) funkce nic nedělá. */
    imgui_plotter_window_cfg_init();
    /* Tempo MIDI exportu a rozsah piano rollu okna PSG Audio Scope
     * ([PSG_SCOPE_UI]); v sestavě bez PSG (MZ-700) funkce nic nedělá. */
    imgui_psg_audio_scope_window_cfg_init();
    /* Volby okna PCG Editor ([PCG_EDITOR_UI]); mimo MZ-1500 funkce nic nedělá. */
    imgui_pcg_window_cfg_init();
    /* Volby okna Character Generator ([CG_EDITOR_UI]); bez debuggeru funkce nic nedělá. */
    imgui_cg_window_cfg_init();
    /* Volby okna VRAM Viewer ([VRAM_VIEWER_UI]); mimo MZ-800 funkce nic nedělá. */
    imgui_vram_viewer_window_cfg_init();
    /* Ruční měřítko UI ([UI] ui_scale_percent); do ImGui se přenese při
     * inicializaci UI, případně na začátku nejbližšího snímku. */
    ui_scale_cfg_register(g_cfgmain);
#if MZARCH == 700
    /* Persistence okna druhého monitoru karty K&P 80 ([KP80_UI]); položku
     * menu a okno registruje mz700_devices_ui_register() (myimgui_init_cb). */
    kp80_ui_init();
#endif

    /* Headless režim: žádné SDL okno se nevytváří, žádný ImGui kontext.
     * Alokujeme:
     *  - SdlappMyImGuiVideo_t + SDL surface (= cíl @c set_colors callbacku
     *    z display.c, který běží v emu vlákně a očekává existující surface).
     *  - Stub @c MyImGui struct (g_gui) zaplněný nulami. Důvod: 400+ míst
     *    v kódu emulátoru i UI cest čte @c g_gui->showXxxWindow flagy
     *    (i v emu vlákně). NULL deref by emu vlákno spadl. Stub všech polí
     *    na nulu = všechny @c show* flagy false = UI cesty no-op.
     *
     * SDL surface lze vytvořit i bez SDL_INIT_VIDEO (SDL_CreateSurface
     * alokuje jen paměťový buffer), ale @ref sdl3_backend_video_init
     * stejně potřebujeme pro hlavní smyčku @ref sdlapp_run
     * (SDL_PollEvent vyžaduje SDL_INIT_VIDEO + SDL_INIT_EVENTS). */
    if (sdlapp_option_present("--headless"))
    {
        g_print("Headless mode: skipping main window + ImGui creation (no-op)\n");

        sdl3_backend_video_init();

        SdlappMyImGuiVideo_t *video = g_new0(SdlappMyImGuiVideo_t, 1);
        if (!video)
        {
            SDLAPP_ERROR("Failed to allocate memory for SdlappMyImGuiVideo_t (headless)");
            return false;
        };

        SDL_Surface *surface = video_sdl3_create_surface();
        if (!surface)
        {
            SDLAPP_ERROR("Could not create surface (headless)! SDL_Error: %s\n", SDL_GetError());
            g_free(video);
            return false;
        };

        video->surface = surface;
        video->raise_pending_frames = 0;
        video->update_title_timer = 0;
        g_sdlapp_myimgui_video = video;

        /* Stub g_gui - all-zero MyImGui pro NULL-safety v emu init pipeline.
         * Žádné ImGui context, žádné okno, žádné callbacks. Emu kód, který
         * jen čte show* flagy nebo MainWindowHasFocus, dostane 0 = false. */
        g_gui = g_new0(MyImGui, 1);
        if (!g_gui)
        {
            SDLAPP_ERROR("Failed to allocate stub MyImGui (headless)");
            SDL_DestroySurface(surface);
            g_free(video);
            g_sdlapp_myimgui_video = NULL;
            return false;
        };

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
        /* Konfigurace oken debuggeru (vlastník UI): i bez okna, aby uložení
         * INI jejich sekce a klíče nepřepsalo výchozími hodnotami. Hodnoty
         * viditelnosti oken zůstanou ve stub g_gui a uloží se zpět. */
        ui_debugger_cfg_init();
#endif

        sdlapp_myimgui_video_set_colormap(g_display_predef_colors);

        /* @ref sdlapp_myimgui_video_reset_fps_timer čte @c g_display.custom_fps,
         * což je bezpečné - cfgmain už proběhl. FRAME_TIME se v headless
         * nepoužije (žádný render callback). */
        sdlapp_myimgui_video_reset_fps_timer();

        return true;
    };

    // sdl3_backend_video_init();
    sdl3_backend_video_opengl_init();

    SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE;
#ifdef __APPLE__
    /* Bez příznaku systém okno na displeji Retina zvětší a obraz je rozmazaný. Okna viewportů ImGui si ho berou
     * z hlavního okna. Jinde se nenastavuje: ve Windows nemá účinek a pod Waylandem by změnil jednotky okna. */
    flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
#endif
    // SdlAppRendererType renderer = SDLAPP_RENDERER_SDL;
    SdlAppRendererType renderer = SDLAPP_RENDERER_OPENGL;

    SdlAppWindow *win = sdlapp_window_create(g_sdlapp->manager, "main_window", "Main window", IFACE_WINDOW_WIDTH, IFACE_WINDOW_HEIGHT, flags, renderer, myimgui_init_cb, NULL);
    if (!win)
    {
        SDLAPP_ERROR("Failed to create window: %s", SDL_GetError());
        return false;
    };


    MyImGui *gui = (MyImGui *)sdlapp_window_get_gui_data(win);
    if (!gui)
    {
        SDLAPP_ERROR("Failed to get GUI data for window: %s", win->name);
        sdlapp_window_destroy(win->manager, win);
        return false;
    };
    g_gui = gui;

    /* Zavření hlavního okna u neuložené pásky (nebo při nahrávání) se
     * nejdřív zeptá. SDL jinak posílá SDL_EVENT_QUIT už při požadavku na
     * zavření posledního okna (SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, výchozí
     * "1") a sdlapp by skončil bez ohledu na callback; s "0" konec řídí
     * callback a sdlapp (quit_on_last_window_close po zničení okna). Jiné
     * zdroje SDL_EVENT_QUIT (např. SIGINT) končí dál bez dotazu (cmt_exit()
     * jen zapíše varování). Na macOS tak přichází i Cmd+Q, proto se tam
     * událost konce ptá také. */
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    sdlapp_window_set_close_requested_cb(win, sdlapp_myimgui_video_close_requested_cb, NULL);
#ifdef __APPLE__
    sdlapp_set_quit_event_callback(g_sdlapp, sdlapp_myimgui_video_quit_event_cb, win);
#endif

    myimgui_set_event_cb(gui, iface_sdl3_events_cb);
    myimgui_set_render_cb(gui, video_sdlapp_imgui_render_cb);

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    /* Konfigurace oken debuggeru (vlastník UI): registrace, čtení INI
     * a přenos do stavu oken na hlavním vlákně, před startem vlákna
     * emulátoru (dřív v debugger_init() na vlákně emulátoru). Potřebuje
     * existující g_gui. */
    ui_debugger_cfg_init();
    /* Viditelnost oken Events a CPU Profiler z načtených hodnot uplatní
     * první kreslení těchto oken (event_viewer_window_render(),
     * profiler_window_render(); jednorázově, po debugger_is_initialized()). */
    /* V0-leftovers F4: propagate CLI flag --memory-browser do
     * g_gui->showMemoryBrowserWindow (po vytvoření g_gui). */
    membrowser_window_apply_persisted();
#endif
    /* Viditelnost okna dálkového ovládání nahrávání ([VIDEOREC_UI]). */
    imgui_videorec_remote_apply_persisted();
    /* Viditelnost okna Replay Control ([REPLAY_UI]). */
    imgui_replay_window_apply_persisted();
    /* Viditelnost oken Screenshot Control a Audio Capture Control. */
    imgui_screenshot_window_apply_persisted();
    imgui_audio_capture_window_apply_persisted();

    /* CLI --cmt vkládá pásku do virtuálního CMT (cmt_cli.c) - otevřít
     * okno Virtual CMT, aby uživatel viděl stav pásky. */
    if (sdlapp_option_present("--cmt"))
        gui->showVirtualCmtWindow = true;

#if 0 // SDL_RENDERER_SDL
    myimgui_set_bg_clean(gui, false);
#endif

    SdlappMyImGuiVideo_t *video = g_new0(SdlappMyImGuiVideo_t, 1);
    if (!video)
    {
        SDLAPP_ERROR("Failed to allocate memory for SdlappMyImGuiVideo_t");
        sdlapp_window_destroy(win->manager, win);
        return false;
    };

    // Vytvoření surface
    SDL_Surface *surface = video_sdl3_create_surface();
    if (!surface)
    {
        SDLAPP_ERROR("Could not create surface! SDL_Error: %s\n", SDL_GetError());
        sdlapp_window_destroy(win->manager, win);
        g_free(video);
        return false;
    };

    video->surface = surface;
    video->raise_pending_frames = 3;
    g_sdlapp_myimgui_video = video;
    sdlapp_myimgui_video_set_colormap(g_display_predef_colors);
    // Odložíme raise okna - provedeme po vykreslení prvních framů
    // (SDL_RaiseWindow volaný před startem hlavní smyčky na Windows nefunguje,
    // protože SetForegroundWindow selže když foreground drží konzole)

    /* Periodická aktualizace titulku okna. sdlapp timer doručí callback
     * do hlavního vlákna (viz sdlapp_mygui_video_update_status_line). */
    g_sdlapp_myimgui_video->update_title_timer = sdlapp_add_timer(g_sdlapp, IFACE_VIDEO_UPDATE_WINDOW_TITLE_INTERVAL_MS, sdlapp_mygui_video_update_status_line, NULL);

    sdlapp_myimgui_video_reset_fps_timer();

    return imgui_images_load_all();
}

/**
 * @brief Úklid videa a UI ImGui při ukončení aplikace.
 *
 * Nejdřív opustí dialog analýzy okna Virtual CMT
 * (cmt_analyze_dialog_shutdown(): na běžící pracovní vlákno analýzy čeká
 * nejvýš 2 s a připojí ho, jinak ho odpojí - doběhne nad vlastní kopií
 * pulzů a uvolní ji, na UI nesahá), pak uvolní timer titulku, surface,
 * g_gui a obrázky ImGui.
 *
 * g_gui uvolní, je-li to headless stub, nebo MyImGui už zničeného hlavního
 * okna (odpojená, g_gui->win == NULL, viz myimgui_destroy_cb()); MyImGui
 * hlavního okna, které ještě existuje, nechá na myimgui_destroy_cb() při
 * sdlapp_destroy(). V obou případech je po návratu g_gui == NULL.
 *
 * @pre Hlavní vlákno; vlákno emulátoru už skončilo (iface_exit() v main()
 *      po g_thread_join()), takže g_gui už nikdo jiný nepoužívá.
 * @post g_gui == NULL, g_sdlapp_myimgui_video == NULL.
 */
static void sdlapp_myimgui_video_exit(void)
{
    /* dialog analýzy záznamu: pracovní vlákno nejvýš 2 s, pak odpojit */
    cmt_analyze_dialog_shutdown();
    /* Headless režim: nealokovali jsme ImGui obrázky ani timer titulku,
     * proto cleanup omezujeme jen na surface + stub g_gui. Vyhneme se
     * @c imgui_images_destroy_all (= hlásilo by "Images not loaded"). */
    gboolean headless = sdlapp_option_present("--headless");

    if (g_sdlapp_myimgui_video)
    {
        if (g_sdlapp_myimgui_video->update_title_timer)
        {
            sdlapp_remove_timer(g_sdlapp, g_sdlapp_myimgui_video->update_title_timer);
        };

        if (g_sdlapp_myimgui_video->surface)
        {
            SDL_DestroySurface(g_sdlapp_myimgui_video->surface);
        };

        g_free(g_sdlapp_myimgui_video);
        g_sdlapp_myimgui_video = NULL;
    };
    if (g_gui && (headless || g_gui->win == NULL))
    {
        /* Headless: stub g_gui z init headless větve - free, ne destroy
         * (žádný ImGui kontext k destroynutí). GUI s už zničeným hlavním
         * oknem: myimgui_destroy_cb() MyImGui jen odpojila (win == NULL),
         * protože ji vlákno emulátoru mohlo ještě používat; to už skončilo
         * (iface_exit() běží po g_thread_join()). Hlavní okno, které ještě
         * existuje (ukončení jinak než zavřením okna), zničí až
         * sdlapp_destroy(): g_gui je pak NULL a MyImGui uvolní
         * myimgui_destroy_cb(). */
        g_free(g_gui);
    };
    g_gui = NULL;
    sdl3_backend_video_quit();
    if (!headless)
    {
        imgui_images_destroy_all();
    };
}

static SDL_Window *getSDL_Window_by_name(const char *name)
{
    SdlAppWindowManager *wm = sdlapp_get_winmanager(g_sdlapp);
    if (!wm)
    {
        SDLAPP_ERROR("Failed to get window manager");
        return NULL;
    };
    SdlAppWindow *win = sdlapp_winmanager_get_window_by_name(wm, name);
    if (!win)
    {
        SDLAPP_ERROR("Failed to get window: %s", name);
        return NULL;
    };
    if (!win->sdl_window)
    {
        SDLAPP_ERROR("Failed to get SDL window: %s", name);
        return NULL;
    };
    return win->sdl_window;
}

extern "C" SDL_Surface *iface_sdl3_video_get_screen_surface(void)
{
    return g_sdlapp_myimgui_video ? g_sdlapp_myimgui_video->surface : NULL;
}

/*******************************************************************************
 *
 *
 *                  Callbacks for main window focus
 *                  ===============================
 *
 *
 *******************************************************************************/

/**
 * @brief Zvedne hlavní okno systému a zapíše žádost o fokus ImGui hlavního okna emulátoru.
 *
 * Fokus ImGui (okno ##MainEmulatorWindow) nepřesouvá hned: volá se z obsluhy
 * zprávy SDL mimo snímek ImGui a ImGui::SetWindowFocus() tady by hlavnímu
 * oknu nechalo výchozí prvek navigace okna nástroje, které se v minulém
 * snímku otevřelo s fokusem (S41, S46). Žádost (main_window_focus_request())
 * vyřídí hlavní okno v nejbližším snímku před svým Begin
 * (main_window_focus_request_apply()).
 *
 * @param win Hlavní okno sdlapp.
 * @pre Vlákno UI.
 * @post Okno systému zvednuté (SDL_RaiseWindow()) a žádost o fokus čeká;
 *       při chybě SDL_RaiseWindow() chybu vypíše a fokus ImGui nežádá (jako
 *       dřív). Bez okna SDL nedělá nic.
 */
static void sdlapp_set_main_window_focus(SdlAppWindow *win)
{
    SDL_Window *sdl_window = win->sdl_window;
    if (!sdl_window)
        return;
    if (!SDL_RaiseWindow(sdl_window))
    {
        SDLAPP_ERROR("Could not raise window: %s", SDL_GetError());
        return;
    };
    main_window_focus_request();
}

/**
 * @brief Obsluha zprávy SDLAPP_WINDOW_EVENT_WINDOW_CALLBACK_REQUEST se žádostí o fokus hlavního okna.
 * @param win Hlavní okno sdlapp. @param event Událost (nepoužitá).
 * @pre Vlákno UI (hlavní smyčka sdlapp), mimo snímek ImGui.
 */
static void sdlapp_imgui_video_set_main_window_focus_cb(SdlAppWindow *win, SDL_Event *event)
{
    (void)event;
    sdlapp_set_main_window_focus(win);
}

/**
 * @brief Žádost jádra o fokus hlavního okna (callback set_window_focus, iface_video.h).
 *
 * Volá ji vlákno emulátoru po startu a po rozběhnutí z debuggeru; jen pošle
 * zprávu hlavnímu oknu, vyřídí ji vlákno UI
 * (sdlapp_imgui_video_set_main_window_focus_cb()). Bez hlavního okna nedělá
 * nic.
 *
 * @pre Volá ji vlákno emulátoru (emulator.c).
 */
static void sdlapp_imgui_video_set_main_window_focus_request(void)
{
    SDL_Window *sdl_window = getSDL_Window_by_name("main_window");
    if (!sdl_window)
        return;
    sdlapp_send_message_for_SDL_windowID(SDL_GetWindowID(sdl_window), SDLAPP_WINDOW_EVENT_WINDOW_CALLBACK_REQUEST, 1, (gpointer)sdlapp_imgui_video_set_main_window_focus_cb, NULL);
}

/*******************************************************************************
 *
 *
 *                  Callbacks for locked window aspect ratio
 *                  ========================================
 *
 *
 *******************************************************************************/

/**
 * @brief Předá zámek poměru stran hlavního okna okennímu systému (nebo ho zruší).
 *
 * Poměr stran při tahu za hranu okna drží správce oken (SDL_SetWindowAspectRatio():
 * X11 WM_NORMAL_HINTS, Windows WM_SIZING, Wayland a macOS obdobně). Dřív ho
 * emulátor opravoval sám voláním SDL_SetWindowSize() v obsluze
 * SDL_EVENT_WINDOW_RESIZED; v Linuxu se tím během tahu přetahoval se správcem
 * oken o velikost, okno skákalo a samo se zvětšovalo. Z obsluhy
 * SDL_EVENT_WINDOW_RESIZED se proto velikost okna měnit nesmí.
 *
 * SDL_SetWindowAspectRatio() sama volá SDL_SetWindowSize() s poslední
 * potvrzenou velikostí: okno s jiným poměrem stran tím při zapnutí zámku hned
 * srovná, ale nevyřízenou změnu velikosti by přepsala. Proto se na ni napřed
 * počká (SDL_SyncWindow()) a beze změny zámku se nevolá vůbec.
 *
 * @param win Hlavní okno sdlapp.
 * @param event Událost; user.data2 nenulové = zamknout, 0 = odemknout.
 * @pre Vlákno UI (hlavní smyčka sdlapp), mimo snímek ImGui.
 */
static void sdlapp_imgui_video_lock_window_aspect_ratio_cb(SdlAppWindow *win, SDL_Event *event)
{
    SDL_Window *sdl_window = win->sdl_window;
    const float aspect = (GPOINTER_TO_INT(event->user.data2)) ? iface_aspect_lock_ratio() : 0.0f;

    float min_aspect = 0.0f, max_aspect = 0.0f;
    if (SDL_GetWindowAspectRatio(sdl_window, &min_aspect, &max_aspect) && (min_aspect == aspect) && (max_aspect == aspect))
        return;

    SDL_SyncWindow(sdl_window);
    if (!SDL_SetWindowAspectRatio(sdl_window, aspect, aspect))
    {
        SDLAPP_ERROR("Could not set window aspect ratio: %s", SDL_GetError());
        return;
    };

    iface_video_create_redraw_full_screen_request();
}

/**
 * @brief Žádost o zámek poměru stran hlavního okna (callback lock_window_aspect_ratio, iface_video.h).
 *
 * Jen pošle zprávu hlavnímu oknu, vyřídí ji vlákno UI. Fronta zachová pořadí,
 * takže zámek z display_init() platí dřív, než se nastaví startovní velikost
 * okna. Bez hlavního okna (headless) nedělá nic.
 *
 * @param locked true = zamknout poměr stran, false = odemknout.
 * @pre Libovolné vlákno.
 */
static void sdlapp_imgui_video_lock_window_aspect_ratio_request(bool locked)
{
    if (sdlapp_option_present("--headless"))
        return;

    SDL_Window *sdl_window = getSDL_Window_by_name("main_window");
    if (!sdl_window)
        return;
    sdlapp_send_message_for_SDL_windowID(SDL_GetWindowID(sdl_window), SDLAPP_WINDOW_EVENT_WINDOW_CALLBACK_REQUEST, 1, (gpointer)sdlapp_imgui_video_lock_window_aspect_ratio_cb, GINT_TO_POINTER(locked ? 1 : 0));
}

#if VIDEO_DISPLAY_PARTIAL_EDGE_ROWS
/**
 * @brief Přizpůsobí hlavní okno změněnému výřezu řádků obrazu (volba partial_border_rows).
 *
 * Okno v běžném stavu dostane při stejné šířce výšku přepočtenou poměrem
 * nové a staré základní výšky, takže měřítko obrazu zůstane. Zamčený poměr
 * stran se před změnou velikosti uvolní a po ní nastaví na poměr nového
 * výřezu (iface_aspect_lock_ratio()); SDL_SetWindowAspectRatio() by jinak
 * sama upravila šířku. Maximalizované okno a fullscreen velikost nemění,
 * jen zámek poměru stran.
 *
 * @param win Hlavní okno sdlapp.
 * @param event Událost; user.data2 = základní výška okna před změnou (iface_window_base_height()).
 * @pre Vlákno UI (hlavní smyčka sdlapp), mimo snímek ImGui; g_display.partial_border_rows už má novou hodnotu.
 * @post Vyžádáno překreslení celého obrazu.
 */
static void sdlapp_imgui_video_visible_rows_changed_cb(SdlAppWindow *win, SDL_Event *event)
{
    SDL_Window *sdl_window = win->sdl_window;
    const int old_base_h = GPOINTER_TO_INT(event->user.data2);
    const int new_base_h = iface_window_base_height();
    const bool locked = DISPLAY_TEST_LOCKED_ASPECT_RATIO != 0;
    const bool resizable = !(SDL_GetWindowFlags(sdl_window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED));

    SDL_SyncWindow(sdl_window);
    if (locked && !SDL_SetWindowAspectRatio(sdl_window, 0.0f, 0.0f))
        SDLAPP_ERROR("Could not reset window aspect ratio: %s", SDL_GetError());

    int32_t w = 0, h = 0;
    if (resizable && (old_base_h > 0) && SDL_GetWindowSize(sdl_window, &w, &h))
    {
        const int32_t new_h = (int32_t)(((int64_t)h * new_base_h + old_base_h / 2) / old_base_h);
        if ((new_h > 0) && (new_h != h))
        {
            if (!SDL_SetWindowSize(sdl_window, w, new_h))
                SDLAPP_ERROR("Could not set window size: %s", SDL_GetError());
            SDL_SyncWindow(sdl_window);
        };
    };

    if (locked)
    {
        const float aspect = iface_aspect_lock_ratio();
        if (!SDL_SetWindowAspectRatio(sdl_window, aspect, aspect))
            SDLAPP_ERROR("Could not set window aspect ratio: %s", SDL_GetError());
    };

    iface_video_create_redraw_full_screen_request();
}
#endif

/*******************************************************************************
 *
 *
 *                  Callbacks for fix window aspect ratio
 *                  =====================================
 *
 *
 *******************************************************************************/

static void sdlapp_fix_window_aspect_ratio(SDL_Window *sdl_window, char correction_by)
{
    if (correction_by != 'W' && correction_by != 'H')
    {
        SDLAPP_ERROR("Invalid correction_by value: %c", correction_by);
        return;
    };

    int32_t wsizeX, wsizeY;
    if (!SDL_GetWindowSize(sdl_window, &wsizeX, &wsizeY))
    {
        SDLAPP_ERROR("Could not get window size: %s", SDL_GetError());
        return;
    };

    if (correction_by == 'W')
    {
        wsizeY = (1.f / iface_screen_aspect_ratio()) * wsizeX;
    }
    else
    {
        wsizeX = iface_screen_aspect_ratio() * wsizeY;
    };


    if (!SDL_SetWindowSize(sdl_window, wsizeX, wsizeY))
    {
        SDLAPP_ERROR("Could not set window size: %s", SDL_GetError());
        return;
    };

    iface_video_create_redraw_full_screen_request();
}

static void sdlapp_imgui_video_fix_window_aspect_ratio_cb(SdlAppWindow *win, SDL_Event *event)
{
    SDL_Window *sdl_window = win->sdl_window;
    char correction_by = (GPOINTER_TO_INT(event->user.data2)) & 0xFF;
    sdlapp_fix_window_aspect_ratio(sdl_window, correction_by);
}

static void sdlapp_imgui_video_fix_window_aspect_ratio_request(char correction_by)
{
    SDL_Window *sdl_window = getSDL_Window_by_name("main_window");
    if (!sdl_window)
        return;
    sdlapp_send_message_for_SDL_windowID(SDL_GetWindowID(sdl_window), SDLAPP_WINDOW_EVENT_WINDOW_CALLBACK_REQUEST, 1, (gpointer)sdlapp_imgui_video_fix_window_aspect_ratio_cb, GUINT_TO_POINTER(correction_by));
}
/*******************************************************************************
 *
 *
 *                  Callbacks for Fullscreen mode
 *                  =============================
 *
 *
 *******************************************************************************/

#ifdef WINDOWS

#if 0
// vyzaduje LDFLAGS += -ldxgi -ldxguid
#include <dxgi1_6.h>
#include <wrl/client.h> // Pro Microsoft::WRL::ComPtr
using Microsoft::WRL::ComPtr;
 
static void sdlapp_imgui_video_DisableHDR()
{
     ComPtr<IDXGIFactory6> pFactory;
     if (FAILED(CreateDXGIFactory1(IID_IDXGIFactory6, (void **)&pFactory)))
     {
         return;
     }
 
     ComPtr<IDXGIAdapter1> pAdapter;
     if (FAILED(pFactory->EnumAdapters1(0, &pAdapter)))
     {
         return;
     }
 
     ComPtr<IDXGIOutput> pOutput;
     if (FAILED(pAdapter->EnumOutputs(0, &pOutput)))
     {
         return;
     }
 
     DXGI_OUTPUT_DESC outputDesc;
     if (FAILED(pOutput->GetDesc(&outputDesc)))
     {
         return;
     }
 
     DEVMODEW devMode = {};
     devMode.dmSize = sizeof(DEVMODEW);
 
     if (EnumDisplaySettingsW(outputDesc.DeviceName, ENUM_CURRENT_SETTINGS, &devMode))
     {
         // Simulujeme změnu na jinou obnovovací frekvenci a pak ji vrátíme zpět
         devMode.dmDisplayFrequency = (devMode.dmDisplayFrequency == 60) ? 59 : 60;
         ChangeDisplaySettingsW(&devMode, CDS_FULLSCREEN);
 
         // Vrátíme zpět původní obnovovací frekvenci
         devMode.dmDisplayFrequency = (devMode.dmDisplayFrequency == 59) ? 60 : 59;
         ChangeDisplaySettingsW(&devMode, CDS_FULLSCREEN);
     }
 }
#endif

#if 1
static void sdlapp_imgui_video_DisableHDR()
{
    // Simulace změny rozlišení (hard reset)
    DEVMODE dm;
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettings(NULL, ENUM_CURRENT_SETTINGS, &dm))
    {
        ChangeDisplaySettings(&dm, CDS_RESET);
    };
}
#endif

#else // WINDOWS
static void sdlapp_imgui_video_DisableHDR()
{
    // V Linuxu to neni potreba
}
#endif

static void sdlapp_imgui_video_set_fullscreen_cb(SdlAppWindow *win, SDL_Event *event)
{
    int value = GPOINTER_TO_INT(event->user.data2);
    SDL_Window *sdl_window = win->sdl_window;
    SDL_SetWindowFullscreen(sdl_window, (value) ? true : false);
    if (!value)
    {
        SDL_RestoreWindow(sdl_window);
#ifdef WINDOWS
        if (g_display.windows_forced_reset_hdr_on_return_from_fullscreen)
            sdlapp_imgui_video_DisableHDR();
#endif
    };
    SDL_RaiseWindow(sdl_window);
}

static void sdlapp_imgui_video_switch_fullscreen_cb(SdlAppWindow *win, SDL_Event *event)
{
    (void)event;
    SDL_Window *sdl_window = win->sdl_window;
    Uint32 flags = SDL_GetWindowFlags(sdl_window);
    if (flags & SDL_WINDOW_FULLSCREEN)
    {
        SDL_SetWindowFullscreen(sdl_window, false);
        SDL_RestoreWindow(sdl_window);
        SDL_RaiseWindow(sdl_window);

#ifdef WINDOWS
        if (g_display.windows_forced_reset_hdr_on_return_from_fullscreen)
            sdlapp_imgui_video_DisableHDR();
#endif
    }
    else
    {
        SDL_SetWindowFullscreen(sdl_window, true);
    };
}

static void sdlapp_imgui_video_set_fullscreen(bool enabled)
{
    SDL_Window *sdl_window = getSDL_Window_by_name("main_window");
    if (!sdl_window)
        return;
    int value = (enabled) ? 1 : 0;
    sdlapp_send_message_for_SDL_windowID(SDL_GetWindowID(sdl_window), SDLAPP_WINDOW_EVENT_WINDOW_CALLBACK_REQUEST, 1, (gpointer)sdlapp_imgui_video_set_fullscreen_cb, GINT_TO_POINTER(value));
}

/**
 * @brief Je hlavní okno právě ve fullscreenu?
 *
 * Čte příznaky okna SDL (SDL_WINDOW_FULLSCREEN), stejné, podle kterých
 * přepíná sdlapp_imgui_video_switch_fullscreen_cb(). Přepnutí fullscreenu
 * je požadavek vyřízený ve smyčce událostí, stav se tedy mění až po něm.
 *
 * @return true = okno je ve fullscreenu; false = v okně, nebo hlavní okno není.
 * @pre UI vlákno (vlákno smyčky událostí SDL).
 */
static bool sdlapp_imgui_video_is_fullscreen(void)
{
    SDL_Window *sdl_window = getSDL_Window_by_name("main_window");
    if (!sdl_window)
        return false;
    return (SDL_GetWindowFlags(sdl_window) & SDL_WINDOW_FULLSCREEN) != 0;
}

static void sdlapp_imgui_video_switch_fullscreen(void)
{
    SDL_Window *sdl_window = getSDL_Window_by_name("main_window");
    if (!sdl_window)
        return;
    sdlapp_send_message_for_SDL_windowID(SDL_GetWindowID(sdl_window), SDLAPP_WINDOW_EVENT_WINDOW_CALLBACK_REQUEST, 1, (gpointer)sdlapp_imgui_video_switch_fullscreen_cb, NULL);
}

/*******************************************************************************
 *
 *
 *                  Callbacks for setting window size by scale
 *                  ==========================================
 *
 *
 *******************************************************************************/

// Nastavení velikosti okna podle zadaného měřítka
static void sdlapp_set_window_size_by_scale(SDL_Window *sdl_window, float scale)
{
    Uint32 flags = SDL_GetWindowFlags(sdl_window);
    if (flags & SDL_WINDOW_FULLSCREEN)
    {
        SDL_SetWindowFullscreen(sdl_window, 0);
#ifdef WINDOWS
        if (g_display.windows_forced_reset_hdr_on_return_from_fullscreen)
            sdlapp_imgui_video_DisableHDR();
#endif
    };

    int32_t w = IFACE_WINDOW_WIDTH * scale;
    int32_t h = iface_window_base_height() * scale;

    g_print("Setting window size to %d x %d, by scale: %f\n", w, h, scale);

    if (!SDL_SetWindowSize(sdl_window, w, h))
    {
        SDLAPP_ERROR("Could not set window size: %s", SDL_GetError());
        return;
    };

    iface_video_create_redraw_full_screen_request();
}

static void sdlapp_imgui_video_set_window_size_by_scale_cb(SdlAppWindow *win, SDL_Event *event)
{
    float *scale = (float *)event->user.data2;
    if (!scale)
    {
        SDLAPP_ERROR("Invalid scale value");
        return;
    };
    SDL_Window *sdl_window = win->sdl_window;
    sdlapp_set_window_size_by_scale(sdl_window, *scale);
    g_free(scale);
}

static void sdlapp_imgui_video_set_window_size_by_scale_request(float scale)
{
    SDL_Window *sdl_window = getSDL_Window_by_name("main_window");
    if (!sdl_window)
        return;
    float *scale_ptr = g_new0(float, 1);
    *scale_ptr = scale;
    if (!scale_ptr)
    {
        SDLAPP_ERROR("Failed to allocate memory for scale");
        return;
    };
    sdlapp_send_message_for_SDL_windowID(SDL_GetWindowID(sdl_window), SDLAPP_WINDOW_EVENT_WINDOW_CALLBACK_REQUEST, 1, (gpointer)sdlapp_imgui_video_set_window_size_by_scale_cb, scale_ptr);
}

/*******************************************************************************
 *
 *
 *                  Callback pro vycentrování hlavního okna
 *                  =======================================
 *
 *
 *******************************************************************************/

/**
 * @brief Callback (hlavní vlákno) - vycentruje hlavní okno na aktuálním displeji.
 *
 * Vznik okna proběhne v base velikosti (= scale Native) a okno se vycentruje
 * podle ní; startup velikost (Normal/Bigger/...) se aplikuje až později přes
 * @c set_window_size_by_scale, který mění jen velikost, ne pozici. Bez tohoto
 * re-centrování by okno pro scale != Native skončilo mimo střed. Pozici počítá
 * @c sdlapp_winmanager_good_place_for (jediné okno -> střed).
 *
 * @param win Hlavní okno.
 * @param event Nepoužito.
 */
static void sdlapp_imgui_video_center_main_window_cb(SdlAppWindow *win, SDL_Event *event)
{
    (void)event;
    if (!win || !win->sdl_window)
        return;
    int x = 0, y = 0;
    sdlapp_winmanager_good_place_for(sdlapp_window_get_manager(win), win, &x, &y);
    SDL_SetWindowPosition(win->sdl_window, x, y);
}

/**
 * @brief Požadavek (libovolné vlákno) na vycentrování hlavního okna.
 *
 * Zařadí @c sdlapp_imgui_video_center_main_window_cb do fronty zpráv okna.
 * Díky FIFO pořadí fronty se centrování provede až po případné předchozí
 * změně velikosti (resize), takže okno skončí vycentrované ve finální velikosti.
 */
static void sdlapp_imgui_video_center_main_window_request(void)
{
    SDL_Window *sdl_window = getSDL_Window_by_name("main_window");
    if (!sdl_window)
        return;
    sdlapp_send_message_for_SDL_windowID(SDL_GetWindowID(sdl_window), SDLAPP_WINDOW_EVENT_WINDOW_CALLBACK_REQUEST, 1, (gpointer)sdlapp_imgui_video_center_main_window_cb, NULL);
}

/*******************************************************************************
 *
 *
 *                  Callbacks for setting framerate mode
 *                  ====================================
 *
 *
 *******************************************************************************/

static void sdlapp_imgui_video_send_gl_swapinterval_cb(SdlAppWindow *win, SDL_Event *event)
{
    (void)win;
    int value = GPOINTER_TO_INT(event->user.data2);
    video_sdl3_set_GL_swap_interval(value);
}

static void sdlapp_imgui_video_send_gl_swapinterval_request(int value)
{
    if (!(value >= -1 && value <= 1))
    {
        SDLAPP_ERROR("Invalid value for GL swap interval: %d", value);
        return;
    };

    SDL_Window *sdl_window = getSDL_Window_by_name("main_window");
    if (!sdl_window)
        return;

    sdlapp_send_message_for_SDL_windowID(SDL_GetWindowID(sdl_window), SDLAPP_WINDOW_EVENT_WINDOW_CALLBACK_REQUEST, 1, (gpointer)sdlapp_imgui_video_send_gl_swapinterval_cb, GINT_TO_POINTER(value));
}

static void sdlapp_imgui_video_set_framerate_mode(en_DISPLAY_FRAMERATE_MODE mode, int custom_fps)
{
    if (mode > (DISPLAY_FRAMERATE_MODE_COUNT - 1))
    {
        mode = DISPLAY_DEFAULT_FRAMERATE_MODE;
    };
    g_display.framerate_mode = mode;

    if ((custom_fps < DISPLAY_CUSTOM_FPS_MIN) || (custom_fps > DISPLAY_CUSTOM_FPS_MAX))
    {
        if (g_display.framerate_mode != DISPLAY_FRAMERATE_MODE_CUSTOM)
        {
            WARN("Custom FPS out of range (%d - %d), setting to default value\n", DISPLAY_CUSTOM_FPS_MIN, DISPLAY_CUSTOM_FPS_MAX);
        };
        custom_fps = DISPLAY_CUSTOM_FPS_DEFAULT;
    };

    switch (mode)
    {
    case DISPLAY_FRAMERATE_MODE_IMMEDIATE:
        sdlapp_imgui_video_send_gl_swapinterval_request(0);
        break;
    case DISPLAY_FRAMERATE_MODE_VSYNC:
        sdlapp_imgui_video_send_gl_swapinterval_request(1);
        break;
    case DISPLAY_FRAMERATE_MODE_ADAPTIVE:
        sdlapp_imgui_video_send_gl_swapinterval_request(-1);
        break;
    case DISPLAY_FRAMERATE_MODE_CUSTOM:
        sdlapp_imgui_video_send_gl_swapinterval_request(0);
        break;
    case DISPLAY_FRAMERATE_MODE_SLAVE:
        sdlapp_imgui_video_send_gl_swapinterval_request(0);
        sdlapp_myimgui_video_reset_fps_timer();
        break;
    default:
        SDLAPP_ERROR("Unsupported framerate mode: %d", mode);
        break;
    };
}

/*******************************************************************************
 *
 *
 *                  Settings for Video Interface Callbacks
 *                  ======================================
 *
 *
 *******************************************************************************/

static iface_video_callbacks_t sdl3_iface_video_callbacks = {
    .init = sdlapp_myimgui_video_init,
    .exit = sdlapp_myimgui_video_exit,
    .set_colors = sdlapp_myimgui_video_set_colormap,
    .set_window_focus = sdlapp_imgui_video_set_main_window_focus_request,
    .fix_window_aspect_ratio = sdlapp_imgui_video_fix_window_aspect_ratio_request,
    .lock_window_aspect_ratio = sdlapp_imgui_video_lock_window_aspect_ratio_request,
    .set_window_size_by_scale = sdlapp_imgui_video_set_window_size_by_scale_request,
    .set_window_centered = sdlapp_imgui_video_center_main_window_request,
    .set_framerate_mode = sdlapp_imgui_video_set_framerate_mode,
    .set_fullscreen = sdlapp_imgui_video_set_fullscreen,
    .switch_fullscreen = sdlapp_imgui_video_switch_fullscreen,
    .is_fullscreen = sdlapp_imgui_video_is_fullscreen,
    .reset_hdr = sdlapp_imgui_video_DisableHDR,
};

iface_video_callbacks_t *g_iface_video_callbacks = &sdl3_iface_video_callbacks;
