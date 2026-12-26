/**
 * @file test_media_exit.c
 * @brief Příprava ukončení a uvolnění médií bez ukládání (rc-save E2b).
 *
 * Mechaniky FDD 0 (FDC0) a Quick Disk (MZ-1F11) v režimu CACHED se změnou
 * v paměti. Příprava ukončení (media_exit_prepare()) je naposledy uloží
 * stejnou bezpečnou operací jako synchronizace; uložení selže vloženou
 * chybou (generic_driver_test_save_fault()). Pak uvolnění jako při konci
 * emulátoru (fdc_exit(), qdisk_release()). Ověřuje se:
 *
 *  - chyba originálu: výsledek nese obě média se stavem RESCUED a cestou ke
 *    kopii shodné s pamětí; uvolnění po neúspěšné přípravě neuloží znovu
 *    (originál se už nezmění ani po vypnutí vložené chyby) a kopii nesmaže;
 *  - chyba obou kopií: LOST bez kopie, originál beze změny i po uvolnění;
 *  - starší kopie z dřívějšího neúspěšného vysunutí a nová chyba kopie:
 *    OLDER_COPY s cestou ke staré kopii (porovnání s pamětí, ne fáze);
 *  - bez chyby: obě média uložená, výsledek prázdný; opakování (Retry) po
 *    jednorázové chybě uloží a kopii smaže;
 *  - konečné rozhodnutí (media_exit_set_final()): úklid neuloží jen média,
 *    která dialog ukázal, v témže vložení (položka `discarded`, návrat 0);
 *    médium změněné po dialogu i médium vložené znovu (jiná generace) uloží;
 *  - požadavek z UI (media_exit_request()): provede ho device_request_poll()
 *    i za záznamu vstupů, výsledek vyzvedne media_exit_take_report(),
 *    dialog Unsaved changes (device_request_take_unsaved()) nevznikne;
 *    během přehrávání se odmítne (MEDIA_EXIT_STATUS_REJECTED_REPLAY) bez
 *    uložení a pauzy; běžící emulaci pozastaví, Retry pauzu drží, zrušení
 *    (media_exit_cancel()) ji vrátí, dřívější pauzu nechá;
 *  - obrazy ze záznamu (fdc_mount_dsk_buffer(), qdisk_mount_image_buffer())
 *    se do souboru hostitele neukládají ani se změnou;
 *  - rychlá kontrola GUI (media_exit_has_unsaved());
 *  - "Save as..." (rc-save E2c, media_exit_save_as()): celý obraz do nového
 *    i existujícího souboru, originál a cesta média beze změny, úklid po
 *    "Quit" nic nepřepíše; odmítnutí kolize s originálem (i jinou cestou),
 *    s jiným médiem a s obnovovací kopií, vyměněného média, nedostupného
 *    cíle a adresáře; zásah přes frontu (media_exit_request_save_as());
 *  - opravy po revizi: druhé "Save as" jiného média do téhož cíle se
 *    odmítne (po zrušení ukončení už ne); zápis do obrazu po konečném
 *    rozhodnutí (čítač `memspec.change_count`) úklid uloží, případně ohlásí
 *    chybu; kolize s obrazem IDE8, výstupem tiskárny a kořenem SD karty
 *    Unicard; chyba zápisu nebo nahrazení nechá cíl beze změny a dočasný
 *    soubor nezůstane (media_exit_test_save_as_fault()), cíl jen pro čtení
 *    na Windows nahrazení odmítne.
 */

#include "mztest.h"

#include <stdlib.h>     /* _wsystem() */
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>
#ifndef _WIN32
#include <unistd.h>     /* symlink() */
#endif

#include "emulator/emulator.h"
#include "device_request.h"
#include "replay.h"
#include "media_unsaved.h"
#include "media_exit.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/qdisk/qdisk_request.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/fdc/fdc_request.h"
#include "hw-generic/ide8/ide8.h"
#include "hw-generic/romdisk/romdisk.h"
#include "hw-generic/printer/printer.h"
#include "hw-generic/unicard/unicard.h"
#include "hw-generic/psg/psg.h"
#include "audio_capture.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"
#include "libs/sdlapp/sdlapp_paths.h"
#include "main.h"                         /* g_sdlapp: adresář profilu testu */
#include "libs/sdlapp/sdlapp.h"

/** @brief Délka obrazu Quick Disku v testu (64 KiB). */
#define QD_LEN (64u * 1024u)
/** @brief Offset první změny. */
#define OFF1 4096u
/** @brief Offset druhé změny. */
#define OFF2 4100u

/** @brief Dočasný adresář testu. */
static char *s_root = NULL;
/** @brief Adresář buňky. */
static char *s_dir = NULL;
/** @brief Obraz diskety buňky. */
static char *s_fdd = NULL;
/** @brief Obraz Quick Disku buňky. */
static char *s_qd = NULL;
/** @brief Pořadí buňky. */
static unsigned s_cell = 0;
/** @brief Uložené `connected` řadiče FDC0. */
static unsigned s_saved_fdc_connected;
/** @brief Adresář profilu buňky (náhradní kopie jdou do jeho podadresáře rescue). */
static char *s_profile = NULL;
/** @brief Původní cfg_dir aplikace (obnoví se na konci testu). */
static char *s_saved_cfg_dir = NULL;


/* ------------------------------------------------------------------ */
/* Soubory a mechaniky                                                 */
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

/** @brief Zapíše obraz Quick Disku (64 KiB, výplň 42h). */
static void write_test_qd(const char *path)
{
    guint8 *buf = g_malloc(QD_LEN);
    memset(buf, 0x42, QD_LEN);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *) buf, QD_LEN, NULL));
    g_free(buf);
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

/** @brief Handler diskety FDD 0. */
static st_HANDLER *fdd_h(void) { return &g_fdc[FDC0].drive[0].handler; }
/** @brief Handler Quick Disku. */
static st_HANDLER *qd_h(void) { return &g_qdisk.handler; }

/** @brief Vloží obrazy buňky do FDD 0 a Quick Disku (CACHED) a změní je v paměti. */
static void insert_both_dirty(void)
{
    write_test_dsk(s_fdd);
    write_test_qd(s_qd);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_mount_dskfile(&g_fdc[FDC0], 0, s_fdd);
    TEST_ASSERT_TRUE(g_fdc[FDC0].drive[0].mounted);
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    qdisk_set_write_protected(0);
    qdisk_apply_storage_mode_switch("cached");
    (void) qdisk_mount_path(s_qd, 0);
    TEST_ASSERT_TRUE(g_qdisk.handler_valid);
    TEST_ASSERT_EQUAL_INT(HANDLER_TYPE_MEMORY, fdd_h()->type);
    TEST_ASSERT_EQUAL_INT(HANDLER_TYPE_MEMORY, qd_h()->type);
    guint8 v = 0x6A;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(fdd_h(), OFF1, &v, 1));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(qd_h(), OFF1, &v, 1));
}

/** @brief Kopie obrazu v paměti (g_free). */
static guint8 *mem_copy(st_HANDLER *h, size_t *len)
{
    *len = h->spec.memspec.size;
    return g_memdup2(h->spec.memspec.ptr, *len);
}

/** @brief Uvolní obě mechaniky jako konec emulátoru (fdc_exit(), qdisk_release()). */
static void release_both(void)
{
    fdc_exit();
    qdisk_release();
    TEST_ASSERT_FALSE(g_fdc[FDC0].drive[0].handler_valid);
    TEST_ASSERT_FALSE(g_qdisk.handler_valid);
}

/** @brief Najde položku výsledku pro médium (NULL = není). */
static const st_MEDIA_EXIT_ITEM *find_item(const st_MEDIA_EXIT_REPORT *r, en_MEDIA_UNSAVED_KIND kind)
{
    for (int i = 0; i < r->count; i++)
        if (r->item[i].kind == kind) return &r->item[i];
    return NULL;
}


/* ------------------------------------------------------------------ */
/* Scénáře                                                             */
/* ------------------------------------------------------------------ */

/**
 * @brief Chyba originálu: kopie = paměť; uvolnění po neúspěšné přípravě neuloží znovu a kopii nesmaže.
 */
void test_rescued_release_does_not_save_again(void)
{
    insert_both_dirty();
    /* vložená chyba orig_write zapíše polovinu obrazu: změna i v druhé
     * polovině, aby originál po přípravě nebyl shodný s pamětí */
    guint8 v = 0x5C;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(fdd_h(), fdd_h()->spec.memspec.size - 8, &v, 1));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(qd_h(), qd_h()->spec.memspec.size - 8, &v, 1));
    size_t flen = 0, qlen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    guint8 *qimg = mem_copy(qd_h(), &qlen);

    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, -1);
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(2, media_exit_prepare(r));
    TEST_ASSERT_EQUAL_INT(0, r->saved);
    TEST_ASSERT_EQUAL_INT(0, r->discarded);
    TEST_ASSERT_EQUAL_INT(MEDIA_EXIT_STATUS_DONE, r->status);
    const st_MEDIA_EXIT_ITEM *fi = find_item(r, MEDIA_UNSAVED_KIND_FDD);
    const st_MEDIA_EXIT_ITEM *qi = find_item(r, MEDIA_UNSAVED_KIND_QD);
    TEST_ASSERT_NOT_NULL(fi);
    TEST_ASSERT_NOT_NULL(qi);
    TEST_ASSERT_EQUAL_INT(0, fi->index);
    TEST_ASSERT_EQUAL_INT(MEDIA_EXIT_DATA_RESCUED, fi->data);
    TEST_ASSERT_EQUAL_INT(MEDIA_EXIT_DATA_RESCUED, qi->data);
    TEST_ASSERT_EQUAL_STRING(s_fdd, fi->path);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(fi->reason, "writing the image file"), fi->reason);
    check_same(fi->rescue, fimg, flen, "FDD copy = memory");
    check_same(qi->rescue, qimg, qlen, "QD copy = memory");
    TEST_ASSERT_TRUE_MESSAGE(fdd_h()->spec.memspec.updated, "the FDD keeps its changes");
    TEST_ASSERT_TRUE_MESSAGE(qd_h()->spec.memspec.updated, "the QD keeps its changes");

    /* stav originálů po přípravě; další pokus o uložení by je přepsal (už bez chyby) */
    gsize f_after = 0, q_after = 0;
    gchar *fo = read_all(s_fdd, &f_after);
    gchar *qo = read_all(s_qd, &q_after);
    char *frc = g_strdup(fi->rescue);
    char *qrc = g_strdup(qi->rescue);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    release_both();

    check_same(s_fdd, fo, f_after, "FDD original not written again by the release");
    check_same(s_qd, qo, q_after, "QD original not written again by the release");
    TEST_ASSERT_FALSE_MESSAGE(f_after == flen && memcmp(fo, fimg, flen) == 0,
                              "the FDD original did not get the complete new data");
    TEST_ASSERT_FALSE_MESSAGE(q_after == qlen && memcmp(qo, qimg, qlen) == 0,
                              "the QD original did not get the complete new data");
    check_same(frc, fimg, flen, "the FDD copy stays after the release");
    check_same(qrc, qimg, qlen, "the QD copy stays after the release");
    g_free(fo);
    g_free(qo);
    g_free(frc);
    g_free(qrc);
    g_free(fimg);
    g_free(qimg);
    g_free(r);
}

/**
 * @brief Chyba obou kopií: LOST bez kopie, originál beze změny i po uvolnění.
 */
void test_lost_without_copy(void)
{
    insert_both_dirty();
    gsize flen = 0, qlen = 0;
    gchar *fo = read_all(s_fdd, &flen);
    gchar *qo = read_all(s_qd, &qlen);
    const int files = dir_count();

    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE, -1);
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(2, media_exit_prepare(r));
    for (int i = 0; i < r->count; i++) {
        TEST_ASSERT_EQUAL_INT(MEDIA_EXIT_DATA_LOST, r->item[i].data);
        TEST_ASSERT_EQUAL_STRING("", r->item[i].rescue);
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(r->item[i].reason, "failed too"), r->item[i].reason);
    }
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    release_both();
    check_same(s_fdd, fo, flen, "FDD original unchanged");
    check_same(s_qd, qo, qlen, "QD original unchanged");
    TEST_ASSERT_EQUAL_INT_MESSAGE(files, dir_count(), "no copy next to the images");
    gchar *pr = g_build_filename(s_profile, "rescue", NULL);
    GDir *pd = g_dir_open(pr, 0, NULL);
    TEST_ASSERT_TRUE_MESSAGE(pd == NULL || g_dir_read_name(pd) == NULL, "no copy in the profile");
    if (pd) g_dir_close(pd);
    g_free(pr);
    g_free(fo);
    g_free(qo);
    g_free(r);
}

/**
 * @brief Starší kopie z dřívějšího vysunutí a nová chyba kopie: OLDER_COPY se starou cestou.
 */
void test_older_copy(void)
{
    insert_both_dirty();
    /* vysunutí z menu s chybou originálu: kopie stavu 1 zůstane */
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, -1);
    fdc_request_umount(FDC0, 0);
    device_request_poll();
    st_DEVICE_REQ_RESULT res;
    while (device_request_take_result(&res)) {}
    st_DEVICE_REQ_UNSAVED u;
    (void) device_request_take_unsaved(&u);
    TEST_ASSERT_TRUE(g_fdc[FDC0].drive[0].mounted);
    const char *old = fdc_drive_rescue_path(&g_fdc[FDC0], 0);
    TEST_ASSERT_NOT_NULL(old);
    char *oldc = g_strdup(old);

    /* další změna, nová kopie selže */
    guint8 v = 0x7B;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(fdd_h(), OFF2, &v, 1));
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE, -1);
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(2, media_exit_prepare(r));
    const st_MEDIA_EXIT_ITEM *fi = find_item(r, MEDIA_UNSAVED_KIND_FDD);
    const st_MEDIA_EXIT_ITEM *qi = find_item(r, MEDIA_UNSAVED_KIND_QD);
    TEST_ASSERT_NOT_NULL(fi);
    TEST_ASSERT_NOT_NULL(qi);
    TEST_ASSERT_EQUAL_INT(MEDIA_EXIT_DATA_OLDER_COPY, fi->data);
    TEST_ASSERT_EQUAL_STRING(oldc, fi->rescue);
    TEST_ASSERT_EQUAL_INT(MEDIA_EXIT_DATA_LOST, qi->data);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    release_both();
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(oldc, G_FILE_TEST_EXISTS), "the older copy stays");
    g_free(oldc);
    g_free(r);
}

/**
 * @brief Bez chyby: obě média uložená, výsledek prázdný.
 */
void test_ok_saves_both(void)
{
    insert_both_dirty();
    size_t flen = 0, qlen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    guint8 *qimg = mem_copy(qd_h(), &qlen);
    const int files = dir_count();
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(0, media_exit_prepare(r));
    TEST_ASSERT_EQUAL_INT(2, r->saved);
    release_both();
    check_same(s_fdd, fimg, flen, "FDD saved");
    check_same(s_qd, qimg, qlen, "QD saved");
    TEST_ASSERT_EQUAL_INT(files, dir_count());
    g_free(fimg);
    g_free(qimg);
    g_free(r);
}

/**
 * @brief Opakování (Retry) po jednorázové chybě uloží a kopii smaže.
 */
void test_retry_saves(void)
{
    insert_both_dirty();
    size_t flen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    const int files = dir_count();
    /* jedna chyba originálu: první médium (FDD) selže, Quick Disk se uloží */
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, 1);
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(1, media_exit_prepare(r));
    TEST_ASSERT_EQUAL_INT(1, r->saved);
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_KIND_FDD, r->item[0].kind);
    char *rc = g_strdup(r->item[0].rescue);
    TEST_ASSERT_TRUE(g_file_test(rc, G_FILE_TEST_EXISTS));
    TEST_ASSERT_EQUAL_INT(0, media_exit_prepare(r));
    TEST_ASSERT_EQUAL_INT(1, r->saved);
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(rc, G_FILE_TEST_EXISTS), "the copy is removed after the retry");
    release_both();
    check_same(s_fdd, fimg, flen, "FDD saved by the retry");
    TEST_ASSERT_EQUAL_INT(files, dir_count());
    g_free(rc);
    g_free(fimg);
    g_free(r);
}

/**
 * @brief Konečné rozhodnutí platí jen pro médium, které dialog ukázal; jiné médium úklid uloží.
 *
 * Příprava s jednou chybou originálu: FDD selže (položka dialogu), Quick
 * Disk se uloží. Pak nová změna Quick Disku (dialog ji neukázal) a "Quit
 * anyway" s výsledkem dialogu. Úklid FDD neuloží (originál z přípravy beze
 * změny, kopie zůstane, položka `discarded`, návrat 0 = kód se nemění),
 * Quick Disk uloží.
 */
void test_final_skips_only_shown_items(void)
{
    insert_both_dirty();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, 1);
    st_MEDIA_EXIT_REPORT *shown = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(1, media_exit_prepare(shown));
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_KIND_FDD, shown->item[0].kind);
    TEST_ASSERT_EQUAL_INT(1, shown->saved);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    char *rc = g_strdup(shown->item[0].rescue);
    gsize flen = 0;
    gchar *fo = read_all(s_fdd, &flen);

    guint8 v = 0x3D;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(qd_h(), OFF2, &v, 1));
    size_t qlen = 0;
    guint8 *qimg = mem_copy(qd_h(), &qlen);

    media_exit_set_final(shown);
    TEST_ASSERT_TRUE(media_exit_is_final());
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, media_exit_at_exit(r), "the medium shown in the dialog does not change the exit code");
    TEST_ASSERT_EQUAL_INT(1, r->count);
    TEST_ASSERT_EQUAL_INT(1, r->discarded);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, r->saved, "the Quick Disk change made after the dialog is saved");
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_KIND_FDD, r->item[0].kind);
    TEST_ASSERT_TRUE(r->item[0].discarded);
    TEST_ASSERT_EQUAL_INT(MEDIA_EXIT_DATA_RESCUED, r->item[0].data);
    TEST_ASSERT_NOT_NULL(strstr(r->item[0].reason, "quit without saving"));
    release_both();
    check_same(s_fdd, fo, flen, "FDD original not written after Quit anyway");
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(rc, G_FILE_TEST_EXISTS), "the FDD copy stays");
    check_same(s_qd, qimg, qlen, "QD saved by the cleanup");
    media_exit_clear_final();
    TEST_ASSERT_FALSE(media_exit_is_final());
    g_free(rc);
    g_free(fo);
    g_free(qimg);
    g_free(shown);
    g_free(r);
}

/**
 * @brief Médium vyměněné od dialogu (jiná generace vložení) úklid uloží, i když bylo v rozhodnutí.
 */
void test_final_other_generation_saves(void)
{
    insert_both_dirty();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, -1);
    st_MEDIA_EXIT_REPORT *shown = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(2, media_exit_prepare(shown));
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    media_exit_set_final(shown);

    /* FDD vysunout (uloží se) a vložit znovu se změnou: nová generace */
    const uint32_t gen0 = media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0);
    fdc_umount(&g_fdc[FDC0], 0);
    fdc_mount_dskfile(&g_fdc[FDC0], 0, s_fdd);
    TEST_ASSERT_TRUE(g_fdc[FDC0].drive[0].handler_valid);
    TEST_ASSERT_NOT_EQUAL_UINT32(gen0, media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0));
    guint8 v = 0x4E;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(fdd_h(), OFF2, &v, 1));
    size_t flen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    gsize qlen = 0;
    gchar *qo = read_all(s_qd, &qlen);

    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(0, media_exit_at_exit(r));
    TEST_ASSERT_EQUAL_INT(1, r->count);
    TEST_ASSERT_EQUAL_INT(1, r->discarded);
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_KIND_QD, r->item[0].kind);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, r->saved, "the FDD inserted after the dialog is saved");
    release_both();
    check_same(s_fdd, fimg, flen, "FDD saved by the cleanup");
    check_same(s_qd, qo, qlen, "QD not written after Quit anyway");
    g_free(fimg);
    g_free(qo);
    g_free(shown);
    g_free(r);
}

/**
 * @brief Požadavek z UI: provede ho device_request_poll() i za záznamu vstupů; výsledek pro UI.
 */
void test_request_from_ui(void)
{
    insert_both_dirty();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, -1);
    g_replay_mode = REPLAY_MODE_RECORDING;
    const uint32_t seq = media_exit_request();
    TEST_ASSERT_TRUE(seq != 0);
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_FALSE_MESSAGE(media_exit_take_report(r), "no report before the poll");
    device_request_poll();
    g_replay_mode = REPLAY_MODE_OFF;
    st_DEVICE_REQ_RESULT res;
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    TEST_ASSERT_EQUAL_UINT32(seq, res.seq);
    TEST_ASSERT_EQUAL_INT_MESSAGE(DEVICE_REQ_DONE, res.status, "done even during a recording");
    TEST_ASSERT_EQUAL_INT(2, res.rc);
    st_DEVICE_REQ_UNSAVED u;
    TEST_ASSERT_FALSE_MESSAGE(device_request_take_unsaved(&u), "the preparation does not open the Unsaved changes dialog");
    TEST_ASSERT_TRUE(media_exit_take_report(r));
    TEST_ASSERT_EQUAL_UINT32(seq, r->seq);
    TEST_ASSERT_EQUAL_INT(MEDIA_EXIT_STATUS_DONE, r->status);
    TEST_ASSERT_EQUAL_INT(2, r->count);
    TEST_ASSERT_FALSE_MESSAGE(media_exit_take_report(r), "each report is taken once");

    /* Retry bez chyby */
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    const uint32_t seq2 = media_exit_request();
    device_request_poll();
    while (device_request_take_result(&res)) {}
    TEST_ASSERT_TRUE(media_exit_take_report(r));
    TEST_ASSERT_EQUAL_UINT32(seq2, r->seq);
    TEST_ASSERT_EQUAL_INT(0, r->count);
    TEST_ASSERT_EQUAL_INT(2, r->saved);
    g_free(r);
}

/**
 * @brief Během přehrávání se požadavek odmítne: nic se neuloží ani nepozastaví.
 *
 * Starý `.mzr` bez seznamu médií nechá v mechanikách hostitelské obrazy,
 * do kterých přehrávání zapisuje data ze záznamu; příprava je nesmí uložit.
 */
void test_request_refused_during_playback(void)
{
    insert_both_dirty();
    gsize flen = 0, qlen = 0;
    gchar *fo = read_all(s_fdd, &flen);
    gchar *qo = read_all(s_qd, &qlen);
    emulator_pause(false);
    g_replay_mode = REPLAY_MODE_PLAYING;
    const uint32_t seq = media_exit_request();
    device_request_poll();
    g_replay_mode = REPLAY_MODE_OFF;
    st_DEVICE_REQ_RESULT res;
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    TEST_ASSERT_EQUAL_UINT32(seq, res.seq);
    TEST_ASSERT_EQUAL_INT(-1, res.rc);
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_TRUE(media_exit_take_report(r));
    TEST_ASSERT_EQUAL_UINT32(seq, r->seq);
    TEST_ASSERT_EQUAL_INT(MEDIA_EXIT_STATUS_REJECTED_REPLAY, r->status);
    TEST_ASSERT_EQUAL_INT(0, r->count);
    TEST_ASSERT_EQUAL_INT(0, r->saved);
    TEST_ASSERT_FALSE_MESSAGE(g_emulator.paused, "a refused request does not pause");
    TEST_ASSERT_TRUE_MESSAGE(fdd_h()->spec.memspec.updated, "the FDD changes stay unsaved");
    check_same(s_fdd, fo, flen, "FDD file untouched");
    check_same(s_qd, qo, qlen, "QD file untouched");
    g_free(fo);
    g_free(qo);
    g_free(r);
}

/**
 * @brief Požadavek z UI pozastaví běžící emulaci, Retry pauzu drží, zrušení ji vrátí.
 *
 * Druhá část: emulace stála už před požadavkem (jiný důvod pauzy); požadavek
 * důvod nezmění a zrušení ji nechá stát. Zrušení zapomene i konečné
 * rozhodnutí.
 */
void test_request_pauses_and_cancel_restores(void)
{
    insert_both_dirty();
    st_DEVICE_REQ_RESULT res;
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);

    emulator_pause(false);
    g_emulator.pause_reason = EMU_PAUSE_REASON_NONE;
    (void) media_exit_request();
    device_request_poll();
    TEST_ASSERT_TRUE_MESSAGE(g_emulator.paused, "the request pauses a running emulation");
    TEST_ASSERT_EQUAL_INT(EMU_PAUSE_REASON_MANUAL, g_emulator.pause_reason);
    TEST_ASSERT_TRUE(media_exit_take_report(r));
    (void) media_exit_request();        /* Retry */
    device_request_poll();
    TEST_ASSERT_TRUE_MESSAGE(g_emulator.paused, "Retry keeps the pause");
    media_exit_set_final(r);
    uint32_t c = media_exit_cancel();
    TEST_ASSERT_FALSE_MESSAGE(media_exit_is_final(), "cancel forgets the final decision");
    TEST_ASSERT_TRUE_MESSAGE(g_emulator.paused, "the cancel waits for the emulator thread");
    device_request_poll();
    TEST_ASSERT_FALSE_MESSAGE(g_emulator.paused, "cancel resumes the emulation");
    bool seen = false;
    while (device_request_take_result(&res)) {
        if (res.seq == c) {
            seen = true;
            TEST_ASSERT_EQUAL_INT(1, res.rc);
        }
    }
    TEST_ASSERT_TRUE(seen);

    /* stála už předtím */
    emulator_pause(true);
    g_emulator.pause_reason = EMU_PAUSE_REASON_BREAKPOINT;
    (void) media_exit_request();
    device_request_poll();
    TEST_ASSERT_TRUE(g_emulator.paused);
    TEST_ASSERT_EQUAL_INT_MESSAGE(EMU_PAUSE_REASON_BREAKPOINT, g_emulator.pause_reason, "the reason of an earlier pause stays");
    (void) media_exit_cancel();
    device_request_poll();
    TEST_ASSERT_TRUE_MESSAGE(g_emulator.paused, "an earlier pause stays after the cancel");
    while (device_request_take_result(&res)) {}
    (void) media_exit_take_report(r);
    emulator_pause(false);
    g_free(r);
}


/**
 * @brief Obrazy ze záznamu se do souboru hostitele neukládají ani se změnou.
 */
void test_replay_images_not_saved(void)
{
    write_test_dsk(s_fdd);
    write_test_qd(s_qd);
    gsize flen = 0, qlen = 0;
    gchar *fo = read_all(s_fdd, &flen);
    gchar *qo = read_all(s_qd, &qlen);
    const int files = dir_count();
    /* jmenovka = cesta existujícího souboru: kdyby se ukládalo, přepsal by se */
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, fdc_mount_dsk_buffer(&g_fdc[FDC0], 0, (const uint8_t *) fo, flen, 0, s_fdd));
    QDISK_SET_CONNECTED();
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, qdisk_mount_image_buffer((const uint8_t *) qo, (uint32_t) qlen, 0, s_qd));
    guint8 v = 0x6A;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(fdd_h(), OFF1, &v, 1));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(qd_h(), OFF1, &v, 1));
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(0, media_exit_prepare(r));
    TEST_ASSERT_EQUAL_INT(0, r->saved);
    release_both();
    check_same(s_fdd, fo, flen, "host FDD file untouched");
    check_same(s_qd, qo, qlen, "host QD file untouched");
    TEST_ASSERT_EQUAL_INT(files, dir_count());
    g_free(fo);
    g_free(qo);
    g_free(r);
}


/**
 * @brief Rychlá kontrola GUI (media_exit_has_unsaved()): bez změn false, se změnou true.
 */
void test_has_unsaved(void)
{
    TEST_ASSERT_FALSE_MESSAGE(media_exit_has_unsaved(), "empty drives have nothing to save");
    insert_both_dirty();
    TEST_ASSERT_TRUE(media_exit_has_unsaved());
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(0, media_exit_prepare(r));
    TEST_ASSERT_FALSE_MESSAGE(media_exit_has_unsaved(), "nothing left after a successful preparation");
    g_free(r);
}

/**
 * @brief "Save as..." uloží celý obraz jinam; originál, cesta média i změny zůstanou; úklid pak nic nepřepíše.
 *
 * Obě média s chybou originálu ve všech uloženích. Save as FDD do nového
 * souboru a Quick Disku přes existující soubor: soubory = paměť, originály
 * beze změny, `filename` média stejné, `updated` trvá (médium se dál ukládá
 * do originálu). Pak "Quit" s ukázaným výsledkem: úklid nic neuloží
 * (oba `discarded`, návrat 0), originály ani uložené soubory se nezmění.
 */
void test_save_as_saves_copy(void)
{
    insert_both_dirty();
    size_t flen = 0, qlen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    guint8 *qimg = mem_copy(qd_h(), &qlen);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    gsize folen = 0, qolen = 0;
    gchar *fo = read_all(s_fdd, &folen);
    gchar *qo = read_all(s_qd, &qolen);
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(2, media_exit_prepare(r));
    const st_MEDIA_EXIT_ITEM *fi = find_item(r, MEDIA_UNSAVED_KIND_FDD);
    const st_MEDIA_EXIT_ITEM *qi = find_item(r, MEDIA_UNSAVED_KIND_QD);
    TEST_ASSERT_NOT_NULL(fi);
    TEST_ASSERT_NOT_NULL(qi);

    gchar *fdst = g_build_filename(s_dir, "saved-a.dsk", NULL);
    gchar *qdst = g_build_filename(s_dir, "saved-q.mzq", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(qdst, "old content", -1, NULL)); /* přepis existujícího souboru */
    st_MEDIA_EXIT_SAVE_AS sa;
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(fi->kind, fi->index, fi->generation, fdst, &sa), sa.reason);
    TEST_ASSERT_TRUE(sa.ok);
    TEST_ASSERT_EQUAL_STRING("", sa.reason);
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(qi->kind, qi->index, qi->generation, qdst, &sa), sa.reason);
    check_same(fdst, fimg, flen, "FDD saved as another file");
    check_same(qdst, qimg, qlen, "QD saved over an existing file");
    check_same(s_fdd, fo, folen, "FDD original untouched");
    check_same(s_qd, qo, qolen, "QD original untouched");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_fdd, g_fdc[FDC0].drive[0].filename, "the medium keeps its path (INI)");
    TEST_ASSERT_EQUAL_STRING(s_qd, g_qdisk.filename);
    TEST_ASSERT_TRUE_MESSAGE(media_exit_has_unsaved(), "the changes stay unsaved in the original");

    /* Quit: úklid ukázaná média neukládá (žádný druhý pokus) */
    media_exit_set_final(r);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    st_MEDIA_EXIT_REPORT *x = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, media_exit_at_exit(x), "the exit code does not change");
    TEST_ASSERT_EQUAL_INT(2, x->discarded);
    release_both();
    check_same(s_fdd, fo, folen, "FDD original not saved again at exit");
    check_same(s_qd, qo, qolen, "QD original not saved again at exit");
    check_same(fdst, fimg, flen, "the saved FDD file stays");
    check_same(qdst, qimg, qlen, "the saved QD file stays");
    g_free(x);
    g_free(fdst);
    g_free(qdst);
    g_free(fo);
    g_free(qo);
    g_free(fimg);
    g_free(qimg);
    g_free(r);
}

/**
 * @brief "Save as..." odmítne kolizi (originál, jiné médium, obnovovací kopie), vyměněné médium a nedostupný cíl.
 */
void test_save_as_refused(void)
{
    insert_both_dirty();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, -1);
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(2, media_exit_prepare(r));
    const st_MEDIA_EXIT_ITEM *fi = find_item(r, MEDIA_UNSAVED_KIND_FDD);
    const st_MEDIA_EXIT_ITEM *qi = find_item(r, MEDIA_UNSAVED_KIND_QD);
    TEST_ASSERT_NOT_NULL(fi);
    TEST_ASSERT_NOT_NULL(qi);
    TEST_ASSERT_TRUE(fi->rescue[0]);
    gsize flen = 0;
    gchar *fo = read_all(s_fdd, &flen);
    gsize clen = 0;
    gchar *co = read_all(fi->rescue, &clen);
    const int files = dir_count();
    st_MEDIA_EXIT_SAVE_AS sa;

    TEST_ASSERT_FALSE(media_exit_save_as(fi->kind, fi->index, fi->generation, s_fdd, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "original image of this medium"), sa.reason);
    /* tentýž originál jinou cestou (oddělovače, ".."), Windows i velikost písmen */
    gchar *alias = g_strdup_printf("%s%c..%c%s%ca.dsk", s_dir, G_DIR_SEPARATOR, G_DIR_SEPARATOR,
                                   strrchr(s_dir, G_DIR_SEPARATOR) + 1, G_DIR_SEPARATOR);
    TEST_ASSERT_FALSE(media_exit_save_as(fi->kind, fi->index, fi->generation, alias, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "original image of this medium"), sa.reason);
    g_free(alias);
    TEST_ASSERT_FALSE(media_exit_save_as(fi->kind, fi->index, fi->generation, s_qd, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "another inserted medium (Quick Disk)"), sa.reason);
    TEST_ASSERT_FALSE(media_exit_save_as(qi->kind, qi->index, qi->generation, s_fdd, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "another inserted medium (FDD drive)"), sa.reason);
    TEST_ASSERT_FALSE(media_exit_save_as(fi->kind, fi->index, fi->generation, fi->rescue, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "recovery copy"), sa.reason);
    TEST_ASSERT_FALSE(media_exit_save_as(fi->kind, fi->index, fi->generation, qi->rescue, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "recovery copy"), sa.reason);
    /* cíl v neexistujícím adresáři: chyba otevření, nic nevznikne */
    gchar *bad = g_build_filename(s_dir, "missing-dir", "x.dsk", NULL);
    TEST_ASSERT_FALSE(media_exit_save_as(fi->kind, fi->index, fi->generation, bad, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "can't create a temporary file"), sa.reason);
    TEST_ASSERT_FALSE(g_file_test(bad, G_FILE_TEST_EXISTS));
    g_free(bad);
    /* cíl je adresář */
    TEST_ASSERT_FALSE(media_exit_save_as(fi->kind, fi->index, fi->generation, s_dir, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "directory"), sa.reason);
    /* médium vyměněné od dialogu */
    gchar *ok = g_build_filename(s_dir, "fine.dsk", NULL);
    media_unsaved_generation_bump(MEDIA_UNSAVED_KIND_FDD, fi->index);
    TEST_ASSERT_FALSE(media_exit_save_as(fi->kind, fi->index, fi->generation, ok, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "ejected or replaced"), sa.reason);
    TEST_ASSERT_FALSE(g_file_test(ok, G_FILE_TEST_EXISTS));
    g_free(ok);

    TEST_ASSERT_EQUAL_INT_MESSAGE(files, dir_count(), "no file was created");
    check_same(s_fdd, fo, flen, "the original stays");
    check_same(fi->rescue, co, clen, "the recovery copy stays");
    g_free(fo);
    g_free(co);
    g_free(r);
}

/**
 * @brief Save as přes frontu (media_exit_request_save_as()): provede ho poll, výsledek se vyzvedne jednou.
 */
void test_save_as_request(void)
{
    insert_both_dirty();
    size_t flen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    gchar *dst = g_build_filename(s_dir, "queued.dsk", NULL);
    const uint32_t gen = media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0);
    const uint32_t seq = media_exit_request_save_as(MEDIA_UNSAVED_KIND_FDD, 0, gen, dst);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, seq);
    st_MEDIA_EXIT_SAVE_AS sa;
    TEST_ASSERT_FALSE_MESSAGE(media_exit_take_save_as(&sa), "nothing before the poll");
    device_request_poll();
    TEST_ASSERT_TRUE(media_exit_take_save_as(&sa));
    TEST_ASSERT_EQUAL_UINT32(seq, sa.seq);
    TEST_ASSERT_TRUE_MESSAGE(sa.ok, sa.reason);
    TEST_ASSERT_EQUAL_STRING(dst, sa.path);
    TEST_ASSERT_FALSE_MESSAGE(media_exit_take_save_as(&sa), "taken only once");
    check_same(dst, fimg, flen, "saved through the queue");
    st_DEVICE_REQ_UNSAVED u;
    TEST_ASSERT_FALSE_MESSAGE(device_request_take_unsaved(&u), "no Unsaved changes dialog");
    g_free(dst);
    g_free(fimg);
}


/**
 * @brief Druhé "Save as" do téhož souboru pro jiné médium se odmítne; totéž médium smí cíl přepsat.
 *
 * FDD -> P uspěje; QD -> P (i jinou cestou) se odmítne a P dál drží obraz
 * FDD; FDD -> P znovu uspěje. Po zrušení ukončení (media_exit_cancel())
 * seznam cílů zapomene a QD -> P projde.
 */
void test_save_as_same_target_other_item(void)
{
    insert_both_dirty();
    size_t flen = 0, qlen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    guint8 *qimg = mem_copy(qd_h(), &qlen);
    const uint32_t fgen = media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0);
    const uint32_t qgen = media_unsaved_generation(MEDIA_UNSAVED_KIND_QD, 0);
    gchar *dst = g_build_filename(s_dir, "P.img", NULL);
    st_MEDIA_EXIT_SAVE_AS sa;
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, dst, &sa), sa.reason);
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_QD, 0, qgen, dst, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "another medium was saved to this file"), sa.reason);
    gchar *alias = g_strdup_printf("%s%c.%cP.img", s_dir, G_DIR_SEPARATOR, G_DIR_SEPARATOR);
    TEST_ASSERT_FALSE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_QD, 0, qgen, alias, &sa), "the same file by another path");
    g_free(alias);
    check_same(dst, fimg, flen, "P still holds the FDD image");
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, dst, &sa), sa.reason);
    check_same(dst, fimg, flen, "the same medium may save to its target again");

    (void) media_exit_cancel();
    device_request_poll();
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_QD, 0, qgen, dst, &sa), sa.reason);
    check_same(dst, qimg, qlen, "after Cancel quit the target list is forgotten");
    g_free(dst);
    g_free(fimg);
    g_free(qimg);
}

/**
 * @brief Zápis do obrazu po konečném rozhodnutí (emulace rozběhnutá během dialogu): úklid médium uloží.
 *
 * Generace vložení se nemění, mění se čítač `memspec.change_count`. Bez
 * chyby úklid FDD uloží a QD (beze změny) zahodí; s trvající chybou FDD
 * zahozené není a návrat ohlásí neuložené médium (kód 5 volajícího).
 */
void test_final_write_after_decision_saves(void)
{
    insert_both_dirty();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, -1);
    st_MEDIA_EXIT_REPORT *shown = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(2, media_exit_prepare(shown));
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    const st_MEDIA_EXIT_ITEM *fi = find_item(shown, MEDIA_UNSAVED_KIND_FDD);
    TEST_ASSERT_NOT_NULL(fi);
    TEST_ASSERT_EQUAL_UINT32(fdd_h()->spec.memspec.change_count, fi->changes);
    media_exit_set_final(shown);

    const uint32_t gen = media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0);
    guint8 v = 0x5B;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(fdd_h(), OFF2, &v, 1));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(gen, media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0), "the generation stays");
    TEST_ASSERT_NOT_EQUAL_UINT32(fi->changes, fdd_h()->spec.memspec.change_count);
    size_t flen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    gsize qlen = 0;
    gchar *qo = read_all(s_qd, &qlen);

    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(0, media_exit_at_exit(r));
    TEST_ASSERT_EQUAL_INT(1, r->count);
    TEST_ASSERT_EQUAL_INT(1, r->discarded);
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_KIND_QD, r->item[0].kind);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, r->saved, "the FDD written after the decision is saved");
    release_both();
    check_same(s_fdd, fimg, flen, "FDD saved by the cleanup");
    check_same(s_qd, qo, qlen, "QD not written after Quit anyway");
    g_free(fimg);
    g_free(qo);
    g_free(shown);
    g_free(r);
}

/**
 * @brief Zápis po konečném rozhodnutí a uložení, které selže: médium se nezahodí, úklid ohlásí chybu.
 */
void test_final_write_after_decision_failure_reported(void)
{
    insert_both_dirty();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, -1);
    st_MEDIA_EXIT_REPORT *shown = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(2, media_exit_prepare(shown));
    media_exit_set_final(shown);
    guint8 v = 0x5C;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(fdd_h(), OFF2, &v, 1));

    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, media_exit_at_exit(r), "the FDD changed after the decision is reported");
    TEST_ASSERT_EQUAL_INT(2, r->count);
    TEST_ASSERT_EQUAL_INT(1, r->discarded);
    const st_MEDIA_EXIT_ITEM *fi = find_item(r, MEDIA_UNSAVED_KIND_FDD);
    const st_MEDIA_EXIT_ITEM *qi = find_item(r, MEDIA_UNSAVED_KIND_QD);
    TEST_ASSERT_NOT_NULL(fi);
    TEST_ASSERT_NOT_NULL(qi);
    TEST_ASSERT_FALSE(fi->discarded);
    TEST_ASSERT_TRUE(qi->discarded);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    g_free(shown);
    g_free(r);
}

/**
 * @brief "Save as" odmítne obraz IDE8, výstup tiskárny a soubor v kořeni SD karty Unicard.
 */
void test_save_as_other_host_files_refused(void)
{
    insert_both_dirty();
    const uint32_t fgen = media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0);
    st_MEDIA_EXIT_SAVE_AS sa;
    const int files0 = dir_count();

    /* IDE8: obraz otevřený pro zápis */
    gchar *hdd = g_build_filename(s_dir, "hdd.img", NULL);
    char zeros[4096];
    memset(zeros, 0x11, sizeof(zeros));
    TEST_ASSERT_TRUE(g_file_set_contents(hdd, zeros, sizeof(zeros), NULL));
    st_IDE8_DRIVE *drive = &g_ide8.drive[IDE8_DRIVE_MASTER];
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(drive, hdd));
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, hdd, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "IDE8 hard disk"), sa.reason);
    ide8_drive_close_image(drive);
    check_same(hdd, zeros, sizeof(zeros), "the IDE8 image stays");
    g_free(hdd);

    /* tiskárna: otevřený výstupní soubor */
    gchar *prn = g_build_filename(s_dir, "printer-out.bin", NULL);
    FILE *saved_fp = g_printer.fp;
    char saved_name[PRINTER_FILENAME_MAX];
    g_strlcpy(saved_name, g_printer.filename, sizeof(saved_name));
    g_printer.fp = g_fopen(prn, "wb");
    TEST_ASSERT_NOT_NULL(g_printer.fp);
    g_strlcpy(g_printer.filename, prn, sizeof(g_printer.filename));
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, prn, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "printer"), sa.reason);
    fclose(g_printer.fp);
    g_printer.fp = saved_fp;
    g_strlcpy(g_printer.filename, saved_name, sizeof(g_printer.filename));
    TEST_ASSERT_EQUAL_INT64_MESSAGE(0, (gint64) dir_count() - files0 - 2, "only hdd.img and the printer file exist");
    g_free(prn);

    /* Unicard: cíl uvnitř kořene SD karty, jen při připojené kartě */
    const en_UNICARD_CONNECTION saved_conn = g_unicard.connected;
    g_unicard.connected = UNICARD_CONNECTION_CONNECTED;
    gchar *sd = g_build_filename(unicard_get_sd_root_dirpath(), "sub", "x.dsk", NULL);
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, sd, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "SD card folder"), sa.reason);
    TEST_ASSERT_FALSE(g_file_test(sd, G_FILE_TEST_EXISTS));
    /* sourozenec s týmž začátkem jména kořene kartě nepatří */
    gchar *sib = g_strdup_printf("%s-sibling%cx.dsk", unicard_get_sd_root_dirpath(), G_DIR_SEPARATOR);
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, sib, &sa));
    TEST_ASSERT_NULL_MESSAGE(strstr(sa.reason, "SD card folder"), sa.reason);
    g_free(sib);
    g_unicard.connected = UNICARD_CONNECTION_DISCONNECTED;
    gchar *ok = g_build_filename(s_dir, "ok.dsk", NULL);
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, ok, &sa), sa.reason);
    g_unicard.connected = saved_conn;
    g_free(ok);
    g_free(sd);
}

/** @brief Obraz připojeného ROM Disku nejde přepsat obrazem diskety; po odpojení je soubor volný. */
void test_save_as_romdisk_image_refused(void)
{
    insert_both_dirty();
    const uint32_t fgen = media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0);
    st_MEDIA_EXIT_SAVE_AS sa;
    gchar *rom = g_build_filename(s_dir, "disk.rom", NULL);
    char content[1024];
    memset(content, 0x6B, sizeof(content));
    TEST_ASSERT_TRUE(g_file_set_contents(rom, content, sizeof(content), NULL));
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_file(rom));
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_state(ROMDISK_STATE_CONNECTED));

    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, rom, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "ROM Disk"), sa.reason);
    gchar *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(rom, &data, &len, NULL));
    TEST_ASSERT_EQUAL_size_t(sizeof(content), len);
    TEST_ASSERT_EQUAL_MEMORY(content, data, sizeof(content));
    g_free(data);

    romdisk_set_state(ROMDISK_STATE_DISCONNECTED);
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, rom, &sa), sa.reason);
    romdisk_set_file(NULL);
    g_remove(rom);
    g_free(rom);
}

/**
 * @brief Výstupy zachycení zvuku a záznam zápisů PSG nejde přepsat obrazem (rc-save2 F4).
 *
 * Cílem nesmí být žádný soubor běžícího zachycení (CSV, WAV ani capture.json,
 * který vznikne až při konci zachycení) ani soubor záznamu zápisů PSG. Po
 * skončení zachycení a vypnutí záznamu je týž cíl volný.
 */
void test_save_as_capture_and_psg_log_refused(void)
{
    insert_both_dirty();
    const uint32_t fgen = media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0);
    st_MEDIA_EXIT_SAVE_AS sa;

    st_AUDIO_CAPTURE_PARAMS p;
    audio_capture_params_init(&p);
    gchar *cap = g_build_filename(s_dir, "cap", NULL);
    g_strlcpy(p.dir, cap, sizeof(p.dir));
    p.events = true;
    p.psg_writes = true;
    p.reference_wav = false;
    p.sdl_wav = false;
    p.memory = false;
    char err[256] = "";
    TEST_ASSERT_TRUE_MESSAGE(audio_capture_start(&p, err, sizeof(err)), err);
    const char *names[] = { "events.csv", "psg_writes.csv", "capture.json" };
    for (unsigned i = 0; i < G_N_ELEMENTS(names); i++) {
        gchar *t = g_build_filename(cap, names[i], NULL);
        TEST_ASSERT_FALSE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, t, &sa), names[i]);
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "audio capture"), sa.reason);
        g_free(t);
    }
    /* nezvolený výstup kolizí není */
    gchar *wav = g_build_filename(cap, "reference.wav", NULL);
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, wav, &sa), sa.reason);
    g_free(wav);
    TEST_ASSERT_TRUE(audio_capture_stop());
    gchar *json = g_build_filename(cap, "capture.json", NULL);
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(json, G_FILE_TEST_EXISTS), "capture.json written at the end");
    media_exit_clear_final();
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, json, &sa),
                             "after the capture ends the file is free");
    g_free(json);
    g_free(cap);

    gchar *log = g_build_filename(s_dir, "psg.tsv", NULL);
    TEST_ASSERT_TRUE(psg_write_log_enable(log));
    media_exit_clear_final();
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, log, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "PSG write log"), sa.reason);
    /* jiný zápis téže cesty (velikost písmen, `..`) se pozná taky */
    gchar *alias = g_build_filename(s_dir, "cap", "..", "psg.tsv", NULL);
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, alias, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "PSG write log"), sa.reason);
    g_free(alias);
    psg_write_log_disable();
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, log, &sa), sa.reason);
    g_free(log);
}

/**
 * @brief Vytvoří odkaz na adresář (Windows: spojení `mklink /J`, POSIX: symbolický odkaz).
 * @param link   Nový odkaz.
 * @param target Existující adresář.
 * @return true = odkaz vznikl a vede do @p target.
 */
static bool make_dir_link(const char *link, const char *target)
{
#ifdef _WIN32
    gchar *wl = g_strdup(link), *wt = g_strdup(target);
    for (gchar *c = wl; *c; c++) if (*c == '/') *c = '\\';
    for (gchar *c = wt; *c; c++) if (*c == '/') *c = '\\';
    /* _wsystem() spouští cmd.exe přímo (bez pomocníka gspawn), cesty v UTF-16 */
    gchar *cmd = g_strdup_printf("mklink /J \"%s\" \"%s\" >NUL", wl, wt);
    gunichar2 *wcmd = g_utf8_to_utf16(cmd, -1, NULL, NULL, NULL);
    const int status = wcmd ? _wsystem((const wchar_t *) wcmd) : -1;
    g_free(wcmd);
    g_free(cmd);
    g_free(wl);
    g_free(wt);
    return status == 0 && g_file_test(link, G_FILE_TEST_IS_DIR);
#else
    return symlink(target, link) == 0;
#endif
}

/**
 * @brief Kořen SD karty se pozná podle identity adresáře, ne podle předpony cesty (rc-save2 F4).
 *
 * Cíl ve spojení (junction) nebo symbolickém odkazu na kořen SD má jinou
 * cestu než kořen, takže porovnání předpony ho nepozná; rodičovský adresář
 * cíle je ale tentýž adresář. Odkaz jinam (sourozenec) se neodmítne.
 */
void test_save_as_sd_root_by_identity(void)
{
    insert_both_dirty();
    const uint32_t fgen = media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0);
    st_MEDIA_EXIT_SAVE_AS sa;
    gchar *saved_root = g_strdup(unicard_get_sd_root_dirpath());
    const en_UNICARD_CONNECTION saved_conn = g_unicard.connected;

    gchar *root = g_build_filename(s_dir, "sdroot", NULL);
    gchar *sub = g_build_filename(root, "sub", NULL);
    gchar *other = g_build_filename(s_dir, "other", NULL);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(sub, 0755));
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(other, 0755));
    unicard_set_sd_root_dirpath(root);
    g_unicard.connected = UNICARD_CONNECTION_CONNECTED;

    gchar *link = g_build_filename(s_dir, "sdlink", NULL);
    gchar *olink = g_build_filename(s_dir, "otherlink", NULL);
    TEST_ASSERT_TRUE_MESSAGE(make_dir_link(link, root), "directory link to the SD root");
    TEST_ASSERT_TRUE_MESSAGE(make_dir_link(olink, other), "directory link elsewhere");

    gchar *t1 = g_build_filename(link, "x.dsk", NULL);
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, t1, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "SD card folder"), sa.reason);
    TEST_ASSERT_FALSE(g_file_test(t1, G_FILE_TEST_EXISTS));
    /* vnořený podadresář přes odkaz a nová (neexistující) složka v něm */
    gchar *t2 = g_build_filename(link, "sub", "new", "y.dsk", NULL);
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, t2, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "SD card folder"), sa.reason);
    /* odkaz jinam kartě nepatří */
    gchar *t3 = g_build_filename(olink, "z.dsk", NULL);
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, t3, &sa), sa.reason);
    /* odpojená karta: týž cíl je volný */
    g_unicard.connected = UNICARD_CONNECTION_DISCONNECTED;
    media_exit_clear_final();
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, t1, &sa), sa.reason);

    g_unicard.connected = saved_conn;
    unicard_set_sd_root_dirpath(saved_root);
    /* odkazy pryč dřív, než rm_tree() projde adresáře (nesmí jít do cíle) */
    g_remove(t1);
    g_remove(t3);
#ifdef _WIN32
    g_rmdir(link);
    g_rmdir(olink);
#else
    g_unlink(link);
    g_unlink(olink);
#endif
    g_free(t1);
    g_free(t2);
    g_free(t3);
    g_free(link);
    g_free(olink);
    g_free(sub);
    g_free(other);
    g_free(root);
    g_free(saved_root);
}

/**
 * @brief Chyba zápisu nebo nahrazení: existující cíl beze změny, nový cíl nevznikne, dočasný soubor nezůstane.
 */
void test_save_as_fault_keeps_target(void)
{
    insert_both_dirty();
    const uint32_t fgen = media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0);
    st_MEDIA_EXIT_SAVE_AS sa;
    gchar *dst = g_build_filename(s_dir, "exists.dsk", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(dst, "old content", -1, NULL));
    gchar *fresh = g_build_filename(s_dir, "fresh.dsk", NULL);
    const int files = dir_count();

    media_exit_test_save_as_fault(MEDIA_EXIT_TEST_SAVE_AS_FAULT_WRITE);
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, dst, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "can't write the file"), sa.reason);
    check_same(dst, "old content", 11, "write failure: the target stays");
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, fresh, &sa));
    TEST_ASSERT_FALSE(g_file_test(fresh, G_FILE_TEST_EXISTS));
    TEST_ASSERT_EQUAL_INT_MESSAGE(files, dir_count(), "no temporary file is left");

    media_exit_test_save_as_fault(MEDIA_EXIT_TEST_SAVE_AS_FAULT_REPLACE);
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, dst, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "can't replace the chosen file"), sa.reason);
    check_same(dst, "old content", 11, "replace failure: the target stays");
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, fresh, &sa));
    TEST_ASSERT_FALSE(g_file_test(fresh, G_FILE_TEST_EXISTS));
    TEST_ASSERT_EQUAL_INT_MESSAGE(files, dir_count(), "no temporary file is left");
    media_exit_test_save_as_fault(MEDIA_EXIT_TEST_SAVE_AS_FAULT_NONE);

#ifdef _WIN32
    /* cíl jen pro čtení: Windows nahrazení odmítne (MoveFileExW), cíl zůstane */
    TEST_ASSERT_EQUAL_INT(0, g_chmod(dst, 0444));
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, dst, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "can't replace the chosen file"), sa.reason);
    check_same(dst, "old content", 11, "read-only target stays");
    TEST_ASSERT_EQUAL_INT_MESSAGE(files, dir_count(), "no temporary file is left");
    TEST_ASSERT_EQUAL_INT(0, g_chmod(dst, 0666));
#endif

    /* bez chyby: existující cíl se nahradí celým obrazem */
    size_t flen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, fgen, dst, &sa), sa.reason);
    check_same(dst, fimg, flen, "the existing target replaced");
    TEST_ASSERT_EQUAL_INT_MESSAGE(files, dir_count(), "no temporary file is left");
    g_free(fimg);
    g_free(dst);
    g_free(fresh);
}


/* ------------------------------------------------------------------ */
/* Kostra                                                              */
/* ------------------------------------------------------------------ */

/** @brief Mechaniky prázdné, volby výchozí. */
static void media_reset(void)
{
    if (g_qdisk.connected) qdisk_umount();
    qdisk_umount_keep_cfg();
    qdisk_set_write_protected(0);
    qdisk_apply_storage_mode_switch("cached");
    fdc_umount(&g_fdc[FDC0], 0);
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
}

/** @brief Před buňkou: vlastní adresář a profil, mechaniky prázdné, vložení chyby vypnuté. */
void setUp(void)
{
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    media_exit_clear_final();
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
    /* profil buňky mimo její adresář: náhradní kopie nesmí jít do build/ */
    snprintf(name, sizeof(name), "p%03u", s_cell);
    g_free(s_profile);
    s_profile = g_build_filename(s_root, name, NULL);
    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = g_strdup(s_profile);
    g_free(s_fdd);
    g_free(s_qd);
    s_fdd = g_build_filename(s_dir, "a.dsk", NULL);
    s_qd = g_build_filename(s_dir, "q.mzq", NULL);
}

/** @brief Po buňce: vložení chyby vypnuté, mechaniky prázdné. */
void tearDown(void)
{
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    media_exit_test_save_as_fault(MEDIA_EXIT_TEST_SAVE_AS_FAULT_NONE);
    media_exit_clear_final();
    g_replay_mode = REPLAY_MODE_OFF;
    /* pauza z požadavku nesmí přetrvat do další buňky */
    (void) media_exit_cancel();
    device_request_poll();
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    (void) media_exit_take_report(r);
    g_free(r);
    emulator_pause(false);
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
    s_root = g_dir_make_tmp("mztest-mediaexit-XXXXXX", NULL);
    if (!s_root) return 1;
    s_saved_cfg_dir = g_strdup(g_sdlapp->paths->cfg_dir);

    UNITY_BEGIN();
    RUN_TEST(test_rescued_release_does_not_save_again);
    RUN_TEST(test_lost_without_copy);
    RUN_TEST(test_older_copy);
    RUN_TEST(test_ok_saves_both);
    RUN_TEST(test_retry_saves);
    RUN_TEST(test_final_skips_only_shown_items);
    RUN_TEST(test_final_other_generation_saves);
    RUN_TEST(test_request_from_ui);
    RUN_TEST(test_request_refused_during_playback);
    RUN_TEST(test_request_pauses_and_cancel_restores);
    RUN_TEST(test_replay_images_not_saved);
    RUN_TEST(test_has_unsaved);
    RUN_TEST(test_save_as_saves_copy);
    RUN_TEST(test_save_as_refused);
    RUN_TEST(test_save_as_request);
    RUN_TEST(test_save_as_same_target_other_item);
    RUN_TEST(test_final_write_after_decision_saves);
    RUN_TEST(test_final_write_after_decision_failure_reported);
    RUN_TEST(test_save_as_other_host_files_refused);
    RUN_TEST(test_save_as_fault_keeps_target);
    RUN_TEST(test_save_as_romdisk_image_refused);
    RUN_TEST(test_save_as_capture_and_psg_log_refused);
    RUN_TEST(test_save_as_sd_root_by_identity);
    int result = UNITY_END();

    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = s_saved_cfg_dir;
    s_saved_cfg_dir = NULL;
    rm_tree(s_root);
    g_free(s_root);
    g_free(s_dir);
    g_free(s_fdd);
    g_free(s_qd);
    g_free(s_profile);
    mztest_teardown();
    return result;
}
