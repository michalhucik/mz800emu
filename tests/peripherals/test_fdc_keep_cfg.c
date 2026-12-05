/**
 * @file test_fdc_keep_cfg.c
 * @brief Vložení diskety bez zápisu cesty do INI (fdc_mount_dskfile_keep_cfg()).
 *
 * MCP `media_insert` s `bytes_b64` vkládá obraz z dočasného souboru; jeho
 * cesta se nesmí dostat do INI klíče `wd279x_fdd<n>_dskpath`, jinak by
 * příští start hledal smazaný soubor a obraz, který tam byl předtím, by se
 * ztratil. Test ověřuje na úrovni řadiče (bez MCP; celou cestu přes MCP
 * a uložené INI ověřuje tests/mcp/test_media_insert_b64_ini.py):
 *  - vložení přes fdc_mount_dskfile_keep_cfg() klíč nezmění a mechanika
 *    si to pamatuje (`cfg_keep`),
 *  - nové otevření téhož obrazu (volba read-only, režim úložiště přes
 *    zásah GUI) klíč také nezmění,
 *  - neúspěšné vložení klíč nevyčistí (běžné vložení ho vyčistí jako dřív),
 *  - běžné vložení po něm cestu zapíše a `cfg_keep` zruší, vysunutí klíč
 *    vyčistí jako vždy,
 *  - vložení téže cesty přes fdc_mount_dskfile() je nové vložení (E24b G1),
 *    `cfg_keep` zachová jen fdc_drive_reopen().
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "cfgmain.h"
#include "device_request.h"
#include "replay.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/fdc/fdc_request.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"

/** @brief Hodnota INI klíče cesty z doby před vložením (klíč ji má podržet). */
#define INI_PATH "C:/before/ini.dsk"

/** @brief Dočasný adresář testu. */
static char *s_tmpdir = NULL;
/** @brief Obraz jako z dočasného souboru (vkládá se s keep_cfg). */
static char *s_tmp_dsk = NULL;
/** @brief Obraz vkládaný běžně (s cestou). */
static char *s_path_dsk = NULL;
/** @brief Uložené `connected` FDC0 (obnova v tearDown). */
static unsigned s_saved_connected;


/** @brief Zapíše malý DSK (2 stopy, 16 x 256 B, výplň 0xFF) do souboru. */
static void write_test_dsk(const char *path)
{
    st_HANDLER h;
    memset(&h, 0, sizeof(h));
    TEST_ASSERT_NOT_NULL(generic_driver_open_memory(&h, &g_memory_driver_realloc, 1024));
    size_t desc_size = dsk_tools_compute_description_size(1);
    st_DSK_DESCRIPTION *desc = (st_DSK_DESCRIPTION *)g_malloc0(desc_size);
    desc->tracks = 2;
    desc->sides = 1;
    desc->count_rules = 1;
    dsk_tools_assign_description(desc, 0, 0, 16, DSK_SECTOR_SIZE_256, DSK_SEC_ORDER_NORMAL, NULL, 0xFF);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, dsk_tools_create_image(&h, desc));
    g_free(desc);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *)h.spec.memspec.ptr, (gssize)h.spec.memspec.size, NULL));
    generic_driver_close(&h);
}


/**
 * @brief Hodnota INI klíče cesty mechaniky 0 řadiče FDC0 (`[FDC] wd279x_fdd0_dskpath`).
 * @return Text klíče (patří cfgfile, neuvolňovat).
 */
static const char *ini_dskpath(void)
{
    CFGMOD *cmod = cfgroot_get_module_by_name(g_cfgmain, "FDC");
    TEST_ASSERT_NOT_NULL(cmod);
    const char *v = cfgmodule_get_element_text_value_by_name(cmod, (char *)fdc_dskpath_keyname(&g_fdc[FDC0], 0));
    TEST_ASSERT_NOT_NULL(v);
    return v;
}


/** @brief Vyřídí frontu zásahů GUI (device_request_poll()). */
static void poll_requests(void)
{
    device_request_poll();
    st_DEVICE_REQ_RESULT res;
    while (device_request_take_result(&res)) { }
}


void setUp(void)
{
    write_test_dsk(s_tmp_dsk);
    write_test_dsk(s_path_dsk);
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
    s_saved_connected = g_fdc[FDC0].connected;
    g_fdc[FDC0].connected = FDC_CONNECTED;
    fdc_umount(&g_fdc[FDC0], 0);
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
    fdc_cfg_set_dskpath(&g_fdc[FDC0], 0, INI_PATH);
}

void tearDown(void)
{
    fdc_umount(&g_fdc[FDC0], 0);
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
    g_fdc[FDC0].connected = s_saved_connected;
    device_request_clear();
}


/**
 * @brief Vložení s keep_cfg a nová otevření téhož obrazu INI klíč nemění.
 */
void test_keep_cfg_insert_and_reopen(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    fdc_mount_dskfile_keep_cfg(fdc, 0, s_tmp_dsk);
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(fdc, 0));
    TEST_ASSERT_EQUAL_STRING(s_tmp_dsk, fdc->drive[0].filename);
    TEST_ASSERT_EQUAL_INT(1, fdc->drive[0].cfg_keep);
    TEST_ASSERT_EQUAL_STRING(INI_PATH, ini_dskpath());

    /* volba read-only = nové otevření téhož obrazu (fdc_drive_set_write_protect()) */
    TEST_ASSERT_EQUAL_INT(0, fdc_drive_set_write_protect(fdc, 0, 1, NULL));
    TEST_ASSERT_EQUAL_INT(1, fdc->drive[0].readonly);
    TEST_ASSERT_EQUAL_STRING(INI_PATH, ini_dskpath());
    TEST_ASSERT_EQUAL_INT(1, fdc->drive[0].cfg_keep);
    TEST_ASSERT_EQUAL_INT(0, fdc_drive_set_write_protect(fdc, 0, 0, NULL));
    TEST_ASSERT_EQUAL_STRING(INI_PATH, ini_dskpath());

    /* režim úložiště přes zásah GUI (fdc_request_remount()) */
    TEST_ASSERT_TRUE(fdc_request_set_storage_mode(FDC0, 0, "direct", false) != 0);
    poll_requests();
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(fdc, 0));
    TEST_ASSERT_EQUAL_INT(FDC_STORAGE_DIRECT, fdc->drive[0].storage_mode);
    TEST_ASSERT_EQUAL_STRING(INI_PATH, ini_dskpath());
    TEST_ASSERT_EQUAL_INT(1, fdc->drive[0].cfg_keep);
}


/**
 * @brief Neúspěšné vložení s keep_cfg klíč nevyčistí; běžné ho vyčistí.
 */
void test_keep_cfg_failure_keeps_ini(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    char *missing = g_build_filename(s_tmpdir, "missing.dsk", NULL);
    fdc_mount_dskfile_keep_cfg(fdc, 0, missing);
    TEST_ASSERT_FALSE(fdc_test_drive_id_mounted(fdc, 0));
    TEST_ASSERT_EQUAL_INT(0, fdc->drive[0].cfg_keep);
    TEST_ASSERT_EQUAL_STRING(INI_PATH, ini_dskpath());

    /* kontrola: běžné neúspěšné vložení klíč vyčistí (chování beze změny) */
    fdc_mount_dskfile(fdc, 0, missing);
    TEST_ASSERT_EQUAL_STRING("", ini_dskpath());
    g_free(missing);
}


/**
 * @brief Běžné vložení po keep_cfg cestu zapíše, vysunutí klíč vyčistí.
 */
void test_path_insert_after_keep_cfg(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    fdc_mount_dskfile_keep_cfg(fdc, 0, s_tmp_dsk);
    TEST_ASSERT_EQUAL_STRING(INI_PATH, ini_dskpath());

    fdc_mount_dskfile(fdc, 0, s_path_dsk);
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(fdc, 0));
    TEST_ASSERT_EQUAL_INT(0, fdc->drive[0].cfg_keep);
    TEST_ASSERT_EQUAL_STRING(s_path_dsk, ini_dskpath());

    /* znovu keep_cfg a vysunutí: vysunutí klíč vyčistí jako vždy */
    fdc_mount_dskfile_keep_cfg(fdc, 0, s_tmp_dsk);
    TEST_ASSERT_EQUAL_STRING(s_path_dsk, ini_dskpath());
    fdc_umount(fdc, 0);
    TEST_ASSERT_EQUAL_INT(0, fdc->drive[0].cfg_keep);
    TEST_ASSERT_EQUAL_STRING("", ini_dskpath());
}


/**
 * @brief Vložení téže cesty přes fdc_mount_dskfile() je nové vložení (E24b G1).
 *
 * Obraz z fdc_mount_dskfile_keep_cfg() a pak vložení téže cesty uživatelem
 * (menu, MCP s cestou) nebo vrácení uživateli: cesta jde do INI a `cfg_keep`
 * se zruší. Zachová ho jen nové otevření (fdc_drive_reopen()).
 */
void test_same_path_insert_is_new_insert(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    fdc_mount_dskfile_keep_cfg(fdc, 0, s_path_dsk);
    TEST_ASSERT_EQUAL_INT(1, fdc->drive[0].cfg_keep);
    TEST_ASSERT_EQUAL_STRING(INI_PATH, ini_dskpath());

    fdc_drive_reopen(fdc, 0);
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(fdc, 0));
    TEST_ASSERT_EQUAL_INT(1, fdc->drive[0].cfg_keep);
    TEST_ASSERT_EQUAL_STRING(INI_PATH, ini_dskpath());

    fdc_mount_dskfile(fdc, 0, s_path_dsk);
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(fdc, 0));
    TEST_ASSERT_EQUAL_INT(0, fdc->drive[0].cfg_keep);
    TEST_ASSERT_EQUAL_STRING(s_path_dsk, ini_dskpath());
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_tmpdir = g_dir_make_tmp("fdc_keep_cfg_XXXXXX", NULL);
    s_tmp_dsk = g_build_filename(s_tmpdir, "mcp-media-test", NULL);
    s_path_dsk = g_build_filename(s_tmpdir, "path.dsk", NULL);

    UNITY_BEGIN();
    RUN_TEST(test_keep_cfg_insert_and_reopen);
    RUN_TEST(test_keep_cfg_failure_keeps_ini);
    RUN_TEST(test_path_insert_after_keep_cfg);
    RUN_TEST(test_same_path_insert_is_new_insert);
    int result = UNITY_END();

    g_remove(s_tmp_dsk);
    g_remove(s_path_dsk);
    g_free(s_tmp_dsk);
    g_free(s_path_dsk);
    g_rmdir(s_tmpdir);
    g_free(s_tmpdir);
    mztest_teardown();
    return result;
}
