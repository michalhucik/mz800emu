/**
 * @file test_snapshot_ramdisk_backup.c
 * @brief Snapshot a záloha uživatelského MZ-1R18 (E23b B1).
 *
 * Záloha uživatele: SRAM 1 MiB s výplní 11h. Snapshot se pořídí se stavem
 * MZ-1R18, který se liší od nastavení (64 KiB, 2 MiB, ROM, odpojený;
 * a obráceně: nastavení odpojené, snapshot připojený), s pomocnou zálohou
 * jiného souboru, aby se záloha uživatele při přípravě nezměnila. Po
 * načtení zapíše program bajt, pak se MZ-1R18 uloží jako při ukončení
 * (ramdisk_std_save()) a odpojí z menu: záloha uživatele musí mít délku
 * 1 MiB a SHA-256 původního obsahu. Kontroly: shodný stav dál zapisuje,
 * změna nastavení po načtení zápis obnoví (záloha se znovu načte),
 * odmítnuté připojení kvůli Peziku 0E8h zálohu sváže (E23c C4).
 *
 * Používá jen API, které má i stav před E23b (2ed3dd1f6), aby šel přeložit
 * proti němu a ukázat ztrátu dat (B1).
 */

#include "mztest.h"

#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "emulator/snapshot/snapshot.h"
#include "emulator/emulator.h"
#include "device_request.h"
#include "replay.h"
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/ramdisk/ramdisk_request.h"

/** @brief Délka zálohy uživatele (SRAM 1 MiB). */
#define USER_LEN (1024u * 1024u)
/** @brief Výplň zálohy uživatele. */
#define USER_FILL 0x11
/** @brief Maska bank 2 MiB (32 bank; v menu není, snapshot ji nést může). */
#define SIZE_2M 0x1F

/** @brief Dočasný adresář testu. */
static char *s_dir = NULL;
/** @brief Záloha uživatele. */
static char *s_user = NULL;
/** @brief Pomocná záloha pro stav, ve kterém se snapshot pořizuje. */
static char *s_aux = NULL;


/** @brief Vytvoří zálohu uživatele (1 MiB, 11h). */
static void make_user_file(void)
{
    guint8 *buf = g_malloc(USER_LEN);
    memset(buf, USER_FILL, USER_LEN);
    TEST_ASSERT_TRUE(g_file_set_contents(s_user, (const gchar *) buf, USER_LEN, NULL));
    g_free(buf);
}


/**
 * @brief Ověří zálohu uživatele: délka 1 MiB, výplň 11h a bajt 0 = @p first (SHA-256).
 * @param first Očekávaný bajt 0.
 * @param what Popis pro hlášení.
 */
static void check_user_file(guint8 first, const char *what)
{
    gchar *data = NULL;
    gsize len = 0;
    char msg[192];
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(s_user, &data, &len, NULL), what);
    snprintf(msg, sizeof(msg), "%s: backup length", what);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(USER_LEN, len, msg);
    guint8 *want = g_malloc(USER_LEN);
    memset(want, USER_FILL, USER_LEN);
    want[0] = first;
    gchar *a = g_compute_checksum_for_data(G_CHECKSUM_SHA256, want, USER_LEN);
    gchar *b = g_compute_checksum_for_data(G_CHECKSUM_SHA256, (const guchar *) data, len);
    snprintf(msg, sizeof(msg), "%s: backup SHA-256 (byte 0 %02Xh, expected %02Xh)", what, (guint8) data[0], first);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(a, b, msg);
    g_free(a);
    g_free(b);
    g_free(want);
    g_free(data);
}


/** @brief Zápis programu MZ na adresu 0 banky 0 (jen s MZ-1R18 na sběrnici). */
static void bus_write0(guint8 v)
{
    if (!RAMDISK_TEST_STD_CONNECTED) return;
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


/** @brief Uloží snapshot do bufferu (v pauze); volající uvolní g_free(). */
static uint8_t *snap_save(size_t *size)
{
    g_emulator.paused = true;
    uint8_t *buf = NULL;
    en_SNAPSHOT_RESULT res = snapshot_save_to_buffer("ramdisk backup", &buf, size);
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


/** @brief Provede požadavek menu a ověří rc 0. */
static void poll_ok(void)
{
    st_DEVICE_REQ_RESULT res;
    device_request_poll();
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    TEST_ASSERT_EQUAL_INT(0, res.rc);
}


/**
 * @brief Pořídí snapshot se stavem MZ-1R18 (@p connect, @p type, @p size) nad pomocnou zálohou.
 * @return Buffer snapshotu (velikost v @p size_out).
 */
static uint8_t *snapshot_with(int connect, en_RAMDISK_TYPE type, en_RAMDISK_BANKMASK size, size_t *size_out)
{
    ramdisk_std_init(connect, type, size, s_aux);
    return snap_save(size_out);
}


/**
 * @brief Scénář: nastavení (@p ini_connect, SRAM 1 MiB, záloha uživatele), načtení snapshotu, zápis, uložení.
 * @param snap Buffer snapshotu (uvolní se).
 * @param snap_size Velikost bufferu.
 * @param ini_connect Připojení podle nastavení.
 * @param what Popis.
 * @post Záloha uživatele po uložení i po odpojení z menu beze změny.
 */
static void expect_backup_untouched(uint8_t *snap, size_t snap_size, int ini_connect, const char *what)
{
    ramdisk_std_init(ini_connect, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, s_user);
    snap_load(snap, snap_size);
    bus_write0(0x6A);
    ramdisk_std_save();                 /* jako při ukončení */
    check_user_file(USER_FILL, what);
    ramdisk_request_disconnect_all();
    poll_ok();
    check_user_file(USER_FILL, what);
}


/** @brief Před testem: čerstvá záloha uživatele, RAM disky odpojené (bez zápisu). */
void setUp(void)
{
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
    RAMDISK_DISCONNECT_ALL();
    make_user_file();
}

/** @brief Po testu: RAM disky odpojit. */
void tearDown(void)
{
    RAMDISK_DISCONNECT_ALL();
    device_request_clear();
    g_emulator.paused = false;
}


/** @brief Snapshot 64 KiB nad nastavením 1 MiB: záloha beze změny. */
void test_snapshot_64k_keeps_backup(void)
{
    size_t n = 0;
    uint8_t *s = snapshot_with(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, &n);
    expect_backup_untouched(s, n, 1, "snapshot 64 KiB");
}


/** @brief Snapshot 2 MiB nad nastavením 1 MiB: záloha beze změny. */
void test_snapshot_2m_keeps_backup(void)
{
    size_t n = 0;
    uint8_t *s = snapshot_with(1, RAMDISK_TYPE_SRAM, (en_RAMDISK_BANKMASK) SIZE_2M, &n);
    expect_backup_untouched(s, n, 1, "snapshot 2 MiB");
}


/** @brief Snapshot typu ROM nad nastavením SRAM: záloha beze změny. */
void test_snapshot_rom_keeps_backup(void)
{
    size_t n = 0;
    uint8_t *s = snapshot_with(1, RAMDISK_TYPE_ROM, RAMDISK_SIZE_1M, &n);
    expect_backup_untouched(s, n, 1, "snapshot ROM");
}


/** @brief Snapshot s odpojeným MZ-1R18 nad připojeným nastavením: záloha beze změny. */
void test_snapshot_disconnected_keeps_backup(void)
{
    size_t n = 0;
    uint8_t *s = snapshot_with(0, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, &n);
    expect_backup_untouched(s, n, 1, "snapshot disconnected");
}


/** @brief Snapshot s připojeným MZ-1R18 nad odpojeným nastavením: záloha se nepřepíše FFh. */
void test_snapshot_connected_over_disconnected_keeps_backup(void)
{
    size_t n = 0;
    uint8_t *s = snapshot_with(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, &n);
    expect_backup_untouched(s, n, 0, "snapshot connected, settings disconnected");
}


/** @brief Shodný stav (SRAM 1 MiB): záloha se dál zapisuje. */
void test_snapshot_same_state_still_writes(void)
{
    size_t n = 0;
    uint8_t *s = snapshot_with(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, &n);
    ramdisk_std_init(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, s_user);
    snap_load(s, n);
    bus_write0(0x6B);
    ramdisk_std_save();
    check_user_file(0x6B, "same state");
}


/** @brief Změna nastavení po načtení snapshotu 64 KiB: záloha se znovu načte a zápis se obnoví. */
void test_settings_change_resumes_writes(void)
{
    size_t n = 0;
    uint8_t *s = snapshot_with(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, &n);
    ramdisk_std_init(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, s_user);
    snap_load(s, n);
    bus_write0(0x6C);
    ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_SIZE_1M, NULL, false);
    poll_ok();
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(USER_FILL, bus_read0(), "backup reloaded after the settings change");
    check_user_file(USER_FILL, "settings change");
    bus_write0(0x6D);
    ramdisk_std_save();
    check_user_file(0x6D, "writes resumed");
}


/**
 * @brief Odmítnuté připojení kvůli Peziku 0E8h sváže zálohu s odpojeným médiem (E23c C4).
 *
 * Nastavení: SRAM 1 MiB připojená. Snapshot se stavem "Pezik 0E8h
 * připojený, MZ-1R18 odpojený" se načte (záloha nesvázaná, správně).
 * Pak menu MZ-1R18 připojí bez odpojení ostatních: ramdisk_std_init()
 * připojení odmítne (Pezik 0E8h). I to je výslovná volba: záloha musí být
 * svázaná s odpojeným médiem a další načtení téhož snapshotu ji nesmí
 * znovu odpojit. Na `dcfc229ae` zůstane `bound.connected` = 1 a
 * `backup_detached` = 1.
 */
void test_refused_connect_binds_backup(void)
{
    RAMDISK_DISCONNECT_ALL();
    ramdisk_pezik_connect(RAMDISK_PEZIK_E8);
    TEST_ASSERT_EQUAL_INT(RAMDISK_CONNECTED, g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected);
    size_t n = 0;
    uint8_t *s = snap_save(&n);
    uint8_t *s2 = g_memdup2(s, n);
    ramdisk_pezik_disconnect(RAMDISK_PEZIK_E8);

    ramdisk_std_init(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, s_user);
    snap_load(s, n);
    TEST_ASSERT_EQUAL_INT(RAMDISK_CONNECTED, g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_ramdisk.std.backup_detached, "snapshot state differs from the settings");

    ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_SIZE_1M, NULL, false);
    st_DEVICE_REQ_RESULT res;
    device_request_poll();
    TEST_ASSERT_TRUE(device_request_take_result(&res));
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, res.rc, "connect refused because of Pezik E8");
    TEST_ASSERT_EQUAL_INT(RAMDISK_DISCONNECTED, g_ramdisk.std.user.connected);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_ramdisk.std.backup_detached, "refused connect binds the backup");
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_DISCONNECTED, g_ramdisk.std.bound.connected, "bound to the disconnected medium");

    snap_load(s2, n);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_ramdisk.std.backup_detached, "the same snapshot again: backup stays bound");
    ramdisk_pezik_disconnect(RAMDISK_PEZIK_E8);
    check_user_file(USER_FILL, "refused connect");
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
    s_dir = g_dir_make_tmp("mztest-rdsnapb-XXXXXX", NULL);
    s_user = g_build_filename(s_dir, "user.dat", NULL);
    s_aux = g_build_filename(s_dir, "aux.dat", NULL);

    UNITY_BEGIN();
    RUN_TEST(test_snapshot_64k_keeps_backup);
    RUN_TEST(test_snapshot_2m_keeps_backup);
    RUN_TEST(test_snapshot_rom_keeps_backup);
    RUN_TEST(test_snapshot_disconnected_keeps_backup);
    RUN_TEST(test_snapshot_connected_over_disconnected_keeps_backup);
    RUN_TEST(test_snapshot_same_state_still_writes);
    RUN_TEST(test_settings_change_resumes_writes);
    RUN_TEST(test_refused_connect_binds_backup);
    int result = UNITY_END();

    g_remove(s_user);
    g_remove(s_aux);
    g_rmdir(s_dir);
    g_free(s_aux);
    g_free(s_user);
    g_free(s_dir);
    mztest_teardown();
    return result;
}
