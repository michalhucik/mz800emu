/**
 * @file test_ramdisk_single_writer.c
 * @brief Jeden zapisovatel na fyzický soubor a smíření RAM disků po snapshotu (E25, E25b).
 *
 * P2: tentýž soubor (stejná cesta, jiná cesta k témuž souboru, pevný
 * odkaz) chtějí dvě média. Přímé volání jádra (ramdisk_std_init(),
 * ramdisk_std_attach_external(), ramdisk_pezik_init()) je cesta startu
 * z INI a načtení snapshotu: médium uživatele (MZ-1R18, Pezik) ustoupí,
 * záloha se odpojí (RAMDISK_BACKUP_DETACHED_SHARED, E25b); Quick Disk
 * dostane ochranu proti zápisu. Volba uživatele (menu, MCP přes
 * ramdisk_request) a připojení obrazu kartou (unicard_host_ramdisk_attach(),
 * MOUNT 4) se odmítnou a nezmění nic (E25b). Kontroluje se obsah souboru
 * (délka, SHA-256, první bajt) po odpojení a po uložení jako při ukončení.
 *
 * E25b H1: identita souboru, který při převzetí ještě neexistoval, se
 * doplní při porovnání. H2: FDD v režimu DISCARD a Pezik se zálohou
 * odpojenou snapshotem nejsou zapisovatelé. H3: zrušení ochrany FDD
 * i Quick Disku při jiném zapisovateli se odmítne i s volbou v nastavení.
 *
 * P1 (N14, P-M): snapshot připojí Pezik 0E8h přes overlay karty (overlay
 * uvolní porty a uloží neuložené bloky; když uložení selže, Pezik zůstane
 * odpojený) a Pezik se zálohou, který cíl odpojený má (záloha se nepřepíše
 * pamětí FFh; výslovné připojení ji znovu načte a zápis obnoví).
 *
 * Testy E25 používají jen API stavu před E25 (b90ebb1ab), testy E25b jen
 * API stavu b7615a324 (kromě testu režimu ustoupení, který se bez
 * ramdisk_writers_yield_begin() nepřeloží a vynechá), aby šly přeložit
 * proti starému stavu a ukázat chybu.
 */

#include "mztest.h"

#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#ifdef G_OS_WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "emulator/snapshot/snapshot.h"
#include "emulator/emulator.h"
#include "device_request.h"
#include "replay.h"
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/ramdisk/ramdisk_request.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/unicard/unicard.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"
#include "hw-generic/fdc/fdc_request.h"
#include "hw-generic/qdisk/qdisk_request.h"
#include "cfgmain.h"
#include "libs/cfgfile/cfgroot.h"

#ifndef RAMDISK_BACKUP_DETACHED_SHARED
/** @brief Hodnota z ramdisk.h E25b (starý stav ji nezná; tam test selže na porovnání). */
#define RAMDISK_BACKUP_DETACHED_SHARED 2
#endif

/** @brief Uložení Peziku jako při ukončení (ramdisk.c; v ramdisk.h stavu před E25 deklarace chybí). */
extern void ramdisk_pezik_save(unsigned pezik_type);

/** @brief Délka obrazu karty a zálohy MZ-1R18 (64 KiB). */
#define IMG_LEN (64u * 1024u)
/** @brief Délka zálohy Peziku (8 x 64 KiB). */
#define PEZIK_LEN (512u * 1024u)

/** @brief Dočasný adresář testu. */
static char *s_dir = NULL;
/** @brief Hlavní soubor scénáře (obraz karty, záloha). */
static char *s_file = NULL;
/** @brief Pevný odkaz na s_file. */
static char *s_link = NULL;
/** @brief Jiná cesta k s_file (přes `sub/..`). */
static char *s_other = NULL;
/** @brief Pomocný soubor pro stav, ve kterém se pořizuje snapshot. */
static char *s_aux = NULL;


/**
 * @brief Vytvoří soubor @p path s výplní @p fill a délkou @p len.
 */
static void make_file(const char *path, guint8 fill, size_t len)
{
    guint8 *buf = g_malloc(len);
    memset(buf, fill, len);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *) buf, (gssize) len, NULL));
    g_free(buf);
}


/**
 * @brief Pevný odkaz @p link na @p target (Windows CreateHardLinkW, jinde link()).
 * @return 1 = vytvořen, 0 = systém ho nevytvořil.
 */
static int make_hardlink(const char *target, const char *link_path)
{
    g_remove(link_path);
#ifdef G_OS_WIN32
    wchar_t *t = g_utf8_to_utf16(target, -1, NULL, NULL, NULL);
    wchar_t *l = g_utf8_to_utf16(link_path, -1, NULL, NULL, NULL);
    int ok = (t && l && CreateHardLinkW(l, t, NULL)) ? 1 : 0;
    g_free(t);
    g_free(l);
    return ok;
#else
    return link(target, link_path) == 0 ? 1 : 0;
#endif
}


/**
 * @brief Ověří soubor: délka @p len, výplň @p fill s bajtem 0 = @p first (SHA-256).
 */
static void check_file(const char *path, size_t len, guint8 fill, guint8 first, const char *what)
{
    gchar *data = NULL;
    gsize got = 0;
    char msg[224];
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, &got, NULL), what);
    snprintf(msg, sizeof(msg), "%s: file length", what);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(len, got, msg);
    guint8 *want = g_malloc(len);
    memset(want, fill, len);
    want[0] = first;
    gchar *a = g_compute_checksum_for_data(G_CHECKSUM_SHA256, want, len);
    gchar *b = g_compute_checksum_for_data(G_CHECKSUM_SHA256, (const guchar *) data, got);
    snprintf(msg, sizeof(msg), "%s: SHA-256 (byte 0 %02Xh, expected %02Xh)", what, (guint8) data[0], first);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(a, b, msg);
    g_free(a);
    g_free(b);
    g_free(want);
    g_free(data);
}


/** @brief Zápis programu MZ na adresu 0 banky 0 MZ-1R18 (aktivní médium). */
static void bus_write0(guint8 v)
{
    ramdisk_std_write_byte(0xE9, 0);
    ramdisk_std_write_byte(0xEB, 0);
    ramdisk_std_write_byte(0xEA, v);
}


/** @brief Čtení bajtu 0 banky 0 MZ-1R18 přes porty. */
static guint8 bus_read0(void)
{
    ramdisk_std_write_byte(0xE9, 0);
    ramdisk_std_write_byte(0xEB, 0);
    return ramdisk_std_read_byte(0xEA);
}


/** @brief Uloží snapshot do bufferu (v pauze); volající uvolní g_free(). */
static uint8_t *snap_save(size_t *size)
{
    g_emulator.paused = true;
    uint8_t *buf = NULL;
    en_SNAPSHOT_RESULT res = snapshot_save_to_buffer("single writer", &buf, size);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, res, snapshot_result_to_string(res));
    return buf;
}


/** @brief Načte snapshot z bufferu (v pauze) a buffer uvolní. */
static void snap_load(uint8_t *buf, size_t size)
{
    g_emulator.paused = true;
    en_SNAPSHOT_RESULT res = snapshot_load_from_buffer(buf, size);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, res, snapshot_result_to_string(res));
    g_free(buf);
}


/** @brief Zapíše malý DSK (2 stopy, 16 x 256 B, výplň FFh) do souboru (jako test_fdc_shared_image.c). */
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


/** @brief První bajt souboru (soubor musí jít přečíst). */
static guint8 file_first_byte(const char *path)
{
    gchar *data = NULL;
    gsize got = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(path, &data, &got, NULL));
    TEST_ASSERT_TRUE(got > 0);
    guint8 b = (guint8) data[0];
    g_free(data);
    return b;
}


/**
 * @brief Provede čekající zásahy (device_request_poll()) a vrátí rc posledního.
 * @return rc posledního zásahu (0 = provedeno, -1 = odmítnuto).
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


/** @brief Vysune obě mechaniky FDD prvního řadiče a vrátí jejich volby do výchozích. */
static void fdd_reset(void)
{
    for (unsigned d = 0; d < 2; d++) {
        fdc_umount(&g_fdc[FDC0], d);
        fdc_cfg_set_readonly(&g_fdc[FDC0], d, 0);
        fdc_cfg_set_storage_mode(&g_fdc[FDC0], d, "cached");
    }
}


/** @brief Uložené `connected` řadiče FDC0 (obnova v tearDown). */
static unsigned s_saved_fdc_connected;


/** @brief Před testem: RAM disky i overlay odpojené, čerstvý soubor 64 KiB s 42h, FDD prázdné. */
void setUp(void)
{
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
    (void) ramdisk_std_detach_external();
    RAMDISK_DISCONNECT_ALL();
    make_file(s_file, 0x42, IMG_LEN);
    g_remove(s_link);
    s_saved_fdc_connected = g_fdc[FDC0].connected;
    g_fdc[FDC0].connected = FDC_CONNECTED;
    fdd_reset();
}

/** @brief Po testu: overlay, RAM disky, Quick Disk a FDD odpojit. */
void tearDown(void)
{
    (void) ramdisk_std_detach_external();
    RAMDISK_DISCONNECT_ALL();
    if (g_qdisk.connected) qdisk_umount();
    qdisk_set_write_protected(0);
    fdd_reset();
    g_fdc[FDC0].connected = s_saved_fdc_connected;
    device_request_clear();
    g_emulator.paused = false;
}


/**
 * @brief Obrácené pořadí N12: overlay drží soubor, uživatel přepne zálohu MZ-1R18 na tentýž soubor.
 * @param user_path Cesta, kterou dostane MZ-1R18 (tentýž soubor).
 * @param what Popis.
 */
static void reverse_order(const char *user_path, const char *what)
{
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(s_file, 0x00, 0));
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, (char *) user_path);
    /* jádro = cesta startu z INI: MZ-1R18 ustoupí a ohlásí to (E25b) */
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_BACKUP_DETACHED_SHARED, g_ramdisk.std.backup_detached,
                                  "MZ-1R18 yields to the card image");
    bus_write0(0x5A);                       /* aktivní je overlay karty */
    TEST_ASSERT_EQUAL_HEX8(0x5A, bus_read0());
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    check_file(s_file, IMG_LEN, 0x42, 0x5A, what);
    ramdisk_std_save();                     /* jako při ukončení */
    check_file(s_file, IMG_LEN, 0x42, 0x5A, what);
    RAMDISK_DISCONNECT_ALL();
    check_file(s_file, IMG_LEN, 0x42, 0x5A, what);
}


/** @brief N12 obráceně, stejná cesta: záloha uživatele obraz karty nepřepíše. */
void test_reverse_order_same_path(void)
{
    reverse_order(s_file, "reverse, same path");
}


/** @brief N12 obráceně přes pevný odkaz. */
void test_reverse_order_hardlink(void)
{
    if (!make_hardlink(s_file, s_link)) TEST_IGNORE_MESSAGE("hard links not supported here");
    reverse_order(s_link, "reverse, hard link");
}


/** @brief N12 obráceně přes jinou cestu (`sub/..`). */
void test_reverse_order_other_path(void)
{
    reverse_order(s_other, "reverse, other path");
}


/**
 * @brief N12 v pořadí z revize, cesta jádra (snapshot, start): MZ-1R18 drží soubor, overlay ho dostane přes pevný odkaz.
 *
 * Médium uživatele ustoupí (E25b): obraz karty zapisuje overlay, záloha
 * MZ-1R18 se nezapíše ani po odpojení karty a uložení jako při ukončení.
 */
void test_forward_order_hardlink(void)
{
    if (!make_hardlink(s_file, s_link)) TEST_IGNORE_MESSAGE("hard links not supported here");
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(s_link, 0x00, 0));
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_BACKUP_DETACHED_SHARED, g_ramdisk.std.backup_detached,
                                  "MZ-1R18 yields to the card image");
    bus_write0(0x5A);
    TEST_ASSERT_EQUAL_HEX8(0x5A, bus_read0());
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    check_file(s_file, IMG_LEN, 0x42, 0x5A, "forward, after card detach");
    TEST_ASSERT_EQUAL_HEX8(0x42, bus_read0());   /* zase uživatelské médium */
    ramdisk_std_save();
    RAMDISK_DISCONNECT_ALL();
    check_file(s_file, IMG_LEN, 0x42, 0x5A, "forward, after exit save");
}


/** @brief Pezik 0E8h a 068h se zálohou v témže souboru (pevný odkaz): zapisuje jen první. */
void test_pezik_same_file(void)
{
    make_file(s_aux, 0x11, PEZIK_LEN);
    if (!make_hardlink(s_aux, s_link)) TEST_IGNORE_MESSAGE("hard links not supported here");
    ramdisk_pezik_init(RAMDISK_PEZIK_E8, RAMDISK_CONNECTED, 0xff, PEZIK_BACKUPED_YES, s_aux);
    ramdisk_pezik_init(RAMDISK_PEZIK_68, RAMDISK_CONNECTED, 0xff, PEZIK_BACKUPED_YES, s_link);
    TEST_ASSERT_TRUE(g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected && g_ramdisk.pezik[RAMDISK_PEZIK_68].connected);
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_BACKUP_DETACHED_SHARED, g_ramdisk.pezik[RAMDISK_PEZIK_68].backup_detached,
                                  "Pezik 68h yields");
    g_ramdisk.pezik[RAMDISK_PEZIK_E8].memory[0] = 0xE8;
    g_ramdisk.pezik[RAMDISK_PEZIK_68].memory[0] = 0x68;
    ramdisk_pezik_save(RAMDISK_PEZIK_E8);
    ramdisk_pezik_save(RAMDISK_PEZIK_68);
    check_file(s_aux, PEZIK_LEN, 0x11, 0xE8, "pezik, after exit save");
    RAMDISK_DISCONNECT_ALL();
    check_file(s_aux, PEZIK_LEN, 0x11, 0xE8, "pezik, after disconnect");
}


/** @brief Quick Disk drží soubor, MZ-1R18 dostane tentýž soubor přes pevný odkaz: záloha se nezapíše. */
void test_qdisk_then_user(void)
{
    if (!make_hardlink(s_file, s_link)) TEST_IGNORE_MESSAGE("hard links not supported here");
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_file, 0));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_qdisk.readonly, "the Quick Disk is the first writer");
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_link);
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_BACKUP_DETACHED_SHARED, g_ramdisk.std.backup_detached,
                                  "MZ-1R18 yields to the Quick Disk");
    bus_write0(0x5A);
    ramdisk_std_save();
    RAMDISK_DISCONNECT_ALL();
    check_file(s_file, IMG_LEN, 0x42, 0x42, "qdisk first, MZ-1R18 second");
}


/** @brief MZ-1R18 drží soubor, Quick Disk dostane tentýž soubor jinou cestou: chráněný proti zápisu. */
void test_user_then_qdisk(void)
{
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_other, 0));
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_qdisk.readonly, "the Quick Disk is the second writer");
}


/**
 * @brief Quick Disk chráněný volbou uživatele se jako zapisovatel nepočítá;
 *        když soubor mezitím převezme MZ-1R18, zrušení ochrany se odmítne
 *        celé, i volba v nastavení zůstane (E25b H3).
 */
void test_qdisk_unprotect_after_user_took(void)
{
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_file, 0));
    qdisk_set_write_protected(1);
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_other);
    qdisk_set_write_protected(0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_qdisk.readonly, "the Quick Disk stays write-protected");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_qdisk.user_readonly, "the user setting stays write-protected");
    bus_write0(0x5A);
    ramdisk_std_save();
    check_file(s_file, IMG_LEN, 0x42, 0x5A, "MZ-1R18 stays the writer");
}


/**
 * @brief Snapshot s Pezikem 0E8h (bez MZ-1R18 a bez overlay), pomocná záloha.
 * @return Buffer snapshotu (velikost v @p size).
 */
static uint8_t *snapshot_with_pezik_e8(size_t *size)
{
    make_file(s_aux, 0x33, PEZIK_LEN);
    ramdisk_pezik_init(RAMDISK_PEZIK_E8, RAMDISK_CONNECTED, 0xff, PEZIK_BACKUPED_YES, s_aux);
    uint8_t *snap = snap_save(size);
    ramdisk_pezik_init(RAMDISK_PEZIK_E8, RAMDISK_DISCONNECTED, 0xff, PEZIK_BACKUPED_NO, "");
    return snap;
}


/** @brief N14: snapshot s Pezikem 0E8h nad overlay karty - overlay uloží změny a uvolní porty. */
void test_snapshot_pezik_e8_yields_overlay(void)
{
    size_t n = 0;
    uint8_t *snap = snapshot_with_pezik_e8(&n);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(s_file, 0x00, 0));
    bus_write0(0x53);                                /* neuložený blok overlay */
    snap_load(snap, n);
    TEST_ASSERT_TRUE_MESSAGE(g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected, "Pezik E8h from the snapshot is connected");
    TEST_ASSERT_NULL_MESSAGE(g_ramdisk.std.ext_filepath, "the card RAM disk gave the ports up");
    check_file(s_file, IMG_LEN, 0x42, 0x53, "N14, card image after load");
}


/** @brief N14: overlay nejde uložit - zůstane aktivní se změnou, Pezik 0E8h ze snapshotu se nepřipojí. */
void test_snapshot_pezik_e8_overlay_save_fails(void)
{
    size_t n = 0;
    uint8_t *snap = snapshot_with_pezik_e8(&n);
    char *moved = g_strconcat(s_file, ".away", NULL);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(s_file, 0x00, 0));
    bus_write0(0x53);
    TEST_ASSERT_EQUAL_INT(0, g_rename(s_file, moved));   /* uložení obrazu selže */
    snap_load(snap, n);
    TEST_ASSERT_FALSE_MESSAGE(g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected, "Pezik E8h stays disconnected");
    TEST_ASSERT_NOT_NULL_MESSAGE(g_ramdisk.std.ext_filepath, "the card RAM disk stays");
    TEST_ASSERT_EQUAL_HEX8(0x53, bus_read0());
    TEST_ASSERT_EQUAL_INT(0, g_rename(moved, s_file));
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    check_file(s_file, IMG_LEN, 0x42, 0x53, "N14 save failure, card image after detach");
    g_free(moved);
}


/**
 * @brief P-M: snapshot připojí Pezik se zálohou, který cíl má odpojený; záloha zůstane, výslovné připojení zápis obnoví.
 * @param slot RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
 */
static void pezik_snapshot_keeps_backup(int slot)
{
    char *mine = g_build_filename(s_dir, "pezik-mine.dat", NULL);
    make_file(s_aux, 0x33, PEZIK_LEN);
    make_file(mine, 0x42, PEZIK_LEN);
    ramdisk_pezik_init(slot, RAMDISK_CONNECTED, 0xff, PEZIK_BACKUPED_YES, s_aux);
    size_t n = 0;
    uint8_t *snap = snap_save(&n);
    ramdisk_pezik_init(slot, RAMDISK_DISCONNECTED, 0xff, PEZIK_BACKUPED_YES, mine);
    snap_load(snap, n);
    TEST_ASSERT_TRUE(g_ramdisk.pezik[slot].connected);
    ramdisk_pezik_save(slot);                           /* jako při ukončení */
    check_file(mine, PEZIK_LEN, 0x42, 0x42, "P-M, backup after exit save");
    /* výslovné připojení: obsah ze zálohy, zápisy se zase ukládají */
    ramdisk_pezik_init(slot, RAMDISK_CONNECTED, 0xff, PEZIK_BACKUPED_YES, mine);
    TEST_ASSERT_EQUAL_HEX8(0x42, g_ramdisk.pezik[slot].memory[1]);
    g_ramdisk.pezik[slot].memory[0] = 0x77;
    ramdisk_pezik_disconnect(slot);
    check_file(mine, PEZIK_LEN, 0x42, 0x77, "P-M, backup after explicit connect and disconnect");
    g_remove(mine);
    g_free(mine);
}


/** @brief P-M na Peziku 0E8h. */
void test_snapshot_pezik_e8_keeps_backup(void)
{
    pezik_snapshot_keeps_backup(RAMDISK_PEZIK_E8);
}


/** @brief P-M na Peziku 068h. */
void test_snapshot_pezik_68_keeps_backup(void)
{
    pezik_snapshot_keeps_backup(RAMDISK_PEZIK_68);
}


/**
 * @brief E25b H1: Pezik se zálohou, která při připojení neexistovala; po zápisu
 *        dostane Quick Disk tentýž soubor přes pevný odkaz - chráněný proti zápisu.
 */
void test_h1_new_backup_file_hardlink_qdisk(void)
{
    g_remove(s_aux);
    ramdisk_pezik_init(RAMDISK_PEZIK_68, RAMDISK_CONNECTED, 0xff, PEZIK_BACKUPED_YES, s_aux);
    TEST_ASSERT_TRUE(g_ramdisk.pezik[RAMDISK_PEZIK_68].connected);
    g_ramdisk.pezik[RAMDISK_PEZIK_68].memory[0] = 0x68;
    ramdisk_pezik_save(RAMDISK_PEZIK_68);                /* soubor vznikne */
    if (!make_hardlink(s_aux, s_link)) TEST_IGNORE_MESSAGE("hard links not supported here");
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_link, 0));
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_qdisk.readonly, "the Quick Disk is the second writer");
}


/**
 * @brief E25c K1: jako H1 se jménem souboru, kterému casefold mění tvar (ß -> ss).
 *
 * Na Windows je klíč cesty po casefold; nové otevření musí jít přes původní
 * tvar cesty, jinak se identita nedoplní a pevný odkaz se nepozná.
 */
void test_k1_non_ascii_name_hardlink_qdisk(void)
{
    char *name = g_build_filename(s_dir, "Stra\xc3\x9f" "e-\xc3\x84.dat", NULL);
    g_remove(name);
    ramdisk_pezik_init(RAMDISK_PEZIK_68, RAMDISK_CONNECTED, 0xff, PEZIK_BACKUPED_YES, name);
    TEST_ASSERT_TRUE(g_ramdisk.pezik[RAMDISK_PEZIK_68].connected);
    g_ramdisk.pezik[RAMDISK_PEZIK_68].memory[0] = 0x68;
    ramdisk_pezik_save(RAMDISK_PEZIK_68);                /* soubor vznikne */
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(name, G_FILE_TEST_EXISTS), "the backup with a non-ASCII name exists");
    if (!make_hardlink(name, s_link)) TEST_IGNORE_MESSAGE("hard links not supported here");
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_link, 0));
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_qdisk.readonly, "the Quick Disk is the second writer");
    qdisk_umount();
    RAMDISK_DISCONNECT_ALL();
    g_remove(name);
    g_free(name);
}


/**
 * @brief E25b H1 přes FDD: MZ-1R18 se zálohou, která neexistovala; FDD dostane
 *        tentýž soubor přes pevný odkaz - chráněná kvůli sdílení.
 */
void test_h1_new_backup_file_hardlink_fdd(void)
{
    /* záloha MZ-1R18 vznikne až uložením; pak se z ní stane DSK (jen
     * obsah souboru, identita zůstává) */
    g_remove(s_file);
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    TEST_ASSERT_EQUAL_INT(0, g_ramdisk.std.backup_detached);
    ramdisk_std_save();
    write_test_dsk(s_file);
    if (!make_hardlink(s_file, s_link)) TEST_IGNORE_MESSAGE("hard links not supported here");
    fdc_mount_dskfile(&g_fdc[FDC0], 0, s_link);
    TEST_ASSERT_TRUE_MESSAGE(g_fdc[FDC0].drive[0].mounted, "the DSK is mounted");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_fdc[FDC0].drive[0].readonly, "the FDD is the second writer");
}


/**
 * @brief E25b H2: FDD v režimu DISCARD do souboru nezapisuje, MZ-1R18 na
 *        témže souboru je jeho jediný zapisovatel.
 */
void test_h2_fdd_discard_is_not_writer(void)
{
    write_test_dsk(s_file);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "discard");
    fdc_mount_dskfile(&g_fdc[FDC0], 0, s_file);
    TEST_ASSERT_TRUE_MESSAGE(g_fdc[FDC0].drive[0].mounted, "the DSK is mounted");
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_other);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_ramdisk.std.backup_detached, "MZ-1R18 writes the backup");
    bus_write0(0x5A);
    ramdisk_std_save();
    TEST_ASSERT_EQUAL_HEX8(0x5A, file_first_byte(s_file));
}


/**
 * @brief E25b H2: Pezik se zálohou odpojenou snapshotem (P-M) do souboru
 *        nezapisuje, Quick Disk na témže souboru zapisovat smí.
 */
void test_h2_detached_pezik_is_not_writer(void)
{
    char *mine = g_build_filename(s_dir, "pezik-h2.dat", NULL);
    make_file(s_aux, 0x33, PEZIK_LEN);
    make_file(mine, 0x42, IMG_LEN);
    ramdisk_pezik_init(RAMDISK_PEZIK_68, RAMDISK_CONNECTED, 0xff, PEZIK_BACKUPED_YES, s_aux);
    size_t n = 0;
    uint8_t *snap = snap_save(&n);
    ramdisk_pezik_init(RAMDISK_PEZIK_68, RAMDISK_DISCONNECTED, 0xff, PEZIK_BACKUPED_YES, mine);
    snap_load(snap, n);
    TEST_ASSERT_TRUE(g_ramdisk.pezik[RAMDISK_PEZIK_68].connected);
    TEST_ASSERT_TRUE_MESSAGE(g_ramdisk.pezik[RAMDISK_PEZIK_68].backup_detached != 0, "backup detached by the snapshot");
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(mine, 0));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_qdisk.readonly, "the Quick Disk is the only writer");
    qdisk_umount();
    RAMDISK_DISCONNECT_ALL();
    g_remove(mine);
    g_free(mine);
}


/**
 * @brief E25b H3: FDD chráněná volbou uživatele; soubor převezme MZ-1R18;
 *        zrušení ochrany FDD se odmítne a volba v nastavení zůstane.
 */
void test_h3_fdd_unprotect_refused(void)
{
    write_test_dsk(s_file);
    fdc_mount_dskfile(&g_fdc[FDC0], 0, s_file);
    TEST_ASSERT_TRUE_MESSAGE(g_fdc[FDC0].drive[0].mounted, "the DSK is mounted");
    TEST_ASSERT_EQUAL_INT(0, fdc_drive_set_write_protect(&g_fdc[FDC0], 0, 1, NULL));
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_other);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_ramdisk.std.backup_detached, "MZ-1R18 took the file");
    int rc = fdc_drive_set_write_protect(&g_fdc[FDC0], 0, 0, NULL);
    TEST_ASSERT_TRUE_MESSAGE(rc != 0, "unprotect is refused");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_fdc[FDC0].drive[0].readonly, "the FDD stays write-protected");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, fdc_cfg_get_readonly(&g_fdc[FDC0], 0), "the setting stays write-protected");
    bus_write0(0x5A);
    ramdisk_std_save();
    TEST_ASSERT_EQUAL_HEX8(0x5A, file_first_byte(s_file));
}


/**
 * @brief Rozhodnutí Michala (E25b): volba MZ-1R18 z menu na obraz karty se odmítne
 *        a nezmění nic; zápis programu jde dál do obrazu karty.
 */
void test_menu_refuses_user_on_card_image(void)
{
    char *mine = g_build_filename(s_dir, "user-own.dat", NULL);
    make_file(mine, 0x11, IMG_LEN);
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, mine);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(s_file, 0x00, 0));
    ramdisk_request_std_set(RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_other, false);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, poll_last_rc(), "the request is refused");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(mine, g_ramdisk.std.filepath, "the backup path is unchanged");
    TEST_ASSERT_EQUAL_INT(0, g_ramdisk.std.backup_detached);
    bus_write0(0x5A);                                    /* overlay karty */
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    ramdisk_std_save();
    RAMDISK_DISCONNECT_ALL();
    check_file(s_file, IMG_LEN, 0x42, 0x5A, "card image after refused menu change");
    check_file(mine, IMG_LEN, 0x11, 0x11, "own backup after refused menu change");
    g_remove(mine);
    g_free(mine);
}


/**
 * @brief E25b: Pezik z okna nastavení se zálohou v souboru Quick Disku se odmítne
 *        a nepřipojí; Quick Disk zapisuje dál.
 */
void test_menu_refuses_pezik_on_qdisk_file(void)
{
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_file, 0));
    TEST_ASSERT_EQUAL_INT(0, g_qdisk.readonly);
    if (!make_hardlink(s_file, s_link)) TEST_IGNORE_MESSAGE("hard links not supported here");
    ramdisk_request_pezik_init(RAMDISK_PEZIK_68, 1, 0xff, PEZIK_BACKUPED_YES, s_link, false);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, poll_last_rc(), "the request is refused");
    TEST_ASSERT_FALSE_MESSAGE(g_ramdisk.pezik[RAMDISK_PEZIK_68].connected, "Pezik 68h stays disconnected");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_qdisk.readonly, "the Quick Disk stays the writer");
}


/**
 * @brief E25b MOUNT 4: karta připojuje obraz, který zapisuje MZ-1R18 uživatele;
 *        připojení se odmítne (0 = chyba pro firmware) a nic se nezmění.
 */
void test_card_attach_refused(void)
{
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    bus_write0(0x5A);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, unicard_host_ramdisk_attach(s_other, 0x00, 0), "MOUNT 4 fails");
    TEST_ASSERT_NULL_MESSAGE(g_ramdisk.std.ext_filepath, "no card overlay");
    TEST_ASSERT_EQUAL_INT(0, g_ramdisk.std.backup_detached);
    TEST_ASSERT_EQUAL_HEX8(0x5A, bus_read0());
    ramdisk_std_save();
    RAMDISK_DISCONNECT_ALL();
    check_file(s_file, IMG_LEN, 0x42, 0x5A, "user backup after refused MOUNT 4");
}


/**
 * @brief E25b: připojení obrazu karty s jiným obrazem v témže souboru jako záloha
 *        uživatele, ale s Read-only SD (overlay nezapisuje) - projde a médium
 *        uživatele zůstane zapisovatelem.
 */
void test_card_attach_readonly_sd_keeps_user(void)
{
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    unsigned saved = g_unicard.readonly;
    g_unicard.readonly = 1;
    int ok = unicard_host_ramdisk_attach(s_other, 0x00, 0);
    g_unicard.readonly = saved;
    TEST_ASSERT_EQUAL_INT(1, ok);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_ramdisk.std.backup_detached, "MZ-1R18 keeps the backup");
    bus_write0(0x5A);                                    /* overlay, jen v paměti */
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    bus_write0(0x6B);                                    /* uživatelské médium */
    ramdisk_std_save();
    RAMDISK_DISCONNECT_ALL();
    check_file(s_file, IMG_LEN, 0x42, 0x6B, "user backup after Read-only SD overlay");
}


#ifdef RAMDISK_WRITER_BIT
/**
 * @brief E25b: v režimu ustoupení (snapshot, start z INI) karta obraz připojí
 *        a MZ-1R18 uživatele ustoupí; obraz zapisuje jen karta.
 */
void test_card_attach_yield_mode(void)
{
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    ramdisk_writers_yield_begin();
    int ok = unicard_host_ramdisk_attach(s_other, 0x00, 0);
    ramdisk_writers_yield_end();
    TEST_ASSERT_EQUAL_INT(1, ok);
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_BACKUP_DETACHED_SHARED, g_ramdisk.std.backup_detached,
                                  "MZ-1R18 yields to the card image");
    bus_write0(0x5A);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    ramdisk_std_save();
    RAMDISK_DISCONNECT_ALL();
    check_file(s_file, IMG_LEN, 0x42, 0x5A, "card image after yield");
}
#endif


/**
 * @brief E25c K2: Pezik, který ustoupil (záloha v souboru druhého Peziku), hlásí
 *        stav RAMDISK_FILE_SHARED; první Pezik zapisuje (RAMDISK_FILE_WRITTEN).
 */
void test_k2_state_pezik_shared(void)
{
    char *other_aux = g_build_filename(s_dir, "sub", "..", "aux.dat", NULL);
    make_file(s_aux, 0x11, PEZIK_LEN);
    ramdisk_pezik_init(RAMDISK_PEZIK_E8, RAMDISK_CONNECTED, 0xff, PEZIK_BACKUPED_YES, s_aux);
    ramdisk_pezik_init(RAMDISK_PEZIK_68, RAMDISK_CONNECTED, 0xff, PEZIK_BACKUPED_YES, other_aux);
    char *path = NULL;
    TEST_ASSERT_EQUAL_INT(RAMDISK_FILE_WRITTEN, ramdisk_writer_file_state(RAMDISK_WRITER_PEZIK_E8, NULL));
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_FILE_SHARED, ramdisk_writer_file_state(RAMDISK_WRITER_PEZIK_68, &path),
                                  "Pezik 68h yields and the state says so");
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(RAMDISK_FILE_NONE, ramdisk_writer_file_state(RAMDISK_WRITER_EXT, NULL));
    TEST_ASSERT_EQUAL_INT(RAMDISK_FILE_NONE, ramdisk_writer_file_state(RAMDISK_WRITER_USER, NULL));
    g_free(path);
    /* výslovná volba: Pezik 68h dostane vlastní soubor a zapisuje */
    char *mine = g_build_filename(s_dir, "pezik-k2.dat", NULL);
    make_file(mine, 0x22, PEZIK_LEN);
    ramdisk_pezik_init(RAMDISK_PEZIK_68, RAMDISK_CONNECTED, 0xff, PEZIK_BACKUPED_YES, mine);
    TEST_ASSERT_EQUAL_INT(RAMDISK_FILE_WRITTEN, ramdisk_writer_file_state(RAMDISK_WRITER_PEZIK_68, NULL));
    RAMDISK_DISCONNECT_ALL();
    TEST_ASSERT_EQUAL_INT(RAMDISK_FILE_NONE, ramdisk_writer_file_state(RAMDISK_WRITER_PEZIK_68, NULL));
    g_remove(mine);
    g_free(mine);
    g_free(other_aux);
}


/**
 * @brief E25c K2: overlay karty, který při startu ustoupil Quick Disku, hlásí
 *        RAMDISK_FILE_SHARED; s Read-only SD RAMDISK_FILE_READ_ONLY.
 */
void test_k2_state_card_overlay(void)
{
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_file, 0));
    ramdisk_writers_yield_begin();
    int ok = unicard_host_ramdisk_attach(s_other, 0x00, 0);
    ramdisk_writers_yield_end();
    TEST_ASSERT_EQUAL_INT(1, ok);
    char *path = NULL;
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_FILE_SHARED, ramdisk_writer_file_state(RAMDISK_WRITER_EXT, &path),
                                  "the card overlay yields to the Quick Disk");
    TEST_ASSERT_NOT_NULL(path);
    g_free(path);
    TEST_ASSERT_NULL(unicard_ramdisk_refused_path());
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    qdisk_umount();
    TEST_ASSERT_EQUAL_INT(RAMDISK_FILE_NONE, ramdisk_writer_file_state(RAMDISK_WRITER_EXT, NULL));

    unsigned saved = g_unicard.readonly;
    g_unicard.readonly = 1;
    ok = unicard_host_ramdisk_attach(s_file, 0x00, 0);
    g_unicard.readonly = saved;
    TEST_ASSERT_EQUAL_INT(1, ok);
    TEST_ASSERT_EQUAL_INT(RAMDISK_FILE_READ_ONLY, ramdisk_writer_file_state(RAMDISK_WRITER_EXT, NULL));
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    TEST_ASSERT_EQUAL_INT(1, unicard_host_ramdisk_attach(s_file, 0x00, 0));
    TEST_ASSERT_EQUAL_INT(RAMDISK_FILE_WRITTEN, ramdisk_writer_file_state(RAMDISK_WRITER_EXT, NULL));
}


/**
 * @brief E25c K2: odmítnutý obraz karty zůstane zaznamenaný
 *        (unicard_ramdisk_refused_path()), další připojení záznam zruší.
 */
void test_k2_card_refusal_recorded(void)
{
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    TEST_ASSERT_EQUAL_INT(RAMDISK_FILE_WRITTEN, ramdisk_writer_file_state(RAMDISK_WRITER_USER, NULL));
    TEST_ASSERT_EQUAL_INT(0, unicard_host_ramdisk_attach(s_other, 0x00, 0));
    TEST_ASSERT_NOT_NULL_MESSAGE(unicard_ramdisk_refused_path(), "the refusal is recorded");
    TEST_ASSERT_EQUAL_STRING(s_other, unicard_ramdisk_refused_path());
    make_file(s_aux, 0x33, IMG_LEN);
    TEST_ASSERT_EQUAL_INT(1, unicard_host_ramdisk_attach(s_aux, 0x00, 0));
    TEST_ASSERT_NULL_MESSAGE(unicard_ramdisk_refused_path(), "a later attach clears the record");
    TEST_ASSERT_EQUAL_INT(0, unicard_host_ramdisk_attach(s_other, 0x00, 0));
    TEST_ASSERT_NOT_NULL(unicard_ramdisk_refused_path());
    (void) unicard_host_ramdisk_attach(NULL, 0x00, 0);
    TEST_ASSERT_NULL_MESSAGE(unicard_ramdisk_refused_path(), "detaching clears the record");
}


/* ------------------------------------------------------------------ */
/* E26: soukromá kopie v paměti se nezapíše přes cizí zápis            */
/* ------------------------------------------------------------------ */

/**
 * @brief Bajt souboru na pozici @p offset (soubor musí jít přečíst a být dost dlouhý).
 * @param path Cesta souboru.
 * @param offset Pozice bajtu.
 * @return Bajt na pozici.
 */
static guint8 e26_file_byte(const char *path, size_t offset)
{
    gchar *data = NULL;
    gsize got = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(path, &data, &got, NULL));
    TEST_ASSERT_TRUE(got > offset);
    guint8 b = (guint8) data[offset];
    g_free(data);
    return b;
}


/**
 * @brief SHA-256 souboru (nový řetězec, g_free()).
 * @param path Cesta souboru.
 * @return Hex SHA-256 obsahu.
 */
static gchar *e26_file_sha(const char *path)
{
    gchar *data = NULL;
    gsize got = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(path, &data, &got, NULL));
    gchar *sha = g_compute_checksum_for_data(G_CHECKSUM_SHA256, (const guchar *) data, got);
    g_free(data);
    return sha;
}


/**
 * @brief N15: "Save and switch" kopie v režimu DISCARD, když soubor zapisuje jiná mechanika.
 *
 * Kopie (mechanika v DISCARD) změní bajt na @p copy_off na 43h, zapisovatel
 * (druhá mechanika v CACHED) zapíše 5Ah na @p owner_off a uloží. Pak se
 * zvolí uložení kopie a přepnutí do CACHED (stejný zásah jako tlačítko).
 * Se stejným souborem se uložení odmítne: režim i kopie zůstanou, soubor
 * po vysunutí obou mechanik má 5Ah a na místě kopie původní FFh. Se dvěma
 * soubory (kontrola) se kopie uloží a přepne.
 * @param copy_qd 1 = kopie v Quick Disku (zapisovatel FDD), 0 = kopie ve FDD.
 * @param shared 1 = obě mechaniky na tomtéž souboru.
 * @param owner_off Offset zápisu zapisovatele.
 * @param copy_off Offset zápisu kopie.
 */
static void e26_save_switch(int copy_qd, int shared, size_t owner_off, size_t copy_off)
{
    st_FDC *fdc = &g_fdc[FDC0];
    char *own = g_build_filename(s_dir, "e26-owner.dsk", NULL);
    const char *owner_path = shared ? s_file : own;
    write_test_dsk(s_file);
    if (!shared) write_test_dsk(own);
    gchar *sha_copy_before = e26_file_sha(s_file);
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    qdisk_set_write_protected(0);
    qdisk_apply_storage_mode_switch(copy_qd ? "discard" : "cached");
    fdc_cfg_set_storage_mode(fdc, 0, copy_qd ? "cached" : "discard");
    if (copy_qd) {
        TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_file, 0));
        fdc_mount_dskfile(fdc, 0, (char *) owner_path);
    } else {
        fdc_mount_dskfile(fdc, 0, s_file);
        TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path((char *) owner_path, 0));
    }
    TEST_ASSERT_TRUE(fdc->drive[0].mounted && !fdc->drive[0].readonly);
    TEST_ASSERT_TRUE(g_qdisk.handler_valid && !g_qdisk.readonly);
    st_HANDLER *copy = copy_qd ? &g_qdisk.handler : &fdc->drive[0].handler;
    st_HANDLER *owner = copy_qd ? &fdc->drive[0].handler : &g_qdisk.handler;
    guint8 cb = 0x43, ob = 0x5A;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(copy, (uint32_t) copy_off, &cb, 1));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(owner, (uint32_t) owner_off, &ob, 1));
    TEST_ASSERT_TRUE(copy_qd ? fdc_sync_drive(fdc, 0) : qdisk_sync_drive());
    TEST_ASSERT_EQUAL_HEX8(0x5A, e26_file_byte(owner_path, owner_off));

    if (copy_qd) qdisk_request_set_storage_mode("cached", true);
    else fdc_request_set_storage_mode(FDC0, 0, "cached", true);
    int rc = poll_last_rc();
    if (shared) {
        TEST_ASSERT_EQUAL_INT_MESSAGE(-1, rc, "saving the older copy is refused");
        TEST_ASSERT_EQUAL_INT_MESSAGE(copy_qd ? QDISK_STORAGE_DISCARD : FDC_STORAGE_DISCARD,
                                      copy_qd ? (int) g_qdisk.storage_mode : (int) fdc->drive[0].storage_mode,
                                      "the mode is unchanged");
        TEST_ASSERT_EQUAL_STRING_MESSAGE("discard", copy_qd ? qdisk_get_storage_mode_str()
                                                            : fdc_cfg_get_storage_mode(fdc, 0),
                                         "the setting is unchanged");
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x43, ((guint8 *) copy->spec.memspec.ptr)[copy_off], "the copy is unchanged");
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, e26_file_byte(owner_path, owner_off), "the file keeps the write");
    } else {
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "control: the copy is saved");
    }
    qdisk_umount();
    fdc_umount(fdc, 0);
    /* obsah až po vysunutí obou mechanik */
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, e26_file_byte(owner_path, owner_off), "after eject: the writer's byte");
    if (shared) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xFF, e26_file_byte(s_file, copy_off), "after eject: the copy is not saved");
    } else {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x43, e26_file_byte(s_file, copy_off), "control after eject: the copy is saved");
        TEST_ASSERT_FALSE_MESSAGE(strcmp(sha_copy_before, e26_file_sha(s_file)) == 0, "control: the copy file changed");
    }
    qdisk_apply_storage_mode_switch("cached");
    g_free(sha_copy_before);
    g_remove(own);
    g_free(own);
}

/** @brief N15: kopie v Quick Disku, zapisovatel FDD, offsety 4096 a 4097. */
void test_e26_save_switch_qd_copy(void) { e26_save_switch(1, 1, 4096, 4097); }
/** @brief N15: kopie v Quick Disku, offsety obráceně (4097 zapisovatel, 4096 kopie). */
void test_e26_save_switch_qd_copy_swapped(void) { e26_save_switch(1, 1, 4097, 4096); }
/** @brief N15: kopie ve FDD, zapisovatel Quick Disk. */
void test_e26_save_switch_fdd_copy(void) { e26_save_switch(0, 1, 4096, 4097); }
/** @brief N15: kopie ve FDD, offsety obráceně. */
void test_e26_save_switch_fdd_copy_swapped(void) { e26_save_switch(0, 1, 4097, 4096); }
/** @brief N15 kontrola: dva soubory, kopie v Quick Disku se uloží. */
void test_e26_save_switch_qd_control(void) { e26_save_switch(1, 0, 4096, 4097); }
/** @brief N15 kontrola: dva soubory, kopie ve FDD se uloží. */
void test_e26_save_switch_fdd_control(void) { e26_save_switch(0, 0, 4096, 4097); }


/**
 * @brief N16: Quick Disk převezme zápis po zrušení ochrany s kopií načtenou znovu.
 *
 * MZ-1R18 zapisuje soubor, Quick Disk ho drží chráněný. MZ-1R18 zapíše 5Ah
 * na adresu 0 a odpojí se, pak se Quick Disku zruší ochrana, zapíše 6Ah na
 * adresu 1, uloží se a vysune. Soubor musí mít oba bajty.
 */
void test_e26_qd_promote_reloads(void)
{
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    qdisk_apply_storage_mode_switch("cached");
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_file, 0));
    TEST_ASSERT_TRUE_MESSAGE(g_qdisk.readonly, "the Quick Disk is protected (MZ-1R18 writes)");
    bus_write0(0x5A);
    ramdisk_std_disconnect();
    TEST_ASSERT_EQUAL_HEX8(0x5A, file_first_byte(s_file));
    qdisk_request_set_write_protected(0);
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    TEST_ASSERT_FALSE(g_qdisk.readonly);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, ((guint8 *) g_qdisk.handler.spec.memspec.ptr)[0], "the copy is read again");
    guint8 v = 0x6A;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(&g_qdisk.handler, 1, &v, 1));
    TEST_ASSERT_TRUE(qdisk_sync_drive());
    qdisk_umount();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, e26_file_byte(s_file, 0), "after eject: the MZ-1R18 write");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x6A, e26_file_byte(s_file, 1), "after eject: the Quick Disk write");
}


/**
 * @brief N16: obraz, který nejde znovu načíst (jiná délka), ochranu nezruší a volbu neuloží.
 */
void test_e26_qd_promote_reload_fails(void)
{
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    qdisk_apply_storage_mode_switch("cached");
    qdisk_store_write_protected_pref(1);
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_file, 0));
    ramdisk_std_disconnect();
    make_file(s_file, 0x33, IMG_LEN / 2);      /* jiný program soubor zkrátil */
    qdisk_request_set_write_protected(0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, poll_last_rc(), "unprotect is refused");
    TEST_ASSERT_TRUE_MESSAGE(g_qdisk.readonly, "the drive stays protected");
    TEST_ASSERT_TRUE_MESSAGE(qdisc_get_write_protected(), "the setting is unchanged");
    qdisk_umount();
    check_file(s_file, IMG_LEN / 2, 0x33, 0x33, "the shortened file is not overwritten");
}


/**
 * @brief N16 u FDD: chráněná mechanika převezme zápis s obrazem načteným znovu (nové otevření).
 *
 * Quick Disk zapíše 5Ah na offset 4096 a vysune se, pak se FDD zruší
 * ochrana, zapíše 6Ah na 4097 a vysune se. Oba bajty musí v souboru zůstat.
 * Invariant platil už před E26 (fdc_drive_set_write_protect() mechaniku
 * otevírá znovu); test ho hlídá.
 */
void test_e26_fdd_promote_reloads(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    write_test_dsk(s_file);
    fdc_mount_dskfile(fdc, 0, s_file);
    TEST_ASSERT_EQUAL_INT(0, fdc_drive_set_write_protect(fdc, 0, 1, NULL));
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    qdisk_set_write_protected(0);
    qdisk_apply_storage_mode_switch("cached");
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_file, 0));
    TEST_ASSERT_FALSE_MESSAGE(g_qdisk.readonly, "the Quick Disk writes");
    guint8 v = 0x5A;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(&g_qdisk.handler, 4096, &v, 1));
    qdisk_umount();
    TEST_ASSERT_EQUAL_HEX8(0x5A, e26_file_byte(s_file, 4096));
    TEST_ASSERT_EQUAL_INT(0, fdc_drive_set_write_protect(fdc, 0, 0, NULL));
    TEST_ASSERT_FALSE(fdc->drive[0].readonly);
    v = 0x6A;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(&fdc->drive[0].handler, 4097, &v, 1));
    fdc_umount(fdc, 0);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, e26_file_byte(s_file, 4096), "after eject: the Quick Disk write");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x6A, e26_file_byte(s_file, 4097), "after eject: the FDD write");
}


/**
 * @brief N16 u RAM disků: Pezik, který ustoupil MZ-1R18, výslovnou volbou načte zálohu znovu.
 *
 * MZ-1R18 zapíše 5Ah na adresu 0 a odpojí se; Pezik 68h se znovu zvolí
 * se stejnou zálohou, změní bajt 1 na 6Ah a odpojí se. Soubor má oba bajty.
 * Invariant platil už před E26 (ramdisk_pezik_connect()); test ho hlídá.
 */
void test_e26_pezik_promote_reloads(void)
{
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    ramdisk_pezik_init(RAMDISK_PEZIK_68, 1, 1, PEZIK_BACKUPED_YES, s_file);
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_BACKUP_DETACHED_SHARED, g_ramdisk.pezik[RAMDISK_PEZIK_68].backup_detached,
                                  "Pezik yields to MZ-1R18");
    bus_write0(0x5A);
    ramdisk_std_disconnect();
    TEST_ASSERT_EQUAL_HEX8(0x5A, file_first_byte(s_file));
    ramdisk_pezik_init(RAMDISK_PEZIK_68, 1, 1, PEZIK_BACKUPED_YES, s_file);
    TEST_ASSERT_EQUAL_INT(0, g_ramdisk.pezik[RAMDISK_PEZIK_68].backup_detached);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, g_ramdisk.pezik[RAMDISK_PEZIK_68].memory[0], "the backup is read again");
    g_ramdisk.pezik[RAMDISK_PEZIK_68].memory[1] = 0x6A;
    ramdisk_pezik_disconnect(RAMDISK_PEZIK_68);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, e26_file_byte(s_file, 0), "after disconnect: the MZ-1R18 write");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x6A, e26_file_byte(s_file, 1), "after disconnect: the Pezik write");
}


/**
 * @brief N16 u RAM disků: MZ-1R18, který ustoupil Peziku, výslovnou volbou načte zálohu znovu.
 */
void test_e26_user_promote_reloads(void)
{
    make_file(s_file, 0x42, PEZIK_LEN);
    ramdisk_pezik_init(RAMDISK_PEZIK_68, 1, 1, PEZIK_BACKUPED_YES, s_file);
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_BACKUP_DETACHED_SHARED, g_ramdisk.std.backup_detached,
                                  "MZ-1R18 yields to Pezik");
    g_ramdisk.pezik[RAMDISK_PEZIK_68].memory[0] = 0x5A;
    ramdisk_pezik_disconnect(RAMDISK_PEZIK_68);
    TEST_ASSERT_EQUAL_HEX8(0x5A, file_first_byte(s_file));
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    TEST_ASSERT_EQUAL_INT(0, g_ramdisk.std.backup_detached);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, bus_read0(), "the backup is read again");
    g_ramdisk.std.user.memory[1] = 0x6A;
    ramdisk_std_disconnect();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, e26_file_byte(s_file, 0), "after disconnect: the Pezik write");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x6A, e26_file_byte(s_file, 1), "after disconnect: the MZ-1R18 write");
}


/**
 * @brief P-M2: připojený Pezik dostane jinou zálohu (zásah okna Pezik Settings).
 * @param missing 1 = nová záloha B neexistuje (Pezik pak FFh), 0 = B s výplní 42h.
 */
static void e26_pezik_switch(int missing)
{
    int slot = RAMDISK_PEZIK_68;
    char *b = g_build_filename(s_dir, "e26-pezik-b.dat", NULL);
    make_file(s_file, 0x31, PEZIK_LEN);
    g_remove(b);
    if (!missing) make_file(b, 0x42, PEZIK_LEN);
    ramdisk_request_pezik_init(slot, 1, 1, 1, s_file, false);
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    g_ramdisk.pezik[slot].latch = 0;
    ramdisk_pezik_write_byte(0x68, 0x5A);
    TEST_ASSERT_EQUAL_HEX8(0x5A, g_ramdisk.pezik[slot].memory[0]);
    ramdisk_request_pezik_init(slot, 1, 1, 1, b, false);
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(missing ? 0xFF : 0x42, g_ramdisk.pezik[slot].memory[0],
                                   "the Pezik shows the data of the new backup");
    check_file(s_file, PEZIK_LEN, 0x31, 0x5A, "the old backup is saved on the switch");
    ramdisk_pezik_disconnect(slot);
    check_file(s_file, PEZIK_LEN, 0x31, 0x5A, "the old backup after disconnect");
    check_file(b, PEZIK_LEN, missing ? 0xFF : 0x42, missing ? 0xFF : 0x42, "the new backup after disconnect");
    g_remove(b);
    g_free(b);
}

/** @brief P-M2: nová záloha existuje (42h). */
void test_e26_pezik_switch_backup(void) { e26_pezik_switch(0); }
/** @brief P-M2: nová záloha neexistuje. */
void test_e26_pezik_switch_backup_missing(void) { e26_pezik_switch(1); }


/**
 * @brief P-M2 u MZ-1R18: nová záloha kratší než paměť nedostane data dosavadní zálohy.
 */
void test_e26_user_switch_short_backup(void)
{
    char *b = g_build_filename(s_dir, "e26-user-b.dat", NULL);
    make_file(s_file, 0x31, IMG_LEN);
    make_file(b, 0x42, 4096);
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file);
    bus_write0(0x5A);
    ramdisk_std_init(RAMDISK_CONNECTED, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, b);
    check_file(s_file, IMG_LEN, 0x31, 0x5A, "the old backup is saved on the switch");
    ramdisk_std_disconnect();
    gchar *data = NULL;
    gsize got = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(b, &data, &got, NULL));
    TEST_ASSERT_EQUAL_size_t(IMG_LEN, got);
    size_t bad = 0;
    for (size_t i = 0; i < got; i++) {
        guint8 want = (i < 4096) ? 0x42 : 0xFF;
        if ((guint8) data[i] != want) bad++;
    }
    g_free(data);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(0, bad, "the new backup: 42h, then FFh (no byte of the old backup)");
    g_remove(b);
    g_free(b);
}


/* ------------------------------------------------------------------ */
/* E26b: Read-only SD, selhání uložení zálohy, cíl nového načtení      */
/* ------------------------------------------------------------------ */

/**
 * @brief Nastaví souboru právo zápisu (0 = jen pro čtení, uložení zálohy pak selže).
 * @param path Cesta souboru.
 * @param writable 1 = zapisovatelný, 0 = jen pro čtení.
 */
static void e26b_set_writable(const char *path, int writable)
{
    TEST_ASSERT_EQUAL_INT(0, g_chmod(path, writable ? 0666 : 0444));
}


/**
 * @brief R1 u FDD: "Save and switch" obrazu karty s Read-only SD se odmítne.
 *
 * Obraz karty se vloží jako při Read-only SD (FDC_MOUNT_DISCARD, atribut
 * `force_discard`), změní se bajt 4096 a zvolí se uložení a přepnutí do
 * CACHED (zásah tlačítka "Save and switch"). Zásah se odmítne, režim
 * i kopie zůstanou; soubor na SD je po vysunutí beze změny (SHA-256).
 */
void test_e26b_save_switch_fdd_readonly_sd(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    write_test_dsk(s_file);
    gchar *sha_before = e26_file_sha(s_file);
    fdc_cfg_set_storage_mode(fdc, 0, "discard");
    fdc_mount_dskfile_keep_cfg_discard(fdc, 0, s_file);
    TEST_ASSERT_TRUE(fdc->drive[0].mounted && fdc->drive[0].force_discard);
    guint8 v = 0x43;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(&fdc->drive[0].handler, 4096, &v, 1));
    TEST_ASSERT_TRUE(fdc_drive_has_ram_changes(fdc, 0));
    fdc_request_set_storage_mode(FDC0, 0, "cached", true);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, poll_last_rc(), "saving the image of a read-only SD card is refused");
    TEST_ASSERT_EQUAL_INT_MESSAGE(FDC_STORAGE_DISCARD, (int) fdc->drive[0].storage_mode, "the mode is unchanged");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("discard", fdc_cfg_get_storage_mode(fdc, 0), "the setting is unchanged");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x43, ((guint8 *) fdc->drive[0].handler.spec.memspec.ptr)[4096], "the copy is unchanged");
    fdc_umount(fdc, 0);
    gchar *sha_after = e26_file_sha(s_file);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(sha_before, sha_after, "after eject: the SD image is unchanged");
    fdc_cfg_set_storage_mode(fdc, 0, "cached");
    g_free(sha_before);
    g_free(sha_after);
}


/**
 * @brief R1 u Quick Disku: mechanika karty kopii neuloží ani na výslovný pokyn.
 *
 * Test nemá firmware karty: stav mechaniky karty s Read-only SD (typ
 * UNICARD, obraz ze souboru v paměti, DISCARD; qdisk_open()) se nastaví
 * přímo. Zásah "Save and switch" se odmítne a soubor po vysunutí zůstane
 * beze změny (SHA-256).
 */
void test_e26b_save_switch_qd_card(void)
{
    gchar *sha_before = e26_file_sha(s_file);
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    qdisk_set_write_protected(0);
    qdisk_apply_storage_mode_switch("discard");
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_file, 0));
    TEST_ASSERT_TRUE(g_qdisk.file_backed && g_qdisk.handler.type == HANDLER_TYPE_MEMORY);
    g_qdisk.type = QDISK_TYPE_UNICARD;        /* mechanika karty (Read-only SD = DISCARD) */
    guint8 v = 0x43;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(&g_qdisk.handler, 4096, &v, 1));
    qdisk_request_set_storage_mode("cached", true);
    int rc = poll_last_rc();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x42, e26_file_byte(s_file, 4096), "the card image on the SD is not written");
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, rc, "saving the card copy is refused");
    TEST_ASSERT_EQUAL_INT_MESSAGE(QDISK_STORAGE_DISCARD, (int) g_qdisk.storage_mode, "the mode is unchanged");
    g_qdisk.type = QDISK_TYPE_IMAGE;
    qdisk_umount();
    gchar *sha_after = e26_file_sha(s_file);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(sha_before, sha_after, "after eject: the SD image is unchanged");
    qdisk_apply_storage_mode_switch("cached");
    g_free(sha_before);
    g_free(sha_after);
}


/**
 * @brief R2: změna zálohy připojeného Peziku, když dosavadní záloha nejde uložit.
 *
 * Záloha A je jen pro čtení. Zásah okna Pezik Settings s novou zálohou B
 * se odmítne: Pezik zůstane připojený s pamětí a s cestou A (INI beze
 * změny). Po zpřístupnění A ji odpojení uloží (bajt 5Ah), B zůstane.
 */
void test_e26b_pezik_switch_save_fails(void)
{
    int slot = RAMDISK_PEZIK_68;
    char *b = g_build_filename(s_dir, "e26b-pezik-b.dat", NULL);
    make_file(s_file, 0x31, PEZIK_LEN);
    make_file(b, 0x42, PEZIK_LEN);
    ramdisk_request_pezik_init(slot, 1, 1, 1, s_file, false);
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    g_ramdisk.pezik[slot].memory[0] = 0x5A;
    e26b_set_writable(s_file, 0);
    ramdisk_request_pezik_init(slot, 1, 1, 1, b, false);
    int rc = poll_last_rc();
    e26b_set_writable(s_file, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, rc, "the switch is refused");
    TEST_ASSERT_TRUE_MESSAGE(g_ramdisk.pezik[slot].connected, "the Pezik stays connected");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_file, g_ramdisk.pezik[slot].filepath, "the backup path (INI) is unchanged");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, g_ramdisk.pezik[slot].memory[0], "the memory is kept");
    ramdisk_pezik_disconnect(slot);
    TEST_ASSERT_FALSE(g_ramdisk.pezik[slot].connected);
    check_file(s_file, PEZIK_LEN, 0x31, 0x5A, "the old backup after disconnect");
    check_file(b, PEZIK_LEN, 0x42, 0x42, "the new backup is untouched");
    g_remove(b);
    g_free(b);
}


/**
 * @brief R2: odpojení Peziku v okně Pezik Settings, když záloha nejde uložit.
 */
void test_e26b_pezik_disconnect_save_fails(void)
{
    int slot = RAMDISK_PEZIK_68;
    make_file(s_file, 0x31, PEZIK_LEN);
    ramdisk_request_pezik_init(slot, 1, 1, 1, s_file, false);
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    g_ramdisk.pezik[slot].memory[0] = 0x5A;
    e26b_set_writable(s_file, 0);
    ramdisk_request_pezik_init(slot, 0, 1, 1, s_file, false);
    int rc = poll_last_rc();
    e26b_set_writable(s_file, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, rc, "the disconnect is refused");
    TEST_ASSERT_TRUE_MESSAGE(g_ramdisk.pezik[slot].connected, "the Pezik stays connected");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, g_ramdisk.pezik[slot].memory[0], "the memory is kept");
    ramdisk_pezik_disconnect(slot);
    TEST_ASSERT_FALSE(g_ramdisk.pezik[slot].connected);
    check_file(s_file, PEZIK_LEN, 0x31, 0x5A, "the backup after disconnect");
}


/**
 * @brief R2: změna zálohy MZ-1R18 (menu), když dosavadní záloha nejde uložit.
 */
void test_e26b_user_switch_save_fails(void)
{
    char *b = g_build_filename(s_dir, "e26b-user-b.dat", NULL);
    make_file(b, 0x31, IMG_LEN);
    ramdisk_request_std_set(RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file, false);
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    bus_write0(0x5A);
    e26b_set_writable(s_file, 0);
    ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_REQUEST_KEEP, b, false);
    int rc = poll_last_rc();
    e26b_set_writable(s_file, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, rc, "the switch is refused");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_file, g_ramdisk.std.filepath, "the backup path (INI) is unchanged");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, bus_read0(), "the memory is kept");
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_disconnect());
    check_file(s_file, IMG_LEN, 0x42, 0x5A, "the old backup after disconnect");
    check_file(b, IMG_LEN, 0x31, 0x31, "the new backup is untouched");
    g_remove(b);
    g_free(b);
}


/**
 * @brief R2: "Not Connected" v menu, když záloha jednoho média nejde uložit: neodpojí se nic.
 */
void test_e26b_disconnect_all_save_fails(void)
{
    char *b = g_build_filename(s_dir, "e26b-pezik-68.dat", NULL);
    make_file(b, 0x31, PEZIK_LEN);
    ramdisk_request_pezik_init(RAMDISK_PEZIK_68, 1, 1, 1, b, false);
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    ramdisk_request_std_set(RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file, false);
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    bus_write0(0x5A);
    g_ramdisk.pezik[RAMDISK_PEZIK_68].memory[0] = 0x6B;
    e26b_set_writable(s_file, 0);
    ramdisk_request_disconnect_all();
    int rc = poll_last_rc();
    e26b_set_writable(s_file, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, rc, "the disconnect is refused");
    TEST_ASSERT_TRUE_MESSAGE(g_ramdisk.std.user.connected, "MZ-1R18 stays connected");
    TEST_ASSERT_TRUE_MESSAGE(g_ramdisk.pezik[RAMDISK_PEZIK_68].connected, "the Pezik stays connected");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, bus_read0(), "the MZ-1R18 memory is kept");
    RAMDISK_DISCONNECT_ALL();
    check_file(s_file, IMG_LEN, 0x42, 0x5A, "the MZ-1R18 backup after disconnect");
    check_file(b, PEZIK_LEN, 0x31, 0x6B, "the Pezik backup after disconnect");
    g_remove(b);
    g_free(b);
}


/**
 * @brief R3 u Quick Disku: zrušení ochrany, když jméno označuje jiný soubor, se odmítne.
 *
 * Načtení snapshotu záznamu vstupů přepíše `filename` bez nového vložení
 * (snap_qdisk.c); tady se jméno přepíše přímo. Kopie se nesmí nahradit
 * obsahem jiného souboru a ochrana zůstane. Oba soubory po vysunutí beze změny.
 */
void test_e26b_qd_promote_other_file(void)
{
    char *other = g_build_filename(s_dir, "e26b-qd-other.dat", NULL);
    make_file(other, 0x77, IMG_LEN);
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    qdisk_apply_storage_mode_switch("cached");
    qdisk_store_write_protected_pref(1);
    TEST_ASSERT_EQUAL_INT(0, qdisk_mount_path(s_file, 0));
    TEST_ASSERT_TRUE(g_qdisk.readonly);
    g_strlcpy(g_qdisk.filename, other, sizeof(g_qdisk.filename));
    qdisk_request_set_write_protected(0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, poll_last_rc(), "unprotect is refused");
    TEST_ASSERT_TRUE_MESSAGE(g_qdisk.readonly, "the drive stays protected");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x42, ((guint8 *) g_qdisk.handler.spec.memspec.ptr)[0], "the copy is not replaced");
    qdisk_umount();
    check_file(s_file, IMG_LEN, 0x42, 0x42, "the loaded image is unchanged");
    check_file(other, IMG_LEN, 0x77, 0x77, "the other file is unchanged");
    g_remove(other);
    g_free(other);
}


/**
 * @brief R3 u FDD: změna ochrany, když jméno označuje jiný soubor, se odmítne.
 *
 * Nové otevření by tiše vložilo jiný disk. Mechanika si nechá obraz
 * i ochranu (v INI i v mechanice).
 */
void test_e26b_fdd_reopen_other_file(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    char *other = g_build_filename(s_dir, "e26b-fdd-other.dsk", NULL);
    write_test_dsk(s_file);
    write_test_dsk(other);
    fdc_mount_dskfile(fdc, 0, s_file);
    TEST_ASSERT_EQUAL_INT(0, fdc_drive_set_write_protect(fdc, 0, 1, NULL));
    g_strlcpy(fdc->drive[0].filename, other, sizeof(fdc->drive[0].filename));
    int rc = fdc_drive_set_write_protect(fdc, 0, 0, NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-4, rc, "unprotect is refused");
    TEST_ASSERT_TRUE_MESSAGE(fdc->drive[0].mounted && fdc->drive[0].readonly, "the drive keeps the protected image");
    TEST_ASSERT_TRUE_MESSAGE(fdc_cfg_get_readonly(fdc, 0), "the setting is unchanged");
    g_strlcpy(fdc->drive[0].filename, s_file, sizeof(fdc->drive[0].filename));
    fdc_umount(fdc, 0);
    fdc_cfg_set_readonly(fdc, 0, 0);
    g_remove(other);
    g_free(other);
}


/**
 * @brief Cesta obrazu mechaniky v INI (klíč `<prefix>_fdd<n>_dskpath`).
 * @param fdc Řadič.
 * @param d Mechanika.
 * @return Hodnota klíče (patří konfiguraci, neuvolňovat).
 */
static const char *e26c_ini_dskpath(st_FDC *fdc, unsigned d)
{
    CFGMOD *m = cfgroot_get_module_by_name(g_cfgmain, (char *) fdc_cfg_section_name(fdc));
    TEST_ASSERT_NOT_NULL(m);
    const char *v = cfgmodule_get_element_text_value_by_name(m, (char *) fdc_dskpath_keyname(fdc, d));
    TEST_ASSERT_NOT_NULL(v);
    return v;
}


/**
 * @brief R4 a E26c S1: smazaný soubor obrazu, zrušení ochrany nezmění nic.
 *
 * Soubor obrazu se za běhu smaže. Zrušení ochrany předem zjistí, že soubor
 * nejde otevřít, a odmítne se: mechanika drží chráněný obraz dál, volba
 * ochrany i cesta v INI zůstanou.
 */
void test_e26b_fdd_reopen_fails_keeps_ini(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    write_test_dsk(s_file);
    fdc_mount_dskfile(fdc, 0, s_file);
    TEST_ASSERT_EQUAL_INT(0, fdc_drive_set_write_protect(fdc, 0, 1, NULL));
    TEST_ASSERT_EQUAL_INT(0, g_remove(s_file));
    int rc = fdc_drive_set_write_protect(fdc, 0, 0, NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-5, rc, "the missing file is reported");
    TEST_ASSERT_TRUE_MESSAGE(fdc->drive[0].mounted && fdc->drive[0].readonly, "the drive keeps the protected image");
    TEST_ASSERT_TRUE_MESSAGE(fdc_cfg_get_readonly(fdc, 0), "the protection setting is the previous one");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_file, e26c_ini_dskpath(fdc, 0), "the INI path is kept");
    fdc_umount(fdc, 0);
    fdc_cfg_set_readonly(fdc, 0, 0);
}


/**
 * @brief E26c S1: nové otevření selže až při čtení obrazu, cesta v INI zůstane.
 *
 * Soubor se za běhu přepíše daty, která nejsou DSK. Soubor jde otevřít,
 * nové otevření ho ale nepřečte: mechanika je prázdná, INI má předchozí
 * volbu ochrany a cestu (FDC_MOUNT_INI_KEEP_ON_FAIL).
 */
void test_e26c_fdd_reopen_fails_keeps_ini_path(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    write_test_dsk(s_file);
    fdc_mount_dskfile(fdc, 0, s_file);
    TEST_ASSERT_EQUAL_INT(0, fdc_drive_set_write_protect(fdc, 0, 1, NULL));
    make_file(s_file, 0x00, 16);
    int rc = fdc_drive_set_write_protect(fdc, 0, 0, NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-5, rc, "the failed reopen is reported");
    TEST_ASSERT_FALSE(fdc->drive[0].mounted);
    TEST_ASSERT_TRUE_MESSAGE(fdc_cfg_get_readonly(fdc, 0), "the protection setting is the previous one");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(s_file, e26c_ini_dskpath(fdc, 0), "the INI path is kept");
    fdc_umount(fdc, 0);
    fdc_cfg_set_readonly(fdc, 0, 0);
}


/**
 * @brief E26c S4: zapnutí ochrany kontrola cíle (R3) neodmítne.
 *
 * Jméno mechaniky se přepíše na jiný soubor (jako po snapshotu záznamu
 * vstupů). Zapnutí ochrany do souboru nezapisuje: provede se, mechanika
 * je chráněná a INI má ochranu zapnutou.
 */
void test_e26c_fdd_protect_other_file(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    char *other = g_build_filename(s_dir, "e26c-fdd-other.dsk", NULL);
    write_test_dsk(s_file);
    write_test_dsk(other);
    fdc_mount_dskfile(fdc, 0, s_file);
    TEST_ASSERT_TRUE(fdc->drive[0].mounted && !fdc->drive[0].readonly);
    g_strlcpy(fdc->drive[0].filename, other, sizeof(fdc->drive[0].filename));
    int rc = fdc_drive_set_write_protect(fdc, 0, 1, NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, "protecting is not refused");
    TEST_ASSERT_TRUE_MESSAGE(fdc->drive[0].mounted && fdc->drive[0].readonly, "the drive is protected");
    TEST_ASSERT_TRUE_MESSAGE(fdc_cfg_get_readonly(fdc, 0), "the setting is on");
    fdc_umount(fdc, 0);
    fdc_cfg_set_readonly(fdc, 0, 0);
    g_remove(other);
    g_free(other);
}


/**
 * @brief E26c: změna ochrany, když kopii se změnami nejde uložit, nezmění nic.
 *
 * Mechanika CACHED se zápisem dostane změnu v paměti, soubor obrazu je
 * jen pro čtení. Zapnutí ochrany se odmítne: mechanika drží kopii se
 * změnou bez ochrany, INI beze změny. Po zpřístupnění souboru vysunutí
 * změnu uloží.
 */
void test_e26c_fdd_protect_save_fails(void)
{
    st_FDC *fdc = &g_fdc[FDC0];
    write_test_dsk(s_file);
    fdc_mount_dskfile(fdc, 0, s_file);
    TEST_ASSERT_TRUE(fdc->drive[0].mounted && !fdc->drive[0].readonly);
    guint8 v = 0x5A;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(&fdc->drive[0].handler, 4096, &v, 1));
    e26b_set_writable(s_file, 0);
    int rc = fdc_drive_set_write_protect(fdc, 0, 1, NULL);
    e26b_set_writable(s_file, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-6, rc, "protecting is refused");
    TEST_ASSERT_TRUE_MESSAGE(fdc->drive[0].mounted && !fdc->drive[0].readonly, "the drive keeps the writable image");
    TEST_ASSERT_FALSE_MESSAGE(fdc_cfg_get_readonly(fdc, 0), "the setting is unchanged");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, ((guint8 *) fdc->drive[0].handler.spec.memspec.ptr)[4096], "the change is kept");
    fdc_umount(fdc, 0);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, e26_file_byte(s_file, 4096), "after eject: the change is saved");
}


/**
 * @brief E26c S2: Pezik Settings s odpojením MZ-1R18, dosavadní záloha Peziku nejde uložit.
 *
 * Pezik 68h se zálohou A jen pro čtení dostává zálohu B a zásah má odpojit
 * MZ-1R18. Uložení A selže: zásah se odmítne a MZ-1R18 zůstane připojené
 * s pamětí, Pezik se zálohou A.
 */
void test_e26c_pezik_switch_drop_std_save_fails(void)
{
    int slot = RAMDISK_PEZIK_68;
    char *a = g_build_filename(s_dir, "e26c-pezik-a.dat", NULL);
    char *b = g_build_filename(s_dir, "e26c-pezik-b.dat", NULL);
    make_file(a, 0x31, PEZIK_LEN);
    make_file(b, 0x42, PEZIK_LEN);
    ramdisk_request_pezik_init(slot, 1, 1, 1, a, false);
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    ramdisk_request_std_set(RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file, false);
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    bus_write0(0x5A);
    g_ramdisk.pezik[slot].memory[0] = 0x6B;
    e26b_set_writable(a, 0);
    ramdisk_request_pezik_init(slot, 1, 1, 1, b, true);
    int rc = poll_last_rc();
    e26b_set_writable(a, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, rc, "the change is refused");
    TEST_ASSERT_TRUE_MESSAGE(g_ramdisk.std.user.connected, "MZ-1R18 stays connected");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, bus_read0(), "the MZ-1R18 memory is kept");
    TEST_ASSERT_TRUE_MESSAGE(g_ramdisk.pezik[slot].connected, "the Pezik stays connected");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(a, g_ramdisk.pezik[slot].filepath, "the Pezik backup path is unchanged");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x6B, g_ramdisk.pezik[slot].memory[0], "the Pezik memory is kept");
    RAMDISK_DISCONNECT_ALL();
    check_file(s_file, IMG_LEN, 0x42, 0x5A, "the MZ-1R18 backup after disconnect");
    check_file(a, PEZIK_LEN, 0x31, 0x6B, "the old Pezik backup after disconnect");
    check_file(b, PEZIK_LEN, 0x42, 0x42, "the new Pezik backup is untouched");
    g_remove(a);
    g_remove(b);
    g_free(a);
    g_free(b);
}


/**
 * @brief E26c S5: MZ-1R18 SRAM s prázdnou cestou zálohy jde odpojit.
 *
 * Prázdná cesta znamená "bez zálohy" (ramdisk_writer_file_state()). Uložení
 * nesmí cestu "" vztáhnout na konfigurační adresář a selhat, jinak by
 * médium nešlo odpojit. Stav se tu nastaví přímo (cesta INI nebo snapshot
 * k němu podle E26c nevede, viz Zpráva).
 */
void test_e26c_user_empty_path_disconnects(void)
{
    ramdisk_request_std_set(RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, s_file, false);
    TEST_ASSERT_EQUAL_INT(0, poll_last_rc());
    bus_write0(0x5A);
    g_ramdisk.std.filepath[0] = '\0';
    ramdisk_request_disconnect_all();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, poll_last_rc(), "the disconnect is done");
    TEST_ASSERT_FALSE_MESSAGE(g_ramdisk.std.user.connected, "MZ-1R18 is disconnected");
    check_file(s_file, IMG_LEN, 0x42, 0x42, "the former backup is untouched");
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
    s_dir = g_dir_make_tmp("mztest-rdwriter-XXXXXX", NULL);
    char *sub = g_build_filename(s_dir, "sub", NULL);
    g_mkdir(sub, 0700);
    s_file = g_build_filename(s_dir, "image.dat", NULL);
    s_link = g_build_filename(s_dir, "link.dat", NULL);
    s_other = g_build_filename(sub, "..", "image.dat", NULL);
    s_aux = g_build_filename(s_dir, "aux.dat", NULL);

    UNITY_BEGIN();
    RUN_TEST(test_reverse_order_same_path);
    RUN_TEST(test_reverse_order_hardlink);
    RUN_TEST(test_reverse_order_other_path);
    RUN_TEST(test_forward_order_hardlink);
    RUN_TEST(test_pezik_same_file);
    RUN_TEST(test_qdisk_then_user);
    RUN_TEST(test_user_then_qdisk);
    RUN_TEST(test_qdisk_unprotect_after_user_took);
    RUN_TEST(test_snapshot_pezik_e8_yields_overlay);
    RUN_TEST(test_snapshot_pezik_e8_overlay_save_fails);
    RUN_TEST(test_snapshot_pezik_e8_keeps_backup);
    RUN_TEST(test_snapshot_pezik_68_keeps_backup);
    RUN_TEST(test_h1_new_backup_file_hardlink_qdisk);
    RUN_TEST(test_h1_new_backup_file_hardlink_fdd);
    RUN_TEST(test_k1_non_ascii_name_hardlink_qdisk);
    RUN_TEST(test_h2_fdd_discard_is_not_writer);
    RUN_TEST(test_h2_detached_pezik_is_not_writer);
    RUN_TEST(test_h3_fdd_unprotect_refused);
    RUN_TEST(test_menu_refuses_user_on_card_image);
    RUN_TEST(test_menu_refuses_pezik_on_qdisk_file);
    RUN_TEST(test_card_attach_refused);
    RUN_TEST(test_card_attach_readonly_sd_keeps_user);
#ifdef RAMDISK_WRITER_BIT
    RUN_TEST(test_card_attach_yield_mode);
#endif
    RUN_TEST(test_k2_state_pezik_shared);
    RUN_TEST(test_k2_state_card_overlay);
    RUN_TEST(test_k2_card_refusal_recorded);
    RUN_TEST(test_e26_save_switch_qd_copy);
    RUN_TEST(test_e26_save_switch_qd_copy_swapped);
    RUN_TEST(test_e26_save_switch_fdd_copy);
    RUN_TEST(test_e26_save_switch_fdd_copy_swapped);
    RUN_TEST(test_e26_save_switch_qd_control);
    RUN_TEST(test_e26_save_switch_fdd_control);
    RUN_TEST(test_e26_qd_promote_reloads);
    RUN_TEST(test_e26_qd_promote_reload_fails);
    RUN_TEST(test_e26_fdd_promote_reloads);
    RUN_TEST(test_e26_pezik_promote_reloads);
    RUN_TEST(test_e26_user_promote_reloads);
    RUN_TEST(test_e26_pezik_switch_backup);
    RUN_TEST(test_e26_pezik_switch_backup_missing);
    RUN_TEST(test_e26_user_switch_short_backup);
    RUN_TEST(test_e26b_save_switch_fdd_readonly_sd);
    RUN_TEST(test_e26b_save_switch_qd_card);
    RUN_TEST(test_e26b_pezik_switch_save_fails);
    RUN_TEST(test_e26b_pezik_disconnect_save_fails);
    RUN_TEST(test_e26b_user_switch_save_fails);
    RUN_TEST(test_e26b_disconnect_all_save_fails);
    RUN_TEST(test_e26b_qd_promote_other_file);
    RUN_TEST(test_e26b_fdd_reopen_other_file);
    RUN_TEST(test_e26b_fdd_reopen_fails_keeps_ini);
    RUN_TEST(test_e26c_fdd_reopen_fails_keeps_ini_path);
    RUN_TEST(test_e26c_fdd_protect_other_file);
    RUN_TEST(test_e26c_fdd_protect_save_fails);
    RUN_TEST(test_e26c_pezik_switch_drop_std_save_fails);
    RUN_TEST(test_e26c_user_empty_path_disconnects);
    int result = UNITY_END();

    g_remove(s_file);
    g_remove(s_link);
    g_remove(s_aux);
    g_rmdir(sub);
    g_rmdir(s_dir);
    g_free(sub);
    g_free(s_file);
    g_free(s_link);
    g_free(s_other);
    g_free(s_aux);
    g_free(s_dir);
    mztest_teardown();
    return result;
}
