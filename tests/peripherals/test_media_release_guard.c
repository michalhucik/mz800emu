/**
 * @file test_media_release_guard.c
 * @brief Neuložené změny FDD a Quick Disku se neuvolní bez uložení ani bez souhlasu (rc-save2).
 *
 * Bod 1 (odmítnutý zásah nesmí smazat příznak neuložených změn):
 *  - MCP `periph_attach` kind=qd option=unicard s `discard_unsaved` bez
 *    zavaděče QD karty: zásah se odmítne (-5) dřív, než cokoliv uloží nebo
 *    zahodí; obraz zůstane vložený se změnami a pozdější vysunutí je uloží
 *    (dřív se příznak změn vynuloval a vysunutí změny tiše zahodilo);
 *  - zásah GUI (qdisk_request_set_connection()) totéž;
 *  - pojistka media_unsaved_discard_clear_updated(): zahození vynuluje
 *    příznak, odmítnutý zásah (media_unsaved_discard_end() bez `committed`)
 *    ho u téhož vložení vrátí, provedený zásah ne, vyměněné médium ne
 *    (FDD i Quick Disk).
 *
 * Bod 2 (zavření bez kontroly před uvolněním), u každého místa odmítnutí
 * i průchod bez chyby:
 *  - start přehrávání vstupů (replay_media_prepare()), disketa i Quick Disk;
 *  - načtení snapshotu, který mění druh Quick Disku (snap_qdisk.c);
 *  - karta Unicard: zapnutí, které převezme Quick Disk uživatele (přímo,
 *    zásah GUI s dialogem a souhlasem, MCP -13 a `discard_unsaved`),
 *    obraz karty v FDD (MOUNT firmwaru, vypnutí, změna firmwaru, MCP),
 *    obraz karty do Quick Disku se zavaděčem SROM (unicard_host_qd_attach()).
 *
 * Ochrana médií po přehrání záznamu: karta Unicard, kterou řídí program, ji
 * nezruší ani tím, že obraz vysune a pak vrátí uživateli (FDD i Quick Disk).
 *
 * Chyba uložení se vkládá přes generic_driver_test_save_fault() (bez
 * proměnné prostředí). Obrazy vznikají v dočasném adresáři testu.
 */

#include "mztest.h"

#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "emulator/emulator.h"
#include "device_request.h"
#include "replay.h"
#include "replay_media.h"
#include "media_unsaved.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/qdisk/qdisk_request.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/fdc/fdc_request.h"
#include "hw-generic/unicard/unicard.h"
#include "hw-generic/unicard/unicard_request.h"
#include "hw-generic/gdg/gdg.h"
#include "hw-generic/cmt/cmt.h"
#include "emulator/snapshot/snapshot.h"
#include "emulator/snapshot/snapshot_media.h"
#include "emulator/mzarch/mzarch_platform.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"
#include "libs/sdlapp/sdlapp_paths.h"
#include "main.h"                         /* g_sdlapp: adresář profilu testu */
#include "libs/sdlapp/sdlapp.h"
#include "debugger/dbgapi_cmdrq.h"
#include "debugger/dbgapi_emu.h"

/** @brief Délka obrazu Quick Disku v testu (64 KiB). */
#define QD_LEN (64u * 1024u)
/** @brief Offset změny v obrazu. */
#define OFF1 4096u
/** @brief Hodnota změny. */
#define VAL1 0x6Au

/** @brief Dočasný adresář testu. */
static char *s_root = NULL;
/** @brief Adresář buňky. */
static char *s_dir = NULL;
/** @brief Obraz buňky. */
static char *s_a = NULL;
/** @brief Pořadí buňky. */
static unsigned s_cell = 0;
/** @brief Uložené `connected` řadiče FDC0. */
static unsigned s_saved_fdc_connected;
/** @brief Uložené připojení Quick Disku. */
static unsigned s_saved_qd_connected;
/** @brief Uložený typ Quick Disku. */
static unsigned s_saved_qd_type;
/** @brief Uložené připojení karty Unicard (buňky ji odpojí: bez zavaděče QD karty). */
static int s_saved_unicard_connected;
/** @brief Původní cfg_dir aplikace (obnoví se na konci testu). */
static char *s_saved_cfg_dir = NULL;

/** @brief Mechanika v buňce. */
typedef enum {
    DRV_QD = 0,     /**< Quick Disk MZ-1F11 (typ IMAGE). */
    DRV_FDD = 1     /**< FDD mechanika 0 řadiče FDC0. */
} en_DRV;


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

/** @brief Bajt souboru na offsetu. */
static guint8 file_byte(const char *path, gsize off)
{
    gchar *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, &len, NULL), path);
    TEST_ASSERT_TRUE(off < len);
    guint8 v = (guint8) data[off];
    g_free(data);
    return v;
}

/** @brief Handler mechaniky. */
static st_HANDLER *drv_handler(en_DRV d)
{
    return (d == DRV_QD) ? &g_qdisk.handler : &g_fdc[FDC0].drive[0].handler;
}

/** @brief Vloží soubor do mechaniky v režimu cached, bez ochrany. */
static void drv_insert(en_DRV d, const char *path)
{
    if (d == DRV_QD) {
        QDISK_SET_CONNECTED();
        QDISK_SET_TYPE_IMAGE();
        qdisk_set_write_protected(0);
        qdisk_apply_storage_mode_switch("cached");
        (void) qdisk_mount_path(path, 0);
        TEST_ASSERT_TRUE(g_qdisk.handler_valid);
    } else {
        fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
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

/** @brief Zápis emulovaného řadiče na offset (nastaví příznak změn). */
static void drv_write(en_DRV d, uint32_t off, guint8 v)
{
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(drv_handler(d), off, &v, 1));
    TEST_ASSERT_TRUE(drv_handler(d)->spec.memspec.updated);
}

/** @brief Má mechanika příznak neuložených změn? */
static int drv_dirty(en_DRV d)
{
    return drv_handler(d)->spec.memspec.updated ? 1 : 0;
}

/** @brief Médium mechaniky. */
static en_MEDIA_UNSAVED_KIND drv_kind(en_DRV d)
{
    return (d == DRV_QD) ? MEDIA_UNSAVED_KIND_QD : MEDIA_UNSAVED_KIND_FDD;
}

/** @brief Uložení před uvolněním (fáze 1 zásahu). */
static int drv_save_before_release(en_DRV d)
{
    return (d == DRV_QD) ? qdisk_save_before_release() : fdc_drive_save_before_release(&g_fdc[FDC0], 0);
}

/** @brief Vysune obraz bez zásahu (uloží změny, jako dosud). */
static void drv_eject(en_DRV d)
{
    if (d == DRV_QD) {
        if (g_qdisk.connected) qdisk_umount();
    } else {
        fdc_umount(&g_fdc[FDC0], 0);
    }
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

/**
 * @brief Provede příkaz dbgapi synchronně v tomto vlákně (jako emu vlákno MCP).
 * @param cmd Příkaz.
 * @param data Parametr příkazu.
 * @return Úspěch příkazu (`success`).
 */
static bool dbgapi_run(en_DBGAPI_CMD cmd, void *data)
{
    st_DBGAPI_CMDRQ rq;
    memset(&rq, 0, sizeof(rq));
    rq.cmd = cmd;
    rq.cmd_origin = DBGAPI_CMD_ORIGIN_TEST;
    rq.data_ptr = data;
    dbgapi_emu_dispatch(&rq);
    return rq.success;
}


/* ------------------------------------------------------------------ */
/* Bod 1: odmítnutý zásah nechá změny                                  */
/* ------------------------------------------------------------------ */

/**
 * @brief MCP periph_attach qd/unicard s discard_unsaved bez zavaděče karty: -5, změny zůstanou.
 *
 * Reprodukce okrajového nálezu E1-P1: dřív qdisk_save_before_release()
 * při zahození vynuloval příznak změn, qdisk_apply_connection() pak
 * odmítl (Unicard bez zavaděče QD) a obraz zůstal vložený bez příznaku;
 * vysunutí ho pak zavřelo bez uložení.
 */
void test_periph_qd_unicard_refused_keeps_changes(void)
{
    make_image(DRV_QD, s_a);
    drv_insert(DRV_QD, s_a);
    drv_write(DRV_QD, OFF1, VAL1);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);

    st_DBGAPI_PERIPH_PARAM p;
    memset(&p, 0, sizeof(p));
    p.kind = DBGAPI_PERIPH_KIND_QD;
    p.option_value = "unicard";
    p.discard_unsaved = 1;
    TEST_ASSERT_FALSE(dbgapi_run(DBGAPI_CMD_PERIPH_ATTACH, &p));
    TEST_ASSERT_EQUAL_INT_MESSAGE(-5, p.out_result, "no Unicard QD loader: refused");
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(0, p.out_discarded, "nothing was discarded");
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(DRV_QD), "the image stays inserted");
    TEST_ASSERT_TRUE_MESSAGE(QDISK_TEST_TYPE_IMAGE, "the drive stays MZ-1F11");
    TEST_ASSERT_TRUE_MESSAGE(drv_dirty(DRV_QD), "the refused request keeps the unsaved changes flag");
    TEST_ASSERT_EQUAL_HEX8(VAL1, drv_handler(DRV_QD)->spec.memspec.ptr[OFF1]);

    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    drv_eject(DRV_QD);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(VAL1, file_byte(s_a, OFF1), "a later eject saves the changes");
}

/**
 * @brief Zásah GUI "Unicard" u Quick Disku bez zavaděče karty: odmítne se dřív, než něco uloží.
 */
void test_request_qd_unicard_refused_before_save(void)
{
    make_image(DRV_QD, s_a);
    drv_insert(DRV_QD, s_a);
    drv_write(DRV_QD, OFF1, VAL1);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, qdisk_request_set_connection(QDISK_REQ_UNICARD));
    TEST_ASSERT_TRUE(poll_last_rc() < 0);
    st_DEVICE_REQ_UNSAVED u;
    TEST_ASSERT_FALSE_MESSAGE(device_request_take_unsaved(&u), "no unsaved changes dialog: the request cannot be done anyway");
    TEST_ASSERT_TRUE(drv_mounted(DRV_QD));
    TEST_ASSERT_TRUE_MESSAGE(drv_dirty(DRV_QD), "changes are kept in memory");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x42, file_byte(s_a, OFF1), "the refused request did not save");
}

/**
 * @brief Pojistka: zahození v odmítnutém zásahu příznak vrátí, v provedeném ne.
 */
static void s_rollback(en_DRV d)
{
    make_image(d, s_a);
    drv_insert(d, s_a);
    drv_write(d, OFF1, VAL1);
    const int no = 0;
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);

    /* odmítnutý zásah */
    st_MEDIA_UNSAVED_ALLOW allow;
    memset(&allow, 0, sizeof(allow));
    media_unsaved_allow_add(&allow, drv_kind(d), no, media_unsaved_generation(drv_kind(d), no));
    media_unsaved_discard_begin(&allow);
    TEST_ASSERT_TRUE_MESSAGE(drv_save_before_release(d), "discarded on request");
    TEST_ASSERT_FALSE_MESSAGE(drv_dirty(d), "the discard clears the flag for the release");
    TEST_ASSERT_EQUAL_INT(0, media_unsaved_discard_end(false));
    TEST_ASSERT_TRUE_MESSAGE(drv_dirty(d), "a refused request restores the flag");
    TEST_ASSERT_EQUAL_HEX8(VAL1, drv_handler(d)->spec.memspec.ptr[OFF1]);

    /* provedený zásah */
    memset(&allow, 0, sizeof(allow));
    media_unsaved_allow_add(&allow, drv_kind(d), no, media_unsaved_generation(drv_kind(d), no));
    media_unsaved_discard_begin(&allow);
    TEST_ASSERT_TRUE(drv_save_before_release(d));
    TEST_ASSERT_EQUAL_INT(1, media_unsaved_discard_end(true));
    TEST_ASSERT_FALSE_MESSAGE(drv_dirty(d), "a done request keeps the flag cleared");
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
}

void test_rollback_qd(void) { s_rollback(DRV_QD); }
void test_rollback_fdd(void) { s_rollback(DRV_FDD); }

/**
 * @brief Pojistka: médium zavřené v témže zásahu (jiná generace) se nevrací.
 */
static void s_rollback_closed(en_DRV d)
{
    make_image(d, s_a);
    const guint8 orig = file_byte(s_a, OFF1);
    drv_insert(d, s_a);
    drv_write(d, OFF1, VAL1);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    st_MEDIA_UNSAVED_ALLOW allow;
    memset(&allow, 0, sizeof(allow));
    media_unsaved_allow_add(&allow, drv_kind(d), 0, media_unsaved_generation(drv_kind(d), 0));
    media_unsaved_discard_begin(&allow);
    TEST_ASSERT_TRUE(drv_save_before_release(d));
    drv_eject(d);   /* zavření bez uložení (zahozeno), nová generace */
    TEST_ASSERT_FALSE(drv_mounted(d));
    TEST_ASSERT_EQUAL_INT(0, media_unsaved_discard_end(false));
    TEST_ASSERT_FALSE(drv_mounted(d));
    TEST_ASSERT_FALSE_MESSAGE(drv_dirty(d), "the closed drive is not touched");
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(orig, file_byte(s_a, OFF1), "discarded changes were not written");
}

void test_rollback_closed_qd(void) { s_rollback_closed(DRV_QD); }
void test_rollback_closed_fdd(void) { s_rollback_closed(DRV_FDD); }


/* ------------------------------------------------------------------ */
/* Bod 2: zavření bez kontroly před uvolněním                          */
/* ------------------------------------------------------------------ */

/** @brief Ověří, že mechanika drží obraz `s_a` se změnou VAL1 v paměti a soubor ji nemá. */
static void check_kept(en_DRV d, guint8 orig, const char *what)
{
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(d), what);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_a, (d == DRV_QD) ? g_qdisk.filename : g_fdc[FDC0].drive[0].filename, what);
    TEST_ASSERT_TRUE_MESSAGE(drv_dirty(d), what);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(VAL1, drv_handler(d)->spec.memspec.ptr[OFF1], what);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(orig, file_byte(s_a, OFF1), what);
}

/** @brief Konec snímku v simulované hlavní smyčce (jako test_replay_media.c). */
static void next_frame(void)
{
    g_gdg.total_elapsed.screens++;
    replay_on_frame_boundary();
}

/** @brief Nahraje krátký záznam vstupů s vloženými médii. */
static void record_short_replay(const char *mzr)
{
    g_emulator.paused = true;
    cmt_eject();
    replay_request_record(mzr, 0, NULL);
    replay_on_paused();
    st_REPLAY_STATUS st;
    replay_get_status(&st);
    TEST_ASSERT_TRUE_MESSAGE(st.request_ok, st.request_message);
    g_emulator.paused = false;
    for (int i = 0; i < 3; i++) next_frame();
    g_emulator.paused = true;
    replay_request_stop();
    replay_on_paused();
    replay_get_status(&st);
    TEST_ASSERT_EQUAL_INT_MESSAGE(REPLAY_OUTCOME_RECORDED, st.outcome, st.outcome_message);
}

/**
 * @brief Start přehrávání nezavře disketu ani Quick Disk se změnami, které nejde uložit.
 *
 * Dřív replay_media_prepare() obraz zavřel (fdc_umount_keep_cfg(),
 * výměna za obraz záznamu) bez kontroly a změny se ztratily.
 */
static void s_replay_refused(en_DRV d)
{
    make_image(d, s_a);
    const guint8 orig = file_byte(s_a, OFF1);
    drv_insert(d, s_a);
    char *mzr = g_build_filename(s_dir, "r.mzr", NULL);
    record_short_replay(mzr);
    drv_write(d, OFF1, VAL1);

    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    replay_request_play(mzr, true);
    replay_on_paused();
    st_REPLAY_STATUS st;
    replay_get_status(&st);
    TEST_ASSERT_FALSE_MESSAGE(st.request_ok, "the playback must not start");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(st.request_message, "Unsaved changes"), st.request_message);
    TEST_ASSERT_EQUAL_INT(REPLAY_MODE_OFF, st.mode);
    check_kept(d, orig, "the refused playback keeps the disk and its changes");

    /* bez chyby uložení se přehrávání spustí a změny před ním uloží */
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    replay_request_play(mzr, true);
    replay_on_paused();
    replay_get_status(&st);
    TEST_ASSERT_TRUE_MESSAGE(st.request_ok, st.request_message);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(VAL1, file_byte(s_a, OFF1), "saved before the playback");
    replay_request_stop();
    replay_on_paused();
    replay_get_status(&st);
    TEST_ASSERT_EQUAL_INT(REPLAY_MODE_OFF, st.mode);
    TEST_ASSERT_TRUE_MESSAGE(drv_mounted(d), "the disk is back after the playback");
    g_free(mzr);
}

void test_replay_refused_qd(void) { s_replay_refused(DRV_QD); }
void test_replay_refused_fdd(void) { s_replay_refused(DRV_FDD); }

/**
 * @brief Snapshot, který mění druh Quick Disku, se nenačte přes obraz se změnami, které nejde uložit.
 *
 * Dřív snap_qdisk_load() obraz zavřel uprostřed načtení bez kontroly.
 */
void test_snapshot_kind_change_refused(void)
{
    make_image(DRV_QD, s_a);
    const guint8 orig = file_byte(s_a, OFF1);
    QDISK_SET_TYPE_VIRTUAL();
    g_emulator.paused = true;
    uint8_t *buf = NULL;
    size_t size = 0;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_save_to_buffer("release guard", &buf, &size));
    drv_insert(DRV_QD, s_a);
    drv_write(DRV_QD, OFF1, VAL1);

    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    en_SNAPSHOT_RESULT r = snapshot_load_from_buffer(buf, size);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_ERR_UNSAVED_MEDIA, r, snapshot_result_to_string(r));
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_IMAGE);
    check_kept(DRV_QD, orig, "the refused load keeps the image and its changes");

    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    r = snapshot_load_from_buffer(buf, size);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, r, snapshot_result_to_string(r));
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_VIRTUAL);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(VAL1, file_byte(s_a, OFF1), "saved before the load");
    g_free(buf);
    QDISK_SET_TYPE_IMAGE();
}

/** @brief Kořen SD karty před buňkou s kartou (obnoví card_end()). */
static char *s_saved_sd = NULL;

/** @brief Karta s firmwarem 0.37 nad čerstvým kořenem SD buňky; vypnutá, zavádění přes Quick Disk. */
static void card_begin(int boot_srom)
{
    s_saved_sd = g_strdup(unicard_get_sd_root_dirpath());
    char *sd = g_build_filename(s_dir, "sd", NULL);
    unicard_set_sd_root_dirpath(sd);
    g_free(sd);
    const st_UNICARD_FW_DESC *fw = unicard_fw_find("uc3-0.37");
    TEST_ASSERT_NOT_NULL(fw);
    g_unicard.fw = fw;
    unicard_set_boot_srom(boot_srom);
    (void) unicard_take_refused_unsaved();
}

/** @brief Vypne kartu (bez vložené chyby) a vrátí kořen SD. */
static void card_end(void)
{
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_FALSE(UNICARD_TEST_IS_CONNECTED);
    unicard_set_boot_srom(0);
    unicard_set_sd_root_dirpath(s_saved_sd);
    g_free(s_saved_sd);
    s_saved_sd = NULL;
}

/** @brief MCP periph_attach / periph_detach kind=unicard. */
static int mcp_unicard(bool attach, bool discard, st_DBGAPI_PERIPH_PARAM *p)
{
    memset(p, 0, sizeof(*p));
    p->kind = DBGAPI_PERIPH_KIND_UNICARD;
    p->discard_unsaved = discard ? 1 : 0;
    (void) dbgapi_run(attach ? DBGAPI_CMD_PERIPH_ATTACH : DBGAPI_CMD_PERIPH_DETACH, p);
    return p->out_result;
}

/**
 * @brief Zapnutí karty, které převezme Quick Disk, nezavře obraz uživatele se změnami, které nejde uložit.
 *
 * Přímo, zásahem GUI (dialog a souhlas) i příkazem MCP (-13, `discard_unsaved`).
 */
void test_card_connect_refused_keeps_user_qd(void)
{
    card_begin(0);
    make_image(DRV_QD, s_a);
    const guint8 orig = file_byte(s_a, OFF1);
    drv_insert(DRV_QD, s_a);
    drv_write(DRV_QD, OFF1, VAL1);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);

    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    TEST_ASSERT_FALSE_MESSAGE(UNICARD_TEST_IS_CONNECTED, "the card stays disconnected");
    TEST_ASSERT_TRUE(unicard_take_refused_unsaved());
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_IMAGE);
    check_kept(DRV_QD, orig, "direct connect");

    /* MCP bez souhlasu */
    st_DBGAPI_PERIPH_PARAM p;
    TEST_ASSERT_EQUAL_INT(-13, mcp_unicard(true, false, &p));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(p.out_warning, "Unsaved changes"), p.out_warning);
    TEST_ASSERT_FALSE(UNICARD_TEST_IS_CONNECTED);
    check_kept(DRV_QD, orig, "MCP connect");

    /* GUI: odmítnutí s dialogem, pak souhlas */
    TEST_ASSERT_NOT_EQUAL_UINT32(0, unicard_request_set_connected(1));
    TEST_ASSERT_TRUE(poll_last_rc() < 0);
    st_DEVICE_REQ_UNSAVED u;
    TEST_ASSERT_TRUE_MESSAGE(device_request_take_unsaved(&u), "the GUI offers the unsaved changes dialog");
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_KIND_QD, u.error.kind);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MEDIA_UNSAVED_ACTION_CHANGE, u.action, "connect offers Change without saving");
    check_kept(DRV_QD, orig, "GUI connect");
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, poll_last_rc(), "connect without saving");
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_UNICARD);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(orig, file_byte(s_a, OFF1), "discarded changes were not written");
    card_end();
}

/** @brief MCP periph_attach unicard s `discard_unsaved` zahodí změny Quick Disku uživatele a kartu zapne. */
void test_card_connect_mcp_discard(void)
{
    card_begin(0);
    make_image(DRV_QD, s_a);
    const guint8 orig = file_byte(s_a, OFF1);
    drv_insert(DRV_QD, s_a);
    drv_write(DRV_QD, OFF1, VAL1);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    st_DBGAPI_PERIPH_PARAM p;
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, mcp_unicard(true, true, &p), p.out_warning);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    TEST_ASSERT_EQUAL_UINT8(1, p.out_discarded);
    TEST_ASSERT_EQUAL_STRING("Quick Disk", p.out_discarded_names);
    TEST_ASSERT_EQUAL_HEX8(orig, file_byte(s_a, OFF1));
    card_end();
}

/**
 * @brief Obraz karty v FDD (cached) se změnami, které nejde uložit: MOUNT firmwaru ani vypnutí karty ho nezavře.
 */
void test_card_fdd_image_refused(void)
{
    card_begin(0);
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    make_image(DRV_FDD, s_a);
    const guint8 orig = file_byte(s_a, OFF1);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    TEST_ASSERT_EQUAL_INT(1, unicard_fdc_mount_host(0, s_a));
    TEST_ASSERT_TRUE(g_fdc[FDC0].drive[0].cfg_keep);
    TEST_ASSERT_EQUAL_INT(HANDLER_TYPE_MEMORY, drv_handler(DRV_FDD)->type);
    drv_write(DRV_FDD, OFF1, VAL1);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);

    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, unicard_fdc_mount_host(0, NULL), "firmware UNMOUNT refused");
    check_kept(DRV_FDD, orig, "firmware UNMOUNT");

    (void) unicard_take_refused_unsaved();
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_TRUE_MESSAGE(UNICARD_TEST_IS_CONNECTED, "the card stays connected");
    TEST_ASSERT_TRUE(unicard_take_refused_unsaved());
    check_kept(DRV_FDD, orig, "direct disconnect");

    st_DBGAPI_PERIPH_PARAM p;
    TEST_ASSERT_EQUAL_INT(-13, mcp_unicard(false, false, &p));
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    check_kept(DRV_FDD, orig, "MCP disconnect");

    /* změna firmwaru kartu vypíná a zapíná: také odmítnuta */
    const st_UNICARD_FW_DESC *fw = g_unicard.fw;
    const st_UNICARD_FW_DESC *other = unicard_fw_find("uc3-0.26");
    if (other && other->available_on(g_mzarch_platform_numeric)) {
        unicard_set_fw(other);
        TEST_ASSERT_TRUE(g_unicard.fw == fw);
        TEST_ASSERT_TRUE(unicard_take_refused_unsaved());
        check_kept(DRV_FDD, orig, "firmware change");
    }

    TEST_ASSERT_EQUAL_INT_MESSAGE(0, mcp_unicard(false, true, &p), p.out_warning);
    TEST_ASSERT_FALSE(UNICARD_TEST_IS_CONNECTED);
    TEST_ASSERT_EQUAL_UINT8(1, p.out_discarded);
    TEST_ASSERT_EQUAL_STRING("FDD 0", p.out_discarded_names);
    TEST_ASSERT_EQUAL_HEX8(orig, file_byte(s_a, OFF1));
    card_end();
}

/**
 * @brief Firmware se zavaděčem SROM: obraz karty (unicard_host_qd_attach()) nepřevezme Quick Disk uživatele se změnami, které nejde uložit.
 */
void test_card_qd_attach_refused(void)
{
    card_begin(1);
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    TEST_ASSERT_TRUE_MESSAGE(QDISK_TEST_TYPE_IMAGE, "the SROM loader leaves the Quick Disk to the user");
    make_image(DRV_QD, s_a);
    const guint8 orig = file_byte(s_a, OFF1);
    drv_insert(DRV_QD, s_a);
    drv_write(DRV_QD, OFF1, VAL1);
    char *card = g_build_filename(s_dir, "card.mzq", NULL);
    make_image(DRV_QD, card);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);

    TEST_ASSERT_EQUAL_INT(0, unicard_host_qd_attach(card));
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_IMAGE);
    check_kept(DRV_QD, orig, "card image attach");

    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    TEST_ASSERT_EQUAL_INT(1, unicard_host_qd_attach(card));
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_UNICARD);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(VAL1, file_byte(s_a, OFF1), "saved before the card took the drive");
    TEST_ASSERT_EQUAL_INT(0, unicard_host_qd_attach(NULL));
    g_free(card);
    card_end();
}


/* ------------------------------------------------------------------ */
/* Opravy po revizi                                                    */
/* ------------------------------------------------------------------ */

/** @brief Zapíše `unicard/qd.cfg` s obrazem `CARD.MZQ` v kořeni SD karty (vytvoří i obraz). */
static void card_write_qd_cfg(void)
{
    char *img = g_build_filename(unicard_get_sd_root_dirpath(), "CARD.MZQ", NULL);
    make_image(DRV_QD, img);
    g_free(img);
    char *cfg = g_build_filename(unicard_get_sd_root_dirpath(), "unicard", "qd.cfg", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(cfg, "/CARD.MZQ", -1, NULL));
    g_free(cfg);
}

/**
 * @brief Zavaděč SROM a `qd.cfg`: obraz karty QD uživatele se změnami nepřevezme, zapnutí ale proběhne (revize R1).
 *
 * Před opravou: zapnutí karty proběhlo, převzetí Quick Disku podle `qd.cfg`
 * se odmítlo a nastavilo příznak odmítnutí kartou, takže zásah vrátil -1
 * a GUI nabídlo "Change without saving", jehož opakování nic neudělalo
 * (karta už připojená). Nově je zapnutí provedené (rc 0, bez dialogu),
 * Quick Disk zůstane uživateli i se změnami a karta ho převezme při
 * dalším resetu MZ, až změny půjde uložit.
 */
void test_card_srom_qd_cfg_connect_done(void)
{
    card_begin(1);
    g_unicard.runtime_check_on_connect = 0;
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);       /* založí kořen SD a běhové soubory */
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    card_write_qd_cfg();
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    TEST_ASSERT_FALSE(UNICARD_TEST_IS_CONNECTED);

    make_image(DRV_QD, s_a);
    const guint8 orig = file_byte(s_a, OFF1);
    drv_insert(DRV_QD, s_a);
    drv_write(DRV_QD, OFF1, VAL1);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);

    TEST_ASSERT_NOT_EQUAL_UINT32(0, unicard_request_set_connected(1));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, poll_last_rc(), "the card is connected: the request is done");
    st_DEVICE_REQ_UNSAVED u;
    TEST_ASSERT_FALSE_MESSAGE(device_request_take_unsaved(&u), "no dialog: there is nothing to repeat");
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    TEST_ASSERT_TRUE_MESSAGE(QDISK_TEST_TYPE_IMAGE, "the Quick Disk stays with the user");
    check_kept(DRV_QD, orig, "SROM connect with qd.cfg");

    /* MCP: totéž, výsledek 0 */
    unicard_set_connected(UNICARD_CONNECTION_DISCONNECTED);
    st_DBGAPI_PERIPH_PARAM p;
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, mcp_unicard(true, false, &p), p.out_warning);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    check_kept(DRV_QD, orig, "MCP SROM connect");

    /* příčina odstraněná: reset MZ obraz karty vloží, změny uživatele se uloží */
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    unicard_reset();
    TEST_ASSERT_TRUE_MESSAGE(QDISK_TEST_TYPE_UNICARD, "the card takes the drive at the next MZ reset");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(VAL1, file_byte(s_a, OFF1), "saved before the card took the drive");
    card_end();
}

/**
 * @brief Zásah karty beze změny nevrátí odmítnutí ze staršího MOUNT a dialog se bez chyby neotevře (revize R2).
 *
 * Před opravou: MOUNT firmwaru odmítnutý kvůli neuložitelným změnám nechal
 * příznak odmítnutí kartou; zásah beze změny (připojení připojené karty,
 * týž kořen SD, týž firmware) ho vrátil jako -1 a GUI otevřelo dialog bez
 * platné chyby (médium "RAM disk").
 */
void test_card_stale_refusal(void)
{
    card_begin(0);
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    make_image(DRV_FDD, s_a);
    const guint8 orig = file_byte(s_a, OFF1);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    TEST_ASSERT_EQUAL_INT(1, unicard_fdc_mount_host(0, s_a));
    drv_write(DRV_FDD, OFF1, VAL1);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    TEST_ASSERT_EQUAL_INT(-1, unicard_fdc_mount_host(0, NULL));

    st_DEVICE_REQ_UNSAVED u;
    TEST_ASSERT_NOT_EQUAL_UINT32(0, unicard_request_set_connected(1));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, poll_last_rc(), "connect of a connected card");
    TEST_ASSERT_FALSE(device_request_take_unsaved(&u));
    char *root = g_strdup(unicard_get_sd_root_dirpath());
    TEST_ASSERT_NOT_EQUAL_UINT32(0, unicard_request_set_sd_root(root));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, poll_last_rc(), "the same SD root");
    TEST_ASSERT_FALSE(device_request_take_unsaved(&u));
    g_free(root);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, unicard_request_set_fw(g_unicard.fw->id));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, poll_last_rc(), "the same firmware");
    TEST_ASSERT_FALSE(device_request_take_unsaved(&u));
    st_DBGAPI_PERIPH_PARAM p;
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, mcp_unicard(true, false, &p), p.out_warning);
    check_kept(DRV_FDD, orig, "requests without a change");

    /* odmítnutí bez zaznamenané chyby dialog neotevře (pojistka v device_request_poll()) */
    TEST_ASSERT_NOT_EQUAL_UINT32(0, unicard_request_set_connected(0));
    TEST_ASSERT_TRUE_MESSAGE(poll_last_rc() < 0, "disconnect refused: the card image cannot be saved");
    TEST_ASSERT_TRUE(device_request_take_unsaved(&u));
    TEST_ASSERT_TRUE_MESSAGE(u.error.valid, "the dialog has a valid error");
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_KIND_FDD, u.error.kind);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    card_end();
}

/**
 * @brief Souhlas se zahozením se uplatní jen na médium, které se opravdu zavřelo (revize R3).
 *
 * Firmware 0.37 se zavaděčem na Quick Disku, uživatel si Quick Disk vzal
 * (MZ-1F11 se změnami, které nejde uložit). Změna kořene SD kontrolou před
 * vypnutím změny Quick Disku se souhlasem zahodí, ale nové zapnutí se
 * zastaví na kontrole běhových souborů (nový kořen je má neúplné) a Quick Disk
 * zůstane vložený. Před opravou zůstal obraz bez příznaku změn (a v seznamu
 * zahozených). Změna firmwaru jde touž cestou (unicard_reconnect_save_before_release()).
 */
void test_card_sd_root_discard_not_released(void)
{
    card_begin(0);
    g_unicard.runtime_check_on_connect = 1;
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);       /* běhové soubory 0.37 */
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    make_image(DRV_QD, s_a);
    const guint8 orig = file_byte(s_a, OFF1);
    drv_insert(DRV_QD, s_a);                                  /* uživatel vzal Quick Disk kartě */
    drv_write(DRV_QD, OFF1, VAL1);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    /* nový kořen s neúplnými běhovými soubory: kontrola při zapnutí ho odmítne */
    char *root2 = g_build_filename(s_dir, "sd2", NULL);
    char *rt2 = g_build_filename(root2, "unicard", NULL);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(rt2, 0755));
    char *junk = g_build_filename(rt2, "mgr.mzf", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(junk, "x", 1, NULL));
    g_free(junk);
    g_free(rt2);

    TEST_ASSERT_NOT_EQUAL_UINT32(0, unicard_request_set_sd_root(root2));
    TEST_ASSERT_TRUE(poll_last_rc() < 0);
    st_DEVICE_REQ_UNSAVED u;
    TEST_ASSERT_TRUE(device_request_take_unsaved(&u));
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_KIND_QD, u.error.kind);
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit_discard(&u));
    (void) poll_last_rc();
    TEST_ASSERT_FALSE_MESSAGE(UNICARD_TEST_IS_CONNECTED, "runtime check: the card stays disconnected");
    TEST_ASSERT_TRUE(g_unicard_runtime_mismatch_pending);
    g_unicard_runtime_mismatch_pending = 0;
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_IMAGE);
    TEST_ASSERT_TRUE(drv_mounted(DRV_QD));
    TEST_ASSERT_TRUE_MESSAGE(drv_dirty(DRV_QD), "the image was not closed: its changes are kept");
    TEST_ASSERT_FALSE_MESSAGE(media_unsaved_discarded_get(0, NULL, NULL), "nothing is reported as discarded");
    TEST_ASSERT_EQUAL_HEX8(orig, file_byte(s_a, OFF1));
    g_free(root2);
    card_end();
}

/** @brief Disketa uživatele, kterou karta vysunula, se vrátí chráněná; po resetu uživatele bez ochrany. */
void test_card_fdd_keeps_replay_protection(void)
{
    card_begin(0);
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    make_image(DRV_FDD, s_a);
    char *card = g_build_filename(s_dir, "card.dsk", NULL);
    make_image(DRV_FDD, card);
    drv_insert(DRV_FDD, s_a);
    (void) replay_media_set_protect(true);
    st_FDDrive *drv = &g_fdc[FDC0].drive[0];

    TEST_ASSERT_EQUAL_INT(1, unicard_fdc_mount_host(0, NULL));      /* UMOUNT programem */
    TEST_ASSERT_FALSE(drv->mounted);
    TEST_ASSERT_EQUAL_INT(1, unicard_host_fdc_release(0));
    TEST_ASSERT_TRUE(drv->mounted);
    TEST_ASSERT_TRUE_MESSAGE(drv->readonly && fdc_drive_replay_protected(&g_fdc[FDC0], 0), "given back after UMOUNT");

    TEST_ASSERT_EQUAL_INT(1, unicard_fdc_mount_host(0, NULL));
    TEST_ASSERT_EQUAL_INT(1, unicard_fdc_mount_host(0, card));
    TEST_ASSERT_TRUE_MESSAGE(fdc_drive_replay_protected(&g_fdc[FDC0], 0), "card image after UMOUNT");
    TEST_ASSERT_EQUAL_INT(1, unicard_host_fdc_release(0));
    TEST_ASSERT_TRUE_MESSAGE(fdc_drive_replay_protected(&g_fdc[FDC0], 0), "given back after a card image");

    /* ručně odemčenou mechaniku karta znovu nezamkne */
    fdc_drive_set_replay_protect(&g_fdc[FDC0], 0, 0);
    TEST_ASSERT_EQUAL_INT(1, unicard_fdc_mount_host(0, card));
    TEST_ASSERT_FALSE(fdc_drive_replay_protected(&g_fdc[FDC0], 0));

    /* média přehrávaného záznamu se nechrání */
    g_replay_mode = REPLAY_MODE_PLAYING;
    TEST_ASSERT_FALSE(replay_media_protect_wanted());
    g_replay_mode = REPLAY_MODE_OFF;
    snapshot_media_set_replay_load(true);
    TEST_ASSERT_FALSE(replay_media_protect_wanted());
    snapshot_media_set_replay_load(false);
    TEST_ASSERT_TRUE(replay_media_protect_wanted());

    (void) replay_media_set_protect(false);                         /* reset od uživatele */
    TEST_ASSERT_EQUAL_INT(1, unicard_fdc_mount_host(0, NULL));
    TEST_ASSERT_EQUAL_INT(1, unicard_host_fdc_release(0));
    TEST_ASSERT_TRUE(drv->mounted);
    TEST_ASSERT_FALSE(drv->readonly);
    g_free(card);
    card_end();
}

/** @brief Quick Disk uživatele, který převzala a vrátila karta, zůstane chráněný; po resetu uživatele ne. */
void test_card_qd_keeps_replay_protection(void)
{
    card_begin(1);
    unicard_set_connected(UNICARD_CONNECTION_CONNECTED);
    TEST_ASSERT_TRUE(UNICARD_TEST_IS_CONNECTED);
    make_image(DRV_QD, s_a);
    char *card = g_build_filename(s_dir, "card.mzq", NULL);
    make_image(DRV_QD, card);
    drv_insert(DRV_QD, s_a);
    (void) replay_media_set_protect(true);
    TEST_ASSERT_TRUE(qdisk_replay_protected());

    TEST_ASSERT_EQUAL_INT(1, unicard_host_qd_attach(card));
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_UNICARD);
    TEST_ASSERT_TRUE_MESSAGE(qdisk_replay_protected(), "card image");
    TEST_ASSERT_EQUAL_INT(0, unicard_host_qd_attach(NULL));
    TEST_ASSERT_TRUE(QDISK_TEST_TYPE_IMAGE);
    TEST_ASSERT_TRUE(drv_mounted(DRV_QD));
    TEST_ASSERT_TRUE_MESSAGE(g_qdisk.readonly && qdisk_replay_protected(), "given back to the user");

    (void) replay_media_set_protect(false);                         /* reset od uživatele */
    TEST_ASSERT_EQUAL_INT(1, unicard_host_qd_attach(card));
    TEST_ASSERT_FALSE(qdisk_replay_protected());
    TEST_ASSERT_EQUAL_INT(0, unicard_host_qd_attach(NULL));
    TEST_ASSERT_TRUE(drv_mounted(DRV_QD));
    TEST_ASSERT_FALSE(g_qdisk.readonly);
    g_free(card);
    card_end();
}

/* ------------------------------------------------------------------ */
/* Kostra                                                              */
/* ------------------------------------------------------------------ */

/** @brief Mechaniky prázdné, volby výchozí. */
static void media_reset(void)
{
    if (g_qdisk.connected) qdisk_umount();
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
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
    device_request_clear();
    /* buňka, která selhala uprostřed přehrávání, nesmí shodit další */
    if (replay_is_active()) {
        g_emulator.paused = true;
        replay_request_stop();
        replay_on_paused();
    }
    g_replay_mode = REPLAY_MODE_OFF;
    snapshot_media_set_replay_load(false);
    (void) replay_media_set_protect(false);
    s_saved_fdc_connected = g_fdc[FDC0].connected;
    s_saved_qd_connected = g_qdisk.connected;
    s_saved_qd_type = g_qdisk.type;
    s_saved_unicard_connected = (int) g_unicard.connected;
    g_unicard.connected = UNICARD_CONNECTION_DISCONNECTED;
    TEST_ASSERT_FALSE(unicard_qd_loader_available());
    g_fdc[FDC0].connected = FDC_CONNECTED;
    media_reset();
    s_cell++;
    char name[32];
    snprintf(name, sizeof(name), "c%03u", s_cell);
    g_free(s_dir);
    s_dir = g_build_filename(s_root, name, NULL);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(s_dir, 0755));
    /* profil buňky: náhradní kopie nesmí jít do build/ */
    snprintf(name, sizeof(name), "p%03u", s_cell);
    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = g_build_filename(s_root, name, NULL);
    g_free(s_a);
    s_a = g_build_filename(s_dir, "a.img", NULL);
}

/** @brief Po buňce: vložení chyby vypnuté, mechaniky prázdné, připojení zpět. */
void tearDown(void)
{
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    drv_eject(DRV_QD);
    drv_eject(DRV_FDD);
    media_reset();
    g_fdc[FDC0].connected = s_saved_fdc_connected;
    g_qdisk.connected = s_saved_qd_connected;
    g_qdisk.type = s_saved_qd_type;
    g_unicard.connected = (en_UNICARD_CONNECTION) s_saved_unicard_connected;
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
    s_root = g_dir_make_tmp("mztest-relguard-XXXXXX", NULL);
    if (!s_root) return 1;
    s_saved_cfg_dir = g_strdup(g_sdlapp->paths->cfg_dir);
    replay_init();

    UNITY_BEGIN();
    RUN_TEST(test_periph_qd_unicard_refused_keeps_changes);
    RUN_TEST(test_request_qd_unicard_refused_before_save);
    RUN_TEST(test_rollback_qd);
    RUN_TEST(test_rollback_fdd);
    RUN_TEST(test_rollback_closed_qd);
    RUN_TEST(test_rollback_closed_fdd);
    RUN_TEST(test_replay_refused_qd);
    RUN_TEST(test_replay_refused_fdd);
    RUN_TEST(test_snapshot_kind_change_refused);
    RUN_TEST(test_card_connect_refused_keeps_user_qd);
    RUN_TEST(test_card_connect_mcp_discard);
    RUN_TEST(test_card_fdd_image_refused);
    RUN_TEST(test_card_qd_attach_refused);
    RUN_TEST(test_card_srom_qd_cfg_connect_done);
    RUN_TEST(test_card_stale_refusal);
    RUN_TEST(test_card_sd_root_discard_not_released);
    RUN_TEST(test_card_fdd_keeps_replay_protection);
    RUN_TEST(test_card_qd_keeps_replay_protection);
    int result = UNITY_END();

    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = s_saved_cfg_dir;
    s_saved_cfg_dir = NULL;
    rm_tree(s_root);
    g_free(s_root);
    g_free(s_dir);
    g_free(s_a);
    mztest_teardown();
    return result;
}
