/**
 * @file   test_memext_file.c
 * @brief  Unit testy souborů dialogů Load MemExt a Save MemExt (memext_file.h, kroky S31 a S32).
 *
 * Dialogy Load MemExt a Save MemExt otevírají soubor jen přes
 * memext_file_probe() a memext_file_save(); test volá tytéž funkce bez
 * souborového dialogu s cestou s diakritikou (`memext-ř/obsah-č.mzf`)
 * v locale CRT "" (test bez libintl: kódová stránka ANSI systému) i "C".
 * Úzké fopen() s cestou v UTF-8 by v obou neotevřelo soubor; g_fopen()
 * na locale nezávisí.
 *
 * Ověřuje:
 * - memext_file_mzf_header_init(): rozložení podle formátu MZF (jméno
 *   01h až 10h a 0Dh na 11h, velikost 12h, adresy 14h a 16h, komentář od
 *   18h), oříznutí dlouhého jména a komentáře, prázdné jméno, velikost nad
 *   16 bitů (krok S32; dřív dialog zapisoval pole od velikosti o bajt dřív),
 * - jméno v Sharp MZ ASCII: malá písmena na kódy 90h až C0h, znak mimo
 *   ASCII na jednu mezeru (krok S33; dřív bajty jména bez převodu),
 * - Save s hlavičkou MZF: soubor má 128 + N bajtů, hlavička je na začátku
 *   (typ, jméno, velikost, adresy, komentář na offsetech formátu MZF) a za
 *   ní data,
 * - Save bez hlavičky: jen data,
 * - Probe: soubor se otevře a délka sedí; neexistující soubor se neotevře
 *   a délka je -1,
 * - Save do neexistujícího adresáře: MEMEXT_FILE_SAVE_OPEN_FAILED, 0 zapsaných.
 *
 * @par Licence: GPLv3
 */

#include "unity.h"

#include <locale.h>
#include <stdio.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "memext_file.h"

/** @brief Počet locale testu. */
#define T_LOCALES 2
/** @brief Locale testu: "" = kódová stránka ANSI systému (bez libintl), "C". */
static const char *const s_locales[T_LOCALES] = {"", "C"};

/** @brief Dočasný adresář s diakritikou (g_free). */
static char *s_dir;
/** @brief Soubor v něm (g_free). */
static char *s_file;


void setUp(void)
{
    char *name = g_strdup_printf("mz_s31_memext-ř_%u", (unsigned) g_random_int());
    s_dir = g_build_filename(g_get_tmp_dir(), name, NULL);
    g_free(name);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(s_dir, 0755));
    s_file = g_build_filename(s_dir, "obsah-č.mzf", NULL);
}

void tearDown(void)
{
    setlocale(LC_ALL, "C");
    g_remove(s_file);
    g_rmdir(s_dir);
    g_free(s_file);
    g_free(s_dir);
}


/** @brief Nastaví locale testu a vypíše, co CRT nastavilo. @param k Index do s_locales. */
static void use_locale(int k)
{
    const char *loc = setlocale(LC_ALL, s_locales[k]);
    printf("locale '%s' -> %s\n", s_locales[k], loc ? loc : "(null)");
}


/**
 * @brief Ověří rozložení hlavičky MZF v bajtech souboru podle formátu MZF.
 *
 * Offsety podle mz800-knowledge `public/reference/agent/formats/mzf.md`
 * ("Struktura hlavičky") a st_MZF_HEADER (`src/libs/mzf/mzf.h`): typ 00h
 * (zde vždy 01h), jméno 01h až 10h (zbytek 0Dh), 0Dh na 11h, velikost 12h,
 * adresa uložení 14h, adresa spuštění 16h (little endian), komentář 18h až
 * 7Fh (zbytek nulami).
 *
 * @param u       Začátek souboru (nejméně 128 bajtů).
 * @param name    Očekávané jméno (nejvýš 16 znaků).
 * @param size    Očekávaná velikost těla.
 * @param start   Očekávaná adresa uložení.
 * @param exec    Očekávaná adresa spuštění.
 * @param comment Očekávaný komentář.
 */
static void check_mzf_layout(const uint8_t *u, const char *name, uint16_t size, uint16_t start, uint16_t exec,
                             const char *comment)
{
    const size_t nl = strlen(name);
    const size_t cl = strlen(comment);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x01, u[0x00], "type at 00h");
    /* Unity odmítá porovnat 0 bajtů, prázdné jméno a komentář se kontrolují jen výplní */
    if (nl > 0) TEST_ASSERT_EQUAL_MEMORY_MESSAGE(name, u + 0x01, nl, "name from 01h");
    for (size_t i = nl; i < MEMEXT_FILE_MZF_NAME_LEN; i++) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x0D, u[0x01 + i], "the rest of the name is 0Dh");
    }
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x0D, u[0x11], "0Dh ends the name at 11h");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(size & 0xFF, u[0x12], "size at 12h (low byte)");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(size >> 8, u[0x13], "size at 12h (high byte)");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(start & 0xFF, u[0x14], "load address at 14h (low byte)");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(start >> 8, u[0x15], "load address at 14h (high byte)");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(exec & 0xFF, u[0x16], "exec address at 16h (low byte)");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(exec >> 8, u[0x17], "exec address at 16h (high byte)");
    if (cl > 0) TEST_ASSERT_EQUAL_MEMORY_MESSAGE(comment, u + 0x18, cl, "comment from 18h");
    for (size_t i = 0x18 + cl; i < MEMEXT_FILE_MZF_HEADER_SIZE; i++) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x00, u[i], "the rest of the comment is 0");
    }
}


/** @brief memext_file_mzf_header_init(): jméno 16 znaků, delší jméno a komentář, NULL, velikost nad 16 bitů. */
void test_memext_file_mzf_header_init(void)
{
    st_MEMEXT_MZF_HEADER hdr;
    memext_file_mzf_header_init(&hdr, 0x01, "ABCDEFGHIJKLMNOPQRS", 0x12345, 0xC000, 0xC003, NULL);
    const uint8_t *u = (const uint8_t *) &hdr;
    TEST_ASSERT_EQUAL_MEMORY("ABCDEFGHIJKLMNOP", u + 0x01, 16);
    TEST_ASSERT_EQUAL_HEX8(0x0D, u[0x11]);
    TEST_ASSERT_EQUAL_HEX8(0x45, u[0x12]);
    TEST_ASSERT_EQUAL_HEX8(0x23, u[0x13]);
    check_mzf_layout(u, "ABCDEFGHIJKLMNOP", 0x2345, 0xC000, 0xC003, "");

    char comment[MEMEXT_FILE_MZF_COMMENT_LEN + 8];
    memset(comment, 'c', sizeof(comment) - 1);
    comment[sizeof(comment) - 1] = '\0';
    memext_file_mzf_header_init(&hdr, 0x01, NULL, 0, 0, 0, comment);
    for (int i = 0x01; i <= 0x11; i++) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x0D, u[i], "an empty name is 0Dh from 01h to 11h");
    }
    for (int i = 0x12; i < 0x18; i++) {
        TEST_ASSERT_EQUAL_HEX8(0x00, u[i]);
    }
    for (int i = 0x18; i < MEMEXT_FILE_MZF_HEADER_SIZE; i++) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE('c', u[i], "a long comment fills 18h to 7Fh");
    }
}


/**
 * @brief memext_file_mzf_header_init(): jméno převedené do Sharp MZ ASCII (krok S33).
 *
 * "Mem ext-ř~é" (11 znaků, v UTF-8 13 bajtů): velká písmena, mezera a "-" beze změny,
 * malá písmena na kódy Sharp MZ ASCII podle tabulky sharpmz_eu_ASCII_table
 * (`src/libs/sharpmz_ascii/sharpmz_ascii.c`: kód = 90h + index; "e" 92h,
 * "m" B3h, "x" 9Bh, "t" 96h), "~" na 94h, "ř" a "é" (mimo ASCII) každé na
 * jednu mezeru; zbytek pole 0Dh. Do kroku S33 se bajty zapisovaly bez převodu
 * (i bajty UTF-8).
 */
void test_memext_file_mzf_header_name_sharpmz(void)
{
    st_MEMEXT_MZF_HEADER hdr;
    memext_file_mzf_header_init(&hdr, 0x01, "Mem ext-\xc5\x99~\xc3\xa9", 1, 0x1200, 0x1200, NULL);
    const uint8_t *u = (const uint8_t *) &hdr;
    static const uint8_t want[11] = {'M', 0x92, 0xB3, ' ', 0x92, 0x9B, 0x96, '-', ' ', 0x94, ' '};
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(want, u + 0x01, sizeof(want), "name in Sharp MZ ASCII from 01h");
    for (int i = 0x01 + (int) sizeof(want); i <= 0x11; i++) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x0D, u[i], "the rest of the name and 11h are 0Dh");
    }
    /* 16 malých písmen: všech 16 převedených, 0Dh na 11h */
    memext_file_mzf_header_init(&hdr, 0x01, "abcdefghijklmnopq", 1, 0, 0, NULL);
    TEST_ASSERT_EQUAL_HEX8(0xA1, u[0x01]); /* "a" = index 17 */
    TEST_ASSERT_EQUAL_HEX8(0x9E, u[0x10]); /* "p" = index 14 */
    TEST_ASSERT_EQUAL_HEX8(0x0D, u[0x11]);
}


/** @brief Save s hlavičkou MZF a bez ní, pak Probe: cesta s diakritikou v obou locale. */
void test_memext_file_save_probe_utf8_path(void)
{
    uint8_t data[40];
    for (int i = 0; i < 40; i++) data[i] = (uint8_t) (i * 3 + 1);
    for (int k = 0; k < T_LOCALES; k++) {
        use_locale(k);
        st_MEMEXT_MZF_HEADER hdr;
        memext_file_mzf_header_init(&hdr, 0x01, "MEMEXT", 40, 0x1200, 0x1234, "S31");
        g_remove(s_file);
        uint32_t written = 99;
        const en_MEMEXT_FILE_SAVE res = memext_file_save(s_file, &hdr, data, 40, &written);
        printf("  save with header: %d, written %u\n", (int) res, (unsigned) written);
        TEST_ASSERT_EQUAL_INT_MESSAGE(MEMEXT_FILE_SAVE_OK, res, "memext_file_save() with an MZF header");
        TEST_ASSERT_EQUAL_UINT32(40, written);
        gchar *buf = NULL;
        gsize len = 0;
        TEST_ASSERT_TRUE(g_file_get_contents(s_file, &buf, &len, NULL));
        TEST_ASSERT_EQUAL_UINT(MEMEXT_FILE_MZF_HEADER_SIZE + 40, (unsigned) len);
        check_mzf_layout((const uint8_t *) buf, "MEMEXT", 40, 0x1200, 0x1234, "S31");
        const uint8_t *u = (const uint8_t *) buf;
        TEST_ASSERT_EQUAL_HEX8_ARRAY(data, u + MEMEXT_FILE_MZF_HEADER_SIZE, 40);
        g_free(buf);

        long end = 0;
        TEST_ASSERT_TRUE_MESSAGE(memext_file_probe(s_file, &end), "memext_file_probe() opened the file");
        TEST_ASSERT_EQUAL_INT32(MEMEXT_FILE_MZF_HEADER_SIZE + 40, (int32_t) end);

        TEST_ASSERT_EQUAL_INT_MESSAGE(MEMEXT_FILE_SAVE_OK, memext_file_save(s_file, NULL, data, 40, &written),
                                      "memext_file_save() without a header");
        TEST_ASSERT_TRUE(memext_file_probe(s_file, &end));
        printf("  save without header, probe: end %ld\n", end);
        TEST_ASSERT_EQUAL_INT32(40, (int32_t) end);
    }
}


/** @brief Neexistující soubor a adresář: Probe ho neotevře, Save hlásí chybu otevření. */
void test_memext_file_missing(void)
{
    char *missing = g_build_filename(s_dir, "není-ř.bin", NULL);
    char *nodir = g_build_filename(s_dir, "chybí-ž", "x.bin", NULL);
    long end = 0;
    TEST_ASSERT_FALSE(memext_file_probe(missing, &end));
    TEST_ASSERT_EQUAL_INT32(-1, (int32_t) end);
    TEST_ASSERT_FALSE(memext_file_probe(NULL, &end));
    uint8_t b = 0;
    uint32_t written = 7;
    TEST_ASSERT_EQUAL_INT(MEMEXT_FILE_SAVE_OPEN_FAILED, memext_file_save(nodir, NULL, &b, 1, &written));
    TEST_ASSERT_EQUAL_UINT32(0, written);
    g_free(missing);
    g_free(nodir);
}


#ifdef __linux__
/**
 * @brief Plný disk (/dev/full, jen Linux): uložení s hlavičkou i bez ní hlásí chybu zápisu.
 *
 * Krátký obsah zůstane do fclose() ve vyrovnávací paměti CRT, takže samotné fwrite() uspěje.
 */
void test_memext_file_save_disk_full(void)
{
    st_MEMEXT_MZF_HEADER hdr;
    memset(&hdr, 0, sizeof(hdr));
    const uint8_t data[40] = { 0 };
    TEST_ASSERT_EQUAL_INT(MEMEXT_FILE_SAVE_IO_ERROR, memext_file_save("/dev/full", NULL, data, sizeof(data), NULL));
    TEST_ASSERT_EQUAL_INT(MEMEXT_FILE_SAVE_IO_ERROR, memext_file_save("/dev/full", &hdr, data, sizeof(data), NULL));
}
#endif


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_memext_file_mzf_header_init);
    RUN_TEST(test_memext_file_mzf_header_name_sharpmz);
    RUN_TEST(test_memext_file_save_probe_utf8_path);
    RUN_TEST(test_memext_file_missing);
#ifdef __linux__
    RUN_TEST(test_memext_file_save_disk_full);
#endif
    return UNITY_END();
}
