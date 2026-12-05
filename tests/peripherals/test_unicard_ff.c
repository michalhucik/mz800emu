/**
 * @file test_unicard_ff.c
 * @brief Unit testy modelu FatFs R0.13a nad adresářem hostitele (unicard_ff.h).
 *
 * Každý test dostane prázdný dočasný kořen SD a svazek s parametry FatFs
 * firmwaru Unicard (FF_MAX_LFN 32, FF_CODE_PAGE 852). Očekávané hodnoty
 * jsou podle zdrojáku FatFs R0.13a (ff.c: create_name, gen_numname,
 * get_fileinfo, dir_read, f_lseek, f_truncate, f_getcwd, get_ldnumber).
 * Rezerva volného místa na SD (`[UNICARD] sd_min_free_mb`) s injektovaným
 * měřením (unicard_sd_set_free_fn()): zkrácený zápis, f_lseek, GETFREE,
 * chyba měření; ostatní testy běží s rezervou vypnutou. Testy odkazů
 * hostitele (R02) vytvoří na Windows adresářové propojení a symbolický odkaz,
 * jinde symlink; co platforma nedovolí, ohlásí jako přeskočené (IGNORE).
 *
 * Licence: GPLv3
 */

#include "mztest.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "hw-generic/unicard/unicard.h"
#include "hw-generic/unicard/unicard_ff.h"
#include "hw-generic/unicard/unicard_hostfs.h"


/** @brief Dočasný kořen SD. */
static char *s_root = NULL;
/** @brief Svazek testu. */
static st_UNICARD_FF s_vol;


/** @brief Rekurzivní smazání adresáře. @param path Cesta. */
static void rmtree ( const char *path ) {
    if ( g_file_test ( path, G_FILE_TEST_IS_DIR ) ) {
        GDir *d = g_dir_open ( path, 0, NULL );
        if ( d ) {
            const gchar *n;
            while ( ( n = g_dir_read_name ( d ) ) != NULL ) {
                char *c = g_build_filename ( path, n, NULL );
                rmtree ( c );
                g_free ( c );
            }
            g_dir_close ( d );
        }
        g_rmdir ( path );
    } else {
        g_remove ( path );
    }
}


/** @brief Vytvoří soubor hostitele s obsahem. @param rel Relativní cesta. @param data Obsah. */
static void host_file ( const char *rel, const char *data ) {
    char *p = g_build_filename ( s_root, rel, NULL );
    g_file_set_contents ( p, data, -1, NULL );
    g_free ( p );
}


/** @brief Vytvoří adresář hostitele. @param rel Relativní cesta. */
static void host_dir ( const char *rel ) {
    char *p = g_build_filename ( s_root, rel, NULL );
    g_mkdir ( p, 0775 );
    g_free ( p );
}


/** @brief Velikost souboru hostitele. @param rel Relativní cesta. @return Velikost, -1 = není. */
static long host_size ( const char *rel ) {
    char *p = g_build_filename ( s_root, rel, NULL );
    GStatBuf st;
    long r = ( g_stat ( p, &st ) == 0 ) ? (long) st.st_size : -1;
    g_free ( p );
    return r;
}


/** @brief Injektované místo na disku: dostupné bajty (měření fake_free()). */
static uint64_t s_fake_avail = 0;
/** @brief 1 = injektované měření selže. */
static int s_fake_fail = 0;
/** @brief Počet volání fake_free(). */
static int s_fake_calls = 0;


/** @brief 1 = dostupné místo se zmenšuje o velikost souborů v kořeni (virtuální disk). */
static int s_fake_track = 0;


/**
 * @brief Součet velikostí souborů v kořeni testu (jen první úroveň).
 * @return Bajty.
 */
static uint64_t root_usage ( void ) {
    uint64_t sum = 0;
    GDir *d = g_dir_open ( s_root, 0, NULL );
    if ( !d ) return 0;
    const gchar *n;
    while ( ( n = g_dir_read_name ( d ) ) != NULL ) {
        char *p = g_build_filename ( s_root, n, NULL );
        GStatBuf st;
        if ( g_stat ( p, &st ) == 0 && !S_ISDIR ( st.st_mode ) ) sum += (uint64_t) st.st_size;
        g_free ( p );
    }
    g_dir_close ( d );
    return sum;
}


/** @brief Injektované měření místa (unicard_sd_set_free_fn()); disk 8 GiB. */
static int fake_free ( const char *root, uint64_t *avail, uint64_t *total ) {
    TEST_ASSERT_NOT_NULL ( root );
    s_fake_calls++;
    if ( s_fake_fail ) return -1;
    uint64_t used = s_fake_track ? root_usage ( ) : 0;
    *avail = ( s_fake_avail > used ) ? s_fake_avail - used : 0;
    *total = (uint64_t) 8 * 1024 * 1024 * 1024;
    return 0;
}


/**
 * @brief Nastaví injektované dostupné místo a zahodí rozpočet růstu (viz UNICARD_SD_GROW_BUDGET).
 * @param v Dostupné bajty.
 */
static void fake_set_avail ( uint64_t v ) {
    s_fake_avail = v;
    unicard_sd_budget_reset ( );
}


void setUp ( void ) {
    s_root = g_dir_make_tmp ( "mztest-unicard-ff-XXXXXX", NULL );
    TEST_ASSERT_NOT_NULL ( s_root );
    unicard_set_readonly ( 0 );
    /* testy modelu FatFs bez rezervy (BIG.BIN by chtěl 4 GiB); rezervu
     * zkouší test_ff_sd_reserve_* s injektovaným měřením */
    unicard_set_sd_min_free_mb ( 0 );
    unicard_sd_set_free_fn ( NULL );
    s_fake_fail = 0;
    s_fake_calls = 0;
    st_UNICARD_FF_PARAMS par = { 32, 852 };
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_mount ( &s_vol, s_root, &par, NULL ) );
}


void tearDown ( void ) {
    unicard_set_readonly ( 0 );
    unicard_ff_set_flush_fn ( NULL );
    unicard_ff_set_fwrite_fn ( NULL );
    unicard_ff_set_alloc_fn ( NULL );
    s_fake_track = 0;
    unicard_sd_set_free_fn ( NULL );
    unicard_set_sd_min_free_mb ( UNICARD_SD_MIN_FREE_MB_DEFAULT );
    unicard_ff_unmount ( &s_vol );
    if ( s_root ) {
        rmtree ( s_root );
        g_free ( s_root );
        s_root = NULL;
    }
}


/** @brief Najde položku ve výpisu adresáře podle fname. */
static int find_in_dir ( const char *dir, const char *fname, st_UNICARD_FF_FILINFO *out ) {
    st_UNICARD_FF_DIR dp;
    memset ( &dp, 0, sizeof ( dp ) );
    if ( unicard_ff_opendir ( &s_vol, &dp, dir ) != FR_OK ) return 0;
    int found = 0;
    st_UNICARD_FF_FILINFO fi;
    while ( unicard_ff_readdir ( &dp, &fi ) == FR_OK && fi.fname[0] ) {
        if ( 0 == strcmp ( fi.fname, fname ) ) {
            if ( out ) *out = fi;
            found = 1;
        }
    }
    unicard_ff_closedir ( &dp );
    return found;
}


/* CP852: převody tabulkou FatFs (uc852) a velká písmena (ff_wtoupper). */
void test_ff_cp852_tables ( void ) {
    TEST_ASSERT_EQUAL_HEX16 ( 0x010D, unicard_ff_oem2uni ( 0x9F, 852 ) );   /* č */
    TEST_ASSERT_EQUAL_HEX16 ( 0x9F, unicard_ff_uni2oem ( 0x010D, 852 ) );
    TEST_ASSERT_EQUAL_HEX16 ( 0, unicard_ff_uni2oem ( 0x0416, 852 ) );       /* Ж v CP852 není */
    TEST_ASSERT_EQUAL_HEX32 ( 0x010C, unicard_ff_wtoupper ( 0x010D ) );      /* č -> Č */
    TEST_ASSERT_EQUAL_HEX32 ( 'A', unicard_ff_wtoupper ( 'a' ) );
}


/* Pravidlo prázdného altname (get_fileinfo): čisté 8.3 velkými písmeny bez LFN. */
void test_ff_readdir_altname_rules ( void ) {
    host_file ( "README.TXT", "x" );
    host_file ( "Long name of a test.txt", "yy" );
    host_file ( "abcdefghijklmnopqrstuvwxyz0123456789.mzf", "z" );   /* LFN 40 > 31 */
    st_UNICARD_FF_FILINFO fi;

    TEST_ASSERT_TRUE ( find_in_dir ( "/", "README.TXT", &fi ) );
    TEST_ASSERT_EQUAL_STRING ( "", fi.altname );
    TEST_ASSERT_EQUAL_UINT32 ( 1, fi.fsize );
    TEST_ASSERT_EQUAL_HEX8 ( 0, fi.fattrib & UNICARD_FF_AM_DIR );

    TEST_ASSERT_TRUE ( find_in_dir ( "/", "Long name of a test.txt", &fi ) );
    TEST_ASSERT_EQUAL_STRING ( "LONGNA~1.TXT", fi.altname );

    /* LFN delší než 31 znaků: fname z aliasu, altname prázdný (NTres 0). */
    TEST_ASSERT_TRUE ( find_in_dir ( "/", "ABCDEF~1.MZF", &fi ) );
    TEST_ASSERT_EQUAL_STRING ( "", fi.altname );
}


/* Jméno 8.3 s malými písmeny: velikost písmen z NTres s chybou FatFs (si >= 9). */
void test_ff_readdir_ntres_case_bug ( void ) {
    host_file ( "readme.TXT", "x" );    /* NS_BODY: tělo malé, přípona velká */
    st_UNICARD_FF_FILINFO fi;
    /* si < 9 = NS_BODY (i znaky přípony na indexu 7 a 8), si >= 9 = NS_EXT. */
    TEST_ASSERT_TRUE ( find_in_dir ( "/", "readme.txT", &fi ) );
    TEST_ASSERT_EQUAL_STRING ( "README.TXT", fi.altname );
}


/* Pořadí: adresáře první, pak jméno bez ohledu na velikost písmen; "." ani ".." se nevracejí. */
void test_ff_readdir_order_no_dots ( void ) {
    host_dir ( "SUB" );
    host_file ( "SUB/b.bin", "1" );
    host_file ( "SUB/A.BIN", "1" );
    host_dir ( "SUB/zdir" );
    st_UNICARD_FF_DIR dp;
    memset ( &dp, 0, sizeof ( dp ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_opendir ( &s_vol, &dp, "/SUB" ) );
    st_UNICARD_FF_FILINFO fi;
    const char *exp[] = { "zdir", "A.BIN", "b.bin" };
    for ( int i = 0; i < 3; i++ ) {
        TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_readdir ( &dp, &fi ) );
        TEST_ASSERT_EQUAL_STRING ( exp[i], fi.fname );
    }
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_readdir ( &dp, &fi ) );
    TEST_ASSERT_EQUAL_CHAR ( 0, fi.fname[0] );
    unicard_ff_closedir ( &dp );
}


/* Vyhledání: bez ohledu na velikost písmen, přes alias 8.3, chyby cesty. */
void test_ff_lookup ( void ) {
    host_dir ( "UCTEST" );
    host_file ( "UCTEST/Long name of a test.txt", "abc" );
    st_UNICARD_FF_FILINFO fi;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_stat ( &s_vol, "/uctest/LONG NAME OF A TEST.TXT", &fi ) );
    TEST_ASSERT_EQUAL_STRING ( "Long name of a test.txt", fi.fname );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_stat ( &s_vol, "UCTEST/longna~1.txt", &fi ) );
    TEST_ASSERT_EQUAL_INT ( FR_NO_FILE, unicard_ff_stat ( &s_vol, "/UCTEST/NOFILE.BIN", &fi ) );
    TEST_ASSERT_EQUAL_INT ( FR_NO_PATH, unicard_ff_stat ( &s_vol, "/NODIR/X", &fi ) );
    TEST_ASSERT_EQUAL_INT ( FR_INVALID_NAME, unicard_ff_stat ( &s_vol, "/", &fi ) );
    TEST_ASSERT_EQUAL_INT ( FR_INVALID_NAME, unicard_ff_stat ( &s_vol, "/A*B", &fi ) );
    TEST_ASSERT_EQUAL_INT ( FR_INVALID_DRIVE, unicard_ff_stat ( &s_vol, "1:/UCTEST", &fi ) );
    TEST_ASSERT_EQUAL_INT ( FR_INVALID_DRIVE, unicard_ff_stat ( &s_vol, "cloud:/x", &fi ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_stat ( &s_vol, "0:/UCTEST", &fi ) );
    TEST_ASSERT_EQUAL_HEX8 ( UNICARD_FF_AM_DIR, fi.fattrib & UNICARD_FF_AM_DIR );
    /* Jméno nad FF_MAX_LFN znaků nejde zadat (create_name). */
    TEST_ASSERT_EQUAL_INT ( FR_INVALID_NAME, unicard_ff_stat ( &s_vol, "/abcdefghijklmnopqrstuvwxyz0123456789", &fi ) );
}


/* CP852 v cestě: jméno hostitele v UTF-8, MZ ho vidí v CP852. */
void test_ff_cp852_names ( void ) {
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    /* "čaj.txt" v CP852: 9Fh 'a' 'j' */
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "\x9F" "aj.txt", FA_WRITE | FA_CREATE_ALWAYS ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &f ) );
    TEST_ASSERT_TRUE ( host_size ( "\xC4\x8D" "aj.txt" ) == 0 );   /* UTF-8 č */
    st_UNICARD_FF_FILINFO fi;
    TEST_ASSERT_TRUE ( find_in_dir ( "/", "\x9F" "aj.txt", &fi ) );
    /* Mimo CP852 (Ж): LFN neplatné, jméno z aliasu s '_' (P13, ff.c get_fileinfo:
     * put_utf vrátí 0, fname se složí z SFN). Soubor jde otevřít jen přes alias. */
    host_file ( "\xD0\x96.txt", "1" );
    TEST_ASSERT_TRUE ( find_in_dir ( "/", "_~1.TXT", &fi ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "_~1.TXT", FA_READ ) );
    uint8_t c = 0;
    uint32_t br = 0;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_read ( &f, &c, 1, &br ) );
    TEST_ASSERT_EQUAL_UINT32 ( 1, br );
    TEST_ASSERT_EQUAL_UINT8 ( '1', c );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &f ) );
    /* "_.txt" je jiné jméno než to se Ж */
    TEST_ASSERT_EQUAL_INT ( FR_NO_FILE, unicard_ff_open ( &s_vol, &f, "_.txt", FA_READ ) );
}


/* f_lseek: bez FA_WRITE se ofset ořízne, s FA_WRITE soubor prodlouží; f_truncate na ukazateli. */
void test_ff_lseek_truncate ( void ) {
    host_file ( "T.BIN", "0123456789" );
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "T.BIN", FA_READ ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 100 ) );
    TEST_ASSERT_EQUAL_UINT32 ( 10, unicard_ff_tell ( &f ) );
    TEST_ASSERT_EQUAL_INT ( FR_DENIED, unicard_ff_truncate ( &f ) );
    uint32_t bw;
    TEST_ASSERT_EQUAL_INT ( FR_DENIED, unicard_ff_write ( &f, "x", 1, &bw ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &f ) );

    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "T.BIN", FA_READ | FA_WRITE ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 20 ) );
    TEST_ASSERT_EQUAL_UINT32 ( 20, unicard_ff_size ( &f ) );
    uint8_t buf[16];
    uint32_t br;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 8 ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_read ( &f, buf, 16, &br ) );
    TEST_ASSERT_EQUAL_UINT32 ( 12, br );
    TEST_ASSERT_EQUAL_UINT8 ( '8', buf[0] );
    TEST_ASSERT_EQUAL_UINT8 ( 0, buf[5] );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 4 ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_truncate ( &f ) );
    TEST_ASSERT_EQUAL_UINT32 ( 4, unicard_ff_size ( &f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &f ) );
    TEST_ASSERT_EQUAL_INT ( 4, host_size ( "T.BIN" ) );
}


/* Velikost v adresářové položce: do f_sync původní (CREATE_ALWAYS = 0). */
void test_ff_dir_size_until_sync ( void ) {
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "N.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    uint32_t bw;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "hello", 5, &bw ) );
    st_UNICARD_FF_FILINFO fi;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_stat ( &s_vol, "N.BIN", &fi ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, fi.fsize );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_sync ( &f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_stat ( &s_vol, "N.BIN", &fi ) );
    TEST_ASSERT_EQUAL_UINT32 ( 5, fi.fsize );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &f ) );
}


/*
 * f_write na hranici FAT32 (4 GiB - 1 B): FatFs zkrátí zápis tak, aby ukazatel
 * nepřetekl (ff.c 2feaff1 ř. 3851), na FFFFFFFFh tedy zapíše 0 B s FR_OK.
 * Firmware (cloud, COPY) to pak hlásí jako FR_DENIED (bw != btw). Test nesahá
 * na disk hostitele za 4 GiB: ukazatel posune f_lseek a soubor se před
 * zavřením zkrátí zpět.
 */
void test_ff_write_fat32_limit ( void ) {
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "BIG.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    uint32_t bw = 1234;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "ab", 2, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, bw );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 0xFFFFFFFFu ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "xyz", 3, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, bw );
    TEST_ASSERT_EQUAL_UINT32 ( 0xFFFFFFFFu, unicard_ff_size ( &f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 2 ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_truncate ( &f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &f ) );
    TEST_ASSERT_EQUAL_INT ( 2, host_size ( "BIG.BIN" ) );
}


/* Rezerva místa na SD: zápis za konec souboru jen do rezervy (zkrácený
 * zápis = plná karta), přepis uvnitř souboru vždy, měření po každém bloku. */
void test_ff_sd_reserve_write ( void ) {
    unicard_sd_set_free_fn ( fake_free );
    unicard_set_sd_min_free_mb ( 1 );
    fake_set_avail(1024 * 1024 + 10);               /* nad rezervou jen 10 B */
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "R.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    uint32_t bw = 0;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "0123456789abcdef", 16, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 10, bw );
    TEST_ASSERT_EQUAL_UINT32 ( 10, unicard_ff_size ( &f ) );
    fake_set_avail(1024 * 1024);                    /* rezerva právě dosažena */
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "x", 1, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, bw );
    /* přepis uvnitř souboru místo nezabírá */
    int calls = s_fake_calls;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 2 ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "XY", 2, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, bw );
    TEST_ASSERT_EQUAL_INT ( calls, s_fake_calls );
    /* chyba měření se zapnutou rezervou = chyba disku */
    s_fake_fail = 1;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 10 ) );
    TEST_ASSERT_EQUAL_INT ( FR_DISK_ERR, unicard_ff_write ( &f, "z", 1, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, bw );
    /* rezerva vypnutá: měří se nic */
    unicard_set_sd_min_free_mb ( 0 );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "z", 1, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 1, bw );
    s_fake_fail = 0;
    /* mazání a zkracování zůstávají pod rezervou dostupné */
    unicard_set_sd_min_free_mb ( 1 );
    fake_set_avail(0);
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 4 ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_truncate ( &f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &f ) );
    TEST_ASSERT_EQUAL_INT ( 4, host_size ( "R.BIN" ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_unlink ( &s_vol, "R.BIN" ) );
}


/* Rezerva místa na SD: prodloužení f_lseek zastaví ukazatel na konci
 * povoleného místa, f_sync zapíše jen povolenou velikost. */
void test_ff_sd_reserve_lseek ( void ) {
    unicard_sd_set_free_fn ( fake_free );
    unicard_set_sd_min_free_mb ( 1 );
    fake_set_avail(1024 * 1024 + 100);
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "L.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 5000 ) );
    TEST_ASSERT_EQUAL_UINT32 ( 100, unicard_ff_tell ( &f ) );
    TEST_ASSERT_EQUAL_UINT32 ( 100, unicard_ff_size ( &f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_sync ( &f ) );
    TEST_ASSERT_EQUAL_INT ( 100, host_size ( "L.BIN" ) );
    s_fake_fail = 1;
    TEST_ASSERT_EQUAL_INT ( FR_DISK_ERR, unicard_ff_lseek ( &f, 200 ) );
    TEST_ASSERT_EQUAL_UINT32 ( 100, unicard_ff_size ( &f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 50 ) );  /* uvnitř bez měření */
    s_fake_fail = 0;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &f ) );
}


/* R06: prodloužení f_lseek obsadí místo hned, dva soubory nemohou
 * započítat totéž místo; změna místa mezi posunem a f_sync na prodloužení
 * nemá vliv (už je na disku). */
void test_ff_sd_reserve_lseek_two_files ( void ) {
    unicard_sd_set_free_fn ( fake_free );
    unicard_set_sd_min_free_mb ( 1 );
    s_fake_track = 1;
    fake_set_avail ( 1024 * 1024 + 100 );          /* virtuální disk: nad rezervou 100 B */
    st_UNICARD_FF_FIL a, b;
    memset ( &a, 0, sizeof ( a ) );
    memset ( &b, 0, sizeof ( b ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &a, "A.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &b, "B.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &a, 80 ) );
    TEST_ASSERT_EQUAL_UINT32 ( 80, unicard_ff_size ( &a ) );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 80, host_size ( "A.BIN" ), "prodloužení hned na hostiteli" );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &b, 80 ) );
    TEST_ASSERT_EQUAL_UINT32_MESSAGE ( 20, unicard_ff_size ( &b ), "druhý soubor dostane jen zbytek" );
    /* zápis uvnitř prodloužené délky místo nezabírá ani při plném disku */
    fake_set_avail ( 0 );
    uint32_t bw = 0;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &a, 10 ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &a, "xyz", 3, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 3, bw );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &a ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &b ) );
    TEST_ASSERT_EQUAL_INT ( 80, host_size ( "A.BIN" ) );
    TEST_ASSERT_EQUAL_INT ( 20, host_size ( "B.BIN" ) );
    s_fake_track = 0;
}


/* Rezerva místa na SD: GETFREE = dostupné procesu minus rezerva, nejméně 0. */
void test_ff_sd_reserve_getfree ( void ) {
    unicard_sd_set_free_fn ( fake_free );
    unicard_set_sd_min_free_mb ( 1024 );
    fake_set_avail((uint64_t) 3 * 1024 * 1024 * 1024);
    uint32_t tot = 0, fre = 0;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_getfree ( &s_vol, &tot, &fre ) );
    TEST_ASSERT_EQUAL_UINT32 ( 16u * 1024 * 1024, tot );            /* 8 GiB / 512 */
    TEST_ASSERT_EQUAL_UINT32 ( 4u * 1024 * 1024, fre );             /* 2 GiB / 512 */
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_get_volume_info ( &tot, &fre ) );
    TEST_ASSERT_EQUAL_UINT32 ( 4u * 1024 * 1024, fre );
    fake_set_avail(512 * 1024 * 1024);
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_getfree ( &s_vol, &tot, &fre ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, fre );
    unicard_set_sd_min_free_mb ( 0 );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_getfree ( &s_vol, &tot, &fre ) );
    TEST_ASSERT_EQUAL_UINT32 ( 1024u * 1024, fre );
    s_fake_fail = 1;
    TEST_ASSERT_EQUAL_INT ( FR_DISK_ERR, unicard_ff_getfree ( &s_vol, &tot, &fre ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, fre );
}


/** @brief Řízená chyba vyprázdnění bufferu (unicard_ff_set_flush_fn()). */
static int fail_flush ( FILE *fh ) {
    ( void ) fh;
    return EOF;
}


/* R10: chyba vyprázdnění bufferu při f_sync a f_close = FR_DISK_ERR,
 * příznak změny zůstane a po odstranění chyby se data zapíší. */
void test_ff_sync_flush_error ( void ) {
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "S.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    uint32_t bw = 0;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "abc", 3, &bw ) );
    unicard_ff_set_flush_fn ( fail_flush );
    TEST_ASSERT_EQUAL_INT ( FR_DISK_ERR, unicard_ff_sync ( &f ) );
    TEST_ASSERT_TRUE ( f.flag & 0x40 );                 /* FA_MODIFIED (unicard_ff.c) zůstal */
    TEST_ASSERT_EQUAL_INT ( FR_DISK_ERR, unicard_ff_close ( &f ) );
    TEST_ASSERT_NOT_NULL ( f.fs );                     /* soubor zůstal otevřený */
    unicard_ff_set_flush_fn ( NULL );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &f ) );
    TEST_ASSERT_EQUAL_INT ( 3, host_size ( "S.BIN" ) );
}


/** @brief Řízená chyba zápisu: zapíše jen první dva prvky (unicard_ff_set_fwrite_fn()). */
static size_t short_fwrite ( const void *ptr, size_t size, size_t n, FILE *fh ) {
    return fwrite ( ptr, size, n < 2 ? n : 2, fh );
}


/* N03: chyba zápisu hostitele = FR_DISK_ERR se skutečně zapsaným počtem;
 * krátký zápis z rezervy SD zůstává FR_OK s bw < btw. */
void test_ff_write_host_error ( void ) {
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "E.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    uint32_t bw = 99;
    unicard_ff_set_fwrite_fn ( short_fwrite );
    TEST_ASSERT_EQUAL_INT ( FR_DISK_ERR, unicard_ff_write ( &f, "abcdef", 6, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, bw );
    TEST_ASSERT_EQUAL_UINT32 ( 2, unicard_ff_tell ( &f ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, unicard_ff_size ( &f ) );
    unicard_ff_set_fwrite_fn ( NULL );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "cd", 2, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 2, bw );
    /* rezerva: zkrácený zápis bez chyby */
    unicard_sd_set_free_fn ( fake_free );
    unicard_set_sd_min_free_mb ( 1 );
    fake_set_avail ( 1024 * 1024 + 3 );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "efghij", 6, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 3, bw );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &f ) );
    TEST_ASSERT_EQUAL_INT ( 7, host_size ( "E.BIN" ) );
}


/** @brief Řízená chyba přidělení místa (unicard_ff_set_alloc_fn()). */
static int fail_alloc ( FILE *fh, uint32_t from, uint32_t len ) {
    ( void ) fh;
    ( void ) from;
    ( void ) len;
    return 28;                                      /* ENOSPC na Linuxu */
}


/* R06: selhání přidělení místa při prodloužení f_lseek vrátí délku na
 * hostiteli zpět; velikost a ukazatel karty se nezmění, oba soubory pak
 * pracují dál. */
void test_ff_lseek_alloc_error ( void ) {
    st_UNICARD_FF_FIL a, b;
    memset ( &a, 0, sizeof ( a ) );
    memset ( &b, 0, sizeof ( b ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &a, "A.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &b, "B.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    uint32_t bw = 0;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &a, "abc", 3, &bw ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_sync ( &a ) );
    unicard_ff_set_alloc_fn ( fail_alloc );
    TEST_ASSERT_EQUAL_INT ( FR_DISK_ERR, unicard_ff_lseek ( &a, 100 ) );
    TEST_ASSERT_EQUAL_UINT32 ( 3, unicard_ff_size ( &a ) );
    TEST_ASSERT_EQUAL_UINT32 ( 3, unicard_ff_tell ( &a ) );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 3, host_size ( "A.BIN" ), "host length restored" );
    TEST_ASSERT_EQUAL_INT ( FR_DISK_ERR, unicard_ff_lseek ( &b, 50 ) );
    TEST_ASSERT_EQUAL_INT ( 0, host_size ( "B.BIN" ) );
    unicard_ff_set_alloc_fn ( NULL );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &a, "d", 1, &bw ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &b, 50 ) );
    TEST_ASSERT_EQUAL_INT ( 50, host_size ( "B.BIN" ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &a ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_close ( &b ) );
    TEST_ASSERT_EQUAL_INT ( 4, host_size ( "A.BIN" ) );
    TEST_ASSERT_EQUAL_INT ( 50, host_size ( "B.BIN" ) );
}


/* R02: obnovovaná cesta jen uvnitř svazku a viditelná jako při běžném přístupu. */
void test_ff_state_host_path ( void ) {
    host_dir ( "D" );
    host_file ( "D/F.BIN", "x" );
    char *p;
    p = unicard_ff_state_host_path ( &s_vol, "D/F.BIN", 0 );
    TEST_ASSERT_NOT_NULL ( p );
    g_free ( p );
    p = unicard_ff_state_host_path ( &s_vol, "D", 1 );
    TEST_ASSERT_NOT_NULL ( p );
    g_free ( p );
    p = unicard_ff_state_host_path ( &s_vol, "", 1 );
    TEST_ASSERT_NOT_NULL ( p );
    g_free ( p );
    const char *bad_file[] = { "", "../x", "D/../D/F.BIN", "./D/F.BIN", "/D/F.BIN", "C:/D/F.BIN",
                               "D\\F.BIN", "D//F.BIN", "D/F.BIN/", "MISSING.BIN", "D", NULL };
    for ( int i = 0; bad_file[i]; i++ ) {
        p = unicard_ff_state_host_path ( &s_vol, bad_file[i], 0 );
        TEST_ASSERT_NULL_MESSAGE ( p, bad_file[i] );
    }
    TEST_ASSERT_NULL ( unicard_ff_state_host_path ( &s_vol, "D/F.BIN", 1 ) );
    TEST_ASSERT_NULL ( unicard_ff_state_host_path ( &s_vol, "..", 1 ) );
}


/**
 * @brief Vytvoří odkaz hostitele @p link na @p target.
 *
 * Windows: adresář = adresářové propojení (junction, `mklink /J` přes
 * _wsystem() a cmd.exe, práva správce netřeba), soubor = symbolický odkaz
 * (CreateSymbolicLinkW s SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE, bez
 * režimu vývojáře nebo práv správce selže). Jinde symlink().
 * @param link Cesta nového odkazu.
 * @param target Úplná cesta cíle.
 * @param dir 1 = cíl je adresář.
 * @return 1 = odkaz vznikl, 0 = platforma ho vytvořit nedovolila.
 */
static int make_link ( const char *link, const char *target, int dir ) {
#ifdef _WIN32
    char *l = g_strdup ( link ), *t = g_strdup ( target );
    g_strdelimit ( l, "/", 0x5C );
    g_strdelimit ( t, "/", 0x5C );
    int ok = 0;
    if ( dir ) {
        /* _wsystem: cmd.exe podle COMSPEC, cesty v UTF-16 */
        char *cmd = g_strdup_printf ( "mklink /J \"%s\" \"%s\" >NUL 2>NUL", l, t );
        gunichar2 *wc = g_utf8_to_utf16 ( cmd, -1, NULL, NULL, NULL );
        ok = wc && _wsystem ( (const wchar_t*) wc ) == 0;
        g_free ( wc );
        g_free ( cmd );
    } else {
        gunichar2 *wl = g_utf8_to_utf16 ( l, -1, NULL, NULL, NULL );
        gunichar2 *wt = g_utf8_to_utf16 ( t, -1, NULL, NULL, NULL );
        ok = CreateSymbolicLinkW ( (LPCWSTR) wl, (LPCWSTR) wt, 0x2 ) != 0;
        g_free ( wl );
        g_free ( wt );
    }
    g_free ( l );
    g_free ( t );
    return ok && g_file_test ( link, G_FILE_TEST_EXISTS );
#else
    ( void ) dir;
    return symlink ( target, link ) == 0;
#endif
}


/**
 * @brief Odstraní odkaz vytvořený make_link() (jen odkaz, ne cíl).
 * @param link Cesta odkazu.
 * @param dir 1 = odkaz na adresář.
 */
static void drop_link ( const char *link, int dir ) {
#ifdef _WIN32
    if ( dir ) {
        g_rmdir ( link );
        return;
    }
#else
    ( void ) dir;
#endif
    g_remove ( link );
}


/**
 * @brief Pomocník testů odkazů: odkaz @p name v kořeni SD na @p target a ověření cesty.
 * @param name Jméno odkazu v kořeni SD.
 * @param target Úplná cesta cíle.
 * @param dir 1 = adresář.
 * @param rel Cesta k ověření přes unicard_ff_state_host_path().
 * @param want_dir Druh ověřované cesty.
 * @param[out] made 1 = odkaz vznikl.
 * @return 1 = cesta přijata, 0 = odmítnuta.
 */
static int link_case ( const char *name, const char *target, int dir, const char *rel, int want_dir, int *made ) {
    char *link = g_build_filename ( s_root, name, NULL );
    *made = make_link ( link, target, dir );
    int acc = 0;
    if ( *made ) {
        char *p = unicard_ff_state_host_path ( &s_vol, rel, want_dir );
        acc = ( p != NULL );
        g_free ( p );
        drop_link ( link, dir );
    }
    g_free ( link );
    return acc;
}


/* R02: adresářový odkaz (junction na Windows, symlink jinde) s cílem uvnitř
 * kořene SD projde, s cílem mimo kořen se cesta odmítne, i jako mezilehlý
 * adresář. */
void test_ff_state_host_path_dir_links ( void ) {
    host_dir ( "D" );
    host_file ( "D/F.BIN", "x" );
    char *outside = g_dir_make_tmp ( "mztest-unicard-out-XXXXXX", NULL );
    TEST_ASSERT_NOT_NULL ( outside );
    char *of = g_build_filename ( outside, "F.BIN", NULL );
    g_file_set_contents ( of, "secret", -1, NULL );
    char *inside = g_build_filename ( s_root, "D", NULL );
    int made = 0;
    char *p = unicard_ff_state_host_path ( &s_vol, "D/F.BIN", 0 );
    TEST_ASSERT_NOT_NULL_MESSAGE ( p, "plain file" );
    g_free ( p );
    int in_file = link_case ( "JIN", inside, 1, "JIN/F.BIN", 0, &made );
    int in_dir = made ? link_case ( "JIN", inside, 1, "JIN", 1, &made ) : 0;
    int out_file = made ? link_case ( "JOUT", outside, 1, "JOUT/F.BIN", 0, &made ) : 0;
    int out_dir = made ? link_case ( "JOUT", outside, 1, "JOUT", 1, &made ) : 0;
    g_remove ( of );
    g_rmdir ( outside );
    g_free ( of );
    g_free ( outside );
    g_free ( inside );
    if ( !made ) TEST_IGNORE_MESSAGE ( "SKIP: the platform did not allow creating a directory link" );
    TEST_ASSERT_TRUE_MESSAGE ( in_file, "file through a link inside the root" );
    TEST_ASSERT_TRUE_MESSAGE ( in_dir, "directory link inside the root" );
    TEST_ASSERT_FALSE_MESSAGE ( out_file, "file through a link outside the root" );
    TEST_ASSERT_FALSE_MESSAGE ( out_dir, "directory link outside the root" );
}


/* R02: symbolický odkaz na soubor s cílem uvnitř kořene projde, s cílem
 * mimo kořen se odmítne. Na Windows bez režimu vývojáře nebo práv správce
 * odkaz vytvořit nejde (SKIP). */
void test_ff_state_host_path_file_links ( void ) {
    host_dir ( "D" );
    host_file ( "D/F.BIN", "x" );
    char *outside = g_dir_make_tmp ( "mztest-unicard-out-XXXXXX", NULL );
    TEST_ASSERT_NOT_NULL ( outside );
    char *of = g_build_filename ( outside, "F.BIN", NULL );
    g_file_set_contents ( of, "secret", -1, NULL );
    char *inside = g_build_filename ( s_root, "D", "F.BIN", NULL );
    int made = 0;
    int in_file = link_case ( "LIN.BIN", inside, 0, "LIN.BIN", 0, &made );
    int out_file = made ? link_case ( "LOUT.BIN", of, 0, "LOUT.BIN", 0, &made ) : 0;
    g_remove ( of );
    g_rmdir ( outside );
    g_free ( of );
    g_free ( outside );
    g_free ( inside );
    if ( !made ) TEST_IGNORE_MESSAGE ( "SKIP: the platform did not allow creating a file symlink" );
    TEST_ASSERT_TRUE_MESSAGE ( in_file, "file link inside the root" );
    TEST_ASSERT_FALSE_MESSAGE ( out_file, "file link outside the root" );
}


/**
 * @brief E21 R02: o příslušnosti ke kořeni SD rozhoduje identita souborů, ne text
 * cest. Na POSIXu je zpětné lomítko součást jména: sourozenec kořene
 * "<kořen>\x" (ve stejném rodiči) leží mimo kořen, i když jeho kanonická
 * cesta začíná cestou kořene a zpětným lomítkem; odkaz na něj z kořene se
 * musí odmítnout. Na Windows jméno se zpětným lomítkem nejde, sourozenec
 * lišící se jen velikostí písmen vyžaduje adresář s rozlišováním velikosti
 * písmen (SKIP).
 */
void test_ff_state_host_path_sibling_names ( void ) {
#ifdef _WIN32
    TEST_IGNORE_MESSAGE ( "SKIP: a sibling name with a backslash or a case-only difference needs a POSIX host" );
#else
    char *sibling = g_strconcat ( s_root, "\\x", NULL );
    TEST_ASSERT_EQUAL_INT ( 0, g_mkdir ( sibling, 0755 ) );
    char *sf = g_build_filename ( sibling, "F.BIN", NULL );
    TEST_ASSERT_TRUE ( g_file_set_contents ( sf, "secret", -1, NULL ) );
    int made = 0;
    int out_file = link_case ( "SIB", sibling, 1, "SIB/F.BIN", 0, &made );
    int out_dir = made ? link_case ( "SIB", sibling, 1, "SIB", 1, &made ) : 0;
    g_remove ( sf );
    g_rmdir ( sibling );
    g_free ( sf );
    g_free ( sibling );
    if ( !made ) TEST_IGNORE_MESSAGE ( "SKIP: the platform did not allow creating a directory link" );
    TEST_ASSERT_FALSE_MESSAGE ( out_file, "file in a sibling named <root><backslash>x" );
    TEST_ASSERT_FALSE_MESSAGE ( out_dir, "sibling directory named <root><backslash>x" );
#endif
}


/* R02: blok stavu s cestou mimo kořen SD nic na hostiteli neotevře. */
void test_ff_state_load_outside_root ( void ) {
    char *parent = g_path_get_dirname ( s_root );
    char *base = g_path_get_basename ( s_root );
    char *outside_name = g_strconcat ( base, "-outside.bin", NULL );
    char *outside = g_build_filename ( parent, outside_name, NULL );
    TEST_ASSERT_TRUE ( g_file_set_contents ( outside, "secret", 6, NULL ) );

    /* blok s cestou "../<jméno>" (jako by ho někdo upravil) */
    st_UNICARD_FF_FIL src;
    memset ( &src, 0, sizeof ( src ) );
    src.fs = &s_vol;
    src.host_path = g_strconcat ( s_vol.root, "/../", outside_name, NULL );
    src.flag = FA_READ | FA_WRITE;
    src.objsize = 6;
    GByteArray *b = g_byte_array_new ( );
    unicard_ff_state_save_fil ( &src, b );
    g_free ( src.host_path );

    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    st_UNICARD_STATE_R r;
    unicard_state_reader_init ( &r, b->data, b->len );
    TEST_ASSERT_EQUAL_INT ( FR_NO_FILE, unicard_ff_state_load_fil ( &s_vol, &f, &r ) );
    TEST_ASSERT_NULL ( f.fs );
    g_byte_array_free ( b, TRUE );

    g_remove ( outside );
    g_free ( outside );
    g_free ( outside_name );
    g_free ( base );
    g_free ( parent );
}


/* R02: s Read-only SD se obnovený soubor otevře jen pro čtení (zápis FR_DENIED). */
void test_ff_state_load_readonly ( void ) {
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "W.BIN", FA_WRITE | FA_READ | FA_CREATE_ALWAYS ) );
    uint32_t bw = 0;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "ab", 2, &bw ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_sync ( &f ) );
    GByteArray *b = g_byte_array_new ( );
    unicard_ff_state_save_fil ( &f, b );
    unicard_ff_close ( &f );
    unicard_set_readonly ( 1 );
    st_UNICARD_STATE_R r;
    unicard_state_reader_init ( &r, b->data, b->len );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_state_load_fil ( &s_vol, &f, &r ) );
    TEST_ASSERT_EQUAL_INT ( FR_DENIED, unicard_ff_write ( &f, "c", 1, &bw ) );
    unicard_ff_close ( &f );
    unicard_set_readonly ( 0 );
    g_byte_array_free ( b, TRUE );
    TEST_ASSERT_EQUAL_INT ( 2, host_size ( "W.BIN" ) );
}


/**
 * @brief Zapíše blok stavu souboru S.BIN (6 B na hostiteli) se zadaným režimem a ukazateli.
 * @param flag Režim (FA_* a příznak změny 0x40).
 * @param fptr Ukazatel.
 * @param objsize Velikost.
 * @param dir_valid Platnost adresářové položky.
 * @return Nový blok (volající uvolní g_byte_array_free()).
 */
static GByteArray* state_block ( uint8_t flag, uint32_t fptr, uint32_t objsize, uint8_t dir_valid ) {
    st_UNICARD_FF_FIL src;
    memset ( &src, 0, sizeof ( src ) );
    src.fs = &s_vol;
    src.host_path = g_strconcat ( s_vol.root, "/S.BIN", NULL );
    src.flag = flag;
    src.fptr = fptr;
    src.objsize = objsize;
    src.dir_size = objsize;
    src.dir_valid = dir_valid;
    GByteArray *b = g_byte_array_new ( );
    unicard_ff_state_save_fil ( &src, b );
    g_free ( src.host_path );
    return b;
}


/* N01: obnova přijme jen stav, který může vzniknout běžným přístupem karty;
 * nekonzistentní blok se odmítne dřív, než se soubor otevře. */
void test_ff_state_load_inconsistent ( void ) {
    host_file ( "S.BIN", "abcdef" );
    struct { uint8_t flag; uint32_t fptr, objsize; uint8_t dv; int ok; } c[] = {
        { FA_READ | FA_WRITE, 6, 6, 1, 1 },
        { FA_READ | FA_WRITE | 0x40, 0, 6, 1, 1 },
        { FA_READ, 3, 6, 0, 1 },
        { FA_READ | FA_WRITE, 7, 6, 1, 0 },         /* ukazatel za koncem */
        { FA_READ | FA_WRITE, 0xFFFFFFF0u, 6, 1, 0 },
        { FA_READ | FA_WRITE | 0x80, 0, 6, 1, 0 },  /* neznámý příznak */
        { FA_READ | 0x20, 0, 6, 1, 0 },             /* FA_SEEKEND patří jen do f_open */
        { FA_READ, 0, 6, 2, 0 },                    /* dir_valid jen 0 nebo 1 */
    };
    for ( unsigned i = 0; i < sizeof ( c ) / sizeof ( c[0] ); i++ ) {
        GByteArray *b = state_block ( c[i].flag, c[i].fptr, c[i].objsize, c[i].dv );
        st_UNICARD_FF_FIL f;
        memset ( &f, 0, sizeof ( f ) );
        st_UNICARD_STATE_R r;
        unicard_state_reader_init ( &r, b->data, b->len );
        char msg[32];
        g_snprintf ( msg, sizeof ( msg ), "case %u", i );
        TEST_ASSERT_EQUAL_INT_MESSAGE ( c[i].ok ? FR_OK : FR_INT_ERR, unicard_ff_state_load_fil ( &s_vol, &f, &r ), msg );
        if ( c[i].ok ) {
            TEST_ASSERT_NOT_NULL_MESSAGE ( f.fs, msg );
            unicard_ff_fil_forget ( &f );
        } else {
            TEST_ASSERT_NULL_MESSAGE ( f.fs, msg );
        }
        g_byte_array_free ( b, TRUE );
    }
    TEST_ASSERT_EQUAL_INT ( 6, host_size ( "S.BIN" ) );
}


/* N01: délka zápisu UC3 nepřesáhne vstup ani s ukazatelem za koncem souboru
 * (porušený invariant) a odmítnutým růstem: 0 <= bw <= btw. */
void test_ff_write_len_bounded ( void ) {
    unicard_sd_set_free_fn ( fake_free );
    unicard_set_sd_min_free_mb ( 1 );
    fake_set_avail ( 1024 * 1024 + 5 );           /* nad rezervou 5 B */
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "N.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_lseek ( &f, 0 ) );
    f.objsize = 10;                               /* stav, který běžný přístup nevytvoří */
    f.fptr = 20;
    uint32_t bw = 99;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "wxyz", 4, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 0, bw );           /* povolený konec 15 < fptr */
    TEST_ASSERT_EQUAL_UINT32 ( 20, f.fptr );
    f.fptr = 12;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_write ( &f, "wxyz", 4, &bw ) );
    TEST_ASSERT_EQUAL_UINT32 ( 3, bw );           /* do povoleného konce 15 */
    TEST_ASSERT_EQUAL_UINT32 ( 15, f.fptr );
    unicard_ff_fil_forget ( &f );
}


/* f_open: kódy chyb FatFs. */
void test_ff_open_errors ( void ) {
    host_dir ( "D" );
    host_file ( "E.BIN", "1" );
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_NO_FILE, unicard_ff_open ( &s_vol, &f, "MISSING.BIN", FA_READ ) );
    TEST_ASSERT_EQUAL_INT ( FR_NO_FILE, unicard_ff_open ( &s_vol, &f, "D", FA_READ ) );
    TEST_ASSERT_EQUAL_INT ( FR_DENIED, unicard_ff_open ( &s_vol, &f, "D", FA_WRITE | FA_CREATE_ALWAYS ) );
    TEST_ASSERT_EQUAL_INT ( FR_EXIST, unicard_ff_open ( &s_vol, &f, "E.BIN", FA_WRITE | FA_CREATE_NEW ) );
    TEST_ASSERT_EQUAL_INT ( FR_NO_PATH, unicard_ff_open ( &s_vol, &f, "X/E.BIN", FA_WRITE | FA_CREATE_ALWAYS ) );
    TEST_ASSERT_EQUAL_INT ( FR_INVALID_NAME, unicard_ff_open ( &s_vol, &f, "", FA_READ ) );
    TEST_ASSERT_NULL ( f.fs );
    /* Režim 0: otevře se, čtení vrátí FR_DENIED. */
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "E.BIN", 0 ) );
    uint8_t b;
    uint32_t br;
    TEST_ASSERT_EQUAL_INT ( FR_DENIED, unicard_ff_read ( &f, &b, 1, &br ) );
    unicard_ff_fil_forget ( &f );
}


/* Pracovní adresář, f_getcwd bez "0:", "..", f_unlink pracovního a neprázdného adresáře. */
void test_ff_cwd ( void ) {
    host_dir ( "A" );
    host_dir ( "A/Sub dir" );
    host_file ( "A/F.TXT", "1" );
    char buf[255];
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_getcwd ( &s_vol, buf, sizeof ( buf ) ) );
    TEST_ASSERT_EQUAL_STRING ( "/", buf );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_chdir ( &s_vol, "a/sub dir" ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_getcwd ( &s_vol, buf, sizeof ( buf ) ) );
    TEST_ASSERT_EQUAL_STRING ( "/A/Sub dir", buf );
    TEST_ASSERT_EQUAL_INT ( FR_DENIED, unicard_ff_unlink ( &s_vol, "/A/Sub dir" ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_chdir ( &s_vol, ".." ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_getcwd ( &s_vol, buf, sizeof ( buf ) ) );
    TEST_ASSERT_EQUAL_STRING ( "/A", buf );
    TEST_ASSERT_EQUAL_INT ( FR_NO_PATH, unicard_ff_chdir ( &s_vol, "F.TXT" ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_chdir ( &s_vol, "/" ) );
    TEST_ASSERT_EQUAL_INT ( FR_DENIED, unicard_ff_unlink ( &s_vol, "A" ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_unlink ( &s_vol, "A/Sub dir" ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_chdir ( &s_vol, ".." ) );      /* v kořeni zůstane */
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_getcwd ( &s_vol, buf, sizeof ( buf ) ) );
    TEST_ASSERT_EQUAL_STRING ( "/", buf );
}


/* mkdir, rename, změna velikosti písmen, EXIST. */
void test_ff_mkdir_rename ( void ) {
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_mkdir ( &s_vol, "/NEW" ) );
    TEST_ASSERT_EQUAL_INT ( FR_EXIST, unicard_ff_mkdir ( &s_vol, "/new" ) );
    TEST_ASSERT_EQUAL_INT ( FR_EXIST, unicard_ff_mkdir ( &s_vol, "/" ) );
    host_file ( "X.BIN", "1" );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_rename ( &s_vol, "X.BIN", "NEW/Y.BIN" ) );
    TEST_ASSERT_TRUE ( host_size ( "NEW/Y.BIN" ) == 1 );
    TEST_ASSERT_EQUAL_INT ( FR_NO_FILE, unicard_ff_rename ( &s_vol, "X.BIN", "Z.BIN" ) );
    host_file ( "W.BIN", "1" );
    TEST_ASSERT_EQUAL_INT ( FR_EXIST, unicard_ff_rename ( &s_vol, "W.BIN", "new" ) );
}


/* Režim SD jen pro čtení: zápisové operace FR_WRITE_PROTECTED (find_volume). */
void test_ff_readonly ( void ) {
    host_file ( "R.BIN", "1" );
    unicard_set_readonly ( 1 );
    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_WRITE_PROTECTED, unicard_ff_open ( &s_vol, &f, "R.BIN", FA_WRITE ) );
    TEST_ASSERT_EQUAL_INT ( FR_WRITE_PROTECTED, unicard_ff_open ( &s_vol, &f, "NOPE/X", FA_CREATE_ALWAYS ) );
    TEST_ASSERT_EQUAL_INT ( FR_WRITE_PROTECTED, unicard_ff_mkdir ( &s_vol, "M" ) );
    TEST_ASSERT_EQUAL_INT ( FR_WRITE_PROTECTED, unicard_ff_unlink ( &s_vol, "R.BIN" ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "R.BIN", FA_READ ) );
    unicard_ff_fil_forget ( &f );
    unicard_set_readonly ( 0 );
}


/* FILINFO v paměti karty: 22 bajtů little endian. */
void test_ff_pack22 ( void ) {
    st_UNICARD_FF_FILINFO fi;
    memset ( &fi, 0xAA, sizeof ( fi ) );
    fi.fsize = 0x04030201;
    fi.fdate = 0x0605;
    fi.ftime = 0x0807;
    fi.fattrib = 0x20;
    strcpy ( fi.altname, "AB.C" );
    uint8_t out[22];
    unicard_ff_filinfo_pack22 ( &fi, out );
    const uint8_t exp[22] = { 1, 2, 3, 4, 5, 6, 7, 8, 0x20, 'A', 'B', '.', 'C', 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    TEST_ASSERT_EQUAL_HEX8_ARRAY ( exp, out, 22 );
}


/* Blok stavu: kódování čísel a řetězců, čtení za koncem. */
void test_ff_state_codec ( void ) {
    GByteArray *b = g_byte_array_new ( );
    unicard_state_put_u8 ( b, 0xA5 );
    unicard_state_put_u16 ( b, 0x1234 );
    unicard_state_put_u32 ( b, 0xDEADBEEF );
    unicard_state_put_u64 ( b, 0x0102030405060708ULL );
    unicard_state_put_str ( b, "abc" );
    unicard_state_put_str ( b, NULL );
    st_UNICARD_STATE_R r;
    unicard_state_reader_init ( &r, b->data, b->len );
    TEST_ASSERT_EQUAL_HEX8 ( 0xA5, unicard_state_get_u8 ( &r ) );
    TEST_ASSERT_EQUAL_HEX16 ( 0x1234, unicard_state_get_u16 ( &r ) );
    TEST_ASSERT_EQUAL_HEX32 ( 0xDEADBEEF, unicard_state_get_u32 ( &r ) );
    TEST_ASSERT_TRUE ( 0x0102030405060708ULL == unicard_state_get_u64 ( &r ) );
    char *s = unicard_state_get_str ( &r );
    TEST_ASSERT_EQUAL_STRING ( "abc", s );
    g_free ( s );
    TEST_ASSERT_NULL ( unicard_state_get_str ( &r ) );
    TEST_ASSERT_EQUAL_INT ( 0, r.err );
    TEST_ASSERT_EQUAL_HEX8 ( 0, unicard_state_get_u8 ( &r ) );
    TEST_ASSERT_EQUAL_INT ( 1, r.err );
    g_byte_array_unref ( b );
}


/* Stav souboru a adresáře: po obnovení čtení pokračuje z uložené pozice, nic se nezapíše. */
void test_ff_state_fil_dir ( void ) {
    char data[300];
    for ( int i = 0; i < 299; i++ ) data[i] = (char) ( 'A' + ( i % 26 ) );
    data[299] = 0;
    host_file ( "S.TXT", data );
    host_dir ( "SUB" );
    host_file ( "SUB/A.TXT", "a" );
    host_file ( "SUB/B.TXT", "b" );
    host_file ( "SUB/C.TXT", "c" );

    st_UNICARD_FF_FIL f;
    memset ( &f, 0, sizeof ( f ) );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_open ( &s_vol, &f, "/S.TXT", FA_READ ) );
    char buf[128];
    uint32_t br;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_read ( &f, buf, 100, &br ) );
    GByteArray *blob = g_byte_array_new ( );
    unicard_ff_state_save_fil ( &f, blob );
    char r1[10], r2[10];
    unicard_ff_read ( &f, r1, 10, &br );
    unicard_ff_read ( &f, buf, 50, &br );
    st_UNICARD_STATE_R r;
    unicard_state_reader_init ( &r, blob->data, blob->len );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_state_load_fil ( &s_vol, &f, &r ) );
    TEST_ASSERT_EQUAL_UINT32 ( 100, unicard_ff_tell ( &f ) );
    unicard_ff_read ( &f, r2, 10, &br );
    TEST_ASSERT_EQUAL_MEMORY ( r1, r2, 10 );
    unicard_ff_close ( &f );
    TEST_ASSERT_EQUAL_INT ( 299, (int) host_size ( "S.TXT" ) );
    g_byte_array_set_size ( blob, 0 );

    /* uložený zavřený soubor obnoví zavřený */
    unicard_ff_state_save_fil ( &f, blob );
    unicard_state_reader_init ( &r, blob->data, blob->len );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_state_load_fil ( &s_vol, &f, &r ) );
    TEST_ASSERT_NULL ( f.fs );
    g_byte_array_set_size ( blob, 0 );

    st_UNICARD_FF_DIR d;
    memset ( &d, 0, sizeof ( d ) );
    st_UNICARD_FF_FILINFO fno, n1, n2;
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_opendir ( &s_vol, &d, "/SUB" ) );
    unicard_ff_readdir ( &d, &fno );
    unicard_ff_state_save_dir ( &d, blob );
    unicard_ff_readdir ( &d, &n1 );
    unicard_ff_readdir ( &d, &fno );
    unicard_state_reader_init ( &r, blob->data, blob->len );
    TEST_ASSERT_EQUAL_INT ( FR_OK, unicard_ff_state_load_dir ( &s_vol, &d, &r ) );
    unicard_ff_readdir ( &d, &n2 );
    TEST_ASSERT_EQUAL_STRING ( n1.fname, n2.fname );
    unicard_ff_closedir ( &d );

    /* adresář, který na hostiteli zmizel: FR_NO_PATH, zůstane zavřený */
    unicard_state_reader_init ( &r, blob->data, blob->len );
    char *sub = g_build_filename ( s_root, "SUB", NULL );
    rmtree ( sub );
    g_free ( sub );
    TEST_ASSERT_EQUAL_INT ( FR_NO_PATH, unicard_ff_state_load_dir ( &s_vol, &d, &r ) );
    TEST_ASSERT_NULL ( d.fs );
    g_byte_array_unref ( blob );
}

int main ( int argc, char *argv[] ) {
    mztest_parse_args ( argc, argv );
    mztest_init ( );

    UNITY_BEGIN ( );
    RUN_TEST ( test_ff_cp852_tables );
    RUN_TEST ( test_ff_readdir_altname_rules );
    RUN_TEST ( test_ff_readdir_ntres_case_bug );
    RUN_TEST ( test_ff_readdir_order_no_dots );
    RUN_TEST ( test_ff_lookup );
    RUN_TEST ( test_ff_cp852_names );
    RUN_TEST ( test_ff_lseek_truncate );
    RUN_TEST ( test_ff_dir_size_until_sync );
    RUN_TEST ( test_ff_write_fat32_limit );
    RUN_TEST ( test_ff_sd_reserve_write );
    RUN_TEST ( test_ff_sd_reserve_lseek );
    RUN_TEST ( test_ff_sd_reserve_getfree );
    RUN_TEST ( test_ff_sd_reserve_lseek_two_files );
    RUN_TEST ( test_ff_state_host_path );
    RUN_TEST ( test_ff_state_host_path_dir_links );
    RUN_TEST ( test_ff_state_host_path_file_links );
    RUN_TEST ( test_ff_state_host_path_sibling_names );
    RUN_TEST ( test_ff_state_load_outside_root );
    RUN_TEST ( test_ff_state_load_readonly );
    RUN_TEST ( test_ff_state_load_inconsistent );
    RUN_TEST ( test_ff_write_len_bounded );
    RUN_TEST ( test_ff_sync_flush_error );
    RUN_TEST ( test_ff_write_host_error );
    RUN_TEST ( test_ff_lseek_alloc_error );
    RUN_TEST ( test_ff_open_errors );
    RUN_TEST ( test_ff_cwd );
    RUN_TEST ( test_ff_mkdir_rename );
    RUN_TEST ( test_ff_readonly );
    RUN_TEST ( test_ff_pack22 );
    RUN_TEST ( test_ff_state_codec );
    RUN_TEST ( test_ff_state_fil_dir );
    return UNITY_END ( );
}
