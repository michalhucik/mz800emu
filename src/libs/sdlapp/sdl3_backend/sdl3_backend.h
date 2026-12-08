/**
 * @file   sdl3_backend.h
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 2.0.0
 * @brief  SDL3 backend — inicializace a ukončení video, audio, joystick a OpenGL subsystémů.
 *
 * Deklaruje funkce pro inicializaci a ukončení jednotlivých SDL3 subsystémů
 * (video, audio, joystick, OpenGL) a pomocnou funkci pro převod SDL událostí
 * na textové názvy.
 *
 * @par Changelog:
 * - 2026-03-14: Proběhla kompletní revize a refaktorizace. Vytvořeny unit testy.
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#ifndef SDL3_BACKEND_H
#define SDL3_BACKEND_H

#include <glib.h>
#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C"
{
#endif
    /**
     * @brief Rozhodnutí, jaký ovladač videa si u SDL vyžádat.
     *
     * Viz sdl3_backend_video_driver_choose().
     */
    typedef struct
    {
        const char *hint;  /**< hodnota pro SDL_HINT_VIDEO_DRIVER; NULL = nic nenastavovat, rozhodne SDL */
        gboolean override; /**< TRUE = nastavit s prioritou SDL_HINT_OVERRIDE (přebije proměnnou prostředí) */
    } st_SDL3_BACKEND_VIDEO_DRIVER_CHOICE;

    /**
     * @brief Rozhodne, o jaký ovladač videa SDL požádat (čistá funkce, bez SDL a bez prostředí).
     *
     * Důvod: backend ImGui pro SDL3 (imgui_impl_sdl3.cpp) zapíná okna nástrojů jako samostatná okna
     * systému (viewporty) jen u ovladačů windows, cocoa a x11. Pod Waylandem by zůstala uvězněná
     * v hlavním okně. SDL3 přitom na novějších kompozitorech (s protokolem wp_fifo_manager_v1, např.
     * GNOME 50) volí Wayland, proto si v Linuxu a BSD řekneme o X11 (XWayland).
     *
     * Pravidla v tomto pořadí:
     *  1. @p requested zadané a jiné než "auto": vrátí ho s override = TRUE (výslovná volba vyhrává
     *     i nad proměnnou prostředí a platí i v běhu bez okna),
     *  2. běh bez okna (@p headless): nic,
     *  3. jiná platforma než Linux / BSD (@p unix_desktop = FALSE): nic,
     *  4. ovladač už zvolený jinak (proměnná prostředí SDL_VIDEO_DRIVER / SDL_VIDEODRIVER nebo
     *     SDL_SetHint() aplikace či testu, např. "dummy"): nic,
     *  5. bez X serveru (proměnná DISPLAY nenastavená): nic, X11 by stejně nešlo,
     *  6. jinak "x11,wayland" (Wayland jako záloha, když XWayland nenastartuje).
     *
     * @param requested Hodnota volby --video-driver, NULL = nezadaná (jako "auto").
     * @param headless TRUE = běh bez okna (--headless, --mcp-pipe).
     * @param unix_desktop TRUE = Linux nebo BSD.
     * @param driver_already_set TRUE = ovladač už určuje proměnná prostředí nebo dříve nastavený hint.
     * @param x11_display_set TRUE = proměnná DISPLAY je neprázdná.
     * @return Rozhodnutí; řetězec hint je buď @p requested, nebo statická konstanta.
     */
    st_SDL3_BACKEND_VIDEO_DRIVER_CHOICE sdl3_backend_video_driver_choose(const char *requested, gboolean headless,
                                                                         gboolean unix_desktop, gboolean driver_already_set,
                                                                         gboolean x11_display_set);

    /**
     * @brief Náhradní ovladač videa pro běh bez okna, když inicializace videa selže (čistá funkce).
     *
     * Běh bez okna (--headless, --mcp-pipe) okno ani OpenGL nepotřebuje, ale hlavní smyčka čte události
     * SDL, a ty potřebují video subsystém. Na stroji bez zobrazovacího serveru (CI, server) SDL žádný
     * skutečný ovladač nenajde ("No available video device") a náhradní ovladač "dummy" samo nezkusí:
     * vezme ho jen tehdy, když je ovladač zadaný přesně jako "dummy".
     *
     * @param requested Hodnota volby --video-driver, NULL = nezadaná (jako "auto").
     * @param headless TRUE = běh bez okna.
     * @return "dummy" v běhu bez okna, když ovladač nebyl zadaný volbou --video-driver (výslovnou volbu
     *         nenahrazujeme, uživatel má vidět, že nefunguje); jinak NULL.
     */
    const char *sdl3_backend_video_driver_fallback(const char *requested, gboolean headless);

    /**
     * @brief Inicializuje SDL3 video subsystém (s událostmi).
     *
     * Každé volání přičte referenci (SDL_InitSubSystem() počítá reference), proto ke každému úspěšnému
     * volání patří jedno sdl3_backend_video_quit().
     */
    gboolean sdl3_backend_video_init(void);

    /** @brief Inicializuje SDL3 video subsystém s podporou OpenGL. */
    gboolean sdl3_backend_video_opengl_init(void);

    /** @brief Ubere jednu referenci video subsystému (pár k sdl3_backend_video_init()). */
    void sdl3_backend_video_quit(void);

    /**
     * @brief Inicializuje SDL3 joystick subsystém.
     *
     * Už inicializovaný subsystém nechá být (vrátí TRUE). Přičte referenci videa
     * (sdl3_backend_video_init()), kterou nic neubírá; uvolní ji až sdl3_backend_quit().
     *
     * @return TRUE = joystick subsystém běží.
     */
    gboolean sdl3_backend_joy_init(void);

    /** @brief Ukončí SDL3 joystick subsystém. */
    void sdl3_backend_joy_quit(void);

    /**
     * @brief Inicializuje SDL3 audio subsystém (v běhu bez okna nic).
     *
     * Jako u videa přičte každé volání referenci; pár je sdl3_backend_audio_quit().
     */
    gboolean sdl3_backend_audio_init(void);

    /** @brief Ukončí SDL3 audio subsystém. */
    void sdl3_backend_audio_quit(void);

    /** @brief Ukončí všechny SDL3 subsystémy. */
    void sdl3_backend_quit(void);

    /** @brief Vrátí textový název SDL události pro ladící účely. */
    const char *sdl3_backend_GetEventName(Uint32 event_type);
#ifdef __cplusplus
}
#endif

#endif /* SDL3_BACKEND_H */
