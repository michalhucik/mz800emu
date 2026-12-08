/*
 * test_x11_mouse_fix.cpp - testy pomocných funkcí opravy tahu oken ImGui pod X11
 *
 * Testuje: mapování tlačítek SDL na indexy ImGui (shodné s imgui_impl_sdl3.cpp)
 *          a výběr tlačítek, pro která je třeba poslat puštění podle globálního stavu myši.
 *          Samotnou opravu (umělé události do backendu) jde ověřit jen ručně v okně X11.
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

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_button_mapping);
    RUN_TEST(test_released);
    RUN_TEST(test_event_tracking_no_crash);
    return UNITY_END();
}
