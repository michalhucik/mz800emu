/**
 * @file test_utf8_root_paths.c
 * @brief Soubory s diakritikou v cestě: kořen baseui_tools a přímá otevření souborů (krok S30).
 *
 * Cesty z UI, příkazové řádky, INI a MCP jsou v UTF-8. Každý test běží ve
 * dvou locale CRT: jako emulátor po i18n_init() (setlocale(LC_ALL, "")
 * z libintl, na Windows locale CRT s UTF-8) a "C" (CRT bere úzké cesty
 * v kódové stránce ANSI; tak běží emulátor s proměnnou LC_ALL=C).
 *
 * Dřív:
 *  - baseui_tools_file_open(), baseui_tools_file_access() a
 *    baseui_tools_file_truncate() převáděly cestu do kódové stránky ANSI:
 *    v locale emulátoru se soubor neotevřel (uživatelská ROM, MemExt FLASH,
 *    IDE8, disketa a Quick Disk v režimu Direct, Unicard: detekce zavaděče);
 *  - Unicard _utime() dostával cestu v ANSI (čas souboru na SD);
 *  - symboly, export disassembleru, eventlog, Memory Heatmap a načtení
 *    souboru do MemExt volaly fopen() s UTF-8: v locale "C" selhaly.
 * Tiskárna otevírá relativní jméno ASCII v aktuálním adresáři: na locale
 * nezávisí (test hlídá, že capture soubor vznikne i v adresáři
 * s diakritikou).
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <string.h>
#include <time.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <unistd.h>     /* F_OK, W_OK pro baseui_tools_file_access() */
#include <libintl.h>    /* setlocale = libintl_setlocale, stejně jako i18n_init() */
#include <locale.h>

#include "main.h"
#include "device_request.h"
#include "replay.h"
#include "baseui/baseui_tools.h"
#include "hw-generic/memory/rom.h"
#include "hw-generic/memory/memext.h"
#include "hw-generic/memory/memext_request.h"
#include "hw-generic/ide8/ide8.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/unicard/unicard.h"
#include "hw-generic/printer/printer.h"
#include "debugger/symbols/sym_db.h"
#include "debugger/trace/eventlog.h"
#include "debugger/mhmap.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"


/** @brief Počet locale, ve kterých běží každý test. */
#define TEST_LOCALES 2

/** @brief Locale testů: "" = jako emulátor po i18n_init(), "C" = kódová stránka ANSI. */
static const char *const s_locales[TEST_LOCALES] = {"", "C"};

/** @brief Dočasný adresář testu s diakritikou ve jméně (vlastní ho test). */
static char *s_dir;


/**
 * @brief Rekurzivně smaže adresář nebo soubor.
 * @param path Cesta v UTF-8.
 */
static void rmtree(const char *path)
{
    if (g_file_test(path, G_FILE_TEST_IS_DIR)) {
        GDir *d = g_dir_open(path, 0, NULL);
        if (d) {
            const char *name;
            while ((name = g_dir_read_name(d)) != NULL) {
                char *child = g_build_filename(path, name, NULL);
                rmtree(child);
                g_free(child);
            }
            g_dir_close(d);
        }
        g_rmdir(path);
    } else {
        g_remove(path);
    }
}


/**
 * @brief Nastaví locale testu a vypíše, co CRT nastavilo.
 * @param k Index do s_locales.
 */
static void use_locale(int k)
{
    const char *loc = setlocale(LC_ALL, s_locales[k]);
    printf("locale '%s' -> %s\n", s_locales[k], loc ? loc : "(null)");
}


/**
 * @brief Cesta v s_dir (nově alokovaná, uvolnit g_free()).
 * @param name Jméno souboru v UTF-8.
 */
static char *in_dir(const char *name)
{
    return g_build_filename(s_dir, name, NULL);
}


/**
 * @brief Zapíše soubor délky @p size s bajty (i * mul + add) a vrátí jeho cestu.
 */
static char *write_file(const char *name, unsigned size, unsigned mul, unsigned add)
{
    char *path = in_dir(name);
    uint8_t *data = g_malloc(size ? size : 1);
    for (unsigned i = 0; i < size; i++) data[i] = (uint8_t) (i * mul + add);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *) data, (gssize) size, NULL));
    g_free(data);
    return path;
}


/** @brief Velikost souboru (g_stat), -1 = neexistuje. */
static long file_size(const char *path)
{
    GStatBuf st;
    if (g_stat(path, &st) != 0) return -1;
    return (long) st.st_size;
}


void setUp(void)
{
    gchar *name = g_strdup_printf("mz_s30_nastavení-ř_%u", (unsigned) g_random_int());
    s_dir = g_build_filename(g_get_tmp_dir(), name, NULL);
    g_free(name);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(s_dir, 0755));
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
}

void tearDown(void)
{
    setlocale(LC_ALL, "C");
    device_request_clear();
    rmtree(s_dir);
    g_free(s_dir);
    s_dir = NULL;
}


/**
 * @brief Kořen: baseui_tools_file_open(), _access() a _truncate() s cestou v UTF-8.
 */
void test_baseui_tools_file_functions(void)
{
    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        char *path = write_file("díl-č.bin", 100, 3, 1);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, baseui_tools_file_access(path, F_OK), "access F_OK");
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, baseui_tools_file_access(path, W_OK), "access W_OK");
        FILE *fp = baseui_tools_file_open(path, "rb");
        TEST_ASSERT_NOT_NULL_MESSAGE(fp, "baseui_tools_file_open rb");
        uint8_t b[4] = {0};
        TEST_ASSERT_EQUAL_UINT(4, baseui_tools_file_read(b, 1, 4, fp));
        baseui_tools_file_close(fp);
        TEST_ASSERT_EQUAL_HEX8(4, b[1]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, baseui_tools_file_truncate(path, 10), "truncate");
        TEST_ASSERT_EQUAL_INT(10, (int) file_size(path));
        g_free(path);

        char *created = in_dir("nový-ž.bin");
        g_remove(created);
        fp = baseui_tools_file_open(created, "wb");
        TEST_ASSERT_NOT_NULL_MESSAGE(fp, "baseui_tools_file_open wb (new file)");
        baseui_tools_file_close(fp);
        TEST_ASSERT_EQUAL_INT(0, (int) file_size(created));
        g_free(created);

        char *missing = in_dir("chybí-ř.bin");
        TEST_ASSERT_EQUAL_INT(-1, baseui_tools_file_access(missing, F_OK));
        TEST_ASSERT_EQUAL_INT(-1, baseui_tools_file_truncate(missing, 0));
        TEST_ASSERT_FALSE_MESSAGE(g_file_test(missing, G_FILE_TEST_EXISTS), "truncate must not create a file");
        g_free(missing);
    }
}


/**
 * @brief Uživatelská ROM: existence a velikost souboru (FS_LAYER_FOPEN, baseui_tools_file_access).
 */
void test_user_rom_file(void)
{
    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        char *path = write_file("rom-č.bin", 4096, 1, 0);
        char *p = g_strdup(path);
        TEST_ASSERT_EQUAL_INT_MESSAGE(EXIT_SUCCESS, rom_user_defined_check_filepath(&p, ROM_BOOL_NO),
                                      "the user ROM file exists");
        TEST_ASSERT_EQUAL_INT_MESSAGE(EXIT_SUCCESS, rom_user_defined_check_size(&p, 4096, ROM_BOOL_NO),
                                      "the user ROM file has 4096 bytes");
        TEST_ASSERT_EQUAL_STRING(path, p);
        g_free(p);
        g_free(path);
    }
}


/**
 * @brief MemExt Luftner: FLASH ze souboru s diakritikou v cestě (memext_flash_reload()).
 */
void test_memext_flash_file(void)
{
    en_MEMEXT_TYPE saved_type = g_memext.type;
    en_MEMEXT_CONNECTION saved_conn = g_memext.connection;
    char *saved_fp = g_strdup(g_memext.flash_filepath);
    memext_connect(MEMEXT_TYPE_LUFTNER);

    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        char *path = write_file("flash-č.dat", 4096, 13, 5 + k);
        memset(g_memext.FLASH, 0xFF, 4096);
        memext_luftner_set_flash_filepath(path);
        TEST_ASSERT_EQUAL_HEX8_MESSAGE((uint8_t) (13 + 5 + k), g_memext.FLASH[1], "FLASH was read from the file");
        g_free(path);
    }

    setlocale(LC_ALL, "C");
    if (saved_fp) memext_luftner_set_flash_filepath(saved_fp);
    g_free(saved_fp);
    if (saved_conn == MEMEXT_CONNECTION_YES) {
        memext_connect(saved_type);
    } else {
        g_memext.type = saved_type;
        memext_disconnect();
    }
}


/**
 * @brief IDE8: obraz disku s diakritikou v cestě se otevře (ide8_drive_open_image()).
 */
void test_ide8_image(void)
{
    st_IDE8_DRIVE *drive = &g_ide8.drive[IDE8_DRIVE_SLAVE];
    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        char *path = write_file("disk-č.img", 512 * 4, 1, 0);
        TEST_ASSERT_EQUAL_INT_MESSAGE(EXIT_SUCCESS, ide8_drive_open_image(drive, path), "the IDE8 image was opened");
        TEST_ASSERT_EQUAL_INT(IDE8_STATE_CONNECTED, drive->connected);
        ide8_drive_close_image(drive);
        g_free(path);
    }
}


/** @brief Zapíše malý DSK (2 stopy, 16 x 256 B) do souboru. */
static void write_test_dsk(const char *path)
{
    st_HANDLER h;
    memset(&h, 0, sizeof(h));
    TEST_ASSERT_NOT_NULL(generic_driver_open_memory(&h, &g_memory_driver_realloc, 1024));
    size_t desc_size = dsk_tools_compute_description_size(1);
    st_DSK_DESCRIPTION *desc = (st_DSK_DESCRIPTION *) g_malloc0(desc_size);
    desc->tracks = 2;
    desc->sides = 1;
    desc->count_rules = 1;
    dsk_tools_assign_description(desc, 0, 0, 16, DSK_SECTOR_SIZE_256, DSK_SEC_ORDER_NORMAL, NULL, 0xFF);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, dsk_tools_create_image(&h, desc));
    g_free(desc);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *) h.spec.memspec.ptr, (gssize) h.spec.memspec.size, NULL));
    generic_driver_close(&h);
}


/**
 * @brief Disketa v režimu Direct (file_driver, FS_LAYER_FOPEN) s diakritikou v cestě.
 */
void test_fdc_direct(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    unsigned saved_connected = fdc->connected;
    fdc->connected = FDC_CONNECTED;
    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        char *path = in_dir("disk-č.dsk");
        write_test_dsk(path);
        fdc_cfg_set_storage_mode(fdc, 0, "direct");
        fdc_mount_dskfile(fdc, 0, path);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, (int) fdc->drive[0].mounted, "the floppy was inserted (direct)");
        TEST_ASSERT_EQUAL_INT(FDC_STORAGE_DIRECT, fdc->drive[0].storage_mode);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, fdc->drive[0].readonly, "the floppy is writable");
        fdc_umount(fdc, 0);
        g_free(path);
    }
    fdc_cfg_set_storage_mode(fdc, 0, "cached");
    fdc->connected = saved_connected;
}


/**
 * @brief Quick Disk v režimu Direct (file_driver, FS_LAYER_FOPEN) s diakritikou v cestě.
 */
void test_qdisk_direct(void)
{
    unsigned saved_connected = g_qdisk.connected;
    unsigned saved_type = g_qdisk.type;
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_IMAGE;
    qdisk_set_write_protected(0);
    qdisk_apply_storage_mode_switch("direct");
    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        char *path = write_file("qd-č.mzq", QDISK_FORMAT_SIZE, 0, 0);
        TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(path, 0));
        TEST_ASSERT_TRUE_MESSAGE(g_qdisk.status & QDSTS_IMG_READY, "the Quick Disk was inserted (direct)");
        TEST_ASSERT_EQUAL_INT(QDISK_STORAGE_DIRECT, g_qdisk.storage_mode);
        TEST_ASSERT_FALSE_MESSAGE(g_qdisk.status & QDSTS_IMG_READONLY, "the Quick Disk is writable");
        qdisk_umount_keep_cfg();
        g_free(path);
    }
    qdisk_apply_storage_mode_switch("cached");
    g_qdisk.connected = saved_connected;
    g_qdisk.type = saved_type;
}


/**
 * @brief Unicard s kořenem SD s diakritikou: detekce zavaděče, čas souboru, volné místo.
 */
void test_unicard_sd_root(void)
{
    char *saved_root = g_strdup(unicard_get_sd_root_dirpath());
    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        char *sd = in_dir(k ? "sd-ž-C" : "sd-ž");
        unicard_set_sd_root_dirpath(sd);
        unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
        unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
        TEST_ASSERT_TRUE_MESSAGE(g_file_test(sd, G_FILE_TEST_IS_DIR), "the SD root was created");

        en_UNICARD_RUNTIME_CHECK rt = unicard_detect_runtime_fw(NULL);
        printf("unicard_detect_runtime_fw() = %d\n", (int) rt);
        TEST_ASSERT_TRUE_MESSAGE(rt == UNICARD_RUNTIME_CHECK_DETECTED,
                                 "the boot loader variant on the SD card was detected");

        char *f = g_build_filename(sd, "cas.txt", NULL);
        TEST_ASSERT_TRUE(g_file_set_contents(f, "x", 1, NULL));
        const uint8_t fat_dt[6] = {15, 6, 2001 - 1980, 12, 34, 56};
        TEST_ASSERT_EQUAL_INT_MESSAGE(FR_OK, unicard_utime("/cas.txt", fat_dt), "unicard_utime");
        struct tm tm_val;
        memset(&tm_val, 0, sizeof(tm_val));
        tm_val.tm_year = 2001 - 1900;
        tm_val.tm_mon = 5;
        tm_val.tm_mday = 15;
        tm_val.tm_hour = 12;
        tm_val.tm_min = 34;
        tm_val.tm_sec = 56;
        tm_val.tm_isdst = -1;
        GStatBuf st;
        TEST_ASSERT_EQUAL_INT(0, g_stat(f, &st));
        TEST_ASSERT_EQUAL_INT64_MESSAGE((int64_t) mktime(&tm_val), (int64_t) st.st_mtime, "the file time was set");
        g_free(f);

        uint32_t total = 0, free_sect = 0;
        TEST_ASSERT_EQUAL_INT_MESSAGE(FR_OK, unicard_get_volume_info(&total, &free_sect), "unicard_get_volume_info");
        TEST_ASSERT_TRUE(total > 0);

        unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
        g_free(sd);
    }
    unicard_set_sd_root_dirpath(saved_root);
    g_free(saved_root);
}


/**
 * @brief Import symbolů (.map, .noi, .sym, .lbl) a uložení .lbl s diakritikou v cestě.
 */
void test_symbols_import_and_save(void)
{
    sym_db_init();
    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        sym_db_clear();
        char *noi = in_dir("symboly-č.noi");
        char *map = in_dir("symboly-č.map");
        char *sym = in_dir("symboly-č.sym");
        char *lbl = in_dir("symboly-č.lbl");
        char *out = in_dir("uložené-ž.lbl");
        TEST_ASSERT_TRUE(g_file_set_contents(noi, "DEF noi_sym 0x1234\n", -1, NULL));
        TEST_ASSERT_TRUE(g_file_set_contents(map,
                                             "Area                       Addr        Size        Decimal Bytes (Attributes)\n"
                                             "     Value  Global           Global Defined In Module\n"
                                             "     -----  --------------------------------\n"
                                             "     00002345  map_sym\n", -1, NULL));
        TEST_ASSERT_TRUE(g_file_set_contents(sym, "sym_sym EQU $3456\n", -1, NULL));
        TEST_ASSERT_TRUE(g_file_set_contents(lbl, "4567  lbl_sym  0\n", -1, NULL));
        TEST_ASSERT_TRUE_MESSAGE(sym_db_load_noi(noi) >= 1, "sym_db_load_noi");
        TEST_ASSERT_TRUE_MESSAGE(sym_db_load_map(map) >= 0, "sym_db_load_map");
        TEST_ASSERT_TRUE_MESSAGE(sym_db_load_sym(sym) >= 1, "sym_db_load_sym");
        TEST_ASSERT_TRUE_MESSAGE(sym_db_load_lbl(lbl) >= 1, "sym_db_load_lbl");
        TEST_ASSERT_NOT_NULL(sym_db_lookup_by_name("noi_sym"));
        TEST_ASSERT_NOT_NULL(sym_db_lookup_by_name("sym_sym"));
        TEST_ASSERT_NOT_NULL(sym_db_lookup_by_name("lbl_sym"));
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, sym_db_save_lbl(out), "sym_db_save_lbl");
        TEST_ASSERT_TRUE(file_size(out) > 0);
        g_free(noi);
        g_free(map);
        g_free(sym);
        g_free(lbl);
        g_free(out);
    }
    sym_db_destroy();
}


/**
 * @brief Eventlog: export a import souboru s diakritikou v cestě.
 */
void test_eventlog_export_import(void)
{
    eventlog_init(EVENTLOG_DEFAULT_CAPACITY);
    g_eventlog_active = 0;
    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        eventlog_clear();
        eventlog_record(EVENTLOG_CAT_IORQ_OUT, 0x12, 0x4042, 0x000000CEu);
        char *path = in_dir("události-č.mzev");
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, eventlog_export_to_file(path), "eventlog_export_to_file");
        eventlog_clear();
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, eventlog_import_from_file(path), "eventlog_import_from_file");
        g_free(path);
    }
    eventlog_destroy();
}


/**
 * @brief Memory Heatmap: export (meta.json a soubory regionů) do adresáře s diakritikou.
 */
void test_mhmap_export(void)
{
    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        char *meta = in_dir(k ? "mapa-č-C.json" : "mapa-č.json");
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, mhmap_export(meta), "mhmap_export");
        TEST_ASSERT_TRUE(file_size(meta) > 0);
        g_free(meta);
    }
}


/**
 * @brief MemExt: načtení souboru do RAM (memext_request_load(), provede device_request_poll()).
 */
void test_memext_request_load(void)
{
    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        char *path = write_file("obsah-č.bin", 16, 1, 0x40);
        memset(&g_memext.RAM[0x100], 0xEE, 8);
        TEST_ASSERT_NOT_EQUAL_UINT32(0, memext_request_load(false, path, 0, 0x100, 8));
        device_request_poll();
        st_DEVICE_REQ_RESULT res;
        TEST_ASSERT_TRUE(device_request_take_result(&res));
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, res.rc, "memext_request_load read the file");
        TEST_ASSERT_EQUAL_HEX8(0x41, g_memext.RAM[0x101]);
        g_free(path);
    }
}


/**
 * @brief Tiskárna: capture soubor vznikne v aktuálním adresáři s diakritikou (jméno je relativní ASCII).
 */
void test_printer_capture_in_utf8_cwd(void)
{
    char *saved_cwd = g_get_current_dir();
    TEST_ASSERT_EQUAL_INT(0, g_chdir(s_dir));
    for (int k = 0; k < TEST_LOCALES; k++) {
        use_locale(k);
        memset(&g_printer, 0x00, sizeof(g_printer));
        printer_set_active(true);
        printer_pa_strobe_update(0, 0x41);
        printer_pa_strobe_update(1, 0x41);
        printer_pa_strobe_update(0, 0x41);
        TEST_ASSERT_NOT_NULL_MESSAGE(g_printer.fp, "the printer capture file was created");
        char *path = in_dir(g_printer.filename);
        printer_close_file();
        printer_set_active(false);
        TEST_ASSERT_EQUAL_INT(1, (int) file_size(path));
        g_remove(path);
        g_free(path);
    }
    TEST_ASSERT_EQUAL_INT(0, g_chdir(saved_cwd));
    g_free(saved_cwd);
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_baseui_tools_file_functions);
    RUN_TEST(test_user_rom_file);
    RUN_TEST(test_memext_flash_file);
    RUN_TEST(test_ide8_image);
    RUN_TEST(test_fdc_direct);
    RUN_TEST(test_qdisk_direct);
    RUN_TEST(test_unicard_sd_root);
    RUN_TEST(test_symbols_import_and_save);
    RUN_TEST(test_eventlog_export_import);
    RUN_TEST(test_mhmap_export);
    RUN_TEST(test_memext_request_load);
    RUN_TEST(test_printer_capture_in_utf8_cwd);
    int result = UNITY_END();

    mztest_teardown();
    return result;
}
