/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_gide_image.c
 * @brief Testy souboru obrazu disku karty GIDE (gide_image.h).
 *
 * Meze velikosti, neměnná velikost při zápisu, ochrana proti zápisu ze souboru
 * i od volajícího, cesty s diakritikou, založení prázdného obrazu včetně odmítnutí
 * souboru, který drží jiné médium, a chyb, po kterých musí zůstat původní soubor, chyba
 * zápisu až po registr Error karty a zápis, který je po návratu hned vidět přes jiný
 * otevřený soubor.
 *
 * Všechny soubory leží v dočasném adresáři testu, karta má vlastní dočasné INI.
 */

#include "mztest.h"
#include "mztest_tmpdir.h"

#include <string.h>
#ifndef _WIN32
#include <unistd.h>
#endif
#include <glib.h>
#include <glib/gstdio.h>

#include "cfgmain.h"
#include "libs/cfgfile/cfgroot.h"
#include "hw-generic/gide/gide.h"
#include "hw-generic/gide/gide_image.h"
#include "hw-generic/ide8/ide8.h"

/** @brief Dočasný adresář testu (vlastní ho registr mztest_tmpdir). */
static const char *s_dir;
/** @brief Původní kořen konfigurace, vrací ho tearDown(). */
static struct st_CFGROOT *s_saved_root;
/** @brief Dočasný kořen konfigurace karty. */
static struct st_CFGROOT *s_tmp_root;
/** @brief Cesta dočasného INI. */
static char *s_ini;

/**
 * @brief Složí cestu v dočasném adresáři testu.
 * @param name Jméno souboru.
 * @return Cesta (uvolní volající přes g_free()).
 */
static char *tmp_path(const char *name)
{
    return g_build_filename(s_dir, name, NULL);
}

/**
 * @brief Založí soubor dané délky vyplněný jedním bajtem.
 * @param name Jméno souboru v dočasném adresáři.
 * @param len  Délka v bajtech.
 * @param fill Výplň.
 * @return Cesta (uvolní volající přes g_free()).
 */
static char *make_file(const char *name, size_t len, uint8_t fill)
{
    char *path = tmp_path(name);
    char *data = g_malloc(len + 1);
    memset(data, fill, len);
    TEST_ASSERT_TRUE(g_file_set_contents(path, data, (gssize)len, NULL));
    g_free(data);
    return path;
}

/**
 * @brief Zjistí délku souboru na disku hostitele.
 * @param path Cesta.
 * @return Délka v bajtech, -1 = soubor není.
 */
static int64_t file_size(const char *path)
{
    GStatBuf st;
    return g_stat(path, &st) == 0 ? (int64_t)st.st_size : -1;
}

/** @brief Přesměruje konfiguraci na prázdné dočasné INI a inicializuje kartu znovu. */
void setUp(void)
{
    gide_exit();
    s_ini = tmp_path("gide.ini");
    g_remove(s_ini);
    s_saved_root = g_cfgmain;
    s_tmp_root = cfgroot_new(s_ini);
    g_cfgmain = s_tmp_root;
    gide_init();
}

/** @brief Zavře kartu a vrátí původní konfiguraci. */
void tearDown(void)
{
    gide_exit();
    g_cfgmain = s_saved_root;
    cfgroot_destroy(s_tmp_root);
    g_free(s_ini);
}

/** @brief Meze velikosti: násobek 512 B, nejméně 1008 sektorů; chybějící soubor je chyba otevření a nezaloží se. */
static void test_size_rules(void)
{
    static const struct { size_t len; en_GIDE_IMG_RESULT r; } tab[] = {
        { 515584, GIDE_IMG_ERR_SIZE }, { 516096, GIDE_IMG_OK }, { 516097, GIDE_IMG_ERR_SIZE },
        { 516608, GIDE_IMG_OK }, { 0, GIDE_IMG_ERR_SIZE },
    };
    for (size_t i = 0; i < G_N_ELEMENTS(tab); i++) {
        char *p = make_file("size.img", tab[i].len, 0);
        st_GIDE_IMAGE img = { 0 };
        TEST_ASSERT_EQUAL_INT(tab[i].r, gide_image_open(&img, p, false));
        if (tab[i].r == GIDE_IMG_OK) {
            TEST_ASSERT_EQUAL_UINT32(tab[i].len / 512, img.sectors);
            TEST_ASSERT_FALSE(img.readonly);
            TEST_ASSERT_EQUAL_STRING(p, img.path);
            gide_image_close(&img);
        }
        TEST_ASSERT_NULL(img.fp);
        TEST_ASSERT_NULL(img.path);
        TEST_ASSERT_EQUAL_UINT32(0, img.sectors);
        g_free(p);
    }
    char *p = tmp_path("missing.img");
    st_GIDE_IMAGE img = { 0 };
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_OPEN, gide_image_open(&img, p, false));
    TEST_ASSERT_EQUAL_INT64_MESSAGE(-1, file_size(p), "missing image must not be created");
    g_free(p);
}

/** @brief Horní mez velikosti: 2^28 sektorů projde, o sektor nebo bajt víc ne (soubor se nezakládá, měl by 128 GiB). */
static void test_size_upper_limit(void)
{
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_check_size((uint64_t)GIDE_MAX_SECTORS * 512));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_SIZE, gide_image_check_size(((uint64_t)GIDE_MAX_SECTORS + 1) * 512));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_SIZE, gide_image_check_size((uint64_t)GIDE_MAX_SECTORS * 512 + 1));
}

/** @brief Zápis na oba konce obrazu velikost nemění, sektor za koncem se odmítne i při čtení. */
static void test_size_never_changes(void)
{
    char *p = make_file("ends.img", 516096, 0x11);
    st_GIDE_IMAGE img = { 0 };
    uint8_t a[512], b[512];
    memset(a, 0xA5, sizeof a);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_open(&img, p, false));
    TEST_ASSERT_EQUAL_INT(0, gide_image_write(&img, 0, a));
    TEST_ASSERT_EQUAL_INT(0, gide_image_write(&img, 1007, a));
    TEST_ASSERT_EQUAL_INT(-1, gide_image_write(&img, 1008, a));
    TEST_ASSERT_EQUAL_INT(-1, gide_image_read(&img, 1008, b));
    TEST_ASSERT_EQUAL_INT64(516096, file_size(p));
    /* úsek přes konec se odmítne celý, i kdyby soubor mezitím někdo zvětšil */
    uint8_t two[1024];
    TEST_ASSERT_EQUAL_INT(0, gide_image_read_sectors(&img, 1006, 2, two));
    FILE *grow = g_fopen(p, "ab");
    TEST_ASSERT_NOT_NULL(grow);
    TEST_ASSERT_EQUAL_size_t(512, fwrite(a, 1, 512, grow));
    fclose(grow);
    TEST_ASSERT_EQUAL_INT(-1, gide_image_read_sectors(&img, 1007, 2, two));
    TEST_ASSERT_EQUAL_INT(-1, gide_image_write(&img, 1008, a));
    TEST_ASSERT_EQUAL_INT(0, gide_image_read(&img, 0, b));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a, b, 512);
    TEST_ASSERT_EQUAL_INT(0, gide_image_read(&img, 1006, b));
    TEST_ASSERT_EACH_EQUAL_UINT8(0x11, b, 512);
    TEST_ASSERT_EQUAL_INT(0, gide_image_read(&img, 1007, b));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a, b, 512);
    gide_image_close(&img);
    TEST_ASSERT_EQUAL_INT64_MESSAGE(516096 + 512, file_size(p), "only the test itself made the file longer");
    g_free(p);
}

/** @brief Soubor bez práva zápisu se otevře chráněný; ochrana od volajícího platí i pro zapisovatelný soubor. */
static void test_readonly_file(void)
{
    char *p = make_file("ro.img", 516096, 0x22);
    uint8_t b[512] = { 0 };
    st_GIDE_IMAGE img = { 0 };
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_open(&img, p, true));
    TEST_ASSERT_TRUE(img.readonly);
    TEST_ASSERT_EQUAL_INT(-1, gide_image_write(&img, 0, b));
    gide_image_close(&img);

    TEST_ASSERT_EQUAL_INT(0, g_chmod(p, 0444));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_open(&img, p, false));
    TEST_ASSERT_TRUE(img.readonly);
    TEST_ASSERT_EQUAL_INT(-1, gide_image_write(&img, 0, b));
    TEST_ASSERT_EQUAL_INT(0, gide_image_read(&img, 0, b));
    TEST_ASSERT_EACH_EQUAL_UINT8(0x22, b, 512);
    gide_image_close(&img);
    g_chmod(p, 0644);
    g_free(p);
}

/** @brief Cesta s mezerou a diakritikou: založení, otevření i zápis. */
static void test_utf8_path(void)
{
    char *p = tmp_path("gide obraz žluťoučký.img");
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_create(p, 8, false));
    TEST_ASSERT_TRUE(g_file_test(p, G_FILE_TEST_IS_REGULAR));
    st_GIDE_IMAGE img = { 0 };
    uint8_t a[512], b[512];
    memset(a, 0x3C, sizeof a);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_open(&img, p, false));
    TEST_ASSERT_FALSE(img.readonly);
    TEST_ASSERT_EQUAL_INT(0, gide_image_write(&img, 5, a));
    TEST_ASSERT_EQUAL_INT(0, gide_image_read(&img, 5, b));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a, b, 512);
    gide_image_close(&img);
    g_free(p);
}

/** @brief Založení prázdného obrazu: velikosti, samé nuly, přepis jen na pokyn. */
static void test_create(void)
{
    char *p = tmp_path("new.img");
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_SIZE, gide_image_create(p, 7, false));
    TEST_ASSERT_EQUAL_INT64(-1, file_size(p));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_create(p, 8, false));
    gchar *data = NULL;
    gsize len = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(p, &data, &len, NULL));
    TEST_ASSERT_EQUAL_size_t(8388608, len);
    TEST_ASSERT_EACH_EQUAL_UINT8(0, data, len);
    g_free(data);
    g_remove(p);
    g_free(p);

    p = make_file("old.img", 1000, 0x77);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_EXISTS, gide_image_create(p, 8, false));
    TEST_ASSERT_TRUE(g_file_get_contents(p, &data, &len, NULL));
    TEST_ASSERT_EQUAL_size_t(1000, len);
    TEST_ASSERT_EACH_EQUAL_UINT8(0x77, data, len);
    g_free(data);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_create(p, 32, true));
    TEST_ASSERT_EQUAL_INT64(33554432, file_size(p));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_create(p, 128, true));
    TEST_ASSERT_EQUAL_INT64(134217728, file_size(p));
    g_remove(p);
    g_free(p);

    p = g_build_filename(s_dir, "no-such-dir", "x.img", NULL);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_OPEN, gide_image_create(p, 8, false));
    g_free(p);
}

/** @brief Cíl nového obrazu v testech náhrady: vlastní adresář, jméno s mezerou a diakritikou. */
static char *s_target;
/** @brief Krok gide_image_create(), který má selhat; -1 = žádný. */
static int s_fail_stage;
/** @brief Kolikrát háček prošel krokem GIDE_IMG_TEST_REPLACE. */
static unsigned s_replaces;
#ifdef _WIN32
/** @brief true = v kroku GIDE_IMG_TEST_REPLACE otevře cíl, takže g_rename() skutečně selže. */
static bool s_hold;
/** @brief Cíl otevřený během přejmenování, NULL = není. */
static FILE *s_held;
#endif
/** @brief true = v kroku GIDE_IMG_TEST_TARGET založí na cestě cíle cizí soubor (3 bajty "new"). */
static bool s_appear;

/** @brief Háček gide_image_create(): ověří, že cíl je do přejmenování beze změny, a vyvolá chybu nebo souběh. */
static bool create_hook(en_GIDE_IMG_TEST_STAGE stage, const char *tmp, const char *path)
{
    TEST_ASSERT_EQUAL_STRING(s_target, path);
    TEST_ASSERT_TRUE_MESSAGE(g_str_has_prefix(tmp, path) && strlen(tmp) > strlen(path), "temporary file next to the target");
    if (stage == GIDE_IMG_TEST_TARGET) {
        TEST_ASSERT_EQUAL_INT64_MESSAGE(8388608, file_size(tmp), "the whole image is ready before the target changes");
        if (s_appear)
            TEST_ASSERT_TRUE(g_file_set_contents(path, "new", 3, NULL));
    }
    if (stage == GIDE_IMG_TEST_REPLACE) {
        s_replaces++;
#ifdef _WIN32
        if (s_hold) {
            s_held = g_fopen(path, "rb");
            TEST_ASSERT_NOT_NULL(s_held);
        }
#endif
    }
    return (int)stage != s_fail_stage;
}

/**
 * @brief Spustí založení obrazu s_target s háčkem a ověří obsah cíle i to, že v adresáři nic nezbylo.
 * @param want      Čekaný výsledek.
 * @param overwrite Přepis povolen.
 * @param content   Čekaný obsah cíle, NULL = cíl nesmí existovat.
 * @param len       Délka @p content.
 */
static void expect_create(en_GIDE_IMG_RESULT want, bool overwrite, const char *content, gsize len)
{
    s_replaces = 0;
    gide_image_test_create_hook(create_hook);
    TEST_ASSERT_EQUAL_INT(want, gide_image_create(s_target, 8, overwrite));
    gide_image_test_create_hook(NULL);

    char *dir = g_path_get_dirname(s_target);
    GDir *d = g_dir_open(dir, 0, NULL);
    TEST_ASSERT_NOT_NULL(d);
    unsigned files = 0;
    while (g_dir_read_name(d)) files++;
    g_dir_close(d);
    g_free(dir);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(content ? 1 : 0, files, "files in the folder");
    if (content) {
        gchar *data = NULL;
        gsize got = 0;
        TEST_ASSERT_TRUE(g_file_get_contents(s_target, &data, &got, NULL));
        TEST_ASSERT_EQUAL_size_t(len, got);
        TEST_ASSERT_EQUAL_INT(0, memcmp(content, data, len));
        g_free(data);
    }
}

/** @brief Nový obraz nahradí cíl až hotový: chyba zápisu i náhrady nechá starý soubor, dočasný nikdy nezbude. */
static void test_create_replaces_at_once(void)
{
    char *dir = tmp_path("náhrada obrazu");
    TEST_ASSERT_EQUAL_INT(0, g_mkdir(dir, 0755));
    s_target = g_build_filename(dir, "starý disk č. 1.img", NULL);
    g_free(dir);
    char *old = g_malloc(1000), *zeros = g_malloc0(8388608);
    memset(old, 0x77, 1000);
    s_appear = false;

    for (int stage = GIDE_IMG_TEST_WRITE; stage <= GIDE_IMG_TEST_REPLACE; stage++) {
        s_fail_stage = stage;
        expect_create(GIDE_IMG_ERR_WRITE, false, NULL, 0);
        expect_create(GIDE_IMG_ERR_WRITE, true, NULL, 0);
        TEST_ASSERT_TRUE(g_file_set_contents(s_target, old, 1000, NULL));
        expect_create(GIDE_IMG_ERR_WRITE, true, old, 1000);
        g_remove(s_target);
    }
    s_fail_stage = -1;

    /* soubor, který se na cestě objevil až během zápisu, se bez přepisu nezmění */
    s_appear = true;
    expect_create(GIDE_IMG_ERR_EXISTS, false, "new", 3);
    TEST_ASSERT_EQUAL_UINT(0, s_replaces);
    expect_create(GIDE_IMG_OK, true, zeros, 8388608);
    s_appear = false;

    TEST_ASSERT_TRUE(g_file_set_contents(s_target, old, 1000, NULL));
    expect_create(GIDE_IMG_ERR_EXISTS, false, old, 1000);
    expect_create(GIDE_IMG_OK, true, zeros, 8388608);
    TEST_ASSERT_EQUAL_UINT(1, s_replaces);
    g_remove(s_target);
    expect_create(GIDE_IMG_OK, false, zeros, 8388608);

    /* soubor jen pro čtení se nenahradí ani s přepisem, adresář také ne */
    TEST_ASSERT_TRUE(g_file_set_contents(s_target, old, 1000, NULL));
    TEST_ASSERT_EQUAL_INT(0, g_chmod(s_target, 0444));
    expect_create(GIDE_IMG_ERR_OPEN, true, old, 1000);
    TEST_ASSERT_EQUAL_INT(0, g_chmod(s_target, 0644));
    g_remove(s_target);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir(s_target, 0755));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_OPEN, gide_image_create(s_target, 8, true));
    TEST_ASSERT_TRUE(g_file_test(s_target, G_FILE_TEST_IS_DIR));
    TEST_ASSERT_EQUAL_INT(0, g_rmdir(s_target));

    g_free(zeros);
    g_free(old);
    g_clear_pointer(&s_target, g_free);
}

#ifdef _WIN32
/** @brief Cíl má otevřený jiný program: přejmenování opravdu selže, starý obsah zůstane a dočasný soubor nezbude. */
static void test_create_rename_fails(void)
{
    char *dir = tmp_path("cizí program");
    TEST_ASSERT_EQUAL_INT(0, g_mkdir(dir, 0755));
    s_target = g_build_filename(dir, "držený.img", NULL);
    g_free(dir);
    TEST_ASSERT_TRUE(g_file_set_contents(s_target, "old", 3, NULL));
    s_fail_stage = -1;
    s_appear = false;
    s_hold = true;
    expect_create(GIDE_IMG_ERR_WRITE, true, "old", 3);
    s_hold = false;
    TEST_ASSERT_EQUAL_UINT(1, s_replaces);
    fclose(s_held);
    s_held = NULL;
    g_clear_pointer(&s_target, g_free);
}
#else
/** @brief Přepis nechá souboru práva; odkaz zůstane odkazem a přepíše se soubor, na který ukazuje. */
static void test_create_keeps_mode_and_link(void)
{
    char *dir = tmp_path("odkazy"), *sub = g_build_filename(dir, "jinde", NULL);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir(dir, 0755));
    TEST_ASSERT_EQUAL_INT(0, g_mkdir(sub, 0755));
    char *real = g_build_filename(sub, "disk.img", NULL), *link = g_build_filename(dir, "odkaz.img", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(real, "old", 3, NULL));
    TEST_ASSERT_EQUAL_INT(0, g_chmod(real, 0640));
    TEST_ASSERT_EQUAL_INT(0, symlink("jinde/disk.img", link));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_EXISTS, gide_image_create(link, 8, false));
    TEST_ASSERT_EQUAL_INT64(3, file_size(real));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_create(link, 8, true));
    TEST_ASSERT_TRUE(g_file_test(link, G_FILE_TEST_IS_SYMLINK));
    TEST_ASSERT_FALSE(g_file_test(real, G_FILE_TEST_IS_SYMLINK));
    TEST_ASSERT_EQUAL_INT64(8388608, file_size(real));
    GStatBuf st;
    TEST_ASSERT_EQUAL_INT(0, g_stat(real, &st));
    TEST_ASSERT_EQUAL_HEX32(0640, st.st_mode & 07777);
    /* úklid konce testu maže jen soubory přímo v dočasném adresáři */
    g_remove(link);
    g_remove(real);
    g_rmdir(sub);
    g_rmdir(dir);
    g_free(link);
    g_free(real);
    g_free(sub);
    g_free(dir);
}
#endif

/** @brief Založení odmítne soubor, který drží disk GIDE (i jen pro čtení) nebo IDE8, i s přepisem. */
static void test_create_refuses_used_file(void)
{
    char *p = make_file("used.img", 516096, 0x55);
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, p));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(1, true));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_image_create(p, 8, true));
    TEST_ASSERT_EQUAL_INT64(516096, file_size(p));
    gide_drive_close(1);

    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, ide8_drive_open_image(&g_ide8.drive[IDE8_DRIVE_MASTER], p));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, gide_image_create(p, 8, true));
    ide8_drive_close_image(&g_ide8.drive[IDE8_DRIVE_MASTER]);
    TEST_ASSERT_EQUAL_INT64(516096, file_size(p));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_create(p, 8, true));
    g_free(p);
}

/** @brief Chyba zápisu hostitele: funkce vrátí -1 a karta ohlásí UNC s adresou vadného sektoru. */
static void test_write_fail(void)
{
    char *p = make_file("fail.img", 516096, 0x66);
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, p));
    st_GIDE_IMAGE *img = &g_gide.drive[0].img;
    fclose(img->fp);
    img->fp = g_fopen(p, "rb");
    TEST_ASSERT_NOT_NULL(img->fp);
    uint8_t b[512] = { 0 };
    TEST_ASSERT_EQUAL_INT(-1, gide_image_write(img, 3, b));

    gide_port_write(0x8E, 0xE0); /* LBA, master */
    gide_port_write(0x8A, 1);
    gide_port_write(0x8B, 9);
    gide_port_write(0x8C, 0);
    gide_port_write(0x8D, 0);
    gide_port_write(0x8F, 0x30);
    for (int i = 0; i < 512; i++) gide_port_write(0x88, 0);
    uint8_t v = 0;
    TEST_ASSERT_TRUE(gide_port_read(0x8F, &v));
    TEST_ASSERT_EQUAL_HEX8(0x51, v);
    gide_port_read(0x89, &v);
    TEST_ASSERT_EQUAL_HEX8(0x40, v);
    gide_port_read(0x8B, &v);
    TEST_ASSERT_EQUAL_UINT8(9, v);
    g_free(p);
}

/** @brief Hned po návratu 0 vidí nový obsah nezávisle otevřený soubor (žádný buffer v procesu). */
static void test_write_reaches_os(void)
{
    char *p = make_file("os.img", 516096, 0x10);
    st_GIDE_IMAGE img = { 0 };
    uint8_t a[512], b[512];
    memset(a, 0x9E, sizeof a);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_image_open(&img, p, false));
    FILE *other = g_fopen(p, "rb");
    TEST_ASSERT_NOT_NULL(other);
    TEST_ASSERT_EQUAL_INT(0, gide_image_write(&img, 2, a));
    TEST_ASSERT_EQUAL_INT(0, fseek(other, 1024, SEEK_SET));
    TEST_ASSERT_EQUAL_size_t(512, fread(b, 1, 512, other));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a, b, 512);
    fclose(other);
    gide_image_close(&img);
    g_free(p);
}

/** @brief Každý výsledek má vlastní neprázdný text. */
static void test_result_texts(void)
{
    for (int i = GIDE_IMG_OK; i <= GIDE_IMG_ERR_WRITE; i++) {
        const char *t = gide_image_result_text((en_GIDE_IMG_RESULT)i);
        TEST_ASSERT_NOT_NULL(t);
        TEST_ASSERT_TRUE(t[0] != 0);
        for (int j = GIDE_IMG_OK; j < i; j++)
            TEST_ASSERT_TRUE(strcmp(t, gide_image_result_text((en_GIDE_IMG_RESULT)j)) != 0);
    }
}

/** @brief Spouští všechny testy obrazu. */
int main(void)
{
    mztest_init();
    s_dir = mztest_tmpdir_make("gide_image_XXXXXX");
    if (!s_dir) return 1;
    UNITY_BEGIN();
    RUN_TEST(test_size_rules);
    RUN_TEST(test_size_upper_limit);
    RUN_TEST(test_size_never_changes);
    RUN_TEST(test_readonly_file);
    RUN_TEST(test_utf8_path);
    RUN_TEST(test_create);
    RUN_TEST(test_create_replaces_at_once);
#ifdef _WIN32
    RUN_TEST(test_create_rename_fails);
#else
    RUN_TEST(test_create_keeps_mode_and_link);
#endif
    RUN_TEST(test_create_refuses_used_file);
    RUN_TEST(test_write_fail);
    RUN_TEST(test_write_reaches_os);
    RUN_TEST(test_result_texts);
    int failures = UNITY_END();
    mztest_teardown();
    return mztest_tmpdir_finish(failures);
}
