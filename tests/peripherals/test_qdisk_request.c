/**
 * @file test_qdisk_request.c
 * @brief Zásahy GUI do Quick Disku přes emu vlákno (qdisk_request.h).
 *
 * Menu Quick Disk, file chooser mountu a popup přepnutí úložiště dřív
 * měnily QD přímo z UI vlákna. Test ověřuje, že zásahy qdisk_request_*
 * stav QD změní až v device_request_poll() (emu vlákno), že se při
 * aktivním replay neprovedou a že neplatné argumenty se nezařadí:
 *  - způsob připojení, ochrana proti zápisu,
 *  - mount adresáře virtuálního QD a umount,
 *  - vytvoření obrazu .MZQ a jeho mount,
 *  - přepnutí ze zavaděče Unicard na MZ-1F11 (volba v menu, odpojení
 *    Unicardu) vloží obraz z nastavení a cestu nechá (S36).
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>
#include <glib/gstdio.h>

#include "device_request.h"
#include "replay.h"
#include "cfgmain.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/qdisk/qdisk_request.h"
#include "hw-generic/unicard/unicard.h"

/** @brief Dočasný adresář testu (zároveň adresář virtuálního QD). */
static char *s_tmpdir = NULL;
/** @brief Uložený stav připojení a typu QD (obnova v tearDown). */
static unsigned s_saved_connected;
/** @brief Uložený typ QD. */
static unsigned s_saved_type;
/** @brief Uložená ochrana proti zápisu. */
static int s_saved_wp;


/** @brief Vyzvedne jeden výsledek (selže bez výsledku). */
static st_DEVICE_REQ_RESULT take_one(void)
{
    st_DEVICE_REQ_RESULT res;
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    return res;
}


void setUp(void)
{
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
    s_saved_connected = g_qdisk.connected;
    s_saved_type = g_qdisk.type;
    s_saved_wp = qdisc_get_write_protected();
}

void tearDown(void)
{
    qdisk_close();
    g_qdisk.connected = s_saved_connected;
    g_qdisk.type = s_saved_type;
    qdisk_set_write_protected(s_saved_wp);
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
}


/**
 * @brief Neplatné argumenty se nezařadí.
 */
void test_invalid_args_not_queued(void)
{
    TEST_ASSERT_EQUAL_UINT32(0, qdisk_request_mount(NULL, 0));
    TEST_ASSERT_EQUAL_UINT32(0, qdisk_request_mount("", 1));
    TEST_ASSERT_EQUAL_UINT32(0, qdisk_request_create_image(""));
    TEST_ASSERT_EQUAL_UINT32(0, qdisk_request_set_storage_mode("bogus", false));
    TEST_ASSERT_EQUAL_UINT32(0, qdisk_request_set_connection((en_QDISK_REQ_CONNECTION)9));
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
}


/**
 * @brief Ochrana proti zápisu a způsob připojení se změní až v poll.
 */
void test_wp_and_connection_in_poll(void)
{
    qdisk_set_write_protected(0);
    qdisk_request_set_write_protected(1);
    TEST_ASSERT_EQUAL_INT(0, qdisc_get_write_protected());
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(1, qdisc_get_write_protected());
    take_one();

    g_qdisk.connected = QDISK_DISCONNECTED;
    qdisk_request_set_connection(QDISK_REQ_VIRTUAL);
    TEST_ASSERT_FALSE(QDISK_TEST_CONNECTED);
    device_request_poll();
    TEST_ASSERT_TRUE(QDISK_TEST_CONNECTED);
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_VIRTUAL);
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);

    qdisk_request_set_connection(QDISK_REQ_DISCONNECTED);
    device_request_poll();
    TEST_ASSERT_FALSE(QDISK_TEST_CONNECTED);
    take_one();
}


/**
 * @brief Mount adresáře virtuálního QD a umount proběhnou až v poll;
 *        mount souboru při typu VIRTUAL se odmítne.
 */
void test_virtual_mount_umount_in_poll(void)
{
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_VIRTUAL;
    qdisk_umount();

    qdisk_request_mount(s_tmpdir, 1);
    TEST_ASSERT_FALSE(QDISK_TEST_VIRT_PATH_IS_SET);
    device_request_poll();
    TEST_ASSERT_TRUE(QDISK_TEST_VIRT_PATH_IS_SET);
    TEST_ASSERT_EQUAL_STRING(s_tmpdir, qdisc_get_ui_virt_filepath());
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);

    qdisk_request_mount("image.mzq", 0);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(-1, take_one().rc);

    qdisk_request_umount();
    TEST_ASSERT_TRUE(QDISK_TEST_VIRT_PATH_IS_SET);
    device_request_poll();
    TEST_ASSERT_FALSE(QDISK_TEST_VIRT_PATH_IS_SET);
    take_one();
}


/**
 * @brief Vytvoření obrazu proběhne až v poll.
 */
void test_create_image_in_poll(void)
{
    char *img = g_build_filename(s_tmpdir, "new.mzq", NULL);
    g_remove(img);

    qdisk_request_create_image(img);
    TEST_ASSERT_FALSE(g_file_test(img, G_FILE_TEST_EXISTS));
    device_request_poll();
    TEST_ASSERT_TRUE(g_file_test(img, G_FILE_TEST_EXISTS));
    take_one();

    g_remove(img);
    g_free(img);
}


/**
 * @brief Prvek nastavení `[QDISK] mz1f11_std_filepath` (cesta obrazu MZ-1F11).
 */
static CFGELM *std_path_elm(void)
{
    CFGMOD *m = cfgroot_get_module_by_name(g_cfgmain, "QDISK");
    TEST_ASSERT_NOT_NULL(m);
    CFGELM *e = cfgmodule_get_element_by_name(m, "mz1f11_std_filepath");
    TEST_ASSERT_NOT_NULL(e);
    return e;
}


/**
 * @brief Přepnutí ze zavaděče Unicard na MZ-1F11 zásahem menu vloží obraz
 *        z nastavení a cestu nechá; zpět na zavaděč cestu nemění (S36).
 *
 * Dřív qdisk_deactivate_unicard_boot_loader() volala qdisk_open_image(""),
 * která cestu v nastavení smazala, a mechanika zůstala prázdná. Unicard
 * v testu připojený není: qdisk_activate_unicard_boot_loader() jen nastaví
 * typ UNICARD bez obrazu zavaděče, na přepnutí to nemá vliv.
 */
void test_switch_from_unicard_loader_inserts_cfg_image(void)
{
    char *img = g_build_filename(s_tmpdir, "switch.mzq", NULL);
    g_remove(img);
    qdisk_create_image(img);
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_IMAGE;
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(img, 0));
    TEST_ASSERT_EQUAL_STRING(img, cfgelement_get_text_value(std_path_elm()));

    qdisk_activate_unicard_boot_loader();
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_UNICARD);
    TEST_ASSERT_EQUAL_STRING(img, cfgelement_get_text_value(std_path_elm()));

    /* volba MZ 1F11 v menu */
    qdisk_request_set_connection(QDISK_REQ_MZ1F11);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_IMAGE);
    TEST_ASSERT_TRUE(g_qdisk.status & QDSTS_IMG_READY);
    TEST_ASSERT_EQUAL_STRING(img, g_qdisk.filename);
    TEST_ASSERT_EQUAL_STRING(img, cfgelement_get_text_value(std_path_elm()));
    TEST_ASSERT_EQUAL_STRING(img, qdisc_get_ui_std_filepath());

    /* zpět na zavaděč Unicard: cesta MZ-1F11 zůstane */
    qdisk_activate_unicard_boot_loader();
    TEST_ASSERT_EQUAL_STRING(img, cfgelement_get_text_value(std_path_elm()));

    /* bez cesty v nastavení se po přepnutí nic nevloží */
    qdisk_activate_unicard_boot_loader();
    cfgelement_set_text_value(std_path_elm(), "");
    qdisk_request_set_connection(QDISK_REQ_MZ1F11);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_IMAGE);
    TEST_ASSERT_FALSE(g_qdisk.status & QDSTS_IMG_READY);
    TEST_ASSERT_EQUAL_STRING("", cfgelement_get_text_value(std_path_elm()));

    qdisk_close();
    g_remove(img);
    g_free(img);
}


/**
 * @brief Přepnutí ze zavaděče Unicard na virtuální QD zásahem menu obraz
 *        MZ-1F11 neotevře a jeho cestu v nastavení nechá (S36).
 *
 * Dřív qdisk_deactivate_unicard_boot_loader() cestu smazala i tady.
 */
void test_switch_from_unicard_loader_to_virtual_keeps_cfg_path(void)
{
    char *img = g_build_filename(s_tmpdir, "virt.mzq", NULL);
    g_remove(img);
    qdisk_create_image(img);
    qdisk_activate_unicard_boot_loader();
    cfgelement_set_text_value(std_path_elm(), img);

    qdisk_request_set_connection(QDISK_REQ_VIRTUAL);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_VIRTUAL);
    TEST_ASSERT_FALSE(g_qdisk.status & QDSTS_IMG_READY);
    TEST_ASSERT_FALSE(g_qdisk.handler_valid);
    TEST_ASSERT_EQUAL_STRING(img, cfgelement_get_text_value(std_path_elm()));

    cfgelement_set_text_value(std_path_elm(), "");
    g_remove(img);
    g_free(img);
}


/**
 * @brief Smaže adresář @p path i s obsahem (jen v adresáři testu).
 *
 * @param path Adresář nebo soubor.
 */
static void rmtree(const char *path)
{
    if (g_file_test(path, G_FILE_TEST_IS_DIR)) {
        GDir *d = g_dir_open(path, 0, NULL);
        if (d) {
            const char *n;
            while ((n = g_dir_read_name(d)) != NULL) {
                char *c = g_build_filename(path, n, NULL);
                rmtree(c);
                g_free(c);
            }
            g_dir_close(d);
        }
        g_rmdir(path);
    } else {
        g_remove(path);
    }
}


/**
 * @brief Odpojení Unicardu přepne Quick Disk ze zavaděče na MZ-1F11
 *        s obrazem z nastavení (S36).
 *
 * Dřív mechanika zůstala prázdná a cesta v nastavení se smazala. SD karta
 * Unicardu vznikne v adresáři testu (unicard_set_connected() ji založí).
 */
void test_unicard_disconnect_inserts_cfg_image(void)
{
    char *saved_sd = g_strdup(unicard_get_sd_root_dirpath());
    char *sd = g_build_filename(s_tmpdir, "sd", NULL);
    char *img = g_build_filename(s_tmpdir, "unicard-off.mzq", NULL);
    g_remove(img);
    qdisk_create_image(img);

    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    unicard_set_sd_root_dirpath(sd);
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_UNICARD);
    cfgelement_set_text_value(std_path_elm(), img);

    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_IMAGE);
    TEST_ASSERT_TRUE(g_qdisk.status & QDSTS_IMG_READY);
    TEST_ASSERT_EQUAL_STRING(img, g_qdisk.filename);
    TEST_ASSERT_EQUAL_STRING(img, cfgelement_get_text_value(std_path_elm()));

    qdisk_close();
    unicard_set_sd_root_dirpath(saved_sd);
    rmtree(sd);
    g_remove(img);
    g_free(img);
    g_free(sd);
    g_free(saved_sd);
}


/**
 * @brief Při aktivním replay se zásah neprovede.
 */
void test_rejected_while_replay_active(void)
{
    qdisk_set_write_protected(0);
    g_replay_mode = REPLAY_MODE_PLAYING;
    qdisk_request_set_write_protected(1);
    device_request_poll();

    TEST_ASSERT_EQUAL_INT(0, qdisc_get_write_protected());
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_REJECTED_REPLAY, take_one().status);
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_tmpdir = g_dir_make_tmp("qdisk_request_XXXXXX", NULL);

    UNITY_BEGIN();
    RUN_TEST(test_invalid_args_not_queued);
    RUN_TEST(test_wp_and_connection_in_poll);
    RUN_TEST(test_virtual_mount_umount_in_poll);
    RUN_TEST(test_create_image_in_poll);
    RUN_TEST(test_switch_from_unicard_loader_inserts_cfg_image);
    RUN_TEST(test_switch_from_unicard_loader_to_virtual_keeps_cfg_path);
    RUN_TEST(test_unicard_disconnect_inserts_cfg_image);
    RUN_TEST(test_rejected_while_replay_active);
    int result = UNITY_END();

    g_rmdir(s_tmpdir);
    g_free(s_tmpdir);
    mztest_teardown();
    return result;
}
