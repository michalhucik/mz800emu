/**
 * @file test_i18n_utf8_home.c
 * @brief Překlady z adresáře s diakritikou v cestě (krok S31).
 *
 * i18n_init() hledá katalogy v `locale/` vůči home_dir (adresář binárky,
 * cesta v UTF-8). Test založí `<tmp>/program-ř_N/locale/cs/LC_MESSAGES/`
 * s vlastním malým katalogem domény I18N_TEXTDOMAIN a v podprocesu (každé
 * prostředí zvlášť, stav libintl se nemíchá) zavolá skutečné i18n_init()
 * a i18n_lang_set(I18N_LANG_CS) jako emulátor; pak gettext() testovací
 * zprávy musí vrátit překlad.
 *
 * Prostředí podprocesu (proměnné locale se nejdřív odstraní):
 *  - bez LANG a LC_* (spuštění z Průzkumníka; CRT po setlocale(LC_ALL, "")
 *    v kódové stránce ANSI); kontroluje se jen ve Windows, jinde je to
 *    locale "C" jako poslední případ a jen se vypíše,
 *  - LC_ALL=en_US (CRT v kódové stránce ANSI, LANGUAGE=cs platí),
 *  - LANG=cs_CZ.UTF-8 (CRT v UTF-8, jako shell MSYS2),
 *  - LC_ALL=C: jen výpis, bez kontroly. libintl v locale "C" proměnnou
 *    LANGUAGE nebere a překlad nevrací ani s katalogem ve správném
 *    adresáři (pozorováno spuštěním, viz Zpráva S31), takže jazyk
 *    rozhraní cs se s LC_ALL=C neuplatní nezávisle na cestě.
 *
 * Dřív i18n_init() předávalo cestu v UTF-8 bindtextdomain(), které ji
 * otevírá úzkou funkcí CRT podle locale: v prvních dvou prostředích se
 * katalog nenašel a rozhraní zůstalo anglicky.
 *
 * Licence: GPLv3
 */

#include "mztest.h"

#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "i18n.h"
#include "i18n_textdomain.h"
#include "emulator/i18n_lang.h"
#include "libs/sdlapp/sdlapp.h"
#include "libs/sdlapp/sdlapp_paths.h"

extern SdlApp *g_sdlapp;

/** @brief Testovací zpráva katalogu (msgid). */
#define S31_MSGID "S31 i18n probe: the catalog was found"
/** @brief Její překlad v katalogu (msgstr, UTF-8). */
#define S31_MSGSTR "Zkouška S31: katalog se našel, ěščřžýáíéůú"
/** @brief Proměnná prostředí s cestou home_dir pro podproces (UTF-8). */
#define S31_HOME_ENV "MZTEST_S31_I18N_HOME"
/** @brief Argument, kterým se binárka spustí jako podproces. */
#define S31_CHILD_ARG "--s31-i18n-child"
/** @brief Návratový kód podprocesu: katalog nalezen, zpráva přeložená. */
#define S31_CHILD_TRANSLATED 0
/** @brief Návratový kód podprocesu: zpráva nepřeložená. */
#define S31_CHILD_UNTRANSLATED 3

/** @brief Absolutní cesta binárky testu (g_free). */
static char *s_self;
/** @brief Dočasný home_dir s diakritikou (g_free). */
static char *s_home;


/**
 * @brief Připojí k bufferu 32bitové číslo v pořadí bajtů stroje (katalog .mo ho tak čte, podle magického čísla).
 * @param b Buffer. @param v Hodnota.
 */
static void mo_u32(GByteArray *b, guint32 v)
{
    g_byte_array_append(b, (const guint8 *) &v, 4);
}


/**
 * @brief Zapíše katalog .mo se dvěma zprávami: hlavička (charset UTF-8) a S31_MSGID.
 *
 * Formát GNU .mo: magické číslo 0x950412de, revize 0, počet zpráv, posun
 * tabulky originálů a překladů (dvojice délka, posun), bez hashovací
 * tabulky; originály vzestupně podle bajtů ("" první).
 *
 * @param path Cesta souboru (UTF-8).
 */
static void write_mo(const char *path)
{
    const char *ids[2] = {"", S31_MSGID};
    const char *strs[2] = {"Content-Type: text/plain; charset=UTF-8\n", S31_MSGSTR};
    const guint32 n = 2, orig = 28, trans = orig + 8 * n;
    guint32 off = trans + 8 * n;
    GByteArray *b = g_byte_array_new();
    mo_u32(b, 0x950412deu);
    mo_u32(b, 0);
    mo_u32(b, n);
    mo_u32(b, orig);
    mo_u32(b, trans);
    mo_u32(b, 0);
    mo_u32(b, 0);
    for (guint32 i = 0; i < n; i++) {
        mo_u32(b, (guint32) strlen(ids[i]));
        mo_u32(b, off);
        off += (guint32) strlen(ids[i]) + 1;
    }
    for (guint32 i = 0; i < n; i++) {
        mo_u32(b, (guint32) strlen(strs[i]));
        mo_u32(b, off);
        off += (guint32) strlen(strs[i]) + 1;
    }
    for (guint32 i = 0; i < n; i++) g_byte_array_append(b, (const guint8 *) ids[i], (guint) strlen(ids[i]) + 1);
    for (guint32 i = 0; i < n; i++) g_byte_array_append(b, (const guint8 *) strs[i], (guint) strlen(strs[i]) + 1);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *) b->data, (gssize) b->len, NULL));
    g_byte_array_unref(b);
}


/**
 * @brief Podproces: home_dir z S31_HOME_ENV, i18n_init(), jazyk cs jako emulátor, gettext().
 * @return S31_CHILD_TRANSLATED, S31_CHILD_UNTRANSLATED, 2 = chybí proměnná.
 */
static int child_main(void)
{
    const char *home = g_getenv(S31_HOME_ENV);
    if (!home) return 2;
    g_sdlapp->paths = sdlapp_paths_new();
    g_free(g_sdlapp->paths->home_dir);
    g_sdlapp->paths->home_dir = g_strdup(home);
    i18n_init();
    i18n_lang_set(I18N_LANG_CS);
    const char *t = gettext(S31_MSGID);
    const char *loc = setlocale(LC_ALL, NULL);
    printf("locale %s, gettext -> '%s'\n", loc ? loc : "(null)", t);
    return strcmp(t, S31_MSGSTR) == 0 ? S31_CHILD_TRANSLATED : S31_CHILD_UNTRANSLATED;
}


/**
 * @brief Spustí podproces v prostředí bez proměnných locale a s proměnnou @p var = @p value.
 * @param var Jméno proměnné, NULL = žádná navíc. @param value Hodnota.
 * @return Návratový kód podprocesu (-1 = nespustil se).
 */
static int run_child(const char *var, const char *value)
{
    static const char *const locale_vars[] = {"LANG", "LC_ALL", "LC_CTYPE", "LC_MESSAGES", "LANGUAGE"};
    char **env = g_get_environ();
    for (size_t i = 0; i < G_N_ELEMENTS(locale_vars); i++) env = g_environ_unsetenv(env, locale_vars[i]);
    if (var) env = g_environ_setenv(env, var, value, TRUE);
    env = g_environ_setenv(env, S31_HOME_ENV, s_home, TRUE);
    char *argv[] = {s_self, (char *) S31_CHILD_ARG, NULL};
    char *out = NULL, *err = NULL;
    int status = 0;
    GError *e = NULL;
    gboolean ok = g_spawn_sync(NULL, argv, env, G_SPAWN_DEFAULT, NULL, NULL, &out, &err, &status, &e);
    printf("env %s%s%s: %s%s", var ? var : "(no LANG, no LC_*)", var ? "=" : "", var ? value : "",
           out ? out : "", (out && *out) ? "" : "\n");
    if (err && *err) printf("  stderr: %s", err);
    int rc = -1;
    if (ok) {
        GError *ee = NULL;
        rc = g_spawn_check_wait_status(status, &ee) ? 0 : (ee && ee->domain == G_SPAWN_EXIT_ERROR ? ee->code : -1);
        g_clear_error(&ee);
    } else {
        printf("  spawn failed: %s\n", e ? e->message : "?");
    }
    g_clear_error(&e);
    g_free(out);
    g_free(err);
    g_strfreev(env);
    return rc;
}


void setUp(void)
{
    char *name = g_strdup_printf("mz_s31_program-ř_%u", (unsigned) g_random_int());
    s_home = g_build_filename(g_get_tmp_dir(), name, NULL);
    g_free(name);
    char *dir = g_build_filename(s_home, "locale", "cs", "LC_MESSAGES", NULL);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(dir, 0755));
    char *mo = g_build_filename(dir, I18N_TEXTDOMAIN ".mo", NULL);
    write_mo(mo);
    g_free(mo);
    g_free(dir);
}

void tearDown(void)
{
    char *dir = g_build_filename(s_home, "locale", "cs", "LC_MESSAGES", NULL);
    char *mo = g_build_filename(dir, I18N_TEXTDOMAIN ".mo", NULL);
    g_remove(mo);
    g_free(mo);
    for (int up = 0; up < 3; up++) {
        g_rmdir(dir);
        char *parent = g_path_get_dirname(dir);
        g_free(dir);
        dir = parent;
    }
    g_free(dir);
    g_rmdir(s_home);
    g_free(s_home);
    s_home = NULL;
}


/**
 * @brief Bez LANG a LC_* (spuštění z Průzkumníka): jazyk cs se načte z adresáře s diakritikou.
 *
 * Jen ve Windows, kde je locale CRT bez proměnných podle systému. Jinde
 * (Linux) je proces bez LANG a LC_* v locale "C" a platí totéž co pro
 * LC_ALL=C: libintl LANGUAGE nebere a překlad nevrací (glibc ani po přepnutí
 * LC_MESSAGES a LC_CTYPE na "C.UTF-8", vyzkoušeno 2026-12-08). Tam jen
 * výpis; podproces musí doběhnout.
 */
void test_i18n_utf8_home_no_locale_env(void)
{
    const int rc = run_child(NULL, NULL);
#ifdef _WIN32
    TEST_ASSERT_EQUAL_INT_MESSAGE(S31_CHILD_TRANSLATED, rc, "translated without LANG and LC_*");
#else
    TEST_ASSERT_TRUE_MESSAGE(rc == S31_CHILD_TRANSLATED || rc == S31_CHILD_UNTRANSLATED, "the child process ran");
    printf("  (no LANG, no LC_*: locale \"C\" outside Windows, %s; not checked)\n",
           rc == S31_CHILD_TRANSLATED ? "translated" : "not translated");
#endif
}

/** @brief LC_ALL=en_US (CRT v kódové stránce ANSI): jazyk cs se načte z adresáře s diakritikou. */
void test_i18n_utf8_home_lc_all_en_us(void)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(S31_CHILD_TRANSLATED, run_child("LC_ALL", "en_US"), "translated with LC_ALL=en_US");
}

/** @brief LANG=cs_CZ.UTF-8 (CRT v UTF-8, jako shell MSYS2): jazyk cs se načte (prošlo i před opravou). */
void test_i18n_utf8_home_lang_utf8(void)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(S31_CHILD_TRANSLATED, run_child("LANG", "cs_CZ.UTF-8"), "translated with LANG=cs_CZ.UTF-8");
}

/** @brief LC_ALL=C: jen výpis (libintl v locale "C" LANGUAGE nebere); podproces musí doběhnout. */
void test_i18n_utf8_home_lc_all_c_info(void)
{
    const int rc = run_child("LC_ALL", "C");
    TEST_ASSERT_TRUE_MESSAGE(rc == S31_CHILD_TRANSLATED || rc == S31_CHILD_UNTRANSLATED, "the child process ran");
    printf("  (LC_ALL=C: %s; not checked)\n", rc == S31_CHILD_TRANSLATED ? "translated" : "not translated");
}


int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], S31_CHILD_ARG) == 0) return child_main();

    mztest_parse_args(argc, argv);
    if (g_path_is_absolute(argv[0])) {
        s_self = g_strdup(argv[0]);
    } else {
        char *cwd = g_get_current_dir();
        s_self = g_build_filename(cwd, argv[0], NULL);
        g_free(cwd);
    }

    UNITY_BEGIN();
    RUN_TEST(test_i18n_utf8_home_no_locale_env);
    RUN_TEST(test_i18n_utf8_home_lc_all_en_us);
    RUN_TEST(test_i18n_utf8_home_lang_utf8);
    RUN_TEST(test_i18n_utf8_home_lc_all_c_info);
    int result = UNITY_END();

    g_free(s_self);
    return result;
}
