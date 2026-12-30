/**
 * @file test_qdisk_request.c
 * @brief Zásahy GUI do Quick Disku přes emu vlákno (qdisk_request.h).
 *
 * Menu Quick Disk, file chooser mountu a popup přepnutí úložiště dřív
 * měnily QD přímo z UI vlákna. Test ověřuje, že zásahy qdisk_request_*
 * stav QD změní až v device_request_poll() (emu vlákno), že se při
 * aktivním replay neprovedou a že neplatné argumenty se nezařadí:
 *  - způsob připojení, ochrana proti zápisu,
 *  - mount adresáře virtuálního QD a umount, pořadí jeho souborů,
 *  - vytvoření obrazu .MZQ a jeho mount, vytvoření obrazu daného druhu,
 *  - mount neexistujícího souboru .qdf vytvoří prázdnou stopu QDF (E4b),
 *  - uložení kopie obrazu (qdisk_request_save_as()),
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
#include "libs/qd/qd.h"
#include "libs/qd/qd_mzq.h"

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
 * @brief Mount neexistujícího souboru s příponou .qdf vytvoří prázdný QDF
 *        (QD_QDF_FILE_SIZE B) a vloží ho jako zapisovatelnou stopu.
 *
 * Do E4b mutanta qd-lib mount nový .qdf odmítal (návrat -2), protože
 * emulátor QDF zapisovat neuměl a nový obraz vznikal jako MZQ.
 */
void test_mount_new_qdf_creates_blank_track(void)
{
    char *img = g_build_filename(s_tmpdir, "new.qdf", NULL);
    g_remove(img);
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_IMAGE;
    qdisk_set_write_protected(0);

    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(img, 0));
    TEST_ASSERT_TRUE(g_file_test(img, G_FILE_TEST_IS_REGULAR));
    gchar *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(img, &data, &len, NULL));
    TEST_ASSERT_EQUAL_UINT((unsigned) QD_QDF_FILE_SIZE, (unsigned) len);
    TEST_ASSERT_EQUAL_INT(QD_FORMAT_QDF, qd_detect_format((const uint8_t*) data, (uint32_t) len));
    g_free(data);

    TEST_ASSERT_TRUE(g_qdisk.status & QDSTS_IMG_READY);
    TEST_ASSERT_TRUE(g_qdisk.track);
    TEST_ASSERT_EQUAL_UINT(QD_QDF_TRACK_SIZE, g_qdisk.track_len);
    TEST_ASSERT_EQUAL_INT(0, g_qdisk.readonly);
    TEST_ASSERT_EQUAL_STRING(img, g_qdisk.filename);

    qdisk_close();
    g_remove(img);
    g_free(img);
}


/**
 * @brief Vytvoření obrazu daného druhu a uložení kopie proběhnou až v poll;
 *        neplatný druh a formát se nezařadí.
 */
void test_create_kind_and_save_as_in_poll(void)
{
    char *img = g_build_filename(s_tmpdir, "kind.qdf", NULL);
    char *copy = g_build_filename(s_tmpdir, "kind-copy.mzq", NULL);
    g_remove(img);
    g_remove(copy);

    TEST_ASSERT_EQUAL_UINT32(0, qdisk_request_create_image_kind(img, (en_QDISK_NEW_IMAGE) 99));
    TEST_ASSERT_EQUAL_UINT32(0, qdisk_request_save_as(copy, QD_FORMAT_UNKNOWN));
    TEST_ASSERT_EQUAL_UINT32(0, qdisk_request_save_as("", QD_FORMAT_MZQ));

    qdisk_request_create_image_kind(img, QDISK_NEW_QDF_FORMATTED);
    TEST_ASSERT_FALSE(g_file_test(img, G_FILE_TEST_EXISTS));
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);
    TEST_ASSERT_TRUE(g_file_test(img, G_FILE_TEST_EXISTS));

    /* bez vloženého obrazu: zásah proběhne a vrátí NO_IMAGE */
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_IMAGE;
    qdisk_close();
    qdisk_request_save_as(copy, QD_FORMAT_MZQ);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(QDISK_SAVE_AS_NO_IMAGE, take_one().rc);

    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_image_keep_cfg(img, 0, NULL));
    TEST_ASSERT_TRUE(g_qdisk.status & QDSTS_IMG_READY);
    qdisk_request_save_as(copy, QD_FORMAT_MZQ);
    TEST_ASSERT_FALSE(g_file_test(copy, G_FILE_TEST_EXISTS));
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(QDISK_SAVE_AS_OK, take_one().rc);
    TEST_ASSERT_TRUE(g_file_test(copy, G_FILE_TEST_EXISTS));

    qdisk_close();
    g_remove(img);
    g_remove(copy);
    g_free(img);
    g_free(copy);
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


/** @brief Porovná seznam souborů virtuálního QD s očekávaným (jména oddělená mezerou). */
static void check_virt_list(const char *dir, const char *saved, const char *want)
{
    unsigned count = 99;
    char **names = qdisk_virt_list_files(dir, saved, &count);
    TEST_ASSERT_NOT_NULL(names);
    char *got = g_strjoinv(" ", names);
    TEST_ASSERT_EQUAL_STRING(want, got);
    TEST_ASSERT_EQUAL_UINT(g_strv_length(names), count);
    g_free(got);
    g_strfreev(names);
}


/**
 * @brief Soubory virtuálního QD jdou podle jména bez ohledu na velikost
 *        písmen, ne v pořadí, v jakém je vrátí systém; právě uložený je poslední.
 */
void test_virtual_files_sorted_by_name(void)
{
    static const char *const files[] = { "hra2.mzf", "ZX.MZF", "a_b.mzf", "hra10.mzf", "Abc.mzf",
                                         "\xC4\x8C" "aj.mzf", "\xC4\x8D" "ab.mzf", ".mzf", "x", "readme.txt" };
    char *dir = g_dir_make_tmp("qdisk_virt_XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    for (unsigned i = 0; i < G_N_ELEMENTS(files); i++)
    {
        char *p = g_build_filename(dir, files[i], NULL);
        TEST_ASSERT_TRUE(g_file_set_contents(p, "", 0, NULL));
        g_free(p);
    };
    char *sub = g_build_filename(dir, "dir.mzf", NULL);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir(sub, 0755));

    /* Podtržítko (5Fh) je za velkými písmeny, Č a č je totéž písmeno. */
    check_virt_list(dir, NULL, "Abc.mzf a_b.mzf hra10.mzf hra2.mzf ZX.MZF \xC4\x8D" "ab.mzf \xC4\x8C" "aj.mzf");
    check_virt_list(dir, "", "Abc.mzf a_b.mzf hra10.mzf hra2.mzf ZX.MZF \xC4\x8D" "ab.mzf \xC4\x8C" "aj.mzf");
    /* Uložený soubor na konec, i když systém nechal jinou velikost písmen. */
    check_virt_list(dir, "a_b.mzf", "Abc.mzf hra10.mzf hra2.mzf ZX.MZF \xC4\x8D" "ab.mzf \xC4\x8C" "aj.mzf a_b.mzf");
    check_virt_list(dir, "ABC.mzf", "a_b.mzf hra10.mzf hra2.mzf ZX.MZF \xC4\x8D" "ab.mzf \xC4\x8C" "aj.mzf Abc.mzf");
    check_virt_list(dir, "none.mzf", "Abc.mzf a_b.mzf hra10.mzf hra2.mzf ZX.MZF \xC4\x8D" "ab.mzf \xC4\x8C" "aj.mzf");

    /* Nad mezí 127 souborů zůstane uložený soubor v seznamu. */
    for (int i = 0; i < 130; i++)
    {
        char *n = g_strdup_printf("%s%cb%03d.mzf", dir, G_DIR_SEPARATOR, i);
        TEST_ASSERT_TRUE(g_file_set_contents(n, "", 0, NULL));
        g_free(n);
    };
    unsigned count = 0;
    char **names = qdisk_virt_list_files(dir, "ZX.MZF", &count);
    TEST_ASSERT_EQUAL_UINT(QDISK_VIRT_MAX_FILES, count);
    TEST_ASSERT_EQUAL_STRING("Abc.mzf", names[0]);
    TEST_ASSERT_EQUAL_STRING("b123.mzf", names[QDISK_VIRT_MAX_FILES - 2]);
    TEST_ASSERT_EQUAL_STRING("ZX.MZF", names[QDISK_VIRT_MAX_FILES - 1]);
    g_strfreev(names);

    g_free(sub);
    rmtree(dir);
    TEST_ASSERT_NULL(qdisk_virt_list_files(dir, NULL, &count));
    TEST_ASSERT_EQUAL_UINT(0, count);
    g_free(dir);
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


static void test_external_image_persistence(void)
{
    const en_QDISK_NEW_IMAGE kinds[] = {
        QDISK_NEW_QD_SHARP, QDISK_NEW_QD_HXC, QDISK_NEW_QD_FLASHFLOPPY
    };
    const mz_qd_image_format_t formats[] = {
        MZ_QD_IMAGE_FORMAT_SHARP_LOGICAL, MZ_QD_IMAGE_FORMAT_HXC, MZ_QD_IMAGE_FORMAT_FLASHFLOPPY
    };
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_IMAGE;
    qdisk_set_write_protected(0);
    for (size_t i = 0; i < G_N_ELEMENTS(kinds); ++i) {
        char *name = g_strdup_printf("external-%zu.qd", i);
        char *path = g_build_filename(s_tmpdir, name, NULL);
        char *bad = g_build_filename(s_tmpdir, "invalid.qd", NULL);
        g_free(name);
        TEST_ASSERT_TRUE(g_file_set_contents(bad, "bad", 3, NULL));
        TEST_ASSERT_NOT_EQUAL(0, qdisk_request_create_image_kind(path, kinds[i]));
        device_request_poll();
        TEST_ASSERT_EQUAL_INT(0, take_one().rc);
        if (formats[i] == MZ_QD_IMAGE_FORMAT_HXC) {
            gchar *container = NULL;
            gsize size = 0;
            TEST_ASSERT_TRUE(g_file_get_contents(path, &container, &size, NULL));
            TEST_ASSERT_TRUE(size > 40);
            container[8] = 1;
            TEST_ASSERT_TRUE(g_file_set_contents(path, container, (gssize)size, NULL));
            g_free(container);
        }
        TEST_ASSERT_NOT_EQUAL(0, qdisk_request_mount(path, 0));
        device_request_poll();
        TEST_ASSERT_EQUAL_INT(0, take_one().rc);
        TEST_ASSERT_EQUAL_INT(formats[i], g_qdisk.external_profile.format);
        TEST_ASSERT_FALSE(g_qdisk.readonly);

        TEST_ASSERT_NOT_EQUAL(0, qdisk_request_mount(bad, 0));
        device_request_poll();
        TEST_ASSERT_NOT_EQUAL(0, take_one().rc);
        TEST_ASSERT_EQUAL_INT(formats[i], g_qdisk.external_profile.format);

        /* Commit a logical disk with one file through the normal cached save path. */
        st_QD_WRITER writer;
        st_QD_IMAGE image;
        const uint8_t header[64] = { [0] = 1, [1] = 'A', [20] = 1 };
        const uint8_t body[] = { 0x5a };
        TEST_ASSERT_EQUAL_INT(QD_OK, qd_writer_begin(&writer, QD_FORMAT_MZQ, 0));
        qd_writer_count(&writer, QD_MARKER, 2);
        qd_writer_block(&writer, QD_MARKER, 0, header, sizeof(header));
        qd_writer_block(&writer, QD_MARKER, 5, body, sizeof(body));
        TEST_ASSERT_EQUAL_INT(QD_OK, qd_writer_finish(&writer, 0, &image));
        memset(g_qdisk.handler.spec.memspec.ptr, 0, g_qdisk.handler.spec.memspec.size);
        memcpy(g_qdisk.handler.spec.memspec.ptr, image.data, image.size);
        g_qdisk.handler.spec.memspec.updated = 1;
#ifdef MZ800EMU_TEST_HOOKS
        gchar *before = NULL;
        gchar *after = NULL;
        gsize before_size = 0;
        gsize after_size = 0;
        TEST_ASSERT_TRUE(g_file_get_contents(path, &before, &before_size, NULL));
        generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, 1);
        const int failed = qdisk_sync_drive();
        generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
        TEST_ASSERT_FALSE(failed);
        TEST_ASSERT_TRUE(qdisk_drive_has_unsaved_changes());
        TEST_ASSERT_TRUE(g_file_get_contents(path, &after, &after_size, NULL));
        TEST_ASSERT_EQUAL_UINT64(before_size, after_size);
        TEST_ASSERT_EQUAL_MEMORY(before, after, before_size);
        g_free(before);
        g_free(after);
#endif
        TEST_ASSERT_TRUE(qdisk_sync_drive());
        TEST_ASSERT_FALSE(g_qdisk.handler.spec.memspec.updated);

        qdisk_umount();
        TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(path, 0));
        TEST_ASSERT_EQUAL_INT(formats[i], g_qdisk.external_profile.format);
        TEST_ASSERT_EQUAL_MEMORY(image.data, g_qdisk.handler.spec.memspec.ptr, image.size);
        qdisk_set_write_protected(1);
        TEST_ASSERT_TRUE(g_qdisk.readonly);
        TEST_ASSERT_NOT_EQUAL(0, generic_driver_write(&g_qdisk.handler, 0, (void *)"X", 1));
        qdisk_set_write_protected(0);
        TEST_ASSERT_FALSE(g_qdisk.readonly);
        TEST_ASSERT_EQUAL_MEMORY(image.data, g_qdisk.handler.spec.memspec.ptr, image.size);
        qdisk_umount();
        qdisk_apply_storage_mode_switch("discard");
        TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(path, 0));
        TEST_ASSERT_EQUAL_INT(0, generic_driver_write(&g_qdisk.handler, 0, (void *)"X", 1));
        qdisk_umount();
        qdisk_apply_storage_mode_switch("cached");
        TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(path, 0));
        TEST_ASSERT_EQUAL_MEMORY(image.data, g_qdisk.handler.spec.memspec.ptr, image.size);
        qdisk_umount();
        qd_image_free(&image);
        if (formats[i] == MZ_QD_IMAGE_FORMAT_HXC) {
            gchar *container = NULL;
            gsize size = 0;
            TEST_ASSERT_TRUE(g_file_get_contents(path, &container, &size, NULL));
            TEST_ASSERT_TRUE(size > 40);
            TEST_ASSERT_EQUAL_HEX8(1, container[8]);
            g_free(container);
        }
        g_remove(path);
        g_remove(bad);
        g_free(path);
        g_free(bad);
    }
}

static void test_remount_validates_replacement_before_releasing_disk(void)
{
    char *old_path = g_build_filename(s_tmpdir, "remount-old.mzq", NULL);
    char *new_path = g_build_filename(s_tmpdir, "remount-new.qdf", NULL);
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_IMAGE;
    qdisk_set_write_protected(0);
    TEST_ASSERT_EQUAL_INT(0, qdisk_create_image_kind(old_path, QDISK_NEW_MZQ_BLANK));
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(old_path, 0));
    TEST_ASSERT_EQUAL_INT(0, generic_driver_write(&g_qdisk.handler, 0, (void *)"QD", 2));
    TEST_ASSERT_TRUE(qdisk_drive_has_unsaved_changes());

    /* A QDF signature without a track can be opened as a file, but cannot be mounted. */
    const uint8_t short_qdf[16] = "-QD format-";
    TEST_ASSERT_TRUE(g_file_set_contents(new_path, (const gchar *)short_qdf, sizeof(short_qdf), NULL));
    TEST_ASSERT_NOT_EQUAL(0, qdisk_request_mount(new_path, 0));
    device_request_poll();
    TEST_ASSERT_NOT_EQUAL(0, take_one().rc);
    TEST_ASSERT_EQUAL_STRING(old_path, g_qdisk.filename);
    TEST_ASSERT_TRUE(qdisk_drive_has_unsaved_changes());

    TEST_ASSERT_EQUAL_INT(0, qdisk_create_image_kind(new_path, QDISK_NEW_QDF_FORMATTED));
    TEST_ASSERT_NOT_EQUAL(0, qdisk_request_mount(new_path, 0));
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);
    TEST_ASSERT_EQUAL_STRING(new_path, g_qdisk.filename);
    TEST_ASSERT_TRUE(g_qdisk.track);

    gchar *saved = NULL;
    gsize size = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(old_path, &saved, &size, NULL));
    TEST_ASSERT_TRUE(size >= 2);
    TEST_ASSERT_EQUAL_MEMORY("QD", saved, 2);
    g_free(saved);
    qdisk_umount();
    g_remove(old_path);
    g_remove(new_path);
    g_free(old_path);
    g_free(new_path);
}

int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_tmpdir = g_dir_make_tmp("qdisk_request_XXXXXX", NULL);

    UNITY_BEGIN();
    RUN_TEST(test_external_image_persistence);
    RUN_TEST(test_remount_validates_replacement_before_releasing_disk);
    RUN_TEST(test_invalid_args_not_queued);
    RUN_TEST(test_wp_and_connection_in_poll);
    RUN_TEST(test_virtual_mount_umount_in_poll);
    RUN_TEST(test_create_image_in_poll);
    RUN_TEST(test_create_kind_and_save_as_in_poll);
    RUN_TEST(test_mount_new_qdf_creates_blank_track);
    RUN_TEST(test_switch_from_unicard_loader_inserts_cfg_image);
    RUN_TEST(test_switch_from_unicard_loader_to_virtual_keeps_cfg_path);
    RUN_TEST(test_unicard_disconnect_inserts_cfg_image);
    RUN_TEST(test_virtual_files_sorted_by_name);
    RUN_TEST(test_rejected_while_replay_active);
    int result = UNITY_END();

    g_rmdir(s_tmpdir);
    g_free(s_tmpdir);
    mztest_teardown();
    return result;
}
