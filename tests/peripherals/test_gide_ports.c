/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_gide_ports.c
 * @brief Testy zařízení GIDE (gide.h) přes obsluhu portů MZ-800.
 *
 * Odpojená karta jako nepřipojený port a beze stopy v otisku stroje, stav disku
 * a nebuzené bity, povolené základny, INI včetně vadných hodnot, chybějící obraz,
 * jeden zapisovatel na soubor (druhý disk GIDE, IDE8, FDD oběma směry), zavření,
 * vysunutí a znovuotevření disku, dočasné obrazy, připojení jen pro běh, čítač
 * zápisů na média, RESET stroje, kolize "Save as" a čas RTC z hostitele i ze záznamu
 * vstupů.
 *
 * Všechny soubory leží v dočasném adresáři testu, karta má vlastní dočasné INI.
 */

#include "mztest.h"
#include "mztest_tmpdir.h"

#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "cfgmain.h"
#include "device_request.h"
#include "media_exit.h"
#include "media_unsaved.h"
#include "media_writes.h"
#include "emulator/emulator.h"
#include "emulator/replay.h"
#include "emulator/machine_hash.h"
#include "debugger/trace/iorqlog.h"
#include "hw-generic/cmt/cmt.h"
#include "hw-generic/devbus/devbus.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/gdg/gdg.h"
#include "hw-generic/gide/gide.h"
#include "hw-generic/ide8/ide8.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/romdisk/romdisk.h"
#include "libs/cfgfile/cfgroot.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/generic_driver.h"
#include "libs/generic_driver/memory_driver.h"
#include "mzarch/mzarch.h"
#include "mzarch/mz800/mz800_iorq.h"
#include "snapshot/snapshot_config.h"

/** @brief Délka nejmenšího obrazu disku (1008 sektorů). */
#define IMG_LEN 516096u
/** @brief Hodnota ducha sběrnice v testech. */
#define GHOST 0x5Au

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
/** @brief Cesty dvou obrazů disků (A = výplň 11h, B = výplň 22h). */
static char *s_a, *s_b;


/* ------------------------------------------------------------------ */
/* Pomocné funkce                                                      */
/* ------------------------------------------------------------------ */

/**
 * @brief IN z portu přes obsluhu portů MZ-800; duch sběrnice je GHOST, značka trasování "obsloužený".
 * @param port Adresa portu (A15 až A0).
 * @return Přečtený bajt.
 */
static uint8_t in(uint16_t port)
{
    g_mzarch_main.regDBUS_latch = GHOST;
    g_tracelog_iorq_unconnected = 0;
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
 * @brief Založí soubor vyplněný jedním bajtem.
 * @param name Jméno v dočasném adresáři.
 * @param len  Délka.
 * @param fill Výplň.
 * @return Cesta (uvolní volající přes g_free()).
 */
static char *make_file(const char *name, size_t len, uint8_t fill)
{
    char *path = g_build_filename(s_dir, name, NULL);
    char *data = g_malloc(len);
    memset(data, fill, len);
    TEST_ASSERT_TRUE(g_file_set_contents(path, data, (gssize)len, NULL));
    g_free(data);
    return path;
}

/**
 * @brief Bajt souboru na disku hostitele.
 * @param path Cesta.
 * @param off  Pozice.
 * @return Hodnota bajtu.
 */
static uint8_t file_byte(const char *path, long off)
{
    FILE *fp = g_fopen(path, "rb");
    TEST_ASSERT_NOT_NULL(fp);
    TEST_ASSERT_EQUAL_INT(0, fseek(fp, off, SEEK_SET));
    int c = fgetc(fp);
    fclose(fp);
    return (uint8_t)c;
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

/** @brief Uloží dočasné INI a vrátí jeho text (uvolní volající přes g_free()). */
static char *saved_ini(void)
{
    char *txt = NULL;
    cfgroot_save(g_cfgmain);
    TEST_ASSERT_TRUE(g_file_get_contents(s_ini, &txt, NULL, NULL));
    return txt;
}

/**
 * @brief Nastaví adresu LBA a vyšle příkaz na jeden sektor (základna 80h).
 * @param unit Disk 0 nebo 1.
 * @param lba  Sektor (do 255).
 * @param cmd  Příkaz ATA.
 */
static void command(int unit, uint8_t lba, uint8_t cmd)
{
    out(0x8E, (uint8_t)(0xE0 | (unit << 4)));
    out(0x8A, 1);
    out(0x8B, lba);
    out(0x8C, 0);
    out(0x8D, 0);
    out(0x8F, cmd);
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

/** @brief Zastaví hodiny karty (základna 80h) a nastaví jednotky minut na 7 (poznávací stav RTC). */
static void rtc_mark(void)
{
    out(0x0F85, GIDE_RTC_F_24H | GIDE_RTC_F_STOP);
    out(0x0285, 7);
}

/**
 * @brief Ověří, že hodiny drží stav z rtc_mark().
 * @param base Základna karty.
 */
static void rtc_check_mark(uint8_t base)
{
    TEST_ASSERT_EQUAL_HEX8((GHOST & 0xF0) | GIDE_RTC_F_24H | GIDE_RTC_F_STOP, in((uint16_t)(0x0F05 | base)));
    TEST_ASSERT_EQUAL_HEX8((GHOST & 0xF0) | 7, in((uint16_t)(0x0205 | base)));
}

/**
 * @brief Převede číslice RTC na sekundy od 1970 bez pásma.
 * @param d Registry 0 až 0Ch (dolní čtyři bity).
 * @return Čas v sekundách.
 */
static int64_t digits_to_seconds(const uint8_t d[13])
{
    int year = d[11] * 10 + d[10];
    GDateTime *t = g_date_time_new_utc(year < 70 ? 2000 + year : 1900 + year, d[9] * 10 + d[8], d[7] * 10 + d[6],
                                       (d[5] & 3) * 10 + d[4], d[3] * 10 + d[2], d[1] * 10 + d[0]);
    TEST_ASSERT_NOT_NULL(t);
    int64_t v = g_date_time_to_unix(t);
    g_date_time_unref(t);
    return v;
}

/** @brief Čas RTC přečtený programem (základna 80h). */
static int64_t rtc_seconds(void)
{
    uint8_t d[13];
    for (unsigned i = 0; i < 13; i++) d[i] = in((uint16_t)((i << 8) | 0x85)) & 0x0F;
    return digits_to_seconds(d);
}

/** @brief Čas RTC, který ukazuje peek (základna 80h). */
static int64_t peek_seconds(void)
{
    uint8_t d[13], driven;
    for (unsigned i = 0; i < 13; i++) {
        TEST_ASSERT_TRUE(gide_port_peek((uint16_t)((i << 8) | 0x85), &d[i], &driven));
        d[i] &= 0x0F;
    }
    return digits_to_seconds(d);
}

/** @brief Místní čas hostitele jako sekundy od 1970 bez pásma. */
static int64_t host_seconds(void)
{
    GDateTime *n = g_date_time_new_now_local();
    int64_t v = g_date_time_to_unix(n) + g_date_time_get_utc_offset(n) / G_TIME_SPAN_SECOND;
    g_date_time_unref(n);
    return v;
}

/**
 * @brief Otisk celého stroje bez obsahu médií (duch sběrnice = GHOST).
 * @return Otisk hex (uvolní volající přes g_free()).
 */
static char *machine_total(void)
{
    st_MACHINE_HASH *h = g_new0(st_MACHINE_HASH, 1);
    g_mzarch_main.regDBUS_latch = GHOST;
    machine_hash_compute(MACHINE_HASH_ALL_PARTS, 0, h);
    char *r = g_strdup(h->total);
    g_free(h);
    return r;
}

/**
 * @brief Založí obraz DSK, jehož délka vyhoví i kartě GIDE (119 stop po 16 x 256 B = 518144 B).
 * @return Cesta (uvolní volající přes g_free()).
 */
static char *make_dsk(void)
{
    st_HANDLER h;
    memset(&h, 0, sizeof(h));
    TEST_ASSERT_NOT_NULL(generic_driver_open_memory(&h, &g_memory_driver_realloc, 1024));
    st_DSK_DESCRIPTION *desc = (st_DSK_DESCRIPTION *)g_malloc0(dsk_tools_compute_description_size(1));
    desc->tracks = 119;
    desc->sides = 1;
    desc->count_rules = 1;
    dsk_tools_assign_description(desc, 0, 0, 16, DSK_SECTOR_SIZE_256, DSK_SEC_ORDER_NORMAL, NULL, 0xFF);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, dsk_tools_create_image(&h, desc));
    g_free(desc);
    char *path = g_build_filename(s_dir, "shared.dsk", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *)h.spec.memspec.ptr, (gssize)h.spec.memspec.size, NULL));
    TEST_ASSERT_EQUAL_size_t(518144, h.spec.memspec.size);
    generic_driver_close(&h);
    return path;
}

/**
 * @brief Vloží disketu do FDD 0 v paměťovém režimu; volby mechaniky jsou v kořeni konfigurace platformy.
 * @param path     Obraz DSK.
 * @param readonly Volba Read-only mechaniky.
 */
static void mount_fdd(char *path, int readonly)
{
    g_cfgmain = s_saved_root;
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, readonly);
    fdc_mount_dskfile(&g_fdc[FDC0], 0, path);
    g_cfgmain = s_tmp_root;
    TEST_ASSERT_TRUE(g_fdc[FDC0].drive[0].mounted);
    TEST_ASSERT_EQUAL_INT(readonly, g_fdc[FDC0].drive[0].user_readonly);
}

/** @brief Čerstvé obrazy A a B, prázdné dočasné INI, cfg_dir v dočasném adresáři, karta odpojená. */
void setUp(void)
{
    s_saved_root = g_cfgmain;
    s_ini = g_build_filename(s_dir, "gide.ini", NULL);
    s_a = make_file("a.img", IMG_LEN, 0x11);
    s_b = make_file("b.img", IMG_LEN, 0x22);
    s_saved_cfg_dir = g_sdlapp->paths->cfg_dir;
    g_sdlapp->paths->cfg_dir = g_strdup(s_dir);
    restart_with_ini(NULL);
}

/** @brief Zavře disky všech zařízení a vrátí původní konfiguraci; zapomenutý zámek je chyba. */
void tearDown(void)
{
    gide_exit();
    const bool lock_left = device_state_lock_held();
    if (lock_left) device_state_unlock();
    ide8_drive_close_image(&g_ide8.drive[IDE8_DRIVE_MASTER]);
    g_cfgmain = s_saved_root;
    fdc_umount(&g_fdc[FDC0], 0);
    cfgroot_destroy(s_tmp_root);
    s_tmp_root = NULL;
    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = s_saved_cfg_dir;
    g_free(s_ini);
    g_free(s_a);
    g_free(s_b);
    TEST_ASSERT_FALSE_MESSAGE(lock_left, "the device state lock was not released");
}


/* ------------------------------------------------------------------ */
/* Porty                                                               */
/* ------------------------------------------------------------------ */

/** @brief Start stroje kartu registruje (sekce INI `[GIDE]` v kořeni, který založila platforma). */
static void test_platform_registers_card(void)
{
    TEST_ASSERT_NOT_NULL(cfgroot_get_module_by_name(s_saved_root, "GIDE"));
}

/**
 * @brief Vlákno testu: zavolá funkci bez parametrů.
 * @param user Ukazatel na ukazatel na funkci.
 * @return NULL; jiná hodnota = funkce nechala zámek stavu zařízení zamčený (tady se uvolní).
 */
static gpointer call_thread(gpointer user)
{
    (*(void (**)(void))user)();
    if (!device_state_lock_held()) return NULL;
    device_state_unlock();
    return user;
}

/**
 * @brief Zavolá funkci v jiném vlákně při drženém zámku stavu zařízení a ověří, že disky mění až po něm.
 * @param fn   gide_init() nebo gide_exit().
 * @param what Popis do hlášení testu.
 */
static void expect_waits_for_lock(void (*fn)(void), const char *what)
{
    st_GIDE before;
    memcpy(&before, &g_gide, sizeof(before));
    device_state_lock();
    GThread *t = g_thread_new("gide_lock", call_thread, &fn);
    g_usleep(100000);
    const bool same = memcmp(&before, &g_gide, sizeof(before)) == 0;
    device_state_unlock();
    const bool left = g_thread_join(t) != NULL;
    TEST_ASSERT_TRUE_MESSAGE(same, what);
    TEST_ASSERT_FALSE_MESSAGE(left, what);
}

/** @brief Okna kreslí i při startu a úklidu emulátoru: cesty a obrazy se tu mění pod zámkem stavu zařízení. */
static void test_init_and_exit_take_lock(void)
{
    connect_ab();
    g_free(saved_ini());
    expect_waits_for_lock(gide_exit, "exit");
    TEST_ASSERT_NULL(g_gide.drive[0].filepath);
    cfgroot_destroy(s_tmp_root);
    g_cfgmain = s_tmp_root = cfgroot_new(s_ini);
    expect_waits_for_lock(gide_init, "init");
    TEST_ASSERT_EQUAL_STRING(s_a, gide_drive_open_path(0));

    device_state_lock(); /* drženému zámku volání nevadí */
    gide_exit();
    const bool held = device_state_lock_held();
    device_state_unlock();
    TEST_ASSERT_TRUE(held);
}

/** @brief Odpojená karta: porty čtou ducha jako nepřipojené, otisk stroje nezná ani inicializaci, ani připojení a odpojení. */
static void test_disconnected_is_ghost(void)
{
    for (unsigned p = 0x80; p <= 0x8F; p++) {
        TEST_ASSERT_EQUAL_HEX8(GHOST, in((uint16_t)p));
        TEST_ASSERT_EQUAL_INT(1, g_tracelog_iorq_unconnected);
        g_tracelog_iorq_unconnected = 0;
        out((uint16_t)p, 0);
        TEST_ASSERT_EQUAL_INT(1, g_tracelog_iorq_unconnected);
    }
    uint8_t v = 0, driven = 0;
    TEST_ASSERT_FALSE(gide_port_peek(0x8F, &v, &driven));
    for (unsigned p = 0; p < 0x100; p++) TEST_ASSERT_FALSE(GIDE_TEST_PORT(p));

    gide_exit();
    char *before = machine_total();
    restart_with_ini(NULL);
    char *after = machine_total();
    TEST_ASSERT_EQUAL_STRING(before, after);
    g_free(after);
    connect_ab();
    gide_set_connected(false);
    after = machine_total();
    TEST_ASSERT_EQUAL_STRING(before, after);
    g_free(after);
    g_free(before);
    TEST_ASSERT_EQUAL_HEX8(GHOST, in(0x8F));
}

/** @brief Připojená karta budí offsety 5 až 15, offsety 0 až 4 zůstávají nepřipojené, RTC budí jen dolní čtyři bity. */
static void test_connected_reads_status(void)
{
    connect_ab();
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x8F));
    TEST_ASSERT_EQUAL_INT(0, g_tracelog_iorq_unconnected);
    g_tracelog_iorq_unconnected = 1; /* značku obsloužení dává čtení samo, nespoléhá na volajícího */
    (void)port_read_cb(NULL, 0x8F, NULL);
    TEST_ASSERT_EQUAL_INT(0, g_tracelog_iorq_unconnected);
    TEST_ASSERT_EQUAL_HEX8(GHOST, in(0x84));
    TEST_ASSERT_EQUAL_INT(1, g_tracelog_iorq_unconnected);
    TEST_ASSERT_EQUAL_HEX8(GHOST, in(0x83));
    TEST_ASSERT_EQUAL_INT(1, g_tracelog_iorq_unconnected);
    TEST_ASSERT_EQUAL_HEX8(GHOST, in(0x9F));
    TEST_ASSERT_EQUAL_INT(1, g_tracelog_iorq_unconnected);
    rtc_mark();
    TEST_ASSERT_EQUAL_HEX8((GHOST & 0xF0) | 7, in(0x0285));
    TEST_ASSERT_EQUAL_INT(0, g_tracelog_iorq_unconnected);
    out(0x84, 1);
    TEST_ASSERT_EQUAL_INT(1, g_tracelog_iorq_unconnected);
    out(0x8A, 1);
    TEST_ASSERT_EQUAL_INT(0, g_tracelog_iorq_unconnected);
}

/** @brief Falešný latch platformy pro devbus. */
static uint8_t fake_latch(void)
{
    return 0xC3;
}

/** @brief Falešný adaptér devbus bez statických portů. */
static bool fake_static(uint8_t p)
{
    (void)p;
    return false;
}

/** @brief Falešný přepočet háčků CPU (devbus ho vyžaduje). */
static void fake_hooks(void)
{
}

/** @brief Adaptér devbus, který dodává jen hodnotu nebuzené sběrnice. */
static const st_DEVBUS_ARCH_OPS s_ops = {
    .platform = DEVBUS_PLATFORM_MZ700,
    .port_is_static = fake_static,
    .hooks_changed = fake_hooks,
    .bus_latch = fake_latch,
};

/** @brief S inicializovaným devbus (MZ-700) jdou nebuzené bity RTC z devbus_idle_byte(). */
static void test_idle_bits_from_devbus(void)
{
    gide_set_connected(true);
    rtc_mark();
    devbus_init(&s_ops);
    TEST_ASSERT_TRUE(devbus_is_initialized());
    uint8_t v = in(0x0285);
    devbus_exit();
    TEST_ASSERT_EQUAL_HEX8(0xC7, v);
    TEST_ASSERT_EQUAL_HEX8((GHOST & 0xF0) | 7, in(0x0285));
}

/** @brief Peek vrací totéž co čtení, nic nemění a hlásí buzené bity. */
static void test_peek(void)
{
    uint8_t v = 0, driven = 0;
    char *p = make_file("word.img", IMG_LEN, 0);
    FILE *fp = g_fopen(p, "r+b");
    TEST_ASSERT_NOT_NULL(fp);
    fputc(0x34, fp);
    fputc(0x12, fp);
    fclose(fp);
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, p));
    command(0, 0, 0x20);
    for (int i = 0; i < 2; i++) {
        TEST_ASSERT_TRUE(gide_port_peek(0x88, &v, &driven));
        TEST_ASSERT_EQUAL_HEX8(0x34, v);
        TEST_ASSERT_EQUAL_HEX8(0xFF, driven);
    }
    TEST_ASSERT_EQUAL_HEX8(0x34, in(0x88));
    TEST_ASSERT_TRUE(gide_port_peek(0x8F, &v, &driven));
    TEST_ASSERT_EQUAL_HEX8(0x58, v);
    TEST_ASSERT_EQUAL_HEX8(0x12, in(0x88));
    rtc_mark();
    g_mzarch_main.regDBUS_latch = GHOST;
    TEST_ASSERT_TRUE(gide_port_peek(0x0285, &v, &driven));
    TEST_ASSERT_EQUAL_HEX8((GHOST & 0xF0) | 7, v);
    TEST_ASSERT_EQUAL_HEX8(0x0F, driven);
    TEST_ASSERT_FALSE(gide_port_peek(0x84, &v, &driven));
    TEST_ASSERT_EQUAL_HEX8(0x00, driven);
    driven = 0xAA;
    TEST_ASSERT_FALSE(gide_port_peek(0x9F, &v, &driven));
    TEST_ASSERT_EQUAL_HEX8(0x00, driven);
    g_free(p);
}


/* ------------------------------------------------------------------ */
/* Základna a INI                                                      */
/* ------------------------------------------------------------------ */

/** @brief Změna základny přesune porty a zapne kartu znovu, hodiny a disky zůstanou. */
static void test_base_change(void)
{
    connect_ab();
    rtc_mark();
    command(0, 3, 0x30);
    feed(511, 0xEE);
    TEST_ASSERT_EQUAL_UINT8(1, g_gide.card.phase);
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x20));
    TEST_ASSERT_EQUAL_HEX8(GHOST, in(0x8F));
    TEST_ASSERT_EQUAL_INT(1, g_tracelog_iorq_unconnected);
    TEST_ASSERT_EQUAL_UINT8(0, g_gide.card.phase);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x2F));
    for (int i = 0; i < 512; i++) out(0x28, 0xEE);
    TEST_ASSERT_EQUAL_HEX8(0x11, file_byte(s_a, 3 * 512));
    rtc_check_mark(0x20);
    char *ini = saved_ini();
    TEST_ASSERT_NOT_NULL(strstr(ini, "base = 0x20"));
    g_free(ini);
    /* odpojené kartě se základna jen uloží */
    gide_set_connected(false);
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x40));
    TEST_ASSERT_EQUAL_HEX8(GHOST, in(0x4F));
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x4F));
}

/** @brief Nepovolené základny se odmítnou beze změny, povolené projdou (A0h jen MZ-700). */
static void test_base_rejected(void)
{
    static const unsigned bad[] = { 0x00, 0xA0, 0xC0, 0x85, 0x50, 0x60, 0x70, 0xD0, 0xE0, 0xF0, 0x100, 0x180, 0x81 };
    static const unsigned good[] = { 0x10, 0x20, 0x30, 0x40, 0x90, 0xB0, 0x80 };
    connect_ab();
    for (size_t i = 0; i < G_N_ELEMENTS(bad); i++) {
        TEST_ASSERT_FALSE(gide_base_is_allowed(bad[i]));
        TEST_ASSERT_EQUAL_INT(-1, gide_set_base(bad[i]));
        TEST_ASSERT_EQUAL_HEX(0x80, g_gide.base);
        TEST_ASSERT_EQUAL_HEX8(0x50, in(0x8F));
    }
    for (size_t i = 0; i < G_N_ELEMENTS(good); i++) {
        TEST_ASSERT_TRUE(gide_base_is_allowed(good[i]));
        TEST_ASSERT_EQUAL_INT(0, gide_set_base(good[i]));
        TEST_ASSERT_EQUAL_HEX8(0x50, in((uint16_t)(good[i] | 0x0F)));
    }
}

/** @brief Nepovolená základna v INI se nahradí 80h, připojení platí; správná se použije. */
static void test_ini_bad_base(void)
{
    restart_with_ini("[GIDE]\nconnected = 1\nbase = 0xC0\n\n");
    TEST_ASSERT_EQUAL_HEX(0x80, g_gide.base);
    TEST_ASSERT_EQUAL_UINT(1, g_gide.connected);
    TEST_ASSERT_EQUAL_HEX8(0xFF, in(0x8F));
    TEST_ASSERT_EQUAL_INT(0, g_tracelog_iorq_unconnected);
    restart_with_ini("[GIDE]\nconnected = 1\nbase = 0x30\n\n");
    TEST_ASSERT_EQUAL_HEX8(0xFF, in(0x3F));
    TEST_ASSERT_EQUAL_INT(0, g_tracelog_iorq_unconnected);
}

/** @brief Výchozí hodnoty INI a uložení voleb uživatele, které příští start použije. */
static void test_ini_roundtrip(void)
{
    char *ini = saved_ini();
    TEST_ASSERT_NOT_NULL(strstr(ini, "connected = 0"));
    TEST_ASSERT_NOT_NULL(strstr(ini, "base = 0x80"));
    g_free(ini);
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, "a.img")); /* relativně k cfg_dir */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, s_b));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(1, true));
    TEST_ASSERT_EQUAL_STRING("a.img", g_gide.drive[0].filepath);
    ini = saved_ini();
    restart_with_ini(ini);
    g_free(ini);
    TEST_ASSERT_EQUAL_UINT(1, g_gide.connected);
    TEST_ASSERT_EQUAL_STRING("a.img", g_gide.drive[0].filepath);
    TEST_ASSERT_EQUAL_STRING(s_b, g_gide.drive[1].filepath);
    TEST_ASSERT_NOT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_NOT_NULL(gide_drive_open_path(1));
    TEST_ASSERT_FALSE(gide_drive_is_readonly(0));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(1));
    TEST_ASSERT_EQUAL_UINT64(IMG_LEN, gide_drive_image_size(0));
}

/** @brief Chybějící obraz při startu: disk vynechán, druhý čte, cesta v INI zůstane. */
static void test_missing_image_at_start(void)
{
    restart_with_ini("[GIDE]\nconnected = 1\nhdd0_filepath = missing.img\nhdd1_filepath = b.img\n\n");
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_UINT64(0, gide_drive_image_size(0));
    TEST_ASSERT_EQUAL_STRING("missing.img", g_gide.drive[0].filepath);
    out(0x8E, 0xE0);
    TEST_ASSERT_EQUAL_HEX8(0x00, in(0x8F));
    command(1, 2, 0x20);
    TEST_ASSERT_EQUAL_HEX8(0x58, in(0x8F));
    TEST_ASSERT_EQUAL_HEX8(0x22, in(0x88));
    char *ini = saved_ini();
    TEST_ASSERT_NOT_NULL(strstr(ini, "missing.img"));
    g_free(ini);
}


/* ------------------------------------------------------------------ */
/* Jeden zapisovatel                                                   */
/* ------------------------------------------------------------------ */

/** @brief Tentýž soubor v obou discích (podruhé jinou cestou): druhý je chráněný, zápis skončí ABRT. */
static void test_same_file_twice(void)
{
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, "./a.img"));
    TEST_ASSERT_FALSE(gide_drive_is_readonly(0));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(1));
    command(1, 0, 0x30);
    TEST_ASSERT_EQUAL_HEX8(0x51, in(0x8F));
    TEST_ASSERT_EQUAL_HEX8(0x04, in(0x89));
    /* znovuvložení zapisovatele samotného ho nechrání před sebou */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    TEST_ASSERT_FALSE(gide_drive_is_readonly(0));
}

/** @brief Obraz, do kterého zapisuje IDE8 nebo FDD, má karta jen pro čtení. */
static void test_ide8_owner(void)
{
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(&g_ide8.drive[IDE8_DRIVE_MASTER], "a.img"));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(0));
    TEST_ASSERT_EQUAL_UINT(0, g_gide.drive[0].want_readonly);
    ide8_drive_close_image(&g_ide8.drive[IDE8_DRIVE_MASTER]);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    TEST_ASSERT_FALSE(gide_drive_is_readonly(0));

    char *dsk = make_dsk();
    mount_fdd(dsk, 0);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, dsk));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(1));
    g_free(dsk);
}

/** @brief Opačný směr: soubor, do kterého zapisuje GIDE, má mechanika FDD chráněný; chráněný disk GIDE nevadí. */
static void test_fdd_sees_gide_writer(void)
{
    char *dsk = make_dsk();
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, dsk));
    mount_fdd(dsk, 0);
    TEST_ASSERT_TRUE(fdc_drive_shared_readonly(&g_fdc[FDC0], 0));
    fdc_umount(&g_fdc[FDC0], 0);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, true));
    mount_fdd(dsk, 0);
    TEST_ASSERT_FALSE(fdc_drive_shared_readonly(&g_fdc[FDC0], 0));
    /* ochranu nejde sejmout, dokud soubor zapisuje FDD */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, false));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(0));
    g_free(dsk);
}

/**
 * @brief Založení obrazu odmítne soubor vloženého média i jen pro čtení (FDD, Quick Disk, druhý Quick Disk), po vyjmutí projde.
 */
static void test_create_refuses_inserted_media(void)
{
    char *dsk = make_dsk();
    mount_fdd(dsk, 0);
    TEST_ASSERT_EQUAL_INT_MESSAGE(GIDE_IMG_ERR_IN_USE, gide_image_create(dsk, 8, true), "FDD, writable");
    fdc_umount(&g_fdc[FDC0], 0);
    mount_fdd(dsk, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(GIDE_IMG_ERR_IN_USE, gide_image_create(dsk, 8, true), "FDD, read-only");
    fdc_umount(&g_fdc[FDC0], 0);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_create(dsk, 8, true));
    g_free(dsk);

    char *qd = make_file("q.mzq", 64 * 1024, 0x42);
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    qdisk_set_write_protected(1);
    (void)qdisk_mount_path(qd, 0);
    TEST_ASSERT_TRUE(g_qdisk.handler_valid);
    TEST_ASSERT_EQUAL_INT_MESSAGE(GIDE_IMG_ERR_IN_USE, gide_image_create(qd, 8, true), "QD, read-only");
    qdisk_umount();
    qdisk_set_write_protected(0);
    TEST_ASSERT_EQUAL_INT(0, qdisk_aux_open_ex(qd, 1));
    TEST_ASSERT_EQUAL_INT_MESSAGE(GIDE_IMG_ERR_IN_USE, gide_image_create(qd, 8, true), "second QD, discard");
    qdisk_aux_close();
    TEST_ASSERT_EQUAL_HEX8(0x42, file_byte(qd, 0));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_create(qd, 8, true));
    g_free(qd);
}

/** @brief Založení obrazu nepřepíše vloženou kazetu ani obraz připojeného ROM Disku, i s potvrzeným přepisem. */
static void test_create_refuses_tape_and_romdisk(void)
{
    /* MZF: hlavička 128 B (typ 01h, jméno "T", délka 256) a 256 B těla */
    uint8_t mzf[128 + 256] = { 0x01, 'T', 0x0D };
    mzf[0x13] = 0x01;
    memset(mzf + 128, 0x5C, 256);
    char *tape = g_build_filename(s_dir, "tape.mzf", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(tape, (const char *)mzf, sizeof(mzf), NULL));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_open_file_by_extension(tape));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_image_create(tape, 8, true));
    TEST_ASSERT_EQUAL_INT_MESSAGE(GIDE_IMG_ERR_IN_USE, gide_image_create(tape, 8, false),
                                  "no point in asking for an overwrite");
    char *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(tape, &data, &len, NULL));
    TEST_ASSERT_EQUAL_size_t(sizeof(mzf), len);
    TEST_ASSERT_EQUAL_MEMORY(mzf, data, sizeof(mzf));
    g_free(data);
    cmt_eject();
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_create(tape, 8, true));
    g_free(tape);

    char *rom = make_file("disk.rom", 1024, 0x6B); /* ROM Disk do souboru nikdy nezapisuje */
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_file("disk.rom"));
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_state(ROMDISK_STATE_CONNECTED));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_image_create(rom, 8, true));
    TEST_ASSERT_EQUAL_HEX8(0x6B, file_byte(rom, 0));
    romdisk_set_state(ROMDISK_STATE_DISCONNECTED);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_create(rom, 8, true));
    romdisk_set_file(NULL);
    g_free(rom);
}

/** @brief "Save as" média na soubor otevřený kartou se odmítne a obraz zůstane. */
static void test_save_as_collision(void)
{
    char *dsk = make_dsk();
    mount_fdd(dsk, 0);
    guint8 v = 0x6A;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(&g_fdc[FDC0].drive[0].handler, 4096, &v, 1));
    connect_ab();
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(1, true));
    st_MEDIA_EXIT_SAVE_AS sa;
    const uint32_t gen = media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 0);
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, gen, s_a, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "GIDE hard disk"), sa.reason);
    TEST_ASSERT_FALSE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, gen, s_b, &sa));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(sa.reason, "GIDE hard disk"), sa.reason);
    TEST_ASSERT_EQUAL_HEX8(0x11, file_byte(s_a, 0));
    TEST_ASSERT_EQUAL_HEX8(0x22, file_byte(s_b, 0));
    gide_drive_close(0);
    TEST_ASSERT_TRUE_MESSAGE(media_exit_save_as(MEDIA_UNSAVED_KIND_FDD, 0, gen, s_a, &sa), sa.reason);
    media_exit_cancel();
    g_free(dsk);
}


/* ------------------------------------------------------------------ */
/* Disky                                                               */
/* ------------------------------------------------------------------ */

/** @brief Disk zavřený pro běh vrátí jen výslovná volba nebo nové připojení karty. */
static void test_closed_drive_stays_closed(void)
{
    connect_ab();
    gide_drive_close(0);
    TEST_ASSERT_EQUAL_STRING(s_a, g_gide.drive[0].filepath);
    out(0x8E, 0xE0);
    TEST_ASSERT_EQUAL_HEX8(0x00, in(0x8F));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, true));
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x90));
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x80));
    gide_set_connected(true); /* už připojená karta: nic */
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_HEX8(0x00, in(0x8F));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0));
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x8F));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(0));
    gide_drive_close(0);
    gide_set_connected(false);
    TEST_ASSERT_NULL(gide_drive_open_path(1));
    gide_set_connected(true);
    TEST_ASSERT_NOT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_NOT_NULL(gide_drive_open_path(1));
}

/** @brief Vysunutí mastera uprostřed zápisu slave: karta se zapne znovu, zápis se zahodí, hodiny drží. */
static void test_eject_power_cycles(void)
{
    connect_ab();
    rtc_mark();
    command(1, 4, 0x30);
    feed(511, 0xEE);
    gide_drive_eject(0);
    TEST_ASSERT_EQUAL_UINT8(0, g_gide.card.phase);
    out(0x8E, 0xF0);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x8F));
    feed(512, 0xEE);
    TEST_ASSERT_EQUAL_HEX8(0x22, file_byte(s_b, 4 * 512));
    TEST_ASSERT_EQUAL_STRING("", g_gide.drive[0].filepath);
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    command(1, 4, 0x20);
    TEST_ASSERT_EQUAL_HEX8(0x58, in(0x8F));
    TEST_ASSERT_EQUAL_HEX8(0x22, in(0x88));
    rtc_check_mark(0x80);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_OPEN, gide_drive_reopen(0));
}

/** @brief Vložení a přepnutí Read-only také zapnou kartu znovu. */
static void test_insert_and_readonly_power_cycle(void)
{
    connect_ab();
    command(1, 5, 0x30);
    feed(511, 0xEE);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    TEST_ASSERT_EQUAL_UINT8(0, g_gide.card.phase);
    out(0x8E, 0xF0);
    feed(512, 0xEE);
    TEST_ASSERT_EQUAL_HEX8(0x22, file_byte(s_b, 5 * 512));
    command(1, 5, 0x30);
    feed(511, 0xEE);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, true));
    TEST_ASSERT_EQUAL_UINT8(0, g_gide.card.phase);
    out(0x8E, 0xF0);
    feed(512, 0xEE);
    TEST_ASSERT_EQUAL_HEX8(0x22, file_byte(s_b, 5 * 512));
    command(0, 5, 0x30);
    TEST_ASSERT_EQUAL_HEX8(0x51, in(0x8F));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, false));
    command(0, 5, 0x30);
    TEST_ASSERT_EQUAL_HEX8(0x58, in(0x8F));

    /* stejná hodnota volby nic nepřeruší: zápis slave doběhne */
    command(1, 5, 0x30);
    feed(511, 0xEE);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, false));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(1, false));
    feed(1, 0xEE);
    TEST_ASSERT_EQUAL_HEX8(0xEE, file_byte(s_b, 5 * 512));
}

/** @brief Vložení, které selže, nechá původní disk i cestu v INI; neplatný disk se odmítne. */
static void test_insert_failure_keeps_disk(void)
{
    connect_ab();
    char *bad = make_file("bad.img", 1000, 0);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_SIZE, gide_drive_insert(0, bad));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_OPEN, gide_drive_insert(0, "missing.img"));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_OPEN, gide_drive_insert(0, ""));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_OPEN, gide_drive_insert(2, s_a));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_OPEN, gide_drive_insert(-1, s_a));
    TEST_ASSERT_EQUAL_STRING(s_a, g_gide.drive[0].filepath);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x8F));
    g_free(bad);
}

/** @brief Vložení do odpojené karty cestu jen ověří a uloží, obraz otevře až připojení. */
static void test_insert_disconnected(void)
{
    char *bad = make_file("bad.img", 1000, 0);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_SIZE, gide_drive_insert(0, bad));
    TEST_ASSERT_EQUAL_STRING("", g_gide.drive[0].filepath);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    TEST_ASSERT_EQUAL_STRING(s_a, g_gide.drive[0].filepath);
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_NULL(g_gide.drive[0].img.fp);
    gide_set_connected(true);
    TEST_ASSERT_NOT_NULL(gide_drive_open_path(0));
    g_free(bad);

    /* kartu odpojil snapshot a obraz A nechal otevřený: vložení B ho zavře */
    gide_set_connected_runtime(false, 0x80);
    TEST_ASSERT_NOT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_b));
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    gide_set_connected_runtime(true, 0x80);
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_HEX8(0xFF, in(0x8F)); /* karta bez disků */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0));
    command(0, 0, 0x20);
    TEST_ASSERT_EQUAL_HEX8(0x22, in(0x88));
}

/** @brief Dočasný obraz: i v odpojené kartě, INI beze změny, soubor zmizí se zavřením. */
static void test_temp_image(void)
{
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    char *t = make_file("temp.img", IMG_LEN, 0x33);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_open_temp(0, t, false));
    TEST_ASSERT_EQUAL_STRING(t, gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_STRING(s_a, g_gide.drive[0].filepath);
    gide_set_connected_runtime(true, 0x90);
    TEST_ASSERT_EQUAL_STRING(t, gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x9F));
    /* volba Read-only platí pro obraz z INI, dočasného se netýká */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, true));
    TEST_ASSERT_FALSE(gide_drive_is_readonly(0));
    TEST_ASSERT_EQUAL_STRING(t, gide_drive_open_path(0));
    gide_drive_close(0);
    TEST_ASSERT_FALSE(g_file_test(t, G_FILE_TEST_EXISTS));
    TEST_ASSERT_EQUAL_STRING(s_a, g_gide.drive[0].filepath);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(0));
    gide_drive_close(0);
    TEST_ASSERT_TRUE_MESSAGE(g_file_test(s_a, G_FILE_TEST_EXISTS), "the user's image is never deleted");
    g_free(t);

    t = make_file("temp.img", IMG_LEN, 0x33);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, false));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_open_temp(0, t, true));
    TEST_ASSERT_TRUE(gide_drive_is_readonly(0));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_reopen(0)); /* nahradí dočasný obraz */
    TEST_ASSERT_FALSE(g_file_test(t, G_FILE_TEST_EXISTS));
    /* neúspěch dočasného obrazu nesmí nechat disk uživatele ve slotu */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_OPEN, gide_drive_open_temp(0, t, false));
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    out(0x9E, 0xE0);
    TEST_ASSERT_EQUAL_HEX8(0xFF, in(0x9F)); /* karta bez disků */
    g_free(t);
}

/** @brief Soubor uživatele se jako dočasný obraz odmítne (zavření by ho smazalo), i pod jinou cestou. */
static void test_temp_refuses_user_files(void)
{
    /* cesta z INI odpojené karty, žádný obraz otevřený */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, "b.img"));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_drive_open_temp(0, s_b, false));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_drive_open_temp(1, s_b, true));
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_NULL(gide_drive_open_path(1));
    /* otevřený obraz, jehož cesta v INI už je jiná */
    char *c = make_file("c.img", IMG_LEN, 0x44);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_open_temp(1, c, false));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_drive_open_temp(0, c, true));
    TEST_ASSERT_EQUAL_STRING(c, gide_drive_open_path(1));
    g_free(c);

    /* odmítnutí disk uživatele ve slotu nenechá, soubor zůstane */
    connect_ab();
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_drive_open_temp(0, "./a.img", false));
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    gide_drive_close(0);
    gide_set_connected(false);
    TEST_ASSERT_TRUE(g_file_test(s_a, G_FILE_TEST_EXISTS));
    TEST_ASSERT_TRUE(g_file_test(s_b, G_FILE_TEST_EXISTS));
}

/** @brief Vložení dočasného obrazu podle jeho cesty se odmítne v obou discích a nic nezmění (cesta by zůstala v INI). */
static void test_insert_refuses_temp(void)
{
    connect_ab();
    char *t = make_file("temp.img", IMG_LEN, 0x33);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_open_temp(0, t, false));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_drive_insert(0, t));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_drive_insert(1, t));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_drive_insert(1, "./temp.img"));
    /* volba Read-only otevírá obraz jinou cestou, odmítnutí na ní nezávisí */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(1, true));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_drive_insert(1, t));
    TEST_ASSERT_EQUAL_STRING(t, gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_STRING(s_b, gide_drive_open_path(1));
    TEST_ASSERT_EQUAL_STRING(s_a, g_gide.drive[0].filepath);
    TEST_ASSERT_EQUAL_STRING(s_b, g_gide.drive[1].filepath);
    TEST_ASSERT_TRUE(g_gide.drive[0].temp);
    command(0, 0, 0x20);
    TEST_ASSERT_EQUAL_HEX8(0x33, in(0x88));
    /* obraz uživatele dočasný nahradí */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    TEST_ASSERT_FALSE(g_file_test(t, G_FILE_TEST_EXISTS));
    g_free(t);
}

/** @brief Připojení jen pro běh: obrazy se neotevírají ani nezavírají, hodnoty INI připne volající. */
static void test_connected_runtime(void)
{
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a));
    const unsigned ini_connected = g_gide.connected, ini_base = g_gide.base;
    gide_set_connected_runtime(true, 0x30);
    snapshot_config_pin_ini_value("GIDE", "connected", ini_connected);
    snapshot_config_pin_ini_value("GIDE", "base", ini_base);
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_HEX8(0xFF, in(0x3F)); /* karta bez disků */
    TEST_ASSERT_EQUAL_INT(0, g_tracelog_iorq_unconnected);
    char *ini = saved_ini();
    TEST_ASSERT_NOT_NULL(strstr(ini, "connected = 0"));
    TEST_ASSERT_NOT_NULL(strstr(ini, "base = 0x80"));
    g_free(ini);
    gide_set_connected_runtime(false, 0x80);
    TEST_ASSERT_EQUAL_HEX8(GHOST, in(0x3F));
    TEST_ASSERT_EQUAL_HEX8(GHOST, in(0x8F));
    gide_set_connected_runtime(true, 0xC0); /* nepovolená základna */
    TEST_ASSERT_EQUAL_HEX(0x80, g_gide.base);
    TEST_ASSERT_EQUAL_HEX8(0xFF, in(0x8F));
    gide_set_connected_runtime(false, 0x80);

    connect_ab();
    gide_set_connected_runtime(false, 0x80);
    TEST_ASSERT_NOT_NULL(gide_drive_open_path(0));
    gide_set_connected_runtime(true, 0x80);
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x8F));
    gide_set_connected_runtime(false, 0x80);
    gide_set_connected(false);
    TEST_ASSERT_NULL_MESSAGE(gide_drive_open_path(0), "disconnecting by the user closes the images");
}

/**
 * @brief Posluchač gide_drive_read_image(): ověří výplň 11h a sečte délku.
 * @param d    Úsek obrazu.
 * @param n    Délka úseku.
 * @param user Ukazatel na int64_t se součtem; záporná hodnota = zastavit čtení.
 * @return 0 = pokračovat, 1 = zastavit.
 */
static int sum_cb(const uint8_t *d, size_t n, void *user)
{
    int64_t *sum = user;
    TEST_ASSERT_EACH_EQUAL_UINT8(0x11, d, n);
    if (*sum < 0) return 1;
    *sum += (int64_t)n;
    return 0;
}

/** @brief Čtení celého obrazu po úsecích, zastavení posluchačem a prázdný disk. */
static void test_read_image(void)
{
    int64_t sum = 0;
    TEST_ASSERT_EQUAL_INT(-1, gide_drive_read_image(0, sum_cb, &sum));
    connect_ab();
    TEST_ASSERT_EQUAL_INT(0, gide_drive_read_image(0, sum_cb, &sum));
    TEST_ASSERT_EQUAL_INT64(IMG_LEN, sum);
    sum = -1;
    TEST_ASSERT_EQUAL_INT(-1, gide_drive_read_image(0, sum_cb, &sum));
}

/** @brief Každý zapsaný sektor zvedne čítač zápisů o 1, čtení a zápis na chráněný disk ne. */
static void test_media_writes(void)
{
    connect_ab();
    uint32_t w = g_media_writes;
    command(1, 9, 0x30);
    feed(512, 0xDD);
    TEST_ASSERT_EQUAL_UINT32(w + 1, g_media_writes);
    TEST_ASSERT_EQUAL_HEX8(0xDD, file_byte(s_b, 9 * 512));
    TEST_ASSERT_EQUAL_HEX8(0x11, file_byte(s_a, 9 * 512));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(1, true));
    w = g_media_writes;
    command(0, 6, 0x30);
    feed(511, 0xEE);
    TEST_ASSERT_EQUAL_UINT32(w, g_media_writes);
    feed(1, 0xEE);
    TEST_ASSERT_EQUAL_UINT32(w + 1, g_media_writes);
    TEST_ASSERT_EQUAL_HEX8(0xEE, file_byte(s_a, 6 * 512 + 511));
    TEST_ASSERT_EQUAL_HEX8(0x11, file_byte(s_a, 7 * 512));
    command(1, 6, 0x30);
    feed(512, 0xEE);
    TEST_ASSERT_EQUAL_UINT32(w + 1, g_media_writes);
    TEST_ASSERT_EQUAL_HEX8(0x22, file_byte(s_b, 6 * 512));
    command(0, 6, 0x20);
    TEST_ASSERT_EQUAL_HEX8(0xEE, in(0x88));
    TEST_ASSERT_EQUAL_UINT32(w + 1, g_media_writes);
}

/** @brief RESET stroje uprostřed slova: disky do stavu po resetu, HOLD pryč, fáze zůstane. */
static void test_reset_chain(void)
{
    connect_ab();
    out(0x0D85, GIDE_RTC_D_HOLD);
    command(1, 7, 0x20);
    (void)in(0x88);
    TEST_ASSERT_EQUAL_UINT8(1, g_gide.card.phase);
    mzarch_main_reset_now();
    TEST_ASSERT_EQUAL_UINT8(1, g_gide.card.phase);
    TEST_ASSERT_EQUAL_HEX8(0x22, in(0x88)); /* horní bajt rozpracovaného slova */
    TEST_ASSERT_EQUAL_HEX8(0x50, in(0x8F));
    TEST_ASSERT_EQUAL_HEX8(0x01, in(0x8B));
    TEST_ASSERT_EQUAL_HEX8(0x00, in(0x8E)); /* vybraný master */
    TEST_ASSERT_BITS_LOW(GIDE_RTC_D_HOLD, in(0x0D85));
}


/* ------------------------------------------------------------------ */
/* Hodiny                                                              */
/* ------------------------------------------------------------------ */

/** @brief Každé připojení karty nastaví hodiny podle místního času hostitele, i po předchozím zastavení. */
static void test_rtc_from_host(void)
{
    for (int i = 0; i < 2; i++) {
        gide_set_connected(true);
        int64_t a = host_seconds();
        TEST_ASSERT_INT64_WITHIN(2, a, rtc_seconds());
        rtc_mark();
        gide_set_connected(false);
    }
}

/** @brief Konec snímku v simulované hlavní smyčce. */
static void next_frame(void)
{
    g_gdg.total_elapsed.screens++;
    replay_on_frame_boundary();
}

/** @brief Při záznamu vstupů běží hodiny podle emulovaného času, i v peeku. */
static void test_rtc_follows_replay_time(void)
{
    char *path = g_build_filename(s_dir, "rtc.mzr", NULL);
    g_emulator.paused = true;
    gide_set_connected(true);
    replay_request_record(path, 0, NULL);
    replay_on_paused();
    st_REPLAY_STATUS st;
    replay_get_status(&st);
    TEST_ASSERT_TRUE_MESSAGE(st.request_ok, st.request_message);
    /* emulovaný čas ukáže peek i před prvním přístupem programu k hodinám */
    for (int i = 0; i < 100 * VIDEO_SCREENS_PER_SEC; i++) next_frame();
    int64_t p = peek_seconds();
    TEST_ASSERT_INT64_WITHIN(5, host_seconds() + 100, p);
    TEST_ASSERT_EQUAL_INT64(p, rtc_seconds());
    /* 1. 1. 2000 00:00:00 */
    out(0x0D85, GIDE_RTC_D_HOLD);
    for (unsigned i = 0; i < 13; i++) out((uint16_t)((i << 8) | 0x85), (i == 8 || i == 6) ? 1 : 0);
    out(0x0D85, 0);
    int64_t t0 = rtc_seconds();
    for (int i = 0; i < 25 * VIDEO_SCREENS_PER_SEC; i++) next_frame();
    TEST_ASSERT_EQUAL_INT64_MESSAGE(25, peek_seconds() - t0, "peek runs without a program access");
    TEST_ASSERT_EQUAL_INT64(25, rtc_seconds() - t0);
    for (int i = 0; i < 10 * VIDEO_SCREENS_PER_SEC; i++) next_frame();
    TEST_ASSERT_EQUAL_INT64(35, peek_seconds() - t0);
    replay_request_stop();
    replay_on_paused();
    /* Konec záznamu: zdrojem je zase hostitel, a to i pro peek, který přijde dřív než
     * čtení programem. Hodiny nastavené programem se posunou o rozdíl obou zdrojů,
     * tedy zpět o emulovaných 100 + 35 s. */
    p = peek_seconds();
    TEST_ASSERT_INT64_WITHIN(5, t0 - 100, p);
    TEST_ASSERT_INT64_WITHIN(1, p, rtc_seconds());
    g_remove(path);
    g_free(path);
}

/** @brief Spouští všechny testy zařízení. */
int main(void)
{
    mztest_init();
    s_dir = mztest_tmpdir_make("gide_ports_XXXXXX");
    if (!s_dir) return 1;
    UNITY_BEGIN();
    RUN_TEST(test_platform_registers_card);
    RUN_TEST(test_disconnected_is_ghost);
    RUN_TEST(test_connected_reads_status);
    RUN_TEST(test_idle_bits_from_devbus);
    RUN_TEST(test_peek);
    RUN_TEST(test_base_change);
    RUN_TEST(test_base_rejected);
    RUN_TEST(test_ini_bad_base);
    RUN_TEST(test_ini_roundtrip);
    RUN_TEST(test_missing_image_at_start);
    RUN_TEST(test_same_file_twice);
    RUN_TEST(test_ide8_owner);
    RUN_TEST(test_fdd_sees_gide_writer);
    RUN_TEST(test_create_refuses_inserted_media);
    RUN_TEST(test_create_refuses_tape_and_romdisk);
    RUN_TEST(test_save_as_collision);
    RUN_TEST(test_closed_drive_stays_closed);
    RUN_TEST(test_eject_power_cycles);
    RUN_TEST(test_insert_and_readonly_power_cycle);
    RUN_TEST(test_insert_failure_keeps_disk);
    RUN_TEST(test_insert_disconnected);
    RUN_TEST(test_temp_image);
    RUN_TEST(test_temp_refuses_user_files);
    RUN_TEST(test_init_and_exit_take_lock);
    RUN_TEST(test_insert_refuses_temp);
    RUN_TEST(test_connected_runtime);
    RUN_TEST(test_read_image);
    RUN_TEST(test_media_writes);
    RUN_TEST(test_reset_chain);
    RUN_TEST(test_rtc_from_host);
    RUN_TEST(test_rtc_follows_replay_time);
    int failures = UNITY_END();
    mztest_teardown();
    return mztest_tmpdir_finish(failures);
}
