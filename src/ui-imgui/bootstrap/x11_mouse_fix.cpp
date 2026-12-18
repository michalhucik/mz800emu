/**
 * @file   x11_mouse_fix.cpp
 * @brief  Opravy oken ImGui pod X11: tah, klávesy a poloha (viz x11_mouse_fix.h).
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
#include "imgui_internal.h"
#include "imgui_impl_sdl3.h"

#include "x11_mouse_fix.h"

/** @brief Tlačítka SDL v pořadí indexů ImGui (jako imgui_impl_sdl3.cpp). */
static const Uint8 s_sdl_buttons[X11_MOUSE_FIX_BUTTONS] = {
    SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT, SDL_BUTTON_MIDDLE, SDL_BUTTON_X1, SDL_BUTTON_X2};

/** @brief Bit n = tlačítko ImGui n je podle událostí SDL stisknuté. */
static unsigned s_buttons_down = 0;

/** @brief -1 = ještě nerozhodnuto, 0 = oprava neplatí, 1 = oprava platí. */
static int s_active = -1;

/** @brief Strany modifikátorů držené podle událostí kláves (x11_key_mods_fix()). */
static SDL_Keymod s_mods_held = SDL_KMOD_NONE;

/** @brief Hlídání polohy jednoho okna viewportu. */
struct st_X11_POS_ENTRY
{
    ImGuiID id;             /**< ID viewportu */
    st_X11_POS_WATCH watch; /**< stav hlídání */
};

/** @brief Hlídaná okna viewportů mimo hlavní; zaniklé viewporty se odeberou každý snímek. */
static ImVector<st_X11_POS_ENTRY> s_pos_watch;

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
 * @brief Rozhodne jednou za běh, zda opravy pro X11 platí: Linux nebo BSD, ovladač SDL x11, viewporty zapnuté
 *        a podporované backendem, opravy nevypnuté proměnnou MZ800EMU_X11_MOUSE_FIX=0 (jen vývojový build).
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

/**
 * @brief Doplní do ImGui modifikátory, které SDL hlásí jako držené. Žádný neruší.
 *
 * Rušit podle SDL_GetModState() se nesmí: po změně okna pod myší může být chvíli nulový,
 * i když je klávesa držená. Puštění přijde událostí.
 */
static void x11_mouse_fix_add_held_modifiers(void)
{
    const SDL_Keymod mods = SDL_GetModState();
    ImGuiIO &io = ImGui::GetIO();
    if (mods & SDL_KMOD_CTRL) io.AddKeyEvent(ImGuiMod_Ctrl, true);
    if (mods & SDL_KMOD_SHIFT) io.AddKeyEvent(ImGuiMod_Shift, true);
    if (mods & SDL_KMOD_ALT) io.AddKeyEvent(ImGuiMod_Alt, true);
    if (mods & SDL_KMOD_GUI) io.AddKeyEvent(ImGuiMod_Super, true);
}

void x11_mouse_fix_new_frame(SDL_Window *main_window)
{
    if (s_buttons_down == 0 || !main_window || !x11_mouse_fix_is_active())
    {
        return;
    };
    x11_mouse_fix_add_held_modifiers();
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

SDL_WindowID x11_key_up_window(SDL_WindowID event_window, bool window_known, SDL_WindowID main_window)
{
    return window_known ? event_window : main_window;
}

SDL_Keymod x11_key_mods_fix(SDL_Keymod *held, SDL_Scancode scancode, bool down, SDL_Keymod mod)
{
    SDL_Keymod side, pair;
    switch (scancode)
    {
        case SDL_SCANCODE_LCTRL: side = SDL_KMOD_LCTRL; pair = SDL_KMOD_CTRL; break;
        case SDL_SCANCODE_RCTRL: side = SDL_KMOD_RCTRL; pair = SDL_KMOD_CTRL; break;
        case SDL_SCANCODE_LSHIFT: side = SDL_KMOD_LSHIFT; pair = SDL_KMOD_SHIFT; break;
        case SDL_SCANCODE_RSHIFT: side = SDL_KMOD_RSHIFT; pair = SDL_KMOD_SHIFT; break;
        case SDL_SCANCODE_LALT: side = SDL_KMOD_LALT; pair = SDL_KMOD_ALT; break;
        case SDL_SCANCODE_RALT: side = SDL_KMOD_RALT; pair = SDL_KMOD_ALT; break;
        case SDL_SCANCODE_LGUI: side = SDL_KMOD_LGUI; pair = SDL_KMOD_GUI; break;
        case SDL_SCANCODE_RGUI: side = SDL_KMOD_RGUI; pair = SDL_KMOD_GUI; break;
        default: return mod;
    };
    if (down)
    {
        *held = (SDL_Keymod)(*held | side);
        return mod;
    };
    *held = (SDL_Keymod)(*held & ~side);
    return (SDL_Keymod)(mod & ~(pair & ~*held));
}

void x11_key_fix_event(SDL_Event *event, SDL_Window *main_window)
{
    if (event->type != SDL_EVENT_KEY_DOWN && event->type != SDL_EVENT_KEY_UP)
    {
        return;
    };
    if (event->type == SDL_EVENT_KEY_UP && main_window)
    {
        const bool known = ImGui::FindViewportByPlatformHandle((void *)(intptr_t)event->key.windowID) != NULL;
        event->key.windowID = x11_key_up_window(event->key.windowID, known, SDL_GetWindowID(main_window));
    };
    if (x11_mouse_fix_is_active())
    {
        event->key.mod = x11_key_mods_fix(&s_mods_held, event->key.scancode, event->key.down, event->key.mod);
    };
}

bool x11_pos_watch(st_X11_POS_WATCH *w, int want_x, int want_y, int os_x, int os_y)
{
    if (want_x == os_x && want_y == os_y)
    {
        w->frames = 0;
    }
    else if (w->frames > 0 && want_x == w->want_x && want_y == w->want_y && os_x == w->os_x && os_y == w->os_y)
    {
        w->frames++;
    }
    else
    {
        w->frames = 1;
    };
    w->want_x = want_x;
    w->want_y = want_y;
    w->os_x = os_x;
    w->os_y = os_y;
    if (w->frames < X11_POS_STABLE_FRAMES)
    {
        return false;
    };
    w->frames = 0;
    return true;
}

void x11_viewport_pos_fix_new_frame(void)
{
    if (!x11_mouse_fix_is_active())
    {
        return;
    };
    ImGuiContext &g = *GImGui;
    ImVector<st_X11_POS_ENTRY> next;
    for (int i = 1; i < g.Viewports.Size; i++)
    {
        ImGuiViewportP *vp = g.Viewports[i];
        if (!vp->PlatformWindowCreated || vp->LastPlatformPos.x == FLT_MAX)
        {
            continue;
        };
        st_X11_POS_ENTRY e;
        memset(&e, 0, sizeof(e));
        e.id = vp->ID;
        for (const st_X11_POS_ENTRY &old : s_pos_watch)
        {
            if (old.id == vp->ID) e.watch = old.watch;
        };

        SDL_Window *window = SDL_GetWindowFromID((SDL_WindowID)(intptr_t)vp->PlatformHandle);
        const bool skip = !window || vp->PlatformRequestMove || (vp->Flags & ImGuiViewportFlags_IsMinimized) ||
                          (SDL_GetWindowFlags(window) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED));
        int x = 0, y = 0;
        if (skip || !SDL_GetWindowPosition(window, &x, &y))
        {
            memset(&e.watch, 0, sizeof(e.watch));
        }
        else if (x11_pos_watch(&e.watch, (int)vp->LastPlatformPos.x, (int)vp->LastPlatformPos.y, x, y))
        {
            /* NewFrame() převezme polohu od systému, jako po SDL_EVENT_WINDOW_MOVED */
            vp->PlatformRequestMove = true;
        };
        next.push_back(e);
    };
    s_pos_watch.swap(next);
}
