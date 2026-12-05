/**
 * @file test_ramdisk_request.c
 * @brief Zásahy GUI do RAM disků přes emu vlákno (ramdisk_request.h).
 *
 * Menu Memory Disk, výběr souboru MZ-1R18 a okno Pezik Settings dřív
 * uvolňovaly a realokovaly paměť RAM disků přímo z UI vlákna. Test
 * ověřuje, že zásahy ramdisk_request_* stav změní až v
 * device_request_poll() (emu vlákno), že se při aktivním replay
 * neprovedou a že neplatné argumenty se nezařadí:
 *  - připojení a změna velikosti MZ-1R18 (typ beze změny),
 *  - připojení Pezika z menu (odpojí ostatní), konfigurace z okna,
 *  - odpojení všeho,
 *  - overlay karty Unicard (ramdisk_std_attach_external()): nastavení
 *    z menu mění jen uživatelské médium a nepřepíše jeho zálohu (N06, N08,
 *    E23), opětovné připojení nevrátí stará data (N04), neúspěšné
 *    připojení nezmění aktivní médium (N04, N11), odpojení počká na
 *    odložený zápis (R07) a vrátí uživatelské médium s jeho geometrií,
 *    cesta zálohy předaná sama sobě přežije (N10),
 *  - Pezik 0E8h a overlay karty (E23b B4): odmítnutý Pezik z okna nemění
 *    nic, ani overlay karty (E23c C1).
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "device_request.h"
#include "replay.h"
#include "hw-generic/ramdisk/ramdisk.h"
#include "hw-generic/ramdisk/ramdisk_request.h"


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
    (void) ramdisk_std_detach_external();
    RAMDISK_DISCONNECT_ALL();
    /* Bez záložních souborů: disk jen v paměti. */
    g_ramdisk.std.user.type = RAMDISK_TYPE_STD;
    g_ramdisk.std.user.size = RAMDISK_SIZE_64;
    g_ramdisk.pezik[RAMDISK_PEZIK_E8].backuped = PEZIK_BACKUPED_NO;
    g_ramdisk.pezik[RAMDISK_PEZIK_68].backuped = PEZIK_BACKUPED_NO;
}

void tearDown(void)
{
    (void) ramdisk_std_detach_external();
    RAMDISK_DISCONNECT_ALL();
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
}


/**
 * @brief Neplatné argumenty se nezařadí.
 */
void test_invalid_args_not_queued(void)
{
    TEST_ASSERT_EQUAL_UINT32(0, ramdisk_request_std_set(77, RAMDISK_REQUEST_KEEP, NULL, false));
    TEST_ASSERT_EQUAL_UINT32(0, ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, 0x55, NULL, false));
    TEST_ASSERT_EQUAL_UINT32(0, ramdisk_request_pezik_connect(5));
    TEST_ASSERT_EQUAL_UINT32(0, ramdisk_request_pezik_init(5, 1, 0xff, PEZIK_BACKUPED_NO, "", false));
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
}


/**
 * @brief Připojení a změna velikosti MZ-1R18 až v poll, typ zůstane.
 */
void test_std_connect_and_resize_in_poll(void)
{
    ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_REQUEST_KEEP, NULL, true);
    TEST_ASSERT_FALSE(RAMDISK_TEST_STD_CONNECTED);
    TEST_ASSERT_NULL(g_ramdisk.std.user.memory);

    device_request_poll();
    TEST_ASSERT_TRUE(RAMDISK_TEST_STD_CONNECTED);
    TEST_ASSERT_NOT_NULL(g_ramdisk.std.user.memory);
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);

    ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_SIZE_256, NULL, false);
    TEST_ASSERT_TRUE(RAMDISK_TEST_STD_SIZE(RAMDISK_SIZE_64));
    device_request_poll();
    TEST_ASSERT_TRUE(RAMDISK_TEST_STD_SIZE(RAMDISK_SIZE_256));
    TEST_ASSERT_TRUE(RAMDISK_TEST_STD_TYPE(RAMDISK_TYPE_STD));
    /* Paměť po realokaci platí v celé nové velikosti. */
    g_ramdisk.std.user.memory[(RAMDISK_SIZE_256 + 1) * 0x10000 - 1] = 0x5A;
    take_one();

    ramdisk_request_disconnect_all();
    device_request_poll();
    TEST_ASSERT_TRUE(RAMDISK_TEST_NOT_CONNECTED);
    TEST_ASSERT_NULL(g_ramdisk.std.user.memory);
    take_one();
}


/**
 * @brief Pezik z menu odpojí MZ-1R18, okno nastavení Pezika až v poll.
 */
void test_pezik_in_poll(void)
{
    ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_REQUEST_KEEP, NULL, true);
    ramdisk_request_pezik_connect(RAMDISK_PEZIK_68);
    TEST_ASSERT_FALSE(RAMDISK_TEST_PEZIK_68_CONNECTED);
    device_request_poll();
    TEST_ASSERT_TRUE(RAMDISK_TEST_PEZIK_68_CONNECTED);
    TEST_ASSERT_FALSE(RAMDISK_TEST_STD_CONNECTED);
    take_one();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);

    /* Okno: E8 připojit (odpojí MZ-1R18), 68 odpojit. */
    ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_REQUEST_KEEP, NULL, true);
    device_request_poll();
    take_one();
    ramdisk_request_pezik_init(RAMDISK_PEZIK_E8, 1, 0x0f, PEZIK_BACKUPED_NO, "", true);
    ramdisk_request_pezik_init(RAMDISK_PEZIK_68, 0, 0xff, PEZIK_BACKUPED_NO, "", false);
    TEST_ASSERT_TRUE(RAMDISK_TEST_STD_CONNECTED);
    device_request_poll();
    TEST_ASSERT_FALSE(RAMDISK_TEST_STD_CONNECTED);
    TEST_ASSERT_TRUE(RAMDISK_TEST_PEZIK_E8_CONNECTED);
    TEST_ASSERT_EQUAL_UINT(0x0f, g_ramdisk.pezik[RAMDISK_PEZIK_E8].portmask);
    TEST_ASSERT_FALSE(RAMDISK_TEST_PEZIK_68_CONNECTED);
    take_one();
    take_one();
    g_ramdisk.pezik[RAMDISK_PEZIK_E8].portmask = 0xff;
}


/**
 * @brief Při aktivním replay se zásah neprovede.
 */
void test_rejected_while_replay_active(void)
{
    g_replay_mode = REPLAY_MODE_RECORDING;
    ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_REQUEST_KEEP, NULL, true);
    device_request_poll();

    TEST_ASSERT_FALSE(RAMDISK_TEST_STD_CONNECTED);
    TEST_ASSERT_EQUAL_INT(DEVICE_REQ_REJECTED_REPLAY, take_one().status);
}



/**
 * @brief Odložený zápis obrazu zvenku (karta): chyba zápisu bloku nesmaže příznak změny (R07).
 *
 * Obraz jen pro čtení na hostiteli: po odpočtu zápis selže, blok zůstane
 * změněný a synchronní zápis skončí; po povolení zápisu se blok zapíše
 * po novém odpočtu.
 */
void test_external_flush_error_keeps_block(void)
{
    char *dir = g_dir_make_tmp("mztest-rdext-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *img = g_build_filename(dir, "RD.MZR", NULL);
    guint8 *zero = g_new0(guint8, 65536);
    TEST_ASSERT_TRUE(g_file_set_contents(img, (const gchar*) zero, 65536, NULL));
    g_free(zero);

    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(img, 0, 0));
    ramdisk_std_set_external_writeback(0, 2);
    ramdisk_std_write_byte(0xE9, 0);
    ramdisk_std_write_byte(0xEB, 0);
    ramdisk_std_write_byte(0xEA, 0x5A);

    TEST_ASSERT_EQUAL_INT(0, g_chmod(img, 0444));
    ramdisk_on_screen_done();
    ramdisk_on_screen_done();               /* odpočet vypršel: zápis selže */
    ramdisk_std_flush_external();           /* synchronní zápis skončí i s chybou */
    TEST_ASSERT_EQUAL_INT(0, g_chmod(img, 0644));

    for (int i = 0; i < 4; i++) ramdisk_on_screen_done();
    gchar *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(img, &data, &len, NULL));
    TEST_ASSERT_EQUAL_size_t(65536, len);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, (guint8) data[0], "blok se zapíše po chybě");
    g_free(data);

    ramdisk_std_detach_external();
    g_remove(img);
    g_rmdir(dir);
    g_free(img);
    g_free(dir);
}


/**
 * @brief R07: obraz zvenku, který nejde uložit, se neodpojí a nepřijde o změny.
 *
 * Obraz jen pro čtení na hostiteli: úplné uložení při odpojení selže,
 * obraz zůstane připojený a změněný; výměna za jiný obraz se neprovede.
 * Po povolení zápisu odpojení uloží změnu a obraz odpojí.
 */
void test_external_save_error_keeps_image(void)
{
    char *dir = g_dir_make_tmp("mztest-rdext-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *img = g_build_filename(dir, "RD.MZR", NULL);
    char *img2 = g_build_filename(dir, "RD2.MZR", NULL);
    guint8 *zero = g_new0(guint8, 65536);
    TEST_ASSERT_TRUE(g_file_set_contents(img, (const gchar*) zero, 65536, NULL));
    TEST_ASSERT_TRUE(g_file_set_contents(img2, (const gchar*) zero, 65536, NULL));
    g_free(zero);

    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(img, 0, 0));
    ramdisk_std_write_byte(0xE9, 0);
    ramdisk_std_write_byte(0xEB, 0);
    ramdisk_std_write_byte(0xEA, 0x5A);

    TEST_ASSERT_EQUAL_INT(0, g_chmod(img, 0444));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, ramdisk_std_detach_external(), "detach reports the save error");
    TEST_ASSERT_NOT_NULL_MESSAGE(g_ramdisk.std.ext_filepath, "image stays attached");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, ramdisk_std_attach_external(img2, 0, 0), "no swap while the old image is unsaved");
    TEST_ASSERT_EQUAL_STRING(img, g_ramdisk.std.ext_filepath);
    size_t ml = 0, dl = 0, pg = 0;
    unsigned to = 0;
    int fl = 0;
    const uint8_t *dirty = ramdisk_std_ext_state(&ml, &dl, &to, &fl, &pg);
    TEST_ASSERT_NOT_NULL(dirty);
    TEST_ASSERT_TRUE_MESSAGE(dirty[0] & 1, "block 0 stays changed");
    TEST_ASSERT_TRUE_MESSAGE(to > 0, "retry is scheduled");
    TEST_ASSERT_EQUAL_INT(0, g_chmod(img, 0644));

    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    TEST_ASSERT_NULL(g_ramdisk.std.ext_filepath);
    gchar *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(img, &data, &len, NULL));
    TEST_ASSERT_EQUAL_size_t(65536, len);
    TEST_ASSERT_EQUAL_HEX8(0x5A, (guint8) data[0]);
    g_free(data);

    g_remove(img);
    g_remove(img2);
    g_rmdir(dir);
    g_free(img);
    g_free(img2);
    g_free(dir);
}


/** @brief Vytvoří soubor o @p len bajtech s výplní @p fill (selže přes Unity). */
static void make_filled(const char *path, gsize len, guint8 fill)
{
    guint8 *buf = g_malloc(len);
    memset(buf, fill, len);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *) buf, (gssize) len, NULL));
    g_free(buf);
}


/**
 * @brief První bajt a délka souboru.
 * @param path Soubor.
 * @param len Výstup: délka (0 = soubor nejde přečíst).
 * @return První bajt (0 u prázdného nebo nečitelného souboru).
 */
static guint8 file_head(const char *path, gsize *len)
{
    gchar *data = NULL;
    *len = 0;
    if (!g_file_get_contents(path, &data, len, NULL)) return 0;
    guint8 b = *len ? (guint8) data[0] : 0;
    g_free(data);
    return b;
}


/** @brief Zapíše bajt @p v na začátek banky 0 RAM disku přes porty MZ-1R18. */
static void write_first_byte(guint8 v)
{
    ramdisk_std_write_byte(0xE9, 0);
    ramdisk_std_write_byte(0xEB, 0);
    ramdisk_std_write_byte(0xEA, v);
}


/**
 * @brief N06: změna velikosti z menu za overlay karty mění jen uživatelské médium.
 *
 * Podle případu revize (`menu_ramdisk.inc`): uživatelská SRAM 1 MB s výplní
 * 11h, obraz karty 128 KB s výplní 42h. Požadavek Size 64K z menu
 * (ramdisk_request_std_set(), typ beze změny) změní uživatelské médium na
 * SRAM 64 KB načtenou ze zálohy (11h); overlay karty zůstane aktivní beze
 * změny (E23), záloha uživatele i obraz karty mají délku i obsah jako dřív.
 */
void test_menu_resize_keeps_user_bytes(void)
{
    char *dir = g_dir_make_tmp("mztest-rdmenu-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *user = g_build_filename(dir, "user.dat", NULL);
    char *card = g_build_filename(dir, "RD.MZR", NULL);
    make_filled(user, 1024 * 1024, 0x11);
    make_filled(card, 128 * 1024, 0x42);

    ramdisk_std_init(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, user);
    TEST_ASSERT_EQUAL_HEX8(0x11, ramdisk_std_active()->memory[0]);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(card, 1, 0));
    TEST_ASSERT_EQUAL_HEX8(0x42, ramdisk_std_active()->memory[0]);

    TEST_ASSERT_NOT_EQUAL(0, ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_SIZE_64, NULL, false));
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);

    gsize len = 0;
    guint8 first = file_head(user, &len);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(1024 * 1024, len, "user backup keeps its length");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x11, first, "user backup contains data from another medium");
    TEST_ASSERT_EQUAL_STRING_MESSAGE(card, g_ramdisk.std.ext_filepath, "card overlay stays");
    TEST_ASSERT_EQUAL_HEX8(0x42, ramdisk_std_active()->memory[0]);
    TEST_ASSERT_EQUAL_INT(0x01, (int) ramdisk_std_active()->size);
    TEST_ASSERT_EQUAL_INT(RAMDISK_TYPE_SRAM, g_ramdisk.std.user.type);
    TEST_ASSERT_EQUAL_INT(RAMDISK_SIZE_64, g_ramdisk.std.user.size);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x11, g_ramdisk.std.user.memory[0], "user disk loaded from the user backup");
    first = file_head(card, &len);
    TEST_ASSERT_EQUAL_size_t(128 * 1024, len);
    TEST_ASSERT_EQUAL_HEX8(0x42, first);

    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_SIZE_64, ramdisk_std_active()->size, "user geometry after the overlay");
    ramdisk_std_disconnect();
    g_remove(user);
    g_remove(card);
    g_rmdir(dir);
    g_free(card);
    g_free(user);
    g_free(dir);
}


/**
 * @brief N06, E23: odpojení všeho a typ z menu za overlay karty mění jen uživatelské médium.
 *
 * Menu Disconnect odpojí uživatelské médium a Peziky, overlay karty zůstane
 * aktivní se změnou (patří kartě), i když jeho obraz teď nejde uložit.
 * Typ z menu změní uživatelské médium. Po odpojení overlay se změna zapíše
 * do obrazu karty a aktivní je uživatelské médium; záloha uživatele se
 * nezmění.
 */
void test_disconnect_and_type_with_card_image(void)
{
    char *dir = g_dir_make_tmp("mztest-rdmenu-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *user = g_build_filename(dir, "user.dat", NULL);
    char *card = g_build_filename(dir, "RD.MZR", NULL);
    make_filled(user, 64 * 1024, 0x11);
    make_filled(card, 64 * 1024, 0x42);
    gsize len = 0;

    ramdisk_std_init(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, user);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(card, 0, 0));
    write_first_byte(0x5A);

    TEST_ASSERT_EQUAL_INT(0, g_chmod(card, 0444));
    ramdisk_request_disconnect_all();
    ramdisk_request_std_set(RAMDISK_TYPE_STD, RAMDISK_REQUEST_KEEP, NULL, false);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, take_one().rc, "disconnect of the user medium");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, take_one().rc, "type change of the user medium");
    TEST_ASSERT_EQUAL_STRING(card, g_ramdisk.std.ext_filepath);
    TEST_ASSERT_EQUAL_HEX8(0x5A, ramdisk_std_active()->memory[0]);
    TEST_ASSERT_TRUE(RAMDISK_TEST_USER_CONNECTED);
    TEST_ASSERT_EQUAL_INT(RAMDISK_TYPE_STD, g_ramdisk.std.user.type);
    TEST_ASSERT_EQUAL_INT(0, g_chmod(card, 0644));

    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    TEST_ASSERT_NULL(g_ramdisk.std.ext_filepath);
    TEST_ASSERT_TRUE(RAMDISK_TEST_STD_CONNECTED);
    TEST_ASSERT_EQUAL_INT(RAMDISK_TYPE_STD, ramdisk_std_active()->type);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, file_head(card, &len), "card image saved before release");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x11, file_head(user, &len), "user backup unchanged");
    TEST_ASSERT_EQUAL_size_t(64 * 1024, len);

    g_remove(user);
    g_remove(card);
    g_rmdir(dir);
    g_free(card);
    g_free(user);
    g_free(dir);
}


/**
 * @brief N08: menu Not Connected a MZ-1R18 za overlay karty vrátí uživateli jeho geometrii.
 *
 * Podle případu revize (`menu_navrat.inc`): uživatelská SRAM 1 MB s výplní
 * 11h, obraz karty 128 KB s výplní 42h. Not Connected a MZ-1R18 (typ
 * a velikost beze změny) nechají uživateli 16 bank; po odpojení overlay je
 * aktivních 16 bank a záloha po dalším odpojení má 1 MB s 11h.
 */
void test_menu_reconnect_keeps_user_geometry(void)
{
    char *dir = g_dir_make_tmp("mztest-rdmenu-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *user = g_build_filename(dir, "user.dat", NULL);
    char *card = g_build_filename(dir, "RD.MZR", NULL);
    make_filled(user, 1024 * 1024, 0x11);
    make_filled(card, 128 * 1024, 0x42);
    gsize len = 0;

    ramdisk_std_init(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, user);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(card, 1, 0));
    ramdisk_request_disconnect_all();
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);
    ramdisk_request_std_set(RAMDISK_REQUEST_KEEP, RAMDISK_REQUEST_KEEP, NULL, true);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);
    TEST_ASSERT_EQUAL_INT(RAMDISK_SIZE_1M, g_ramdisk.std.user.size);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_SIZE_1M, ramdisk_std_active()->size, "16 user banks after the overlay");
    ramdisk_request_disconnect_all();
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);
    guint8 first = file_head(user, &len);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(1024 * 1024, len, "menu reconnect changed user backup length");
    TEST_ASSERT_EQUAL_HEX8(0x11, first);
    first = file_head(card, &len);
    TEST_ASSERT_EQUAL_size_t(128 * 1024, len);
    TEST_ASSERT_EQUAL_HEX8(0x42, first);

    g_remove(user);
    g_remove(card);
    g_rmdir(dir);
    g_free(card);
    g_free(user);
    g_free(dir);
}


/**
 * @brief N10: ramdisk_std_init() s vlastní cestou zálohy jako vstupem.
 *
 * Volání s g_ramdisk.std.filepath samotným (jako dřív návrat po odpojení
 * obrazu karty) nesmí číst uvolněnou ani překrývající se paměť: cesta po
 * volání odpovídá původní.
 */
void test_init_with_own_filepath(void)
{
    char *path = g_strdup("mztest-own-filepath-that-is-long-enough-to-move.dat");
    ramdisk_std_init(0, RAMDISK_TYPE_STD, RAMDISK_SIZE_64, path);
    TEST_ASSERT_EQUAL_STRING(path, g_ramdisk.std.filepath);
    ramdisk_std_init(0, RAMDISK_TYPE_STD, RAMDISK_SIZE_64, g_ramdisk.std.filepath);
    TEST_ASSERT_EQUAL_STRING(path, g_ramdisk.std.filepath);
    ramdisk_std_init(1, RAMDISK_TYPE_STD, RAMDISK_SIZE_64, g_ramdisk.std.filepath);
    TEST_ASSERT_EQUAL_STRING(path, g_ramdisk.std.filepath);
    ramdisk_std_disconnect();
    g_free(path);
}


/**
 * @brief N04, N11: neúspěšné připojení overlay nezmění aktivní médium.
 *
 * Neexistující obraz a adresář místo obrazu (na Linuxu se otevře a čtení
 * skončí chybou I/O, na Windows se neotevře) vrátí 0; aktivní zůstane
 * dosavadní overlay se změnou, uživatelské médium se nezmění.
 */
void test_attach_failure_keeps_active_medium(void)
{
    char *dir = g_dir_make_tmp("mztest-rdfail-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *a = g_build_filename(dir, "A.MZR", NULL);
    char *missing = g_build_filename(dir, "MISSING.MZR", NULL);
    make_filled(a, 64 * 1024, 0x42);

    ramdisk_std_init(1, RAMDISK_TYPE_STD, RAMDISK_SIZE_1M, (char *) "");
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(a, 0, 0));
    write_first_byte(0x5A);
    TEST_ASSERT_EQUAL_INT(0, ramdisk_std_attach_external(missing, 0, 0));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, ramdisk_std_attach_external(dir, 0, 0), "directory is not a valid image");
    TEST_ASSERT_EQUAL_STRING(a, g_ramdisk.std.ext_filepath);
    TEST_ASSERT_EQUAL_HEX8(0x5A, ramdisk_std_active()->memory[0]);
    TEST_ASSERT_EQUAL_INT(RAMDISK_SIZE_64, ramdisk_std_active()->size);
    TEST_ASSERT_EQUAL_INT(RAMDISK_SIZE_1M, g_ramdisk.std.user.size);

    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    ramdisk_std_disconnect();
    g_remove(a);
    g_rmdir(dir);
    g_free(a);
    g_free(missing);
    g_free(dir);
}


/**
 * @brief N04: opětovné připojení téhož obrazu (MOUNT 4) před odloženým zápisem nevrátí stará data.
 *
 * Stejná cesta: v paměti i v souboru je hned po připojení změněný bajt
 * 5Ah. Jiná cesta: dosavadní obraz se uloží, nový se načte. Když dosavadní
 * obraz nejde uložit, nový se nepřipojí a dosavadní zůstane se změnou.
 */
void test_remount_keeps_pending_changes(void)
{
    char *dir = g_dir_make_tmp("mztest-rdmount-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *a = g_build_filename(dir, "A.MZR", NULL);
    char *b = g_build_filename(dir, "B.MZR", NULL);
    make_filled(a, 64 * 1024, 0x42);
    make_filled(b, 64 * 1024, 0x33);
    gsize len = 0;

    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(a, 0, 0));
    write_first_byte(0x5A);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(a, 0, 0));
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, ramdisk_std_active()->memory[0], "same image: RAM keeps the change");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, file_head(a, &len), "same image: change on the host");

    write_first_byte(0x6B);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(b, 0, 0));
    TEST_ASSERT_EQUAL_HEX8(0x33, ramdisk_std_active()->memory[0]);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x6B, file_head(a, &len), "other image: old image saved first");

    write_first_byte(0x7C);
    TEST_ASSERT_EQUAL_INT(0, g_chmod(b, 0444));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, ramdisk_std_attach_external(a, 0, 0), "unsaved image is not replaced");
    TEST_ASSERT_EQUAL_STRING(b, g_ramdisk.std.ext_filepath);
    TEST_ASSERT_EQUAL_HEX8(0x7C, ramdisk_std_active()->memory[0]);
    TEST_ASSERT_EQUAL_INT(0, g_chmod(b, 0644));

    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_detach_external());
    TEST_ASSERT_EQUAL_HEX8(0x7C, file_head(b, &len));
    g_remove(a);
    g_remove(b);
    g_rmdir(dir);
    g_free(a);
    g_free(b);
    g_free(dir);
}


/**
 * @brief R07: odpojení obrazu, který nejde uložit, se dokončí po odloženém zápisu.
 *
 * ramdisk_std_detach_external() vrátí 0 a obraz zůstane; po povolení zápisu
 * odložený zápis blok zapíše a konec snímku odpojení dokončí (obraz odpojený,
 * aktivní je uživatelské médium s jeho geometrií a obsahem, změna v obrazu).
 */
void test_detach_finishes_after_writeback(void)
{
    char *dir = g_dir_make_tmp("mztest-rddetach-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *user = g_build_filename(dir, "user.dat", NULL);
    char *card = g_build_filename(dir, "RD.MZR", NULL);
    make_filled(user, 64 * 1024, 0x11);
    make_filled(card, 64 * 1024, 0x42);
    gsize len = 0;

    ramdisk_std_init(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_64, user);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(card, 0, 0));
    ramdisk_std_set_external_writeback(0, 2);
    write_first_byte(0x5A);

    TEST_ASSERT_EQUAL_INT(0, g_chmod(card, 0444));
    TEST_ASSERT_EQUAL_INT(0, ramdisk_std_detach_external());
    TEST_ASSERT_EQUAL_STRING(card, g_ramdisk.std.ext_filepath);
    for (int i = 0; i < 6; i++) ramdisk_on_screen_done();
    TEST_ASSERT_EQUAL_STRING_MESSAGE(card, g_ramdisk.std.ext_filepath, "detach waits while the write fails");
    TEST_ASSERT_EQUAL_INT(0, g_chmod(card, 0644));

    for (int i = 0; i < 8 && g_ramdisk.std.ext_filepath; i++) ramdisk_on_screen_done();
    TEST_ASSERT_NULL_MESSAGE(g_ramdisk.std.ext_filepath, "detach finished after the write-back");
    TEST_ASSERT_EQUAL_HEX8(0x5A, file_head(card, &len));
    TEST_ASSERT_TRUE_MESSAGE(RAMDISK_TEST_STD_CONNECTED, "user RAM disk active again");
    TEST_ASSERT_EQUAL_INT(RAMDISK_SIZE_64, ramdisk_std_active()->size);
    TEST_ASSERT_EQUAL_HEX8(0x11, ramdisk_std_active()->memory[0]);

    RAMDISK_DISCONNECT_ALL();
    g_remove(user);
    g_remove(card);
    g_rmdir(dir);
    g_free(card);
    g_free(user);
    g_free(dir);
}


/**
 * @brief E23b B4: Pezik 0E8h z menu za overlay karty.
 *
 * Uživatelská SRAM 1 MB (11h), overlay 128 KB (42h) se zápisem 5Ah. Pezik
 * 0E8h z menu: když overlay nejde uložit (obraz jen pro čtení), nezmění se
 * nic (zásah -1, overlay i uživatel připojení). Po povolení zápisu Pezik
 * overlay uloží a odpojí, uživatel se odpojí jako ve 2.0.7 a Pezik je
 * připojený; záloha uživatele i obraz karty mají délku a obsah svého média.
 */
void test_pezik_e8_with_card_image(void)
{
    char *dir = g_dir_make_tmp("mztest-rdpezik-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *user = g_build_filename(dir, "user.dat", NULL);
    char *card = g_build_filename(dir, "RD.MZR", NULL);
    make_filled(user, 1024 * 1024, 0x11);
    make_filled(card, 128 * 1024, 0x42);
    gsize len = 0;

    ramdisk_std_init(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, user);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(card, 1, 0));
    write_first_byte(0x5A);

    TEST_ASSERT_EQUAL_INT(0, g_chmod(card, 0444));
    ramdisk_request_pezik_connect(RAMDISK_PEZIK_E8);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, take_one().rc, "unsaved card image blocks the request");
    TEST_ASSERT_NOT_NULL_MESSAGE(g_ramdisk.std.ext_filepath, "card image stays attached");
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_CONNECTED, g_ramdisk.std.user.connected, "user medium unchanged");
    TEST_ASSERT_EQUAL_INT(RAMDISK_DISCONNECTED, g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected);
    TEST_ASSERT_EQUAL_INT(0, g_chmod(card, 0644));

    ramdisk_request_pezik_connect(RAMDISK_PEZIK_E8);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_CONNECTED, g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected, "Pezik E8 connected");
    TEST_ASSERT_NULL_MESSAGE(g_ramdisk.std.ext_filepath, "card image gave the ports to Pezik");
    TEST_ASSERT_EQUAL_INT(RAMDISK_DISCONNECTED, g_ramdisk.std.user.connected);
    guint8 first = file_head(card, &len);
    TEST_ASSERT_EQUAL_size_t(128 * 1024, len);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5A, first, "card image saved");
    first = file_head(user, &len);
    TEST_ASSERT_EQUAL_size_t(1024 * 1024, len);
    TEST_ASSERT_EQUAL_HEX8(0x11, first);
    /* obraz karty se za Pezikem 0E8h nepřipojí (sdílené porty) */
    TEST_ASSERT_EQUAL_INT(0, ramdisk_std_attach_external(card, 1, 0));
    ramdisk_pezik_disconnect(RAMDISK_PEZIK_E8);

    g_remove(user);
    g_remove(card);
    g_rmdir(dir);
    g_free(card);
    g_free(user);
    g_free(dir);
}


/**
 * @brief Okno Pezik: E8 bez odpojení MZ-1R18 při připojeném uživateli i overlay (E23c C1).
 *
 * Připojený uživatelský MZ-1R18 a overlay karty se změněným bajtem; okno
 * Pezik zapne E8 bez `disconnect_std`. Pezik se nepřipojí, a proto se nesmí
 * změnit nic: overlay zůstane připojený se změnou jen v paměti, obraz
 * karty se nezapíše, nastavení Peziku (maska portů) zůstane. Na
 * `dcfc229ae` se overlay uloží a uvolní ještě před odmítnutím (rc 0).
 * S `disconnect_std` se pak E8 připojí: overlay uložený a uvolněný,
 * uživatel odpojený.
 */
void test_pezik_window_e8_refused_keeps_card_image(void)
{
    char *dir = g_dir_make_tmp("mztest-rdpezwin-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    char *user = g_build_filename(dir, "user.dat", NULL);
    char *card = g_build_filename(dir, "RD.MZR", NULL);
    make_filled(user, 1024 * 1024, 0x11);
    make_filled(card, 128 * 1024, 0x42);
    gsize len = 0;

    ramdisk_pezik_disconnect(RAMDISK_PEZIK_E8);
    g_ramdisk.pezik[RAMDISK_PEZIK_E8].portmask = 0xff;
    ramdisk_std_init(1, RAMDISK_TYPE_SRAM, RAMDISK_SIZE_1M, user);
    TEST_ASSERT_EQUAL_INT(1, ramdisk_std_attach_external(card, 1, 0));
    write_first_byte(0x5B);

    TEST_ASSERT_NOT_EQUAL(0u, ramdisk_request_pezik_init(RAMDISK_PEZIK_E8, RAMDISK_CONNECTED, 0x0f,
                                                         PEZIK_BACKUPED_NO, "", false));
    device_request_poll();
    TEST_ASSERT_EQUAL_INT_MESSAGE(-1, take_one().rc, "Pezik E8 refused: the request fails");
    TEST_ASSERT_EQUAL_INT(RAMDISK_DISCONNECTED, g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected);
    TEST_ASSERT_NOT_NULL_MESSAGE(g_ramdisk.std.ext_filepath, "card image stays attached");
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_CONNECTED, g_ramdisk.std.user.connected, "user medium unchanged");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5B, g_ramdisk.std.ext.memory[0], "card image keeps the change in memory");
    guint8 first = file_head(card, &len);
    TEST_ASSERT_EQUAL_size_t(128 * 1024, len);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x42, first, "card image not written by a refused request");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0xff, g_ramdisk.pezik[RAMDISK_PEZIK_E8].portmask, "Pezik settings unchanged");

    TEST_ASSERT_NOT_EQUAL(0u, ramdisk_request_pezik_init(RAMDISK_PEZIK_E8, RAMDISK_CONNECTED, 0x0f,
                                                         PEZIK_BACKUPED_NO, "", true));
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, take_one().rc);
    TEST_ASSERT_EQUAL_INT_MESSAGE(RAMDISK_CONNECTED, g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected, "Pezik E8 connected");
    TEST_ASSERT_NULL_MESSAGE(g_ramdisk.std.ext_filepath, "card image gave the ports to Pezik");
    TEST_ASSERT_EQUAL_INT(RAMDISK_DISCONNECTED, g_ramdisk.std.user.connected);
    first = file_head(card, &len);
    TEST_ASSERT_EQUAL_size_t(128 * 1024, len);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x5B, first, "card image saved");
    first = file_head(user, &len);
    TEST_ASSERT_EQUAL_size_t(1024 * 1024, len);
    TEST_ASSERT_EQUAL_HEX8(0x11, first);
    ramdisk_pezik_disconnect(RAMDISK_PEZIK_E8);
    g_ramdisk.pezik[RAMDISK_PEZIK_E8].portmask = 0xff;

    g_remove(user);
    g_remove(card);
    g_rmdir(dir);
    g_free(card);
    g_free(user);
    g_free(dir);
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_invalid_args_not_queued);
    RUN_TEST(test_std_connect_and_resize_in_poll);
    RUN_TEST(test_pezik_in_poll);
    RUN_TEST(test_rejected_while_replay_active);
    RUN_TEST(test_external_flush_error_keeps_block);
    RUN_TEST(test_external_save_error_keeps_image);
    RUN_TEST(test_menu_resize_keeps_user_bytes);
    RUN_TEST(test_disconnect_and_type_with_card_image);
    RUN_TEST(test_menu_reconnect_keeps_user_geometry);
    RUN_TEST(test_init_with_own_filepath);
    RUN_TEST(test_attach_failure_keeps_active_medium);
    RUN_TEST(test_remount_keeps_pending_changes);
    RUN_TEST(test_detach_finishes_after_writeback);
    RUN_TEST(test_pezik_e8_with_card_image);
    RUN_TEST(test_pezik_window_e8_refused_keeps_card_image);
    int result = UNITY_END();

    mztest_teardown();
    return result;
}
