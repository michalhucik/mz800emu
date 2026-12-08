/**
 * @file   x11_mouse_fix.cpp
 * @brief  Oprava tahu oken ImGui pod X11 (viz x11_mouse_fix.h).
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include <string.h>
#include <SDL3/SDL.h>
#include <glib.h>

#include "imgui.h"
#include "imgui_impl_sdl3.h"

#include "x11_mouse_fix.h"

/** @brief Tlačítka SDL v pořadí indexů ImGui (jako imgui_impl_sdl3.cpp). */
static const Uint8 s_sdl_buttons[X11_MOUSE_FIX_BUTTONS] = {
    SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT, SDL_BUTTON_MIDDLE, SDL_BUTTON_X1, SDL_BUTTON_X2};

/** @brief Bit n = tlačítko ImGui n je podle událostí SDL stisknuté. */
static unsigned s_buttons_down = 0;

/** @brief -1 = ještě nerozhodnuto, 0 = oprava neplatí, 1 = oprava platí. */
static int s_active = -1;

int x11_mouse_fix_imgui_button(Uint8 sdl_button)
{
    for (int n = 0; n < X11_MOUSE_FIX_BUTTONS; n++)
    {
        if (s_sdl_buttons[n] == sdl_button)
        {
            return n;
        };
    };
    return -1;
}

unsigned x11_mouse_fix_released(unsigned tracked_mask, SDL_MouseButtonFlags global_state)
{
    unsigned released = 0;
    for (int n = 0; n < X11_MOUSE_FIX_BUTTONS; n++)
    {
        if ((tracked_mask & (1u << n)) && !(global_state & SDL_BUTTON_MASK(s_sdl_buttons[n])))
        {
            released |= (1u << n);
        };
    };
    return released;
}

/**
 * @brief Rozhodne jednou za běh, zda oprava platí: Linux nebo BSD, ovladač SDL x11, viewporty zapnuté
 *        a podporované backendem, oprava nevypnutá proměnnou MZ800EMU_X11_MOUSE_FIX=0 (jen vývojový build).
 */
static bool x11_mouse_fix_is_active(void)
{
    if (s_active < 0)
    {
        s_active = 0;
#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
        const char *driver = SDL_GetCurrentVideoDriver();
        bool disabled = false;
#ifdef MZ800EMU_TEST_HOOKS
        /* Vypínač pro srovnání při ladění; jen ve vývojovém buildu (volba MZ_TEST_HOOKS), distribuce ho nečte. */
        const char *env = g_getenv("MZ800EMU_X11_MOUSE_FIX");
        disabled = (env && strcmp(env, "0") == 0);
#endif
        const ImGuiIO &io = ImGui::GetIO();
        if (driver && strcmp(driver, "x11") == 0 && !disabled &&
            (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) &&
            (io.BackendFlags & ImGuiBackendFlags_PlatformHasViewports))
        {
            s_active = 1;
        };
#endif
    };
    return s_active == 1;
}

void x11_mouse_fix_event(const SDL_Event *event)
{
    if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN && event->type != SDL_EVENT_MOUSE_BUTTON_UP)
    {
        return;
    };
    int n = x11_mouse_fix_imgui_button(event->button.button);
    if (n < 0)
    {
        return;
    };
    if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN)
    {
        s_buttons_down |= (1u << n);
    }
    else
    {
        s_buttons_down &= ~(1u << n);
    };
}

void x11_mouse_fix_new_frame(SDL_Window *main_window)
{
    if (s_buttons_down == 0 || !main_window || !x11_mouse_fix_is_active())
    {
        return;
    };
    if (SDL_GetWindowRelativeMouseMode(main_window))
    {
        return;
    };

    float gx = 0.0f, gy = 0.0f;
    SDL_MouseButtonFlags global_state = SDL_GetGlobalMouseState(&gx, &gy);

    /* Umělé události jdou za hlavní okno: backend k poloze v okně přičte polohu okna
     * (SDL_GetWindowPosition), takže do ImGui dojde globální poloha. */
    int wx = 0, wy = 0;
    SDL_GetWindowPosition(main_window, &wx, &wy);
    const SDL_WindowID wid = SDL_GetWindowID(main_window);
    const Uint64 now = SDL_GetTicksNS();

    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.timestamp = now;
    ev.motion.windowID = wid;
    ev.motion.which = 0;
    ev.motion.state = global_state;
    ev.motion.x = gx - (float)wx;
    ev.motion.y = gy - (float)wy;
    ImGui_ImplSDL3_ProcessEvent(&ev);

    unsigned released = x11_mouse_fix_released(s_buttons_down, global_state);
    for (int n = 0; n < X11_MOUSE_FIX_BUTTONS; n++)
    {
        if (!(released & (1u << n)))
        {
            continue;
        };
        memset(&ev, 0, sizeof(ev));
        ev.type = SDL_EVENT_MOUSE_BUTTON_UP;
        ev.button.timestamp = now;
        ev.button.windowID = wid;
        ev.button.which = 0;
        ev.button.button = s_sdl_buttons[n];
        ev.button.down = false;
        ev.button.clicks = 1;
        ev.button.x = gx - (float)wx;
        ev.button.y = gy - (float)wy;
        ImGui_ImplSDL3_ProcessEvent(&ev);
        s_buttons_down &= ~(1u << n);
    };
}
