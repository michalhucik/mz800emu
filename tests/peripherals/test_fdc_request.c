/**
 * @file test_fdc_request.c
 * @brief Zásahy GUI do FDC přes emu vlákno (fdc_request.h).
 *
 * Menu FD Controller, Alt+1..4 a file chooser mountu dřív měnily FDC
 * přímo z UI vlákna. Test ověřuje, že každý zásah fdc_request_* jen
 * zařadí požadavek a stav FDC změní až device_request_poll() (emu
 * vlákno), že se při aktivním replay neprovede a že neplatné argumenty
 * se nezařadí:
 *  - připojení řadiče, HD Patch, BUS translation,
 *  - mount a umount DSK obrazu, mount do odpojeného řadiče,
 *  - read-only a režim úložiště s remountem, sync,
 *  - souhlas se zahozením neuložitelných změn (dialog "Eject without
 *    saving") platí jen pro vložení, které dialog ukázal (sonda A/B
 *    z předvydávací revize): po výměně za B, i za čisté B, po vysunutí
 *    a vložení téhož A (cesta i pevný odkaz) a u dvou souhlasů, z nichž
 *    první zastaral, se zásah neprovede (DEVICE_REQ_REJECTED_MEDIA_CHANGED);
 *    platný souhlas zásah dokončí. Soubory se ověřují celé (délka, obsah).
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#ifdef G_OS_WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "device_request.h"
#include "replay.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/fdc/fdc_request.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"

/** @brief Dočasný adresář testu. */
static char *s_tmpdir = NULL;
/** @brief Cesta testovacího DSK v s_tmpdir. */
static char *s_dsk = NULL;
/** @brief Uložené `connected` obou řadičů (obnova v tearDown). */
static unsigned s_saved_connected[FDC_INSTANCE_COUNT];


/** @brief Zapíše malý DSK (2 stopy, 16 x 256 B) do souboru. */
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


/** @brief Vyzvedne jeden výsledek a vrátí jeho stav (selže bez výsledku). */
static st_DEVICE_REQ_RESULT take_one(void)
{
    st_DEVICE_REQ_RESULT res;
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    return res;
}


void setUp(void)
{
    if (!g_file_test(s_dsk, G_FILE_TEST_EXISTS)) write_test_dsk(s_dsk);
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
    for (unsigned i = 0; i < FDC_INSTANCE_COUNT; i++) s_saved_connected[i] = g_fdc[i].connected;
    g_fdc[FDC0].connected = FDC_CONNECTED;
}

void tearDown(void)
{
    for (unsigned d = 0; d < FDC_NUM_DRIVES; d++)
        if (fdc_test_drive_id_mounted(&g_fdc[FDC0], d)) fdc_umount(&g_fdc[FDC0], d);
    for (unsigned i = 0; i < FDC_INSTANCE_COUNT; i++) g_fdc[i].connected = s_saved_connected[i];
    g_fdc[FDC0].hd_patch = 1;
    g_fdc[FDC0].bus_xlate = FDC_BUS_XLATE_INVERT;
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
}


/**
 * @brief Připojení řadiče, HD Patch a BUS translation se změní až v poll.
 */
void test_flags_change_only_in_poll(void)
{
    TEST_ASSERT_NOT_EQUAL_UINT32(0, fdc_request_set_connected(FDC1, 1));
    TEST_ASSERT_NOT_EQUAL_UINT32(0, fdc_request_set_hd_patch(FDC0, 0));
    TEST_ASSERT_NOT_EQUAL_UINT32(0, fdc_request_set_bus_xlate(FDC0, FDC_BUS_XLATE_PASSTHROUGH));
    g_fdc[FDC1].connected = FDC_DISCONNECTED;

    TEST_ASSERT_EQUAL_UINT(FDC_DISCONNECTED, g_fdc[FDC1].connected);
    TEST_ASSERT_EQUAL_INT(1, g_fdc[FDC0].hd_patch);
    TEST_ASSERT_EQUAL_INT(FDC_BUS_XLATE_INVERT, g_fdc[FDC0].bus_xlate);

    device_request_poll();
    TEST_ASSERT_EQUAL_UINT(FDC_CONNECTED, g_fdc[FDC1].connected);
    TEST_ASSERT_EQUAL_INT(0, g_fdc[FDC0].hd_patch);
    TEST_ASSERT_EQUAL_INT(FDC_BUS_XLATE_PASSTHROUGH, g_fdc[FDC0].bus_xlate);
}


/**
 * @brief Neplatné argumenty se nezařadí.
 */
void test_invalid_args_not_queued(void)
{
    TEST_ASSERT_EQUAL_UINT32(0, fdc_request_mount(FDC_INSTANCE_COUNT, 0, s_dsk));
    TEST_ASSERT_EQUAL_UINT32(0, fdc_request_mount(FDC0, FDC_NUM_DRIVES, s_dsk));
    TEST_ASSERT_EQUAL_UINT32(0, fdc_request_mount(FDC0, 0, ""));
    TEST_ASSERT_EQUAL_UINT32(0, fdc_request_set_storage_mode(FDC0, 0, "bogus", false));
    TEST_ASSERT_EQUAL_UINT32(0, fdc_request_set_bus_xlate(FDC0, (en_FDC_BUS_XLATE)7));

    /* Cesta delší než argument zásahu se nesmí tiše oříznout a nasadit. */
    char long_path[DEVICE_REQUEST_STR_MAX + 8];
    memset(long_path, 'a', sizeof(long_path) - 1);
    long_path[sizeof(long_path) - 1] = '\0';
    TEST_ASSERT_EQUAL_UINT32(0, fdc_request_mount(FDC0, 0, long_path));
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
}


/**
 * @brief Mount a umount proběhnou až v poll; do odpojeného řadiče mount selže.
 */
void test_mount_umount_in_poll(void)
{
    fdc_request_mount(FDC0, 1, s_dsk);
    TEST_ASSERT_FALSE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 1));

    device_request_poll();
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 1));
    TEST_ASSERT_EQUAL_STRING(s_dsk, fdc_get_dsk_filepath(&g_fdc[FDC0], 1));
    st_DEVICE_REQ_RESULT res = take_one();
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_DONE, res.status);
    TEST_ASSERT_EQUAL_INT(0, res.rc);

    fdc_request_umount(FDC0, 1);
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 1));
    device_request_poll();
    TEST_ASSERT_FALSE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 1));
    take_one();

    g_fdc[FDC0].connected = FDC_DISCONNECTED;
    fdc_request_mount(FDC0, 2, s_dsk);
    device_request_poll();
    TEST_ASSERT_FALSE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 2));
    res = take_one();
    TEST_ASSERT_EQUAL_INT(-1, res.rc);
}


/**
 * @brief Read-only a režim úložiště zapíše a remountne emu vlákno.
 */
void test_readonly_and_storage_mode_remount(void)
{
    fdc_mount_dskfile(&g_fdc[FDC0], 0, s_dsk);
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 0));
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");

    fdc_request_set_readonly(FDC0, 0, 1);
    fdc_request_set_storage_mode(FDC0, 0, "discard", false);
    TEST_ASSERT_EQUAL_INT(0, fdc_cfg_get_readonly(&g_fdc[FDC0], 0));
    TEST_ASSERT_EQUAL_STRING("cached", fdc_cfg_get_storage_mode(&g_fdc[FDC0], 0));

    device_request_poll();
    TEST_ASSERT_EQUAL_INT(1, fdc_cfg_get_readonly(&g_fdc[FDC0], 0));
    TEST_ASSERT_EQUAL_STRING("discard", fdc_cfg_get_storage_mode(&g_fdc[FDC0], 0));
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 0));
    TEST_ASSERT_EQUAL_INT(FDC_STORAGE_DISCARD, g_fdc[FDC0].drive[0].storage_mode);

    fdc_request_sync(FDC0, 0);
    device_request_poll();
    take_one();
    take_one();
    st_DEVICE_REQ_RESULT res = take_one();
    TEST_ASSERT_EQUAL_STRING("fdc_sync", res.name);
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_DONE, res.status);

    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
}


/**
 * @brief Při aktivním replay se zásah neprovede.
 */
void test_rejected_while_replay_active(void)
{
    g_replay_mode = REPLAY_MODE_RECORDING;
    fdc_request_mount(FDC0, 3, s_dsk);
    fdc_request_set_hd_patch(FDC0, 0);
    device_request_poll();

    TEST_ASSERT_FALSE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 3));
    TEST_ASSERT_EQUAL_INT(1, g_fdc[FDC0].hd_patch);
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_REJECTED_REPLAY, take_one().status);
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_REJECTED_REPLAY, take_one().status);
}


/* ------------------------------------------------------------------ */
/* Souhlas se zahozením platí jen pro vložení, které dialog ukázal     */
/* ------------------------------------------------------------------ */

/** @brief Soubor jen pro čtení (1) nebo zapisovatelný (0). */
static void set_readonly_attr(const char *path, int ro)
{
    TEST_ASSERT_EQUAL_INT(0, g_chmod(path, ro ? 0444 : 0666));
}

/** @brief Obsah souboru (g_free); délka do @p len. */
static guint8 *file_contents(const char *path, gsize *len)
{
    gchar *data = NULL;
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, len, NULL), "the file can be read");
    return (guint8 *)data;
}

/**
 * @brief Ověří soubor: stejná délka jako @p ref a obsah @p ref, jen na @p off bajt @p v.
 * @param off Offset s jinou hodnotou ((gsize)-1 = žádný).
 */
static void check_file(const char *path, const guint8 *ref, gsize ref_len, gsize off, guint8 v, const char *what)
{
    gsize len = 0;
    guint8 *data = file_contents(path, &len);
    char msg[256];
    snprintf(msg, sizeof(msg), "%s: file length", what);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(ref_len, len, msg);
    gsize bad = 0, first = 0;
    for (gsize i = 0; i < len; i++) {
        guint8 want = (i == off) ? v : ref[i];
        if (data[i] != want) {
            if (!bad) first = i;
            bad++;
        }
    }
    snprintf(msg, sizeof(msg), "%s: %u bytes differ, first at %u", what, (unsigned)bad, (unsigned)first);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(0, bad, msg);
    g_free(data);
}

/** @brief Velikost obrazu v mechanice (kopie v paměti). */
static uint32_t drive_image_size(unsigned drive_id)
{
    const st_FDDrive *drv = &g_fdc[FDC0].drive[drive_id];
    TEST_ASSERT_TRUE(drv->handler_valid);
    TEST_ASSERT_EQUAL_INT(HANDLER_TYPE_MEMORY, drv->handler.type);
    return (uint32_t)drv->handler.spec.memspec.size;
}

/** @brief Zápis emulovaného řadiče do mechaniky FDC0 (bajt @p v na offset @p off). */
static void drive_write(unsigned drive_id, uint32_t off, guint8 v)
{
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(&g_fdc[FDC0].drive[drive_id].handler, off, &v, 1));
}

/** @brief Bajt kopie mechaniky FDC0 v paměti. */
static guint8 drive_read(unsigned drive_id, uint32_t off)
{
    guint8 v = 0;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_read(&g_fdc[FDC0].drive[drive_id].handler, off, &v, 1));
    return v;
}

/** @brief Provede zásahy a vrátí poslední výsledek. */
static st_DEVICE_REQ_RESULT poll_last(void)
{
    device_request_poll();
    st_DEVICE_REQ_RESULT res, last;
    memset(&last, 0, sizeof(last));
    bool any = false;
    while (device_request_take_result(&res)) { last = res; any = true; }
    TEST_ASSERT_TRUE_MESSAGE(any, "the request finished");
    return last;
}

/** @brief Druhý obraz B v s_tmpdir (g_free); obsah jako A. */
static char *make_b(void)
{
    char *b = g_build_filename(s_tmpdir, "b.dsk", NULL);
    g_chmod(b, 0666);
    write_test_dsk(b);
    return b;
}

/**
 * @brief Vysunutí změněného A z FDD 0 se odmítne kvůli souboru jen pro čtení; vrátí podklad dialogu.
 *
 * Mechanika FDD 0 je v režimu CACHED, A má na offsetu @p off bajt @p v
 * v paměti. Po vyzvednutí odmítnutí je A zase zapisovatelný.
 */
static void refuse_eject_a(st_DEVICE_REQ_UNSAVED *u, uint32_t off, guint8 v)
{
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_mount_dskfile(&g_fdc[FDC0], 0, s_dsk);
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 0));
    drive_write(0, off, v);
    set_readonly_attr(s_dsk, 1);
    fdc_request_umount(FDC0, 0);
    st_DEVICE_REQ_RESULT res = poll_last();
    set_readonly_attr(s_dsk, 0);
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_DONE, res.status);
    TEST_ASSERT_TRUE_MESSAGE(res.rc < 0, "the eject of A is refused");
    TEST_ASSERT_TRUE_MESSAGE(device_request_take_unsaved(u), "the dialog gets the refusal");
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_KIND_FDD, u->error.kind);
    TEST_ASSERT_EQUAL_INT(0, u->error.index);
}

/**
 * @brief Sonda A/B z revize: potvrzení starého dialogu nesmí vysunout B ani zahodit jeho změny.
 *
 * Vysunutí změněného A selže na zápisu (dialog). Pak se A uloží, do FDD 0
 * se vloží B, jeho poslední bajt se změní na 72h a soubor B je jen pro
 * čtení. Potvrzení prvního dialogu ("Eject without saving") se odmítne:
 * B zůstane vložené s 72h a příznakem změn, soubor B beze změny. Po
 * zpřístupnění souboru synchronizace uloží 72h do B.
 * Na `0f17cae85` potvrzení B vysunulo (rc 0) a na disku zůstalo FFh (výstup
 * sondy předvydávací revize); stejný test tam selhal na stavu zásahu.
 * @param dirty_b 0 = B bez změn (čisté vysunutí by jinak prošlo).
 */
static void stale_consent_other_disk(int dirty_b)
{
    gsize a_len = 0, b_len = 0;
    guint8 *a0 = file_contents(s_dsk, &a_len);
    char *b = make_b();
    guint8 *b0 = file_contents(b, &b_len);

    st_DEVICE_REQ_UNSAVED u;
    refuse_eject_a(&u, 0x200, 0x5A);
    /* A jde zase uložit: uložit a vložit B */
    fdc_request_sync(FDC0, 0);
    TEST_ASSERT_EQUAL_INT(0, poll_last().rc);
    check_file(s_dsk, a0, a_len, 0x200, 0x5A, "A is saved");
    fdc_request_mount(FDC0, 0, b);
    TEST_ASSERT_EQUAL_INT(0, poll_last().rc);
    TEST_ASSERT_EQUAL_STRING(b, fdc_get_dsk_filepath(&g_fdc[FDC0], 0));
    const uint32_t last = drive_image_size(0) - 1;
    if (dirty_b) drive_write(0, last, 0x72);
    set_readonly_attr(b, 1);

    /* potvrzení starého dialogu */
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u));
    st_DEVICE_REQ_RESULT res = poll_last();
    TEST_ASSERT_EQUAL_INT_MESSAGE(DEVICE_REQ_REJECTED_MEDIA_CHANGED, res.status, "the stale consent is not carried out");
    TEST_ASSERT_TRUE_MESSAGE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 0), "B stays inserted");
    TEST_ASSERT_EQUAL_STRING(b, fdc_get_dsk_filepath(&g_fdc[FDC0], 0));
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(dirty_b ? 0x72 : 0xFF, drive_read(0, last), "B keeps its memory");
    TEST_ASSERT_EQUAL_INT_MESSAGE(dirty_b ? 1 : 0, fdc_drive_has_unsaved_changes(&g_fdc[FDC0], 0), "the change flag of B");
    st_DEVICE_REQ_UNSAVED again;
    TEST_ASSERT_FALSE_MESSAGE(device_request_take_unsaved(&again), "no new dialog");
    check_file(b, b0, b_len, (gsize)-1, 0, "B file unchanged");

    /* právo k zápisu zpět: synchronizace uloží B */
    set_readonly_attr(b, 0);
    fdc_request_sync(FDC0, 0);
    TEST_ASSERT_EQUAL_INT(0, poll_last().rc);
    check_file(b, b0, b_len, dirty_b ? last : (gsize)-1, 0x72, "B after sync");
    check_file(s_dsk, a0, a_len, 0x200, 0x5A, "A is unchanged");
    fdc_umount(&g_fdc[FDC0], 0);
    g_remove(b);
    g_free(b);
    g_free(a0);
    g_free(b0);
}

/** @brief A/B se změněným B (sonda revize). */
void test_stale_consent_dirty_b(void)
{
    stale_consent_other_disk(1);
}

/** @brief A/B s čistým B: i vysunutí, které by jinak prošlo, se odmítne. */
void test_stale_consent_clean_b(void)
{
    stale_consent_other_disk(0);
}

/**
 * @brief Vysunutí a opětovné vložení téhož A je nové vložení.
 *
 * Po odmítnutí se A uloží, vysune a vloží znovu (stejná cesta, nebo pevný
 * odkaz na týž soubor), změní se jinde a soubor je jen pro čtení.
 * Potvrzení starého dialogu se odmítne: A zůstane vložené se změnou;
 * po zpřístupnění ji synchronizace uloží.
 * @param via_link 1 = znovu vložit přes pevný odkaz.
 */
static void stale_consent_same_a(int via_link)
{
    gsize a_len = 0;
    guint8 *a0 = file_contents(s_dsk, &a_len);
    char *linkpath = NULL; /* ne "link" - zastínil by POSIX link() */
    if (via_link) {
        linkpath = g_build_filename(s_tmpdir, "a-link.dsk", NULL);
        g_remove(linkpath);
#ifdef G_OS_WIN32
        gunichar2 *wl = g_utf8_to_utf16(linkpath, -1, NULL, NULL, NULL);
        gunichar2 *wa = g_utf8_to_utf16(s_dsk, -1, NULL, NULL, NULL);
        TEST_ASSERT_TRUE_MESSAGE(CreateHardLinkW((LPCWSTR)wl, (LPCWSTR)wa, NULL), "hard link");
        g_free(wl);
        g_free(wa);
#else
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, link(s_dsk, linkpath), "hard link");
#endif
    }

    st_DEVICE_REQ_UNSAVED u;
    refuse_eject_a(&u, 0x200, 0x5A);
    fdc_request_umount(FDC0, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, poll_last().rc, "A is saved and ejected");
    fdc_request_mount(FDC0, 0, via_link ? linkpath : s_dsk);
    TEST_ASSERT_EQUAL_INT(0, poll_last().rc);
    drive_write(0, 0x300, 0x72);
    set_readonly_attr(s_dsk, 1);

    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u));
    st_DEVICE_REQ_RESULT res = poll_last();
    set_readonly_attr(s_dsk, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(DEVICE_REQ_REJECTED_MEDIA_CHANGED, res.status, "the stale consent is not carried out");
    TEST_ASSERT_TRUE_MESSAGE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 0), "A stays inserted");
    TEST_ASSERT_EQUAL_HEX8(0x72, drive_read(0, 0x300));
    TEST_ASSERT_EQUAL_INT(1, fdc_drive_has_unsaved_changes(&g_fdc[FDC0], 0));
    fdc_request_sync(FDC0, 0);
    TEST_ASSERT_EQUAL_INT(0, poll_last().rc);
    fdc_umount(&g_fdc[FDC0], 0);
    /* 0x200 uložil první synchronizovaný stav, 0x300 až poslední */
    gsize len = 0;
    guint8 *now = file_contents(s_dsk, &len);
    TEST_ASSERT_EQUAL_size_t(a_len, len);
    TEST_ASSERT_EQUAL_HEX8(0x5A, now[0x200]);
    TEST_ASSERT_EQUAL_HEX8(0x72, now[0x300]);
    now[0x200] = a0[0x200];
    now[0x300] = a0[0x300];
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(a0, now, a_len, "nothing else changed");
    g_free(now);
    if (linkpath) {
        g_remove(linkpath);
        g_free(linkpath);
    }
    g_free(a0);
    /* další testy začínají s čistým A */
    write_test_dsk(s_dsk);
}

/** @brief Opětovné vložení téže cesty. */
void test_stale_consent_same_path(void)
{
    stale_consent_same_a(0);
}

/** @brief Opětovné vložení přes pevný odkaz na týž soubor. */
void test_stale_consent_hard_link(void)
{
    stale_consent_same_a(1);
}

/**
 * @brief Platný souhlas zásah dokončí: A se vysune bez uložení, soubor A beze změny.
 */
void test_valid_consent_completes(void)
{
    gsize a_len = 0;
    guint8 *a0 = file_contents(s_dsk, &a_len);
    st_DEVICE_REQ_UNSAVED u;
    refuse_eject_a(&u, 0x200, 0x5A);
    set_readonly_attr(s_dsk, 1);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u));
    st_DEVICE_REQ_RESULT res = poll_last();
    set_readonly_attr(s_dsk, 0);
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_DONE, res.status);
    TEST_ASSERT_EQUAL_INT(0, res.rc);
    TEST_ASSERT_FALSE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 0));
    check_file(s_dsk, a0, a_len, (gsize)-1, 0, "A is unchanged");
    g_free(a0);
}

/** @brief Druhá mechanika pro test dvou souhlasů (FDD 1). */
#define TWO_SECOND_DRIVE 1u

/**
 * @brief Testovací zásah nad dvěma mechanikami: uloží FDD 0 a FDD 1 předem, pak obě vysune.
 *
 * Pravidlo dvou fází jako u zásahů RAM disku (ramdisk_disconnect_all()):
 * když jednu nejde uložit, odmítne se a nic nezmění.
 * @param a Argumenty (nepoužité).
 * @return 0 = vysunuto, -1 = odmítnuto.
 */
static int two_drive_eject_fn(const st_DEVICE_REQ_ARGS *a)
{
    (void)a;
    if (!fdc_drive_save_before_release(&g_fdc[FDC0], 0) || !fdc_drive_save_before_release(&g_fdc[FDC0], TWO_SECOND_DRIVE)) {
        device_request_refuse_unsaved(MEDIA_UNSAVED_ACTION_EJECT);
        return -1;
    }
    fdc_umount(&g_fdc[FDC0], 0);
    fdc_umount(&g_fdc[FDC0], TWO_SECOND_DRIVE);
    return 0;
}

/**
 * @brief Dva souhlasy (FDD 0 a FDD 1), první mezitím zastaral: nic se nezmění.
 *
 * FDD 0 (A) i FDD 1 (B) mají změny a jejich soubory jsou jen pro čtení.
 * Zásah se odmítne kvůli FDD 0 (dialog 1), zahození FDD 0 se odmítne kvůli
 * FDD 1 (dialog 2). Než uživatel potvrdí dialog 2, FDD 0 se vysune a vloží
 * znovu (nové vložení A se změnou). Potvrzení dialogu 2 se odmítne: obě
 * mechaniky zůstanou vložené se svými změnami, soubory beze změny.
 * Platný řetěz souhlasů (bez výměny) obě vysune.
 * @param stale 1 = FDD 0 mezitím vyměnit.
 */
static void two_consents(int stale)
{
    gsize a_len = 0, b_len = 0;
    guint8 *a0 = file_contents(s_dsk, &a_len);
    char *b = make_b();
    guint8 *b0 = file_contents(b, &b_len);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], TWO_SECOND_DRIVE, "cached");
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_cfg_set_readonly(&g_fdc[FDC0], TWO_SECOND_DRIVE, 0);
    fdc_mount_dskfile(&g_fdc[FDC0], 0, s_dsk);
    fdc_mount_dskfile(&g_fdc[FDC0], TWO_SECOND_DRIVE, b);
    drive_write(0, 0x200, 0x5A);
    drive_write(TWO_SECOND_DRIVE, 0x200, 0x6A);
    set_readonly_attr(s_dsk, 1);
    set_readonly_attr(b, 1);

    st_DEVICE_REQ_ARGS args;
    device_request_args_set_str(&args, NULL);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit("test_two_drive_eject", two_drive_eject_fn, &args));
    TEST_ASSERT_TRUE(poll_last().rc < 0);
    st_DEVICE_REQ_UNSAVED u1, u2;
    TEST_ASSERT_TRUE(device_request_take_unsaved(&u1));
    TEST_ASSERT_EQUAL_INT(0, u1.error.index);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u1));
    TEST_ASSERT_TRUE_MESSAGE(poll_last().rc < 0, "discarding FDD 0 is refused because of FDD 1");
    TEST_ASSERT_TRUE(device_request_take_unsaved(&u2));
    TEST_ASSERT_EQUAL_INT((int)TWO_SECOND_DRIVE, u2.error.index);
    TEST_ASSERT_TRUE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 0) && fdc_test_drive_id_mounted(&g_fdc[FDC0], TWO_SECOND_DRIVE));

    if (stale) {
        /* FDD 0: uložit, vysunout, vložit znovu a změnit */
        set_readonly_attr(s_dsk, 0);
        fdc_request_umount(FDC0, 0);
        TEST_ASSERT_EQUAL_INT(0, poll_last().rc);
        fdc_request_mount(FDC0, 0, s_dsk);
        TEST_ASSERT_EQUAL_INT(0, poll_last().rc);
        drive_write(0, 0x300, 0x72);
        set_readonly_attr(s_dsk, 1);
    }

    /* stav souboru A těsně před potvrzením dialogu 2: zastaralý souhlas ho
     * nesmí změnit (co se z A uložilo dřív, rozhodl už dialog 1) */
    gsize a1_len = 0;
    guint8 *a1 = file_contents(s_dsk, &a1_len);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u2));
    st_DEVICE_REQ_RESULT res = poll_last();
    set_readonly_attr(s_dsk, 0);
    set_readonly_attr(b, 0);
    st_DEVICE_REQ_UNSAVED again;
    TEST_ASSERT_FALSE_MESSAGE(device_request_take_unsaved(&again), "no new dialog");
    if (stale) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(DEVICE_REQ_REJECTED_MEDIA_CHANGED, res.status, "the stale consent is not carried out");
        TEST_ASSERT_TRUE_MESSAGE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 0), "FDD 0 stays inserted");
        TEST_ASSERT_TRUE_MESSAGE(fdc_test_drive_id_mounted(&g_fdc[FDC0], TWO_SECOND_DRIVE), "FDD 1 stays inserted");
        TEST_ASSERT_EQUAL_HEX8(0x72, drive_read(0, 0x300));
        TEST_ASSERT_EQUAL_HEX8(0x6A, drive_read(TWO_SECOND_DRIVE, 0x200));
        TEST_ASSERT_EQUAL_INT(1, fdc_drive_has_unsaved_changes(&g_fdc[FDC0], 0));
        TEST_ASSERT_EQUAL_INT(1, fdc_drive_has_unsaved_changes(&g_fdc[FDC0], TWO_SECOND_DRIVE));
        check_file(b, b0, b_len, (gsize)-1, 0, "B file unchanged");
        check_file(s_dsk, a1, a1_len, (gsize)-1, 0, "A file unchanged by the stale consent");
        fdc_umount(&g_fdc[FDC0], 0);
        fdc_umount(&g_fdc[FDC0], TWO_SECOND_DRIVE);
    } else {
        TEST_ASSERT_EQUAL_INT(DEVICE_REQ_DONE, res.status);
        TEST_ASSERT_EQUAL_INT(0, res.rc);
        TEST_ASSERT_FALSE(fdc_test_drive_id_mounted(&g_fdc[FDC0], 0) || fdc_test_drive_id_mounted(&g_fdc[FDC0], TWO_SECOND_DRIVE));
        check_file(s_dsk, a0, a_len, (gsize)-1, 0, "A is unchanged");
        check_file(b, b0, b_len, (gsize)-1, 0, "B is unchanged");
    }
    g_remove(b);
    g_free(b);
    g_free(a0);
    g_free(a1);
    g_free(b0);
    write_test_dsk(s_dsk);
}

/** @brief Dva souhlasy, první zastaral. */
void test_two_consents_first_stale(void)
{
    two_consents(1);
}

/** @brief Dva platné souhlasy obě mechaniky vysunou. */
void test_two_consents_valid(void)
{
    two_consents(0);
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_tmpdir = g_dir_make_tmp("fdc_request_XXXXXX", NULL);
    s_dsk = g_build_filename(s_tmpdir, "a.dsk", NULL);

    UNITY_BEGIN();
    RUN_TEST(test_flags_change_only_in_poll);
    RUN_TEST(test_invalid_args_not_queued);
    RUN_TEST(test_mount_umount_in_poll);
    RUN_TEST(test_readonly_and_storage_mode_remount);
    RUN_TEST(test_rejected_while_replay_active);
    RUN_TEST(test_stale_consent_dirty_b);
    RUN_TEST(test_stale_consent_clean_b);
    RUN_TEST(test_stale_consent_same_path);
    RUN_TEST(test_stale_consent_hard_link);
    RUN_TEST(test_valid_consent_completes);
    RUN_TEST(test_two_consents_first_stale);
    RUN_TEST(test_two_consents_valid);
    int result = UNITY_END();

    g_remove(s_dsk);
    g_free(s_dsk);
    /* Obnovovací kopie po neúspěšném uložení (*.rescue-*) zůstávají po
     * zahození i zavření na disku záměrně (rc-save E2a); test je uklidí. */
    GDir *dir = g_dir_open(s_tmpdir, 0, NULL);
    if (dir) {
        const gchar *n;
        while ((n = g_dir_read_name(dir)) != NULL) {
            if (strstr(n, ".rescue-") == NULL) continue;
            gchar *p = g_build_filename(s_tmpdir, n, NULL);
            g_chmod(p, 0666);
            g_remove(p);
            g_free(p);
        }
        g_dir_close(dir);
    }
    g_rmdir(s_tmpdir);
    g_free(s_tmpdir);
    mztest_teardown();
    return result;
}
