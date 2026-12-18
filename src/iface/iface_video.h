#ifndef IFACE_VIDEO_H
#define IFACE_VIDEO_H

#include "main.h"
#include <glib.h>
#include "app/app_thread.h"
#include "hw-generic/gdg/framebuffer.h"
#include "emulator.h"
#include "display.h"
#include "emulator/emulator_measuring.h"
#include "videorec/videorec.h"

typedef struct iface_video_callbacks_t
{
    gboolean (*init)(void);
    void (*exit)(void);
    void (*set_colors)(uint32_t *colormap);
    void (*set_window_focus)(void);
    void (*fix_window_aspect_ratio)(char correction_by);
    /* Zamkne / odemkne poměr stran hlavního okna (drží ho správce oken i během tahu za hranu). Libovolné vlákno. */
    void (*lock_window_aspect_ratio)(bool locked);
    void (*set_window_size_by_scale)(float scale);
    /* Vycentruje hlavní okno na aktuálním displeji (one-shot při startu). */
    void (*set_window_centered)(void);
    void (*set_framerate_mode)(en_DISPLAY_FRAMERATE_MODE mode, int custom_fps);
    void (*set_fullscreen)(bool enabled);
    void (*switch_fullscreen)(void);
    /* Je hlavní okno právě ve fullscreenu? Volá se z UI vlákna (čte stav okna); NULL = rozhraní dotaz nemá. */
    bool (*is_fullscreen)(void);
    void (*reset_hdr)(void);
} iface_video_callbacks_t;

extern iface_video_callbacks_t *g_iface_video_callbacks;

#define IFACE_VIDEO_UPDATE_WINDOW_TITLE_INTERVAL_MS 1000

typedef struct iface_video_t
{
    /* Rozběh hlavní smyčky: emulator_thread() při startu čeká, dokud
     * is_initialized není true (nastaví ho pod is_initialized_mutex
     * callback rozběhu sdlapp_run(), viz iface_video_init(), a signalizuje
     * is_initialized_cond), nebo dokud není vyžádáno ukončení. Testy ho
     * nastavují ve stubu init callbacku videa. */
    app_mutex_t *is_initialized_mutex; /**< chrání is_initialized */
    app_cond_t *is_initialized_cond;   /**< signál změny is_initialized */
    bool is_initialized;               /**< true = hlavní smyčka běží (sdlapp_run()) */

    app_rwlock_t *redraw_full_screen_request_rwlock;
    bool redraw_full_screen_request; // Priznak, ze je potreba prekreslit cely obrazek

    app_mutex_t *fbsnapshot_pixels_mutex;
    app_cond_t *fbsnapshot_pixels_cond;

    uint32_t fbsnapshot_screen_id;          // cislo snimku z framebufferu
    uint8_t *fbsnapshot_pixels;          // Pointer na framebuffer pripraveny k vykresleni
    bool fbsnapshot_force_redraw_request; // Priznak, ze je potreba prekreslit cely obrazek (snapnuty s konkretnim framebfferem)
    en_FBSTATE fbsnapshot_framebuffer_state;

    uint32_t renderer_screen_id;

    st_EMULATOR_MEASURING_GDG msgdg;
} iface_video_t;

extern iface_video_t *g_iface_video;

static inline void iface_video_set_redraw_full_screen_request(bool redraw_flag)
{
    APP_RWLOCK_WRLOCK(g_iface_video->redraw_full_screen_request_rwlock);
    g_iface_video->redraw_full_screen_request = redraw_flag;
    APP_RWLOCK_WRUNLOCK(g_iface_video->redraw_full_screen_request_rwlock);
}

#define iface_video_create_redraw_full_screen_request() iface_video_set_redraw_full_screen_request(true)
#define iface_video_remove_redraw_full_screen_request() iface_video_set_redraw_full_screen_request(false)

static inline bool iface_video_get_redraw_full_screen_request(void)
{
    bool ret;
    APP_RWLOCK_RDLOCK(g_iface_video->redraw_full_screen_request_rwlock);
    ret = g_iface_video->redraw_full_screen_request;
    APP_RWLOCK_RDUNLOCK(g_iface_video->redraw_full_screen_request_rwlock);
    return ret;
}

static inline void iface_video_framebuffer_screen_done(uint8_t *pixels)
{
#if 0
    while (1)
    {
        APP_MUTEX_LOCK(g_iface_video->fbsnapshot_pixels_mutex);
        while ((g_iface_video->fbsnapshot_pixels != NULL) && APP_COND_WAIT_TIMEOUT_MS(g_iface_video->fbsnapshot_pixels_cond, g_iface_video->fbsnapshot_pixels_mutex, 20) == 0)
            continue;
        if (g_iface_video->fbsnapshot_pixels == NULL)
        {
            g_iface_video->fbsnapshot_pixels = pixels;
            g_iface_video->fbsnapshot_full_screen_request = iface_video_get_redraw_full_screen_request();
            g_iface_video->fbsnapshot_framebuffer_state = g_framebuffer.framebuffer_state;
            iface_video_remove_redraw_full_screen_request();
            APP_COND_SIGNAL(g_iface_video->fbsnapshot_pixels_cond);
            APP_MUTEX_UNLOCK(g_iface_video->fbsnapshot_pixels_mutex);
            break;
        }
        else
        {
            APP_MUTEX_UNLOCK(g_iface_video->fbsnapshot_pixels_mutex);
            if (main_app_get_exit_request(g_main_app))
                emulator_quit(EXIT_SUCCESS);
            // fprintf(stderr, "%s():%d - framebuffer screen done, but previous framebuffer screen not processed yet\n", __FUNCTION__, __LINE__);
        };
    };
#else
    /* Video záznam podle reality: poslední zobrazený snímek (bez nahrávání 1 atomické čtení). */
    videorec_on_displayed_frame(pixels);
    APP_MUTEX_LOCK(g_iface_video->fbsnapshot_pixels_mutex);
    g_iface_video->fbsnapshot_screen_id++;
    g_iface_video->fbsnapshot_pixels = pixels;
    g_iface_video->fbsnapshot_force_redraw_request = iface_video_get_redraw_full_screen_request();
    g_iface_video->fbsnapshot_framebuffer_state = g_framebuffer.framebuffer_state;
    iface_video_remove_redraw_full_screen_request();
    APP_COND_SIGNAL(g_iface_video->fbsnapshot_pixels_cond);
    APP_MUTEX_UNLOCK(g_iface_video->fbsnapshot_pixels_mutex);
#endif
}

#ifdef __cplusplus
extern "C"
{
#endif
    /***************************************************
     *
     * Verejne funkce obsazene v iface_video.c
     *
     */

    /**
     * @brief Vytvoří g_iface_video (zámky, podmínky) a zavolá init callback videa.
     *
     * Navíc zaregistruje u g_sdlapp callback rozběhu hlavní smyčky
     * (sdlapp_set_run_started_callback()): sdlapp_run() pak nastaví
     * is_initialized a probudí emulátorové vlákno, které na rozběh čeká
     * v emulator_thread().
     *
     * @return true = OK; false = chyba alokace, zámku nebo podmínky, chybí
     *         callbacky, nebo selhal init callback videa.
     * @pre Hlavní vlákno, před spuštěním emulátorového vlákna a před sdlapp_run();
     *      g_sdlapp existuje (NULL = callback se nezaregistruje).
     */
    extern bool iface_video_init(void);
    extern void iface_video_exit(void);

    /**
     * @brief Sestaví text titulku hlavního okna.
     *
     * Tvar: "<stroj> - <stav rychlosti>[: <procenta> %, FB-FPS: <snímky>][, MUTED][ [trace: ...]][ [MCP:port, N clients]]".
     * Stav rychlosti je text emulator_get_speed_status_as_text() (při pauze
     * "PAUSED", pak bez procent a FB-FPS); značka "MUTED"
     * (emulator_get_mute_status_as_text()) se přidá při ztlumeném poslechu, za
     * běhu i při pauze. Značky trasování a MCP jen v buildu, který je má, a
     * jen když jsou aktivní.
     *
     * Vedlejší efekt: aktualizuje měření GDG (emulator_measuring_gdg_event()).
     *
     * @return Nově alokovaný text (UTF-8); volající ho uvolní přes g_free().
     * @pre Hlavní vlákno (periodický časovač titulku); iface_video_init() proběhl.
     */
    extern char *iface_video_create_window_title_text(void);

#ifdef __cplusplus
}
#endif

#endif // IFACE_VIDEO_H
