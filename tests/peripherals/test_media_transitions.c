/**
 * @file test_media_transitions.c
 * @brief Matice přechodů ochrany, režimu úložiště a vlastnictví souboru médií (E27, E28).
 *
 * Médium x přechod x podmínka: Quick Disk a FDD v režimech CACHED,
 * DIRECT a DISCARD, MZ-1R18, Pezik 68h a 0E8h. Přechody: zapnutí
 * a zrušení ochrany, změna režimu úložiště (i "Save and switch"), změna
 * souboru, vysunutí nebo odpojení, převzetí zápisu po odchodu jiného
 * zapisovatele. Podmínky: vlastní neuložené změny, jiný zapisovatel
 * (přítomen, odešel, nebyl), soubor čitelný, dočasně nečitelný (výhradní
 * zámek ve Windows, bez práva čtení jinde), chybějící, kratší, jen pro
 * čtení, adresář bez práva průchodu (jen mimo Windows, E28). E28 přidává
 * předání na stejnou adresu se čtením hned při předání a převzetí souboru,
 * který je zároveň obrazem overlay karty, Pezikem 0E8h.
 *
 * media-unsaved M1 přidává vysunutí, výměnu a odpojení se změnami, které
 * nejde uložit (odmítnutí s podkladem dialogu, device_request_take_unsaved()),
 * výslovné zahození (device_request_submit_discard()) a Pezik se zálohou
 * přepnutý na Pezik bez zálohy.
 *
 * rc-fixes etapa 1 přidává zastaralý souhlas se zahozením: mezi dialogem
 * a jeho potvrzením se médium vymění (jiný obraz, týž obraz znovu, jiná
 * záloha RAM disku, Pezik znovu připojený). Zásah se pak neprovede
 * (DEVICE_REQ_REJECTED_MEDIA_CHANGED), nové médium zůstane se svými
 * změnami a jeho soubor se nezmění (media_unsaved.h, generace média).
 *
 * Každá buňka je jeden test; očekávaný výsledek je zapsaný u funkce
 * přechodu a vychází z invariantů (soubor mění jen zápis jeho vlastníka;
 * neúspěšný zásah nemění nic) a z pravidla dvou fází (E26c: zásah, který
 * ukládá nebo čte, to udělá předem a při chybě se odmítne). Obsah souboru
 * se ověřuje až po vysunutí mechaniky nebo odpojení RAM disku. Tabulka
 * buněk a vynechaných kombinací je v devdoc/unicard/firmware-moduly.md
 * (oddíly E27, E27b a E28).
 *
 * Zásahy jdou stejnou cestou jako z menu (device_request, `*_request_*`);
 * zápis do mechaniky je generic_driver_write() jako zápis emulovaného
 * řadiče.
 */

#include "mztest.h"

#include <string.h>
#include <errno.h>

#include <glib.h>
#include <glib/gstdio.h>

#ifdef G_OS_WIN32
#include <windows.h>
#else
#include <unistd.h>     /* F_OK pro g_access() (glib/gstdio.h ho na Linuxu nezahrnuje) */
#endif

#include "emulator/emulator.h"
#include "device_request.h"
#include "replay.h"
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/ramdisk/ramdisk_request.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/qdisk/qdisk_request.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/fdc/fdc_request.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"

/** @brief Délka zálohy MZ-1R18 (64 KiB). */
#define IMG_LEN (64u * 1024u)
/** @brief Délka zálohy Peziku (8 x 64 KiB). */
#define PEZIK_LEN (512u * 1024u)
/** @brief Offset vlastního zápisu mechaniky. */
#define OFF_OWN 4096u
/** @brief Offset zápisu jiného zapisovatele. */
#define OFF_OTHER 4097u
/** @brief Bajt vlastního zápisu. */
#define V_OWN 0x6Au
/** @brief Bajt zápisu jiného zapisovatele (a vlastního zápisu před přechodem). */
#define V_WRITE 0x5Au

/** @brief Dočasný adresář testu. */
static char *s_dir = NULL;
/** @brief Soubor A (obraz mechaniky, dosavadní záloha). */
static char *s_a = NULL;
/** @brief Soubor B (jiný obraz, nová záloha). */
static char *s_b = NULL;
/** @brief Původní obsah souboru A po vytvoření (porovnání po vysunutí). */
static gchar *s_orig = NULL;
/** @brief Délka s_orig. */
static gsize s_orig_len = 0;
/** @brief Uložené `connected` řadiče FDC0. */
static unsigned s_saved_fdc_connected;
/** @brief Pořadí buňky: každá buňka má vlastní soubory (únik handle jedné buňky nezasáhne další). */
static unsigned s_cell = 0;


/* ------------------------------------------------------------------ */
/* Soubory                                                             */
/* ------------------------------------------------------------------ */

/** @brief Vytvoří soubor @p path s výplní @p fill a délkou @p len. */
static void make_file(const char *path, guint8 fill, size_t len)
{
    guint8 *buf = g_malloc(len);
    memset(buf, fill, len);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *) buf, (gssize) len, NULL));
    g_free(buf);
}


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


/** @brief Bajt souboru na offsetu (soubor musí jít přečíst a být dost dlouhý). */
static guint8 file_byte(const char *path, size_t off)
{
    gchar *data = NULL;
    gsize got = 0;
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, &got, NULL), "the file can be read");
    TEST_ASSERT_TRUE_MESSAGE(got > off, "the file is long enough");
    guint8 b = (guint8) data[off];
    g_free(data);
    return b;
}


/** @brief Původní bajt souboru A na offsetu (stav před scénářem). */
static guint8 orig_byte(size_t off)
{
    TEST_ASSERT_TRUE(s_orig != NULL && s_orig_len > off);
    return (guint8) s_orig[off];
}


/** @brief Zapamatuje si obsah souboru A jako původní. */
static void remember_orig(void)
{
    g_free(s_orig);
    s_orig = NULL;
    TEST_ASSERT_TRUE(g_file_get_contents(s_a, &s_orig, &s_orig_len, NULL));
}


/**
 * @brief Ověří, že se soubor A liší od původního nejvýš v uvedených bajtech.
 * @param off1 Offset, který smí mít jinou hodnotu (nebo (size_t)-1).
 * @param v1 Očekávaná hodnota na off1.
 * @param off2 Druhý takový offset (nebo (size_t)-1).
 * @param v2 Očekávaná hodnota na off2.
 * @param what Popis pro zprávu.
 */
static void check_a(size_t off1, guint8 v1, size_t off2, guint8 v2, const char *what)
{
    gchar *data = NULL;
    gsize got = 0;
    char msg[256];
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(s_a, &data, &got, NULL), what);
    snprintf(msg, sizeof(msg), "%s: file length", what);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(s_orig_len, got, msg);
    size_t bad = 0, first_bad = 0;
    for (gsize i = 0; i < got; i++) {
        guint8 want = (guint8) s_orig[i];
        if (i == off1) want = v1;
        if (i == off2) want = v2;
        if ((guint8) data[i] != want) {
            if (!bad) first_bad = i;
            bad++;
        }
    }
    snprintf(msg, sizeof(msg), "%s: %u bytes differ, first at %u (%02Xh)", what, (unsigned) bad,
             (unsigned) first_bad, bad ? (guint8) data[first_bad] : 0);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(0, bad, msg);
    g_free(data);
}


/** @brief Ověří soubor: délka @p len, prvních @p head bajtů @p fill_head, zbytek @p fill_rest. */
static void check_fill(const char *path, size_t len, size_t head, guint8 fill_head, guint8 fill_rest, const char *what)
{
    gchar *data = NULL;
    gsize got = 0;
    char msg[256];
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, &got, NULL), what);
    snprintf(msg, sizeof(msg), "%s: file length", what);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(len, got, msg);
    size_t bad = 0;
    for (gsize i = 0; i < got; i++) {
        if ((guint8) data[i] != ((i < head) ? fill_head : fill_rest)) bad++;
    }
    snprintf(msg, sizeof(msg), "%s: %u bytes differ", what, (unsigned) bad);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(0, bad, msg);
    g_free(data);
}


/** @brief Soubor jen pro čtení (1) nebo zapisovatelný (0). */
static void set_readonly_attr(const char *path, int ro)
{
    TEST_ASSERT_EQUAL_INT(0, g_chmod(path, ro ? 0444 : 0666));
}


#ifdef G_OS_WIN32
/** @brief Výhradní zámek souboru (Windows). */
static HANDLE s_lock = INVALID_HANDLE_VALUE;
#endif

/**
 * @brief Soubor dočasně nečitelný: ve Windows výhradní otevření, jinde bez práva čtení.
 *
 * Ověří, že obyčejné otevření ke čtení opravdu selže.
 */
static void lock_file(const char *path)
{
#ifdef G_OS_WIN32
    gunichar2 *wide = g_utf8_to_utf16(path, -1, NULL, NULL, NULL);
    s_lock = CreateFileW((LPCWSTR) wide, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    g_free(wide);
    TEST_ASSERT_TRUE(s_lock != INVALID_HANDLE_VALUE);
#else
    TEST_ASSERT_EQUAL_INT(0, g_chmod(path, 0200));
#endif
    FILE *probe = g_fopen(path, "rb");
    if (probe) fclose(probe);
    TEST_ASSERT_TRUE_MESSAGE(probe == NULL, "the file cannot be read while locked");
}


/** @brief Zruší lock_file(). */
static void unlock_file(const char *path)
{
#ifdef G_OS_WIN32
    (void) path;
    if (s_lock != INVALID_HANDLE_VALUE) CloseHandle(s_lock);
    s_lock = INVALID_HANDLE_VALUE;
#else
    TEST_ASSERT_EQUAL_INT(0, g_chmod(path, 0666));
#endif
}


/**
 * @brief Provede čekající zásahy a vrátí rc posledního.
 * @return 0 = provedeno, záporné = odmítnuto.
 */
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


/**
 * @brief Provede čekající zásahy a vrátí výsledek posledního (i neprovedeného).
 * @return Výsledek posledního zásahu ve frontě výsledků.
 */
static st_DEVICE_REQ_RESULT poll_last_result(void)
{
    device_request_poll();
    st_DEVICE_REQ_RESULT res, last;
    memset(&last, 0, sizeof(last));
    bool any = false;
    while (device_request_take_result(&res)) { last = res; any = true; }
    TEST_ASSERT_TRUE(any);
    return last;
}


/**
 * @brief Potvrdí starý dialog "... without saving" a ověří, že se zásah neprovedl.
 *
 * Očekávání: stav DEVICE_REQ_REJECTED_MEDIA_CHANGED (funkce zásahu
 * neběžela) a žádný nový dialog.
 * @param u Odmítnutí vyzvednuté před výměnou média.
 */
static void submit_stale_discard(const st_DEVICE_REQ_UNSAVED *u)
{
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(u));
    st_DEVICE_REQ_RESULT res = poll_last_result();
    TEST_ASSERT_EQUAL_INT_MESSAGE(DEVICE_REQ_REJECTED_MEDIA_CHANGED, res.status,
                                  "the stale consent is not carried out");
    st_DEVICE_REQ_UNSAVED again;
    TEST_ASSERT_FALSE_MESSAGE(device_request_take_unsaved(&again), "no new dialog");
}


/** @brief Ověří, že soubor má přesně obsah @p ref (délka i bajty). */
static void check_same(const char *path, const gchar *ref, gsize ref_len, const char *what)
{
    gchar *data = NULL;
    gsize got = 0;
    char msg[256];
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, &got, NULL), what);
    snprintf(msg, sizeof(msg), "%s: file length", what);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(ref_len, got, msg);
    snprintf(msg, sizeof(msg), "%s: content", what);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(ref, data, ref_len, msg);
    g_free(data);
}


/* ------------------------------------------------------------------ */
/* Mechaniky (Quick Disk, FDD) jednotně                                */
/* ------------------------------------------------------------------ */

/** @brief Mechanika v buňce. */
typedef enum {
    DRV_QD = 0,     /**< Quick Disk MZ-1F11 (typ IMAGE). */
    DRV_FDD = 1     /**< FDD mechanika 0 řadiče FDC0. */
} en_DRV;

/** @brief Režim úložiště mechaniky v buňce. */
typedef enum {
    MODE_CACHED = 0,    /**< Kopie v paměti, ukládá se. */
    MODE_DIRECT = 1,    /**< Zápis přímo do souboru. */
    MODE_DISCARD = 2    /**< Kopie v paměti, nikdy se neukládá. */
} en_MODE;

/** @brief Jméno režimu pro INI a zásah. */
static const char *mode_name(en_MODE m)
{
    return (m == MODE_CACHED) ? "cached" : (m == MODE_DIRECT) ? "direct" : "discard";
}

/** @brief Handler mechaniky. */
static st_HANDLER *drv_handler(en_DRV d)
{
    return (d == DRV_QD) ? &g_qdisk.handler : &g_fdc[FDC0].drive[0].handler;
}

/** @brief Vloží soubor do mechaniky v daném režimu, bez ochrany. */
static void drv_insert(en_DRV d, en_MODE m, const char *path)
{
    if (d == DRV_QD) {
        QDISK_SET_CONNECTED();
        QDISK_SET_TYPE_IMAGE();
        qdisk_set_write_protected(0);
        qdisk_apply_storage_mode_switch(mode_name(m));
        (void) qdisk_mount_path(path, 0);
    } else {
        fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, mode_name(m));
        fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
        fdc_mount_dskfile(&g_fdc[FDC0], 0, (char *) path);
    }
}

/**
 * @brief Vloží jiný soubor do mechaniky jako volba Open v menu (zásah mount).
 *
 * Na rozdíl od drv_insert() nemění volby ochrany ani režimu a nic předem
 * nezavírá: vložení přes vložený obraz je celé na jádru.
 */
static void drv_insert_menu(en_DRV d, const char *path)
{
    if (d == DRV_QD) qdisk_request_mount(path, 0);
    else fdc_request_mount(FDC0, 0, path);
    device_request_poll();
    st_DEVICE_REQ_RESULT res;
    while (device_request_take_result(&res)) { }
}

/** @brief Je v mechanice obraz? */
static int drv_mounted(en_DRV d)
{
    return (d == DRV_QD) ? (g_qdisk.handler_valid ? 1 : 0) : (g_fdc[FDC0].drive[0].mounted ? 1 : 0);
}

/** @brief Účinná ochrana mechaniky. */
static int drv_ro(en_DRV d)
{
    return (d == DRV_QD) ? (g_qdisk.readonly ? 1 : 0) : (g_fdc[FDC0].drive[0].readonly ? 1 : 0);
}

/** @brief Volba ochrany v INI. */
static int drv_ini_ro(en_DRV d)
{
    return (d == DRV_QD) ? (qdisc_get_write_protected() ? 1 : 0) : (fdc_cfg_get_readonly(&g_fdc[FDC0], 0) ? 1 : 0);
}

/** @brief Režim úložiště v INI. */
static const char *drv_ini_mode(en_DRV d)
{
    return (d == DRV_QD) ? qdisk_get_storage_mode_str() : fdc_cfg_get_storage_mode(&g_fdc[FDC0], 0);
}

/** @brief Zápis emulovaného řadiče na offset; vrací výsledek generic_driver_write(). */
static int drv_write(en_DRV d, uint32_t off, guint8 v)
{
    return generic_driver_write(drv_handler(d), off, &v, 1);
}

/** @brief Čtení bajtu z mechaniky (kopie nebo soubor podle režimu). */
static guint8 drv_read(en_DRV d, uint32_t off)
{
    guint8 v = 0;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_read(drv_handler(d), off, &v, 1));
    return v;
}

/** @brief Zásah ochrany z menu; vrací rc zásahu. */
static int drv_protect(en_DRV d, int on)
{
    if (d == DRV_QD) qdisk_request_set_write_protected(on);
    else fdc_request_set_readonly(FDC0, 0, on);
    return poll_last_rc();
}

/** @brief Zásah změny režimu z menu; vrací rc zásahu. */
static int drv_set_mode(en_DRV d, en_MODE m, int save_first)
{
    if (d == DRV_QD) qdisk_request_set_storage_mode(mode_name(m), save_first ? true : false);
    else fdc_request_set_storage_mode(FDC0, 0, mode_name(m), save_first ? true : false);
    return poll_last_rc();
}

/** @brief Vysune obraz (jako menu Eject). */
static void drv_eject(en_DRV d)
{
    if (d == DRV_QD) {
        if (g_qdisk.connected) qdisk_umount();
    } else {
        fdc_umount(&g_fdc[FDC0], 0);
    }
}

/** @brief Druhá mechanika (jiný zapisovatel téhož souboru). */
static en_DRV other_of(en_DRV d)
{
    return (d == DRV_QD) ? DRV_FDD : DRV_QD;
}

/** @brief Má mechanika kopii v paměti (CACHED, DISCARD)? */
static int mode_has_copy(en_MODE m)
{
    return m != MODE_DIRECT;
}


/* ------------------------------------------------------------------ */
/* Přechody mechanik                                                   */
/* ------------------------------------------------------------------ */

/**
 * @brief D1 zapnutí ochrany bez změn, bez jiného zapisovatele.
 *
 * Očekávání: rc 0, chráněná, INI ochrana 1; soubor beze změny.
 */
static void d_protect_clean(en_DRV d, en_MODE m)
{
    drv_insert(d, m, s_a);
    TEST_ASSERT_TRUE(drv_mounted(d) && !drv_ro(d));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_protect(d, 1), "protect");
    TEST_ASSERT_TRUE_MESSAGE(drv_ro(d), "protected");
    TEST_ASSERT_TRUE_MESSAGE(drv_ini_ro(d), "INI protected");
    drv_eject(d);
    check_a((size_t) -1, 0, (size_t) -1, 0, "after eject");
}

/**
 * @brief D2 zapnutí ochrany s vlastní změnou, soubor zapisovatelný.
 *
 * Očekávání: rc 0, chráněná, INI 1. Po vysunutí: CACHED a DIRECT mají
 * změnu v souboru (zásah, který ukládá, uloží předem; DIRECT zapsal hned),
 * DISCARD ne.
 */
static void d_protect_dirty(en_DRV d, en_MODE m)
{
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_protect(d, 1), "protect");
    TEST_ASSERT_TRUE_MESSAGE(drv_ro(d), "protected");
    TEST_ASSERT_TRUE_MESSAGE(drv_ini_ro(d), "INI protected");
    drv_eject(d);
    if (m == MODE_DISCARD) check_a((size_t) -1, 0, (size_t) -1, 0, "after eject (discard)");
    else check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "after eject: the own change is saved");
}

/**
 * @brief D3 zapnutí ochrany s vlastní změnou, soubor jen pro čtení.
 *
 * Očekávání CACHED: uložení předem selže, zásah se odmítne (rc < 0),
 * mechanika zůstane zapisovatelná se změnou v paměti, INI 0; po zpřístupnění
 * souboru vysunutí změnu uloží. DISCARD: nic se neukládá, rc 0, chráněná,
 * soubor beze změny.
 */
static void d_protect_dirty_unwritable(en_DRV d, en_MODE m)
{
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    set_readonly_attr(s_a, 1);
    int rc = drv_protect(d, 1);
    set_readonly_attr(s_a, 0);
    if (m == MODE_CACHED) {
        TEST_ASSERT_TRUE_MESSAGE(rc < 0, "protect is refused (the change cannot be saved)");
        TEST_ASSERT_FALSE_MESSAGE(drv_ro(d), "the drive stays writable");
        TEST_ASSERT_FALSE_MESSAGE(drv_ini_ro(d), "INI unchanged");
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, drv_read(d, OFF_OWN), "the change stays in memory");
        drv_eject(d);
        check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "after eject: the own change is saved");
    } else {
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "protect");
        TEST_ASSERT_TRUE_MESSAGE(drv_ro(d), "protected");
        drv_eject(d);
        check_a((size_t) -1, 0, (size_t) -1, 0, "after eject (discard)");
    }
}

/**
 * @brief D4 cyklus zapnutí a zrušení ochrany s vlastní změnou (N17).
 *
 * Očekávání: oba zásahy rc 0, zapisovatelná. CACHED a DIRECT: změna je
 * v souboru po vysunutí. DISCARD: soubor beze změny; kopii v paměti
 * Quick Disk drží, FDD ji novým otevřením zahodí (chování masteru,
 * odložené v E27b).
 */
static void d_protect_cycle_dirty(en_DRV d, en_MODE m)
{
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_protect(d, 1), "protect");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_protect(d, 0), "unprotect");
    TEST_ASSERT_FALSE_MESSAGE(drv_ro(d), "writable");
    TEST_ASSERT_FALSE_MESSAGE(drv_ini_ro(d), "INI writable");
    if (m != MODE_DISCARD) TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, drv_read(d, OFF_OWN), "the change is kept");
    /* DISCARD: Quick Disk kopii drží, FDD ji změnou ochrany zahodí (nové
     * otevření; chování masteru, odložené v E27b - DISCARD je dočasný). */
    if (m == MODE_DISCARD && d == DRV_QD) TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, drv_read(d, OFF_OWN), "QD discard keeps the copy");
    if (m == MODE_DISCARD && d == DRV_FDD) TEST_ASSERT_EQUAL_HEX8_MESSAGE(orig_byte(OFF_OWN), drv_read(d, OFF_OWN), "FDD discard drops the copy (master behaviour)");
    drv_eject(d);
    if (m == MODE_DISCARD) check_a((size_t) -1, 0, (size_t) -1, 0, "after eject (discard)");
    else check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "after eject: the own change is saved");
}

/**
 * @brief Příprava převzetí: druhá mechanika zapisuje, @p d se vloží chráněná a druhá případně odejde.
 *
 * Pořadí odpovídá startu z INI nebo vložení obrazu, který už jiné médium
 * zapisuje: druhá mechanika (CACHED) je zapisovatel dřív, @p d dostane
 * ochranu kvůli sdílení (DIRECT se otevře jen pro čtení) a navíc volbu
 * ochrany. Druhá mechanika pak zapíše 5Ah na OFF_OTHER.
 * @param d Mechanika, která zápis převezme.
 * @param m Režim úložiště mechaniky @p d.
 * @param leave 1 = druhá mechanika po zápisu vysune obraz (odešla).
 */
static void takeover_setup(en_DRV d, en_MODE m, int leave)
{
    en_DRV o = other_of(d);
    drv_insert(o, MODE_CACHED, s_a);
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(o) && !drv_ro(o), "the other drive writes");
    drv_insert(d, m, s_a);
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(d), "the image is inserted");
    TEST_ASSERT_EQUAL_INT(0, drv_protect(d, 1));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(o, OFF_OTHER, V_WRITE));
    if (leave) {
        drv_eject(o);
        TEST_ASSERT_EQUAL_HEX8(V_WRITE, file_byte(s_a, OFF_OTHER));
    }
}

/**
 * @brief D5 převzetí po odchodu jiného zapisovatele, soubor čitelný (N16, N18).
 *
 * Očekávání: rc 0, zapisovatelná, INI 0, zápis emulovaného řadiče projde.
 * Po vysunutí: zápis jiného zapisovatele zůstal; vlastní zápis je v souboru
 * u CACHED a DIRECT, u DISCARD ne.
 */
static void d_takeover_left(en_DRV d, en_MODE m)
{
    takeover_setup(d, m, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_protect(d, 0), "unprotect");
    TEST_ASSERT_FALSE_MESSAGE(drv_ro(d), "writable");
    TEST_ASSERT_FALSE_MESSAGE(drv_ini_ro(d), "INI writable");
    TEST_ASSERT_EQUAL_INT_MESSAGE(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_OWN), "the write after takeover succeeds");
    drv_eject(d);
    if (m == MODE_DISCARD) check_a(OFF_OTHER, V_WRITE, (size_t) -1, 0, "after eject (discard)");
    else check_a(OFF_OTHER, V_WRITE, OFF_OWN, V_OWN, "after eject: both writes");
}

/**
 * @brief D6 zrušení ochrany, když jiný zapisovatel soubor drží.
 *
 * Očekávání: rc < 0, chráněná, INI 1. Po vysunutí obou: zápis jiného
 * zapisovatele zůstal, nic jiného.
 */
static void d_takeover_present(en_DRV d, en_MODE m)
{
    takeover_setup(d, m, 0);
    TEST_ASSERT_TRUE_MESSAGE(drv_protect(d, 0) < 0, "unprotect is refused");
    TEST_ASSERT_TRUE_MESSAGE(drv_ro(d), "protected");
    TEST_ASSERT_TRUE_MESSAGE(drv_ini_ro(d), "INI protected");
    drv_eject(other_of(d));
    drv_eject(d);
    check_a(OFF_OTHER, V_WRITE, (size_t) -1, 0, "after eject");
}

/**
 * @brief D7 převzetí po odchodu jiného zapisovatele, soubor dočasně nečitelný (N18).
 *
 * CACHED a DISCARD: soubor výhradně zamčený (jinde bez práva čtení).
 * DIRECT drží vlastní handle (zamknout ho nejde), proto soubor jen pro
 * čtení až po vložení: převzetí ho musí otevřít pro zápis. Soubor jen pro
 * čtení už při vložení (`fs_readonly`) je jiný případ, viz D18.
 *
 * Očekávání: převzetí, které soubor čte nebo otevírá (QD CACHED nové
 * načtení, QD DIRECT otevření pro zápis, FDD nové otevření ve všech
 * režimech), se odmítne: rc < 0, chráněná, INI 1, obraz zůstává. QD
 * DISCARD soubor nečte ani do něj nezapisuje: rc 0. Po odemčení
 * a vysunutí: soubor má jen zápis jiného zapisovatele.
 */
static void d_takeover_locked(en_DRV d, en_MODE m)
{
    takeover_setup(d, m, 1);
    if (m == MODE_DIRECT) set_readonly_attr(s_a, 1);
    else lock_file(s_a);
    int rc = drv_protect(d, 0);
    int ro = drv_ro(d), ini = drv_ini_ro(d), mounted = drv_mounted(d);
    if (m == MODE_DIRECT) set_readonly_attr(s_a, 0);
    else unlock_file(s_a);
    if (d == DRV_QD && m == MODE_DISCARD) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "unprotect (discard does not read the file)");
    } else {
        TEST_ASSERT_TRUE_MESSAGE(rc < 0, "unprotect is refused");
        TEST_ASSERT_TRUE_MESSAGE(ro, "protected");
        TEST_ASSERT_TRUE_MESSAGE(ini, "INI protected");
        TEST_ASSERT_TRUE_MESSAGE(mounted, "the image stays inserted");
    }
    drv_eject(d);
    check_a(OFF_OTHER, V_WRITE, (size_t) -1, 0, "after eject");
}

/**
 * @brief D8 převzetí po odchodu jiného zapisovatele, soubor chybí (CACHED, DISCARD).
 *
 * Očekávání: jako D7 (QD DISCARD rc 0, jinak odmítnuto, obraz zůstává);
 * po vysunutí soubor dál chybí (nikdo ho nevytvořil).
 */
static void d_takeover_missing(en_DRV d, en_MODE m)
{
    takeover_setup(d, m, 1);
    TEST_ASSERT_EQUAL_INT(0, g_remove(s_a));
    int rc = drv_protect(d, 0);
    if (d == DRV_QD && m == MODE_DISCARD) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "unprotect (discard does not read the file)");
    } else {
        TEST_ASSERT_TRUE_MESSAGE(rc < 0, "unprotect is refused");
        TEST_ASSERT_TRUE_MESSAGE(drv_ro(d), "protected");
        TEST_ASSERT_TRUE_MESSAGE(drv_ini_ro(d), "INI protected");
        TEST_ASSERT_TRUE_MESSAGE(drv_mounted(d), "the image stays inserted");
    }
    drv_eject(d);
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(s_a, G_FILE_TEST_EXISTS), "the file is not created");
}

/**
 * @brief D9 převzetí po odchodu jiného zapisovatele, soubor kratší (CACHED, DISCARD).
 *
 * Očekávání QD: CACHED odmítne (kopie pevné délky není týž obraz),
 * chráněná; DISCARD rc 0. FDD: zrušení ochrany obraz otevře znovu
 * a přečte soubor, jaký je (FDD bere jako obraz i krátký soubor, chování
 * masteru): rc 0, mechanika drží obsah souboru a nic nepřepíše. Po
 * vysunutí: zkrácený soubor beze změny.
 */
static void d_takeover_shorter(en_DRV d, en_MODE m)
{
    takeover_setup(d, m, 1);
    make_file(s_a, 0x33, 2048);
    int rc = drv_protect(d, 0);
    if (m == MODE_DISCARD || d == DRV_FDD) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "unprotect (QD discard does not read the file, FDD reads it again)");
    } else {
        TEST_ASSERT_TRUE_MESSAGE(rc < 0, "unprotect is refused");
        TEST_ASSERT_TRUE_MESSAGE(drv_ro(d), "protected");
        TEST_ASSERT_TRUE_MESSAGE(drv_ini_ro(d), "INI protected");
    }
    drv_eject(d);
    check_fill(s_a, 2048, 2048, 0x33, 0x33, "the shortened file is unchanged");
}

/**
 * @brief D10 změna režimu CACHED -> DIRECT bez "Save" s vlastní změnou, soubor zapisovatelný.
 *
 * Očekávání: rc 0, režim DIRECT; zavření kopii uloží, po vysunutí je změna
 * v souboru.
 */
static void d_mode_cached_dirty(en_DRV d, en_MODE m)
{
    (void) m;
    drv_insert(d, MODE_CACHED, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_set_mode(d, MODE_DIRECT, 0), "switch");
    TEST_ASSERT_EQUAL_STRING("direct", drv_ini_mode(d));
    drv_eject(d);
    check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "after eject: the change is saved");
}

/**
 * @brief D11 změna režimu CACHED -> DIRECT s vlastní změnou, soubor jen pro čtení.
 *
 * Očekávání (dvě fáze): uložení předem selže, zásah se odmítne, režim
 * i INI CACHED, změna v paměti; po zpřístupnění vysunutí změnu uloží.
 */
static void d_mode_cached_dirty_unwritable(en_DRV d, en_MODE m)
{
    (void) m;
    drv_insert(d, MODE_CACHED, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    set_readonly_attr(s_a, 1);
    int rc = drv_set_mode(d, MODE_DIRECT, 0);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_TRUE_MESSAGE(rc < 0, "the switch is refused");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("cached", drv_ini_mode(d), "INI mode unchanged");
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(d), "the image stays inserted");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, drv_read(d, OFF_OWN), "the change stays in memory");
    drv_eject(d);
    check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "after eject: the change is saved");
}

/**
 * @brief D12 "Save and switch" DISCARD -> CACHED s vlastní změnou, soubor zapisovatelný.
 *
 * Očekávání: rc 0, CACHED, po vysunutí změna v souboru.
 */
static void d_save_switch(en_DRV d, en_MODE m)
{
    (void) m;
    drv_insert(d, MODE_DISCARD, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_set_mode(d, MODE_CACHED, 1), "save and switch");
    TEST_ASSERT_EQUAL_STRING("cached", drv_ini_mode(d));
    drv_eject(d);
    check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "after eject: the change is saved");
}

/**
 * @brief D13 "Save and switch" s vlastní změnou, soubor jen pro čtení.
 *
 * Očekávání: rc < 0, režim DISCARD, změna v paměti; po vysunutí soubor
 * beze změny (DISCARD neukládá).
 */
static void d_save_switch_unwritable(en_DRV d, en_MODE m)
{
    (void) m;
    drv_insert(d, MODE_DISCARD, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    set_readonly_attr(s_a, 1);
    int rc = drv_set_mode(d, MODE_CACHED, 1);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_TRUE_MESSAGE(rc < 0, "save and switch is refused");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("discard", drv_ini_mode(d), "INI mode unchanged");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, drv_read(d, OFF_OWN), "the change stays in memory");
    drv_eject(d);
    check_a((size_t) -1, 0, (size_t) -1, 0, "after eject (discard)");
}

/**
 * @brief D14 "Discard and switch" DISCARD -> CACHED s vlastní změnou.
 *
 * Očekávání: rc 0, CACHED, změna zahozená (úmysl uživatele), soubor beze
 * změny i po vysunutí.
 */
static void d_discard_switch(en_DRV d, en_MODE m)
{
    (void) m;
    drv_insert(d, MODE_DISCARD, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_set_mode(d, MODE_CACHED, 0), "discard and switch");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(orig_byte(OFF_OWN), drv_read(d, OFF_OWN), "the change is dropped");
    drv_eject(d);
    check_a((size_t) -1, 0, (size_t) -1, 0, "after eject");
}

/**
 * @brief D15 vysunutí s vlastní změnou, soubor zapisovatelný.
 *
 * Očekávání: CACHED a DIRECT změna v souboru, DISCARD ne.
 */
static void d_eject_dirty(en_DRV d, en_MODE m)
{
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    drv_eject(d);
    if (m == MODE_DISCARD) check_a((size_t) -1, 0, (size_t) -1, 0, "after eject (discard)");
    else check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "after eject: the change is saved");
}

/**
 * @brief D16 vložení jiného obrazu B přes A s vlastní změnou, B čitelný.
 *
 * Očekávání: A dostane změnu (CACHED, DIRECT), v mechanice je B; B je po
 * vysunutí beze změny.
 */
static void d_change_file(en_DRV d, en_MODE m)
{
    if (d == DRV_QD) make_file(s_b, 0x42, IMG_LEN);
    else write_test_dsk(s_b);
    gchar *b0 = NULL;
    gsize b0_len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(s_b, &b0, &b0_len, NULL));
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    drv_insert_menu(d, s_b);
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(d), "B is inserted");
    drv_eject(d);
    if (m == MODE_DISCARD) check_a((size_t) -1, 0, (size_t) -1, 0, "A after the change (discard)");
    else check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "A after the change: the change is saved");
    gchar *b1 = NULL;
    gsize b1_len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(s_b, &b1, &b1_len, NULL));
    TEST_ASSERT_EQUAL_size_t(b0_len, b1_len);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(b0, b1, b0_len, "B is unchanged");
    g_free(b0);
    g_free(b1);
}

/**
 * @brief D17 vložení jiného obrazu B přes A s vlastní změnou, B dočasně nečitelný.
 *
 * Očekávání (media-unsaved M1): zásah výměny nejdřív ověří, že B jde
 * otevřít (fdc_drive_check_replace(), qdisk_check_replace()), a odmítne se:
 * mechanika drží dál A i se změnou (dřív, v masteru `dd61bfc0f`, zůstala
 * prázdná). Po vysunutí má A změnu (CACHED, DIRECT), B se nikdy nepřepíše
 * (po odemčení beze změny).
 */
static void d_change_file_locked(en_DRV d, en_MODE m)
{
    if (d == DRV_QD) make_file(s_b, 0x42, IMG_LEN);
    else write_test_dsk(s_b);
    gchar *b0 = NULL;
    gsize b0_len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(s_b, &b0, &b0_len, NULL));
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    lock_file(s_b);
    drv_insert_menu(d, s_b);
    int mounted = drv_mounted(d);
    const char *name = (d == DRV_QD) ? g_qdisk.filename : g_fdc[FDC0].drive[0].filename;
    int still_a = (strcmp(name, s_a) == 0);
    unlock_file(s_b);
    TEST_ASSERT_TRUE_MESSAGE(mounted && still_a, "A stays inserted, B is not inserted");
    if (mode_has_copy(m))
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, drv_read(d, OFF_OWN), "the change of A stays in memory");
    drv_eject(d);
    if (m == MODE_DISCARD) check_a((size_t) -1, 0, (size_t) -1, 0, "A after the change (discard)");
    else check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "A after the change: the change is saved");
    gchar *b1 = NULL;
    gsize b1_len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(s_b, &b1, &b1_len, NULL));
    TEST_ASSERT_EQUAL_size_t(b0_len, b1_len);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(b0, b1, b0_len, "B is unchanged");
    g_free(b0);
    g_free(b1);
}

/* ------------------------------------------------------------------ */
/* media-unsaved M1: neuložitelné změny a výslovné zahození            */
/* ------------------------------------------------------------------ */

/** @brief Vysunutí jako volba Eject v menu (zásah); vrací rc zásahu. */
static int drv_eject_menu(en_DRV d)
{
    if (d == DRV_QD) qdisk_request_umount();
    else fdc_request_umount(FDC0, 0);
    return poll_last_rc();
}

/** @brief Vložení jiného obrazu jako volba Open v menu (zásah); vrací rc zásahu. */
static int drv_insert_menu_rc(en_DRV d, const char *path)
{
    if (d == DRV_QD) qdisk_request_mount(path, 0);
    else fdc_request_mount(FDC0, 0, path);
    return poll_last_rc();
}

/**
 * @brief Vyzvedne odmítnutí kvůli neuložitelným změnám a ověří ho.
 * @param u      Výstup.
 * @param action Očekávaný zásah.
 * @param kind   Očekávané médium.
 * @param index  Očekávané číslo média.
 * @param path   Očekávaný soubor (porovnává se konec cesty, záloha RAM disku je převedená).
 */
static void take_unsaved(st_DEVICE_REQ_UNSAVED *u, en_MEDIA_UNSAVED_ACTION action,
                         en_MEDIA_UNSAVED_KIND kind, int index, const char *path)
{
    TEST_ASSERT_TRUE_MESSAGE(device_request_take_unsaved(u), "the refusal is recorded for the dialog");
    TEST_ASSERT_EQUAL_INT_MESSAGE(action, u->action, "refused action");
    TEST_ASSERT_TRUE_MESSAGE(u->error.valid, "the save error is recorded");
    TEST_ASSERT_EQUAL_INT_MESSAGE(kind, u->error.kind, "medium");
    TEST_ASSERT_EQUAL_INT_MESSAGE(index, u->error.index, "medium number");
    gchar *base = g_path_get_basename(path);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(u->error.path, base), "the file of the medium");
    g_free(base);
    TEST_ASSERT_TRUE_MESSAGE(u->error.reason[0] != 0, "the reason is recorded");
    TEST_ASSERT_FALSE_MESSAGE(device_request_take_unsaved(u), "only one refusal");
}

/** @brief Zopakuje odmítnutý zásah s výslovným zahozením; vrací rc zásahu. */
static int resubmit_discard(const st_DEVICE_REQ_UNSAVED *u)
{
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(u));
    int rc = poll_last_rc();
    st_DEVICE_REQ_UNSAVED again;
    TEST_ASSERT_FALSE_MESSAGE(device_request_take_unsaved(&again), "the discard is not refused again");
    return rc;
}

/** @brief Médium mechaniky pro záznam selhání. */
static en_MEDIA_UNSAVED_KIND drv_kind(en_DRV d)
{
    return (d == DRV_QD) ? MEDIA_UNSAVED_KIND_QD : MEDIA_UNSAVED_KIND_FDD;
}

/**
 * @brief D23 vysunutí s vlastní změnou, soubor jen pro čtení (U1).
 *
 * Očekávání: CACHED se odmítne (rc < 0, odmítnutí s médiem, souborem
 * a důvodem pro dialog), obraz i změna zůstanou, INI drží cestu; po
 * zpřístupnění souboru vysunutí změnu uloží. DIRECT (soubor otevřený pro
 * zápis už při vložení) a DISCARD se vysunou bez odmítnutí.
 * Na `dd61bfc0f` se CACHED vysunul a změnu ztratil.
 */
static void d_eject_unwritable(en_DRV d, en_MODE m)
{
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    set_readonly_attr(s_a, 1);
    int rc = drv_eject_menu(d);
    set_readonly_attr(s_a, 0);
    if (m != MODE_CACHED) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "eject");
        TEST_ASSERT_FALSE(drv_mounted(d));
        if (m == MODE_DISCARD) check_a((size_t) -1, 0, (size_t) -1, 0, "after eject (discard)");
        else check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "after eject (direct)");
        return;
    }
    TEST_ASSERT_TRUE_MESSAGE(rc < 0, "the eject is refused");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_EJECT, drv_kind(d), 0, s_a);
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(d), "the image stays inserted");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, drv_read(d, OFF_OWN), "the change stays in memory");
    check_a((size_t) -1, 0, (size_t) -1, 0, "the file is unchanged");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_eject_menu(d), "eject after the file is writable");
    TEST_ASSERT_FALSE(drv_mounted(d));
    check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "after eject: the change is saved");
}

/**
 * @brief D24 vysunutí s neuložitelnou změnou a výslovným zahozením (U2).
 *
 * Očekávání: zopakování s `discard_unsaved` (device_request_submit_discard())
 * vysune, soubor zůstane beze změny i po zpřístupnění.
 */
static void d_eject_discard(en_DRV d, en_MODE m)
{
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    set_readonly_attr(s_a, 1);
    int rc = drv_eject_menu(d);
    TEST_ASSERT_TRUE_MESSAGE(rc < 0, "the eject is refused");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_EJECT, drv_kind(d), 0, s_a);
    rc = resubmit_discard(&u);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "eject without saving");
    TEST_ASSERT_FALSE_MESSAGE(drv_mounted(d), "ejected");
    check_a((size_t) -1, 0, (size_t) -1, 0, "the change is discarded");
}

/**
 * @brief D25 výměna A -> B s vlastní změnou, A jen pro čtení (U1), pak zahození (U2).
 *
 * Očekávání: výměna se odmítne (akce REPLACE), A zůstane vložené se změnou,
 * B se nevloží; zopakování s zahozením vloží B, A je beze změny a B také.
 * Na `dd61bfc0f` se B vložil a změna A se ztratila.
 */
static void d_change_unwritable(en_DRV d, en_MODE m)
{
    if (d == DRV_QD) make_file(s_b, 0x42, IMG_LEN);
    else write_test_dsk(s_b);
    gchar *b0 = NULL;
    gsize b0_len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(s_b, &b0, &b0_len, NULL));
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    set_readonly_attr(s_a, 1);
    int rc = drv_insert_menu_rc(d, s_b);
    const char *name = (d == DRV_QD) ? g_qdisk.filename : g_fdc[FDC0].drive[0].filename;
    int still_a = (strcmp(name, s_a) == 0);
    TEST_ASSERT_TRUE_MESSAGE(rc < 0, "the replacement is refused");
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(d) && still_a, "A stays inserted");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, drv_read(d, OFF_OWN), "the change stays in memory");
    if (d == DRV_FDD)
        TEST_ASSERT_EQUAL_STRING_MESSAGE(s_a, fdc_get_dsk_filepath(&g_fdc[FDC0], 0), "the drive keeps A");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_REPLACE, drv_kind(d), 0, s_a);
    rc = resubmit_discard(&u);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "replace without saving");
    name = (d == DRV_QD) ? g_qdisk.filename : g_fdc[FDC0].drive[0].filename;
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_b, name, "B is inserted");
    drv_eject(d);
    check_a((size_t) -1, 0, (size_t) -1, 0, "A: the change is discarded");
    gchar *b1 = NULL;
    gsize b1_len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(s_b, &b1, &b1_len, NULL));
    TEST_ASSERT_EQUAL_size_t(b0_len, b1_len);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(b0, b1, b0_len, "B is unchanged");
    g_free(b0);
    g_free(b1);
}

/**
 * @brief D27 zastaralý souhlas: vysunutí A se zahozením potvrzené až po výměně za B.
 *
 * A má změnu a je jen pro čtení, vysunutí se odmítne (dialog). Než uživatel
 * dialog potvrdí, A jde zase zapsat a volba Open vloží B (změna A se při
 * tom uloží); při @p dirty_b B dostane vlastní změnu a je jen pro čtení.
 * Očekávání: potvrzení starého dialogu se neprovede, B zůstane vložené
 * (se změnou a příznakem změn), soubor B se nezmění; po zpřístupnění B
 * vysunutí změnu B uloží. A má jen změnu uloženou při výměně.
 * S vypnutým ověřením souhlasu (sonda) se potvrzení provede (DEVICE_REQ_DONE).
 * @param dirty_b 1 = B se změnou (6Ah na OFF_OWN), 0 = čisté B.
 */
static void d_stale_consent_b(en_DRV d, en_MODE m, int dirty_b)
{
    if (d == DRV_QD) make_file(s_b, 0x42, IMG_LEN);
    else write_test_dsk(s_b);
    gchar *b0 = NULL;
    gsize b0_len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(s_b, &b0, &b0_len, NULL));
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    set_readonly_attr(s_a, 1);
    TEST_ASSERT_TRUE_MESSAGE(drv_eject_menu(d) < 0, "the eject is refused");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_EJECT, drv_kind(d), 0, s_a);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_insert_menu_rc(d, s_b), "B is inserted, A is saved");
    if (dirty_b) {
        TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_OWN));
        set_readonly_attr(s_b, 1);
    }
    submit_stale_discard(&u);
    set_readonly_attr(s_b, 0);
    const char *name = (d == DRV_QD) ? g_qdisk.filename : g_fdc[FDC0].drive[0].filename;
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(d), "B stays inserted");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_b, name, "the drive holds B");
    check_same(s_b, b0, b0_len, "B file is unchanged");
    if (dirty_b) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_OWN, drv_read(d, OFF_OWN), "the change of B stays");
        if (d == DRV_QD) TEST_ASSERT_EQUAL_INT(1, qdisk_drive_has_unsaved_changes());
        else TEST_ASSERT_EQUAL_INT(1, fdc_drive_has_unsaved_changes(&g_fdc[FDC0], 0));
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_eject_menu(d), "eject B after it is writable");
    if (dirty_b) {
        gchar *b1 = NULL;
        gsize b1_len = 0;
        TEST_ASSERT_TRUE(g_file_get_contents(s_b, &b1, &b1_len, NULL));
        TEST_ASSERT_EQUAL_size_t_MESSAGE(b0_len, b1_len, "B: file length");
        size_t bad = 0;
        for (gsize i = 0; i < b1_len; i++)
            if ((guint8) b1[i] != ((i == OFF_OWN) ? V_OWN : (guint8) b0[i])) bad++;
        TEST_ASSERT_EQUAL_size_t_MESSAGE(0, bad, "B: only the change of B is saved");
        g_free(b1);
    } else {
        check_same(s_b, b0, b0_len, "B after eject");
    }
    check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "A has the change saved at the replacement");
    g_free(b0);
}

/** @brief D27a zastaralý souhlas, B se změnou. */
static void d_stale_consent_dirty(en_DRV d, en_MODE m)
{
    d_stale_consent_b(d, m, 1);
}

/** @brief D27b zastaralý souhlas, čisté B. */
static void d_stale_consent_clean(en_DRV d, en_MODE m)
{
    d_stale_consent_b(d, m, 0);
}

/**
 * @brief D28 zastaralý souhlas: týž obraz A vysunutý a vložený znovu.
 *
 * Jako D27, ale mezi dialogem a potvrzením se A uloží, vysune, vloží znovu
 * (táž cesta), dostane novou změnu a je jen pro čtení. Očekávání: nové
 * vložení je jiné médium, potvrzení se neprovede; A zůstane vložené
 * s novou změnou, soubor A má jen změnu uloženou při vysunutí.
 */
static void d_stale_consent_same(en_DRV d, en_MODE m)
{
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    set_readonly_attr(s_a, 1);
    TEST_ASSERT_TRUE_MESSAGE(drv_eject_menu(d) < 0, "the eject is refused");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_EJECT, drv_kind(d), 0, s_a);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_eject_menu(d), "eject A, the change is saved");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_insert_menu_rc(d, s_a), "insert A again");
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OTHER, V_OWN));
    set_readonly_attr(s_a, 1);
    submit_stale_discard(&u);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(d), "A stays inserted");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_OWN, drv_read(d, OFF_OTHER), "the new change stays");
    check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "A has only the change saved at the eject");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_eject_menu(d), "eject A after it is writable");
    check_a(OFF_OWN, V_WRITE, OFF_OTHER, V_OWN, "A has both changes");
}

/**
 * @brief D26 zahození, když mezitím uložení zase jde: změna se uloží (U2).
 *
 * Výslovné zahození zahodí jen to, co uložit nejde (media_unsaved.h).
 * Výměna A -> B se odmítne (A jen pro čtení), uživatel soubor zpřístupní
 * a zvolí "Replace without saving". Očekávání: rc 0, B vložené, A má změnu.
 */
static void d_change_discard_writable(en_DRV d, en_MODE m)
{
    if (d == DRV_QD) make_file(s_b, 0x42, IMG_LEN);
    else write_test_dsk(s_b);
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    set_readonly_attr(s_a, 1);
    TEST_ASSERT_TRUE_MESSAGE(drv_insert_menu_rc(d, s_b) < 0, "the replacement is refused");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_REPLACE, drv_kind(d), 0, s_a);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, resubmit_discard(&u), "replace without saving");
    const char *name = (d == DRV_QD) ? g_qdisk.filename : g_fdc[FDC0].drive[0].filename;
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_b, name, "B is inserted");
    drv_eject(d);
    check_a(OFF_OWN, V_WRITE, (size_t) -1, 0, "A: the change is saved");
}

/**
 * @brief D27 odpojení Quick Disku (volba Not connected) s neuložitelnou změnou (U1, U2).
 *
 * Očekávání: odmítnutí (akce DISCONNECT), mechanika připojená s obrazem
 * a změnou; zopakování se zahozením odpojí, soubor beze změny.
 */
static void d_qd_disconnect_unwritable(en_DRV d, en_MODE m)
{
    (void) d;
    drv_insert(DRV_QD, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(DRV_QD, OFF_OWN, V_WRITE));
    set_readonly_attr(s_a, 1);
    qdisk_request_set_connection(QDISK_REQ_DISCONNECTED);
    int rc = poll_last_rc();
    TEST_ASSERT_TRUE_MESSAGE(rc < 0, "the disconnect is refused");
    TEST_ASSERT_TRUE_MESSAGE(g_qdisk.connected == QDISK_CONNECTED, "still connected");
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(DRV_QD), "the image stays inserted");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_DISCONNECT, MEDIA_UNSAVED_KIND_QD, 0, s_a);
    rc = resubmit_discard(&u);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "disconnect without saving");
    TEST_ASSERT_TRUE_MESSAGE(g_qdisk.connected != QDISK_CONNECTED, "disconnected");
    check_a((size_t) -1, 0, (size_t) -1, 0, "the change is discarded");
}

/**
 * @brief D18 zrušení ochrany uživatele u mechaniky chráněné souborem jen pro čtení (E27b T1).
 *
 * Soubor je jen pro čtení už při vložení (`fs_readonly`), uživatel zapne
 * a zase zruší ochranu. Na rozdíl od D7 (soubor se stane nečitelným až po
 * vložení) zrušení nic nepřebírá ani neotevírá pro zápis. Očekávání ve
 * všech režimech: rc 0, INI 0, mechanika zůstane chráněná souborem, zápis
 * řadiče se odmítne; po vysunutí soubor beze změny.
 */
static void d_unprotect_fs_readonly(en_DRV d, en_MODE m)
{
    set_readonly_attr(s_a, 1);
    drv_insert(d, m, s_a);
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(d) && drv_ro(d), "inserted, protected by the file");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_protect(d, 1), "protect");
    TEST_ASSERT_TRUE_MESSAGE(drv_ini_ro(d), "INI protected");
    int rc = drv_protect(d, 0);
    int ro = drv_ro(d), ini = drv_ini_ro(d), mounted = drv_mounted(d);
    int wr = mounted ? drv_write(d, OFF_OWN, V_WRITE) : EXIT_FAILURE;
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "unprotect stores the user choice");
    TEST_ASSERT_FALSE_MESSAGE(ini, "INI unprotected");
    TEST_ASSERT_TRUE_MESSAGE(mounted, "the image stays inserted");
    TEST_ASSERT_TRUE_MESSAGE(ro, "still protected by the read-only file");
    TEST_ASSERT_TRUE_MESSAGE(wr != EXIT_SUCCESS, "the write is refused");
    drv_eject(d);
    check_a((size_t) -1, 0, (size_t) -1, 0, "after eject");
}

/**
 * @brief D19 vlastní změna, zapnutí ochrany, jiný zapisovatel zapíše a odejde, zrušení ochrany.
 *
 * Očekávání: zapnutí ochrany vlastní změnu uloží (CACHED; DIRECT ji zapsal
 * hned), druhé médium (CACHED) se vloží jako zapisovatel, zapíše 6Ah na
 * OFF_OTHER a vysune se; zrušení ochrany rc 0. Po vysunutí jsou v souboru
 * oba zápisy; u DISCARD jen zápis druhého média.
 */
static void d_protect_other_unprotect(en_DRV d, en_MODE m)
{
    en_DRV o = other_of(d);
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_protect(d, 1), "protect");
    drv_insert(o, MODE_CACHED, s_a);
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(o) && !drv_ro(o), "the other medium writes");
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(o, OFF_OTHER, V_OWN));
    drv_eject(o);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_protect(d, 0), "unprotect");
    TEST_ASSERT_FALSE_MESSAGE(drv_ro(d), "writable");
    drv_eject(d);
    if (m == MODE_DISCARD) check_a(OFF_OTHER, V_OWN, (size_t) -1, 0, "after eject (discard): the other write");
    else check_a(OFF_OWN, V_WRITE, OFF_OTHER, V_OWN, "after eject: both writes");
}

/** @brief Poškodí v DSK souboru velikost stopy 0 v hlavičce (o 256 B víc), oprava hlavičky ji při vložení opraví. */
static void corrupt_dsk_tsize0(const char *path)
{
    gchar *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(path, &data, &len, NULL));
    TEST_ASSERT_TRUE(len > 0x100);
    data[0x34] = (gchar) ((guint8) data[0x34] + 1);
    TEST_ASSERT_TRUE(g_file_set_contents(path, data, (gssize) len, NULL));
    g_free(data);
}

/**
 * @brief D20 FDD chráněná kvůli sdílení s opravenou hlavičkou DSK (`updated` 1), převzetí.
 *
 * Quick Disk (CACHED) zapisuje soubor, disketa se vloží jako druhá:
 * `shared_readonly` a oprava hlavičky nastaví `updated`. Quick Disk zapíše
 * 5Ah na OFF_OTHER a odejde. Očekávání: chráněná disketa se nikdy neuloží
 * (opravená kopie by přepsala zápis Quick Disku); zrušení ochrany rc 0,
 * nové otevření přečte soubor znovu, zápis 6Ah na OFF_OWN projde. Po
 * vysunutí: oba zápisy, délka beze změny.
 */
static void d_shared_updated_takeover(en_DRV d, en_MODE m)
{
    (void) d;
    (void) m;
    corrupt_dsk_tsize0(s_a);
    remember_orig();
    drv_insert(DRV_QD, MODE_CACHED, s_a);
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(DRV_QD) && !drv_ro(DRV_QD), "the Quick Disk writes");
    drv_insert(DRV_FDD, MODE_CACHED, s_a);
    const st_FDDrive *fd = &g_fdc[FDC0].drive[0];
    TEST_ASSERT_TRUE_MESSAGE(fd->mounted && fd->shared_readonly, "the floppy is protected for sharing");
    TEST_ASSERT_TRUE_MESSAGE(fd->handler.spec.memspec.updated, "the header repair marks the copy updated");
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(DRV_QD, OFF_OTHER, V_WRITE));
    drv_eject(DRV_QD);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_protect(DRV_FDD, 0), "unprotect");
    TEST_ASSERT_FALSE_MESSAGE(drv_ro(DRV_FDD), "writable");
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(DRV_FDD, OFF_OWN, V_OWN));
    drv_eject(DRV_FDD);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, file_byte(s_a, OFF_OTHER), "the Quick Disk write is kept");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_OWN, file_byte(s_a, OFF_OWN), "the floppy write is saved");
    gchar *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(s_a, &data, &len, NULL));
    TEST_ASSERT_EQUAL_size_t_MESSAGE(s_orig_len, len, "the length is unchanged");
    g_free(data);
}

/**
 * @brief D21 obraz karty Unicard s Read-only SD: zásahy uživatele a vysunutí (invariant 2).
 *
 * FDD: obraz karty vložený jako při Read-only SD (FDC_MOUNT_DISCARD,
 * `force_discard`). Quick Disk: test nemá firmware karty, stav mechaniky
 * karty s Read-only SD (typ UNICARD, kopie v paměti, DISCARD) se nastaví
 * přímo jako v `ramdisk-single-writer` E26b. Po vlastním zápisu: zapnutí
 * a zrušení ochrany, další zápis, "Save and switch" (odmítne se), u FDD i přepnutí
 * režimu bez uložení (mechanika zůstane DISCARD, `force_discard`), další
 * zápis, vysunutí. Očekávání: soubor na SD po vysunutí beze změny.
 * Přepnutí režimu bez uložení u Quick Disku karty otevírá obraz znovu přes
 * větev karty qdisk_open() a potřebuje připojenou kartu, v testu
 * vynechané (režim určuje karta, unicard_card_qd_discard()).
 */
static void d_card_rosd(en_DRV d, en_MODE m)
{
    (void) m;
    if (d == DRV_QD) {
        QDISK_SET_CONNECTED();
        QDISK_SET_TYPE_IMAGE();
        qdisk_set_write_protected(0);
        qdisk_apply_storage_mode_switch("discard");
        TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_a, 0));
        g_qdisk.type = QDISK_TYPE_UNICARD;
    } else {
        fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "discard");
        fdc_mount_dskfile_keep_cfg_discard(&g_fdc[FDC0], 0, s_a);
        TEST_ASSERT_TRUE_MESSAGE(g_fdc[FDC0].drive[0].force_discard, "the card image is held as read-only SD");
    }
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    (void) drv_protect(d, 1);
    (void) drv_protect(d, 0);
    /* FDD v DISCARD změnu kopie při změně ochrany zahodí (nové otevření,
     * chování masteru, odložené); proto zápis znovu před "Save and switch". */
    if (drv_mounted(d) && !drv_ro(d)) TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    TEST_ASSERT_TRUE_MESSAGE(drv_set_mode(d, MODE_CACHED, 1) < 0, "save and switch is refused");
    if (d == DRV_FDD) {
        (void) drv_set_mode(d, MODE_CACHED, 0);
        TEST_ASSERT_EQUAL_INT_MESSAGE(FDC_STORAGE_DISCARD, (int) g_fdc[FDC0].drive[0].storage_mode, "the card image stays discard");
    }
    if (drv_mounted(d) && !drv_ro(d)) TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OTHER, V_WRITE));
    if (d == DRV_QD) g_qdisk.type = QDISK_TYPE_IMAGE;
    drv_eject(d);
    check_a((size_t) -1, 0, (size_t) -1, 0, "after eject: the SD image is unchanged");
}


/* ------------------------------------------------------------------ */
/* RAM disky                                                           */
/* ------------------------------------------------------------------ */

/** @brief RAM disk v buňce. */
typedef enum {
    RD_R18 = 0,     /**< Uživatelské MZ-1R18 (SRAM 64 KiB). */
    RD_P68 = 1,     /**< Pezik 68h. */
    RD_PE8 = 2      /**< Pezik 0E8h. */
} en_RD;

/** @brief Délka zálohy RAM disku. */
static size_t rd_len(en_RD r)
{
    return (r == RD_R18) ? IMG_LEN : PEZIK_LEN;
}

/** @brief Index Peziku. */
static int rd_slot(en_RD r)
{
    return (r == RD_PE8) ? RAMDISK_PEZIK_E8 : RAMDISK_PEZIK_68;
}

/** @brief Zásah z menu / okna: připojit se zálohou @p path; vrací rc. */
static int rd_select(en_RD r, const char *path)
{
    if (r == RD_R18) ramdisk_request_std_set(RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, path, false);
    else ramdisk_request_pezik_init(rd_slot(r), 1, 1, PEZIK_BACKUPED_YES, path, false);
    return poll_last_rc();
}

/** @brief Je RAM disk připojený? */
static int rd_connected(en_RD r)
{
    return (r == RD_R18) ? (g_ramdisk.std.user.connected ? 1 : 0) : (g_ramdisk.pezik[rd_slot(r)].connected ? 1 : 0);
}

/** @brief Cesta zálohy v nastavení (INI se sbírá z této hodnoty). */
static const char *rd_path(en_RD r)
{
    return (r == RD_R18) ? g_ramdisk.std.filepath : g_ramdisk.pezik[rd_slot(r)].filepath;
}

/** @brief Paměť RAM disku. */
static guint8 *rd_mem(en_RD r)
{
    return (r == RD_R18) ? g_ramdisk.std.user.memory : g_ramdisk.pezik[rd_slot(r)].memory;
}

/** @brief Odpojení jako zásah z menu; vrací rc. */
static int rd_disconnect(en_RD r)
{
    if (r == RD_R18) {
        ramdisk_request_disconnect_all();
    } else {
        const st_RAMDISKPEZIK *p = &g_ramdisk.pezik[rd_slot(r)];
        char path[1024];
        g_strlcpy(path, p->filepath ? p->filepath : "", sizeof(path));
        ramdisk_request_pezik_init(rd_slot(r), 0, 1, PEZIK_BACKUPED_YES, path, false);
    }
    return poll_last_rc();
}

/** @brief Připojí RAM disk se zálohou A (31h) a zapíše 5Ah na adresu 0. */
static void rd_setup_a(en_RD r)
{
    make_file(s_a, 0x31, rd_len(r));
    TEST_ASSERT_EQUAL_INT(0, rd_select(r, s_a));
    TEST_ASSERT_TRUE(rd_connected(r));
    rd_mem(r)[0] = V_WRITE;
}

/**
 * @brief R1 změna zálohy A -> B, B existuje a je čitelná (42h).
 *
 * Očekávání: rc 0, paměť = B; A dostane 5Ah; po odpojení je B beze změny.
 */
static void r_change_readable(en_RD r)
{
    rd_setup_a(r);
    make_file(s_b, 0x42, rd_len(r));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rd_select(r, s_b), "switch");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x42, rd_mem(r)[0], "the memory holds B");
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(r));
    check_fill(s_b, rd_len(r), rd_len(r), 0x42, 0x42, "B after disconnect");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, file_byte(s_a, 0), "A has the last write");
}

/**
 * @brief R2 změna zálohy A -> B, B dočasně nečitelná (N19).
 *
 * Očekávání (dvě fáze, čtení předem): rc < 0, připojený s pamětí A (5Ah)
 * a cestou A; po odemčení a odpojení je B beze změny a A má 5Ah.
 */
static void r_change_locked(en_RD r)
{
    rd_setup_a(r);
    make_file(s_b, 0x42, rd_len(r));
    lock_file(s_b);
    int rc = rd_select(r, s_b);
    unlock_file(s_b);
    TEST_ASSERT_TRUE_MESSAGE(rc < 0, "the switch is refused");
    TEST_ASSERT_TRUE_MESSAGE(rd_connected(r), "still connected");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_a, rd_path(r), "the backup path (INI) is A");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, rd_mem(r)[0], "the memory is kept");
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(r));
    check_fill(s_b, rd_len(r), rd_len(r), 0x42, 0x42, "B after disconnect");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, file_byte(s_a, 0), "A has the last write");
}

/**
 * @brief R3 změna zálohy A -> B, B chybí.
 *
 * Očekávání: rc 0, paměť FFh; po odpojení je B celá FFh, A má 5Ah.
 */
static void r_change_missing(en_RD r)
{
    rd_setup_a(r);
    g_remove(s_b);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rd_select(r, s_b), "switch");
    TEST_ASSERT_EQUAL_HEX8(0xFF, rd_mem(r)[0]);
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(r));
    check_fill(s_b, rd_len(r), rd_len(r), 0xFF, 0xFF, "B after disconnect");
    TEST_ASSERT_EQUAL_HEX8(V_WRITE, file_byte(s_a, 0));
}

/**
 * @brief R4 změna zálohy A -> B, B kratší (4 KiB 42h).
 *
 * Očekávání: rc 0, paměť = B a zbytek FFh; po odpojení B plné délky
 * (42h, pak FFh), A má 5Ah.
 */
static void r_change_shorter(en_RD r)
{
    rd_setup_a(r);
    make_file(s_b, 0x42, 4096);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rd_select(r, s_b), "switch");
    TEST_ASSERT_EQUAL_HEX8(0x42, rd_mem(r)[0]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, rd_mem(r)[4096]);
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(r));
    check_fill(s_b, rd_len(r), 4096, 0x42, 0xFF, "B after disconnect");
    TEST_ASSERT_EQUAL_HEX8(V_WRITE, file_byte(s_a, 0));
}

/**
 * @brief R5 připojení odpojeného RAM disku se zálohou dočasně nečitelnou.
 *
 * Očekávání (čtení předem): rc < 0, zůstane odpojený; po odemčení
 * a odpojení všeho je záloha beze změny.
 */
static void r_connect_locked(en_RD r)
{
    make_file(s_a, 0x31, rd_len(r));
    lock_file(s_a);
    int rc = rd_select(r, s_a);
    int conn = rd_connected(r);
    unlock_file(s_a);
    TEST_ASSERT_TRUE_MESSAGE(rc < 0, "connecting is refused");
    TEST_ASSERT_FALSE_MESSAGE(conn, "stays disconnected");
    ramdisk_request_disconnect_all();
    (void) poll_last_rc();
    check_fill(s_a, rd_len(r), rd_len(r), 0x31, 0x31, "the backup is unchanged");
}

/**
 * @brief R6 odpojení, záloha A jen pro čtení.
 *
 * Očekávání: rc < 0, připojený s pamětí; po zpřístupnění odpojení uloží 5Ah.
 */
static void r_disconnect_unwritable(en_RD r)
{
    rd_setup_a(r);
    set_readonly_attr(s_a, 1);
    int rc = rd_disconnect(r);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_TRUE_MESSAGE(rc < 0, "the disconnect is refused");
    TEST_ASSERT_TRUE(rd_connected(r));
    TEST_ASSERT_EQUAL_HEX8(V_WRITE, rd_mem(r)[0]);
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(r));
    TEST_ASSERT_EQUAL_HEX8(V_WRITE, file_byte(s_a, 0));
}

/** @brief Médium RAM disku pro záznam selhání. */
static en_MEDIA_UNSAVED_KIND rd_kind(en_RD r)
{
    return (r == RD_R18) ? MEDIA_UNSAVED_KIND_MZ1R18 : MEDIA_UNSAVED_KIND_PEZIK;
}

/** @brief Číslo média RAM disku pro záznam selhání. */
static int rd_index(en_RD r)
{
    return (r == RD_R18) ? 0 : rd_slot(r);
}

/**
 * @brief R10 odpojení se zálohou jen pro čtení a výslovným zahozením (U2).
 *
 * Očekávání: odpojení se odmítne (akce DISCONNECT, médium a soubor A);
 * zopakování se zahozením odpojí, A zůstane 31h.
 * Na `dd61bfc0f` výslovné zahození neexistovalo.
 */
static void r_disconnect_discard(en_RD r)
{
    rd_setup_a(r);
    set_readonly_attr(s_a, 1);
    TEST_ASSERT_TRUE_MESSAGE(rd_disconnect(r) < 0, "the disconnect is refused");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_DISCONNECT, rd_kind(r), rd_index(r), s_a);
    int rc = resubmit_discard(&u);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "disconnect without saving");
    TEST_ASSERT_FALSE_MESSAGE(rd_connected(r), "disconnected");
    check_fill(s_a, rd_len(r), rd_len(r), 0x31, 0x31, "A is unchanged");
}

/**
 * @brief R11 změna zálohy A -> B, A jen pro čtení, pak výslovné zahození (U2).
 *
 * Očekávání: změna se odmítne (akce CHANGE), paměť A (5Ah) a cesta A
 * zůstanou; zopakování se zahozením připojí B (42h), A zůstane 31h.
 */
static void r_change_unwritable_discard(en_RD r)
{
    rd_setup_a(r);
    make_file(s_b, 0x42, rd_len(r));
    set_readonly_attr(s_a, 1);
    TEST_ASSERT_TRUE_MESSAGE(rd_select(r, s_b) < 0, "the change is refused");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_a, rd_path(r), "the backup path (INI) is A");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, rd_mem(r)[0], "the memory is kept");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_CHANGE, rd_kind(r), rd_index(r), s_a);
    int rc = resubmit_discard(&u);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "change without saving");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_b, rd_path(r), "the backup path is B");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x42, rd_mem(r)[0], "the memory holds B");
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(r));
    check_fill(s_a, rd_len(r), rd_len(r), 0x31, 0x31, "A is unchanged");
    check_fill(s_b, rd_len(r), rd_len(r), 0x42, 0x42, "B after disconnect");
}

/**
 * @brief R11b zastaralý souhlas: odpojení se zahozením potvrzené až po změně zálohy A -> B.
 *
 * A je jen pro čtení, odpojení se odmítne (dialog). Než uživatel dialog
 * potvrdí, A jde zase zapsat a změna zálohy na B se provede (A dostane
 * 5Ah); paměť dostane 6Ah a B je jen pro čtení. Očekávání: potvrzení
 * starého dialogu se neprovede, RAM disk zůstane připojený se zálohou B
 * a pamětí 6Ah, soubor B se nezmění; po zpřístupnění B odpojení 6Ah uloží.
 * S vypnutým ověřením souhlasu (sonda) se potvrzení provede (DEVICE_REQ_DONE).
 */
static void r_stale_consent_backup(en_RD r)
{
    rd_setup_a(r);
    make_file(s_b, 0x42, rd_len(r));
    set_readonly_attr(s_a, 1);
    TEST_ASSERT_TRUE_MESSAGE(rd_disconnect(r) < 0, "the disconnect is refused");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_DISCONNECT, rd_kind(r), rd_index(r), s_a);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rd_select(r, s_b), "switch to B");
    rd_mem(r)[0] = V_OWN;
    set_readonly_attr(s_b, 1);
    submit_stale_discard(&u);
    set_readonly_attr(s_b, 0);
    TEST_ASSERT_TRUE_MESSAGE(rd_connected(r), "still connected");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_b, rd_path(r), "the backup path is B");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_OWN, rd_mem(r)[0], "the memory is kept");
    check_fill(s_b, rd_len(r), rd_len(r), 0x42, 0x42, "B is unchanged");
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(r));
    check_fill(s_b, rd_len(r), 1, V_OWN, 0x42, "B after disconnect has the change");
    check_fill(s_a, rd_len(r), 1, V_WRITE, 0x31, "A has the change saved at the switch");
}

/**
 * @brief R12 Pezik se zálohou přepnutý na Pezik bez zálohy (U3, okno Pezik Settings).
 *
 * Očekávání: rc 0, Pezik připojený bez zálohy s pamětí (5Ah), dosavadní
 * záloha A má poslední zápis 5Ah; odpojení A už nemění.
 * Na `dd61bfc0f` měla A dál 31h (poslední změny se ztratily).
 */
static void r_pezik_backup_off(en_RD r)
{
    rd_setup_a(r);
    ramdisk_request_pezik_init(rd_slot(r), 1, 1, PEZIK_BACKUPED_NO, s_a, false);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, poll_last_rc(), "switch to no backup");
    TEST_ASSERT_TRUE(rd_connected(r));
    TEST_ASSERT_EQUAL_INT_MESSAGE(PEZIK_BACKUPED_NO, g_ramdisk.pezik[rd_slot(r)].backuped, "without backup");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, rd_mem(r)[0], "the memory is kept");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, file_byte(s_a, 0), "A has the last write");
    rd_mem(r)[0] = V_OWN;
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(r));
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, file_byte(s_a, 0), "A is no longer written");
}

/**
 * @brief R13 jako R12 přes nastavení při startu (ramdisk_pezik_init(), INI) a s prázdnou cestou (U3).
 *
 * Očekávání: návrat 1, A má 5Ah, Pezik dál připojený bez zálohy.
 */
static void r_pezik_backup_off_ini(en_RD r)
{
    rd_setup_a(r);
    char empty[1] = "";
    TEST_ASSERT_EQUAL_INT(1, ramdisk_pezik_init(rd_slot(r), RAMDISK_CONNECTED, 1, PEZIK_BACKUPED_YES, empty));
    TEST_ASSERT_TRUE(rd_connected(r));
    TEST_ASSERT_EQUAL_INT(PEZIK_BACKUPED_NO, g_ramdisk.pezik[rd_slot(r)].backuped);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, file_byte(s_a, 0), "A has the last write");
}

/**
 * @brief R14 Pezik se zálohou jen pro čtení přepnutý na Pezik bez zálohy (U3 s U2).
 *
 * Očekávání: změna se odmítne (akce CHANGE), Pezik dál se zálohou A;
 * zopakování se zahozením přepne na Pezik bez zálohy, paměť (5Ah) zůstane,
 * A zůstane 31h.
 */
static void r_pezik_backup_off_unwritable(en_RD r)
{
    rd_setup_a(r);
    set_readonly_attr(s_a, 1);
    ramdisk_request_pezik_init(rd_slot(r), 1, 1, PEZIK_BACKUPED_NO, s_a, false);
    TEST_ASSERT_TRUE_MESSAGE(poll_last_rc() < 0, "the change is refused");
    TEST_ASSERT_EQUAL_INT_MESSAGE(PEZIK_BACKUPED_YES, g_ramdisk.pezik[rd_slot(r)].backuped, "still with backup");
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_CHANGE, rd_kind(r), rd_index(r), s_a);
    int rc = resubmit_discard(&u);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "change without saving");
    TEST_ASSERT_EQUAL_INT(PEZIK_BACKUPED_NO, g_ramdisk.pezik[rd_slot(r)].backuped);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, rd_mem(r)[0], "the memory is kept");
    check_fill(s_a, rd_len(r), rd_len(r), 0x31, 0x31, "A is unchanged");
}

/**
 * @brief R15 Memory Disk > Not Connected: jedno médium nejde uložit, druhé ano (U2).
 *
 * MZ-1R18 se zálohou A (jen pro čtení) a Pezik 68h se zálohou B.
 * Očekávání: odpojení se odmítne a nic se neodpojí; zahození odpojí obě,
 * Pezik svou paměť do B uloží (co jde uložit, uloží se), A zůstane 31h.
 */
static void r_disconnect_all_partial(en_RD r)
{
    (void) r;
    rd_setup_a(RD_R18);
    make_file(s_b, 0x42, PEZIK_LEN);
    TEST_ASSERT_EQUAL_INT(0, rd_select(RD_P68, s_b));
    rd_mem(RD_P68)[0] = V_OWN;
    set_readonly_attr(s_a, 1);
    ramdisk_request_disconnect_all();
    TEST_ASSERT_TRUE_MESSAGE(poll_last_rc() < 0, "the disconnect is refused");
    TEST_ASSERT_TRUE(rd_connected(RD_R18) && rd_connected(RD_P68));
    st_DEVICE_REQ_UNSAVED u;
    take_unsaved(&u, MEDIA_UNSAVED_ACTION_DISCONNECT, MEDIA_UNSAVED_KIND_MZ1R18, 0, s_a);
    int rc = resubmit_discard(&u);
    set_readonly_attr(s_a, 0);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_FALSE(rd_connected(RD_R18) || rd_connected(RD_P68));
    check_fill(s_a, IMG_LEN, IMG_LEN, 0x31, 0x31, "A is unchanged");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_OWN, file_byte(s_b, 0), "the Pezik is saved");
}

/**
 * @brief R16 Memory Disk > Not Connected: dvě média nejde uložit (M1b).
 *
 * MZ-1R18 se zálohou A a Pezik 68h se zálohou B, obě jen pro čtení.
 * Očekávání: odpojení se odmítne a dialog ukáže první médium, které uložit
 * nešlo (Pezik 68h, B). Zahození jen jeho změn zásah znovu odmítne kvůli
 * MZ-1R18 (A) a nezmění nic: oba RAM disky připojené s pamětí. Teprve
 * zahození i MZ-1R18 odpojí oba; A i B beze změny.
 * Na `34cad7474` první zahození odpojilo i MZ-1R18, jehož dialog uživatel
 * neviděl.
 */
static void r_disconnect_all_two_unwritable(en_RD r)
{
    (void) r;
    rd_setup_a(RD_R18);
    make_file(s_b, 0x42, PEZIK_LEN);
    TEST_ASSERT_EQUAL_INT(0, rd_select(RD_P68, s_b));
    rd_mem(RD_P68)[0] = V_OWN;
    set_readonly_attr(s_a, 1);
    set_readonly_attr(s_b, 1);
    ramdisk_request_disconnect_all();
    int rc1 = poll_last_rc();
    st_DEVICE_REQ_UNSAVED u1, u2;
    take_unsaved(&u1, MEDIA_UNSAVED_ACTION_DISCONNECT, MEDIA_UNSAVED_KIND_PEZIK, RAMDISK_PEZIK_68, s_b);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u1));
    int rc2 = poll_last_rc();
    int conn2 = rd_connected(RD_R18) && rd_connected(RD_P68);
    int mem2 = conn2 && (rd_mem(RD_R18)[0] == V_WRITE) && (rd_mem(RD_P68)[0] == V_OWN);
    bool again = device_request_take_unsaved(&u2);
    int rc3 = -99;
    if (again) {
        TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u2));
        rc3 = poll_last_rc();
    }
    set_readonly_attr(s_a, 0);
    set_readonly_attr(s_b, 0);
    TEST_ASSERT_TRUE_MESSAGE(rc1 < 0, "the disconnect is refused");
    TEST_ASSERT_TRUE_MESSAGE(rc2 < 0, "discarding only the Pezik is refused because of the MZ-1R18");
    TEST_ASSERT_TRUE_MESSAGE(conn2, "both RAM disks stay connected");
    TEST_ASSERT_TRUE_MESSAGE(mem2, "both memories stay");
    TEST_ASSERT_TRUE_MESSAGE(again, "a new refusal for the MZ-1R18");
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_KIND_MZ1R18, u2.error.kind);
    TEST_ASSERT_TRUE_MESSAGE(u2.args.discard.mask[MEDIA_UNSAVED_KIND_PEZIK] & (1u << RAMDISK_PEZIK_68),
                             "the Pezik discard chosen before is kept");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc3, "discarding both disconnects");
    TEST_ASSERT_FALSE(rd_connected(RD_R18) || rd_connected(RD_P68));
    check_fill(s_a, IMG_LEN, IMG_LEN, 0x31, 0x31, "A is unchanged");
    check_fill(s_b, PEZIK_LEN, PEZIK_LEN, 0x42, 0x42, "B is unchanged");
}

/**
 * @brief R17 dva souhlasy (Pezik 68h, MZ-1R18), první mezitím zastaral: nic se nezmění.
 *
 * Jako R16 až po druhý dialog (MZ-1R18). Než uživatel druhý dialog potvrdí,
 * Pezik 68h se odpojí (B se uloží) a připojí znovu se zálohou B, paměť
 * dostane 77h a B je jen pro čtení. Očekávání: potvrzení druhého dialogu
 * (souhlas s Pezikem je ze starého připojení) se neprovede: oba RAM disky
 * zůstanou připojené s pamětí, A ani B se nezmění.
 */
static void r_disconnect_all_first_stale(en_RD r)
{
    (void) r;
    rd_setup_a(RD_R18);
    make_file(s_b, 0x42, PEZIK_LEN);
    TEST_ASSERT_EQUAL_INT(0, rd_select(RD_P68, s_b));
    rd_mem(RD_P68)[0] = V_OWN;
    set_readonly_attr(s_a, 1);
    set_readonly_attr(s_b, 1);
    ramdisk_request_disconnect_all();
    TEST_ASSERT_TRUE_MESSAGE(poll_last_rc() < 0, "the disconnect is refused");
    st_DEVICE_REQ_UNSAVED u1, u2;
    take_unsaved(&u1, MEDIA_UNSAVED_ACTION_DISCONNECT, MEDIA_UNSAVED_KIND_PEZIK, RAMDISK_PEZIK_68, s_b);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u1));
    TEST_ASSERT_TRUE_MESSAGE(poll_last_rc() < 0, "discarding only the Pezik is refused because of the MZ-1R18");
    take_unsaved(&u2, MEDIA_UNSAVED_ACTION_DISCONNECT, MEDIA_UNSAVED_KIND_MZ1R18, 0, s_a);
    /* Pezik 68h: uložit, odpojit, připojit znovu se zálohou B a změnit */
    set_readonly_attr(s_b, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rd_disconnect(RD_P68), "disconnect the Pezik, B is saved");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rd_select(RD_P68, s_b), "connect the Pezik again");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_OWN, rd_mem(RD_P68)[0], "the Pezik is loaded from B");
    rd_mem(RD_P68)[0] = 0x77;
    set_readonly_attr(s_b, 1);
    submit_stale_discard(&u2);
    set_readonly_attr(s_a, 0);
    set_readonly_attr(s_b, 0);
    TEST_ASSERT_TRUE_MESSAGE(rd_connected(RD_R18) && rd_connected(RD_P68), "both RAM disks stay connected");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, rd_mem(RD_R18)[0], "the MZ-1R18 memory stays");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x77, rd_mem(RD_P68)[0], "the Pezik memory stays");
    check_fill(s_a, IMG_LEN, IMG_LEN, 0x31, 0x31, "A is unchanged");
    check_fill(s_b, PEZIK_LEN, 1, V_OWN, 0x42, "B has only the change saved at the disconnect");
}

/**
 * @brief Příprava převzetí RAM diskem: Quick Disk zapisuje A, RAM disk ustoupí (start z INI).
 */
static void r_takeover_setup(en_RD r)
{
    make_file(s_a, 0x31, rd_len(r));
    drv_insert(DRV_QD, MODE_CACHED, s_a);
    TEST_ASSERT_TRUE(drv_mounted(DRV_QD) && !drv_ro(DRV_QD));
    if (r == RD_R18) ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_a);
    else ramdisk_pezik_init(rd_slot(r), RAMDISK_CONNECTED, 1, PEZIK_BACKUPED_YES, s_a);
    TEST_ASSERT_TRUE(rd_connected(r));
    TEST_ASSERT_EQUAL_INT_MESSAGE(V_WRITE, V_WRITE, "setup");
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(DRV_QD, 1, V_WRITE));
    drv_eject(DRV_QD);
    TEST_ASSERT_EQUAL_HEX8(V_WRITE, file_byte(s_a, 1));
}

/**
 * @brief R7 převzetí RAM diskem po odchodu Quick Disku, záloha čitelná.
 *
 * Očekávání: výslovná volba téže zálohy rc 0, paměť načtená znovu (bajt 1
 * = 5Ah); zápis 6Ah na adresu 0; po odpojení má soubor oba bajty.
 */
static void r_takeover_left(en_RD r)
{
    r_takeover_setup(r);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rd_select(r, s_a), "explicit choice");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, rd_mem(r)[1], "the memory is read again");
    rd_mem(r)[0] = V_OWN;
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(r));
    TEST_ASSERT_EQUAL_HEX8(V_OWN, file_byte(s_a, 0));
    TEST_ASSERT_EQUAL_HEX8(V_WRITE, file_byte(s_a, 1));
}

/**
 * @brief R8 převzetí RAM diskem po odchodu Quick Disku, záloha dočasně nečitelná.
 *
 * Očekávání: výslovná volba se odmítne (rc < 0), RAM disk dál nezapisuje
 * (záloha odpojená); po odemčení a odpojení má soubor jen zápis Quick
 * Disku (bajt 0 původní 31h).
 */
static void r_takeover_locked(en_RD r)
{
    r_takeover_setup(r);
    lock_file(s_a);
    int rc = rd_select(r, s_a);
    unlock_file(s_a);
    TEST_ASSERT_TRUE_MESSAGE(rc < 0, "the explicit choice is refused");
    rd_mem(r)[0] = V_OWN;
    (void) rd_disconnect(r);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x31, file_byte(s_a, 0), "the stale copy is not written");
    TEST_ASSERT_EQUAL_HEX8(V_WRITE, file_byte(s_a, 1));
}


/**
 * @brief R9 nové svázání zálohy po snapshotu, záloha dočasně nečitelná (N19).
 *
 * Snapshot zálohu odpojil (prvek `backup_detached` 1), další snapshot ji
 * svazuje zpět a paměť se má znovu načíst ze souboru. Očekávání: nečitelná
 * záloha paměť nezmění (5Ah zůstane), záloha zůstane odpojená a odpojení
 * RAM disku soubor nepřepíše (po odemčení celý 31h).
 */
static void r_rebind_locked(en_RD r)
{
    rd_setup_a(r);
    if (r == RD_R18) ramdisk_std_load_backup_binding(1);
    else ramdisk_pezik_load_backup_binding(rd_slot(r), 1);
    lock_file(s_a);
    if (r == RD_R18) ramdisk_std_load_backup_binding(0);
    else ramdisk_pezik_load_backup_binding(rd_slot(r), 0);
    unlock_file(s_a);
    const int detached = (r == RD_R18) ? g_ramdisk.std.backup_detached : g_ramdisk.pezik[rd_slot(r)].backup_detached;
    TEST_ASSERT_TRUE_MESSAGE(detached != 0, "the backup stays detached");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, rd_mem(r)[0], "the memory is kept");
    (void) rd_disconnect(r);
    check_fill(s_a, rd_len(r), rd_len(r), 0x31, 0x31, "the backup is not overwritten");
}

/* ------------------------------------------------------------------ */
/* E28: předání se čtením hned, nepřístupný adresář                     */
/* ------------------------------------------------------------------ */

/**
 * @brief D22 předání na stejnou adresu: druhé médium čte hned při předání (N23).
 *
 * @p d zapíše 5Ah na OFF_OWN a zapne ochranu; druhá mechanika (CACHED) se
 * hned potom vloží (převezme zápis) a přečte OFF_OWN, zapíše tam 6Ah
 * a vysune se; pak se vysune @p d.
 * Očekávání: CACHED a DIRECT: druhá mechanika vidí 5Ah (zápis je fyzicky
 * v souboru už při předání); DISCARD: původní bajt. Soubor nakonec má na
 * OFF_OWN 6Ah (vysunutí chráněné mechaniky nic nepřepíše).
 * @param d Mechanika, která soubor předává.
 * @param m Její režim úložiště.
 */
static void d_handover_same_addr(en_DRV d, en_MODE m)
{
    en_DRV o = other_of(d);
    drv_insert(d, m, s_a);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(d, OFF_OWN, V_WRITE));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_protect(d, 1), "protect");
    drv_insert(o, MODE_CACHED, s_a);
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(o) && !drv_ro(o), "the other drive takes the file over");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE((m == MODE_DISCARD) ? orig_byte(OFF_OWN) : V_WRITE, drv_read(o, OFF_OWN),
                                   "the other drive reads the last write at the handover");
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(o, OFF_OWN, V_OWN));
    drv_eject(o);
    drv_eject(d);
    check_a(OFF_OWN, V_OWN, (size_t) -1, 0, "after eject of both: the write of the last owner");
}

/**
 * @brief R10 převzetí RAM diskem hned po zapnutí ochrany Quick Disku DIRECT, stejná adresa (N23).
 *
 * Quick Disk DIRECT zapíše 5Ah na OFF_OWN a zapne ochranu; RAM disk hned
 * zvolí tentýž soubor. Očekávání: paměť RAM disku má 5Ah; RAM disk tam
 * zapíše 6Ah a odpojí se; vysunutí chráněného Quick Disku soubor nepřepíše
 * (OFF_OWN = 6Ah).
 * @param r RAM disk (MZ-1R18; Pezik má zálohu delší než obraz Quick Disku).
 */
static void r_handover_qd_direct(en_RD r)
{
    make_file(s_a, 0x42, rd_len(r));
    drv_insert(DRV_QD, MODE_DIRECT, s_a);
    TEST_ASSERT_TRUE(drv_mounted(DRV_QD) && !drv_ro(DRV_QD));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, drv_write(DRV_QD, OFF_OWN, V_WRITE));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drv_protect(DRV_QD, 1), "protect");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rd_select(r, s_a), "the RAM disk takes the file over");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, rd_mem(r)[OFF_OWN], "the RAM disk reads the last write at the handover");
    rd_mem(r)[OFF_OWN] = V_OWN;
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(r));
    drv_eject(DRV_QD);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_OWN, file_byte(s_a, OFF_OWN), "the write of the last owner stays");
}

/** @brief Zápis bajtu 0 banky 0 přes porty MZ-1R18 (overlay karty). @param v Bajt. */
static void port_write0(guint8 v)
{
    ramdisk_std_write_byte(0xE9, 0);
    ramdisk_std_write_byte(0xEB, 0);
    ramdisk_std_write_byte(0xEA, v);
}

/**
 * @brief R11 Pezik 0E8h převezme soubor, který je zároveň obrazem overlay karty (N22).
 *
 * Overlay karty (týž soubor jako záloha Peziku, 42h) má neuložený zápis
 * 5Ah na adrese 0; Pezik 0E8h se připojí z okna nastavení (@p menu 0) nebo
 * z menu (@p menu 1, záloha nastavená předem). Očekávání: rc 0, overlay
 * odpojený, Pezik vidí 5Ah (záloha se předčte až po uložení overlay)
 * a po odpojení Peziku má soubor 5Ah.
 * @param menu 1 = připojení z menu, 0 = z okna nastavení.
 */
static void card_overlay_handover(int menu)
{
    const int slot = RAMDISK_PEZIK_E8;
    make_file(s_a, 0x42, PEZIK_LEN);
    if (menu) {
        ramdisk_request_pezik_init(slot, 0, 1, PEZIK_BACKUPED_YES, s_a, false);
        TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    }
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(s_a, RAMDISK_SIZE_512, 0));
    port_write0(V_WRITE);
    if (menu) ramdisk_request_pezik_connect(slot);
    else ramdisk_request_pezik_init(slot, 1, 1, PEZIK_BACKUPED_YES, s_a, false);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, poll_last_rc(), "Pezik connects");
    TEST_ASSERT_NULL_MESSAGE(g_ramdisk.std.ext_filepath, "the card overlay is released");
    TEST_ASSERT_TRUE(g_ramdisk.pezik[slot].connected);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, g_ramdisk.pezik[slot].memory[0], "Pezik sees the last card write");
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(RD_PE8));
    check_fill(s_a, PEZIK_LEN, 1, V_WRITE, 0x42, "after Pezik disconnect");
}

/** @brief R11a připojení Peziku 0E8h z okna nastavení. @param r RAM disk (Pezik 0E8h). */
static void r_card_overlay_settings(en_RD r) { (void) r; card_overlay_handover(0); }

/** @brief R11b připojení Peziku 0E8h z menu. @param r RAM disk (Pezik 0E8h). */
static void r_card_overlay_menu(en_RD r) { (void) r; card_overlay_handover(1); }

/**
 * @brief R12 změna zálohy A -> B, adresář B dočasně nepřístupný (EACCES, N24).
 *
 * Jen mimo Windows (adresář bez práva průchodu; běžný uživatel, ne root).
 * Ve Windows má každý uživatel právo obejít kontrolu průchodu adresářem,
 * odepřený průchod soubor neskryje; buňka se tam přeskočí.
 * Očekávání: existence B nejde zjistit, zásah se odmítne (rc < 0),
 * připojený s pamětí A; po zpřístupnění a odpojení je B beze změny a A
 * má 5Ah.
 * @param r RAM disk.
 */
static void r_change_eacces(en_RD r)
{
#ifdef G_OS_WIN32
    (void) r;
    TEST_IGNORE_MESSAGE("A directory without traverse permission cannot be simulated on Windows (WSL/Linux only)");
#else
    char name[32];
    snprintf(name, sizeof(name), "d%03u", s_cell);
    char *dir = g_build_filename(s_dir, name, NULL);
    char *b = g_build_filename(dir, "b.img", NULL);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(dir, 0700));
    rd_setup_a(r);
    make_file(b, 0x42, rd_len(r));
    TEST_ASSERT_EQUAL_INT(0, g_chmod(dir, 0600));
    errno = 0;
    const int acc = g_access(b, F_OK);
    const int acc_errno = errno;
    int rc = rd_select(r, b);
    TEST_ASSERT_EQUAL_INT(0, g_chmod(dir, 0700));
    if (acc == 0 || acc_errno != EACCES) {
        g_remove(b);
        g_rmdir(dir);
        g_free(b);
        g_free(dir);
        TEST_IGNORE_MESSAGE("the directory stays accessible (running as root?)");
    }
    TEST_ASSERT_TRUE_MESSAGE(rc < 0, "the switch is refused");
    TEST_ASSERT_TRUE_MESSAGE(rd_connected(r), "still connected");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_a, rd_path(r), "the backup path (INI) is A");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, rd_mem(r)[0], "the memory is kept");
    TEST_ASSERT_EQUAL_INT(0, rd_disconnect(r));
    check_fill(b, rd_len(r), rd_len(r), 0x42, 0x42, "B after disconnect");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(V_WRITE, file_byte(s_a, 0), "A has the last write");
    g_remove(b);
    g_rmdir(dir);
    g_free(b);
    g_free(dir);
#endif
}

/* ------------------------------------------------------------------ */
/* Buňky                                                               */
/* ------------------------------------------------------------------ */

/** @brief Definuje buňku mechaniky se jménem `test_PRECHOD_MECHANIKA_REZIM`. */
#define DCELL(fn, drv, mode) \
    void test_##fn##_##drv##_##mode(void) \
    { \
        en_DRV d_ = (strcmp(#drv, "qd") == 0) ? DRV_QD : DRV_FDD; \
        if (d_ == DRV_QD) make_file(s_a, 0x42, IMG_LEN); else write_test_dsk(s_a); \
        remember_orig(); \
        d_##fn(d_, MODE_##mode); \
    }

/** @brief Buňka ve všech třech režimech u obou mechanik. */
#define DCELL6(fn) \
    DCELL(fn, qd, CACHED) DCELL(fn, qd, DIRECT) DCELL(fn, qd, DISCARD) \
    DCELL(fn, fdd, CACHED) DCELL(fn, fdd, DIRECT) DCELL(fn, fdd, DISCARD)

/** @brief Buňka v režimech CACHED a DISCARD u obou mechanik. */
#define DCELL4(fn) \
    DCELL(fn, qd, CACHED) DCELL(fn, qd, DISCARD) DCELL(fn, fdd, CACHED) DCELL(fn, fdd, DISCARD)

/** @brief Buňka jen v jednom režimu u obou mechanik. */
#define DCELL2(fn, mode) DCELL(fn, qd, mode) DCELL(fn, fdd, mode)

DCELL6(protect_clean)
DCELL6(protect_dirty)
DCELL4(protect_dirty_unwritable)
DCELL6(protect_cycle_dirty)
DCELL6(takeover_left)
DCELL6(takeover_present)
DCELL6(takeover_locked)
DCELL4(takeover_missing)
DCELL4(takeover_shorter)
DCELL2(mode_cached_dirty, CACHED)
DCELL2(mode_cached_dirty_unwritable, CACHED)
DCELL2(save_switch, DISCARD)
DCELL2(save_switch_unwritable, DISCARD)
DCELL2(discard_switch, DISCARD)
DCELL6(eject_dirty)
DCELL6(change_file)
DCELL6(change_file_locked)
DCELL6(eject_unwritable)
DCELL2(eject_discard, CACHED)
DCELL2(change_unwritable, CACHED)
DCELL2(change_discard_writable, CACHED)
DCELL2(stale_consent_dirty, CACHED)
DCELL2(stale_consent_clean, CACHED)
DCELL2(stale_consent_same, CACHED)
DCELL(qd_disconnect_unwritable, qd, CACHED)
DCELL6(unprotect_fs_readonly)
DCELL6(protect_other_unprotect)
DCELL(shared_updated_takeover, fdd, CACHED)
DCELL(card_rosd, qd, DISCARD)
DCELL(card_rosd, fdd, DISCARD)
DCELL6(handover_same_addr)

/** @brief Definuje buňku RAM disku se jménem `test_PRECHOD_RD`. */
#define RCELL(fn, rd) \
    void test_##fn##_##rd(void) { r_##fn(RD_##rd); }

/** @brief Buňka u všech tří RAM disků. */
#define RCELL3(fn) RCELL(fn, R18) RCELL(fn, P68) RCELL(fn, PE8)

RCELL3(change_readable)
RCELL3(change_locked)
RCELL3(change_missing)
RCELL3(change_shorter)
RCELL3(connect_locked)
RCELL3(disconnect_unwritable)
RCELL(takeover_left, R18)
RCELL(takeover_left, P68)
RCELL(takeover_locked, R18)
RCELL(takeover_locked, P68)
RCELL3(rebind_locked)
RCELL(handover_qd_direct, R18)
RCELL(card_overlay_settings, PE8)
RCELL(card_overlay_menu, PE8)
RCELL3(change_eacces)
RCELL3(disconnect_discard)
RCELL3(change_unwritable_discard)
RCELL(pezik_backup_off, P68)
RCELL(pezik_backup_off, PE8)
RCELL(pezik_backup_off_ini, P68)
RCELL(pezik_backup_off_unwritable, P68)
RCELL(pezik_backup_off_unwritable, PE8)
RCELL(disconnect_all_partial, R18)
RCELL(disconnect_all_two_unwritable, R18)
RCELL3(stale_consent_backup)
RCELL(disconnect_all_first_stale, R18)


/* ------------------------------------------------------------------ */
/* Fixture                                                             */
/* ------------------------------------------------------------------ */

/** @brief Vysune obě mechaniky a vrátí jejich volby do výchozích. */
static void media_reset(void)
{
    if (g_qdisk.connected) qdisk_umount();
    qdisk_set_write_protected(0);
    qdisk_apply_storage_mode_switch("cached");
    fdc_umount(&g_fdc[FDC0], 0);
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
}

/** @brief Před buňkou: RAM disky odpojené, mechaniky prázdné, soubory pryč. */
void setUp(void)
{
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
    (void) ramdisk_std_detach_external();
    RAMDISK_DISCONNECT_ALL();
    s_saved_fdc_connected = g_fdc[FDC0].connected;
    g_fdc[FDC0].connected = FDC_CONNECTED;
    media_reset();
    s_cell++;
    g_free(s_a);
    g_free(s_b);
    char name[32];
    snprintf(name, sizeof(name), "a%03u.img", s_cell);
    s_a = g_build_filename(s_dir, name, NULL);
    snprintf(name, sizeof(name), "b%03u.img", s_cell);
    s_b = g_build_filename(s_dir, name, NULL);
}

/** @brief Po buňce: zámky pryč, média odpojená (soubory se mohou přepsat, testu už nevadí). */
void tearDown(void)
{
#ifdef G_OS_WIN32
    if (s_lock != INVALID_HANDLE_VALUE) CloseHandle(s_lock);
    s_lock = INVALID_HANDLE_VALUE;
#endif
    g_chmod(s_a, 0666);
    g_chmod(s_b, 0666);
    (void) ramdisk_std_detach_external();
    RAMDISK_DISCONNECT_ALL();
    media_reset();
    g_fdc[FDC0].connected = s_saved_fdc_connected;
    device_request_clear();
}


/** @brief Spustí buňky jednoho přechodu u obou mechanik ve třech režimech. */
#define RUN6(fn) \
    RUN_TEST(test_##fn##_qd_CACHED); RUN_TEST(test_##fn##_qd_DIRECT); RUN_TEST(test_##fn##_qd_DISCARD); \
    RUN_TEST(test_##fn##_fdd_CACHED); RUN_TEST(test_##fn##_fdd_DIRECT); RUN_TEST(test_##fn##_fdd_DISCARD)
/** @brief Spustí buňky v režimech CACHED a DISCARD. */
#define RUN4(fn) \
    RUN_TEST(test_##fn##_qd_CACHED); RUN_TEST(test_##fn##_qd_DISCARD); \
    RUN_TEST(test_##fn##_fdd_CACHED); RUN_TEST(test_##fn##_fdd_DISCARD)
/** @brief Spustí buňky jednoho režimu u obou mechanik. */
#define RUN2(fn, mode) RUN_TEST(test_##fn##_qd_##mode); RUN_TEST(test_##fn##_fdd_##mode)
/** @brief Spustí buňky u tří RAM disků. */
#define RUNR3(fn) RUN_TEST(test_##fn##_R18); RUN_TEST(test_##fn##_P68); RUN_TEST(test_##fn##_PE8)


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
    s_dir = g_dir_make_tmp("mztest-mediatr-XXXXXX", NULL);

    UNITY_BEGIN();
    RUN6(protect_clean);
    RUN6(protect_dirty);
    RUN4(protect_dirty_unwritable);
    RUN6(protect_cycle_dirty);
    RUN6(takeover_left);
    RUN6(takeover_present);
    RUN6(takeover_locked);
    RUN4(takeover_missing);
    RUN4(takeover_shorter);
    RUN2(mode_cached_dirty, CACHED);
    RUN2(mode_cached_dirty_unwritable, CACHED);
    RUN2(save_switch, DISCARD);
    RUN2(save_switch_unwritable, DISCARD);
    RUN2(discard_switch, DISCARD);
    RUN6(eject_dirty);
    RUN6(change_file);
    RUN6(change_file_locked);
    RUN6(unprotect_fs_readonly);
    RUN6(protect_other_unprotect);
    RUN_TEST(test_shared_updated_takeover_fdd_CACHED);
    RUN_TEST(test_card_rosd_qd_DISCARD);
    RUN_TEST(test_card_rosd_fdd_DISCARD);
    RUN6(handover_same_addr);
    RUNR3(change_readable);
    RUNR3(change_locked);
    RUNR3(change_missing);
    RUNR3(change_shorter);
    RUNR3(connect_locked);
    RUNR3(disconnect_unwritable);
    RUN_TEST(test_takeover_left_R18);
    RUN_TEST(test_takeover_left_P68);
    RUN_TEST(test_takeover_locked_R18);
    RUN_TEST(test_takeover_locked_P68);
    RUNR3(rebind_locked);
    RUN_TEST(test_handover_qd_direct_R18);
    RUN_TEST(test_card_overlay_settings_PE8);
    RUN_TEST(test_card_overlay_menu_PE8);
    RUNR3(change_eacces);
    /* media-unsaved M1 */
    RUN6(eject_unwritable);
    RUN2(eject_discard, CACHED);
    RUN2(change_unwritable, CACHED);
    RUN2(change_discard_writable, CACHED);
    RUN_TEST(test_qd_disconnect_unwritable_qd_CACHED);
    RUNR3(disconnect_discard);
    RUNR3(change_unwritable_discard);
    RUN_TEST(test_pezik_backup_off_P68);
    RUN_TEST(test_pezik_backup_off_PE8);
    RUN_TEST(test_pezik_backup_off_ini_P68);
    RUN_TEST(test_pezik_backup_off_unwritable_P68);
    RUN_TEST(test_pezik_backup_off_unwritable_PE8);
    RUN_TEST(test_disconnect_all_partial_R18);
    RUN_TEST(test_disconnect_all_two_unwritable_R18);
    /* rc-fixes etapa 1: zastaralý souhlas se zahozením */
    RUN2(stale_consent_dirty, CACHED);
    RUN2(stale_consent_clean, CACHED);
    RUN2(stale_consent_same, CACHED);
    RUNR3(stale_consent_backup);
    RUN_TEST(test_disconnect_all_first_stale_R18);
    int result = UNITY_END();

    GDir *dir = g_dir_open(s_dir, 0, NULL);
    if (dir) {
        const gchar *n;
        while ((n = g_dir_read_name(dir)) != NULL) {
            gchar *f = g_build_filename(s_dir, n, NULL);
            g_chmod(f, 0666);
            g_remove(f);
            g_free(f);
        }
        g_dir_close(dir);
    }
    g_rmdir(s_dir);
    g_free(s_a);
    g_free(s_b);
    g_free(s_dir);
    g_free(s_orig);
    mztest_teardown();
    return result;
}
