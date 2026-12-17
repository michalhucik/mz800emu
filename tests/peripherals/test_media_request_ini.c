/**
 * @file test_media_request_ini.c
 * @brief Vložení média z GUI (zásahy *_request_*) a obsah uloženého INI.
 *
 * GUI (menu zařízení, file chooser, overlay menu, pruh Recent media)
 * vkládá média jen přes zásahy fdc_request_mount(), qdisk_request_mount(),
 * ide8_request_set_image() a cmt_request_open(); provede je emu vlákno
 * v device_request_poll(). Test po každém zásahu uloží konfiguraci
 * (cfgroot_save() do dočasného souboru: stejné háčky save a stejný zápis
 * jako při ukončení, kde je emulátor dělí na cfgmain_exit_core() na vlákně
 * emulátoru a cfgmain_exit_finish() na hlavním vlákně) a ověří řádky INI:
 *  - disketa: `[FDC] wd279x_fdd0_dskpath` = vložený obraz, `[RECENT_MEDIA] dsk_1`,
 *  - Quick Disk (MZ-1F11, typ STANDARD): `[QDISK] mz1f11_std_filepath`, `qd_1`,
 *  - IDE8: `[IDE8] hdd0_filepath` = vložený obraz, `hdd0_connected = 1`,
 *  - páska: v INI žádný klíč s cestou pásky není, jen `[RECENT_MEDIA] cmt_1`.
 * Zásah, který po načtení snapshotu změní volbu a vrátí ji zpět, ji uloží
 * do INI (připnutí hodnoty ze snapshotu skončí prvním zásahem).
 * Řádky INI před a po zásahu vypisuje (měření S34 G2a, vložení z GUI).
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

#include "cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "device_request.h"
#include "replay.h"
#include "recent_media/recent_media.h"
#include "snapshot/snapshot_config.h"
#include "hw-generic/cmt/cmt.h"
#include "hw-generic/cmt/cmt_request.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/fdc/fdc_request.h"
#include "hw-generic/ide8/ide8.h"
#include "hw-generic/ide8/ide8_request.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/qdisk/qdisk_request.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"

/** @brief Dočasný adresář testu (obrazy a uložené INI). */
static char *s_tmpdir = NULL;
/** @brief Cesta, kam test ukládá konfiguraci (místo souboru INI emulátoru). */
static char *s_ini = NULL;


/** @brief Zapíše malý DSK (2 stopy, 16 x 256 B) do souboru (jako test_fdc_request.c). */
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


/** @brief Zapíše MZF (hlavička 128 B, tělo 2 B na 1200h). */
static void write_test_mzf(const char *path)
{
    uint8_t buf[130];
    memset(buf, 0, sizeof(buf));
    buf[0] = 0x01;
    memcpy(&buf[1], "GUI TAPE\r", 9);
    buf[0x12] = 2;
    buf[0x15] = 0x12;
    buf[0x17] = 0x12;
    buf[128] = 0x18;
    buf[129] = 0xFE;
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *)buf, sizeof(buf), NULL));
}


/**
 * @brief Uloží konfiguraci do s_ini a vrátí řádek `klíč = hodnota` sekce.
 *
 * Dočasně přesměruje g_cfgmain->filename na s_ini, zavolá cfgroot_save()
 * (stejné hodnoty jako uložení při ukončení bez `--no-save-ini`:
 * cfgmain_exit_core() + cfgmain_exit_finish()) a cestu vrátí.
 *
 * @param section Jméno sekce bez závorek. @param key Jméno klíče.
 * @return Nový řetězec s řádkem bez okrajových mezer (g_free()), nebo
 *         NULL, když sekce klíč nemá.
 * @post Soubor emulátoru se nezapsal; s_ini obsahuje celé uložené INI.
 */
static char *saved_ini_line(const char *section, const char *key)
{
    const char *orig = g_cfgmain->filename;
    g_cfgmain->filename = s_ini;
    cfgroot_save(g_cfgmain);
    g_cfgmain->filename = orig;

    char *txt = NULL;
    TEST_ASSERT_TRUE(g_file_get_contents(s_ini, &txt, NULL, NULL));
    char **lines = g_strsplit(txt, "\n", -1);
    g_free(txt);
    char *sec_hdr = g_strdup_printf("[%s]", section);
    bool in_sec = false;
    char *found = NULL;
    for (char **l = lines; *l && !found; l++)
    {
        char *s = g_strstrip(*l);
        if (s[0] == '[')
        {
            in_sec = (0 == strcmp(s, sec_hdr));
            continue;
        };
        if (!in_sec) continue;
        size_t kl = strlen(key);
        if (0 == strncmp(s, key, kl) && (s[kl] == ' ' || s[kl] == '='))
            found = g_strdup(s);
    };
    g_free(sec_hdr);
    g_strfreev(lines);
    return found;
}


/**
 * @brief Ověří a vypíše řádek uloženého INI.
 * @param what Popis stavu pro výpis. @param section Sekce. @param key Klíč.
 * @param expected Očekávaná hodnota (NULL = jen vypsat).
 */
static void check_line(const char *what, const char *section, const char *key, const char *expected)
{
    char *line = saved_ini_line(section, key);
    printf("  %s: [%s] %s\n", what, section, line ? line : "(missing)");
    if (expected)
    {
        char *want = g_strdup_printf("%s = %s", key, expected);
        TEST_ASSERT_NOT_NULL_MESSAGE(line, key);
        TEST_ASSERT_EQUAL_STRING(want, line);
        g_free(want);
    };
    g_free(line);
}


/** @brief Vyzvedne výsledek zásahu a ověří kód 0. */
static void take_ok(void)
{
    st_DEVICE_REQ_RESULT res;
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, res.rc, res.name);
}


void setUp(void)
{
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
}

void tearDown(void)
{
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
}


/** @brief Disketa z GUI: cesta do `[FDC] wd279x_fdd0_dskpath` a do historie. */
void test_fdc_gui_mount_saves_path(void)
{
    char *dsk = g_build_filename(s_tmpdir, "gui.dsk", NULL);
    write_test_dsk(dsk);
    unsigned saved = g_fdc[FDC0].connected;
    g_fdc[FDC0].connected = FDC_CONNECTED;
    printf("fdc0_fd0 (fdc_request_mount):\n");
    check_line("before", "FDC", "wd279x_fdd0_dskpath", NULL);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, fdc_request_mount(FDC0, 0, dsk));
    device_request_poll();
    take_ok();
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 0));
    check_line("after", "FDC", "wd279x_fdd0_dskpath", dsk);
    check_line("after", "RECENT_MEDIA", "dsk_1", dsk);
    fdc_umount(&g_fdc[FDC0], 0);
    check_line("after eject", "FDC", "wd279x_fdd0_dskpath", NULL);
    g_fdc[FDC0].connected = saved;
    g_free(dsk);
}


/** @brief Quick Disk z GUI (MZ-1F11, STANDARD): cesta do `mz1f11_std_filepath`. */
void test_qdisk_gui_mount_saves_path(void)
{
    char *img = g_build_filename(s_tmpdir, "gui.mzq", NULL);
    unsigned saved_conn = g_qdisk.connected, saved_type = g_qdisk.type;
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_IMAGE;
    printf("qd (qdisk_request_mount):\n");
    check_line("before", "QDISK", "mz1f11_std_filepath", NULL);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, qdisk_request_mount(img, 0));
    device_request_poll();
    take_ok();
    TEST_ASSERT_TRUE_MESSAGE(g_qdisk.filename[0] != '\0', "the image is inserted");
    check_line("after", "QDISK", "mz1f11_std_filepath", img);
    check_line("after", "RECENT_MEDIA", "qd_1", img);
    qdisk_close();
    g_qdisk.connected = saved_conn;
    g_qdisk.type = saved_type;
    g_remove(img);
    g_free(img);
}


/** @brief IDE8 z GUI: cesta do `[IDE8] hdd0_filepath`, `hdd0_connected = 1`. */
void test_ide8_gui_set_image_saves_path(void)
{
    char *img = g_build_filename(s_tmpdir, "gui.img", NULL);
    char *zeros = g_malloc0(64 * 1024);
    TEST_ASSERT_TRUE(g_file_set_contents(img, zeros, 64 * 1024, NULL));
    g_free(zeros);
    printf("ide8 (ide8_request_set_image):\n");
    check_line("before", "IDE8", "hdd0_filepath", NULL);
    check_line("before", "IDE8", "hdd0_connected", NULL);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, ide8_request_set_image(IDE8_DRIVE_MASTER, img));
    device_request_poll();
    take_ok();
    TEST_ASSERT_TRUE(IDE8_TEST_MASTER_CONNECTED);
    check_line("after", "IDE8", "hdd0_filepath", img);
    check_line("after", "IDE8", "hdd0_connected", "1");
    ide8_drive_close_image(&g_ide8.drive[IDE8_DRIVE_MASTER]);
    g_remove(img);
    g_free(img);
}


/** @brief Páska z GUI: INI cestu pásky nemá, zapíše se jen historie `cmt_1`. */
void test_cmt_gui_open_saves_recent_only(void)
{
    char *mzf = g_build_filename(s_tmpdir, "gui.mzf", NULL);
    write_test_mzf(mzf);
    printf("cmt (cmt_request_open):\n");
    TEST_ASSERT_NOT_EQUAL_UINT32(0, cmt_request_open(mzf, false));
    device_request_poll();
    take_ok();
    TEST_ASSERT_TRUE(CMT_TEST_FILLED);
    check_line("after", "RECENT_MEDIA", "cmt_1", mzf);
    /* sekce [CMT] cestu pásky nedrží (cmt.c registruje jen nastavení) */
    char *txt = NULL;
    TEST_ASSERT_TRUE(g_file_get_contents(s_ini, &txt, NULL, NULL));
    char *base = g_path_get_basename(mzf);
    char *in_cmt = strstr(txt, "[CMT]");
    TEST_ASSERT_NOT_NULL(in_cmt);
    char *next = strstr(in_cmt + 1, "\n[");
    if (next) *next = '\0';
    printf("  after: [CMT] contains '%s': %s\n", base, strstr(in_cmt, base) ? "yes" : "no");
    TEST_ASSERT_NULL_MESSAGE(strstr(in_cmt, base), "no tape path in [CMT]");
    g_free(base);
    g_free(txt);
    cmt_eject();
    g_remove(mzf);
    g_free(mzf);
}


/**
 * @brief Řadič připojený snapshotem (v INI odpojený): odpojení a připojení
 *        uživatelem se uloží; jiný zásah volbu ze snapshotu neuloží.
 */
void test_gui_toggle_after_snapshot_is_saved(void)
{
    const unsigned saved = g_fdc[FDC0].connected;
    g_fdc[FDC0].connected = FDC_CONNECTED;                  /* stav ze snapshotu */
    snapshot_config_pin_ini_value("FDC", "connected", FDC_DISCONNECTED);
    check_line("after the snapshot", "FDC", "connected", "0");

    TEST_ASSERT_NOT_EQUAL_UINT32(0, fdc_request_set_connected(FDC0, 1));
    device_request_poll();
    take_ok();
    check_line("after a request that changes nothing", "FDC", "connected", "0");

    for (int conn = 0; conn <= 1; conn++)
    {
        TEST_ASSERT_NOT_EQUAL_UINT32(0, fdc_request_set_connected(FDC0, conn));
        device_request_poll();
        take_ok();
    };
    check_line("after disconnect and connect", "FDC", "connected", "1");
    g_fdc[FDC0].connected = saved;
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_tmpdir = g_dir_make_tmp("media_request_ini_XXXXXX", NULL);
    s_ini = g_build_filename(s_tmpdir, "saved.ini", NULL);

    UNITY_BEGIN();
    RUN_TEST(test_fdc_gui_mount_saves_path);
    RUN_TEST(test_qdisk_gui_mount_saves_path);
    RUN_TEST(test_ide8_gui_set_image_saves_path);
    RUN_TEST(test_cmt_gui_open_saves_recent_only);
    RUN_TEST(test_gui_toggle_after_snapshot_is_saved);
    int result = UNITY_END();

    char *dsk = g_build_filename(s_tmpdir, "gui.dsk", NULL);
    g_remove(dsk);
    g_free(dsk);
    g_remove(s_ini);
    g_rmdir(s_tmpdir);
    g_free(s_ini);
    g_free(s_tmpdir);
    mztest_teardown();
    return result;
}
