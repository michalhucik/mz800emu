/**
 * @file   test_sdlapp_options.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @brief  Unit testy validace sdlapp_options framework.
 *
 * Pokrývá:
 *  - whitelist (neznámá option = chyba)
 *  - VALUE bez následující hodnoty = chyba
 *  - ENUM value type (povolené hodnoty + odmítnutí ostatních)
 *  - BOOL_ON_OFF (přesně "on"/"off", odmítnutí "yes"/"true"/"1")
 *  - UINT (jen číslice, odmítnutí "-1" / "abc" / prázdné)
 *  - STRING (libovolná hodnota projde)
 *  - FLAG nemá value (negativní + pozitivní zápis)
 *  - (Windows) hodnoty voleb v UTF-8 ze skutečné příkazové řádky: test
 *    spustí sám sebe (CreateProcessW, příkazová řádka v UTF-16 jako
 *    z Průzkumníka nebo shellu) s volbou --child-print a cestami se znaky
 *    v kódové stránce ANSI i mimo ni; podproces zavolá
 *    sdlapp_options_init() se skutečným argv z main() a vypíše hodnoty
 *    voleb --cfg-dir, --config, --run-mzf, --replay a --imgui-ini (krok S33)
 *
 * Standalone test - linkuje s Unity + sdlapp_options.o.
 */

#include "unity.h"

#include "libs/sdlapp/sdlapp_options.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <glib.h>
#endif

/* ========================================================================
 * Sdílené allowed-values seznamy pro testovací schémata
 * ======================================================================== */

static const char *const MODE_VALUES[] = { "off", "window", "always", NULL };

/** @brief Testovací schéma pokrývající všechny value_type varianty. */
static const st_SDLAPP_OPTION_DEF g_test_options[] = {
    { "--help",       SDLAPP_OPTION_FLAG,  SDLAPP_OPTVAL_NONE,        NULL,        NULL,
      "Help" },
    { "--no-save",    SDLAPP_OPTION_FLAG,  SDLAPP_OPTVAL_NONE,        NULL,        NULL,
      "No save flag" },
    { "--mode",       SDLAPP_OPTION_VALUE, SDLAPP_OPTVAL_ENUM,        MODE_VALUES, "<off|window|always>",
      "Mode enum" },
    { "--save-on",    SDLAPP_OPTION_VALUE, SDLAPP_OPTVAL_BOOL_ON_OFF, NULL,        "<on|off>",
      "On/off flag value" },
    { "--chunk-mb",   SDLAPP_OPTION_VALUE, SDLAPP_OPTVAL_UINT,        NULL,        "<N>",
      "Unsigned integer" },
    { "--dir",        SDLAPP_OPTION_VALUE, SDLAPP_OPTVAL_STRING,      NULL,        "<dirpath>",
      "Free-form string" },
    /* Testovací paralely k --all-traces-* shorthand options v src/main.c.
     * Validují, že parser akceptuje stejnou ENUM + STRING strukturu. */
    { "--all-traces-mode", SDLAPP_OPTION_VALUE, SDLAPP_OPTVAL_ENUM,        MODE_VALUES, "<off|window|always>",
      "Trace-suite shorthand mode" },
    { "--all-traces-dir",  SDLAPP_OPTION_VALUE, SDLAPP_OPTVAL_STRING,      NULL,        "<dirpath>",
      "Trace-suite shorthand dir" },
    { NULL, SDLAPP_OPTION_FLAG, SDLAPP_OPTVAL_NONE, NULL, NULL, NULL }
};


/* ========================================================================
 * setUp / tearDown
 * ======================================================================== */

void setUp(void)
{
    /* Reset interního stavu před každým testem - re-inicializace s prázdným
     * argv. Konkrétní test si pak nahradí přes sdlapp_options_init(). */
    sdlapp_options_init(0, NULL);
}

void tearDown(void)
{
    sdlapp_options_init(0, NULL);
}


/* ========================================================================
 * Pomocné helpery
 * ======================================================================== */

/**
 * @brief Spustit validate pro konkrétní argv, vrátit výsledek.
 *
 * @param argc Počet argumentů (včetně argv[0]).
 * @param argv Pole argumentů. Není modifikováno.
 * @return Výsledek sdlapp_options_validate().
 */
static bool run_validate(int argc, char **argv)
{
    sdlapp_options_init(argc, argv);
    return sdlapp_options_validate(g_test_options);
}


/* ========================================================================
 * Testy: whitelist
 * ======================================================================== */

void test_no_args_only_argv0_passes(void)
{
    char *argv[] = { (char *)"prog" };
    TEST_ASSERT_TRUE(run_validate(1, argv));
}

void test_known_flag_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--help" };
    TEST_ASSERT_TRUE(run_validate(2, argv));
}

void test_unknown_option_fails(void)
{
    char *argv[] = { (char *)"prog", (char *)"--foobar" };
    TEST_ASSERT_FALSE(run_validate(2, argv));
}

void test_unknown_option_after_known_fails(void)
{
    char *argv[] = { (char *)"prog", (char *)"--no-save", (char *)"--xyz" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}


/* ========================================================================
 * Testy: VALUE bez hodnoty
 * ======================================================================== */

void test_value_option_without_value_fails(void)
{
    char *argv[] = { (char *)"prog", (char *)"--mode" };
    TEST_ASSERT_FALSE(run_validate(2, argv));
}

void test_value_option_followed_by_argv0_end_fails(void)
{
    /* --dir je VALUE, za ním už nic - missing value */
    char *argv[] = { (char *)"prog", (char *)"--no-save", (char *)"--dir" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}


/* ========================================================================
 * Testy: ENUM (value_type=ENUM)
 * ======================================================================== */

void test_enum_off_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--mode", (char *)"off" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_enum_window_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--mode", (char *)"window" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_enum_always_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--mode", (char *)"always" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_enum_invalid_value_fails(void)
{
    /* "banana" není v MODE_VALUES - musí selhat */
    char *argv[] = { (char *)"prog", (char *)"--mode", (char *)"banana" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}

void test_enum_case_sensitive_fails(void)
{
    /* "Always" (capitalized) není v MODE_VALUES - case sensitive */
    char *argv[] = { (char *)"prog", (char *)"--mode", (char *)"Always" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}


/* ========================================================================
 * Testy: BOOL_ON_OFF (Michalův primární use-case "yes" místo "on")
 * ======================================================================== */

void test_bool_on_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--save-on", (char *)"on" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_bool_off_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--save-on", (char *)"off" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_bool_yes_fails(void)
{
    /* Klíčový bug: "yes" by tiše prošlo. Musí selhat. */
    char *argv[] = { (char *)"prog", (char *)"--save-on", (char *)"yes" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}

void test_bool_no_fails(void)
{
    char *argv[] = { (char *)"prog", (char *)"--save-on", (char *)"no" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}

void test_bool_true_fails(void)
{
    char *argv[] = { (char *)"prog", (char *)"--save-on", (char *)"true" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}

void test_bool_one_fails(void)
{
    char *argv[] = { (char *)"prog", (char *)"--save-on", (char *)"1" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}

void test_bool_capitalized_fails(void)
{
    /* "On" capitalized - case sensitive */
    char *argv[] = { (char *)"prog", (char *)"--save-on", (char *)"On" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}


/* ========================================================================
 * Testy: UINT (chunk-mb, max-total-mb)
 * ======================================================================== */

void test_uint_zero_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--chunk-mb", (char *)"0" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_uint_positive_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--chunk-mb", (char *)"64" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_uint_large_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--chunk-mb", (char *)"4294967295" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_uint_negative_fails(void)
{
    /* "-1" není čistě číslice - musí selhat (jen 0-9 znaky). */
    char *argv[] = { (char *)"prog", (char *)"--chunk-mb", (char *)"-1" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}

void test_uint_alpha_fails(void)
{
    char *argv[] = { (char *)"prog", (char *)"--chunk-mb", (char *)"abc" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}

void test_uint_mixed_fails(void)
{
    /* "12abc" - začíná číslicí, ale obsahuje písmena */
    char *argv[] = { (char *)"prog", (char *)"--chunk-mb", (char *)"12abc" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}

void test_uint_empty_fails(void)
{
    /* prázdný string - vyloučení edge case */
    char *argv[] = { (char *)"prog", (char *)"--chunk-mb", (char *)"" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}

void test_uint_with_plus_sign_fails(void)
{
    /* "+10" - znaménko není akceptované */
    char *argv[] = { (char *)"prog", (char *)"--chunk-mb", (char *)"+10" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}


/* ========================================================================
 * Testy: STRING (libovolná hodnota projde)
 * ======================================================================== */

void test_string_anything_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--dir", (char *)"./logs/run-1/" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_string_with_special_chars_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--dir", (char *)"C:\\Users\\Test Path\\With Spaces" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_string_value_starting_with_dash_passes(void)
{
    /* Hodnota začínající '-' je legitimní (např. v cestě). Validate ji
     * nesmí odmítnout - explicitně skipne `i++` v parseru. */
    char *argv[] = { (char *)"prog", (char *)"--dir", (char *)"-some-weird-name" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}


/* ========================================================================
 * Testy: kombinace (více options za sebou)
 * ======================================================================== */

void test_combined_valid_options_pass(void)
{
    char *argv[] = {
        (char *)"prog",
        (char *)"--mode",     (char *)"always",
        (char *)"--save-on",  (char *)"on",
        (char *)"--chunk-mb", (char *)"32",
        (char *)"--dir",      (char *)"./logs/",
        (char *)"--no-save",
    };
    TEST_ASSERT_TRUE(run_validate(10, argv));
}

void test_combined_with_one_invalid_fails(void)
{
    /* První 3 jsou OK, "yes" v 4. má selhat */
    char *argv[] = {
        (char *)"prog",
        (char *)"--mode",     (char *)"window",
        (char *)"--chunk-mb", (char *)"64",
        (char *)"--save-on",  (char *)"yes",   /* BUG case */
    };
    TEST_ASSERT_FALSE(run_validate(7, argv));
}


/* ========================================================================
 * --all-traces-mode / --all-traces-dir shorthand
 * ======================================================================== */

void test_all_traces_mode_always_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--all-traces-mode", (char *)"always" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_all_traces_mode_window_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--all-traces-mode", (char *)"window" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_all_traces_mode_off_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--all-traces-mode", (char *)"off" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}

void test_all_traces_mode_invalid_fails(void)
{
    char *argv[] = { (char *)"prog", (char *)"--all-traces-mode", (char *)"banana" };
    TEST_ASSERT_FALSE(run_validate(3, argv));
}

void test_all_traces_dir_passes(void)
{
    char *argv[] = { (char *)"prog", (char *)"--all-traces-dir", (char *)"./logs/run-1/" };
    TEST_ASSERT_TRUE(run_validate(3, argv));
}


/* ========================================================================
 * Testy: opakovaná VALUE option (sdlapp_option_count / _value_nth)
 * ======================================================================== */

void test_repeated_value_option_count_and_nth(void)
{
    /* Obě formy zápisu, mezi výskyty jiná volba; pouhý prefix jména
     * (--di) se za výskyt nepočítá. */
    char *argv[] = { (char *)"prog", (char *)"--dir", (char *)"a", (char *)"--no-save",
                     (char *)"--dir=b", (char *)"--dir", (char *)"c" };
    TEST_ASSERT_TRUE(run_validate(7, argv));
    TEST_ASSERT_EQUAL_INT(3, sdlapp_option_count("--dir"));
    TEST_ASSERT_EQUAL_STRING("a", sdlapp_option_value_nth("--dir", 0));
    TEST_ASSERT_EQUAL_STRING("b", sdlapp_option_value_nth("--dir", 1));
    TEST_ASSERT_EQUAL_STRING("c", sdlapp_option_value_nth("--dir", 2));
    TEST_ASSERT_NULL(sdlapp_option_value_nth("--dir", 3));
    TEST_ASSERT_NULL(sdlapp_option_value_nth("--dir", -1));
    /* sdlapp_option_value() vrací dál první výskyt. */
    TEST_ASSERT_EQUAL_STRING("a", sdlapp_option_value("--dir"));
    TEST_ASSERT_EQUAL_INT(0, sdlapp_option_count("--mode"));
    TEST_ASSERT_EQUAL_INT(0, sdlapp_option_count("--di"));
}

void test_all_traces_combined_with_per_subsystem_passes(void)
{
    /* Realistický CLI: shorthand + jeden per-subsystem override.
     * Parser musí akceptovat oba (validace neřeší semantic precedence,
     * jen syntax). */
    char *argv[] = {
        (char *)"prog",
        (char *)"--all-traces-mode", (char *)"always",
        (char *)"--all-traces-dir",  (char *)"./traces/",
        (char *)"--mode",            (char *)"off",   /* per-subsystem override */
    };
    TEST_ASSERT_TRUE(run_validate(7, argv));
}


/** @brief Argument, který není volba ani její hodnota, je soubor. */
void test_files_without_option(void)
{
    char *argv[] = { (char *)"prog", (char *)"a.dsk", (char *)"--dir", (char *)"d", (char *)"-", (char *)"",
                     (char *)"--no-save", (char *)"b.mzf" };
    TEST_ASSERT_TRUE(run_validate(8, argv));
    TEST_ASSERT_EQUAL_INT(2, sdlapp_option_file_count());
    TEST_ASSERT_EQUAL_STRING("a.dsk", sdlapp_option_file(0));
    TEST_ASSERT_EQUAL_STRING("b.mzf", sdlapp_option_file(1));
    TEST_ASSERT_NULL(sdlapp_option_file(2));
    TEST_ASSERT_NULL(sdlapp_option_file(-1));
    sdlapp_options_init(8, argv);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, sdlapp_option_file_count(), "files are known only after validation");
}

/** @brief Za "--" jsou jen soubory, i se jménem volby. */
void test_double_dash_ends_options(void)
{
    char *argv[] = { (char *)"prog", (char *)"--no-save", (char *)"--", (char *)"--dir", (char *)"--foobar", (char *)"x" };
    TEST_ASSERT_TRUE(run_validate(6, argv));
    TEST_ASSERT_EQUAL_INT(3, sdlapp_option_file_count());
    TEST_ASSERT_EQUAL_STRING("--dir", sdlapp_option_file(0));
    TEST_ASSERT_TRUE(sdlapp_option_present("--no-save"));
    TEST_ASSERT_FALSE(sdlapp_option_present("--dir"));
    TEST_ASSERT_NULL(sdlapp_option_value("--dir"));
    TEST_ASSERT_EQUAL_INT(0, sdlapp_option_count("--dir"));
}

/** @brief Jen soubory a povolená volba, jiná volba ne. */
void test_only_files(void)
{
    char *argv[] = { (char *)"prog", (char *)"a.dsk", (char *)"--no-save", (char *)"--dir=d" };
    TEST_ASSERT_TRUE(run_validate(1, argv));
    TEST_ASSERT_TRUE(sdlapp_options_only_files(NULL));
    TEST_ASSERT_TRUE(run_validate(2, argv));
    TEST_ASSERT_TRUE(sdlapp_options_only_files("--no-save"));
    TEST_ASSERT_TRUE(run_validate(3, argv));
    TEST_ASSERT_FALSE(sdlapp_options_only_files(NULL));
    TEST_ASSERT_TRUE(sdlapp_options_only_files("--no-save"));
    TEST_ASSERT_TRUE(run_validate(4, argv));
    TEST_ASSERT_FALSE(sdlapp_options_only_files("--no-save"));
}


/* ========================================================================
 * Testy: hodnoty voleb v UTF-8 ze skutečné příkazové řádky (Windows, S33)
 * ======================================================================== */

#ifdef _WIN32

/** @brief Volba, se kterou test spustí sám sebe jako podproces (child_print_main()). */
#define CHILD_FLAG "--child-print"

/** @brief Volby s cestou, jejichž hodnoty podproces vypíše (main.c, main_pipe.c). */
static const char *const CHILD_OPTIONS[] = { "--cfg-dir", "--config", "--run-mzf", "--replay", "--imgui-ini", NULL };


/**
 * @brief Vypíše bajty řetězce hexadecimálně (bez oddělovačů), NULL jako "-".
 * @param s Řetězec nebo NULL.
 */
static void child_print_hex(const char *s)
{
    if (!s)
    {
        printf("-");
        return;
    }
    for (const unsigned char *p = (const unsigned char *) s; *p; p++) printf("%02x", *p);
}


/**
 * @brief Podproces: sdlapp_options_init() se skutečným argv a výpis hodnot voleb.
 *
 * Pro každou volbu z CHILD_OPTIONS řádek "<volba> <hex hodnoty>" (hodnota
 * z sdlapp_option_value(), "-" = NULL). Pak totéž s předponou "aug" po
 * sdlapp_options_init() s argv doplněným na konci o --headless (stejně
 * jako režim MCP pipe, main_pipe.c _inject_headless_flag()). Nakonec
 * řádky "argv<i> <hex>" s bajty argv z main() pro výpis při selhání.
 *
 * @param argc Počet argumentů z main().
 * @param argv Argumenty z main() (v kódové stránce ANSI).
 * @return 0.
 */
static int child_print_main(int argc, char **argv)
{
    sdlapp_options_init(argc, argv);
    for (int i = 0; CHILD_OPTIONS[i]; i++)
    {
        printf("%s ", CHILD_OPTIONS[i]);
        child_print_hex(sdlapp_option_value(CHILD_OPTIONS[i]));
        printf("\n");
    }
    char **aug = g_new0(char *, (gsize) argc + 2);
    for (int i = 0; i < argc; i++) aug[i] = argv[i];
    aug[argc] = (char *) "--headless";
    sdlapp_options_init(argc + 1, aug);
    for (int i = 0; CHILD_OPTIONS[i]; i++)
    {
        printf("aug%s ", CHILD_OPTIONS[i]);
        child_print_hex(sdlapp_option_value(CHILD_OPTIONS[i]));
        printf("\n");
    }
    for (int i = 0; i < argc; i++)
    {
        printf("argv%d ", i);
        child_print_hex(argv[i]);
        printf("\n");
    }
    fflush(stdout);
    return 0;
}


/**
 * @brief Spustí tento test jako podproces s argumenty @p args_utf8 a vrátí jeho stdout.
 *
 * Příkazová řádka "<binárka testu>" --child-print <args_utf8> jde do
 * CreateProcessW() v UTF-16; argv podprocesu tedy odvodí CRT stejně jako
 * u emulátoru spuštěného z Průzkumníka nebo shellu (stejný toolchain).
 * Argumenty v @p args_utf8 nesmí obsahovat mezery ani uvozovky (nekvotují se).
 *
 * @param args_utf8 Argumenty oddělené mezerou, v UTF-8.
 * @return Výstup podprocesu (g_free()), nebo NULL, když se podproces nespustil
 *         nebo do 30 s neskončil.
 */
static char *run_child(const char *args_utf8)
{
    wchar_t exe_w[4096];
    const DWORD n = GetModuleFileNameW(NULL, exe_w, G_N_ELEMENTS(exe_w));
    if (n == 0 || n >= G_N_ELEMENTS(exe_w)) return NULL;
    char *exe = g_utf16_to_utf8((const gunichar2 *) exe_w, -1, NULL, NULL, NULL);
    char *cmd = g_strdup_printf("\"%s\" " CHILD_FLAG " %s", exe, args_utf8);
    gunichar2 *cmd_w = g_utf8_to_utf16(cmd, -1, NULL, NULL, NULL);
    g_free(exe);
    g_free(cmd);
    if (!cmd_w) return NULL;

    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0))
    {
        g_free(cmd_w);
        return NULL;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    const BOOL ok = CreateProcessW(exe_w, (wchar_t *) cmd_w, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi);
    g_free(cmd_w);
    CloseHandle(wr);
    if (!ok)
    {
        CloseHandle(rd);
        return NULL;
    }
    GString *out = g_string_new(NULL);
    char buf[4096];
    DWORD got = 0;
    while (ReadFile(rd, buf, sizeof(buf), &got, NULL) && got > 0) g_string_append_len(out, buf, (gssize) got);
    CloseHandle(rd);
    const DWORD w = WaitForSingleObject(pi.hProcess, 30000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (w != WAIT_OBJECT_0)
    {
        g_string_free(out, TRUE);
        return NULL;
    }
    return g_string_free(out, FALSE);
}


/**
 * @brief Hodnota řádku "<key> <hex>" z výstupu podprocesu převedená zpět na řetězec.
 *
 * @param out Výstup run_child().
 * @param key Klíč řádku (volba, případně s předponou "aug").
 * @return Hodnota (g_free()); "(null)" pro "-"; "(missing)", když řádek chybí.
 */
static char *child_value(const char *out, const char *key)
{
    char **lines = g_strsplit(out, "\n", -1);
    char *res = NULL;
    const size_t klen = strlen(key);
    for (int i = 0; lines[i] && !res; i++)
    {
        g_strchomp(lines[i]);
        if (strncmp(lines[i], key, klen) != 0 || lines[i][klen] != ' ') continue;
        const char *hex = lines[i] + klen + 1;
        if (strcmp(hex, "-") == 0)
        {
            res = g_strdup("(null)");
            break;
        }
        GString *s = g_string_new(NULL);
        for (const char *p = hex; p[0] && p[1]; p += 2)
        {
            unsigned v = 0;
            sscanf(p, "%2x", &v);
            g_string_append_c(s, (char) v);
        }
        res = g_string_free(s, FALSE);
    }
    g_strfreev(lines);
    return res ? res : g_strdup("(missing)");
}


/**
 * @brief Spustí podproces s cestami ve složce @p dir a ověří hodnoty všech voleb.
 *
 * Volby: --cfg-dir=<D>, --config <D>\emu.ini, --run-mzf=<D>\prog.mzf,
 * --replay <D>\rec.mzr, --imgui-ini=<D>\ui.ini, kde <D> = C:\s33\<dir>
 * (soubory nemusí existovat, test čte jen hodnoty). Očekává hodnoty
 * v UTF-8 (shodné se zadaným textem), a to i po doplnění --headless.
 *
 * @param dir Jméno složky v UTF-8 (bez mezer a uvozovek).
 */
static void check_child_paths(const char *dir)
{
    char *d = g_strdup_printf("C:\\s33\\%s", dir);
    char *want[5];
    want[0] = g_strdup(d);
    want[1] = g_strdup_printf("%s\\emu.ini", d);
    want[2] = g_strdup_printf("%s\\prog.mzf", d);
    want[3] = g_strdup_printf("%s\\rec.mzr", d);
    want[4] = g_strdup_printf("%s\\ui.ini", d);
    char *args = g_strdup_printf("--cfg-dir=%s --config %s --run-mzf=%s --replay %s --imgui-ini=%s",
                                 want[0], want[1], want[2], want[3], want[4]);
    char *out = run_child(args);
    TEST_ASSERT_NOT_NULL_MESSAGE(out, "the child process ran");
    printf("child output for '%s':\n%s", dir, out);
    for (int k = 0; k < 2; k++)
    {
        for (int i = 0; CHILD_OPTIONS[i]; i++)
        {
            char *key = g_strdup_printf("%s%s", k ? "aug" : "", CHILD_OPTIONS[i]);
            char *got = child_value(out, key);
            char *msg = g_strdup_printf("%s in folder '%s'", key, dir);
            TEST_ASSERT_EQUAL_STRING_MESSAGE(want[i], got, msg);
            g_free(msg);
            g_free(got);
            g_free(key);
        }
    }
    g_free(out);
    g_free(args);
    for (int i = 0; i < 5; i++) g_free(want[i]);
    g_free(d);
}


/** @brief Jen ASCII: hodnoty beze změny. */
void test_child_utf8_ascii_path(void)
{
    check_child_paths("plain");
}

/** @brief Česká písmena (v CP1250 i jiných kódových stránkách ANSI s nimi): hodnota v UTF-8. */
void test_child_utf8_acp_path(void)
{
    check_child_paths("nastavení-ř");
}

/**
 * @brief Ukrajinská a japonská písmena, jejichž obraz v kódové stránce ANSI je celý v ASCII.
 *
 * V CP1250 jsou "файл" i "テ" bez náhrady: argv má na jejich místě "?"
 * (3Fh) a argument je celý v ASCII (změřeno sondou v kroku S33).
 * Do kroku S33 se takový argument nahrazoval jen při shodě s UTF-8, a celé
 * nahrazení se proto zahodilo (hodnota "C:\s33\????-?").
 */
void test_child_utf8_lossy_ascii_path(void)
{
    check_child_paths("файл-テ");
}

/**
 * @brief Tatáž písmena s "ー" (U+30FC): v CP1250 best fit na 97h, argument tedy není celý v ASCII.
 *
 * Tento případ fungoval i před krokem S33 (argument s bajtem nad 7Fh se
 * nahrazoval vždy); test hlídá, že to platí dál.
 */
void test_child_utf8_lossy_nonascii_path(void)
{
    check_child_paths("файл-テープ");
}

/** @brief Znak mimo CP1250 s náhradou best fit do ASCII ("à" na "a"): hodnota v UTF-8. */
void test_child_utf8_bestfit_path(void)
{
    check_child_paths("càt");
}

/**
 * @brief Jiný rozklad příkazové řádky: argv zůstane beze změny.
 *
 * "＂" (U+FF02) dá v kódové stránce ANSI best fit na uvozovku; CRT ji
 * při rozkladu argv odstraní (argv "C:\s33\ab"), CommandLineToArgvW ne
 * (změřeno sondou S33). Argument se s převodem do kódové stránky ANSI
 * neshoduje, celé argv proto zůstane z main(), jako dřív.
 */
void test_child_utf8_other_split_keeps_argv(void)
{
    char *out = run_child("--cfg-dir=C:\\s33\\a\xef\xbc\x82" "b");
    TEST_ASSERT_NOT_NULL_MESSAGE(out, "the child process ran");
    printf("child output (U+FF02):\n%s", out);
    char *got = child_value(out, "--cfg-dir");
    TEST_ASSERT_EQUAL_STRING("C:\\s33\\ab", got);
    g_free(got);
    g_free(out);
}

#endif /* _WIN32 */


/* ========================================================================
 * Test runner
 * ======================================================================== */

int main(int argc, char **argv)
{
#ifdef _WIN32
    if (argc >= 2 && strcmp(argv[1], CHILD_FLAG) == 0) return child_print_main(argc, argv);
#else
    (void) argc;
    (void) argv;
#endif
    UNITY_BEGIN();

    /* whitelist */
    RUN_TEST(test_no_args_only_argv0_passes);
    RUN_TEST(test_known_flag_passes);
    RUN_TEST(test_unknown_option_fails);
    RUN_TEST(test_unknown_option_after_known_fails);

    /* missing value */
    RUN_TEST(test_value_option_without_value_fails);
    RUN_TEST(test_value_option_followed_by_argv0_end_fails);

    /* enum */
    RUN_TEST(test_enum_off_passes);
    RUN_TEST(test_enum_window_passes);
    RUN_TEST(test_enum_always_passes);
    RUN_TEST(test_enum_invalid_value_fails);
    RUN_TEST(test_enum_case_sensitive_fails);

    /* bool on/off */
    RUN_TEST(test_bool_on_passes);
    RUN_TEST(test_bool_off_passes);
    RUN_TEST(test_bool_yes_fails);
    RUN_TEST(test_bool_no_fails);
    RUN_TEST(test_bool_true_fails);
    RUN_TEST(test_bool_one_fails);
    RUN_TEST(test_bool_capitalized_fails);

    /* uint */
    RUN_TEST(test_uint_zero_passes);
    RUN_TEST(test_uint_positive_passes);
    RUN_TEST(test_uint_large_passes);
    RUN_TEST(test_uint_negative_fails);
    RUN_TEST(test_uint_alpha_fails);
    RUN_TEST(test_uint_mixed_fails);
    RUN_TEST(test_uint_empty_fails);
    RUN_TEST(test_uint_with_plus_sign_fails);

    /* string */
    RUN_TEST(test_string_anything_passes);
    RUN_TEST(test_string_with_special_chars_passes);
    RUN_TEST(test_string_value_starting_with_dash_passes);

    /* combined */
    RUN_TEST(test_combined_valid_options_pass);
    RUN_TEST(test_combined_with_one_invalid_fails);

    /* --all-traces-* shorthand */
    RUN_TEST(test_all_traces_mode_always_passes);
    RUN_TEST(test_all_traces_mode_window_passes);
    RUN_TEST(test_all_traces_mode_off_passes);
    RUN_TEST(test_all_traces_mode_invalid_fails);
    RUN_TEST(test_all_traces_dir_passes);
    RUN_TEST(test_all_traces_combined_with_per_subsystem_passes);

    /* opakovaná volba */
    RUN_TEST(test_repeated_value_option_count_and_nth);
    RUN_TEST(test_files_without_option);
    RUN_TEST(test_double_dash_ends_options);
    RUN_TEST(test_only_files);

#ifdef _WIN32
    /* hodnoty voleb v UTF-8 ze skutečné příkazové řádky (podproces) */
    RUN_TEST(test_child_utf8_ascii_path);
    RUN_TEST(test_child_utf8_acp_path);
    RUN_TEST(test_child_utf8_lossy_ascii_path);
    RUN_TEST(test_child_utf8_lossy_nonascii_path);
    RUN_TEST(test_child_utf8_bestfit_path);
    RUN_TEST(test_child_utf8_other_split_keeps_argv);
#endif

    return UNITY_END();
}
