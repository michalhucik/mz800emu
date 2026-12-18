/**
 * @file   test_generic_driver_safe_save.c
 * @brief  Unit testy bezpečného uložení existujícího obrazu (generic_driver_save_memory_safe()).
 *
 * Ověřuje rozhodnutí 1 až 6 plánu rc-save (E2a a opravy po revizi):
 *  - úspěch: originál má obsah obrazu a jeho délku (delší se zkrátí, kratší
 *    prodlouží), obnovovací kopie po úspěchu nezůstane;
 *  - vložená chyba v každé fázi kopie (vytvoření, zápis, flush, sync, kontrola
 *    délky, close): originál má původní délku i obsah, nedokončená kopie
 *    zmizí, struktura kopie nic nevede;
 *  - vložená chyba v každé fázi originálu (open, zápis uprostřed, flush, sync,
 *    truncate, close): chyba se ohlásí, existuje čitelná kopie shodná bajt
 *    po bajtu s obrazem, jméno `<stem>.rescue-YYYYMMDD-HHMMSS[-N].<ext>`;
 *    opakování bez chyby zapíše originál a kopii smaže;
 *  - opakování: shodná kopie se použije znovu, po změně obrazu vznikne nová
 *    a stará zmizí; selže-li nová kopie, starší úplná zůstane;
 *  - pevný odkaz: obě jména čtou po uložení (i po chybě a opakování) totéž
 *    a jsou dál týž soubor;
 *  - neexistující originál se bez GENERIC_DRIVER_SAVE_CREATE_MISSING
 *    nevytvoří, s ním se vytvoří znovu; skutečně nezapisovatelný originál
 *    (atribut jen pro čtení) nechá kopii; cesta s diakritikou;
 *  - náhradní adresář kopie (opravy po revizi): selže-li kopie vedle
 *    originálu, vznikne v náhradním adresáři; při chybě originálu tam
 *    zůstane; selže-li i ona, fáze obou; adresář, který nejde vytvořit;
 *  - synchronizace s EINVAL, ENOTSUP, EOPNOTSUPP není chyba, jiná ano;
 *  - změřený čas uložení a synchronizace u největších obrazů (výpis).
 *
 * Každý test pracuje ve vlastním podadresáři dočasného adresáře testu.
 * Výpisy anglicky.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#include "mztest.h"

#include <string.h>
#include <errno.h>
#include <glib.h>
#include <glib/gstdio.h>

#ifdef G_OS_WIN32
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif

#include "libs/generic_driver/generic_driver.h"
#include "libs/generic_driver/memory_driver.h"


/** @brief Dočasný adresář celého testu. */
static char *s_root = NULL;
/** @brief Adresář právě běžícího testu (podadresář s_root). */
static char *s_dir = NULL;
/** @brief Pořadí testu (jméno podadresáře). */
static unsigned s_seq = 0;


/** @brief Před testem: nový prázdný podadresář, vložení chyby vypnuté. */
void setUp ( void ) {
    char name[32];
    snprintf ( name, sizeof ( name ), "t%03u", ++s_seq );
    g_free ( s_dir );
    s_dir = g_build_filename ( s_root, name, NULL );
    TEST_ASSERT_EQUAL_INT ( 0, g_mkdir_with_parents ( s_dir, 0755 ) );
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_NONE, 0 );
}


/** @brief Po testu: vložení chyby vypnuté (soubory smaže main()). */
void tearDown ( void ) {
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_NONE, 0 );
}


/* ------------------------------------------------------------------ */
/* Pomocné funkce                                                      */
/* ------------------------------------------------------------------ */

/** @brief Vyplní buffer vzorem závislým na semínku. */
static void fill_pattern ( uint8_t *buf, size_t len, unsigned seed ) {
    for ( size_t i = 0; i < len; i++ ) buf[i] = (uint8_t) ( ( i * 7u ) + seed + ( i >> 8 ) );
}


/** @brief Paměťový handler s obsahem podle semínka. */
static void open_image ( st_HANDLER *h, size_t len, unsigned seed ) {
    generic_driver_register_handler ( h, HANDLER_TYPE_MEMORY );
    TEST_ASSERT_NOT_NULL ( generic_driver_open_memory ( h, &g_memory_driver_static, (uint32_t) len ) );
    fill_pattern ( h->spec.memspec.ptr, len, seed );
}


/** @brief Vytvoří soubor v adresáři testu s obsahem podle semínka; vrací cestu (g_free). */
static char* make_file ( const char *name, size_t len, unsigned seed ) {
    char *path = g_build_filename ( s_dir, name, NULL );
    uint8_t *buf = g_malloc ( len ? len : 1 );
    fill_pattern ( buf, len, seed );
    TEST_ASSERT_TRUE ( g_file_set_contents ( path, (const gchar *) buf, (gssize) len, NULL ) );
    g_free ( buf );
    return path;
}


/** @brief Ověří, že soubor má přesně daný obsah (délka i bajty). */
static void check_file ( const char *path, const uint8_t *ref, size_t len, const char *what ) {
    gchar *data = NULL;
    gsize got = 0;
    char msg[256];
    snprintf ( msg, sizeof ( msg ), "%s: the file can be read", what );
    TEST_ASSERT_TRUE_MESSAGE ( g_file_get_contents ( path, &data, &got, NULL ), msg );
    snprintf ( msg, sizeof ( msg ), "%s: length", what );
    TEST_ASSERT_EQUAL_size_t_MESSAGE ( len, got, msg );
    snprintf ( msg, sizeof ( msg ), "%s: content", what );
    if ( len ) TEST_ASSERT_EQUAL_MEMORY_MESSAGE ( ref, data, len, msg );
    g_free ( data );
}


/** @brief Obsah souboru (g_free), délka do @p len. */
static gchar* read_file ( const char *path, gsize *len ) {
    gchar *data = NULL;
    TEST_ASSERT_TRUE ( g_file_get_contents ( path, &data, len, NULL ) );
    return data;
}


/** @brief Počet položek v adresáři testu. */
static int dir_count ( void ) {
    GDir *d = g_dir_open ( s_dir, 0, NULL );
    TEST_ASSERT_NOT_NULL ( d );
    int n = 0;
    while ( g_dir_read_name ( d ) ) n++;
    g_dir_close ( d );
    return n;
}


/**
 * @brief Ověří jméno kopie: týž adresář, `<stem>.rescue-YYYYMMDD-HHMMSS[-N]<ext>`.
 * @param rescue Cesta ke kopii.
 * @param stem   Očekávaný začátek jména souboru (bez přípony).
 * @param ext    Očekávaná přípona včetně tečky ("" = žádná).
 */
static void check_rescue_name ( const char *rescue, const char *stem, const char *ext ) {
    char *dir = g_path_get_dirname ( rescue );
    char *base = g_path_get_basename ( rescue );
    TEST_ASSERT_EQUAL_STRING_MESSAGE ( s_dir, dir, "the rescue copy is next to the original" );
    char prefix[256];
    snprintf ( prefix, sizeof ( prefix ), "%s.rescue-", stem );
    TEST_ASSERT_TRUE_MESSAGE ( g_str_has_prefix ( base, prefix ), base );
    TEST_ASSERT_TRUE_MESSAGE ( ext[0] == 0 || g_str_has_suffix ( base, ext ), base );
    /* YYYYMMDD-HHMMSS za prefixem */
    const char *ts = base + strlen ( prefix );
    TEST_ASSERT_TRUE_MESSAGE ( strlen ( ts ) >= 15, base );
    for ( int i = 0; i < 15; i++ ) {
        if ( i == 8 ) TEST_ASSERT_TRUE_MESSAGE ( ts[i] == '-', base );
        else TEST_ASSERT_TRUE_MESSAGE ( g_ascii_isdigit ( ts[i] ), base );
    }
    g_free ( dir );
    g_free ( base );
}


/** @brief Soubor jen pro čtení (1) nebo zapisovatelný (0). */
static void set_readonly ( const char *path, int ro ) {
    TEST_ASSERT_EQUAL_INT ( 0, g_chmod ( path, ro ? 0444 : 0666 ) );
}


/** @brief Vytvoří pevný odkaz @p linkpath na existující @p target; 1 = vytvořen. */
static int make_hardlink ( const char *target, const char *linkpath ) {
#ifdef G_OS_WIN32
    gunichar2 *wt = g_utf8_to_utf16 ( target, -1, NULL, NULL, NULL );
    gunichar2 *wl = g_utf8_to_utf16 ( linkpath, -1, NULL, NULL, NULL );
    BOOL ok = CreateHardLinkW ( (LPCWSTR) wl, (LPCWSTR) wt, NULL );
    g_free ( wt );
    g_free ( wl );
    return ok ? 1 : 0;
#else
    /* parametr se nesmí jmenovat link - zastínil by POSIX link() */
    return ( link ( target, linkpath ) == 0 ) ? 1 : 0;
#endif
}


/**
 * @brief Identita souboru (svazek a index na Windows, zařízení a inode jinde).
 * @return 1 = zjištěno.
 */
static int file_identity ( const char *path, guint64 *vol, guint64 *idx ) {
#ifdef G_OS_WIN32
    gunichar2 *w = g_utf8_to_utf16 ( path, -1, NULL, NULL, NULL );
    HANDLE hf = CreateFileW ( (LPCWSTR) w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL );
    g_free ( w );
    if ( hf == INVALID_HANDLE_VALUE ) return 0;
    BY_HANDLE_FILE_INFORMATION fi;
    BOOL ok = GetFileInformationByHandle ( hf, &fi );
    CloseHandle ( hf );
    if ( !ok ) return 0;
    *vol = fi.dwVolumeSerialNumber;
    *idx = ( (guint64) fi.nFileIndexHigh << 32 ) | fi.nFileIndexLow;
    return 1;
#else
    GStatBuf st;
    if ( g_stat ( path, &st ) != 0 ) return 0;
    *vol = (guint64) st.st_dev;
    *idx = (guint64) st.st_ino;
    return 1;
#endif
}


/* ------------------------------------------------------------------ */
/* Testy                                                               */
/* ------------------------------------------------------------------ */

/** @brief Úspěch: delší originál se zkrátí, kratší prodlouží; kopie nezůstane. */
void test_safe_save_ok_longer_and_shorter ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 9000, 1 );

    char *orig = make_file ( "a.dsk", 12000, 99 );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    check_file ( orig, h.spec.memspec.ptr, 9000, "longer original" );
    TEST_ASSERT_NULL ( r.path );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_NONE, r.fail_phase );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, dir_count (), "no rescue copy is left" );
    g_free ( orig );

    orig = make_file ( "b.dsk", 4096, 98 );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    check_file ( orig, h.spec.memspec.ptr, 9000, "shorter original" );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 2, dir_count (), "no rescue copy is left" );
    g_free ( orig );
    generic_driver_close ( &h );
}


/**
 * @brief Chyba v každé fázi kopie: originál beze změny, žádná kopie.
 *
 * Přejímka: "Selže zápis obnovovací kopie ještě před otevřením originálu.
 * Originál má původní délku i otisk."
 */
void test_safe_save_rescue_phase_faults ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    for ( int p = GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN; p <= GENERIC_DRIVER_SAVE_PHASE_RESCUE_CLOSE; p++ ) {
        char msg[128];
        snprintf ( msg, sizeof ( msg ), "phase %s", generic_driver_save_phase_name ( (en_GENERIC_DRIVER_SAVE_PHASE) p ) );
        char name[32];
        snprintf ( name, sizeof ( name ), "r%d.dsk", p );
        char *orig = make_file ( name, 12000, 50 + p );
        gsize olen = 0;
        gchar *before = read_file ( orig, &olen );
        int files = dir_count ();

        st_HANDLER h;
        st_GENERIC_DRIVER_RESCUE r;
        memset ( &r, 0, sizeof ( r ) );
        open_image ( &h, 9000, 2 );
        generic_driver_test_save_fault ( (en_GENERIC_DRIVER_SAVE_PHASE) p, 1 );
        errno = 0;
        TEST_ASSERT_EQUAL_INT_MESSAGE ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ), msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( p, r.fail_phase, msg );
        TEST_ASSERT_NOT_EQUAL_INT_MESSAGE ( 0, r.fail_errno, msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( r.fail_errno, errno, msg );
        TEST_ASSERT_NULL_MESSAGE ( r.path, msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( files, dir_count (), "the incomplete copy is removed" );
        check_file ( orig, (const uint8_t *) before, olen, msg );

        /* opakování bez chyby uloží */
        TEST_ASSERT_EQUAL_INT_MESSAGE ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ), msg );
        check_file ( orig, h.spec.memspec.ptr, 9000, msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( files, dir_count (), msg );

        generic_driver_close ( &h );
        g_free ( before );
        g_free ( orig );
    }
}


/**
 * @brief Chyba v každé fázi originálu: kopie shodná s obrazem zůstane, opakování uloží.
 *
 * Přejímka: "Kopie uspěje, zápis originálu selže uprostřed, při fflush nebo
 * při uzavření. Operace hlásí chybu. Existuje čitelná kopie shodná bajt po
 * bajtu s RAM." a "... opakování: originál obsahuje nejnovější data
 * a správnou délku."
 */
void test_safe_save_orig_phase_faults ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    for ( int p = GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN; p <= GENERIC_DRIVER_SAVE_PHASE_ORIG_CLOSE; p++ ) {
        char msg[128];
        snprintf ( msg, sizeof ( msg ), "phase %s", generic_driver_save_phase_name ( (en_GENERIC_DRIVER_SAVE_PHASE) p ) );
        char name[32];
        snprintf ( name, sizeof ( name ), "o%d.dsk", p );
        /* delší originál: fáze ORIG_TRUNCATE se uplatní */
        char *orig = make_file ( name, 12000, 70 + p );
        gsize olen = 0;
        gchar *before = read_file ( orig, &olen );

        st_HANDLER h;
        st_GENERIC_DRIVER_RESCUE r;
        memset ( &r, 0, sizeof ( r ) );
        open_image ( &h, 9000, 3 );
        generic_driver_test_save_fault ( (en_GENERIC_DRIVER_SAVE_PHASE) p, 1 );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ), msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( p, r.fail_phase, msg );
        TEST_ASSERT_NOT_NULL_MESSAGE ( r.path, msg );
        TEST_ASSERT_EQUAL_STRING ( r.path, generic_driver_rescue_path ( &r ) );
        char stem[32];
        snprintf ( stem, sizeof ( stem ), "o%d", p );
        check_rescue_name ( r.path, stem, ".dsk" );
        check_file ( r.path, h.spec.memspec.ptr, 9000, msg );
        if ( p == GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN ) {
            check_file ( orig, (const uint8_t *) before, olen, "ORIG_OPEN: the original is untouched" );
        } else {
            /* přepis bez počátečního zkrácení: délka nejvýš původní až do zkrácení */
            gsize now = 0;
            gchar *d = read_file ( orig, &now );
            g_free ( d );
            if ( p < GENERIC_DRIVER_SAVE_PHASE_ORIG_TRUNCATE )
                TEST_ASSERT_EQUAL_size_t_MESSAGE ( olen, now, "the original was not truncated before writing" );
        }
        char *kept = g_strdup ( r.path );

        /* opakování bez chyby: originál s obrazem a správnou délkou, kopie pryč */
        TEST_ASSERT_EQUAL_INT_MESSAGE ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ), msg );
        check_file ( orig, h.spec.memspec.ptr, 9000, msg );
        TEST_ASSERT_NULL_MESSAGE ( r.path, msg );
        TEST_ASSERT_FALSE_MESSAGE ( g_file_test ( kept, G_FILE_TEST_EXISTS ), "the rescue copy is removed after success" );

        g_free ( kept );
        generic_driver_close ( &h );
        g_free ( before );
        g_free ( orig );
    }
}


/** @brief Zkrácení se nezkouší u originálu, který není delší (vložená chyba ORIG_TRUNCATE se neuplatní). */
void test_safe_save_truncate_only_when_longer ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *orig = make_file ( "same.dsk", 9000, 5 );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 9000, 6 );
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_ORIG_TRUNCATE, -1 );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    check_file ( orig, h.spec.memspec.ptr, 9000, "same length" );
    TEST_ASSERT_EQUAL_INT ( 1, dir_count () );
    generic_driver_close ( &h );
    g_free ( orig );
}


/**
 * @brief Opakování: shodná kopie se použije znovu, změněný obraz dá novou kopii a stará zmizí.
 */
void test_safe_save_retry_reuse_and_replace ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *orig = make_file ( "retry.dsk", 9000, 7 );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 9000, 8 );

    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, -1 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    char *a = g_strdup ( r.path );
    TEST_ASSERT_EQUAL_INT ( 2, dir_count () );

    /* stejný obraz: kopie se použije znovu (týž soubor, nic dalšího nevznikne) */
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    TEST_ASSERT_EQUAL_STRING ( a, r.path );
    TEST_ASSERT_EQUAL_INT ( 2, dir_count () );

    /* změna obrazu: nová kopie, stará zmizí */
    h.spec.memspec.ptr[100] ^= 0xFF;
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    TEST_ASSERT_NOT_NULL ( r.path );
    TEST_ASSERT_TRUE_MESSAGE ( strcmp ( a, r.path ) != 0, "a new rescue copy" );
    TEST_ASSERT_FALSE_MESSAGE ( g_file_test ( a, G_FILE_TEST_EXISTS ), "the older own copy is removed" );
    check_file ( r.path, h.spec.memspec.ptr, 9000, "the new copy" );
    TEST_ASSERT_EQUAL_INT ( 2, dir_count () );
    char *b = g_strdup ( r.path );

    /* kopie s cizím obsahem (někdo ji změnil): nepoužije se */
    gchar *junk = g_malloc0 ( 9000 );
    TEST_ASSERT_TRUE ( g_file_set_contents ( b, junk, 9000, NULL ) );
    g_free ( junk );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    TEST_ASSERT_TRUE ( strcmp ( b, r.path ) != 0 );
    check_file ( r.path, h.spec.memspec.ptr, 9000, "the copy after a changed file" );

    /* uvolnění místa: uloží, kopie zmizí */
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_NONE, 0 );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    check_file ( orig, h.spec.memspec.ptr, 9000, "after retry" );
    TEST_ASSERT_EQUAL_INT ( 1, dir_count () );

    g_free ( a );
    g_free ( b );
    generic_driver_close ( &h );
    g_free ( orig );
}


/** @brief Selže-li nová kopie, starší úplná kopie zůstane a vede se dál. */
void test_safe_save_failed_new_copy_keeps_older ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *orig = make_file ( "older.dsk", 9000, 9 );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 9000, 10 );
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_ORIG_FLUSH, 1 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    char *a = g_strdup ( r.path );
    uint8_t *old = g_memdup2 ( h.spec.memspec.ptr, 9000 );
    gsize olen = 0;
    gchar *orig_now = read_file ( orig, &olen );

    h.spec.memspec.ptr[5] ^= 0x55;
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_SYNC, 1 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_SYNC, r.fail_phase );
    TEST_ASSERT_EQUAL_STRING_MESSAGE ( a, r.path, "the older complete copy is still kept" );
    check_file ( a, old, 9000, "the older copy is intact" );
    check_file ( orig, (const uint8_t *) orig_now, olen, "the original is not touched" );
    TEST_ASSERT_EQUAL_INT ( 2, dir_count () );

    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    TEST_ASSERT_EQUAL_INT ( 1, dir_count () );
    check_file ( orig, h.spec.memspec.ptr, 9000, "after retry" );

    g_free ( orig_now );
    g_free ( old );
    g_free ( a );
    generic_driver_close ( &h );
    g_free ( orig );
}


/** @brief generic_driver_rescue_forget() soubor kopie nemaže a pozdější uložení ho nepoužije. */
void test_safe_save_forget_keeps_file ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *orig = make_file ( "forget.dsk", 9000, 11 );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 9000, 12 );
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_ORIG_CLOSE, 1 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    char *a = g_strdup ( r.path );
    generic_driver_rescue_forget ( &r );
    TEST_ASSERT_NULL ( r.path );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_NONE, r.fail_phase );
    TEST_ASSERT_TRUE ( g_file_test ( a, G_FILE_TEST_IS_REGULAR ) );

    /* jiný obraz do téhož souboru: zapomenutou kopii nesmaže */
    h.spec.memspec.ptr[0] ^= 1;
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    TEST_ASSERT_TRUE_MESSAGE ( g_file_test ( a, G_FILE_TEST_IS_REGULAR ), "a forgotten copy is never removed" );
    TEST_ASSERT_EQUAL_INT ( 2, dir_count () );
    g_free ( a );
    generic_driver_close ( &h );
    g_free ( orig );
}


/**
 * @brief Pevný odkaz: obě jména jsou po uložení, chybě i opakování týž soubor a čtou totéž.
 *
 * Přejímka: "Dvě jména spojená pevným odkazem stále označují týž soubor
 * a čtou tentýž obsah."
 */
void test_safe_save_hardlink ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *orig = make_file ( "link-a.dsk", 12000, 13 );
    char *other = g_build_filename ( s_dir, "link-b.dsk", NULL );
    if ( !make_hardlink ( orig, other ) ) {
        g_free ( orig );
        g_free ( other );
        TEST_IGNORE_MESSAGE ( "hard links are not supported here" );
    }
    guint64 v0 = 0, i0 = 0, v1 = 0, i1 = 0;
    TEST_ASSERT_TRUE ( file_identity ( orig, &v0, &i0 ) );

    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 9000, 14 );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    check_file ( other, h.spec.memspec.ptr, 9000, "the other name after save" );

    /* chyba uprostřed zápisu, další změna, opakování */
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, 1 );
    h.spec.memspec.ptr[77] ^= 0xA5;
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    h.spec.memspec.ptr[4000] ^= 0x5A;
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, other, NULL, 0, &r ) );
    check_file ( orig, h.spec.memspec.ptr, 9000, "the first name after retry through the other" );
    check_file ( other, h.spec.memspec.ptr, 9000, "the other name after retry" );

    TEST_ASSERT_TRUE ( file_identity ( orig, &v1, &i1 ) );
    TEST_ASSERT_TRUE_MESSAGE ( v0 == v1 && i0 == i1, "the first name is still the same file" );
    TEST_ASSERT_TRUE ( file_identity ( other, &v1, &i1 ) );
    TEST_ASSERT_TRUE_MESSAGE ( v0 == v1 && i0 == i1, "both names are still the same file" );
    TEST_ASSERT_EQUAL_INT ( 2, dir_count () );

    generic_driver_close ( &h );
    g_free ( orig );
    g_free ( other );
}


/** @brief Neexistující originál se nevytvoří; úplná kopie zůstane. */
void test_safe_save_missing_original_not_created ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *orig = g_build_filename ( s_dir, "gone.mzq", NULL );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 5000, 15 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, r.fail_phase );
    TEST_ASSERT_EQUAL_INT ( ENOENT, r.fail_errno );
    TEST_ASSERT_FALSE_MESSAGE ( g_file_test ( orig, G_FILE_TEST_EXISTS ), "the original is never created" );
    TEST_ASSERT_NOT_NULL ( r.path );
    check_rescue_name ( r.path, "gone", ".mzq" );
    check_file ( r.path, h.spec.memspec.ptr, 5000, "rescue copy" );
    generic_driver_rescue_forget ( &r );
    generic_driver_close ( &h );
    g_free ( orig );
}


/** @brief Jméno kopie bez přípony a u jména začínajícího tečkou. */
void test_safe_save_rescue_names ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    st_HANDLER h;
    open_image ( &h, 100, 16 );
    const char *names[] = { "noext", ".hidden", "two.dots.dsk" };
    const char *stems[] = { "noext", ".hidden", "two.dots" };
    const char *exts[] = { "", "", ".dsk" };
    for ( int i = 0; i < 3; i++ ) {
        char *orig = make_file ( names[i], 100, 17 );
        st_GENERIC_DRIVER_RESCUE r;
        memset ( &r, 0, sizeof ( r ) );
        generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, 1 );
        TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
        check_rescue_name ( r.path, stems[i], exts[i] );
        if ( !exts[i][0] ) {
            char *base = g_path_get_basename ( r.path );
            /* bez přípony končí jméno časem nebo pořadím */
            TEST_ASSERT_TRUE_MESSAGE ( g_ascii_isdigit ( base[strlen ( base ) - 1] ), base );
            g_free ( base );
        }
        TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
        g_free ( orig );
    }
    TEST_ASSERT_EQUAL_INT ( 3, dir_count () );
    generic_driver_close ( &h );
}


/** @brief Dvě kopie téhož originálu v téže sekundě dostanou různá jména (`-N`). */
void test_safe_save_rescue_name_collision ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *orig = make_file ( "dup.dsk", 100, 18 );
    st_HANDLER h;
    open_image ( &h, 100, 19 );
    st_GENERIC_DRIVER_RESCUE r1, r2;
    memset ( &r1, 0, sizeof ( r1 ) );
    memset ( &r2, 0, sizeof ( r2 ) );
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, 2 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r1 ) );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r2 ) );
    TEST_ASSERT_TRUE ( strcmp ( r1.path, r2.path ) != 0 );
    TEST_ASSERT_TRUE ( g_file_test ( r1.path, G_FILE_TEST_IS_REGULAR ) );
    TEST_ASSERT_TRUE ( g_file_test ( r2.path, G_FILE_TEST_IS_REGULAR ) );
    printf ( "rescue names: %s | %s\n", r1.path, r2.path );
    generic_driver_rescue_forget ( &r1 );
    generic_driver_rescue_forget ( &r2 );
    generic_driver_close ( &h );
    g_free ( orig );
}


/**
 * @brief Skutečně nezapisovatelný originál (atribut jen pro čtení): kopie zůstane, opakování uloží.
 *
 * Na Windows bez vložení chyby; jinde může root právo zápisu obejít
 * (pak test ověří jen úspěch).
 */
void test_safe_save_real_readonly_original ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *orig = make_file ( "ro.dsk", 9000, 20 );
    gsize olen = 0;
    gchar *before = read_file ( orig, &olen );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 9000, 21 );
    set_readonly ( orig, 1 );
    int rc = generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r );
    set_readonly ( orig, 0 );
#ifdef G_OS_WIN32
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, rc );
#endif
    if ( rc == EXIT_FAILURE ) {
        TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, r.fail_phase );
        TEST_ASSERT_EQUAL_INT ( EACCES, r.fail_errno );
        check_file ( orig, (const uint8_t *) before, olen, "the read-only original is unchanged" );
        check_file ( r.path, h.spec.memspec.ptr, 9000, "rescue copy" );
        TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    }
    check_file ( orig, h.spec.memspec.ptr, 9000, "after the file is writable" );
    TEST_ASSERT_EQUAL_INT ( 1, dir_count () );
    g_free ( before );
    generic_driver_close ( &h );
    g_free ( orig );
}


/** @brief Cesta s diakritikou (UTF-8): kopie vznikne i zmizí. */
void test_safe_save_utf8_path ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *sub = g_build_filename ( s_dir, "pásky-ř", NULL );
    TEST_ASSERT_EQUAL_INT ( 0, g_mkdir_with_parents ( sub, 0755 ) );
    char *orig = g_build_filename ( sub, "díl-č.dsk", NULL );
    TEST_ASSERT_TRUE ( g_file_set_contents ( orig, "xyz", 3, NULL ) );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 4000, 22 );
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_ORIG_SYNC, 1 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    TEST_ASSERT_NOT_NULL ( r.path );
    char *base = g_path_get_basename ( r.path );
    TEST_ASSERT_TRUE_MESSAGE ( g_str_has_prefix ( base, "díl-č.rescue-" ), base );
    g_free ( base );
    check_file ( r.path, h.spec.memspec.ptr, 4000, "rescue copy with a UTF-8 name" );
    char *kept = g_strdup ( r.path );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    check_file ( orig, h.spec.memspec.ptr, 4000, "UTF-8 original" );
    TEST_ASSERT_FALSE ( g_file_test ( kept, G_FILE_TEST_EXISTS ) );
    g_free ( kept );
    g_remove ( orig );
    g_rmdir ( sub );
    g_free ( orig );
    g_free ( sub );
    generic_driver_close ( &h );
}


/* ------------------------------------------------------------------ */
/* Náhradní adresář, obnovení smazaného originálu, synchronizace       */
/* ------------------------------------------------------------------ */

/** @brief Náhradní adresář testu (mimo adresář testu, ještě neexistuje); g_free. */
static char* fallback_dir ( void ) {
    char name[32];
    snprintf ( name, sizeof ( name ), "f%03u", s_seq );
    return g_build_filename ( s_root, name, "rescue", NULL );
}


/** @brief Počet položek v adresáři (neexistující = 0). */
static int count_in ( const char *dir ) {
    GDir *d = g_dir_open ( dir, 0, NULL );
    if ( !d ) return 0;
    int n = 0;
    while ( g_dir_read_name ( d ) ) n++;
    g_dir_close ( d );
    return n;
}


/**
 * @brief Kopie vedle originálu selže v kterékoli fázi jednou: náhradní kopie uspěje, originál se uloží, nic nezůstane.
 */
void test_safe_save_fallback_used ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *fb = fallback_dir ();
    for ( int p = GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN; p <= GENERIC_DRIVER_SAVE_PHASE_RESCUE_CLOSE; p++ ) {
        char name[32];
        snprintf ( name, sizeof ( name ), "fb%d.dsk", p );
        char *orig = make_file ( name, 7000, 30 + p );
        st_HANDLER h;
        st_GENERIC_DRIVER_RESCUE r;
        memset ( &r, 0, sizeof ( r ) );
        open_image ( &h, 6000, 40 + p );
        generic_driver_test_save_fault ( (en_GENERIC_DRIVER_SAVE_PHASE) p, 1 );
        const char *msg = generic_driver_save_phase_name ( (en_GENERIC_DRIVER_SAVE_PHASE) p );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, fb, 0, &r ), msg );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( GENERIC_DRIVER_SAVE_PHASE_NONE, r.fallback_phase, msg );
        TEST_ASSERT_NULL_MESSAGE ( r.path, msg );
        check_file ( orig, h.spec.memspec.ptr, 6000, msg );
        TEST_ASSERT_TRUE_MESSAGE ( g_file_test ( fb, G_FILE_TEST_IS_DIR ), "the fallback directory was created" );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( 0, count_in ( fb ), "no copy is left in the fallback directory" );
        generic_driver_close ( &h );
        g_free ( orig );
    }
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_CLOSE - GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN + 1, dir_count () );
    g_free ( fb );
}


/**
 * @brief Kopie vedle originálu selže a originál je jen pro čtení: úplná kopie zůstane v náhradním adresáři;
 *        opakování ji použije znovu a po úspěchu smaže.
 */
void test_safe_save_fallback_kept_on_orig_failure ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *fb = fallback_dir ();
    char *orig = make_file ( "ro.dsk", 9000, 50 );
    gsize olen = 0;
    gchar *before = read_file ( orig, &olen );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 9000, 51 );
    set_readonly ( orig, 1 );
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE, 1 );
    int rc = generic_driver_save_memory_safe ( &h, orig, fb, 0, &r );
    set_readonly ( orig, 0 );
#ifndef G_OS_WIN32
    if ( rc == EXIT_SUCCESS ) {
        g_free ( before );
        generic_driver_close ( &h );
        g_free ( orig );
        g_free ( fb );
        TEST_IGNORE_MESSAGE ( "the read-only attribute does not stop writing here (root)" );
    }
#endif
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, rc );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, r.fail_phase );
    TEST_ASSERT_NOT_NULL ( r.path );
    char *dir = g_path_get_dirname ( r.path );
    TEST_ASSERT_EQUAL_STRING_MESSAGE ( fb, dir, "the rescue copy is in the fallback directory" );
    g_free ( dir );
    char *base = g_path_get_basename ( r.path );
    TEST_ASSERT_TRUE_MESSAGE ( g_str_has_prefix ( base, "ro.rescue-" ) && g_str_has_suffix ( base, ".dsk" ), base );
    g_free ( base );
    check_file ( r.path, h.spec.memspec.ptr, 9000, "the fallback copy equals the image" );
    check_file ( orig, (const uint8_t *) before, olen, "the original is unchanged" );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, dir_count (), "no copy next to the original" );
    char *kept = g_strdup ( r.path );
    /* opakování: shodná kopie v náhradním adresáři se použije znovu */
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, fb, 0, &r ) );
    check_file ( orig, h.spec.memspec.ptr, 9000, "the original after retry" );
    TEST_ASSERT_FALSE_MESSAGE ( g_file_test ( kept, G_FILE_TEST_EXISTS ), "the fallback copy is removed" );
    TEST_ASSERT_EQUAL_INT ( 0, count_in ( fb ) );
    g_free ( kept );
    g_free ( before );
    generic_driver_close ( &h );
    g_free ( orig );
    g_free ( fb );
}


/** @brief Selže kopie vedle originálu i náhradní: chyba, originál beze změny, obě fáze zapsané, žádná kopie. */
void test_safe_save_fallback_both_fail ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *fb = fallback_dir ();
    char *orig = make_file ( "both.dsk", 5000, 52 );
    gsize olen = 0;
    gchar *before = read_file ( orig, &olen );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 5000, 53 );
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE, -1 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, fb, 0, &r ) );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE, r.fail_phase );
    TEST_ASSERT_EQUAL_INT ( ENOSPC, r.fail_errno );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE, r.fallback_phase );
    TEST_ASSERT_EQUAL_INT ( ENOSPC, r.fallback_errno );
    TEST_ASSERT_NULL ( r.path );
    check_file ( orig, (const uint8_t *) before, olen, "the original is unchanged" );
    TEST_ASSERT_EQUAL_INT ( 1, dir_count () );
    TEST_ASSERT_EQUAL_INT ( 0, count_in ( fb ) );
    /* úspěch potom obě pole vynuluje */
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_NONE, 0 );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, fb, 0, &r ) );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_NONE, r.fallback_phase );
    TEST_ASSERT_EQUAL_INT ( 0, r.fallback_errno );
    g_free ( before );
    generic_driver_close ( &h );
    g_free ( orig );
    g_free ( fb );
}


/** @brief Náhradní adresář nejde vytvořit (cesta vede přes soubor): fáze RESCUE_OPEN, originál beze změny. */
void test_safe_save_fallback_dir_unusable ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *blocker = make_file ( "blocker", 10, 54 );
    char *fb = g_build_filename ( blocker, "rescue", NULL );
    char *orig = make_file ( "nofb.dsk", 3000, 55 );
    gsize olen = 0;
    gchar *before = read_file ( orig, &olen );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 3000, 56 );
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_SYNC, 1 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, fb, 0, &r ) );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_SYNC, r.fail_phase );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN, r.fallback_phase );
    TEST_ASSERT_NOT_EQUAL_INT ( 0, r.fallback_errno );
    TEST_ASSERT_NULL ( r.path );
    check_file ( orig, (const uint8_t *) before, olen, "the original is unchanged" );
    TEST_ASSERT_EQUAL_INT ( 2, dir_count () );
    g_free ( before );
    generic_driver_close ( &h );
    g_free ( orig );
    g_free ( fb );
    g_free ( blocker );
}


/** @brief Originál smazaný po vložení: s CREATE_MISSING se vytvoří znovu s obsahem obrazu, kopie nezůstane. */
void test_safe_save_create_missing ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *orig = make_file ( "deleted.mzq", 8000, 57 );
    TEST_ASSERT_EQUAL_INT ( 0, g_remove ( orig ) );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 8000, 58 );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS,
                            generic_driver_save_memory_safe ( &h, orig, NULL, GENERIC_DRIVER_SAVE_CREATE_MISSING, &r ) );
    check_file ( orig, h.spec.memspec.ptr, 8000, "the recreated original" );
    TEST_ASSERT_NULL ( r.path );
    TEST_ASSERT_EQUAL_INT ( 1, dir_count () );
    /* vložená chyba zápisu do nově vytvořeného originálu: kopie zůstane, znovu uloží celý obraz */
    TEST_ASSERT_EQUAL_INT ( 0, g_remove ( orig ) );
    generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, 1 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE,
                            generic_driver_save_memory_safe ( &h, orig, NULL, GENERIC_DRIVER_SAVE_CREATE_MISSING, &r ) );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE, r.fail_phase );
    check_file ( r.path, h.spec.memspec.ptr, 8000, "rescue copy" );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS,
                            generic_driver_save_memory_safe ( &h, orig, NULL, GENERIC_DRIVER_SAVE_CREATE_MISSING, &r ) );
    check_file ( orig, h.spec.memspec.ptr, 8000, "the original after retry" );
    TEST_ASSERT_EQUAL_INT ( 1, dir_count () );
    generic_driver_close ( &h );
    g_free ( orig );
}


/** @brief RESCUE_ONLY: vznikne úplná kopie, originál se nezmění a uložení hlásí ORIG_OPEN / ECANCELED; běžné uložení pak kopii smaže. */
void test_safe_save_rescue_only ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *orig = make_file ( "keep.mzq", 8000, 61 );
    gchar *before = NULL;
    gsize before_len = 0;
    TEST_ASSERT_TRUE ( g_file_get_contents ( orig, &before, &before_len, NULL ) );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 8000, 62 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE,
                            generic_driver_save_memory_safe ( &h, orig, NULL, GENERIC_DRIVER_SAVE_RESCUE_ONLY, &r ) );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, r.fail_phase );
    TEST_ASSERT_EQUAL_INT ( ECANCELED, r.fail_errno );
    check_file ( r.path, h.spec.memspec.ptr, 8000, "rescue copy" );
    check_file ( orig, before, before_len, "the untouched original" );
    TEST_ASSERT_EQUAL_INT ( 2, dir_count () );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS,
                            generic_driver_save_memory_safe ( &h, orig, NULL, GENERIC_DRIVER_SAVE_FLAGS_NONE, &r ) );
    check_file ( orig, h.spec.memspec.ptr, 8000, "the original after a normal save" );
    TEST_ASSERT_EQUAL_INT ( 1, dir_count () );
    generic_driver_close ( &h );
    g_free ( before );
    g_free ( orig );
}


/**
 * @brief Chybí i adresář originálu: kopie vedle nejde, vznikne v náhradním adresáři a zůstane (originál nejde vytvořit).
 */
void test_safe_save_create_missing_dir_gone ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    char *fb = fallback_dir ();
    char *orig = g_build_filename ( s_dir, "gone-dir", "x.dsk", NULL );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    open_image ( &h, 4000, 59 );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE,
                            generic_driver_save_memory_safe ( &h, orig, fb, GENERIC_DRIVER_SAVE_CREATE_MISSING, &r ) );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, r.fail_phase );
    TEST_ASSERT_EQUAL_INT ( ENOENT, r.fail_errno );
    TEST_ASSERT_NOT_NULL ( r.path );
    char *dir = g_path_get_dirname ( r.path );
    TEST_ASSERT_EQUAL_STRING ( fb, dir );
    g_free ( dir );
    check_file ( r.path, h.spec.memspec.ptr, 4000, "the fallback copy" );
    TEST_ASSERT_EQUAL_INT ( 0, dir_count () );
    generic_driver_rescue_forget ( &r );
    generic_driver_close ( &h );
    g_free ( orig );
    g_free ( fb );
}


/** @brief Synchronizace s EINVAL / ENOTSUP / EOPNOTSUPP není chyba uložení; jiná chyba synchronizace ano. */
void test_safe_save_sync_unsupported ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    int ok_errs[3];
    int n_ok = 0;
    ok_errs[n_ok++] = EINVAL;
#ifdef ENOTSUP
    ok_errs[n_ok++] = ENOTSUP;
#endif
#ifdef EOPNOTSUPP
    ok_errs[n_ok++] = EOPNOTSUPP;
#endif
    const en_GENERIC_DRIVER_SAVE_PHASE phases[2] = { GENERIC_DRIVER_SAVE_PHASE_RESCUE_SYNC, GENERIC_DRIVER_SAVE_PHASE_ORIG_SYNC };
    char *orig = make_file ( "sync.dsk", 2000, 60 );
    st_HANDLER h;
    open_image ( &h, 2000, 61 );
    for ( int p = 0; p < 2; p++ ) {
        for ( int i = 0; i < n_ok; i++ ) {
            st_GENERIC_DRIVER_RESCUE r;
            memset ( &r, 0, sizeof ( r ) );
            h.spec.memspec.ptr[0] = (uint8_t) ( p * 16 + i );
            generic_driver_test_save_fault ( phases[p], -1 );
            generic_driver_test_save_fault_errno ( ok_errs[i] );
            char msg[96];
            snprintf ( msg, sizeof ( msg ), "%s, errno %d", generic_driver_save_phase_name ( phases[p] ), ok_errs[i] );
            TEST_ASSERT_EQUAL_INT_MESSAGE ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ), msg );
            check_file ( orig, h.spec.memspec.ptr, 2000, msg );
            TEST_ASSERT_NULL_MESSAGE ( r.path, msg );
        }
        st_GENERIC_DRIVER_RESCUE r;
        memset ( &r, 0, sizeof ( r ) );
        generic_driver_test_save_fault ( phases[p], -1 );
        generic_driver_test_save_fault_errno ( EPERM );
        TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
        TEST_ASSERT_EQUAL_INT ( phases[p], r.fail_phase );
        TEST_ASSERT_EQUAL_INT ( EPERM, r.fail_errno );
        generic_driver_test_save_fault ( GENERIC_DRIVER_SAVE_PHASE_NONE, 0 );
        TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
    }
    TEST_ASSERT_EQUAL_INT ( 1, dir_count () );
    generic_driver_close ( &h );
    g_free ( orig );
}


/** @brief Neplatný vstup: chyba bez kopie, fáze NONE, errno EINVAL. */
void test_safe_save_invalid ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    st_HANDLER h;
    st_GENERIC_DRIVER_RESCUE r;
    memset ( &r, 0, sizeof ( r ) );
    generic_driver_register_handler ( &h, HANDLER_TYPE_MEMORY );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, "x.dsk", NULL, 0, &r ) );
    TEST_ASSERT_EQUAL_INT ( GENERIC_DRIVER_SAVE_PHASE_NONE, r.fail_phase );
    TEST_ASSERT_EQUAL_INT ( EINVAL, r.fail_errno );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, generic_driver_save_memory_safe ( &h, "x.dsk", NULL, 0, NULL ) );
    TEST_ASSERT_EQUAL_INT ( 0, dir_count () );
}


/**
 * @brief Změří uložení největších obrazů: plné bezpečné uložení proti dřívějšímu "wb" a samotná synchronizace.
 *
 * Velikosti: Quick Disk QDISK_IMAGE_MAX_SIZE (89 826 B), největší skutečná
 * disketa (HD DSK 80 x 2 x 18 x 512 B = 1 510 656 B) a mez knihovny dsk
 * (204 stop x (256 + 29 x 1024) + 256 = 6 110 464 B). Výsledek jen do výpisu
 * (čas závisí na úložišti a zatížení), test neselže.
 */
void test_safe_save_timing ( void ) {
    MZTEST_REQUIRE_LEVEL ( MZTEST_LEVEL_UNIT );
    static const size_t sizes[] = { 89826u, 1510656u, 6110464u };
    static const char *labels[] = { "QD max", "HD DSK 1.44M", "DSK library max" };
    for ( int i = 0; i < 3; i++ ) {
        char name[32];
        snprintf ( name, sizeof ( name ), "big%d.dsk", i );
        char *orig = make_file ( name, sizes[i], 23 );
        st_HANDLER h;
        st_GENERIC_DRIVER_RESCUE r;
        memset ( &r, 0, sizeof ( r ) );
        open_image ( &h, sizes[i], 24 );

        gint64 t0 = g_get_monotonic_time ();
        TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory ( &h, orig ) );
        gint64 t1 = g_get_monotonic_time ();
        h.spec.memspec.ptr[1] ^= 1;
        TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, generic_driver_save_memory_safe ( &h, orig, NULL, 0, &r ) );
        gint64 t2 = g_get_monotonic_time ();

        /* samotná synchronizace souboru této velikosti (zapsaný, vyprázdněný) */
        FILE *fh = g_fopen ( orig, "r+b" );
        TEST_ASSERT_NOT_NULL ( fh );
        h.spec.memspec.ptr[2] ^= 1;
        TEST_ASSERT_EQUAL_size_t ( sizes[i], fwrite ( h.spec.memspec.ptr, 1, sizes[i], fh ) );
        TEST_ASSERT_EQUAL_INT ( 0, fflush ( fh ) );
        gint64 t3 = g_get_monotonic_time ();
#ifdef G_OS_WIN32
        TEST_ASSERT_EQUAL_INT ( 0, _commit ( _fileno ( fh ) ) );
#else
        TEST_ASSERT_EQUAL_INT ( 0, fsync ( fileno ( fh ) ) );
#endif
        gint64 t4 = g_get_monotonic_time ();
        fclose ( fh );

        printf ( "timing %-16s %8u B: old save (wb, no sync) %7.2f ms, safe save (copy + overwrite, 2 syncs) %7.2f ms, "
                 "one sync %7.2f ms\n", labels[i], (unsigned) sizes[i], ( t1 - t0 ) / 1000.0, ( t2 - t1 ) / 1000.0,
                 ( t4 - t3 ) / 1000.0 );
        generic_driver_close ( &h );
        g_remove ( orig );
        g_free ( orig );
    }
}


/**
 * @brief Vstup testu (mztest).
 * @param argc Počet argumentů.
 * @param argv Argumenty.
 * @return Počet selhaných testů Unity.
 */
/**
 * @brief Smaže adresář i s obsahem (úklid dočasného adresáře testu).
 * @param path Adresář (UTF-8).
 */
static void rm_tree ( const char *path ) {
    GDir *d = g_dir_open ( path, 0, NULL );
    if ( d ) {
        const gchar *n;
        while ( ( n = g_dir_read_name ( d ) ) != NULL ) {
            gchar *p = g_build_filename ( path, n, NULL );
            if ( g_file_test ( p, G_FILE_TEST_IS_DIR ) ) rm_tree ( p );
            else {
                g_chmod ( p, 0666 );
                g_remove ( p );
            }
            g_free ( p );
        }
        g_dir_close ( d );
    }
    g_rmdir ( path );
}


int main ( int argc, char *argv[] ) {
    mztest_parse_args ( argc, argv );
    mztest_init ();
    s_root = g_dir_make_tmp ( "mztest-safesave-XXXXXX", NULL );
    if ( !s_root ) {
        fprintf ( stderr, "cannot create a temporary directory\n" );
        return 1;
    }

    UNITY_BEGIN ();
    RUN_TEST ( test_safe_save_ok_longer_and_shorter );
    RUN_TEST ( test_safe_save_rescue_phase_faults );
    RUN_TEST ( test_safe_save_orig_phase_faults );
    RUN_TEST ( test_safe_save_truncate_only_when_longer );
    RUN_TEST ( test_safe_save_retry_reuse_and_replace );
    RUN_TEST ( test_safe_save_failed_new_copy_keeps_older );
    RUN_TEST ( test_safe_save_forget_keeps_file );
    RUN_TEST ( test_safe_save_hardlink );
    RUN_TEST ( test_safe_save_missing_original_not_created );
    RUN_TEST ( test_safe_save_rescue_names );
    RUN_TEST ( test_safe_save_rescue_name_collision );
    RUN_TEST ( test_safe_save_real_readonly_original );
    RUN_TEST ( test_safe_save_utf8_path );
    RUN_TEST ( test_safe_save_fallback_used );
    RUN_TEST ( test_safe_save_fallback_kept_on_orig_failure );
    RUN_TEST ( test_safe_save_fallback_both_fail );
    RUN_TEST ( test_safe_save_fallback_dir_unusable );
    RUN_TEST ( test_safe_save_create_missing );
    RUN_TEST ( test_safe_save_rescue_only );
    RUN_TEST ( test_safe_save_create_missing_dir_gone );
    RUN_TEST ( test_safe_save_sync_unsupported );
    RUN_TEST ( test_safe_save_invalid );
    RUN_TEST ( test_safe_save_timing );
    int result = UNITY_END ();

    /* úklid: podadresáře testů, náhradní adresáře a jejich soubory */
    rm_tree ( s_root );
    g_free ( s_root );
    g_free ( s_dir );
    mztest_teardown ();
    return result;
}
