/**
 * @file test_display_aspect_lock.c
 * @brief Zámek poměru stran hlavního okna: každá cesta změny volby ho předá rozhraní videa.
 *
 * Poměr stran drží správce oken (callback lock_window_aspect_ratio), emulátor
 * velikost okna při tahu za hranu neopravuje. Volba
 * [DISPLAY] locked_window_aspect_ratio se proto musí předat hned při načtení
 * INI (a dřív než startovní velikost okna, jinak by ji zámek vrátil na starou),
 * z menu i při propagaci prvku, kterou používá MCP settings_set.
 *
 * Skutečné okno (hint správce oken) ověřuje mcp_gui_window_aspect.
 */
#include "mztest.h"
#include "emulator/cfgmain.h"
#include "emulator/display.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"

/* tests/framework/stubs/iface_video_stub.c */
extern const char *mztest_video_stub_log(void);
extern void mztest_video_stub_log_clear(void);

void setUp(void) {}
void tearDown(void) {}

/* display_init() (v mztest_init()): výchozí zapnutý zámek se předá před startovní velikostí okna. */
static void test_init_locks_before_startup_size(void)
{
    TEST_ASSERT_TRUE(DISPLAY_TEST_LOCKED_ASPECT_RATIO);
    TEST_ASSERT_EQUAL_STRING("LS", mztest_video_stub_log());
}

/* Menu a rychlé menu: display_set_locked_aspect_ratio(). */
static void test_setter_passes_lock(void)
{
    mztest_video_stub_log_clear();
    display_set_locked_aspect_ratio(0);
    TEST_ASSERT_FALSE(DISPLAY_TEST_LOCKED_ASPECT_RATIO);
    display_set_locked_aspect_ratio(1);
    TEST_ASSERT_TRUE(DISPLAY_TEST_LOCKED_ASPECT_RATIO);
    TEST_ASSERT_EQUAL_STRING("UL", mztest_video_stub_log());
}

/* MCP settings_set: hodnota prvku a cfgelement_propagate(). */
static void test_propagate_passes_lock(void)
{
    st_CFGMODULE *cmod = cfgroot_get_module_by_name(g_cfgmain, "DISPLAY");
    TEST_ASSERT_NOT_NULL(cmod);
    st_CFGELEMENT *elm = cfgmodule_get_element_by_name(cmod, "locked_window_aspect_ratio");
    TEST_ASSERT_NOT_NULL(elm);

    mztest_video_stub_log_clear();
    cfgelement_set_bool_value(elm, 0);
    cfgelement_propagate(elm);
    TEST_ASSERT_FALSE(DISPLAY_TEST_LOCKED_ASPECT_RATIO);
    cfgelement_set_bool_value(elm, 1);
    cfgelement_propagate(elm);
    TEST_ASSERT_TRUE(DISPLAY_TEST_LOCKED_ASPECT_RATIO);
    TEST_ASSERT_EQUAL_STRING("UL", mztest_video_stub_log());
}

int main(void)
{
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_init_locks_before_startup_size);
    RUN_TEST(test_setter_passes_lock);
    RUN_TEST(test_propagate_passes_lock);
    int rc = UNITY_END();
    mztest_teardown();
    return rc;
}
