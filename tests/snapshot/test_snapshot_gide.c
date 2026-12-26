/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_snapshot_gide.c
 * @brief Testy komponenty snapshotu "gide" (snap_gide.c) a karty GIDE v otisku stroje.
 *
 * Odpojená karta beze stopy ve snapshotu i v otisku; obnova rozdělaného čtení, obou disků,
 * hodin a výběru disku; načtení uživatelem (zahozený zápis, jiný disk, jiná velikost, jeden
 * ze dvou disků); úplná obnova z checkpointu a ze startovního snapshotu záznamu; připojení
 * a odpojení karty jen pro běh; zpráva uživateli o odpojených discích; stálost otisku;
 * odmítnutí vadných dat: ze snapshotu se nepřevezme nic a disky se odpojí; zámek stavu
 * zařízení při načtení.
 *
 * Všechny soubory leží v dočasném adresáři testu, karta má vlastní dočasné INI.
 */

#include "mztest.h"
#include "mztest_tmpdir.h"

#include <fcntl.h>
#include <stdarg.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#include <glib.h>
#include <glib/gstdio.h>

#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "cfgmain.h"
#include "device_request.h"
#include "emulator/emulator.h"
#include "emulator/machine_hash.h"
#include "emulator/replay.h"
#include "hw-generic/gide/gide.h"
#include "libs/cfgfile/cfgroot.h"
#include "mzarch/mzarch.h"
#include "mzarch/mz800/mz800_iorq.h"
#include "snapshot/snapshot.h"
#include "snapshot/snapshot_io.h"
#include "snapshot/snapshot_media.h"
#include "snapshot/snapshot_mgr.h"

/** @brief Délka nejmenšího obrazu disku (1008 sektorů). */
#define IMG_LEN 516096u
/** @brief Hodnota ducha sběrnice v testech. */
#define GHOST 0x5Au
/** @brief Jméno položky se stavem karty. */
#define ENTRY_XML "devices/gide.xml"
/** @brief Jméno položky s hlavičkou checkpointu (snapshot_mgr.c). */
#define CKPT_HEADER "checkpoint.bin"
/** @brief Jméno položky se sektorovými buffery. */
#define ENTRY_BUF "devices/gide_buf.bin"
/** @brief Výplň obrazu A (seed pro pattern()). */
#define SEED_A 0x11
/** @brief Výplň obrazu B (seed pro pattern()). */
#define SEED_B 0x92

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
/** @brief Cesty dvou obrazů disků stejné délky s různým obsahem (pattern()). */
static char *s_a, *s_b;
/** @brief Text stderr posledního load_logged() nebo load_ckpt_logged() (uvolňuje tearDown()). */
static char *s_log;
/** @brief Text poslední zprávy uživateli (baseui_show_message_tr()); NULL = žádná. */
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


/* ------------------------------------------------------------------ */
/* Pomocné funkce                                                      */
/* ------------------------------------------------------------------ */

/**
 * @brief IN z portu přes obsluhu portů MZ-800; duch sběrnice je GHOST.
 * @param port Adresa portu (A15 až A0).
 * @return Přečtený bajt.
 */
static uint8_t in(uint16_t port)
{
    g_mzarch_main.regDBUS_latch = GHOST;
    return port_read_cb(NULL, port, NULL);
}

/**
 * @brief OUT na port přes obsluhu portů MZ-800.
 * @param port Adresa portu (A15 až A0).
 * @param v    Bajt.
 */
static void out(uint16_t port, uint8_t v)
{
    port_write_cb(NULL, port, v, NULL);
}

/**
 * @brief Obsah testovacího obrazu: bajt závisí na pozici v sektoru i na čísle sektoru.
 * @param seed Odlišení obrazů.
 * @param off  Pozice v souboru.
 * @return Bajt.
 */
static uint8_t pattern(uint8_t seed, size_t off)
{
    return (uint8_t)(seed + off * 3u + (off >> 8) * 7u);
}

/**
 * @brief Založí obraz disku s obsahem pattern().
 * @param name Jméno v dočasném adresáři.
 * @param len  Délka.
 * @param seed Odlišení obrazu.
 * @return Cesta (uvolní volající přes g_free()).
 */
static char *make_image(const char *name, size_t len, uint8_t seed)
{
    char *path = g_build_filename(s_dir, name, NULL);
    uint8_t *data = g_malloc(len);
    for (size_t i = 0; i < len; i++) data[i] = pattern(seed, i);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *)data, (gssize)len, NULL));
    g_free(data);
    return path;
}

/**
 * @brief Ověří, že soubor má přesně obsah pattern().
 * @param path Soubor.
 * @param len  Očekávaná délka.
 * @param seed Odlišení obrazu.
 */
static void assert_image_untouched(const char *path, size_t len, uint8_t seed)
{
    char *data = NULL;
    gsize n = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(path, &data, &n, NULL));
    TEST_ASSERT_EQUAL_size_t(len, n);
    for (size_t i = 0; i < len; i++)
        if ((uint8_t)data[i] != pattern(seed, i)) TEST_FAIL_MESSAGE("the disk image was modified");
    g_free(data);
}

/**
 * @brief Přepne konfiguraci na dočasné INI a inicializuje kartu znovu (jako start emulátoru).
 * @param ini Obsah INI, NULL = soubor není.
 */
static void restart_with_ini(const char *ini)
{
    gide_exit();
    if (s_tmp_root) cfgroot_destroy(s_tmp_root);
    g_remove(s_ini);
    if (ini) TEST_ASSERT_TRUE(g_file_set_contents(s_ini, ini, -1, NULL));
    s_tmp_root = cfgroot_new(s_ini);
    g_cfgmain = s_tmp_root;
    gide_init();
}

/**
 * @brief Uloží dočasné INI a ověří v něm text.
 * @param line Očekávaný text (například "connected = 1").
 */
static void assert_ini(const char *line)
{
    char *txt = NULL;
    cfgroot_save(g_cfgmain);
    TEST_ASSERT_TRUE(g_file_get_contents(s_ini, &txt, NULL, NULL));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(txt, line), txt);
    g_free(txt);
}

/**
 * @brief Nastaví adresu LBA a vyšle příkaz (základna 80h).
 * @param unit  Disk 0 nebo 1.
 * @param lba   Sektor (do 65535).
 * @param count Počet sektorů.
 * @param cmd   Příkaz ATA.
 */
static void command(int unit, uint16_t lba, uint8_t count, uint8_t cmd)
{
    out(0x8E, (uint8_t)(0xE0 | (unit << 4)));
    out(0x8A, count);
    out(0x8B, (uint8_t)lba);
    out(0x8C, (uint8_t)(lba >> 8));
    out(0x8D, 0);
    out(0x8F, cmd);
}

/**
 * @brief Přečte bajty z datového portu a porovná je s obsahem obrazu.
 * @param seed Odlišení obrazu.
 * @param off  Pozice prvního očekávaného bajtu v obrazu.
 * @param n    Počet bajtů.
 */
static void expect_data(uint8_t seed, size_t off, int n)
{
    for (int i = 0; i < n; i++) TEST_ASSERT_EQUAL_HEX8(pattern(seed, off + (size_t)i), in(0x88));
}

/**
 * @brief Zapíše opakovaně bajt na datový port základny 80h.
 * @param n Počet bajtů.
 * @param v Bajt.
 */
static void feed(int n, uint8_t v)
{
    for (int i = 0; i < n; i++) out(0x88, v);
}

/** @brief Připojí kartu a vloží obraz A jako master, B jako slave. */
static void connect_ab(void)
{
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, s_b));
}

/**
 * @brief Uloží snapshot do paměti jako uživatel.
 * @return Archiv (uvolní volající přes g_bytes_unref()).
 */
static GBytes *save(void)
{
    uint8_t *buf = NULL;
    size_t size = 0;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_save_to_buffer("card test", &buf, &size));
    return g_bytes_new_take(buf, size);
}

/**
 * @brief Zjistí, zda archiv obsahuje položku.
 * @param snap Archiv.
 * @param name Jméno položky.
 * @return true = obsahuje.
 */
static bool has_entry(GBytes *snap, const char *name)
{
    gsize n;
    const uint8_t *d = g_bytes_get_data(snap, &n);
    snapshot_io_t *io = snapshot_io_open_read_buffer(d, n);
    TEST_ASSERT_NOT_NULL(io);
    bool r = snapshot_io_entry_exists(io, name);
    snapshot_io_close(io);
    return r;
}

/**
 * @brief Přesměruje stderr do souboru, aby test viděl varování načtení.
 * @return Kopie původního deskriptoru pro capture_end().
 */
static int capture_begin(void)
{
    char *path = g_build_filename(s_dir, "stderr.txt", NULL);
    fflush(stderr);
    int saved = dup(2);
    int fd = g_open(path, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    TEST_ASSERT_TRUE(saved >= 0 && fd >= 0);
    dup2(fd, 2);
    close(fd);
    g_free(path);
    return saved;
}

/**
 * @brief Vrátí původní stderr a zachycený text uloží do s_log.
 * @param saved Deskriptor z capture_begin().
 */
static void capture_end(int saved)
{
    fflush(stderr);
    dup2(saved, 2);
    close(saved);
    char *path = g_build_filename(s_dir, "stderr.txt", NULL);
    g_free(s_log);
    s_log = NULL;
    g_file_get_contents(path, &s_log, NULL, NULL);
    g_free(path);
    TEST_ASSERT_NOT_NULL(s_log);
}

/** @brief Ověří, že poslední načtení o kartě nic nehlásilo. */
static void assert_no_message(void)
{
    TEST_ASSERT_NULL_MESSAGE(strstr(s_log, "[gide]"), s_log);
    TEST_ASSERT_NULL_MESSAGE(strstr(s_log, "'gide'"), s_log);
}

/**
 * @brief Načte snapshot (musí projít) a hlášení uloží do s_log.
 * @param snap Archiv.
 */
static void load_logged(GBytes *snap)
{
    gsize n;
    const uint8_t *d = g_bytes_get_data(snap, &n);
    int saved = capture_begin();
    en_SNAPSHOT_RESULT r = snapshot_load_from_buffer(d, n);
    capture_end(saved);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, r, snapshot_result_to_string(r));
}

/**
 * @brief Načte snapshot, který nesmí o kartě nic hlásit.
 * @param snap Archiv.
 */
static void load(GBytes *snap)
{
    load_logged(snap);
    assert_no_message();
}

/** @brief Uloží checkpoint (uvolní volající přes snapshot_raw_free()). */
static st_SNAPSHOT_RAW *save_ckpt(void)
{
    st_SNAPSHOT_RAW *raw = NULL;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_checkpoint_save(0, NULL, NULL, &raw));
    return raw;
}

/**
 * @brief Načte checkpoint (musí projít) a hlášení uloží do s_log.
 * @param raw Checkpoint.
 */
static void load_ckpt_logged(const st_SNAPSHOT_RAW *raw)
{
    int saved = capture_begin();
    en_SNAPSHOT_RESULT r = snapshot_checkpoint_load(raw, 0);
    capture_end(saved);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, r);
}

/**
 * @brief Ověří varování, že disk zůstal bez obrazu, i s důvodem.
 * @param unit   Disk.
 * @param reason Část textu s důvodem.
 */
static void assert_drop_warning(int unit, const char *reason)
{
    char *txt = g_strdup_printf("[gide]: WARN: HDD%d", unit);
    const char *line = strstr(s_log, txt);
    TEST_ASSERT_NOT_NULL_MESSAGE(line, s_log);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(line, reason), s_log);
    g_free(txt);
}

/**
 * @brief Ověří shodu všech položek disku.
 * @param want Očekávaný stav.
 * @param got  Skutečný stav.
 */
static void assert_unit(const st_GIDE_ATA_UNIT *want, const st_GIDE_ATA_UNIT *got)
{
    TEST_ASSERT_EQUAL_UINT32(want->total_sectors, got->total_sectors);
    TEST_ASSERT_EQUAL_INT(want->readonly, got->readonly);
    TEST_ASSERT_EQUAL_HEX8(want->error, got->error);
    TEST_ASSERT_EQUAL_HEX8(want->features, got->features);
    TEST_ASSERT_EQUAL_HEX8(want->count, got->count);
    TEST_ASSERT_EQUAL_HEX8(want->sector, got->sector);
    TEST_ASSERT_EQUAL_HEX8(want->cyl_lo, got->cyl_lo);
    TEST_ASSERT_EQUAL_HEX8(want->cyl_hi, got->cyl_hi);
    TEST_ASSERT_EQUAL_HEX8(want->devhead, got->devhead);
    TEST_ASSERT_EQUAL_HEX8(want->status, got->status);
    TEST_ASSERT_EQUAL_UINT16(want->cyls, got->cyls);
    TEST_ASSERT_EQUAL_UINT8(want->heads, got->heads);
    TEST_ASSERT_EQUAL_UINT8(want->spt, got->spt);
    TEST_ASSERT_EQUAL_INT(want->xfer, got->xfer);
    TEST_ASSERT_EQUAL_INT(want->identify, got->identify);
    TEST_ASSERT_EQUAL_UINT16(want->remaining, got->remaining);
    TEST_ASSERT_EQUAL_UINT32(want->lba, got->lba);
    TEST_ASSERT_EQUAL_UINT16(want->word_pos, got->word_pos);
    TEST_ASSERT_EQUAL_MEMORY(want->buf, got->buf, GIDE_SECTOR_SIZE);
}

/**
 * @brief Ověří shodu celého stavu karty včetně zpětných volání hostitele.
 * @param want Očekávaný stav (kopie karty připojené v tomto procesu).
 */
static void assert_card(const st_GIDE_CARD *want)
{
    const st_GIDE_CARD *got = &g_gide.card;
    for (int u = 0; u < GIDE_UNITS; u++) assert_unit(&want->ata.unit[u], &got->ata.unit[u]);
    TEST_ASSERT_EQUAL_HEX8(want->ata.devctl, got->ata.devctl);
    TEST_ASSERT_EQUAL_UINT8(want->ata.sel, got->ata.sel);
    TEST_ASSERT_TRUE(want->ata.io.read == got->ata.io.read && want->ata.io.write == got->ata.io.write);
    TEST_ASSERT_EQUAL_PTR(want->ata.io.user, got->ata.io.user);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want->rtc.digit, got->rtc.digit, GIDE_RTC_DIGITS);
    TEST_ASSERT_EQUAL_HEX8(want->rtc.cd, got->rtc.cd);
    TEST_ASSERT_EQUAL_HEX8(want->rtc.ce, got->rtc.ce);
    TEST_ASSERT_EQUAL_HEX8(want->rtc.cf, got->rtc.cf);
    TEST_ASSERT_EQUAL_INT64(want->rtc.last_now, got->rtc.last_now);
    TEST_ASSERT_TRUE(want->rtc.now == got->rtc.now);
    TEST_ASSERT_EQUAL_PTR(want->rtc.user, got->rtc.user);
    TEST_ASSERT_EQUAL_UINT8(want->phase, got->phase);
    TEST_ASSERT_EQUAL_HEX8(want->latch_lo, got->latch_lo);
    TEST_ASSERT_EQUAL_HEX8(want->latch_hi, got->latch_hi);
}

/**
 * @brief Uvede kartu (základna 80h) do jiného stavu, než jaký testy ukládají.
 *
 * Mění registry a buffery obou disků, výběr, fázi, záchyty i hodiny.
 */
static void disturb(void)
{
    out(0x86, 0);
    for (int u = 0; u < GIDE_UNITS; u++) {
        command(u, 900, 1, 0x20);
        for (int i = 0; i < 512; i++) in(0x88);
    }
    out(0x89, 0xE1);
    out(0x8D, 0xE2);
    out(0x8E, 0xE0);
    out(0x0D85, 0);
    out(0x0E85, 1);
    out(0x0F85, GIDE_RTC_F_24H);
    for (unsigned i = 0; i < GIDE_RTC_DIGITS; i++) out((uint16_t)((i << 8) | 0x85), 1);
    g_gide.card.rtc.last_now -= 12345;
}

/**
 * @brief Otisk samotné komponenty "gide" (podíl karty na části `periph`).
 * @param out_hex Výstup 65 B.
 */
static void gide_hash(char out_hex[65])
{
    const char *const name = "gide";
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_hash_components(&name, 1, out_hex, 65));
}

/**
 * @brief Otisk celého stroje (duch sběrnice = GHOST).
 * @param flags   Příznaky machine_hash_compute().
 * @param out_hex Výstup 65 B.
 */
static void machine_total(unsigned flags, char out_hex[65])
{
    st_MACHINE_HASH *h = g_new0(st_MACHINE_HASH, 1);
    g_mzarch_main.regDBUS_latch = GHOST;
    machine_hash_compute(MACHINE_HASH_ALL_PARTS, flags, h);
    g_strlcpy(out_hex, h->total, 65);
    g_free(h);
}

/** @brief Čerstvé obrazy A a B, prázdné dočasné INI, cfg_dir v dočasném adresáři, karta odpojená. */
void setUp(void)
{
    s_saved_root = g_cfgmain;
    s_ini = g_build_filename(s_dir, "gide.ini", NULL);
    s_a = make_image("a.img", IMG_LEN, SEED_A);
    s_b = make_image("b.img", IMG_LEN, SEED_B);
    s_saved_cfg_dir = g_sdlapp->paths->cfg_dir;
    g_sdlapp->paths->cfg_dir = g_strdup(s_dir);
    g_emulator.paused = true;
    restart_with_ini(NULL);
}

/** @brief Zavře disky karty, vrátí registr komponent a původní konfiguraci; zapomenutý zámek je chyba. */
void tearDown(void)
{
    const bool lock_left = device_state_lock_held();
    if (lock_left) device_state_unlock();
    snapshot_media_set_replay_load(false);
    snapshot_init();
    gide_exit();
    g_cfgmain = s_saved_root;
    cfgroot_destroy(s_tmp_root);
    s_tmp_root = NULL;
    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = s_saved_cfg_dir;
    g_free(s_ini);
    g_free(s_a);
    g_free(s_b);
    g_free(s_log);
    s_log = NULL;
    TEST_ASSERT_FALSE_MESSAGE(lock_left, "the device state lock was not released");
}


/**
 * @brief Ověří zprávu uživateli o médiích z posledního načtení.
 * @param want Celý anglický text; NULL = načtení nemělo co hlásit.
 */
static void assert_notice(const char *want)
{
    const char *got = snapshot_media_get_notice(NULL);
    if (want) TEST_ASSERT_EQUAL_STRING(want, got);
    else TEST_ASSERT_NULL_MESSAGE(got, got);
}


/* ------------------------------------------------------------------ */
/* Odpojená karta                                                      */
/* ------------------------------------------------------------------ */

/** @brief Odpojená karta: žádná položka ve snapshotu a žádný bajt v otisku; připojená ho změní. */
static void test_absent_when_disconnected(void)
{
    size_t n = 0;
    const char *const *list = replay_periph_components(&n);
    const char *without[32];
    size_t m = 0;
    TEST_ASSERT_TRUE(n <= G_N_ELEMENTS(without));
    for (size_t i = 0; i < n; i++)
        if (strcmp(list[i], "gide") != 0) without[m++] = list[i];
    TEST_ASSERT_EQUAL_size_t_MESSAGE(n - 1, m, "periph includes the card");

    GBytes *snap = save();
    TEST_ASSERT_FALSE(has_entry(snap, ENTRY_XML));
    TEST_ASSERT_FALSE(has_entry(snap, ENTRY_BUF));
    g_bytes_unref(snap);
    char h_with[65], h_without[65];
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_hash_components(list, n, h_with, sizeof(h_with)));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_hash_components(without, m, h_without, sizeof(h_without)));
    TEST_ASSERT_EQUAL_STRING(h_without, h_with);

    /* otisk stroje nezná ani cesty a základnu odpojené karty */
    char t0[65], t1[65], c0[65], c1[65];
    machine_total(0, t0);
    machine_total(MACHINE_HASH_FLAG_INCLUDE_MEDIA, c0);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x30));
    machine_total(0, t1);
    machine_total(MACHINE_HASH_FLAG_INCLUDE_MEDIA, c1);
    TEST_ASSERT_EQUAL_STRING(t0, t1);
    TEST_ASSERT_EQUAL_STRING(c0, c1);

    gide_set_connected(true);
    snap = save();
    TEST_ASSERT_TRUE(has_entry(snap, ENTRY_XML));
    TEST_ASSERT_TRUE(has_entry(snap, ENTRY_BUF));
    g_bytes_unref(snap);
    machine_total(0, t1);
    TEST_ASSERT_TRUE(strcmp(t0, t1) != 0);

    /* odpojení jen pro běh nechá obrazy otevřené, v otisku ale nejsou ani s obsahem */
    gide_set_connected_runtime(false, 0x30);
    TEST_ASSERT_NOT_NULL(gide_drive_open_path(0));
    machine_total(MACHINE_HASH_FLAG_INCLUDE_MEDIA, c1);
    TEST_ASSERT_EQUAL_STRING(c0, c1);
}


/* ------------------------------------------------------------------ */
/* Obnova stavu                                                        */
/* ------------------------------------------------------------------ */

/** @brief Čtení rozdělané uprostřed slova pokračuje dalším bajtem a přejde do dalšího sektoru. */
static void test_roundtrip_mid_read(void)
{
    connect_ab();
    command(0, 5, 2, 0x20);
    expect_data(SEED_A, 5 * 512, 201);
    GBytes *snap = save();
    disturb();
    load(snap);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x58, in(0x86), "alternate status keeps the byte phase");
    expect_data(SEED_A, 5 * 512 + 201, 1024 - 201);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x8F));
    g_bytes_unref(snap);
}

/**
 * @brief Každá uložená položka karty se vrátí a zpětná volání zůstanou.
 *
 * Disk 0 (chráněný) má rozdělané čtení druhého ze tří sektorů, disk 1 geometrii z příkazu
 * 91h a rozdělaný IDENTIFY, vybraný je disk 1 a další bajt je horní.
 */
static void test_roundtrip_all_fields(void)
{
    connect_ab();
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, true));
    out(0x86, 0x02); /* nIEN */
    out(0x8E, 0xF3); /* disk 1: 4 hlavy, 40 sektorů */
    out(0x8A, 40);
    out(0x8F, 0x91);
    out(0x89, 0x5C);
    command(0, 517, 3, 0x20);
    expect_data(SEED_A, 517 * 512, 512 + 60);
    out(0x8D, 0x77);
    out(0x8E, 0xF0);
    out(0x8F, 0xEC);
    for (int i = 0; i < 21; i++) in(0x88); /* slovo 10 = začátek sériového čísla "GI" */
    out(0x0F85, GIDE_RTC_F_24H | GIDE_RTC_F_STOP);
    out(0x0D85, GIDE_RTC_D_HOLD);
    out(0x0E85, 0x0A);
    for (unsigned i = 0; i < GIDE_RTC_DIGITS; i++) out((uint16_t)((i << 8) | 0x85), (uint8_t)(0x0F - i));

    st_GIDE_CARD want = g_gide.card;
    TEST_ASSERT_EQUAL_UINT8(1, want.phase);
    TEST_ASSERT_EQUAL_HEX8('I', want.latch_lo);
    TEST_ASSERT_EQUAL_HEX8('G', want.latch_hi);
    TEST_ASSERT_EQUAL_UINT8(1, want.ata.sel);
    TEST_ASSERT_EQUAL_INT(GIDE_XFER_IN, want.ata.unit[0].xfer);
    TEST_ASSERT_EQUAL_UINT16(2, want.ata.unit[0].remaining);
    TEST_ASSERT_EQUAL_UINT32(518, want.ata.unit[0].lba);
    TEST_ASSERT_TRUE(want.ata.unit[1].identify);
    TEST_ASSERT_EQUAL_UINT8(4, want.ata.unit[1].heads);

    GBytes *snap = save();
    st_SNAPSHOT_RAW *raw = save_ckpt();
    disturb();
    load(snap);
    assert_card(&want);
    disturb();
    load_ckpt_logged(raw);
    assert_no_message();
    assert_card(&want);
    g_bytes_unref(snap);
    snapshot_raw_free(raw);
}

/** @brief HOLD, STOP a rozepsané číslice se vrátí i s časem, ke kterému platí. */
static void test_roundtrip_rtc(void)
{
    gide_set_connected(true);
    out(0x0F85, GIDE_RTC_F_24H | GIDE_RTC_F_STOP);
    out(0x0D85, GIDE_RTC_D_HOLD);
    out(0x0085, 0x0B); /* neplatná číslice: program datum teprve píše */
    out(0x0785, 3);
    out(0x0E85, 0x05);
    const int64_t last = g_gide.card.rtc.last_now;
    GBytes *snap = save();
    disturb();
    TEST_ASSERT_TRUE(g_gide.card.rtc.last_now != last);
    load(snap);
    TEST_ASSERT_EQUAL_INT64(last, g_gide.card.rtc.last_now);
    TEST_ASSERT_EQUAL_HEX8((GHOST & 0xF0) | 0x0B, in(0x0085));
    TEST_ASSERT_EQUAL_HEX8((GHOST & 0xF0) | 3, in(0x0785));
    TEST_ASSERT_EQUAL_HEX8((GHOST & 0xF0) | GIDE_RTC_D_HOLD, in(0x0D85));
    TEST_ASSERT_EQUAL_HEX8((GHOST & 0xF0) | 0x05, in(0x0E85));
    TEST_ASSERT_EQUAL_HEX8((GHOST & 0xF0) | GIDE_RTC_F_24H | GIDE_RTC_F_STOP, in(0x0F85));
    g_bytes_unref(snap);
}

/** @brief Držený softwarový reset (přenos zahozený, DRQ v registru zůstal) je platný stav a obnoví se. */
static void test_roundtrip_srst_held(void)
{
    connect_ab();
    command(0, 5, 1, 0x20);
    out(0x86, GIDE_DEVCTL_SRST);
    GBytes *snap = save();
    out(0x86, 0);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x86));
    load(snap);
    TEST_ASSERT_EQUAL_HEX8(0x80, in(0x86));
    out(0x86, 0);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x86));
    TEST_ASSERT_EQUAL_HEX8(1, in(0x89));
    g_bytes_unref(snap);
}


/* ------------------------------------------------------------------ */
/* Načtení uživatelem                                                  */
/* ------------------------------------------------------------------ */

/**
 * @brief Po načtení je rozdělaný zápis zahozený a program dostal ABRT; další data se nezapíšou.
 * @param snap Snapshot s rozdělaným zápisem do sektoru 5 disku 0.
 */
static void expect_write_aborted(GBytes *snap)
{
    load(snap);
    TEST_ASSERT_EQUAL_HEX8(0x51, in(0x8F));
    TEST_ASSERT_EQUAL_HEX8(0x04, in(0x89));
    feed(512, 0xEE);
    TEST_ASSERT_EQUAL_HEX8(0x51, in(0x8F));
}

/** @brief Rozdělaný zápis se při načtení uživatelem zahodí, ať je obraz týž, vyměněný, nebo chráněný. */
static void test_user_load_aborts_write(void)
{
    connect_ab();
    command(0, 5, 1, 0x30);
    feed(200, 0xCC);
    GBytes *snap = save();

    expect_write_aborted(snap); /* (a) tentýž obraz */
    gide_drive_close(0);
    assert_image_untouched(s_a, IMG_LEN, SEED_A);

    g_free(make_image("a.img", IMG_LEN, 0x77)); /* (b) jiný obsah stejné velikosti na téže cestě */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0));
    expect_write_aborted(snap);
    gide_drive_close(0);
    assert_image_untouched(s_a, IMG_LEN, 0x77);

    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0)); /* (c) ochrana podle současného nastavení */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, true));
    expect_write_aborted(snap);
    command(0, 5, 1, 0x30);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x51, in(0x8F), "the current protection applies");
    gide_drive_close(0);
    assert_image_untouched(s_a, IMG_LEN, 0x77);
    g_bytes_unref(snap);
}

/** @brief Jiný obraz stejné velikosti: disk zmizí pro tento běh, cesta v nastavení zůstane a jde vrátit. */
static void test_user_load_other_disk(void)
{
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    command(0, 5, 1, 0x30);
    feed(200, 0xCC);
    GBytes *snap = save();
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_b));
    load_logged(snap);
    assert_drop_warning(0, "another disk image");
    assert_notice("GIDE HDD0: a.img (b.img was disconnected)");
    TEST_ASSERT_EQUAL_UINT(1, g_gide.connected);
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_UINT32(0, g_gide.card.ata.unit[0].total_sectors);
    TEST_ASSERT_EQUAL_STRING(s_b, g_gide.drive[0].filepath);
    feed(512, 0xEE);
    command(0, 5, 1, 0x30);
    feed(512, 0xEE);
    assert_image_untouched(s_a, IMG_LEN, SEED_A);
    assert_image_untouched(s_b, IMG_LEN, SEED_B);
    assert_ini("b.img");
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0));
    command(0, 5, 1, 0x20);
    expect_data(SEED_B, 5 * 512, 512);
    g_bytes_unref(snap);
}

/** @brief Disky prohozené mezi sloty: odpojí se oba, zápisy programu nikam nedojdou, nastavení zůstane. */
static void test_user_load_swapped_disks(void)
{
    connect_ab();
    command(1, 5, 1, 0x30);
    feed(200, 0xCC);
    GBytes *snap = save();
    gide_drive_eject(1);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_b));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, s_a));
    load_logged(snap);
    assert_drop_warning(0, "another disk image");
    assert_drop_warning(1, "another disk image");
    assert_notice("GIDE HDD0: a.img (b.img was disconnected)\nGIDE HDD1: b.img (a.img was disconnected)");
    for (int u = 0; u < GIDE_UNITS; u++) {
        TEST_ASSERT_NULL(gide_drive_open_path(u));
        feed(512, 0xEE);
        command(u, 5, 1, 0x30);
        feed(512, 0xEE);
    }
    assert_image_untouched(s_a, IMG_LEN, SEED_A);
    assert_image_untouched(s_b, IMG_LEN, SEED_B);
    TEST_ASSERT_EQUAL_STRING(s_b, g_gide.drive[0].filepath);
    TEST_ASSERT_EQUAL_STRING(s_a, g_gide.drive[1].filepath);
    g_bytes_unref(snap);
}

/** @brief Vyřazení jednoho disku nechá druhému rozdělané čtení i fázi karty. */
static void test_user_load_one_disk_dropped(void)
{
    connect_ab();
    command(1, 7, 1, 0x20);
    expect_data(SEED_B, 7 * 512, 201);
    GBytes *snap = save();
    char *c = make_image("c.img", IMG_LEN, 0x33);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, c));
    disturb();
    load_logged(snap);
    assert_drop_warning(0, "another disk image");
    TEST_ASSERT_NULL(strstr(s_log, "HDD1"));
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    expect_data(SEED_B, 7 * 512 + 201, 512 - 201);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x8F));
    out(0x8E, 0xE0);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, in(0x8F), "the dropped disk is missing");
    g_bytes_unref(snap);
    g_free(c);
}

/** @brief Týž soubor jiné velikosti než ve snapshotu disk vyřadí. */
static void test_user_load_resized_disk(void)
{
    connect_ab();
    command(0, 5, 1, 0x20);
    GBytes *snap = save();
    gide_drive_close(0);
    g_free(make_image("a.img", IMG_LEN * 2, SEED_A));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0));
    load_logged(snap);
    assert_drop_warning(0, "different size");
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_UINT32(0, g_gide.card.ata.unit[0].total_sectors);
    g_bytes_unref(snap);
}

/** @brief Tentýž soubor zapsaný jinou cestou zůstane připojený i s rozdělaným čtením. */
static void test_user_load_same_file_other_path(void)
{
    connect_ab();
    command(0, 5, 1, 0x20);
    expect_data(SEED_A, 5 * 512, 10);
    GBytes *snap = save();
    char *alias = g_strconcat(s_dir, G_DIR_SEPARATOR_S "." G_DIR_SEPARATOR_S "a.img", NULL);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, alias));
    TEST_ASSERT_TRUE(strcmp(s_a, gide_drive_open_path(0)) != 0);
    load(snap);
    assert_notice(NULL);
    expect_data(SEED_A, 5 * 512 + 10, 502);
    g_bytes_unref(snap);
    g_free(alias);
}

/** @brief Slot prázdný ve snapshotu i v checkpointu se odpojí; cesta zůstane, jen snapshot to ohlásí. */
static void test_load_empty_slot_closes_disk(void)
{
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    GBytes *snap = save();
    st_SNAPSHOT_RAW *raw = save_ckpt();
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, s_b));
    unsigned shown0, shown1;
    snapshot_media_get_notice(&shown0);
    load_logged(snap);
    assert_notice("GIDE HDD1: empty (b.img was disconnected)");
    TEST_ASSERT_EQUAL_STRING("The snapshot was saved with different disks:\n"
                             "GIDE HDD1: empty (b.img was disconnected)\n"
                             "You can connect the disconnected devices or disks again in HW & Devices. "
                             "Other inserted disks were kept.", s_shown);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_log, "were disconnected as listed, other inserted disks were kept:"), s_log);
    TEST_ASSERT_NULL_MESSAGE(strstr(s_log, "the inserted disks were kept"), s_log);
    snapshot_media_get_notice(&shown1);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(shown0 + 1, shown1, "shown in the window");
    TEST_ASSERT_NULL(gide_drive_open_path(1));
    TEST_ASSERT_NOT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_UINT32(0, g_gide.card.ata.unit[1].total_sectors);
    TEST_ASSERT_EQUAL_STRING(s_b, g_gide.drive[1].filepath);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(1));
    load_ckpt_logged(raw);
    assert_no_message();
    assert_notice(NULL);
    TEST_ASSERT_NULL(gide_drive_open_path(1));
    g_bytes_unref(snap);
    snapshot_raw_free(raw);
}


/* ------------------------------------------------------------------ */
/* Úplná obnova: checkpoint a startovní snapshot záznamu               */
/* ------------------------------------------------------------------ */

/** @brief Checkpoint vrátí i rozdělaný zápis: zbylých 156 slov sektor dokončí. */
static void test_checkpoint_restores_write(void)
{
    connect_ab();
    command(0, 5, 1, 0x30);
    feed(200, 0xCC);
    st_SNAPSHOT_RAW *raw = save_ckpt();
    feed(100, 0xEE);
    load_ckpt_logged(raw);
    assert_no_message();
    TEST_ASSERT_EQUAL_HEX8(0x58, in(0x8F));
    feed(312, 0xDD);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x8F));
    gide_drive_close(0);
    char *data = NULL;
    TEST_ASSERT_TRUE(g_file_get_contents(s_a, &data, NULL, NULL));
    for (int i = 0; i < 512; i++)
        TEST_ASSERT_EQUAL_HEX8(i < 200 ? 0xCC : 0xDD, (uint8_t)data[5 * 512 + i]);
    TEST_ASSERT_EQUAL_HEX8(pattern(SEED_A, 5 * 512 - 1), (uint8_t)data[5 * 512 - 1]);
    TEST_ASSERT_EQUAL_HEX8(pattern(SEED_A, 6 * 512), (uint8_t)data[6 * 512]);
    g_free(data);
    snapshot_raw_free(raw);
}

/**
 * @brief Načtení nad týmž obrazem soubor neotvírá znovu: zůstane tentýž proud i jeho pozice.
 *
 * Samotný ukazatel nestačí, zavřený a hned otevřený soubor ho může dostat znovu.
 */
static void test_load_keeps_open_file(void)
{
    connect_ab();
    GBytes *snap = save();
    st_SNAPSHOT_RAW *raw = save_ckpt();
    FILE *fp[GIDE_UNITS];
    for (int u = 0; u < GIDE_UNITS; u++) {
        fp[u] = g_gide.drive[u].img.fp;
        TEST_ASSERT_EQUAL_INT(0, fseek(fp[u], 1234 + u, SEEK_SET));
    }
    load_ckpt_logged(raw);
    for (int u = 0; u < GIDE_UNITS; u++) {
        TEST_ASSERT_EQUAL_PTR(fp[u], g_gide.drive[u].img.fp);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1234 + u, ftell(g_gide.drive[u].img.fp), "checkpoint");
    }
    load(snap);
    for (int u = 0; u < GIDE_UNITS; u++)
        TEST_ASSERT_EQUAL_INT_MESSAGE(1234 + u, ftell(g_gide.drive[u].img.fp), "snapshot");
    g_bytes_unref(snap);
    snapshot_raw_free(raw);
}

/** @brief Checkpoint s rozdělaným zápisem nad obrazem, který je teď chráněný: zápis skončí ABRT. */
static void test_checkpoint_readonly_aborts(void)
{
    connect_ab();
    command(0, 5, 1, 0x30);
    feed(200, 0xCC);
    st_SNAPSHOT_RAW *raw = save_ckpt();
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, true));
    load_ckpt_logged(raw);
    TEST_ASSERT_EQUAL_HEX8(0x51, in(0x8F));
    TEST_ASSERT_EQUAL_HEX8(0x04, in(0x89));
    command(0, 5, 1, 0x30);
    TEST_ASSERT_EQUAL_HEX8(0x51, in(0x8F));
    snapshot_raw_free(raw);
}

/** @brief Checkpoint s diskem, jehož obraz chybí nebo má jinou velikost: slot je bez disku. */
static void test_checkpoint_without_image(void)
{
    connect_ab();
    command(0, 5, 1, 0x30);
    feed(200, 0xCC);
    st_SNAPSHOT_RAW *raw = save_ckpt();
    gide_drive_close(0);
    load_ckpt_logged(raw);
    assert_drop_warning(0, "not open");
    assert_notice(NULL);
    TEST_ASSERT_EQUAL_UINT32(0, g_gide.card.ata.unit[0].total_sectors);
    TEST_ASSERT_EQUAL_UINT32(1008, g_gide.card.ata.unit[1].total_sectors);
    feed(512, 0xEE);
    assert_image_untouched(s_a, IMG_LEN, SEED_A);

    char *c = make_image("c.img", IMG_LEN * 2, 0x33);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, c));
    load_ckpt_logged(raw);
    assert_drop_warning(0, "different size");
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_UINT32(0, g_gide.card.ata.unit[0].total_sectors);
    feed(512, 0xEE);
    assert_image_untouched(c, IMG_LEN * 2, 0x33);
    snapshot_raw_free(raw);
    g_free(c);
}

/** @brief Startovní snapshot záznamu: jiná cesta obrazu nevadí a rozdělaný zápis pokračuje. */
static void test_replay_load_ignores_path(void)
{
    connect_ab();
    command(0, 5, 1, 0x30);
    feed(200, 0xCC);
    GBytes *snap = save();
    char *t = make_image("temp.img", IMG_LEN, SEED_A);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_open_temp(0, t, false));
    snapshot_media_set_replay_load(true);
    load(snap);
    snapshot_media_set_replay_load(false);
    TEST_ASSERT_EQUAL_STRING(t, gide_drive_open_path(0));
    feed(312, 0xDD);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x8F));
    command(0, 5, 1, 0x20);
    for (int i = 0; i < 512; i++) TEST_ASSERT_EQUAL_HEX8(i < 200 ? 0xCC : 0xDD, in(0x88));
    gide_drive_close(0);
    assert_image_untouched(s_a, IMG_LEN, SEED_A);
    g_bytes_unref(snap);
    g_free(t);
}


/* ------------------------------------------------------------------ */
/* Připojení karty jen pro běh                                         */
/* ------------------------------------------------------------------ */

/** @brief Snapshot bez karty ji odpojí, zavře obrazy a ohlásí to; INI dál říká připojená. Checkpoint mlčí. */
static void test_old_snapshot_disconnects(void)
{
    GBytes *snap = save();
    st_SNAPSHOT_RAW *raw = save_ckpt();
    connect_ab();
    load_ckpt_logged(raw);
    TEST_ASSERT_EQUAL_UINT(0, g_gide.connected);
    assert_notice(NULL);
    snapshot_raw_free(raw);
    gide_set_connected(true);
    TEST_ASSERT_NOT_NULL(gide_drive_open_path(1));
    load(snap);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_shown, "You can connect the disconnected devices"), s_shown);
    assert_notice("GIDE card: not connected in the snapshot, it was disconnected\n"
                  "GIDE HDD0: empty (a.img was disconnected)\n"
                  "GIDE HDD1: empty (b.img was disconnected)");
    TEST_ASSERT_EQUAL_UINT(0, g_gide.connected);
    TEST_ASSERT_EQUAL_HEX8(GHOST, in(0x8F));
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_NULL(gide_drive_open_path(1));
    assert_ini("connected = 1");
    assert_ini("a.img");
    load(snap);
    assert_notice(NULL); /* už není co odpojit */
    assert_ini("connected = 1");
    /* karta bez disků */
    gide_drive_eject(0);
    gide_drive_eject(1);
    gide_set_connected(true);
    load(snap);
    assert_notice("GIDE card: not connected in the snapshot, it was disconnected");
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_shown, "You can connect the disconnected devices"), s_shown);
    g_bytes_unref(snap);
}

/**
 * @brief Střídání snapshotů s kartou (základna 30h) a bez ní: základna ze snapshotu po něm nezůstane.
 *
 * INI má kartu připojenou na 90h. Po snapshotu bez karty ji uživatel připojí zpět na 90h a jeho
 * další volby se uloží, i když se rovnají hodnotám ze snapshotu.
 */
static void test_alternating_snapshots(void)
{
    GBytes *without = save();
    gide_set_base(0x30);
    gide_set_connected(true);
    GBytes *with = save();
    restart_with_ini("[GIDE]\nconnected = 1\nbase = 0x90\nhdd0_filepath = a.img\n");
    for (int i = 0; i < 2; i++) {
        load_logged(with);
        TEST_ASSERT_EQUAL_HEX(0x30, g_gide.port_match);
        TEST_ASSERT_EQUAL_HEX8(0xFF, in(0x3F));
        load_logged(without);
        TEST_ASSERT_EQUAL_UINT(0, g_gide.connected);
        TEST_ASSERT_EQUAL_HEX8(GHOST, in(0x3F));
        TEST_ASSERT_EQUAL_HEX(0x90, g_gide.base);
        if (i) { /* poprvé bez uložení mezi načteními */
            assert_ini("connected = 1");
            assert_ini("base = 0x90");
        }
    }
    load_logged(with);
    load_logged(without);
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x9F));
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x30));
    assert_ini("connected = 1");
    assert_ini("base = 0x30");
    g_bytes_unref(with);
    g_bytes_unref(without);
}

/** @brief Volba uživatele po načtení snapshotu platí a uloží se; nedotčená hodnota v INI zůstane. */
static void test_user_change_after_load(void)
{
    GBytes *without = save();
    gide_set_base(0x30);
    gide_set_connected(true);
    GBytes *with = save();

    restart_with_ini("[GIDE]\nconnected = 0\nbase = 0x90\n");
    load(with);
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x20));
    assert_ini("connected = 0");
    assert_ini("base = 0x20");
    gide_set_connected(false);
    assert_ini("connected = 0");
    gide_set_connected(true);
    assert_ini("connected = 1");
    load(with);
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x40));
    load_logged(without);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(0x40, g_gide.base, "the last choice of the user");
    assert_ini("connected = 1");
    assert_ini("base = 0x40");
    gide_set_connected(true);
    assert_ini("connected = 1");
    gide_set_connected(false);
    assert_ini("connected = 0");

    /* snapshot bez karty zruší i to, co zbylo po dřívějším snapshotu s kartou */
    load(with);
    gide_set_connected(false);
    load(without);
    gide_set_connected(true);
    assert_ini("connected = 1");

    /* uložená volba platí, i když se uživatel vrátí k základně ze snapshotu */
    load(with);
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x20));
    assert_ini("base = 0x20");
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x30));
    load_logged(without);
    TEST_ASSERT_EQUAL_HEX(0x30, g_gide.base);
    g_bytes_unref(with);
    g_bytes_unref(without);
}

/** @brief Snapshot s kartou ji připojí na své základně bez disků; INI si nechá obě hodnoty. */
static void test_connect_from_snapshot(void)
{
    gide_set_base(0x30);
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    out(0x0F35, GIDE_RTC_F_24H | GIDE_RTC_F_STOP);
    out(0x0235, 7);
    GBytes *snap = save();
    restart_with_ini("[GIDE]\nconnected = 0\nbase = 0x90\nhdd0_filepath = a.img\n");
    TEST_ASSERT_EQUAL_UINT(0, g_gide.connected);
    TEST_ASSERT_EQUAL_HEX(0x90, g_gide.base);
    load_logged(snap);
    assert_drop_warning(0, "not open");
    assert_notice("GIDE HDD0: a.img (now: empty)");
    /* nic se neodpojilo: text jako u disket */
    TEST_ASSERT_EQUAL_STRING("The snapshot was saved with different disks:\nGIDE HDD0: a.img (now: empty)\n"
                             "The inserted disks were kept.", s_shown);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_log, "different disks, the inserted disks were kept:"), s_log);
    TEST_ASSERT_EQUAL_UINT(1, g_gide.connected);
    TEST_ASSERT_EQUAL_HEX8((GHOST & 0xF0) | 7, in(0x0235));
    TEST_ASSERT_EQUAL_HEX8(GHOST, in(0x9F));
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xFF, in(0x3F), "a card without disks");
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_TRUE(g_gide.card.rtc.now != NULL && g_gide.card.ata.io.read != NULL);
    assert_ini("connected = 0");
    assert_ini("base = 0x90");
    /* opakované načtení (smyčka Quick Load) původní hodnoty neztratí */
    load_logged(snap);
    assert_ini("connected = 0");
    assert_ini("base = 0x90");
    g_bytes_unref(snap);
}


/* ------------------------------------------------------------------ */
/* Otisk                                                               */
/* ------------------------------------------------------------------ */

/** @brief Otisk je stálý i při běžících hodinách, nezná cesty a pozná fázi, hodiny i ochranu disku. */
static void test_hash_stable(void)
{
    connect_ab();
    g_gide.card.rtc.last_now -= 1000; /* poslední čtení hodin programem bylo dávno */
    char h0[65], h1[65], m0[65], m1[65];
    gide_hash(h0);
    machine_total(0, m0);
    gide_hash(h1);
    machine_total(0, m1);
    TEST_ASSERT_EQUAL_STRING(h0, h1);
    TEST_ASSERT_EQUAL_STRING(m0, m1);

    char *c = make_image("c.img", IMG_LEN, SEED_A); /* týž obsah pod jinou cestou */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, c));
    gide_hash(h1);
    machine_total(0, m1);
    TEST_ASSERT_EQUAL_STRING(h0, h1);
    TEST_ASSERT_EQUAL_STRING(m0, m1);

    in(0x88); /* bez přenosu: změní se jen fáze (záchyty jsou FFh už po zapnutí) */
    gide_hash(h1);
    TEST_ASSERT_TRUE(strcmp(h0, h1) != 0);
    in(0x88);
    gide_hash(h1);
    TEST_ASSERT_EQUAL_STRING(h0, h1);

    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, true));
    gide_hash(h1);
    TEST_ASSERT_TRUE_MESSAGE(strcmp(h0, h1) != 0, "the write protection is visible to the program");
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, false));
    gide_hash(h1);
    TEST_ASSERT_EQUAL_STRING(h0, h1);
    in(0x0085); /* čtení posune číslice na současný čas */
    gide_hash(h1);
    TEST_ASSERT_TRUE(strcmp(h0, h1) != 0);
    g_free(c);
}

/**
 * @brief Text položky se stavem karty.
 * @param snap Archiv.
 * @return Text XML (uvolní volající přes g_free()).
 */
static char *card_xml(GBytes *snap)
{
    gsize n;
    const uint8_t *d = g_bytes_get_data(snap, &n);
    snapshot_io_t *io = snapshot_io_open_read_buffer(d, n);
    TEST_ASSERT_NOT_NULL(io);
    char *xml = NULL;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_xml(io, ENTRY_XML, &xml));
    snapshot_io_close(io);
    return xml;
}

/**
 * @brief Poslední příkaz disku je jen údaj pro debugger: není ve snapshotu ani v otisku a načtení ho zapomene.
 *
 * Neznámé příkazy 01h a 02h skončí stejně (ABRT), stav karty po nich se tedy liší jen tímto údajem.
 */
static void test_last_command_not_stored(void)
{
    static const uint8_t k_cmd[2] = { 0x01, 0x02 };
    char *xml[2], part[2][65], total[2][65];
    GBytes *snap[2];
    connect_ab();
    for (int i = 0; i < 2; i++) {
        command(0, 5, 1, k_cmd[i]);
        TEST_ASSERT_TRUE(g_gide.card.ata.unit[0].cmd_seen);
        TEST_ASSERT_EQUAL_HEX8(k_cmd[i], g_gide.card.ata.unit[0].last_cmd);
        snap[i] = save();
        xml[i] = card_xml(snap[i]);
        gide_hash(part[i]);
        machine_total(MACHINE_HASH_FLAG_INCLUDE_MEDIA, total[i]);
    }
    TEST_ASSERT_EQUAL_STRING(xml[0], xml[1]);
    TEST_ASSERT_EQUAL_STRING(part[0], part[1]);
    TEST_ASSERT_EQUAL_STRING(total[0], total[1]);

    load(snap[1]);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(GIDE_ERR_ABRT, in(0x89), "the rest of the disk state is restored");
    TEST_ASSERT_FALSE_MESSAGE(g_gide.card.ata.unit[0].cmd_seen, "no command is known after the load");
    for (int i = 0; i < 2; i++) {
        g_free(xml[i]);
        g_bytes_unref(snap[i]);
    }
}

/** @brief Obsah obrazů je v otisku stroje jen na vyžádání, podle disku a bez cest. */
static void test_hash_media_content(void)
{
    connect_ab();
    char t0[65], t1[65], c0[65], c1[65];
    machine_total(0, t0);
    machine_total(MACHINE_HASH_FLAG_INCLUDE_MEDIA, c0);

    char *c = make_image("c.img", IMG_LEN, SEED_A);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, c));
    machine_total(MACHINE_HASH_FLAG_INCLUDE_MEDIA, c1);
    TEST_ASSERT_EQUAL_STRING(c0, c1);

    gide_drive_close(0);
    FILE *fp = g_fopen(c, "r+b");
    TEST_ASSERT_NOT_NULL(fp);
    TEST_ASSERT_EQUAL_INT(0, fseek(fp, -1, SEEK_END));
    fputc((uint8_t)~pattern(SEED_A, IMG_LEN - 1), fp);
    fclose(fp);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0));
    machine_total(0, t1);
    machine_total(MACHINE_HASH_FLAG_INCLUDE_MEDIA, c1);
    TEST_ASSERT_EQUAL_STRING(t0, t1);
    TEST_ASSERT_TRUE(strcmp(c0, c1) != 0);

    /* prohozené disky */
    gide_drive_eject(1);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_b));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, s_a));
    machine_total(0, t1);
    machine_total(MACHINE_HASH_FLAG_INCLUDE_MEDIA, c1);
    TEST_ASSERT_EQUAL_STRING(t0, t1);
    TEST_ASSERT_TRUE(strcmp(c0, c1) != 0);
    g_free(c);
}


/* ------------------------------------------------------------------ */
/* Vadná data                                                          */
/* ------------------------------------------------------------------ */

/**
 * @brief Nahradí nebo vynechá první výskyt elementu XML.
 * @param xml   Text (uvolní se, pokud se změní).
 * @param elem  Jméno elementu, s atributem `type` i bez něj.
 * @param value Nový text elementu; NULL = element vynechat i s obsahem.
 * @return Nový text (uvolní volající přes g_free()).
 */
static char *replace_element(char *xml, const char *elem, const char *value)
{
    char *open = g_strdup_printf("<%s type=", elem), *plain = g_strdup_printf("<%s>", elem);
    char *close = g_strdup_printf("</%s>", elem);
    char *from = strstr(xml, open);
    if (!from) from = strstr(xml, plain);
    TEST_ASSERT_NOT_NULL_MESSAGE(from, elem);
    char *to = strstr(from, close);
    TEST_ASSERT_NOT_NULL_MESSAGE(to, elem);
    to += strlen(close);
    *from = '\0';
    char *next = value ? g_strconcat(xml, plain, value, close, to, NULL) : g_strconcat(xml, to, NULL);
    g_free(xml);
    g_free(open);
    g_free(plain);
    g_free(close);
    return next;
}

/**
 * @brief Sestaví archiv s pozměněným stavem karty (registr komponent obsahuje jen "gide").
 * @param snap    Archiv s kartou.
 * @param elem    Element, jehož první výskyt se změní; NULL = žádný.
 * @param value   Nový text elementu; NULL = element se vynechá.
 * @param buf_len Délka položky s buffery; záporná = položka chybí.
 * @return Archiv bez kontrolního součtu (uvolní volající přes g_bytes_unref()).
 */
static GBytes *craft(GBytes *snap, const char *elem, const char *value, int buf_len)
{
    gsize n;
    const uint8_t *d = g_bytes_get_data(snap, &n);
    snapshot_io_t *io = snapshot_io_open_read_buffer(d, n);
    char *manifest = NULL, *xml = NULL;
    uint8_t *buf = g_malloc0(4 * GIDE_SECTOR_SIZE);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_xml(io, "manifest.xml", &manifest));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_xml(io, ENTRY_XML, &xml));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_bin_into(io, ENTRY_BUF, buf, 2 * GIDE_SECTOR_SIZE));
    snapshot_io_close(io);

    char *sum = strstr(manifest, "<checksum"), *sum_end = strstr(manifest, "</checksum>");
    TEST_ASSERT_TRUE(sum && sum_end);
    memset(sum, ' ', (size_t)(sum_end - sum) + strlen("</checksum>"));
    if (elem) xml = replace_element(xml, elem, value);

    io = snapshot_io_open_write_buffer(1);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_xml(io, "manifest.xml", manifest));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_xml(io, ENTRY_XML, xml));
    if (buf_len >= 0)
        TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_bin(io, ENTRY_BUF, buf, (size_t)buf_len));
    uint8_t *made = NULL;
    size_t made_len = 0;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_close_to_buffer(io, &made, &made_len));
    g_free(manifest);
    g_free(xml);
    g_free(buf);
    return g_bytes_new_take(made, made_len);
}

/**
 * @brief Načte vadný archiv nad oběma otevřenými disky a ověří hlášení i výsledek: změnilo se jen
 *        to, co zavření disků (vypnutí a zapnutí karty bez médií), ze snapshotu nic.
 * @param bad   Archiv z craft(); uvolní se.
 * @param error Očekávaný text chyby komponenty, NULL = kterákoli.
 * @param what  Popis případu do hlášení testu.
 */
static void expect_rejected(GBytes *bad, const char *error, const char *what)
{
    st_GIDE want;
    for (int u = 0; u < GIDE_UNITS; u++) TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(u));
    memcpy(&want, &g_gide, sizeof(want));
    for (int u = 0; u < GIDE_UNITS; u++) {
        memset(&want.drive[u].img, 0, sizeof(want.drive[u].img));
        gide_ata_set_media(&want.card.ata, u, 0, false);
    }
    gide_card_power_on(&want.card);
    load_logged(bad);
    g_bytes_unref(bad);
    const char *msg = strstr(s_log, "optional component 'gide': ");
    TEST_ASSERT_NOT_NULL_MESSAGE(msg, what);
    if (error) TEST_ASSERT_NOT_NULL_MESSAGE(strstr(msg, error), what);
    TEST_ASSERT_TRUE_MESSAGE(memcmp(&want, &g_gide, sizeof(want)) == 0, what);
}

/** @brief Hodnota mimo rozsah, nesmyslná kombinace, chybějící položka i krátký buffer: nic se nepřevezme. */
static void test_corrupt_xml(void)
{
    /* První výskyt položky disku je disk 0: čtení sektoru 5, 100 slov a bajt. */
    static const struct {
        const char *elem;  /**< Element, který se změní. */
        const char *value; /**< Nový text, NULL = element chybí. */
    } k_bad[] = {
        { "word_pos", "999" }, { "word_pos", "256" }, { "phase", "7" }, { "phase", "2" },
        { "base", "192" }, { "base", "384" },
        { "selected", "2" }, { "latch_lo", "256" }, { "devctl", "300" },
        { "devctl", "4" }, /* SRST drží a přenos běží */
        { "total_sectors", "1007" }, { "total_sectors", "268435457" }, { "total_sectors", "4294967296" },
        { "heads", "0" }, { "heads", "17" }, { "spt", "0" }, { "cyls", "0" }, { "cyls", "2" }, { "cyls", "65536" },
        { "xfer", "3" },
        { "xfer", "0" }, /* DRQ bez přenosu */
        { "remaining", "0" }, { "remaining", "257" }, { "lba", "1008" }, { "identify", "2" },
        { "identify", "1" }, /* IDENTIFY má jediný sektor */
        { "status", "80" },  /* přenos bez DRQ */
        { "status", "216" }, /* BSY v uloženém registru nebývá */
        { "readonly", "2" }, { "error", "-1" }, { "count", "" }, { "count", "12x" }, { "count", NULL },
        { "filepath", NULL }, { "drive_1", NULL }, { "rtc", NULL },
        { "digit_1", "8" }, { "digit_9", "2" }, { "digit_12", "8" }, { "reg_d", "2" }, { "reg_e", "16" },
        { "reg_f", "16" }, { "last_now", "9223372036854775808" }, { "last_now", "abc" },
    };
    connect_ab();
    command(0, 5, 2, 0x20);
    for (int i = 0; i < 201; i++) in(0x88);
    snapshot_exit();
    snap_gide_register();
    GBytes *snap = save();
    disturb();
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x90));
    for (size_t i = 0; i < G_N_ELEMENTS(k_bad); i++) {
        char *what = g_strdup_printf("%s = %s", k_bad[i].elem, k_bad[i].value ? k_bad[i].value : "(missing)");
        expect_rejected(craft(snap, k_bad[i].elem, k_bad[i].value, 2 * GIDE_SECTOR_SIZE), "XML parse error", what);
        g_free(what);
    }
    expect_rejected(craft(snap, NULL, NULL, GIDE_SECTOR_SIZE), NULL, "short buffer entry");
    expect_rejected(craft(snap, NULL, NULL, 2 * GIDE_SECTOR_SIZE + 1), NULL, "long buffer entry");
    expect_rejected(craft(snap, NULL, NULL, -1), NULL, "missing buffer entry");
    assert_ini("connected = 1");
    assert_ini("base = 0x90");

    /* kontrola metody: krajní platná hodnota projde */
    for (int u = 0; u < GIDE_UNITS; u++) TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(u));
    GBytes *good = craft(snap, "word_pos", "255", 2 * GIDE_SECTOR_SIZE);
    load(good);
    TEST_ASSERT_EQUAL_UINT16(255, g_gide.card.ata.unit[0].word_pos);
    TEST_ASSERT_EQUAL_HEX(0x80, g_gide.port_match);
    g_bytes_unref(good);
    g_bytes_unref(snap);
}

/**
 * @brief Sestaví checkpoint s pozměněným stavem karty.
 * @param raw   Checkpoint s kartou (registr komponent obsahuje jen "gide").
 * @param elem  Element, jehož první výskyt se změní.
 * @param value Nový text elementu.
 * @return Checkpoint (uvolní volající přes snapshot_raw_free()).
 */
static st_SNAPSHOT_RAW *craft_ckpt(const st_SNAPSHOT_RAW *raw, const char *elem, const char *value)
{
    static const char *const k_same[] = { CKPT_HEADER, ENTRY_BUF };
    size_t page_bytes = 0;
    snapshot_io_t *from = snapshot_io_open_read_raw(raw), *to = snapshot_io_open_write_raw(NULL, &page_bytes);
    for (size_t i = 0; i < G_N_ELEMENTS(k_same); i++) {
        uint8_t *data = NULL;
        size_t len = 0;
        TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_bin(from, k_same[i], &data, &len));
        TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_bin(to, k_same[i], data, len));
        g_free(data);
    }
    char *xml = NULL;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_read_xml(from, ENTRY_XML, &xml));
    xml = replace_element(xml, elem, value);
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_write_xml(to, ENTRY_XML, xml));
    g_free(xml);
    snapshot_io_close(from);
    st_SNAPSHOT_RAW *made = NULL;
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_io_close_to_raw(to, &made));
    return made;
}

/**
 * @brief Po odmítnutém načtení jsou oba disky pryč, data programu nikam nedojdou a INI se nezměnilo.
 * @param error Začátek hlášení správce snapshotů.
 */
static void expect_disks_closed(const char *error)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_log, error), s_log);
    TEST_ASSERT_EQUAL_UINT(1, g_gide.connected);
    TEST_ASSERT_EQUAL_HEX(0x80, g_gide.port_match);
    feed(512, 0xEE);
    for (int u = 0; u < GIDE_UNITS; u++) {
        TEST_ASSERT_NULL(gide_drive_open_path(u));
        command(u, 5, 1, 0x30);
        feed(512, 0xEE);
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xFF, in(0x8F), "a card without disks");
    }
    assert_image_untouched(s_a, IMG_LEN, SEED_A);
    assert_image_untouched(s_b, IMG_LEN, SEED_B);
    assert_ini("connected = 1");
    assert_ini("a.img");
    assert_ini("b.img");
}

/**
 * @brief Odmítnutý stav karty: paměť a procesor už jsou ze snapshotu, disky se proto odpojí
 *        i s rozdělaným zápisem. Uživateli to řekne zpráva, checkpoint mlčí; disky jdou vrátit.
 */
static void test_rejected_load_closes_disks(void)
{
    connect_ab();
    snapshot_exit();
    snap_gide_register();
    GBytes *snap = save();
    st_SNAPSHOT_RAW *raw = save_ckpt();

    command(0, 5, 1, 0x30);
    feed(201, 0xCC);
    GBytes *bad = craft(snap, "phase", "7", 2 * GIDE_SECTOR_SIZE);
    load_logged(bad);
    /* jména se shodují, ukazuje se proto celá cesta */
    char *want = g_strdup_printf("GIDE HDD0: %s (%s was disconnected)\nGIDE HDD1: %s (%s was disconnected)", s_a, s_a,
                                 s_b, s_b);
    assert_notice(want);
    g_free(want);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_shown, "You can connect the disconnected devices"), s_shown);
    expect_disks_closed("optional component 'gide': ");
    load_logged(bad);
    assert_notice(NULL); /* už není co odpojit */

    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(1));
    command(1, 7, 1, 0x20);
    expect_data(SEED_B, 7 * 512, 10);
    command(0, 5, 1, 0x30);
    feed(201, 0xCC);
    st_SNAPSHOT_RAW *bad_raw = craft_ckpt(raw, "phase", "7");
    load_ckpt_logged(bad_raw);
    assert_notice(NULL);
    expect_disks_closed("optional component 'gide': ");

    snapshot_raw_free(bad_raw);
    snapshot_raw_free(raw);
    g_bytes_unref(bad);
    g_bytes_unref(snap);
}

/** @brief Načtení snapshotu ve vlastním vlákně. */
typedef struct st_LOADER {
    GBytes *snap;         /**< Archiv (patří testu). */
    gint done;            /**< 1 = načtení skončilo (atomicky). */
    bool lock_left;       /**< Vlákno po načtení dál drželo zámek stavu zařízení. */
    en_SNAPSHOT_RESULT r; /**< Výsledek načtení. */
} st_LOADER;

/**
 * @brief Vlákno testu: načte snapshot; zapomenutý zámek ohlásí a uvolní.
 * @param user st_LOADER.
 */
static gpointer loader_thread(gpointer user)
{
    st_LOADER *l = user;
    gsize n;
    const uint8_t *d = g_bytes_get_data(l->snap, &n);
    l->r = snapshot_load_from_buffer(d, n);
    l->lock_left = device_state_lock_held();
    if (l->lock_left) device_state_unlock();
    g_atomic_int_set(&l->done, 1);
    return NULL;
}

/**
 * @brief Načtení, které zavírá oba disky, počká na zámek stavu zařízení, nechá ho volný, a drží-li
 *        ho volající, nečeká a nechá mu ho.
 * @param snap Archiv; uvolní se.
 * @param what Popis případu do hlášení testu.
 */
static void expect_load_locks(GBytes *snap, const char *what)
{
    st_LOADER l = { .snap = snap };
    connect_ab();
    st_GIDE before;
    memcpy(&before, &g_gide, sizeof(before));
    int saved = capture_begin();
    device_state_lock();
    GThread *t = g_thread_new("snap_gide", loader_thread, &l);
    g_usleep(100000);
    const gint early = g_atomic_int_get(&l.done);
    const bool same = memcmp(&before, &g_gide, sizeof(before)) == 0;
    device_state_unlock();
    g_thread_join(t);
    capture_end(saved);
    TEST_ASSERT_TRUE_MESSAGE(same && !early, what);
    TEST_ASSERT_EQUAL_INT_MESSAGE(SNAPSHOT_OK, l.r, what);
    TEST_ASSERT_FALSE_MESSAGE(l.lock_left, what);
    for (int u = 0; u < GIDE_UNITS; u++) TEST_ASSERT_NULL_MESSAGE(gide_drive_open_path(u), what);

    connect_ab();
    device_state_lock();
    load_logged(snap);
    const bool held = device_state_lock_held();
    device_state_unlock();
    TEST_ASSERT_TRUE_MESSAGE(held, what);
    TEST_ASSERT_NULL_MESSAGE(gide_drive_open_path(0), what);
    g_bytes_unref(snap);
}

/** @brief Cesty a obrazy čte vlákno UI pod zámkem: načtení s jinými disky, bez karty i vadné je pod ním mění. */
static void test_load_takes_lock(void)
{
    /* jen tato komponenta, aby na zámek nečekala jiná dřív */
    snapshot_exit();
    snap_gide_register();
    expect_load_locks(save(), "without the card");
    gide_set_connected(false);
    gide_drive_eject(0);
    gide_drive_eject(1);
    gide_set_connected(true);
    GBytes *empty = save();
    GBytes *bad = craft(empty, "phase", "7", 2 * GIDE_SECTOR_SIZE);
    expect_load_locks(empty, "a card without disks");
    expect_load_locks(bad, "damaged");
}


/**
 * @brief Spustí jádro MZ-800 a testy.
 * @return Počet selhání.
 */
int main(void)
{
    mztest_init();
    s_dir = mztest_tmpdir_make("snap_card_XXXXXX");
    if (!s_dir) return 1;
    UNITY_BEGIN();
    RUN_TEST(test_absent_when_disconnected);
    RUN_TEST(test_roundtrip_mid_read);
    RUN_TEST(test_roundtrip_all_fields);
    RUN_TEST(test_roundtrip_rtc);
    RUN_TEST(test_roundtrip_srst_held);
    RUN_TEST(test_user_load_aborts_write);
    RUN_TEST(test_user_load_other_disk);
    RUN_TEST(test_user_load_swapped_disks);
    RUN_TEST(test_user_load_one_disk_dropped);
    RUN_TEST(test_user_load_resized_disk);
    RUN_TEST(test_user_load_same_file_other_path);
    RUN_TEST(test_load_empty_slot_closes_disk);
    RUN_TEST(test_checkpoint_restores_write);
    RUN_TEST(test_load_keeps_open_file);
    RUN_TEST(test_checkpoint_readonly_aborts);
    RUN_TEST(test_checkpoint_without_image);
    RUN_TEST(test_replay_load_ignores_path);
    RUN_TEST(test_old_snapshot_disconnects);
    RUN_TEST(test_connect_from_snapshot);
    RUN_TEST(test_alternating_snapshots);
    RUN_TEST(test_user_change_after_load);
    RUN_TEST(test_hash_stable);
    RUN_TEST(test_last_command_not_stored);
    RUN_TEST(test_hash_media_content);
    RUN_TEST(test_corrupt_xml);
    RUN_TEST(test_rejected_load_closes_disks);
    RUN_TEST(test_load_takes_lock);
    int failures = UNITY_END();
    mztest_teardown();
    return mztest_tmpdir_finish(failures);
}
