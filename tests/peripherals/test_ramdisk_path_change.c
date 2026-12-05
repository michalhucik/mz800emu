/**
 * @file test_ramdisk_path_change.c
 * @brief MZ-1R18: změna záložního souboru za běhu (E23b B3).
 *
 * Revize E23 předpokládala, že změna cesty zálohy za běhu zapíše starou
 * paměť do nového souboru. Test to zkouší cestou, kterou cesta za běhu
 * mění menu (RAM Disk File..., ramdisk_request_std_set() s cestou): dva
 * soubory 1 MiB s různou výplní, zápis programu MZ do starého, změna cesty,
 * zápis do nového a odpojení. Ověří délku a SHA-256 obou souborů: starý
 * soubor nese zápis do starého média, nový jen zápis do nového.
 *
 * Používá jen API společné větvi i masteru (fafce979e), aby šel přeložit
 * i proti němu: porty MZ-1R18 a požadavky ramdisk_request.h.
 */

#include "mztest.h"

#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "device_request.h"
#include "replay.h"
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/ramdisk/ramdisk_request.h"

/** @brief Délka obou záložních souborů (SRAM 1 MiB). */
#define FILE_LEN (1024u * 1024u)


/** @brief Zapíše soubor délky FILE_LEN s výplní @p fill. */
static void make_filled(const char *path, guint8 fill)
{
    guint8 *buf = g_malloc(FILE_LEN);
    memset(buf, fill, FILE_LEN);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *) buf, FILE_LEN, NULL));
    g_free(buf);
}


/**
 * @brief Ověří soubor: délka FILE_LEN, výplň @p fill a bajt 0 = @p first (SHA-256 celého obsahu).
 * @param path Soubor.
 * @param fill Výplň.
 * @param first Očekávaný bajt 0.
 * @param what Popis pro hlášení.
 */
static void check_file(const char *path, guint8 fill, guint8 first, const char *what)
{
    gchar *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, &len, NULL), what);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(FILE_LEN, len, what);
    guint8 *want = g_malloc(FILE_LEN);
    memset(want, fill, FILE_LEN);
    want[0] = first;
    gchar *a = g_compute_checksum_for_data(G_CHECKSUM_SHA256, want, FILE_LEN);
    gchar *b = g_compute_checksum_for_data(G_CHECKSUM_SHA256, (const guchar *) data, len);
    char msg[160];
    snprintf(msg, sizeof(msg), "%s: SHA-256 differs (byte 0 %02Xh, expected %02Xh)", what, (guint8) data[0], first);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(a, b, msg);
    g_free(a);
    g_free(b);
    g_free(want);
    g_free(data);
}


/** @brief Zápis programu MZ na adresu 0 banky 0 (porty 0E9h, 0EBh, 0EAh). */
static void bus_write0(guint8 v)
{
    ramdisk_std_write_byte(0xE9, 0);
    ramdisk_std_write_byte(0xEB, 0);
    ramdisk_std_write_byte(0xEA, v);
}


/** @brief Čtení bajtu 0 banky 0 přes porty. */
static guint8 bus_read0(void)
{
    ramdisk_std_write_byte(0xE9, 0);
    ramdisk_std_write_byte(0xEB, 0);
    return ramdisk_std_read_byte(0xEA);
}


/** @brief Provede požadavek a ověří rc 0. */
static void poll_ok(void)
{
    st_DEVICE_REQ_RESULT res;
    device_request_poll();
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    TEST_ASSERT_EQUAL_INT(0, res.rc);
}


/** @brief Před testem: bez požadavků a RAM disků. */
void setUp(void)
{
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
    RAMDISK_DISCONNECT_ALL();
}

/** @brief Po testu: RAM disky odpojit. */
void tearDown(void)
{
    RAMDISK_DISCONNECT_ALL();
    device_request_clear();
}


/**
 * @brief B3: změna cesty zálohy z menu za běhu přepíše jen svůj soubor.
 */
void test_path_change_keeps_both_files(void)
{
    char *dir = g_dir_make_tmp("mztest-rdpath-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *f1 = g_build_filename(dir, "old.dat", NULL);
    char *f2 = g_build_filename(dir, "new.dat", NULL);
    make_filled(f1, 0x11);
    make_filled(f2, 0x22);

    ramdisk_std_init(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, f1);
    TEST_ASSERT_EQUAL_HEX8(0x11, bus_read0());
    bus_write0(0x61);

    ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_REQUEST_KEEP, f2, false);
    poll_ok();
    check_file(f1, 0x11, 0x61, "old file after the path change");
    check_file(f2, 0x22, 0x22, "new file after the path change");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x22, bus_read0(), "medium loaded from the new file");

    bus_write0(0x62);
    ramdisk_request_disconnect_all();
    poll_ok();
    check_file(f1, 0x11, 0x61, "old file after disconnect");
    check_file(f2, 0x22, 0x62, "new file after disconnect");

    g_remove(f1);
    g_remove(f2);
    g_rmdir(dir);
    g_free(f1);
    g_free(f2);
    g_free(dir);
}


/**
 * @brief Vstup testu (mztest).
 * @param argc Počet argumentů.
 * @param argv Argumenty.
 * @return Počet selhaných testů Unity.
 */
int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_path_change_keeps_both_files);
    int result = UNITY_END();
    mztest_teardown();
    return result;
}
