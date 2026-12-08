/*
 * test_auto_layout_monitor.cpp - výběr monitoru pro rozmístění oken nástrojů
 *
 * Testuje: auto_layout_pick_monitor() - okna nástrojů se mají otevírat na monitoru
 *          hlavního okna, ne na prvním monitoru ze seznamu ImGui. Scénář 1 odpovídá
 *          stroji, kde se chyba ukázala: tři monitory 6144x3456, hlavní okno na levém,
 *          seznam začíná hlavním (prostředním) monitorem.
 *
 * Licence: GPLv3
 */

#include "ui-imgui/auto_layout.h"

extern "C" {
#include "unity.h"
}

/* ui_scale.cpp (ui_px() v auto_layout.cpp) volá vzhled oken; výběr monitoru ho nepotřebuje. */
extern "C" void ui_theme_apply(float scale) { (void)scale; }

void setUp(void) {}
void tearDown(void) {}

/* Tři monitory vedle sebe; v seznamu je první prostřední (primární), pak levý a pravý. */
static const float k_three[] = {
    6144.0f, 0.0f, 6144.0f, 3456.0f,
    0.0f,    0.0f, 6144.0f, 3456.0f,
    12288.0f, 0.0f, 6144.0f, 3456.0f,
};

/* Hlavní okno na levém monitoru: levý monitor, ne první v seznamu. */
static void test_window_on_left_monitor(void)
{
    TEST_ASSERT_EQUAL_INT(1, auto_layout_pick_monitor(k_three, 3, 2608.0f, 900.0f, 1392.0f, 1100.0f));
    TEST_ASSERT_EQUAL_INT(0, auto_layout_pick_monitor(k_three, 3, 8000.0f, 900.0f, 1392.0f, 1100.0f));
    TEST_ASSERT_EQUAL_INT(2, auto_layout_pick_monitor(k_three, 3, 13000.0f, 900.0f, 1392.0f, 1100.0f));
}

/* Okno přes hranu dvou monitorů: větší průnik vyhrává, při shodě dřívější v seznamu. */
static void test_window_across_edge(void)
{
    /* 1000 px na levém (index 1), 392 px na prostředním (index 0) */
    TEST_ASSERT_EQUAL_INT(1, auto_layout_pick_monitor(k_three, 3, 5144.0f, 900.0f, 1392.0f, 1100.0f));
    /* 392 px na levém, 1000 px na prostředním */
    TEST_ASSERT_EQUAL_INT(0, auto_layout_pick_monitor(k_three, 3, 5752.0f, 900.0f, 1392.0f, 1100.0f));
    /* půl na půl: prostřední je v seznamu dřív */
    TEST_ASSERT_EQUAL_INT(0, auto_layout_pick_monitor(k_three, 3, 5448.0f, 900.0f, 1392.0f, 1100.0f));
}

/* Okno mimo všechny monitory: nejbližší ke středu okna. */
static void test_window_off_screen(void)
{
    TEST_ASSERT_EQUAL_INT(2, auto_layout_pick_monitor(k_three, 3, 20000.0f, 900.0f, 1000.0f, 800.0f));
    TEST_ASSERT_EQUAL_INT(1, auto_layout_pick_monitor(k_three, 3, -3000.0f, 5000.0f, 1000.0f, 800.0f));
}

/* Bez monitorů -1 (volající pak použije plochu hlavního okna); jeden monitor vždy 0. */
static void test_no_or_single_monitor(void)
{
    TEST_ASSERT_EQUAL_INT(-1, auto_layout_pick_monitor(k_three, 0, 0.0f, 0.0f, 100.0f, 100.0f));
    TEST_ASSERT_EQUAL_INT(-1, auto_layout_pick_monitor(nullptr, 3, 0.0f, 0.0f, 100.0f, 100.0f));
    TEST_ASSERT_EQUAL_INT(0, auto_layout_pick_monitor(k_three, 1, 2608.0f, 900.0f, 1392.0f, 1100.0f));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_window_on_left_monitor);
    RUN_TEST(test_window_across_edge);
    RUN_TEST(test_window_off_screen);
    RUN_TEST(test_no_or_single_monitor);
    return UNITY_END();
}
