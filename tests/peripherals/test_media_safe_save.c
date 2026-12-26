/**
 * @file test_media_safe_save.c
 * @brief Uložení obrazu FDD a Quick Disku přes obnovovací kopii (rc-save E2a).
 *
 * Mechanika v režimu CACHED se změnou v paměti; uložení jde stejnou cestou
 * jako z menu (zásah vysunutí, výměny, přepnutí režimu "Save and switch",
 * synchronizace) a selže vloženou chybou v zadané fázi
 * (generic_driver_test_save_fault()) nebo skutečně nezapisovatelným
 * souborem. Přejímka plánu (kromě ukončení, to je E2b a E2c):
 *
 *  - chyba kopie (zápis, flush, sync, close): zásah se odmítne, originál
 *    má původní délku i obsah, změna zůstane v paměti s příznakem změn,
 *    žádná kopie nezůstane;
 *  - kopie uspěje, originál selže (otevření, zápis uprostřed, flush, sync,
 *    close): zásah se odmítne, chyba nese cestu ke kopii, kopie je shodná
 *    bajt po bajtu s pamětí, navazující výměna obrazu se také odmítne;
 *  - další změna v paměti, opakování bez chyby: originál má nejnovější data
 *    a správnou délku, kopie zmizí; pevný odkaz na obraz čte totéž a je dál
 *    týž soubor;
 *  - výslovné zahození a zavření obrazu kopii nesmaže, jen ji zapomene;
 *  - výslovné uložení ("Save and switch" z DISCARD) jde touž cestou.
 *  - opravy po revizi: kopie vedle originálu nejde -> náhradní kopie
 *    v `<profil>/rescue` (při úspěchu zmizí, při chybě originálu zůstane
 *    a dialog ji ukáže); soubor obrazu smazaný za běhu se uložením
 *    vytvoří znovu.
 *  - soubor, který za běhu změnil jiný program, se bez souhlasu nepřepíše
 *    (úplná kopie vedle něj), se souhlasem ano; vlastní uložení ani oprava
 *    hlavičky DSK při vložení se za cizí změnu nepovažují.
 *
 * Fáze zkrácení originálu se tu neuplatní (obraz v paměti má délku souboru);
 * zkouší ji test generic_driver_safe_save.
 */

#include "mztest.h"

#include <string.h>
#include <errno.h>

#include <glib.h>
#include <glib/gstdio.h>

#ifdef G_OS_WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "emulator/emulator.h"
#include "device_request.h"
#include "replay.h"
#include "media_unsaved.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/qdisk/qdisk_request.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/fdc/fdc_request.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"
#include "libs/sdlapp/sdlapp_paths.h"
#include "main.h"                         /* g_sdlapp: adresář profilu testu */
#include "libs/sdlapp/sdlapp.h"

/** @brief Délka obrazu Quick Disku v testu (64 KiB). */
#define QD_LEN (64u * 1024u)
/** @brief Offset první změny. */
#define OFF1 4096u
/** @brief Offset druhé změny (po chybě, před opakováním). */
#define OFF2 4100u

/** @brief Dočasný adresář testu. */
static char *s_root = NULL;
/** @brief Adresář buňky (každá buňka vlastní, počítají se v něm soubory). */
static char *s_dir = NULL;
/** @brief Obraz buňky. */
static char *s_a = NULL;
/** @brief Druhý obraz buňky (výměna). */
static char *s_b = NULL;
/** @brief Pořadí buňky. */
static unsigned s_cell = 0;
/** @brief Uložené `connected` řadiče FDC0. */
static unsigned s_saved_fdc_connected;
/** @brief Adresář profilu buňky (cfg_dir aplikace; náhradní kopie jdou do jeho podadresáře rescue). */
static char *s_profile = NULL;
/** @brief Původní cfg_dir aplikace (obnoví se na konci testu). */
static char *s_saved_cfg_dir = NULL;

/** @brief Mechanika v buňce. */
typedef enum {
    DRV_QD = 0,     /**< Quick Disk MZ-1F11 (typ IMAGE). */
    DRV_FDD = 1     /**< FDD mechanika 0 řadiče FDC0. */
} en_DRV;


/* ------------------------------------------------------------------ */
/* Soubory                                                             */
/* ------------------------------------------------------------------ */

/** @brief Zapíše malý DSK (2 stopy, 16 x 256 B, výplň FFh) do souboru. */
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

/** @brief Vytvoří obraz pro mechaniku. */
static void make_image(en_DRV d, const char *path)
{
    if (d == DRV_QD) {
        guint8 *buf = g_malloc(QD_LEN);
        memset(buf, 0x42, QD_LEN);
        TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *) buf, QD_LEN, NULL));
        g_free(buf);
    } else {
        write_test_dsk(path);
    }
}

/** @brief Obsah souboru (g_free). */
static gchar *read_all(const char *path, gsize *len)
{
    gchar *data = NULL;
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, len, NULL), path);
    return data;
}

/** @brief Ověří obsah souboru (délka i bajty). */
static void check_same(const char *path, const void *ref, gsize len, const char *what)
{
    gsize got = 0;
    gchar *data = read_all(path, &got);
    char msg[256];
    snprintf(msg, sizeof(msg), "%s: length", what);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(len, got, msg);
    snprintf(msg, sizeof(msg), "%s: content", what);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(ref, data, len, msg);
    g_free(data);
}

/** @brief Počet souborů v adresáři buňky. */
static int dir_count(void)
{
    GDir *dd = g_dir_open(s_dir, 0, NULL);
    TEST_ASSERT_NOT_NULL(dd);
    int n = 0;
    while (g_dir_read_name(dd)) n++;
    g_dir_close(dd);
    return n;
}

/** @brief Soubor jen pro čtení (1) nebo zapisovatelný (0). */
static void set_readonly_attr(const char *path, int ro)
{
    TEST_ASSERT_EQUAL_INT(0, g_chmod(path, ro ? 0444 : 0666));
}


/* ------------------------------------------------------------------ */
/* Mechaniky                                                           */
/* ------------------------------------------------------------------ */

/** @brief Handler mechaniky. */
static st_HANDLER *drv_handler(en_DRV d)
{
    return (d == DRV_QD) ? &g_qdisk.handler : &g_fdc[FDC0].drive[0].handler;
}

/** @brief Vloží soubor do mechaniky v režimu @p mode, bez ochrany. */
static void drv_insert(en_DRV d, const char *path, const char *mode)
{
    if (d == DRV_QD) {
        QDISK_SET_CONNECTED();
        QDISK_SET_TYPE_IMAGE();
        qdisk_set_write_protected(0);
        qdisk_apply_storage_mode_switch(mode);
        (void) qdisk_mount_path(path, 0);
        TEST_ASSERT_TRUE(g_qdisk.handler_valid);
    } else {
        fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, mode);
        fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
        fdc_mount_dskfile(&g_fdc[FDC0], 0, (char *) path);
        TEST_ASSERT_TRUE(g_fdc[FDC0].drive[0].mounted);
    }
    TEST_ASSERT_EQUAL_INT(HANDLER_TYPE_MEMORY, drv_handler(d)->type);
}

/** @brief Je v mechanice obraz? */
static int drv_mounted(en_DRV d)
{
    return (d == DRV_QD) ? (g_qdisk.handler_valid ? 1 : 0) : (g_fdc[FDC0].drive[0].mounted ? 1 : 0);
}

/** @brief Zápis emulovaného řadiče na offset. */
static void drv_write(en_DRV d, uint32_t off, guint8 v)
{
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(drv_handler(d), off, &v, 1));
}

/** @brief Má mechanika změny v paměti (příznak `updated`)? */
static int drv_dirty(en_DRV d)
{
    return drv_handler(d)->spec.memspec.updated ? 1 : 0;
}

/** @brief Cesta k obnovovací kopii mechaniky (NULL = žádná). */
static const char *drv_rescue(en_DRV d)
{
    return (d == DRV_QD) ? qdisk_rescue_path() : fdc_drive_rescue_path(&g_fdc[FDC0], 0);
}

/** @brief Médium mechaniky pro záznam selhání. */
static en_MEDIA_UNSAVED_KIND drv_kind(en_DRV d)
{
    return (d == DRV_QD) ? MEDIA_UNSAVED_KIND_QD : MEDIA_UNSAVED_KIND_FDD;
}

/** @brief Provede čekající zásahy a vrátí rc posledního. */
static int poll_last_rc(void)
{
    device_request_poll();
    st_DEVICE_REQ_RESULT res, last;
    memset(&last, 0, sizeof(last));
    bool any = false;
    while (device_request_take_result(&res)) { last = res; any = true; }
    TEST_ASSERT_TRUE(any);
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_DONE, last.status);
    return last.rc;
}

/** @brief Vysunutí jako volba Eject v menu (zásah); vrací rc. */
static int drv_eject_menu(en_DRV d)
{
    if (d == DRV_QD) qdisk_request_umount();
    else fdc_request_umount(FDC0, 0);
    return poll_last_rc();
}

/** @brief Výměna obrazu jako volba Open v menu (zásah); vrací rc. */
static int drv_insert_menu(en_DRV d, const char *path)
{
    if (d == DRV_QD) qdisk_request_mount(path, 0);
    else fdc_request_mount(FDC0, 0, path);
    return poll_last_rc();
}

/** @brief Přepnutí režimu úložiště (zásah, i "Save and switch"); vrací rc. */
static int drv_set_mode(en_DRV d, const char *mode, int save_first)
{
    if (d == DRV_QD) qdisk_request_set_storage_mode(mode, save_first ? true : false);
    else fdc_request_set_storage_mode(FDC0, 0, mode, save_first ? true : false);
    return poll_last_rc();
}

/** @brief Vyzvedne odmítnutí pro dialog a vrátí ho (ověří médium a soubor). */
static void take_unsaved(en_DRV d, st_DEVICE_REQ_UNSAVED *u)
{
    TEST_ASSERT_TRUE_MESSAGE(device_request_take_unsaved(u), "the refusal is recorded for the dialog");
    TEST_ASSERT_TRUE(u->error.valid);
    TEST_ASSERT_EQUAL_INT(drv_kind(d), u->error.kind);
    gchar *base = g_path_get_basename(s_a);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(u->error.path, base), "the file of the medium");
    g_free(base);
}

/** @brief Vysune obraz bez zásahu (úklid). */
static void drv_eject(en_DRV d)
{
    if (d == DRV_QD) {
        if (g_qdisk.connected) qdisk_umount();
    } else {
        fdc_umount(&g_fdc[FDC0], 0);
    }
}


/* ------------------------------------------------------------------ */
/* Scénáře                                                             */
/* ------------------------------------------------------------------ */

/**
 * @brief Chyba kopie ve fázi @p phase: vysunutí se odmítne, originál ani adresář se nezmění.
 */
static void s_rescue_fault(en_DRV d, en_GENERIC_DRIVER_SAVE_PHASE phase)
{
    make_image(d, s_a);
    gsize olen = 0;
    gchar *orig = read_all(s_a, &olen);
    drv_insert(d, s_a, "cached");
    drv_write(d, OFF1, 0x6A);
    int files = dir_count();

    generic_driver_test_save_fault(phase, -1);
    TEST_ASSERT_TRUE_MESSAGE(drv_eject_menu(d) < 0, "the eject is refused");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(d, &u);
    TEST_ASSERT_NULL_MESSAGE(strstr(u.error.reason, ".rescue-"), u.error.reason);
    TEST_ASSERT_TRUE(drv_mounted(d));
    TEST_ASSERT_TRUE_MESSAGE(drv_dirty(d), "the medium is still changed in memory");
    TEST_ASSERT_EQUAL_HEX8(0x6A, drv_handler(d)->spec.memspec.ptr[OFF1]);
    TEST_ASSERT_NULL_MESSAGE(drv_rescue(d), "no rescue copy");
    TEST_ASSERT_EQUAL_INT_MESSAGE(files, dir_count(), "no file is left behind");
    check_same(s_a, orig, olen, "the original keeps its length and content");

    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_eject_menu(d), "eject after the fault is gone");
    gsize nlen = 0;
    gchar *now = read_all(s_a, &nlen);
    TEST_ASSERT_EQUAL_size_t(olen, nlen);
    TEST_ASSERT_EQUAL_HEX8(0x6A, (guint8) now[OFF1]);
    TEST_ASSERT_EQUAL_INT(files, dir_count());
    g_free(now);
    g_free(orig);
}

/**
 * @brief Chyba originálu ve fázi @p phase: kopie = paměť, výměna odmítnuta, opakování uloží nejnovější data.
 */
static void s_orig_fault(en_DRV d, en_GENERIC_DRIVER_SAVE_PHASE phase)
{
    make_image(d, s_a);
    make_image(d, s_b);
    gsize olen = 0;
    gchar *orig = read_all(s_a, &olen);
    drv_insert(d, s_a, "cached");
    drv_write(d, OFF1, 0x6A);
    const size_t len = drv_handler(d)->spec.memspec.size;
    TEST_ASSERT_EQUAL_size_t(olen, len);
    int files = dir_count();

    generic_driver_test_save_fault(phase, -1);
    TEST_ASSERT_TRUE_MESSAGE(drv_eject_menu(d) < 0, "the eject is refused");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(d, &u);
    const char *rescue = drv_rescue(d);
    TEST_ASSERT_NOT_NULL_MESSAGE(rescue, "a rescue copy is kept");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(u.error.reason, rescue), u.error.reason);
    check_same(rescue, drv_handler(d)->spec.memspec.ptr, len, "the rescue copy equals the memory image");
    TEST_ASSERT_EQUAL_INT(files + 1, dir_count());
    char *kept = g_strdup(rescue);
    if (phase == GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN) check_same(s_a, orig, olen, "ORIG_OPEN: the original is untouched");

    /* navazující výměna obrazu se také odmítne; kopie se použije znovu */
    TEST_ASSERT_TRUE_MESSAGE(drv_insert_menu(d, s_b) < 0, "replacing the image is refused");
    take_unsaved(d, &u);
    TEST_ASSERT_TRUE(drv_mounted(d));
    TEST_ASSERT_TRUE(drv_dirty(d));
    TEST_ASSERT_EQUAL_STRING_MESSAGE(kept, drv_rescue(d), "the same copy is reused");
    TEST_ASSERT_EQUAL_INT(files + 1, dir_count());

    /* uvolnění místa, další změna, opakování */
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    drv_write(d, OFF2, 0x7B);
    guint8 *img = g_memdup2(drv_handler(d)->spec.memspec.ptr, len);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_eject_menu(d), "eject after the fault is gone");
    TEST_ASSERT_FALSE(drv_mounted(d));
    check_same(s_a, img, len, "the original has the newest data and length");
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(kept, G_FILE_TEST_EXISTS), "the rescue copy is removed");
    TEST_ASSERT_EQUAL_INT(files, dir_count());
    g_free(img);
    g_free(kept);
    g_free(orig);
}

/** @brief Definuje buňku chyby fáze pro obě mechaniky. */
#define PHASE_CELLS(kind, name, phase) \
    void test_##kind##_##name##_qd(void) { s_##kind##_fault(DRV_QD, phase); } \
    void test_##kind##_##name##_fdd(void) { s_##kind##_fault(DRV_FDD, phase); }

PHASE_CELLS(rescue, write, GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE)
PHASE_CELLS(rescue, flush, GENERIC_DRIVER_SAVE_PHASE_RESCUE_FLUSH)
PHASE_CELLS(rescue, sync, GENERIC_DRIVER_SAVE_PHASE_RESCUE_SYNC)
PHASE_CELLS(rescue, close, GENERIC_DRIVER_SAVE_PHASE_RESCUE_CLOSE)
PHASE_CELLS(orig, open, GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN)
PHASE_CELLS(orig, write, GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE)
PHASE_CELLS(orig, flush, GENERIC_DRIVER_SAVE_PHASE_ORIG_FLUSH)
PHASE_CELLS(orig, sync, GENERIC_DRIVER_SAVE_PHASE_ORIG_SYNC)
PHASE_CELLS(orig, close, GENERIC_DRIVER_SAVE_PHASE_ORIG_CLOSE)


/** @brief Vytvoří pevný odkaz @p link na @p target; 1 = vytvořen. */
static int make_hardlink(const char *target, const char *link_path)
{
#ifdef G_OS_WIN32
    gunichar2 *wt = g_utf8_to_utf16(target, -1, NULL, NULL, NULL);
    gunichar2 *wl = g_utf8_to_utf16(link_path, -1, NULL, NULL, NULL);
    BOOL ok = CreateHardLinkW((LPCWSTR) wl, (LPCWSTR) wt, NULL);
    g_free(wt);
    g_free(wl);
    return ok ? 1 : 0;
#else
    return (link(target, link_path) == 0) ? 1 : 0;
#endif
}

/** @brief Identita souboru (svazek a index, jinde zařízení a inode); 1 = zjištěno. */
static int file_identity(const char *path, guint64 *vol, guint64 *idx)
{
#ifdef G_OS_WIN32
    gunichar2 *w = g_utf8_to_utf16(path, -1, NULL, NULL, NULL);
    HANDLE hf = CreateFileW((LPCWSTR) w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    g_free(w);
    if (hf == INVALID_HANDLE_VALUE) return 0;
    BY_HANDLE_FILE_INFORMATION fi;
    BOOL ok = GetFileInformationByHandle(hf, &fi);
    CloseHandle(hf);
    if (!ok) return 0;
    *vol = fi.dwVolumeSerialNumber;
    *idx = ((guint64) fi.nFileIndexHigh << 32) | fi.nFileIndexLow;
    return 1;
#else
    GStatBuf st;
    if (g_stat(path, &st) != 0) return 0;
    *vol = (guint64) st.st_dev;
    *idx = (guint64) st.st_ino;
    return 1;
#endif
}

/**
 * @brief Pevný odkaz: chyba uprostřed zápisu, další změna, opakování; obě jména čtou totéž a jsou týž soubor.
 */
static void s_hardlink(en_DRV d)
{
    make_image(d, s_a);
    char *other = g_build_filename(s_dir, (d == DRV_QD) ? "a-link.mzq" : "a-link.dsk", NULL);
    if (!make_hardlink(s_a, other)) {
        g_free(other);
        TEST_IGNORE_MESSAGE("hard links are not supported here");
    }
    guint64 v0 = 0, i0 = 0, v1 = 0, i1 = 0;
    TEST_ASSERT_TRUE(file_identity(s_a, &v0, &i0));
    drv_insert(d, s_a, "cached");
    const size_t len = drv_handler(d)->spec.memspec.size;
    drv_write(d, OFF1, 0x6A);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, 1);
    TEST_ASSERT_TRUE(drv_eject_menu(d) < 0);
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(d, &u);
    drv_write(d, OFF2, 0x7B);
    guint8 *img = g_memdup2(drv_handler(d)->spec.memspec.ptr, len);
    TEST_ASSERT_EQUAL_INT(0, drv_eject_menu(d));
    check_same(s_a, img, len, "first name");
    check_same(other, img, len, "second name (hard link)");
    TEST_ASSERT_TRUE(file_identity(s_a, &v1, &i1));
    TEST_ASSERT_TRUE_MESSAGE(v0 == v1 && i0 == i1, "the first name is still the same file");
    TEST_ASSERT_TRUE(file_identity(other, &v1, &i1));
    TEST_ASSERT_TRUE_MESSAGE(v0 == v1 && i0 == i1, "the second name is still the same file");
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, dir_count(), "no rescue copy is left");
    g_free(img);
    g_free(other);
}

void test_hardlink_qd(void) { s_hardlink(DRV_QD); }
void test_hardlink_fdd(void) { s_hardlink(DRV_FDD); }

/**
 * @brief Skutečně nezapisovatelný soubor (atribut jen pro čtení): kopie zůstane, po zpřístupnění vysunutí uloží.
 */
static void s_readonly_file(en_DRV d)
{
    make_image(d, s_a);
    gsize olen = 0;
    gchar *orig = read_all(s_a, &olen);
    drv_insert(d, s_a, "cached");
    drv_write(d, OFF1, 0x6A);
    set_readonly_attr(s_a, 1);
    int rc = drv_eject_menu(d);
    set_readonly_attr(s_a, 0);
#ifndef G_OS_WIN32
    if (rc == 0) {
        g_free(orig);
        TEST_IGNORE_MESSAGE("the read-only attribute does not stop writing here (root)");
    }
#endif
    TEST_ASSERT_TRUE(rc < 0);
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(d, &u);
    const char *rescue = drv_rescue(d);
    TEST_ASSERT_NOT_NULL(rescue);
    check_same(rescue, drv_handler(d)->spec.memspec.ptr, olen, "the rescue copy equals the memory image");
    check_same(s_a, orig, olen, "the read-only original is unchanged");
    char *kept = g_strdup(rescue);
    TEST_ASSERT_EQUAL_INT(0, drv_eject_menu(d));
    TEST_ASSERT_FALSE(g_file_test(kept, G_FILE_TEST_EXISTS));
    gsize nlen = 0;
    gchar *now = read_all(s_a, &nlen);
    TEST_ASSERT_EQUAL_size_t(olen, nlen);
    TEST_ASSERT_EQUAL_HEX8(0x6A, (guint8) now[OFF1]);
    g_free(now);
    g_free(kept);
    g_free(orig);
}

void test_readonly_file_qd(void) { s_readonly_file(DRV_QD); }
void test_readonly_file_fdd(void) { s_readonly_file(DRV_FDD); }

/**
 * @brief Výslovné zahození po chybě originálu: obraz se vysune, kopie zůstane na disku a mechanika ji zapomene.
 */
static void s_discard_keeps_copy(en_DRV d)
{
    make_image(d, s_a);
    drv_insert(d, s_a, "cached");
    drv_write(d, OFF1, 0x6A);
    const size_t len = drv_handler(d)->spec.memspec.size;
    guint8 *img = g_memdup2(drv_handler(d)->spec.memspec.ptr, len);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    TEST_ASSERT_TRUE(drv_eject_menu(d) < 0);
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(d, &u);
    char *kept = g_strdup(drv_rescue(d));
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, poll_last_rc(), "eject without saving");
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    TEST_ASSERT_FALSE(drv_mounted(d));
    TEST_ASSERT_NULL_MESSAGE(drv_rescue(d), "the drive forgets the copy");
    check_same(kept, img, len, "the rescue copy stays on disk");
    g_free(kept);
    g_free(img);
}

void test_discard_keeps_copy_qd(void) { s_discard_keeps_copy(DRV_QD); }
void test_discard_keeps_copy_fdd(void) { s_discard_keeps_copy(DRV_FDD); }

/**
 * @brief Výslovné uložení ("Save and switch" z DISCARD do CACHED) jde touž bezpečnou cestou.
 */
static void s_force_save(en_DRV d)
{
    make_image(d, s_a);
    gsize olen = 0;
    gchar *orig = read_all(s_a, &olen);
    drv_insert(d, s_a, "discard");
    drv_write(d, OFF1, 0x6A);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE, -1); /* i náhradní kopie */
    TEST_ASSERT_TRUE_MESSAGE(drv_set_mode(d, "cached", 1) < 0, "save and switch is refused (copy fault)");
    check_same(s_a, orig, olen, "the original is untouched");
    TEST_ASSERT_NULL(drv_rescue(d));
    st_MEDIA_UNSAVED_ERROR e;
    TEST_ASSERT_TRUE_MESSAGE(media_unsaved_last(&e), "the failure is noted");
    TEST_ASSERT_EQUAL_INT(drv_kind(d), e.kind);

    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_FLUSH, 1);
    TEST_ASSERT_TRUE_MESSAGE(drv_set_mode(d, "cached", 1) < 0, "save and switch is refused (original fault)");
    const char *rescue = drv_rescue(d);
    TEST_ASSERT_NOT_NULL(rescue);
    TEST_ASSERT_TRUE(media_unsaved_last(&e));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(e.reason, rescue), e.reason);
    check_same(rescue, drv_handler(d)->spec.memspec.ptr, olen, "the rescue copy equals the memory image");
    char *kept = g_strdup(rescue);

    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_set_mode(d, "cached", 1), "save and switch");
    TEST_ASSERT_FALSE(g_file_test(kept, G_FILE_TEST_EXISTS));
    gsize nlen = 0;
    gchar *now = read_all(s_a, &nlen);
    TEST_ASSERT_EQUAL_size_t(olen, nlen);
    TEST_ASSERT_EQUAL_HEX8(0x6A, (guint8) now[OFF1]);
    g_free(now);
    g_free(kept);
    g_free(orig);
}

void test_force_save_qd(void) { s_force_save(DRV_QD); }
void test_force_save_fdd(void) { s_force_save(DRV_FDD); }


/** @brief Náhradní adresář kopií buňky: `<profil>/rescue` (g_free). */
static char *profile_rescue_dir(void)
{
    return g_build_filename(s_profile, MEDIA_UNSAVED_RESCUE_SUBDIR, NULL);
}

/** @brief Počet položek v adresáři (neexistující = 0). */
static int count_in(const char *dir)
{
    GDir *dd = g_dir_open(dir, 0, NULL);
    if (!dd) return 0;
    int n = 0;
    while (g_dir_read_name(dd)) n++;
    g_dir_close(dd);
    return n;
}

/**
 * @brief Kopie vedle originálu selže jednou: uloží se přes náhradní kopii v profilu, nic nezůstane.
 */
static void s_fallback_ok(en_DRV d)
{
    make_image(d, s_a);
    drv_insert(d, s_a, "cached");
    drv_write(d, OFF1, 0x6A);
    const size_t len = drv_handler(d)->spec.memspec.size;
    guint8 *img = g_memdup2(drv_handler(d)->spec.memspec.ptr, len);
    int files = dir_count();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_eject_menu(d), "the eject saves through the fallback copy");
    check_same(s_a, img, len, "the original has the memory image");
    char *fb = profile_rescue_dir();
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(fb, G_FILE_TEST_IS_DIR), "the profile rescue directory exists");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, count_in(fb), "no copy is left in the profile");
    TEST_ASSERT_EQUAL_INT(files, dir_count());
    g_free(fb);
    g_free(img);
}

void test_fallback_ok_qd(void) { s_fallback_ok(DRV_QD); }
void test_fallback_ok_fdd(void) { s_fallback_ok(DRV_FDD); }

/**
 * @brief Kopie vedle originálu nejde a originál je jen pro čtení: úplná kopie zůstane v profilu,
 *        dialog ji ukáže, po zpřístupnění vysunutí uloží a kopii smaže.
 */
static void s_fallback_kept(en_DRV d)
{
    make_image(d, s_a);
    gsize olen = 0;
    gchar *orig = read_all(s_a, &olen);
    drv_insert(d, s_a, "cached");
    drv_write(d, OFF1, 0x6A);
    int files = dir_count();
    set_readonly_attr(s_a, 1);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE, 1);
    int rc = drv_eject_menu(d);
    set_readonly_attr(s_a, 0);
#ifndef G_OS_WIN32
    if (rc == 0) {
        g_free(orig);
        TEST_IGNORE_MESSAGE("the read-only attribute does not stop writing here (root)");
    }
#endif
    TEST_ASSERT_TRUE(rc < 0);
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(d, &u);
    const char *rescue = drv_rescue(d);
    TEST_ASSERT_NOT_NULL(rescue);
    char *fb = profile_rescue_dir();
    char *dir = g_path_get_dirname(rescue);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(fb, dir, "the rescue copy is in the profile");
    g_free(dir);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(u.error.reason, rescue), u.error.reason);
    check_same(rescue, drv_handler(d)->spec.memspec.ptr, olen, "the profile copy equals the memory image");
    check_same(s_a, orig, olen, "the read-only original is unchanged");
    TEST_ASSERT_EQUAL_INT_MESSAGE(files, dir_count(), "no copy next to the original");
    char *kept = g_strdup(rescue);
    TEST_ASSERT_EQUAL_INT(0, drv_eject_menu(d));
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(kept, G_FILE_TEST_EXISTS), "the profile copy is removed");
    TEST_ASSERT_EQUAL_INT(0, count_in(fb));
    gsize nlen = 0;
    gchar *now = read_all(s_a, &nlen);
    TEST_ASSERT_EQUAL_size_t(olen, nlen);
    TEST_ASSERT_EQUAL_HEX8(0x6A, (guint8) now[OFF1]);
    g_free(now);
    g_free(kept);
    g_free(fb);
    g_free(orig);
}

void test_fallback_kept_qd(void) { s_fallback_kept(DRV_QD); }
void test_fallback_kept_fdd(void) { s_fallback_kept(DRV_FDD); }

/**
 * @brief Soubor obrazu smazaný za běhu: vysunutí ho vytvoří znovu s obsahem paměti (jak slibuje kontrola cíle).
 */
static void s_deleted_original(en_DRV d)
{
    make_image(d, s_a);
    drv_insert(d, s_a, "cached");
    drv_write(d, OFF1, 0x6A);
    const size_t len = drv_handler(d)->spec.memspec.size;
    guint8 *img = g_memdup2(drv_handler(d)->spec.memspec.ptr, len);
    TEST_ASSERT_EQUAL_INT(0, g_remove(s_a));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_eject_menu(d), "the eject saves the deleted image");
    TEST_ASSERT_FALSE(drv_mounted(d));
    check_same(s_a, img, len, "the recreated image file");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dir_count(), "only the image file, no copy");
    g_free(img);
}

void test_deleted_original_qd(void) { s_deleted_original(DRV_QD); }
void test_deleted_original_fdd(void) { s_deleted_original(DRV_FDD); }

/** @brief Jiný program přepíše v souboru jeden bajt (délka zůstane). */
static void foreign_write(const char *path, gsize off, guint8 v)
{
    gsize len = 0;
    gchar *data = read_all(path, &len);
    TEST_ASSERT_TRUE(off < len);
    data[off] = (gchar) v;
    FILE *f = g_fopen(path, "r+b");
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL_size_t(len, fwrite(data, 1, len, f));
    TEST_ASSERT_EQUAL_INT(0, fclose(f));
    g_free(data);
}

/**
 * @brief Soubor změněný jiným programem: vysunutí se odmítne, soubor zůstane, kopie je úplná; souhlas ho přepíše.
 */
static void s_file_changed(en_DRV d)
{
    make_image(d, s_a);
    drv_insert(d, s_a, "cached");
    drv_write(d, OFF1, 0x6A);
    const size_t len = drv_handler(d)->spec.memspec.size;
    foreign_write(s_a, OFF2, 0x11);
    gsize flen = 0;
    gchar *foreign = read_all(s_a, &flen);

    TEST_ASSERT_TRUE_MESSAGE(drv_eject_menu(d) < 0, "the eject is refused");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(d, &u);
    TEST_ASSERT_TRUE_MESSAGE(u.error.file_changed, "the dialog may offer overwriting");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(u.error.reason, "changed on the disk"), u.error.reason);
    TEST_ASSERT_TRUE(drv_mounted(d));
    TEST_ASSERT_TRUE(drv_dirty(d));
    check_same(s_a, foreign, flen, "the file keeps the changes of the other program");
    const char *rescue = drv_rescue(d);
    TEST_ASSERT_NOT_NULL_MESSAGE(rescue, "a complete copy exists");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(u.error.reason, rescue), u.error.reason);
    check_same(rescue, drv_handler(d)->spec.memspec.ptr, len, "the copy equals the memory image");
    char *kept = g_strdup(rescue);

    /* opakování bez souhlasu dopadne stejně */
    TEST_ASSERT_TRUE(drv_eject_menu(d) < 0);
    take_unsaved(d, &u);
    TEST_ASSERT_TRUE(u.error.file_changed);

    /* souhlas s přepsáním: uloží se a kopie zmizí */
    guint8 *img = g_memdup2(drv_handler(d)->spec.memspec.ptr, len);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_overwrite(&u));
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    TEST_ASSERT_FALSE(drv_mounted(d));
    check_same(s_a, img, len, "the file after the overwrite");
    TEST_ASSERT_FALSE(g_file_test(kept, G_FILE_TEST_EXISTS));
    TEST_ASSERT_FALSE_MESSAGE(media_unsaved_overwrite_allowed(drv_kind(d), 0), "the consent ends with the request");
    g_free(img);
    g_free(kept);
    g_free(foreign);
}

void test_file_changed_qd(void) { s_file_changed(DRV_QD); }
void test_file_changed_fdd(void) { s_file_changed(DRV_FDD); }

/** @brief Vlastní uložení není cizí změna; cizí změna po něm se pozná a jiné selhání přepsání nenabízí. */
static void s_file_changed_after_save(en_DRV d)
{
    make_image(d, s_a);
    drv_insert(d, s_a, "cached");
    for (guint8 v = 1; v < 4; v++) {
        drv_write(d, OFF1, v);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_set_mode(d, "discard", 1), "save and switch");
        TEST_ASSERT_EQUAL_INT(0, drv_set_mode(d, "cached", 0));
        TEST_ASSERT_TRUE(drv_mounted(d));
    }
    drv_write(d, OFF1, 0x6A);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    TEST_ASSERT_TRUE(drv_eject_menu(d) < 0);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(d, &u);
    TEST_ASSERT_FALSE(u.error.file_changed);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, device_request_submit_overwrite(&u), "nothing to overwrite");

    foreign_write(s_a, OFF2, 0x11);
    TEST_ASSERT_TRUE(drv_eject_menu(d) < 0);
    take_unsaved(d, &u);
    TEST_ASSERT_TRUE(u.error.file_changed);
    /* zahození: cizí obsah zůstane */
    gsize flen = 0;
    gchar *foreign = read_all(s_a, &flen);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u));
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    TEST_ASSERT_FALSE(drv_mounted(d));
    check_same(s_a, foreign, flen, "the file after the discard");
    g_free(foreign);
}

void test_file_changed_after_save_qd(void) { s_file_changed_after_save(DRV_QD); }
void test_file_changed_after_save_fdd(void) { s_file_changed_after_save(DRV_FDD); }

/** @brief Souhlas patří jednomu vložení: po výměně média zásah neproběhne. */
static void s_file_changed_stale(en_DRV d)
{
    make_image(d, s_a);
    drv_insert(d, s_a, "cached");
    drv_write(d, OFF1, 0x6A);
    foreign_write(s_a, OFF2, 0x11);
    TEST_ASSERT_TRUE(drv_eject_menu(d) < 0);
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(d, &u);
    media_unsaved_generation_bump(drv_kind(d), 0);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_overwrite(&u));
    device_request_poll();
    st_DEVICE_REQ_RESULT res;
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_REJECTED_MEDIA_CHANGED, res.status);
    TEST_ASSERT_TRUE(drv_mounted(d));
}

void test_file_changed_stale_qd(void) { s_file_changed_stale(DRV_QD); }
void test_file_changed_stale_fdd(void) { s_file_changed_stale(DRV_FDD); }

/** @brief Opravu hlavičky DSK při vložení dělá emulátor: uložení se neodmítne. */
void test_file_changed_not_by_header_repair(void)
{
    make_image(DRV_FDD, s_a);
    foreign_write(s_a, 0x34, 2); /* chybná velikost první stopy v hlavičce (skutečná je 11h) */
    drv_insert(DRV_FDD, s_a, "cached");
    TEST_ASSERT_TRUE_MESSAGE(drv_dirty(DRV_FDD), "the header was repaired in memory");
    TEST_ASSERT_EQUAL_INT(0, drv_eject_menu(DRV_FDD));
    gsize len = 0;
    gchar *now = read_all(s_a, &len);
    TEST_ASSERT_EQUAL_HEX8(0x11, (guint8) now[0x34]);
    g_free(now);
}


/* ------------------------------------------------------------------ */
/* Kostra                                                              */
/* ------------------------------------------------------------------ */

/** @brief Mechaniky prázdné, volby výchozí. */
static void media_reset(void)
{
    if (g_qdisk.connected) qdisk_umount();
    qdisk_set_write_protected(0);
    qdisk_apply_storage_mode_switch("cached");
    fdc_umount(&g_fdc[FDC0], 0);
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
}

/** @brief Před buňkou: vlastní adresář, mechaniky prázdné, vložení chyby vypnuté. */
void setUp(void)
{
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
    s_saved_fdc_connected = g_fdc[FDC0].connected;
    g_fdc[FDC0].connected = FDC_CONNECTED;
    media_reset();
    s_cell++;
    char name[32];
    snprintf(name, sizeof(name), "c%03u", s_cell);
    g_free(s_dir);
    s_dir = g_build_filename(s_root, name, NULL);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(s_dir, 0755));
    g_free(s_a);
    g_free(s_b);
    /* profil buňky mimo její adresář: náhradní kopie nesmí jít do build/ */
    snprintf(name, sizeof(name), "p%03u", s_cell);
    g_free(s_profile);
    s_profile = g_build_filename(s_root, name, NULL);
    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = g_strdup(s_profile);
    s_a = g_build_filename(s_dir, "a.img", NULL);
    s_b = g_build_filename(s_dir, "b.img", NULL);
}

/** @brief Po buňce: vložení chyby vypnuté, mechaniky prázdné. */
void tearDown(void)
{
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    g_chmod(s_a, 0666);
    drv_eject(DRV_QD);
    drv_eject(DRV_FDD);
    media_reset();
    g_fdc[FDC0].connected = s_saved_fdc_connected;
    device_request_clear();
}

/**
 * @brief Smaže adresář i s obsahem (úklid dočasného adresáře testu).
 * @param path Adresář (UTF-8).
 */
static void rm_tree(const char *path)
{
    GDir *dd = g_dir_open(path, 0, NULL);
    if (dd) {
        const gchar *n;
        while ((n = g_dir_read_name(dd)) != NULL) {
            gchar *p = g_build_filename(path, n, NULL);
            if (g_file_test(p, G_FILE_TEST_IS_DIR)) rm_tree(p);
            else {
                g_chmod(p, 0666);
                g_remove(p);
            }
            g_free(p);
        }
        g_dir_close(dd);
    }
    g_rmdir(path);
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
    s_root = g_dir_make_tmp("mztest-mediasafe-XXXXXX", NULL);
    if (!s_root) return 1;
    s_saved_cfg_dir = g_strdup(g_sdlapp->paths->cfg_dir);

    UNITY_BEGIN();
    RUN_TEST(test_rescue_write_qd);
    RUN_TEST(test_rescue_write_fdd);
    RUN_TEST(test_rescue_flush_qd);
    RUN_TEST(test_rescue_flush_fdd);
    RUN_TEST(test_rescue_sync_qd);
    RUN_TEST(test_rescue_sync_fdd);
    RUN_TEST(test_rescue_close_qd);
    RUN_TEST(test_rescue_close_fdd);
    RUN_TEST(test_orig_open_qd);
    RUN_TEST(test_orig_open_fdd);
    RUN_TEST(test_orig_write_qd);
    RUN_TEST(test_orig_write_fdd);
    RUN_TEST(test_orig_flush_qd);
    RUN_TEST(test_orig_flush_fdd);
    RUN_TEST(test_orig_sync_qd);
    RUN_TEST(test_orig_sync_fdd);
    RUN_TEST(test_orig_close_qd);
    RUN_TEST(test_orig_close_fdd);
    RUN_TEST(test_hardlink_qd);
    RUN_TEST(test_hardlink_fdd);
    RUN_TEST(test_readonly_file_qd);
    RUN_TEST(test_readonly_file_fdd);
    RUN_TEST(test_discard_keeps_copy_qd);
    RUN_TEST(test_discard_keeps_copy_fdd);
    RUN_TEST(test_force_save_qd);
    RUN_TEST(test_force_save_fdd);
    RUN_TEST(test_fallback_ok_qd);
    RUN_TEST(test_fallback_ok_fdd);
    RUN_TEST(test_fallback_kept_qd);
    RUN_TEST(test_fallback_kept_fdd);
    RUN_TEST(test_deleted_original_qd);
    RUN_TEST(test_deleted_original_fdd);
    RUN_TEST(test_file_changed_qd);
    RUN_TEST(test_file_changed_fdd);
    RUN_TEST(test_file_changed_after_save_qd);
    RUN_TEST(test_file_changed_after_save_fdd);
    RUN_TEST(test_file_changed_stale_qd);
    RUN_TEST(test_file_changed_stale_fdd);
    RUN_TEST(test_file_changed_not_by_header_repair);
    int result = UNITY_END();

    /* cfg_dir aplikace zpět, pak úklid buněk, profilů a náhradních kopií */
    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = s_saved_cfg_dir;
    s_saved_cfg_dir = NULL;
    rm_tree(s_root);
    g_free(s_root);
    g_free(s_dir);
    g_free(s_a);
    g_free(s_b);
    g_free(s_profile);
    mztest_teardown();
    return result;
}
