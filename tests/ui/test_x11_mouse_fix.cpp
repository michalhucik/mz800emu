/*
 * test_x11_mouse_fix.cpp - testy rozhodnutí oprav oken ImGui pod X11
 *
 * Testuje: mapování tlačítek SDL na indexy ImGui (shodné s imgui_impl_sdl3.cpp)
 *          a výběr tlačítek, pro která je třeba poslat puštění podle globálního stavu myši,
 *          okno puštěné klávesy, modifikátory při puštění a hlídání polohy okna.
 *          Samotné opravy (umělé události do backendu, poloha okna) jde ověřit jen ručně v okně X11.
 *
 * Licence: GPLv3
 */

#include <SDL3/SDL.h>

#include "ui-imgui/bootstrap/x11_mouse_fix.h"

extern "C" {
#include "unity.h"
}

void setUp(void) {}
void tearDown(void) {}

/* Mapování tlačítek: levé 0, pravé 1, prostřední 2, X1 3, X2 4, jiné -1 (jako backend ImGui). */
static void test_button_mapping(void)
{
    TEST_ASSERT_EQUAL_INT(0, x11_mouse_fix_imgui_button(SDL_BUTTON_LEFT));
    TEST_ASSERT_EQUAL_INT(1, x11_mouse_fix_imgui_button(SDL_BUTTON_RIGHT));
    TEST_ASSERT_EQUAL_INT(2, x11_mouse_fix_imgui_button(SDL_BUTTON_MIDDLE));
    TEST_ASSERT_EQUAL_INT(3, x11_mouse_fix_imgui_button(SDL_BUTTON_X1));
    TEST_ASSERT_EQUAL_INT(4, x11_mouse_fix_imgui_button(SDL_BUTTON_X2));
    TEST_ASSERT_EQUAL_INT(-1, x11_mouse_fix_imgui_button(0));
    TEST_ASSERT_EQUAL_INT(-1, x11_mouse_fix_imgui_button(6));
}

/* Puštění se posílá jen pro tlačítka, která držíme a která globální stav hlásí jako puštěná. */
static void test_released(void)
{
    const SDL_MouseButtonFlags left = SDL_BUTTON_MASK(SDL_BUTTON_LEFT);
    const SDL_MouseButtonFlags right = SDL_BUTTON_MASK(SDL_BUTTON_RIGHT);

    TEST_ASSERT_EQUAL_UINT(0u, x11_mouse_fix_released(0u, 0));
    TEST_ASSERT_EQUAL_UINT(0u, x11_mouse_fix_released(1u, left));
    TEST_ASSERT_EQUAL_UINT(1u, x11_mouse_fix_released(1u, 0));
    TEST_ASSERT_EQUAL_UINT(1u, x11_mouse_fix_released(1u, right));
    TEST_ASSERT_EQUAL_UINT(2u, x11_mouse_fix_released(3u, left));
    TEST_ASSERT_EQUAL_UINT(0u, x11_mouse_fix_released(3u, left | right));
    TEST_ASSERT_EQUAL_UINT(0x1Fu, x11_mouse_fix_released(0x1Fu, 0));
    /* tlačítko držené jen podle globálního stavu (stisk mimo naše okna) nás nezajímá */
    TEST_ASSERT_EQUAL_UINT(0u, x11_mouse_fix_released(0u, left | right));
}

/* Událost jiného typu nebo neznámé tlačítko stav nemění; bez stisknutého tlačítka nic neposílá. */
static void test_event_tracking_no_crash(void)
{
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_MOUSE_MOTION;
    x11_mouse_fix_event(&ev);
    ev.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    ev.button.button = 7;
    x11_mouse_fix_event(&ev);
    /* bez okna a bez stisknutého tlačítka se nic nevolá (ani kontext ImGui není potřeba) */
    x11_mouse_fix_new_frame(NULL);
    TEST_PASS();
}

/* Puštění klávesy ve zrušeném okně patří hlavnímu oknu, jinak okno zůstane. */
static void test_key_up_window(void)
{
    TEST_ASSERT_EQUAL_UINT(5u, x11_key_up_window(5, true, 3));
    TEST_ASSERT_EQUAL_UINT(3u, x11_key_up_window(3, true, 3));
    TEST_ASSERT_EQUAL_UINT(3u, x11_key_up_window(5, false, 3));
    TEST_ASSERT_EQUAL_UINT(3u, x11_key_up_window(0, false, 3));
}

/* Ctrl+O s novým oknem: puštění levého Ctrl hlásí pravý, který nikdo nedrží; skutečně držený zůstane. */
static void test_key_mods_ctrl_after_focus_change(void)
{
    SDL_Keymod held = SDL_KMOD_NONE;
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_LCTRL, x11_key_mods_fix(&held, SDL_SCANCODE_LCTRL, true, SDL_KMOD_LCTRL));
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_LCTRL, x11_key_mods_fix(&held, SDL_SCANCODE_O, true, SDL_KMOD_LCTRL));
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_LCTRL, x11_key_mods_fix(&held, SDL_SCANCODE_O, false, SDL_KMOD_LCTRL));
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_NONE, x11_key_mods_fix(&held, SDL_SCANCODE_LCTRL, false, SDL_KMOD_RCTRL));
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_NONE, held);

    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_RCTRL, x11_key_mods_fix(&held, SDL_SCANCODE_RCTRL, true, SDL_KMOD_RCTRL));
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_CTRL, x11_key_mods_fix(&held, SDL_SCANCODE_LCTRL, true, SDL_KMOD_CTRL));
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_RCTRL, x11_key_mods_fix(&held, SDL_SCANCODE_LCTRL, false, SDL_KMOD_RCTRL));
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_NONE, x11_key_mods_fix(&held, SDL_SCANCODE_RCTRL, false, SDL_KMOD_NONE));
}

/* Oprava se týká jen dvojice stran puštěného modifikátoru; zámky, AltGr (MODE) a jiné klávesy beze změny. */
static void test_key_mods_scope(void)
{
    SDL_Keymod held = SDL_KMOD_NONE;
    const SDL_Keymod locks = (SDL_Keymod)(SDL_KMOD_NUM | SDL_KMOD_CAPS | SDL_KMOD_MODE);
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_LCTRL, x11_key_mods_fix(&held, SDL_SCANCODE_A, false, SDL_KMOD_LCTRL));
    (void)x11_key_mods_fix(&held, SDL_SCANCODE_LSHIFT, true, SDL_KMOD_LSHIFT);
    TEST_ASSERT_EQUAL_HEX(locks | SDL_KMOD_CTRL,
                          x11_key_mods_fix(&held, SDL_SCANCODE_LSHIFT, false, (SDL_Keymod)(locks | SDL_KMOD_CTRL | SDL_KMOD_SHIFT)));
    (void)x11_key_mods_fix(&held, SDL_SCANCODE_RALT, true, SDL_KMOD_RALT);
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_MODE, x11_key_mods_fix(&held, SDL_SCANCODE_RALT, false, (SDL_Keymod)(SDL_KMOD_MODE | SDL_KMOD_ALT)));

    const SDL_Scancode all[] = {SDL_SCANCODE_LCTRL, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_LALT, SDL_SCANCODE_LGUI,
                                SDL_SCANCODE_RCTRL, SDL_SCANCODE_RSHIFT, SDL_SCANCODE_RALT, SDL_SCANCODE_RGUI};
    for (SDL_Scancode sc : all) (void)x11_key_mods_fix(&held, sc, true, SDL_KMOD_NONE);
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_ALT | SDL_KMOD_GUI, held);
    for (SDL_Scancode sc : all) (void)x11_key_mods_fix(&held, sc, false, SDL_KMOD_NONE);
    TEST_ASSERT_EQUAL_HEX(SDL_KMOD_NONE, held);
}

/* Okno vrácené na plochu: poloha se převezme až po X11_POS_STABLE_FRAMES stejných snímcích. */
static void test_pos_watch_clamped_window(void)
{
    st_X11_POS_WATCH w;
    SDL_zero(w);
    for (unsigned round = 0; round < 2; round++)
    {
        for (unsigned i = 1; i < X11_POS_STABLE_FRAMES; i++) TEST_ASSERT_FALSE(x11_pos_watch(&w, -286, 233, 0, 232));
        TEST_ASSERT_TRUE(x11_pos_watch(&w, -286, 233, 0, 232));
    }
    TEST_ASSERT_FALSE(x11_pos_watch(&w, 0, 232, 0, 232));
    TEST_ASSERT_EQUAL_UINT(0u, w.frames);
}

/* Tah okna: SDL je o snímek pozadu, polohy se mění a nic se nepřebírá. */
static void test_pos_watch_moving_window(void)
{
    st_X11_POS_WATCH w;
    SDL_zero(w);
    for (int i = 0; i < 20; i++) TEST_ASSERT_FALSE(x11_pos_watch(&w, 100 + 10 * (i + 1), 50, 100 + 10 * i, 50));
    TEST_ASSERT_FALSE(x11_pos_watch(&w, 400, 50, 300, 50));
    TEST_ASSERT_FALSE(x11_pos_watch(&w, 400, 50, 350, 50));
    TEST_ASSERT_FALSE(x11_pos_watch(&w, 400, 50, 400, 50));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_button_mapping);
    RUN_TEST(test_released);
    RUN_TEST(test_event_tracking_no_crash);
    RUN_TEST(test_key_up_window);
    RUN_TEST(test_key_mods_ctrl_after_focus_change);
    RUN_TEST(test_key_mods_scope);
    RUN_TEST(test_pos_watch_clamped_window);
    RUN_TEST(test_pos_watch_moving_window);
    return UNITY_END();
}
