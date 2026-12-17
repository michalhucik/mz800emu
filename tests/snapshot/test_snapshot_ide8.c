/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_snapshot_ide8.c
 * @brief Testy komponenty snapshotu "ide8" (snap_ide8.c).
 *
 * Pokračování rozdělaného čtení a zápisu, jiný obraz nebo jiné připojení
 * při načtení uživatelem (odpojení, zpráva, INI), startovní snapshot
 * záznamu bez porovnání cesty, stavy uložené verzí 2.0.8 a odmítnutí
 * neplatných hodnot jako celku.
 *
 * Všechny soubory leží v dočasném adresáři testu.
 */

#include "mztest.h"
#include "mztest_tmpdir.h"

#include <stdarg.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "device_request.h"
#include "emulator/emulator.h"
#include "hw-generic/ide8/ide8.h"
#include "snapshot/snapshot.h"
#include "snapshot/snapshot_config.h"
#include "snapshot/snapshot_io.h"
#include "snapshot/snapshot_media.h"
#include "snapshot/snapshot_mgr.h"

/** @brief Délka obrazu: 16 sektorů. */
#define IMG_SECTORS 16
/** @brief Položka se stavem řadiče. */
#define ENTRY_XML "devices/ide8.xml"
/** @brief Položka s buffery sektoru. */
#define ENTRY_CACHE "devices/ide8_cache.bin"

#define MASTER (&g_ide8.drive[IDE8_DRIVE_MASTER])
#define SLAVE (&g_ide8.drive[IDE8_DRIVE_SLAVE])

/** @brief Dočasný adresář testu (vlastní ho registr mztest_tmpdir). */
static const char *s_dir;
/** @brief Cesty dvou obrazů téže délky s různým obsahem. */
static char *s_a, *s_b;
/** @brief Text poslední zprávy uživateli; NULL = žádná. */
static char *s_shown;


/**
 * @brief Náhrada zprávy uživateli: zapamatuje si její text.
 * @param is_error Chyba (nepoužito).
 * @param format   Formát printf.
 */
void baseui_show_message_tr(bool is_error, const char *format, ...)
{
    (void)is_error;
    va_list ap;
    va_start(ap, format);
    g_free(s_shown);
    s_shown = g_strdup_vprintf(format, ap);
    va_end(ap);
}

/** @brief Bajt obrazu: závisí na obrazu, sektoru i pozici v něm. */
static uint8_t pattern(uint8_t seed, unsigned sector, unsigned pos)
{
    return (uint8_t)(seed + sector * 7u + pos * 3u + (pos >> 8));
}

/** @brief Založí obraz s obsahem pattern(); vrátí cestu (g_free()). */
static char *make_image(const char *name, uint8_t seed)
{
    char *path = g_build_filename(s_dir, name, NULL);
    uint8_t *d = g_malloc(IMG_SECTORS * 512);
    for (unsigned i = 0; i < IMG_SECTORS * 512; i++) d[i] = pattern(seed, i / 512, i % 512);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *)d, IMG_SECTORS * 512, NULL));
    g_free(d);
    return path;
}

/** @brief Ověří obsah sektoru v souboru: @p fill >= 0 = samé tyto bajty, jinak pattern(). */
static void assert_sector(const char *path, unsigned sector, uint8_t seed, int fill)
{
    char *d = NULL;
    gsize n = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(path, &d, &n, NULL));
    TEST_ASSERT_EQUAL_size_t(IMG_SECTORS * 512, n);
    for (unsigned i = 0; i < 512; i++)
        if ((uint8_t)d[sector * 512 + i] != (fill >= 0 ? (uint8_t)fill : pattern(seed, sector, i)))
            TEST_FAIL_MESSAGE("unexpected sector content");
    g_free(d);
}

/** @brief Adresa LBA, počet a příkaz pro disk @p unit. */
static void command(int unit, uint8_t lba, uint8_t count, uint8_t cmd)
{
    ide8_write_byte(IDE8_ADDR_HEAD, unit ? 0xF0 : 0xE0);
    ide8_write_byte(IDE8_ADDR_SCOUNT, count);
    ide8_write_byte(IDE8_ADDR_SECTOR, lba);
    ide8_write_byte(IDE8_ADDR_LCYL, 0);
    ide8_write_byte(IDE8_ADDR_HCYL, 0);
    ide8_write_byte(IDE8_ADDR_COMMAND, cmd);
}

/** @brief Přečte a porovná @p n bajtů sektoru od @p pos. */
static void expect_data(uint8_t seed, unsigned sector, unsigned pos, int n)
{
    for (int i = 0; i < n; i++) TEST_ASSERT_EQUAL_HEX8(pattern(seed, sector, pos + i), ide8_read_byte(IDE8_ADDR_DATA));
}

/** @brief Zapíše @p n stejných bajtů na datový port. */
static void feed(uint8_t v, int n)
{
    for (int i = 0; i < n; i++) ide8_write_byte(IDE8_ADDR_DATA, v);
}

/** @brief Připojí obraz jako uživatel a přepne disk na osmibitový přenos. */
static void insert(int unit, const char *path)
{
    g_free(g_ide8.drive[unit].filepath);
    g_ide8.drive[unit].filepath = g_strdup(path);
    ide8_drive_set_connected((en_IDE8_DRIVE)unit, IDE8_STATE_DISCONNECTED);
    ide8_drive_set_connected((en_IDE8_DRIVE)unit, IDE8_STATE_CONNECTED);
    TEST_ASSERT_EQUAL_INT(IDE8_STATE_CONNECTED, g_ide8.drive[unit].connected);
    ide8_write_byte(IDE8_ADDR_HEAD, unit ? 0xF0 : 0xE0);
    ide8_write_byte(IDE8_ADDR_FEATURES, IDE8_FEATURE_8BITON);
    ide8_write_byte(IDE8_ADDR_COMMAND, IDE8_CMD_SET_FEATURES);
}

/** @brief Uloží snapshot; uvolní volající. */
static GBytes *save(void)
{
    uint8_t *buf = NULL;
    size_t size = 0;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_save_to_buffer("ide8 test", &buf, &size));
    return g_bytes_new_take(buf, size);
}

/** @brief Načte snapshot; komponenta je nepovinná, načtení projde i s jejím odmítnutím. */
static void load(GBytes *snap)
{
    gsize n;
    const uint8_t *d = g_bytes_get_data(snap, &n);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_load_from_buffer(d, n));
    TEST_ASSERT_FALSE(device_state_lock_held());
}

/** @brief Ověří souhrnnou zprávu o médiích (NULL = nic k hlášení). */
static void assert_notice(const char *want)
{
    const char *got = snapshot_media_get_notice(NULL);
    if (want) TEST_ASSERT_EQUAL_STRING(want, got);
    else TEST_ASSERT_NULL_MESSAGE(got, got);
}

/**
 * @brief Kopie snapshotu se změněnými elementy prvního výskytu.
 * @param snap      Vzor.
 * @param edits     Dvojice element, text (text NULL = element vynechat), na konci NULL.
 * @param cache_len Délka položky s buffery, -1 = položka chybí.
 * @return Archiv bez kontrolního součtu; uvolní volající.
 */
static GBytes *craft(GBytes *snap, const char *const *edits, int cache_len)
{
    gsize n;
    const uint8_t *d = g_bytes_get_data(snap, &n);
    snapshot_io_t *io = snapshot_io_open_read_buffer(d, n);
    TEST_ASSERT_NOT_NULL(io);
    char *manifest = NULL, *xml = NULL;
    uint8_t cache[2 * IDE8_SECTOR_SIZE + 1] = { 0 };
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_xml(io, "manifest.xml", &manifest));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_xml(io, ENTRY_XML, &xml));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_bin_into(io, ENTRY_CACHE, cache, 2 * IDE8_SECTOR_SIZE));
    snapshot_io_close(io);
    char *sum = strstr(manifest, "<checksum"), *sum_end = strstr(manifest, "</checksum>");
    TEST_ASSERT_TRUE(sum && sum_end);
    memset(sum, ' ', (size_t)(sum_end - sum) + strlen("</checksum>"));

    for (; edits && edits[0]; edits += 2) {
        char *open = g_strdup_printf("<%s", edits[0]), *close = g_strdup_printf("</%s>", edits[0]);
        char *from = strstr(xml, open); /* za jménem smí být jen atribut nebo konec značky */
        while (from && from[strlen(open)] != '>' && from[strlen(open)] != ' ') from = strstr(from + 1, open);
        char *text = from ? strchr(from, '>') : NULL, *to = text ? strstr(text, close) : NULL;
        TEST_ASSERT_NOT_NULL_MESSAGE(to, edits[0]);
        char *head = g_strndup(xml, (gsize)((edits[1] ? text + 1 : from) - xml));
        char *made = edits[1] ? g_strconcat(head, edits[1], to, NULL) : g_strconcat(head, to + strlen(close), NULL);
        g_free(head);
        g_free(open);
        g_free(close);
        g_free(xml);
        xml = made;
    }

    io = snapshot_io_open_write_buffer(1);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_xml(io, "manifest.xml", manifest));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_xml(io, ENTRY_XML, xml));
    if (cache_len >= 0) TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_bin(io, ENTRY_CACHE, cache, (size_t)cache_len));
    uint8_t *out = NULL;
    size_t out_len = 0;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_close_to_buffer(io, &out, &out_len));
    g_free(manifest);
    g_free(xml);
    return g_bytes_new_take(out, out_len);
}


void setUp(void)
{
    s_a = make_image("a.img", 0x11);
    s_b = make_image("b.img", 0x92);
    g_emulator.paused = true;
    snapshot_exit();
    snap_ide8_register();
    ide8_reset();
}

void tearDown(void)
{
    const bool lock_left = device_state_lock_held();
    if (lock_left) device_state_unlock();
    snapshot_media_set_replay_load(false);
    ide8_drive_eject_image(MASTER);
    ide8_drive_eject_image(SLAVE);
    g_free(s_a);
    g_free(s_b);
    TEST_ASSERT_FALSE_MESSAGE(lock_left, "the device state lock was not released");
}


/** @brief Rozdělané čtení i zápis druhého disku pokračují ze snapshotu tam, kde byly. */
void test_transfers_continue(void)
{
    insert(0, s_a);
    insert(1, s_b);
    command(0, 5, 2, IDE8_CMD_SECTOR_READ);
    expect_data(0x11, 5, 0, 300);
    command(1, 3, 1, IDE8_CMD_SECTOR_WRITE);
    feed(0x5A, 200);
    GBytes *snap = save();

    feed(0xA5, 312); /* dokončí zápis jinak */
    command(0, 0, 1, IDE8_CMD_SECTOR_READ);
    expect_data(0x11, 0, 0, 512);

    load(snap);
    assert_notice(NULL);
    TEST_ASSERT_EQUAL_INT(IDE8_DRIVE_SLAVE, g_ide8.selected);
    feed(0x5A, 312);
    assert_sector(s_b, 3, 0, 0x5A);
    ide8_write_byte(IDE8_ADDR_HEAD, 0xE0);
    expect_data(0x11, 5, 300, 212);
    expect_data(0x11, 6, 0, 512);
    TEST_ASSERT_EQUAL_HEX8(IDE8_STS_READY, ide8_read_byte(IDE8_ADDR_STATUS));
    g_bytes_unref(snap);
}

/** @brief Vložený je jiný obraz: disk se odpojí, ohlásí, v INI zůstane a soubor je beze změny. */
void test_other_image_disconnects(void)
{
    insert(0, s_a);
    command(0, 3, 1, IDE8_CMD_SECTOR_WRITE);
    feed(0x5A, 200);
    GBytes *snap = save();
    insert(0, s_b);

    load(snap);
    assert_notice("IDE8 HDD0: a.img (b.img was disconnected)");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_shown, "You can connect the disconnected devices or disks again in HW & Devices."), s_shown);
    TEST_ASSERT_EQUAL_INT(IDE8_STATE_DISCONNECTED, MASTER->connected);
    TEST_ASSERT_NULL(MASTER->fp);
    TEST_ASSERT_EQUAL_UINT(1, snapshot_config_user_value("IDE8", "hdd0_connected", MASTER->connected));
    TEST_ASSERT_EQUAL_INT(IDE8_CMD_NONE, MASTER->cmd);
    feed(0x5A, 600);
    TEST_ASSERT_EQUAL_HEX8(0, MASTER->status & IDE8_STS_DRQ);
    assert_sector(s_b, 3, 0x92, -1);

    /* vložení správného obrazu a nové načtení pokračuje v zápisu */
    insert(0, s_a);
    load(snap);
    assert_notice(NULL);
    feed(0x5A, 312);
    assert_sector(s_a, 3, 0, 0x5A);
    g_bytes_unref(snap);
}

/** @brief Tentýž soubor zapsaný jinou cestou je stejný disk. */
void test_same_file_other_path(void)
{
    insert(0, s_a);
    GBytes *snap = save();
    char *other = g_build_filename(s_dir, ".", "a.img", NULL);
    insert(0, other);
    load(snap);
    assert_notice(NULL);
    TEST_ASSERT_EQUAL_INT(IDE8_STATE_CONNECTED, MASTER->connected);
    g_free(other);
    g_bytes_unref(snap);
}

/** @brief Rozdíl v připojení: disk navíc se odpojí, chybějící zůstane odpojený; obojí se ohlásí. */
void test_connection_differs(void)
{
    /* odpojený disk bez cesty v INI je platný stav */
    g_free(SLAVE->filepath);
    SLAVE->filepath = g_strdup("");
    GBytes *empty = save();
    insert(0, s_a);
    GBytes *with_a = save();

    load(empty);
    assert_notice("IDE8 HDD0: empty (a.img was disconnected)");
    TEST_ASSERT_EQUAL_INT(IDE8_STATE_DISCONNECTED, MASTER->connected);
    TEST_ASSERT_EQUAL_UINT(1, snapshot_config_user_value("IDE8", "hdd0_connected", MASTER->connected));

    load(with_a);
    assert_notice("IDE8 HDD0: a.img (now: empty)");
    TEST_ASSERT_EQUAL_INT(IDE8_STATE_DISCONNECTED, MASTER->connected);
    TEST_ASSERT_EQUAL_UINT(1, snapshot_config_user_value("IDE8", "hdd0_connected", MASTER->connected));
    g_bytes_unref(empty);
    g_bytes_unref(with_a);
}

/** @brief Startovní snapshot záznamu má disk připravený v jiném souboru: nic se neodpojí. */
void test_replay_ignores_path(void)
{
    insert(0, s_a);
    command(0, 3, 1, IDE8_CMD_SECTOR_WRITE);
    feed(0x5A, 200);
    GBytes *snap = save();
    insert(0, s_b);
    snapshot_media_set_replay_load(true);
    load(snap);
    feed(0x5A, 312);
    assert_sector(s_b, 3, 0, 0x5A);
    g_bytes_unref(snap);
}

/** @brief Rozdělaný zápis nepokračuje na disk, který je teď jen pro čtení. */
void test_readonly_cancels_write(void)
{
    insert(0, s_a);
    command(0, 3, 1, IDE8_CMD_SECTOR_WRITE);
    feed(0x5A, 200);
    GBytes *snap = save();
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_reopen_image(MASTER, IDE8_OPEN_READONLY));
    load(snap);
    TEST_ASSERT_EQUAL_INT(IDE8_CMD_NONE, MASTER->cmd);
    feed(0x5A, 312);
    assert_sector(s_a, 3, 0x11, -1);
    g_bytes_unref(snap);
}

/** @brief Stavy, které uložila verze 2.0.8, se přijmou a převedou. */
void test_states_of_208(void)
{
    insert(0, s_a);
    command(0, 5, 3, IDE8_CMD_SECTOR_READ);
    GBytes *snap = save();
    static const struct {
        const char *edits[11];
        int cmd, count;
    } k[] = {
        { { "cmd", "32", "sector_count", "-1" }, IDE8_CMD_SECTOR_READ, 255 },
        { { "cmd", "32", "sector_count", "0" }, IDE8_CMD_SECTOR_READ, 0 },
        { { "cmd", "32", "sector_count", "-300" }, IDE8_CMD_SECTOR_READ, 0 },
        { { "cmd", "48", "sector_count", "0" }, IDE8_CMD_SECTOR_WRITE, 256 },
        { { "cmd", "48", "sector_count", "-2" }, IDE8_CMD_SECTOR_WRITE, 254 },
        /* zápis 256 sektorů už je celý, další data program neposílá na disk */
        { { "cmd", "48", "sector_count", "-256" }, IDE8_CMD_NONE, 0 },
        { { "cmd", "48", "sector_count", "-300" }, IDE8_CMD_NONE, 0 },
        /* po konci přenosu zůstal index za bufferem */
        { { "cmd", "0", "data_pos", "512", "sector_count", "0", "status", "0x40" }, IDE8_CMD_NONE, 0 },
        { { "cmd", "239", "data_pos", "513", "sector_count", "-256", "status", "0x40" }, IDE8_CMD_SET_FEATURES, 0 },
        /* WRITE s neplatnou adresou CHS zůstal jako zápis bez žádosti o data */
        { { "cmd", "48", "data_pos", "512", "sector_count", "1", "status", "0x41" }, IDE8_CMD_NONE, 1 },
        { { "cmd", "48", "data_pos", "8", "sector_count", "1", "status", "0x40" }, IDE8_CMD_NONE, 1 },
        /* nikdy nepřipojený disk nemá geometrii */
        { { "geo_c", "0", "geo_h", "0", "geo_s", "0" }, IDE8_CMD_SECTOR_READ, 2 },
    };
    for (size_t i = 0; i < G_N_ELEMENTS(k); i++) {
        GBytes *old = craft(snap, k[i].edits, 2 * IDE8_SECTOR_SIZE);
        load(old);
        char *what = g_strdup_printf("case %u", (unsigned)i);
        TEST_ASSERT_EQUAL_INT_MESSAGE(IDE8_STATE_CONNECTED, MASTER->connected, what);
        TEST_ASSERT_EQUAL_INT_MESSAGE(k[i].cmd, MASTER->cmd, what);
        TEST_ASSERT_EQUAL_INT_MESSAGE(k[i].count, MASTER->sector_count, what);
        feed(0x5A, 2);
        ide8_read_byte(IDE8_ADDR_DATA);
        g_free(what);
        g_bytes_unref(old);
    }
    g_bytes_unref(snap);
}

/** @brief Neplatná hodnota: z řadiče se nepřevezme nic, disky se odpojí a nic nespadne. */
void test_invalid_state_is_rejected(void)
{
    static const char *const k_bad[][3] = {
        { "selected", "2" }, { "selected", "-1" }, { "selected", NULL }, { "regHEAD", "0x10" },
        { "data_pos", "-1" }, { "data_pos", "514" }, { "data_pos", "100000" },
        { "sector_count", "257" }, { "cmd", "33" }, { "addressing", "2" }, { "busmode", "-1" }, { "connected", "2" },
        { "geo_h", "17" }, { "geo_s", "256" }, { "geo_c", "65536" }, { "status", NULL }, { "block", NULL },
        { "filepath", NULL }, { "drive_1", NULL },
    };
    insert(0, s_a);
    insert(1, s_b);
    command(0, 5, 2, IDE8_CMD_SECTOR_READ);
    GBytes *snap = save();
    for (size_t i = 0; i < G_N_ELEMENTS(k_bad) + 2; i++) {
        insert(0, s_a);
        insert(1, s_b);
        ide8_write_byte(IDE8_ADDR_SECTOR, 0x77);
        const bool cache = i >= G_N_ELEMENTS(k_bad);
        GBytes *bad = cache ? craft(snap, NULL, i == G_N_ELEMENTS(k_bad) ? -1 : 100)
                            : craft(snap, k_bad[i], 2 * IDE8_SECTOR_SIZE);
        const char *what = cache ? "cache entry" : k_bad[i][0];
        load(bad);
        TEST_ASSERT_EQUAL_INT_MESSAGE(IDE8_STATE_DISCONNECTED, MASTER->connected, what);
        TEST_ASSERT_EQUAL_INT_MESSAGE(IDE8_STATE_DISCONNECTED, SLAVE->connected, what);
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x77, g_ide8.regSECTOR, what);
        TEST_ASSERT_EQUAL_INT_MESSAGE(IDE8_DRIVE_SLAVE, g_ide8.selected, what);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(1, snapshot_config_user_value("IDE8", "hdd0_connected", MASTER->connected), what);
        TEST_ASSERT_NOT_NULL_MESSAGE(snapshot_media_get_notice(NULL), what);
        g_bytes_unref(bad);
    }
    g_bytes_unref(snap);
}


int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_dir = mztest_tmpdir_make("snap_ide8_XXXXXX");
    if (!s_dir) return 1;
    char *saved[2] = { g_strdup(MASTER->filepath), g_strdup(SLAVE->filepath) };
    UNITY_BEGIN();
    RUN_TEST(test_transfers_continue);
    RUN_TEST(test_other_image_disconnects);
    RUN_TEST(test_same_file_other_path);
    RUN_TEST(test_connection_differs);
    RUN_TEST(test_replay_ignores_path);
    RUN_TEST(test_readonly_cancels_write);
    RUN_TEST(test_states_of_208);
    RUN_TEST(test_invalid_state_is_rejected);
    const int failures = UNITY_END();
    for (int i = 0; i < 2; i++) {
        g_free(g_ide8.drive[i].filepath);
        g_ide8.drive[i].filepath = saved[i];
    }
    mztest_teardown();
    return mztest_tmpdir_finish(failures);
}
