/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_replay_gide.c
 * @brief Testy karty GIDE v záznamu vstupů (formát `.mzr` verze 3, replay_media.c, replay.c).
 *
 * Verze formátu podle připojení karty, obrazy v limitu i nad ním, přehrání nad dočasnou
 * kopií (i s kartou v INI odpojenou), restart při návratu v záznamu, disky chráněné proti
 * zápisu po každém konci přehrávání a disky beze změny, když přehrávání nezačne.
 *
 * Hlavní smyčku simuluje test: program() udělá práci jednoho snímku přes obsluhu portů
 * a next_frame() snímek ukončí. Výsledky čtení z disku jdou do RAM a otisk se porovnává
 * v každém snímku, takže přehrání nad jiným obsahem skončí rozjetím.
 *
 * Všechny soubory leží v dočasném adresáři testu, karta má vlastní dočasné INI.
 */

#include "mztest.h"
#include "mztest_tmpdir.h"

#include <string.h>
#include <unistd.h>
#include <mz.h>
#include <mz_strm.h>
#include <mz_zip.h>
#include <mz_zip_rw.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "cfgmain.h"
#include "emulator/emulator.h"
#include "emulator/machine_hash.h"
#include "emulator/media_writes.h"
#include "emulator/replay.h"
#include "emulator/replay_format.h"
#include "emulator/replay_media.h"
#include "hw-generic/cmt/cmt.h"
#include "hw-generic/cmt/cmt_tmz.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/gdg/gdg.h"
#include "hw-generic/gide/gide.h"
#include "hw-generic/ide8/ide8.h"
#include "hw-generic/memory/memory.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/romdisk/romdisk.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/memory_driver.h"
#include "mzarch/mzarch.h"
#include "mzarch/mz800/mz800_iorq.h"
#include "snapshot/snapshot_io.h"
#include "snapshot/snapshot_mgr.h"

/** @brief Délka nejmenšího obrazu disku (1008 sektorů). */
#define IMG_LEN 516096u
/** @brief Délka velkého obrazu (2 MiB). */
#define BIG_LEN 2097152u
/** @brief Hodnota ducha sběrnice v testech. */
#define GHOST 0x5Au
/** @brief Počet snímků testovacího záznamu (program() má práci pro každý). */
#define FRAMES 5u
/** @brief Adresa v RAM, kam program ukládá přečtené sektory. */
#define RAM_BUF 0x5000u
/** @brief Dovětek výsledku o discích chráněných do resetu. */
#define PROTECTED "; the disks are write-protected until you reset the machine"
/** @brief Část zprávy o kartě GIDE odpojené záznamem. */
#define CARD_GONE "; the replay disconnected the GIDE card, connect it again in the GIDE (experimental) menu"

/** @brief Dočasný adresář testu (vlastní ho registr mztest_tmpdir). */
static const char *s_dir;
/** @brief Původní kořen konfigurace, vrací ho tearDown(). */
static struct st_CFGROOT *s_saved_root;
/** @brief Dočasný kořen konfigurace karty (NULL = není). */
static struct st_CFGROOT *s_tmp_root;
/** @brief Cesta dočasného INI. */
static char *s_ini;
/** @brief Původní cfg_dir aplikace. */
static char *s_saved_cfg_dir;
/** @brief Obrazy disků různého obsahu: A a B nejmenší, BIG 2 MiB. */
static char *s_a, *s_b, *s_big;
/** @brief Cesta záznamu. */
static char *s_mzr;
/** @brief Základna portů, se kterou pracuje program(). */
static unsigned s_base;
/** @brief Disk, na který program() zapisuje; ze sektoru 3 čte z obou. */
static int s_wr;


/* ------------------------------------------------------------------ */
/* Pomocné funkce: soubory a konfigurace                               */
/* ------------------------------------------------------------------ */

/**
 * @brief Založí soubor s proměnným obsahem.
 * @param name Jméno v dočasném adresáři.
 * @param len  Délka.
 * @param seed Odlišení obsahu.
 * @return Cesta (uvolní volající přes g_free()).
 */
static char *make_file(const char *name, size_t len, uint8_t seed)
{
    char *path = g_build_filename(s_dir, name, NULL);
    uint8_t *data = g_malloc(len);
    for (size_t i = 0; i < len; i++) data[i] = (uint8_t)(seed + i * 3u + (i >> 8) * 7u);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *)data, (gssize)len, NULL));
    g_free(data);
    return path;
}

/**
 * @brief SHA-256 souboru.
 * @param path Soubor.
 * @param out  Výstup, REPLAY_HASH_HEX_LEN + 1 B.
 */
static void file_sha(const char *path, char *out)
{
    char *data = NULL;
    gsize n = 0;
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, &n, NULL), path);
    replay_sha256_hex((const uint8_t *)data, n, out);
    g_free(data);
}

/**
 * @brief Ověří, že se soubor od daného otisku nezměnil.
 * @param path Soubor.
 * @param want Otisk z file_sha().
 */
static void assert_file_sha(const char *path, const char *want)
{
    char now[REPLAY_HASH_HEX_LEN + 1];
    file_sha(path, now);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(want, now, path);
}

/**
 * @brief Uloží konfiguraci karty a vrátí text INI.
 * @return Text (uvolní volající přes g_free()).
 */
static char *ini_text(void)
{
    char *txt = NULL;
    cfgroot_save(g_cfgmain);
    TEST_ASSERT_TRUE(g_file_get_contents(s_ini, &txt, NULL, NULL));
    return txt;
}

/**
 * @brief Ověří, že uložené INI má přesně daný text.
 * @param want Text z ini_text().
 */
static void assert_ini_same(const char *want)
{
    char *now = ini_text();
    TEST_ASSERT_EQUAL_STRING(want, now);
    g_free(now);
}

/** @brief Spustí kartu nad čerstvým prázdným dočasným INI (jako start emulátoru). */
static void fresh_card(void)
{
    gide_exit();
    if (s_tmp_root) cfgroot_destroy(s_tmp_root);
    g_remove(s_ini);
    s_tmp_root = cfgroot_new(s_ini);
    g_cfgmain = s_tmp_root;
    gide_init();
}

/**
 * @brief Vloží obraz jako uživatel.
 * @param unit Disk.
 * @param path Obraz.
 * @param ro   Volba Read-only.
 */
static void insert(int unit, const char *path, bool ro)
{
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(unit, ro));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(unit, path));
}

/** @brief Čerstvé obrazy a INI, karta odpojená na základně 80h, limit médií výchozí. */
void setUp(void)
{
    s_saved_root = g_cfgmain;
    s_ini = g_build_filename(s_dir, "gide.ini", NULL);
    s_mzr = g_build_filename(s_dir, "card.mzr", NULL);
    s_a = make_file("a.img", IMG_LEN, 0x11);
    s_b = make_file("b.img", IMG_LEN, 0x92);
    s_big = make_file("big.img", BIG_LEN, 0x47);
    s_saved_cfg_dir = g_sdlapp->paths->cfg_dir;
    g_sdlapp->paths->cfg_dir = g_strdup(s_dir);
    g_emulator.paused = true;
    s_base = GIDE_BASE_DEFAULT;
    s_wr = 0;
    fresh_card();
}

/** @brief Ukončí záznam i přehrávání, zavře disky a vrátí původní konfiguraci. */
void tearDown(void)
{
    g_emulator.paused = true;
    if (replay_is_active()) {
        replay_request_stop();
        replay_on_paused();
    }
    replay_media_test_set_embed_limit(0);
    gide_exit();
    g_cfgmain = s_saved_root;
    cfgroot_destroy(s_tmp_root);
    s_tmp_root = NULL;
    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = s_saved_cfg_dir;
    g_free(s_ini);
    g_free(s_mzr);
    g_free(s_a);
    g_free(s_b);
    g_free(s_big);
}


/* ------------------------------------------------------------------ */
/* Pomocné funkce: program a snímky                                    */
/* ------------------------------------------------------------------ */

/**
 * @brief OUT na registr karty přes obsluhu portů.
 * @param off Offset od základny.
 * @param v   Bajt.
 */
static void out(unsigned off, uint8_t v)
{
    port_write_cb(NULL, (uint16_t)(s_base + off), v, NULL);
}

/**
 * @brief IN z registru karty přes obsluhu portů; duch sběrnice je GHOST.
 * @param off Offset od základny.
 * @return Přečtený bajt.
 */
static uint8_t in(unsigned off)
{
    g_mzarch_main.regDBUS_latch = GHOST;
    return port_read_cb(NULL, (uint16_t)(s_base + off), NULL);
}

/**
 * @brief Vybere disk a vyšle příkaz nad jedním sektorem (LBA).
 * @param unit Disk.
 * @param lba  Sektor do 255.
 * @param cmd  Příkaz ATA (20h čtení, 30h zápis).
 */
static void command(int unit, uint8_t lba, uint8_t cmd)
{
    out(14, (uint8_t)(0xE0 | (unit << 4)));
    out(10, 1);
    out(11, lba);
    out(12, 0);
    out(13, 0);
    out(15, cmd);
}

/**
 * @brief Přečte sektor do RAM.
 * @param unit Disk.
 * @param lba  Sektor.
 * @param addr Cílová adresa.
 */
static void read_sector(int unit, uint8_t lba, unsigned addr)
{
    command(unit, lba, 0x20);
    for (unsigned i = 0; i < GIDE_SECTOR_SIZE; i++) g_memory.RAM[addr + i] = in(8);
}

/**
 * @brief Zapíše bajty na datový port.
 * @param n Počet.
 * @param v Bajt.
 */
static void feed(int n, uint8_t v)
{
    for (int i = 0; i < n; i++) out(8, v);
}

/**
 * @brief Práce programu v jednom snímku; druhý zápis je rozdělený mezi snímky 3 a 4.
 * @param frame Snímek 1 až FRAMES.
 */
static void program(uint32_t frame)
{
    switch (frame) {
    case 1:
        read_sector(0, 3, RAM_BUF);
        read_sector(1, 3, RAM_BUF + 512);
        break;
    case 2:
        command(s_wr, 7, 0x30);
        feed(512, 0xC1);
        break;
    case 3:
        command(s_wr, 8, 0x30);
        feed(101, 0xC2);
        break;
    case 4:
        feed(411, 0xC3);
        break;
    default:
        read_sector(s_wr, 7, RAM_BUF + 1024);
        read_sector(s_wr, 8, RAM_BUF + 1536);
        break;
    }
}

/** @brief Konec snímku v simulované hlavní smyčce. */
static void next_frame(void)
{
    g_gdg.total_elapsed.screens++;
    replay_on_frame_boundary();
}

/**
 * @brief Běh programu po snímcích.
 * @param from První snímek.
 * @param to   Poslední snímek.
 */
static void run(uint32_t from, uint32_t to)
{
    for (uint32_t f = from; f <= to; f++) {
        program(f);
        next_frame();
    }
}

/**
 * @brief Médium záznamu, které v něm musí být.
 * @param d    Záznam (vlastník média).
 * @param slot Slot.
 * @return Médium.
 */
static const st_REPLAY_MEDIA *media(const st_REPLAY_DATA *d, const char *slot)
{
    const st_REPLAY_MEDIA *m = replay_data_find_media(d, slot);
    TEST_ASSERT_NOT_NULL_MESSAGE(m, slot);
    return m;
}

/**
 * @brief Varování záznamu o kartě GIDE; jiná (výchozí stroj má kartu Unicard) přeskočí.
 * @param d Záznam (vlastník textu).
 * @return První varování, NULL = žádné.
 */
static const char *gide_warning(const st_REPLAY_DATA *d)
{
    for (guint i = 0; i < d->warnings->len; i++) {
        const char *w = g_ptr_array_index(d->warnings, i);
        if (strstr(w, "gide.") || strstr(w, "GIDE")) return w;
    }
    return NULL;
}

/** @brief Vrátí stav záznamu a přehrávání. */
static st_REPLAY_STATUS status(void)
{
    st_REPLAY_STATUS st;
    replay_get_status(&st);
    return st;
}

/**
 * @brief Požádá o záznam s otiskem v každém snímku a vyřídí ho v pauze.
 * @return Stav po startu.
 */
static st_REPLAY_STATUS record_start(void)
{
    const st_REPLAY_CKPT_CFG cfg = { 2, 64 };
    memset(&g_memory.RAM[RAM_BUF], 0, 2048);
    replay_request_record_ex(s_mzr, 1, "card", &cfg);
    replay_on_paused();
    return status();
}

/**
 * @brief Pořídí záznam celého programu.
 * @return Přečtený záznam (uvolní volající přes replay_data_free()).
 */
static st_REPLAY_DATA *record(void)
{
    st_REPLAY_STATUS st = record_start();
    TEST_ASSERT_TRUE_MESSAGE(st.request_ok, st.request_message);
    run(1, FRAMES);
    replay_request_stop();
    replay_on_paused();
    st = status();
    TEST_ASSERT_EQUAL_INT_MESSAGE(REPLAY_OUTCOME_RECORDED, st.outcome, st.outcome_message);
    char *err = NULL;
    st_REPLAY_DATA *d = replay_data_read(s_mzr, &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(d, err ? err : "");
    return d;
}

/**
 * @brief Požádá o přehrání s_mzr (zůstane v pauze na snímku 0).
 * @return Stav po startu.
 */
static st_REPLAY_STATUS play_start(void)
{
    const st_REPLAY_CKPT_CFG cfg = { 2, 64 };
    replay_request_play_ex(s_mzr, true, &cfg);
    replay_on_paused();
    return status();
}

/** @brief Spustí přehrání s_mzr, které musí začít. */
static void play(void)
{
    st_REPLAY_STATUS st = play_start();
    TEST_ASSERT_TRUE_MESSAGE(st.request_ok, st.request_message);
    TEST_ASSERT_EQUAL_INT(REPLAY_MODE_PLAYING, st.mode);
}

/**
 * @brief Ověří výsledek přehrávání.
 * @param want Očekávaný výsledek.
 * @param text Část zprávy, NULL = neověřovat.
 */
static void assert_outcome(en_REPLAY_OUTCOME want, const char *text)
{
    st_REPLAY_STATUS st = status();
    TEST_ASSERT_EQUAL_INT_MESSAGE(want, st.outcome, st.outcome_message);
    TEST_ASSERT_EQUAL_INT(REPLAY_MODE_OFF, st.mode);
    if (text) TEST_ASSERT_NOT_NULL_MESSAGE(strstr(st.outcome_message, text), st.outcome_message);
}

/**
 * @brief Ověří výsledek přehrávání i to, co po něm zůstalo: stav a zpráva musí souhlasit.
 * @param want      Očekávaný výsledek.
 * @param protected Mají být disky chráněné proti zápisu?
 * @param card_off  Má být karta odpojená záznamem?
 */
static void assert_end(en_REPLAY_OUTCOME want, bool protected, bool card_off)
{
    assert_outcome(want, NULL);
    st_REPLAY_STATUS st = status();
    TEST_ASSERT_EQUAL_MESSAGE(protected, st.leftover.media_protected, st.outcome_message);
    TEST_ASSERT_EQUAL_MESSAGE(card_off, st.leftover.gide_card_off, st.outcome_message);
    TEST_ASSERT_EQUAL_MESSAGE(protected, strstr(st.outcome_message, PROTECTED) != NULL, st.outcome_message);
    TEST_ASSERT_EQUAL_MESSAGE(card_off, strstr(st.outcome_message, CARD_GONE) != NULL, st.outcome_message);
}

/**
 * @brief Přejde v přehrávání na snímek a dohraje k němu.
 * @param frame Cílový snímek.
 */
static void seek(uint32_t frame)
{
    replay_request_seek(frame);
    replay_on_paused();
    st_REPLAY_STATUS st = status();
    TEST_ASSERT_TRUE_MESSAGE(st.request_ok, st.request_message);
    while (!g_emulator.paused) {
        program(replay_current_frame() + 1);
        next_frame();
    }
    TEST_ASSERT_EQUAL_UINT32(frame, replay_current_frame());
}

/**
 * @brief Přepíše s_mzr upraveným záznamem.
 * @param d Záznam; uvolní se.
 */
static void rewrite(st_REPLAY_DATA *d)
{
    char *err = NULL;
    TEST_ASSERT_TRUE_MESSAGE(replay_data_write(d, s_mzr, &err), err ? err : "");
    replay_data_free(d);
}

/** @brief Stav karty, stroje, INI a obrazů uživatele, který odmítnutý start nesmí změnit. */
typedef struct st_UNTOUCHED {
    st_GIDE gide;                        /**< Karta včetně otevřených souborů. */
    char hash[65];                       /**< Otisk stroje. */
    char *ini;                           /**< Text INI. */
    char sha_a[REPLAY_HASH_HEX_LEN + 1]; /**< Otisk obrazu A. */
    char sha_b[REPLAY_HASH_HEX_LEN + 1]; /**< Otisk obrazu B. */
} st_UNTOUCHED;

/**
 * @brief Otisk celého stroje.
 * @param out Výstup 65 B.
 */
static void machine_total(char out[65])
{
    st_MACHINE_HASH *h = g_new0(st_MACHINE_HASH, 1);
    g_mzarch_main.regDBUS_latch = GHOST;
    machine_hash_compute(MACHINE_HASH_ALL_PARTS, 0, h);
    g_strlcpy(out, h->total, 65);
    g_free(h);
}

/**
 * @brief Zapamatuje stav před odmítnutým startem.
 * @return Stav; text INI uvolní assert_untouched().
 */
static st_UNTOUCHED take_untouched(void)
{
    st_UNTOUCHED u;
    u.ini = ini_text();
    machine_total(u.hash);
    file_sha(s_a, u.sha_a);
    file_sha(s_b, u.sha_b);
    u.gide = g_gide;
    return u;
}

/**
 * @brief Ověří, že se od take_untouched() nic nezměnilo, a uvolní text INI.
 * @param u Zapamatovaný stav.
 */
static void assert_untouched(st_UNTOUCHED *u)
{
    char hash[65];
    TEST_ASSERT_TRUE_MESSAGE(memcmp(&u->gide, &g_gide, sizeof(g_gide)) == 0, "the card or its open disks changed");
    machine_total(hash);
    TEST_ASSERT_EQUAL_STRING(u->hash, hash);
    assert_ini_same(u->ini);
    assert_file_sha(s_a, u->sha_a);
    assert_file_sha(s_b, u->sha_b);
    g_free(u->ini);
}

/**
 * @brief Ověří disky karty po přehrávání: vrácené obrazy uživatele, zápis programu nikam
 *        nejde a INI se nezměnilo.
 * @param ini   Text INI před přehráváním.
 * @param disk0 Očekávaný obraz disku 0, NULL = žádný.
 * @param disk1 Očekávaný obraz disku 1, NULL = žádný.
 */
static void assert_returned(const char *ini, const char *disk0, const char *disk1)
{
    const char *want[GIDE_UNITS] = { disk0, disk1 };
    char a[REPLAY_HASH_HEX_LEN + 1], b[REPLAY_HASH_HEX_LEN + 1];
    file_sha(s_a, a);
    file_sha(s_b, b);
    for (int u = 0; u < GIDE_UNITS; u++) {
        TEST_ASSERT_EQUAL_STRING(want[u], gide_drive_open_path(u));
        TEST_ASSERT_FALSE(g_gide.drive[u].temp);
        TEST_ASSERT_EQUAL(want[u] != NULL, gide_drive_is_readonly(u));
        command(u, 9, 0x30);
        feed(512, 0xEE);
    }
    assert_file_sha(s_a, a);
    assert_file_sha(s_b, b);
    assert_ini_same(ini);
}


/* ------------------------------------------------------------------ */
/* Verze formátu                                                       */
/* ------------------------------------------------------------------ */

/**
 * @brief Pořídí záznam, ověří jeho verzi a média karty a ROM disku a přehraje ho.
 * @param version Očekávaná verze formátu.
 * @param gide0   Má mít záznam obraz disku 0?
 * @param romdisk Má mít záznam ROM disk?
 */
static void check_version(unsigned version, bool gide0, bool romdisk)
{
    st_REPLAY_DATA *d = record();
    TEST_ASSERT_EQUAL_UINT32(version, d->format_version);
    TEST_ASSERT_EQUAL_INT(version == 3, d->gide_connected);
    TEST_ASSERT_EQUAL_INT(gide0, replay_data_find_media(d, "gide.0") != NULL);
    TEST_ASSERT_NULL(replay_data_find_media(d, "gide.1"));
    TEST_ASSERT_EQUAL_INT(romdisk, replay_data_find_media(d, REPLAY_MEDIA_ROMDISK_SLOT) != NULL);
    replay_data_free(d);
    play();
    run(1, FRAMES);
    assert_outcome(REPLAY_OUTCOME_ENDED, NULL);
}

/** @brief Verze: bez karty 1, ROM disk 2, karta 3 (i bez disků, s ROM diskem i bez něj). */
static void test_version_matrix(void)
{
    char *rom = make_file("rd.rom", 300, 5);

    /* cesta v INI odpojené karty do záznamu nepatří */
    insert(0, s_a, false);
    check_version(1, false, false);
    TEST_ASSERT_NULL_MESSAGE(strstr(status().outcome_message, "GIDE"), status().outcome_message);

    TEST_ASSERT_EQUAL_INT(0, romdisk_set_file(rom));
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_state(ROMDISK_STATE_CONNECTED));
    check_version(2, false, true);

    gide_drive_eject(0);
    gide_set_connected(true);
    check_version(3, false, true);
    insert(0, s_a, false);
    check_version(3, true, true);

    romdisk_set_state(ROMDISK_STATE_DISCONNECTED);
    romdisk_set_file(NULL);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0));
    check_version(3, true, false);
    gide_drive_eject(0);
    check_version(3, false, false);
    g_free(rom);
}

/**
 * @brief Přehraje s_mzr, které se musí odmítnout bez jakékoli změny.
 * @param text Část chyby.
 */
static void expect_refused(const char *text)
{
    st_UNTOUCHED u = take_untouched();
    st_REPLAY_STATUS st = play_start();
    TEST_ASSERT_FALSE(st.request_ok);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(st.request_message, text), st.request_message);
    TEST_ASSERT_EQUAL_INT(REPLAY_MODE_OFF, st.mode);
    TEST_ASSERT_NULL_MESSAGE(strstr(st.request_message, PROTECTED), "nothing changed");
    assert_untouched(&u);
}

/** @brief Startovní snapshot, který nesedí s verzí nebo nejde otevřít: odmítnuto, nic se nezmění. */
static void test_snapshot_mismatch(void)
{
    st_REPLAY_DATA *without = record();
    gide_set_connected(true);
    st_REPLAY_DATA *with = record();
    uint8_t *snap = with->start_snapshot;
    size_t size = with->start_snapshot_size;
    with->start_snapshot = without->start_snapshot;
    with->start_snapshot_size = without->start_snapshot_size;
    without->start_snapshot = snap;
    without->start_snapshot_size = size;

    insert(0, s_a, false);
    insert(1, s_b, false);
    command(0, 5, 0x30);
    feed(33, 0xAB);
    rewrite(with);
    expect_refused("format version 3 needs a start snapshot with the GIDE card");
    rewrite(without);
    expect_refused("format version 1 must not have a start snapshot with the GIDE card");

    st_REPLAY_DATA *bad = replay_data_read(s_mzr, NULL);
    TEST_ASSERT_NOT_NULL(bad);
    g_free(bad->start_snapshot);
    bad->start_snapshot = g_memdup2("garbage", 7);
    bad->start_snapshot_size = 7;
    rewrite(bad);
    expect_refused("cannot read the start snapshot");
}


/* ------------------------------------------------------------------ */
/* Přehrání nad kopií                                                  */
/* ------------------------------------------------------------------ */

/** @brief Vložené obrazy: přehrání pracuje s kopií, originály zůstanou a kopie zmizí. */
static void test_embed_and_restore(void)
{
    char a0[REPLAY_HASH_HEX_LEN + 1], a1[REPLAY_HASH_HEX_LEN + 1], b0[REPLAY_HASH_HEX_LEN + 1];
    file_sha(s_a, a0);
    file_sha(s_b, b0);
    gide_set_connected(true);
    insert(0, s_a, false);
    insert(1, s_b, true);
    st_REPLAY_DATA *d = record();
    const st_REPLAY_MEDIA *m = media(d, "gide.0");
    TEST_ASSERT_NOT_NULL(m->data);
    TEST_ASSERT_EQUAL_UINT64(IMG_LEN, m->size);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(a0, m->sha256, "content at the start of the recording");
    TEST_ASSERT_EQUAL_STRING(s_a, m->name);
    TEST_ASSERT_FALSE(m->readonly);
    m = media(d, "gide.1");
    TEST_ASSERT_NOT_NULL(m->data);
    TEST_ASSERT_EQUAL_STRING(b0, m->sha256);
    TEST_ASSERT_TRUE(m->readonly);
    TEST_ASSERT_NULL(gide_warning(d));
    replay_data_free(d);
    file_sha(s_a, a1);
    TEST_ASSERT_TRUE_MESSAGE(strcmp(a0, a1) != 0, "the recorded program wrote to the disk");

    char *ini = ini_text();
    play();
    char *tmp = g_strdup(gide_drive_open_path(0));
    TEST_ASSERT_NOT_NULL(tmp);
    TEST_ASSERT_TRUE(g_gide.drive[0].temp);
    TEST_ASSERT_TRUE(g_gide.drive[1].temp);
    TEST_ASSERT_TRUE(strcmp(tmp, s_a) != 0);
    TEST_ASSERT_FALSE(gide_drive_is_readonly(0));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(1));
    assert_file_sha(tmp, a0);
    run(1, FRAMES - 1);
    assert_file_sha(tmp, a1);
    run(FRAMES, FRAMES);
    assert_end(REPLAY_OUTCOME_ENDED, true, false);

    char *dir = g_path_get_dirname(tmp);
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(tmp, G_FILE_TEST_EXISTS), "the copy is deleted");
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(dir, G_FILE_TEST_EXISTS), "nothing is left on the disk");
    assert_file_sha(s_a, a1);
    assert_file_sha(s_b, b0);
    assert_returned(ini, s_a, s_b);
    /* nové vložení ochranu ruší */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0));
    TEST_ASSERT_EQUAL_STRING(s_a, gide_drive_open_path(0));
    TEST_ASSERT_FALSE(gide_drive_is_readonly(0));
    g_free(dir);
    g_free(tmp);
    g_free(ini);
}

/**
 * @brief Karta v INI odpojená, záznam s kartou na jiné základně: kopie vydrží připojení
 *        snapshotem i restart, po konci je karta bez disků a INI beze změny.
 */
static void test_card_disconnected_in_ini(void)
{
    s_base = 0x90;
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x90));
    gide_set_connected(true);
    insert(0, s_a, false);
    replay_data_free(record());

    fresh_card();
    insert(0, s_b, false);
    char *ini = ini_text();
    char b0[REPLAY_HASH_HEX_LEN + 1];
    file_sha(s_b, b0);
    play();
    for (int pass = 0; pass < 2; pass++) {
        TEST_ASSERT_EQUAL_HEX(0x90, g_gide.port_match);
        TEST_ASSERT_TRUE(g_gide.drive[0].temp);
        TEST_ASSERT_EQUAL_UINT32(IMG_LEN / GIDE_SECTOR_SIZE, g_gide.card.ata.unit[0].total_sectors);
        TEST_ASSERT_NULL(gide_drive_open_path(1));
        run(1, 3);
        if (pass == 0) seek(0);
    }
    assert_ini_same(ini);
    run(4, FRAMES);
    assert_outcome(REPLAY_OUTCOME_ENDED, NULL);
    TEST_ASSERT_EQUAL_UINT(1, g_gide.connected);
    assert_returned(ini, NULL, NULL);
    assert_file_sha(s_b, b0);
    g_free(ini);
}

/** @brief Příprava médií odpojí i disk, který záznam nemá, a návrat ho znovu otevře. */
static void test_prepare_closes_extra_disk(void)
{
    gide_set_connected(true);
    st_REPLAY_DATA *d = record();
    insert(0, s_a, false);
    insert(1, s_b, true);
    char errbuf[256];
    const char *err = replay_media_prepare(d, errbuf, sizeof(errbuf));
    TEST_ASSERT_NULL_MESSAGE(err, err);
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_NULL(gide_drive_open_path(1));
    replay_media_restore();
    TEST_ASSERT_EQUAL_STRING(s_a, gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_STRING(s_b, gide_drive_open_path(1));
    TEST_ASSERT_FALSE(gide_drive_is_readonly(0));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(1));
    TEST_ASSERT_FALSE(g_gide.drive[0].temp);
    TEST_ASSERT_FALSE(g_gide.drive[1].temp);
    replay_data_free(d);
}

/**
 * @brief Návrat v záznamu přes zápis na disk: restart potřebuje obraz uživatele jako zdroj
 *        média uloženého jen otiskem a dá čisté kopie.
 */
static void test_restart_keeps_source(void)
{
    s_wr = 1;
    replay_media_test_set_embed_limit(1024 * 1024);
    gide_set_connected(true);
    insert(0, s_big, true);
    insert(1, s_a, false);
    st_REPLAY_DATA *d = record();
    TEST_ASSERT_NULL(media(d, "gide.0")->data);
    TEST_ASSERT_NOT_NULL(media(d, "gide.1")->data);
    replay_data_free(d);

    char big[REPLAY_HASH_HEX_LEN + 1], a[REPLAY_HASH_HEX_LEN + 1];
    file_sha(s_big, big);
    file_sha(s_a, a);
    char *ini = ini_text();
    play();
    run(1, 4);
    char *written = g_strdup(gide_drive_open_path(1));
    char dirty[REPLAY_HASH_HEX_LEN + 1], clean[REPLAY_HASH_HEX_LEN + 1];
    file_sha(written, dirty);
    seek(1);
    TEST_ASSERT_EQUAL_INT(REPLAY_MODE_PLAYING, status().mode);
    TEST_ASSERT_TRUE(g_gide.drive[0].temp);
    TEST_ASSERT_TRUE(g_gide.drive[1].temp);
    TEST_ASSERT_TRUE(gide_drive_is_readonly(0));
    file_sha(gide_drive_open_path(1), clean);
    TEST_ASSERT_TRUE_MESSAGE(strcmp(dirty, clean) != 0, "the restart gives a clean copy");
    run(2, FRAMES);
    assert_end(REPLAY_OUTCOME_ENDED, true, false);
    assert_returned(ini, s_big, s_a);
    assert_file_sha(s_big, big);
    assert_file_sha(s_a, a);
    g_free(written);
    g_free(ini);
}


/* ------------------------------------------------------------------ */
/* Konec přehrávání                                                    */
/* ------------------------------------------------------------------ */

/**
 * @brief Záznam s diskem A; uživatel má pak vložené zapisovatelné B a A.
 * @return Text INI před přehráváním (uvolní volající přes g_free()).
 */
static char *record_then_user_disks(void)
{
    gide_set_connected(true);
    insert(0, s_a, false);
    replay_data_free(record());
    insert(0, s_b, false);
    insert(1, s_a, false);
    return ini_text();
}

/** @brief Řádný konec, zastavení, rozjetí: disky uživatele se vrátí chráněné a výsledek to řekne. */
static void test_finish_protects(void)
{
    char *ini = record_then_user_disks();

    play();
    run(1, FRAMES);
    assert_end(REPLAY_OUTCOME_ENDED, true, false);
    assert_returned(ini, s_b, s_a);

    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0));
    play();
    run(1, 3);
    replay_request_stop();
    replay_on_paused();
    assert_end(REPLAY_OUTCOME_STOPPED, true, false);
    assert_returned(ini, s_b, s_a);

    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(1));
    play();
    program(1);
    g_memory.RAM[RAM_BUF] ^= 1;
    next_frame();
    assert_end(REPLAY_OUTCOME_DESYNC, true, false);
    assert_returned(ini, s_b, s_a);

    /* vypnutí volby Read-only ochranu zruší, i když volba už vypnutá je */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(1, false));
    TEST_ASSERT_FALSE(gide_drive_is_readonly(1));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(0));
    char sha[REPLAY_HASH_HEX_LEN + 1], now[REPLAY_HASH_HEX_LEN + 1];
    file_sha(s_a, sha);
    command(1, 9, 0x30);
    feed(512, 0xEE);
    file_sha(s_a, now);
    TEST_ASSERT_TRUE_MESSAGE(strcmp(sha, now) != 0, "the disk is writable again");
    g_free(ini);

    /* bez vložených disků není co hlásit */
    gide_drive_eject(0);
    gide_drive_eject(1);
    ini = ini_text();
    play();
    run(1, FRAMES);
    assert_end(REPLAY_OUTCOME_ENDED, false, false);
    assert_returned(ini, NULL, NULL);
    g_free(ini);
}

/**
 * @brief Chráněný disk zůstává zapisovatelem svého souboru: druhý disk s týmž souborem je jen
 *        pro čtení a zůstane i po zrušení ochrany, také s volbou Read-only od uživatele.
 */
static void test_protected_disk_keeps_writer(void)
{
    gide_set_connected(true);
    replay_data_free(record());
    for (int ro = 0; ro < 2; ro++) {
        insert(0, s_a, ro != 0);
        gide_drive_eject(1);
        play();
        run(1, FRAMES);
        assert_end(REPLAY_OUTCOME_ENDED, ro == 0, false);
        insert(1, s_a, false);
        TEST_ASSERT_EQUAL_MESSAGE(ro == 0, gide_drive_is_readonly(1), "one writer per file");
        TEST_ASSERT_EQUAL(ro == 0, g_gide.drive[1].img.in_use);
        TEST_ASSERT_FALSE(replay_media_set_protect(false));
        TEST_ASSERT_EQUAL(ro != 0, gide_drive_is_readonly(0));
        TEST_ASSERT_EQUAL(ro == 0, gide_drive_is_readonly(1));
    }
}

/** @brief Zápis sektoru rozdělaný v okamžiku zapnutí ochrany se do souboru nedostane. */
static void test_protect_stops_unfinished_write(void)
{
    char sha[REPLAY_HASH_HEX_LEN + 1];
    file_sha(s_a, sha);
    gide_set_connected(true);
    insert(0, s_a, false);
    command(0, 5, 0x30);
    feed(500, 0xAB);
    TEST_ASSERT_TRUE(replay_media_set_protect(true));
    feed(12, 0xAB);
    assert_file_sha(s_a, sha);
}

/** @brief Záznam bez karty uživateli s kartou: karta i disky jsou při přehrávání i po něm pryč, INI ne. */
static void test_recording_without_card(void)
{
    char a[REPLAY_HASH_HEX_LEN + 1];
    file_sha(s_a, a);
    replay_data_free(record());
    gide_set_connected(true);
    insert(0, s_a, false);
    char *ini = ini_text();
    play();
    for (int pass = 0; pass < 3; pass++) {
        TEST_ASSERT_EQUAL_UINT(0, g_gide.connected);
        TEST_ASSERT_NULL(gide_drive_open_path(0));
        run(1, 3);
        if (pass == 1) g_media_writes++; /* checkpointy neplatí, návrat načte startovní snapshot znovu */
        if (pass < 2) seek(0);
    }
    run(4, FRAMES);
    assert_end(REPLAY_OUTCOME_ENDED, false, true);
    assert_returned(ini, NULL, NULL);
    assert_file_sha(s_a, a);

    /* karta už odpojená je: není co hlásit */
    play();
    run(1, FRAMES);
    assert_end(REPLAY_OUTCOME_ENDED, false, false);
    g_free(ini);
}

/** @brief Kartu odpojenou záznamem ohlásí každý konec, ale jen když byla připojená a zůstala odpojená. */
static void test_card_disconnected_reported(void)
{
    s_wr = 1;
    replay_data_free(record());
    const struct {
        en_REPLAY_OUTCOME end;
        bool insert; /**< Uživatel má vložený disk. */
    } k_cases[] = { { REPLAY_OUTCOME_STOPPED, true }, { REPLAY_OUTCOME_STOPPED, false }, { REPLAY_OUTCOME_DESYNC, true } };
    for (size_t i = 0; i < G_N_ELEMENTS(k_cases); i++) {
        gide_set_connected(true);
        if (k_cases[i].insert) insert(0, s_a, false);
        else gide_drive_eject(0);
        play();
        if (k_cases[i].end == REPLAY_OUTCOME_STOPPED) {
            run(1, 3);
            replay_request_stop();
            replay_on_paused();
        } else {
            program(1);
            g_memory.RAM[RAM_BUF] ^= 1;
            next_frame();
        }
        assert_end(k_cases[i].end, false, true);
    }

    /* uživatel ji během přehrávání zase připojil: po konci připojená je */
    gide_set_connected(true);
    play();
    gide_set_connected(true);
    replay_request_stop();
    replay_on_paused();
    assert_outcome(REPLAY_OUTCOME_STOPPED, NULL);
    TEST_ASSERT_NULL_MESSAGE(strstr(status().outcome_message, CARD_GONE), status().outcome_message);

    /* záznam s kartou kartu neodpojí, odpojil ji uživatel; oznámení z minula se nepřenáší */
    gide_set_connected(true);
    gide_drive_eject(0);
    replay_data_free(record());
    play();
    gide_set_connected(false);
    replay_request_stop();
    replay_on_paused();
    assert_end(REPLAY_OUTCOME_STOPPED, false, false);
}

/**
 * @brief Neúspěšný restart: návrat médií už disk uživatele otevřel a podruhé neproběhne,
 *        disk se přesto musí ochránit.
 */
static void test_failed_restart_protects(void)
{
    s_wr = 1;
    replay_media_test_set_embed_limit(1024 * 1024);
    gide_set_connected(true);
    insert(0, s_big, true);
    insert(1, s_a, false);
    replay_data_free(record());
    char *ini = ini_text();
    play();
    run(1, 4);
    /* během přehrávání není soubor uživatele otevřený, jiný program ho může změnit */
    g_free(make_file("big.img", BIG_LEN, 0x48));
    replay_request_seek(1);
    replay_on_paused();
    TEST_ASSERT_FALSE(status().request_ok);
    assert_outcome(REPLAY_OUTCOME_ERROR, "slot gide.0: the mounted disk image differs from the recording");
    assert_end(REPLAY_OUTCOME_ERROR, true, false);
    assert_returned(ini, s_big, s_a);
    g_free(ini);
}

/**
 * @brief Přepíše snapshot s jednou nečitelnou položkou.
 * @param d        Záznam se startovním snapshotem (čtení).
 * @param broken   Položka, místo které bude text "broken".
 * @param manifest Text manifestu.
 * @param[out] size Délka výsledku.
 * @return Archiv (uvolní volající přes g_free()).
 */
static uint8_t *broken_archive(const st_REPLAY_DATA *d, const char *broken, const char *manifest, size_t *size)
{
    snapshot_io_t *src = snapshot_io_open_read_buffer(d->start_snapshot, d->start_snapshot_size);
    snapshot_io_t *io = snapshot_io_open_write_buffer(1);
    void *list = mz_zip_reader_create();
    TEST_ASSERT_NOT_NULL(src);
    TEST_ASSERT_NOT_NULL(io);
    TEST_ASSERT_NOT_NULL(list);
    TEST_ASSERT_EQUAL_INT32(MZ_OK, mz_zip_reader_open_buffer(list, d->start_snapshot, (int32_t)d->start_snapshot_size, 0));
    unsigned hits = 0;
    for (int32_t e = mz_zip_reader_goto_first_entry(list); e == MZ_OK; e = mz_zip_reader_goto_next_entry(list)) {
        mz_zip_file *info = NULL;
        uint8_t *data = NULL;
        size_t len = 0;
        TEST_ASSERT_EQUAL_INT32(MZ_OK, mz_zip_reader_entry_get_info(list, &info));
        if (strcmp(info->filename, "manifest.xml") == 0) continue;
        if (strcmp(info->filename, broken) == 0) {
            hits++;
            TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_xml(io, broken, "broken"));
            continue;
        }
        TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_bin(src, info->filename, &data, &len));
        TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_bin(io, info->filename, data, len));
        g_free(data);
    }
    mz_zip_reader_delete(&list);
    snapshot_io_close(src);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, hits, broken);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_xml(io, "manifest.xml", manifest));
    uint8_t *out_data = NULL;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_close_to_buffer(io, &out_data, size));
    return out_data;
}

/**
 * @brief Poškodí položku startovního snapshotu záznamu s_mzr, kontrolní součet zůstane platný.
 *
 * Načtení pak selže až u této položky, kdy už stroj dostal předchozí části.
 * @param entry Jméno položky.
 */
static void break_start_snapshot(const char *entry)
{
    st_REPLAY_DATA *d = replay_data_read(s_mzr, NULL);
    TEST_ASSERT_NOT_NULL(d);
    snapshot_io_t *io = snapshot_io_open_read_buffer(d->start_snapshot, d->start_snapshot_size);
    TEST_ASSERT_NOT_NULL(io);
    char *manifest = NULL;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_xml(io, "manifest.xml", &manifest));
    snapshot_io_close(io);
    size_t size = 0;
    uint8_t *data = broken_archive(d, entry, manifest, &size);

    io = snapshot_io_open_read_buffer(data, size);
    TEST_ASSERT_NOT_NULL(io);
    char *sum = snapshot_io_compute_checksum(io);
    snapshot_io_close(io);
    g_free(data);
    TEST_ASSERT_NOT_NULL(sum);
    char *at = strstr(manifest, "<checksum");
    at = at ? strstr(at, "<value") : NULL;
    at = at ? strchr(at, '>') : NULL;
    TEST_ASSERT_NOT_NULL(at);
    memcpy(at + 1, sum, strlen(sum));
    g_free(sum);

    data = broken_archive(d, entry, manifest, &size);
    g_free(manifest);
    g_free(d->start_snapshot);
    d->start_snapshot = data;
    d->start_snapshot_size = size;
    rewrite(d);
}

/** @brief Načítání startovního snapshotu selže po přepsání paměti: disky se ochrání. */
static void test_snapshot_load_failure_protects(void)
{
    char *ini = record_then_user_disks();
    break_start_snapshot("cpu/z80.xml");

    /* záznam začínal s nulami, v paměti jsou teď sektory z jeho běhu */
    static const uint8_t k_zero[GIDE_SECTOR_SIZE];
    TEST_ASSERT_TRUE(memcmp(&g_memory.RAM[RAM_BUF], k_zero, sizeof(k_zero)) != 0);
    st_REPLAY_STATUS st = play_start();
    TEST_ASSERT_FALSE(st.request_ok);
    TEST_ASSERT_EACH_EQUAL_HEX8_MESSAGE(0, &g_memory.RAM[RAM_BUF], GIDE_SECTOR_SIZE, "the memory was not loaded");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(st.request_message, PROTECTED), st.request_message);
    TEST_ASSERT_EQUAL_INT(REPLAY_MODE_OFF, st.mode);
    assert_returned(ini, s_b, s_a);
    g_free(ini);
}

/** @brief Startovní snapshot bez karty selže až za kartou (hwconfig se načítá poslední): chyba startu kartu ohlásí. */
static void test_snapshot_load_failure_reports_card(void)
{
    s_wr = 1;
    replay_data_free(record());
    break_start_snapshot("config.xml");
    for (int disk = 0; disk < 2; disk++) {
        gide_set_connected(true);
        if (disk) insert(0, s_a, false);
        st_REPLAY_STATUS st = play_start();
        TEST_ASSERT_FALSE(st.request_ok);
        TEST_ASSERT_EQUAL_UINT(0, g_gide.connected);
        TEST_ASSERT_TRUE_MESSAGE(g_str_has_suffix(st.request_message, CARD_GONE), st.request_message);
        TEST_ASSERT_NULL_MESSAGE(strstr(st.request_message, PROTECTED), st.request_message);
    }
    st_REPLAY_STATUS st = play_start(); /* karta už odpojená je */
    TEST_ASSERT_FALSE(st.request_ok);
    TEST_ASSERT_NULL_MESSAGE(strstr(st.request_message, "GIDE"), st.request_message);
}

/** @brief true = další načtení snapshotu selže u poslední komponenty. */
static bool s_load_fails;

/** @brief Ukládání testovací komponenty snapshotu: nic nezapíše. */
static en_SNAPSHOT_RESULT fail_save(st_SNAPSHOT_CONTEXT *ctx)
{
    (void)ctx;
    return SNAPSHOT_OK;
}

/** @brief Načtení testovací komponenty snapshotu: s příznakem s_load_fails jednou selže. */
static en_SNAPSHOT_RESULT fail_load(st_SNAPSHOT_CONTEXT *ctx)
{
    (void)ctx;
    const bool fail = s_load_fails;
    s_load_fails = false;
    return fail ? SNAPSHOT_ERR_XML_PARSE : SNAPSHOT_OK;
}

/**
 * @brief Restart při návratu selže až při načítání snapshotu: stav výsledku souhlasí se zprávou
 *        a dovětek je v ní jednou, se záznamem s kartou (disky) i bez ní (karta).
 */
static void test_failed_restart_status_agrees(void)
{
    /* zůstane zaregistrovaná do konce testů, bez příznaku nic nedělá */
    TEST_ASSERT_EQUAL_INT(0, snapshot_register_component("test_fail", SNAPSHOT_PRIORITY_CONFIG, fail_save, fail_load, false));
    s_wr = 1;
    for (int card = 0; card < 2; card++) {
        gide_set_connected(card != 0);
        replay_data_free(record());
        gide_set_connected(true);
        insert(0, s_a, false);
        char *ini = ini_text();
        play();
        run(1, 3);
        g_media_writes++; /* checkpointy neplatí, návrat načte startovní snapshot znovu */
        s_load_fails = true;
        replay_request_seek(0);
        replay_on_paused();
        TEST_ASSERT_FALSE(s_load_fails);
        TEST_ASSERT_FALSE(status().request_ok);
        assert_outcome(REPLAY_OUTCOME_ERROR, "start snapshot load failed");
        assert_end(REPLAY_OUTCOME_ERROR, card != 0, card == 0);
        st_REPLAY_STATUS st = status();
        TEST_ASSERT_EQUAL_PTR_MESSAGE(strchr(st.outcome_message, ';'), strrchr(st.outcome_message, ';'), st.outcome_message);
        assert_returned(ini, card ? s_a : NULL, NULL);
        g_free(ini);
    }
}

/** @brief Ukončení emulátoru při přehrávání: kopie smazané, disky uživatele vrácené, INI beze změny. */
static void test_shutdown_returns(void)
{
    char *ini = record_then_user_disks();
    play();
    run(1, 2);
    char *dir = g_path_get_dirname(gide_drive_open_path(0));
    replay_shutdown();
    TEST_ASSERT_FALSE(g_file_test(dir, G_FILE_TEST_EXISTS));
    TEST_ASSERT_EQUAL_STRING(s_b, gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_STRING(s_a, gide_drive_open_path(1));
    assert_ini_same(ini);
    g_free(dir);
    g_free(ini);
}


/* ------------------------------------------------------------------ */
/* Nezdařený start                                                     */
/* ------------------------------------------------------------------ */

/**
 * @brief Obraz uložený jen otiskem se liší, nebo není vložený (chyba to rozliší): disky uživatele
 *        zůstanou připojené i s rozdělaným přenosem.
 */
static void test_prepare_fail_keeps(void)
{
    const char *differs = "slot gide.1: the mounted disk image differs from the recording "
                          "(the image is not stored in the replay)";
    const char *missing = "slot gide.1: no disk image is inserted as GIDE disk 1, or the GIDE card is not connected "
                          "(the image is not stored in the replay)";
    replay_media_test_set_embed_limit(1024 * 1024);
    gide_set_connected(true);
    insert(0, s_a, false);
    insert(1, s_big, true);
    replay_data_free(record());

    /* stejná délka, jiný obsah; disk 0 se kontroluje dřív a nesmí se mezitím zavřít */
    char *other = make_file("other.img", BIG_LEN, 0x48);
    insert(1, other, true);
    command(0, 5, 0x30);
    feed(33, 0xAB);
    expect_refused(differs);
    /* jiná délka */
    insert(1, s_b, true);
    expect_refused(differs);
    /* karta připojená, disk nevložený */
    gide_drive_eject(1);
    expect_refused(missing);
    /* karta odpojená, i když cesta v INI sedí */
    gide_set_connected(false);
    insert(1, s_big, true);
    expect_refused(missing);
    g_free(other);
}

/** @brief Chyba až při nasazení druhé kopie: disky uživatele i vlastní dočasný obraz se vrátí, také s ochranou. */
static void test_deploy_fail_returns_disks(void)
{
    static const uint8_t k_short[1000];
    gide_set_connected(true);
    insert(0, s_a, false);
    st_REPLAY_DATA *d = record();
    TEST_ASSERT_TRUE(replay_data_add_media(d, "gide.1", "x.img", k_short, sizeof(k_short), NULL, false) >= 0);
    rewrite(d);

    insert(0, s_b, true);
    insert(1, s_a, false);
    char *ini = ini_text();
    st_REPLAY_STATUS st = play_start();
    TEST_ASSERT_FALSE(st.request_ok);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(st.request_message, "slot gide.1: "), st.request_message);
    TEST_ASSERT_EQUAL_STRING(s_b, gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_STRING(s_a, gide_drive_open_path(1));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(0));
    TEST_ASSERT_FALSE(g_gide.drive[0].temp);
    TEST_ASSERT_FALSE(g_gide.drive[1].temp);
    assert_ini_same(ini);

    /* ochrana z předchozího přehrávání se vrátí s diskem, nová se nezapne */
    gide_drive_set_replay_protect(1, true);
    TEST_ASSERT_FALSE(play_start().request_ok);
    TEST_ASSERT_TRUE(g_gide.drive[1].replay_protect);
    TEST_ASSERT_FALSE(g_gide.drive[0].replay_protect);

    /* dočasný obraz (MCP bytes_b64) se jen odloží */
    char *own = make_file("own.img", IMG_LEN, 0x77);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_open_temp(0, own, false));
    TEST_ASSERT_FALSE(play_start().request_ok);
    TEST_ASSERT_EQUAL_STRING(own, gide_drive_open_path(0));
    TEST_ASSERT_TRUE(g_gide.drive[0].temp);
    gide_drive_close(0);
    TEST_ASSERT_FALSE_MESSAGE(g_file_test(own, G_FILE_TEST_EXISTS), "closing still deletes it");
    assert_ini_same(ini);
    g_free(own);
    g_free(ini);
}


/* ------------------------------------------------------------------ */
/* Limit vložených médií                                               */
/* ------------------------------------------------------------------ */

/** @brief Obraz jen pro čtení nad limitem: jen otisk s varováním, přehrání chce tentýž obraz. */
static void test_readonly_over_limit(void)
{
    char sha[REPLAY_HASH_HEX_LEN + 1];
    file_sha(s_big, sha);
    replay_media_test_set_embed_limit(1024 * 1024);
    gide_set_connected(true);
    insert(1, s_big, true);
    st_REPLAY_DATA *d = record();
    const st_REPLAY_MEDIA *m = media(d, "gide.1");
    TEST_ASSERT_NULL(m->data);
    TEST_ASSERT_EQUAL_UINT64(BIG_LEN, m->size);
    TEST_ASSERT_EQUAL_STRING(sha, m->sha256);
    TEST_ASSERT_EQUAL_STRING(s_big, m->name);
    TEST_ASSERT_TRUE(m->readonly);
    const char *w = gide_warning(d);
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(w, "image in slot gide.1"), w);
    replay_data_free(d);

    play();
    TEST_ASSERT_TRUE(g_gide.drive[1].temp);
    TEST_ASSERT_TRUE(gide_drive_is_readonly(1));
    run(1, FRAMES);
    assert_end(REPLAY_OUTCOME_ENDED, false, false); /* disk je jen pro čtení i bez ochrany */
}

/**
 * @brief Ověří předběžnou kontrolu i odmítnutí záznamu zapisovatelného obrazu.
 * @param want Celý text chyby.
 */
static void expect_record_refused(const char *want)
{
    char errbuf[256];
    TEST_ASSERT_EQUAL_STRING(want, replay_media_check_fits(errbuf, sizeof(errbuf)));
    st_REPLAY_DATA *d = replay_data_new();
    TEST_ASSERT_EQUAL_STRING_MESSAGE(want, replay_media_capture(d, errbuf, sizeof(errbuf)), "the same rule");
    replay_data_free(d);

    memset(&g_memory.RAM[RAM_BUF], 0, 2048); /* totéž dělá record_start() */
    st_UNTOUCHED u = take_untouched();
    g_remove(s_mzr);
    st_REPLAY_STATUS st = record_start();
    TEST_ASSERT_FALSE(st.request_ok);
    TEST_ASSERT_EQUAL_STRING(want, st.request_message);
    TEST_ASSERT_EQUAL_INT(REPLAY_MODE_OFF, st.mode);
    TEST_ASSERT_FALSE(g_file_test(s_mzr, G_FILE_TEST_EXISTS));
    assert_untouched(&u);
}

/**
 * @brief Délka obrazu Quick Disku, který má výchozí stroj vložený (zavaděč karty Unicard).
 * @return Bajty, 0 = žádný.
 */
static size_t quick_disk_size(void)
{
    size_t size = 0;
    g_free(qdisk_copy_image(&size));
    return size;
}

/** @brief Zapisovatelný obraz nad limitem záznam odmítne a nic nezmění; přesně v limitu projde. */
static void test_writable_over_limit(void)
{
    const size_t qd = quick_disk_size();
    gide_set_connected(true);
    insert(0, s_big, false);
    command(0, 5, 0x30);
    feed(33, 0xAB);
    replay_media_test_set_embed_limit(qd + BIG_LEN - 1);
    expect_record_refused("GIDE disk 0 image (2097152 bytes) is too large for an input recording while it is writable; "
                          "set the disk to Read-only or use a smaller image");
    insert(0, s_a, false);
    insert(1, s_b, false);
    replay_media_test_set_embed_limit(qd + 2 * IMG_LEN - 1);
    expect_record_refused("GIDE disk 1 image (516096 bytes) is too large for an input recording while it is writable; "
                          "set the disk to Read-only or use a smaller image");
    replay_media_test_set_embed_limit(qd + 2 * IMG_LEN);
    st_REPLAY_DATA *d = record();
    TEST_ASSERT_NOT_NULL(media(d, "gide.0")->data);
    TEST_ASSERT_NOT_NULL(media(d, "gide.1")->data);
    replay_data_free(d);

    /* odpojená karta s týmiž cestami se neposuzuje */
    gide_set_connected(false);
    replay_media_test_set_embed_limit(16);
    char errbuf[256];
    TEST_ASSERT_NULL(replay_media_check_fits(errbuf, sizeof(errbuf)));
}

/** @brief Text odmítnutí záznamu, když oba sloty drží tentýž soubor a některý do něj zapisuje. */
#define SAME_FILE "GIDE disks 0 and 1 use the same image file and one of them can write to it; " \
                  "for an input recording set both to Read-only, eject one or use a copy of the file"

/**
 * @brief Tentýž soubor v obou slotech: zapisuje-li některý disk, záznam nezačne; oba jen pro
 *        čtení se nahrají i přehrají.
 *
 * Rozhoduje skutečná ochrana, ne volba: druhý disk ji dostane sám, protože do souboru už
 * zapisuje první. Druhá cesta vede k témuž souboru oklikou, porovnává se tedy soubor.
 */
static void test_same_file_in_both_slots(void)
{
    char *alias = g_build_filename(s_dir, ".", "a.img", NULL);
    TEST_ASSERT_TRUE(strcmp(alias, s_a) != 0);
    gide_set_connected(true);
    for (int writer = 0; writer < GIDE_UNITS; writer++) {
        for (int ro = 0; ro < 2; ro++) {
            gide_drive_eject(0);
            gide_drive_eject(1);
            insert(writer, s_a, false);
            insert(1 - writer, alias, ro != 0);
            TEST_ASSERT_FALSE(gide_drive_is_readonly(writer));
            TEST_ASSERT_TRUE(gide_drive_is_readonly(1 - writer));
            TEST_ASSERT_EQUAL_MESSAGE(ro == 0, g_gide.drive[1 - writer].img.in_use, "protected by the emulator");
            expect_record_refused(SAME_FILE);
        }
    }

    /* odpojená karta má cesty jen v INI, do záznamu nepatří */
    char errbuf[256];
    gide_set_connected(false);
    TEST_ASSERT_NULL(replay_media_check_fits(errbuf, sizeof(errbuf)));
    gide_set_connected(true);

    insert(0, s_a, true);
    insert(1, alias, true);
    st_REPLAY_DATA *d = record();
    TEST_ASSERT_NOT_NULL(media(d, "gide.0")->data);
    TEST_ASSERT_NOT_NULL(media(d, "gide.1")->data);
    replay_data_free(d);
    play();
    run(1, FRAMES);
    assert_end(REPLAY_OUTCOME_ENDED, false, false);
    g_free(alias);
}

/** @brief Dva různé soubory se stejným obsahem, první zapisovatelný: záznam i přehrání projdou. */
static void test_equal_files_in_both_slots(void)
{
    char *copy = make_file("copy.img", IMG_LEN, 0x11);
    char sha[REPLAY_HASH_HEX_LEN + 1];
    file_sha(s_a, sha);
    assert_file_sha(copy, sha);
    gide_set_connected(true);
    for (int ro = 0; ro < 2; ro++) { /* oba k zápisu, pak druhý jen pro čtení */
        insert(0, s_a, false);
        insert(1, copy, ro != 0);
        replay_data_free(record());
        play();
        run(1, FRAMES);
        assert_end(REPLAY_OUTCOME_ENDED, true, false);
    }
    assert_file_sha(copy, sha);
    g_free(copy);
}

/** @brief Zkrácený soubor: zapisovatelný obraz, který nejde přečíst, záznam odmítne; jen pro čtení varuje. */
static void test_unreadable_image(void)
{
    gide_set_connected(true);
    insert(0, s_a, false);
    /* soubor vloženého obrazu zkrátí jiný program */
    FILE *f = g_fopen(s_a, "r+b");
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL_INT(0, ftruncate(fileno(f), IMG_LEN / 2));
    fclose(f);
    g_remove(s_mzr);
    st_REPLAY_STATUS st = record_start();
    TEST_ASSERT_FALSE(st.request_ok);
    TEST_ASSERT_EQUAL_STRING("GIDE disk 0 image cannot be read for an input recording while it is writable; "
                             "check the image file or eject the disk", st.request_message);
    TEST_ASSERT_EQUAL_INT(REPLAY_MODE_OFF, st.mode);
    TEST_ASSERT_FALSE(g_file_test(s_mzr, G_FILE_TEST_EXISTS));
    TEST_ASSERT_EQUAL_STRING(s_a, gide_drive_open_path(0));

    /* totéž nad limitem, kdy se jen počítá otisk, ale disk je jen pro čtení */
    gide_drive_eject(0);
    insert(0, s_big, true);
    f = g_fopen(s_big, "r+b");
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL_INT(0, ftruncate(fileno(f), BIG_LEN / 2));
    fclose(f);
    st_REPLAY_DATA *d = record();
    TEST_ASSERT_NULL(replay_data_find_media(d, "gide.0"));
    TEST_ASSERT_EQUAL_STRING("cannot read a GIDE disk image; it is not part of the replay", gide_warning(d));
    replay_data_free(d);
}

/**
 * @brief Vloží do FDC1 mechaniky 1 malou disketu z paměti.
 * @return Délka obrazu.
 */
static size_t mount_small_dsk(void)
{
    st_HANDLER h;
    memset(&h, 0, sizeof(h));
    TEST_ASSERT_NOT_NULL(generic_driver_open_memory(&h, &g_memory_driver_realloc, 1024));
    st_DSK_DESCRIPTION *desc = (st_DSK_DESCRIPTION *)g_malloc0(dsk_tools_compute_description_size(1));
    desc->tracks = 2;
    desc->sides = 1;
    desc->count_rules = 1;
    dsk_tools_assign_description(desc, 0, 0, 16, DSK_SECTOR_SIZE_256, DSK_SEC_ORDER_NORMAL, NULL, 0xFF);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, dsk_tools_create_image(&h, desc));
    g_free(desc);
    const size_t size = h.spec.memspec.size;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, fdc_mount_dsk_buffer(&g_fdc[0], 1, h.spec.memspec.ptr, size, 0, "x.dsk"));
    generic_driver_close(&h);
    return size;
}

/**
 * @brief Zapisovatelný obraz GIDE se vejde právě do limitu, který zbude po ostatních médiích.
 * @param others Součet délek ostatních médií záznamu bez Quick Disku.
 */
static void check_last_in_budget(uint64_t others)
{
    others += quick_disk_size();
    const char *refused = "GIDE disk 0 image (516096 bytes) is too large for an input recording while it is writable; "
                          "set the disk to Read-only or use a smaller image";
    char errbuf[256];
    replay_media_test_set_embed_limit(others + IMG_LEN - 1);
    TEST_ASSERT_EQUAL_STRING(refused, replay_media_check_fits(errbuf, sizeof(errbuf)));
    st_REPLAY_DATA *d = replay_data_new();
    TEST_ASSERT_EQUAL_STRING(refused, replay_media_capture(d, errbuf, sizeof(errbuf)));
    replay_data_free(d);

    replay_media_test_set_embed_limit(others + IMG_LEN);
    TEST_ASSERT_NULL(replay_media_check_fits(errbuf, sizeof(errbuf)));
    d = replay_data_new();
    TEST_ASSERT_NULL(replay_media_capture(d, errbuf, sizeof(errbuf)));
    TEST_ASSERT_EQUAL_UINT64_MESSAGE(others + IMG_LEN, replay_data_embedded_size(d), "all media are stored");
    replay_data_free(d);
}

/** @brief Obrazy GIDE jsou v limitu poslední: ROM disk, disketa, páska i IDE8 mají přednost. */
static void test_budget_order(void)
{
    char *rom = make_file("rd.rom", 300, 5);
    char *hdd = make_file("hdd.img", 8192, 9);
    uint8_t mzf[128 + 64] = { 0x01, 'T', 'E', 'S', 'T', '\r' };
    mzf[0x12] = 64;
    mzf[0x15] = 0x12;
    mzf[0x17] = 0x12;
    char *tape = g_build_filename(s_dir, "tape.mzf", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(tape, (const char *)mzf, sizeof(mzf), NULL));

    st_IDE8_DRIVE *hd = &g_ide8.drive[0];
    char *saved_filepath = hd->filepath;
    hd->filepath = g_strdup(hdd);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(hd, hd->filepath));

    /* samotný IDE8 nad limitem: jako dřív jen otisk, záznam se neodmítne */
    char errbuf[256];
    replay_media_test_set_embed_limit(quick_disk_size() + 8191);
    TEST_ASSERT_NULL(replay_media_check_fits(errbuf, sizeof(errbuf)));
    st_REPLAY_DATA *d = replay_data_new();
    TEST_ASSERT_NULL(replay_media_capture(d, errbuf, sizeof(errbuf)));
    TEST_ASSERT_NOT_NULL(replay_data_find_media(d, "ide8.0"));
    TEST_ASSERT_NULL(media(d, "ide8.0")->data);
    TEST_ASSERT_FALSE(d->gide_connected);
    replay_data_free(d);

    gide_set_connected(true);
    insert(0, s_a, false);
    check_last_in_budget(8192);

    TEST_ASSERT_EQUAL_INT(0, romdisk_set_file(rom));
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_state(ROMDISK_STATE_CONNECTED));
    const size_t dsk = mount_small_dsk();
    check_last_in_budget(300 + dsk + 8192);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_open_file_by_extension(tape));
    check_last_in_budget(300 + dsk + sizeof(mzf) + 8192);

    /* nová páska není v souboru, ukládá se obraz z paměti */
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_new_tape());
    uint8_t *img = NULL;
    size_t img_len = 0;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmttmz_save_image(&img, &img_len));
    g_free(img);
    check_last_in_budget(300 + dsk + img_len + 8192);

    /* IDE8 vyčerpá zbytek limitu: obraz jen pro čtení záznam nezastaví */
    insert(0, s_a, true);
    replay_media_test_set_embed_limit(300 + dsk + quick_disk_size() + img_len + 8192);
    TEST_ASSERT_NULL(replay_media_check_fits(errbuf, sizeof(errbuf)));
    d = replay_data_new();
    TEST_ASSERT_NULL(replay_media_capture(d, errbuf, sizeof(errbuf)));
    TEST_ASSERT_NOT_NULL(media(d, "ide8.0")->data);
    TEST_ASSERT_NULL(media(d, "gide.0")->data);
    replay_data_free(d);

    cmt_eject();
    fdc_umount_keep_cfg(&g_fdc[0], 1);
    romdisk_set_state(ROMDISK_STATE_DISCONNECTED);
    romdisk_set_file(NULL);
    ide8_drive_close_image(hd);
    g_free(hd->filepath);
    hd->filepath = saved_filepath;
    g_free(rom);
    g_free(hdd);
    g_free(tape);
}

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
/** @brief Historie kroku zpět obrazy neukládá: neodmítne ji limit ani společný soubor a disky zůstanou připojené. */
static void test_history_not_refused(void)
{
    char errbuf[256];
    gide_set_connected(true);
    insert(0, s_big, false);
    replay_media_test_set_embed_limit(1024);
    TEST_ASSERT_NOT_NULL(replay_media_check_fits(errbuf, sizeof(errbuf)));
    TEST_ASSERT_FALSE(replay_hist_active());
    TEST_ASSERT_NULL(replay_hist_config(1, -1, -1, false, -1, errbuf, sizeof(errbuf)));
    TEST_ASSERT_TRUE(replay_hist_active());
    run(1, 2);
    TEST_ASSERT_TRUE(replay_hist_active());
    TEST_ASSERT_EQUAL_STRING(s_big, gide_drive_open_path(0));
    TEST_ASSERT_NULL(replay_hist_config(0, -1, -1, false, -1, errbuf, sizeof(errbuf)));
    TEST_ASSERT_FALSE(replay_hist_active());
    TEST_ASSERT_EQUAL_STRING(s_big, gide_drive_open_path(0));

    /* tentýž soubor v obou slotech: krok zpět pracuje nad obrazy uživatele, ne nad kopiemi */
    replay_media_test_set_embed_limit(0);
    insert(1, s_big, false);
    TEST_ASSERT_NOT_NULL(replay_media_check_fits(errbuf, sizeof(errbuf)));
    TEST_ASSERT_NULL(replay_hist_config(1, -1, -1, false, -1, errbuf, sizeof(errbuf)));
    TEST_ASSERT_TRUE(replay_hist_active());
    run(1, 2);
    TEST_ASSERT_TRUE(replay_hist_active());
    TEST_ASSERT_NULL(replay_hist_config(0, -1, -1, false, -1, errbuf, sizeof(errbuf)));
    TEST_ASSERT_EQUAL_STRING(s_big, gide_drive_open_path(1));
}
#endif


/**
 * @brief Spustí jádro MZ-800 a testy.
 * @param argc Počet argumentů.
 * @param argv Argumenty (mztest_parse_args()).
 * @return Počet selhání.
 */
int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    replay_init();
    s_dir = mztest_tmpdir_make("replay_card_XXXXXX");
    if (!s_dir) return 1;
    UNITY_BEGIN();
    RUN_TEST(test_version_matrix);
    RUN_TEST(test_snapshot_mismatch);
    RUN_TEST(test_embed_and_restore);
    RUN_TEST(test_card_disconnected_in_ini);
    RUN_TEST(test_prepare_closes_extra_disk);
    RUN_TEST(test_restart_keeps_source);
    RUN_TEST(test_finish_protects);
    RUN_TEST(test_protected_disk_keeps_writer);
    RUN_TEST(test_protect_stops_unfinished_write);
    RUN_TEST(test_recording_without_card);
    RUN_TEST(test_card_disconnected_reported);
    RUN_TEST(test_failed_restart_protects);
    RUN_TEST(test_snapshot_load_failure_protects);
    RUN_TEST(test_snapshot_load_failure_reports_card);
    RUN_TEST(test_failed_restart_status_agrees);
    RUN_TEST(test_prepare_fail_keeps);
    RUN_TEST(test_deploy_fail_returns_disks);
    RUN_TEST(test_readonly_over_limit);
    RUN_TEST(test_writable_over_limit);
    RUN_TEST(test_same_file_in_both_slots);
    RUN_TEST(test_equal_files_in_both_slots);
    RUN_TEST(test_unreadable_image);
    RUN_TEST(test_budget_order);
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    RUN_TEST(test_history_not_refused);
#endif
    RUN_TEST(test_shutdown_returns); /* poslední: vypne modul záznamu */
    int failures = UNITY_END();
    mztest_teardown();
    return mztest_tmpdir_finish(failures);
}
