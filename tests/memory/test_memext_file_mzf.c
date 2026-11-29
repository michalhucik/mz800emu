/**
 * @file   test_memext_file_mzf.c
 * @brief  Soubor z Save MemExt s hlavičkou MZF přečte knihovna mzf emulátoru (krok S32).
 *
 * Save MemExt s volbou "Add MZF header" (memext_file_mzf_header_init()
 * a memext_file_save(), tytéž funkce volá dialog) zapíše soubor do adresáře
 * s diakritikou. Test ho pak otevře stejně, jako emulátor otevírá soubory
 * MZF (knihovna `src/libs/mzf` nad paměťovým handlerem generic_driver,
 * kterou používá kazeta a přímé spuštění MZF): mzf_file_validate() projde,
 * mzf_read_header() vrátí typ, jméno, velikost, adresu uložení a spuštění
 * zadané v dialogu a mzf_read_body() data paměti.
 *
 * Do kroku S32 (i ve 2.0.7) zapisoval dialog velikost na 11h místo 12h,
 * adresy na 13h a 15h a jméno bez bajtu 0Dh: knihovna mzf by z takového
 * souboru přečetla jiné jméno, velikost a adresy.
 *
 * @par Licence: GPLv3
 */

#include "mztest.h"

#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>

#include "libs/mzf/mzf.h"
#include "libs/mzf/mzf_tools.h"
#include "libs/generic_driver/generic_driver.h"
#include "libs/generic_driver/memory_driver.h"
#include "memext_file.h"

/** @brief Počet bajtů dat testu. */
#define T_BODY 300

/** @brief Dočasný adresář s diakritikou (g_free). */
static char *s_dir;
/** @brief Soubor v něm (g_free). */
static char *s_file;


void setUp(void)
{
    char *name = g_strdup_printf("mz_s32_memext-ř_%u", (unsigned) g_random_int());
    s_dir = g_build_filename(g_get_tmp_dir(), name, NULL);
    g_free(name);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(s_dir, 0755));
    s_file = g_build_filename(s_dir, "obsah-č.mzf", NULL);
}

void tearDown(void)
{
    g_remove(s_file);
    g_rmdir(s_dir);
    g_free(s_file);
    g_free(s_dir);
}


/** @brief Save MemExt s hlavičkou MZF: knihovna mzf soubor přijme a přečte zadané hodnoty. */
void test_memext_save_is_read_as_mzf(void)
{
    uint8_t data[T_BODY];
    for (int i = 0; i < T_BODY; i++) data[i] = (uint8_t) (i * 5 + 7);
    st_MEMEXT_MZF_HEADER hdr;
    memext_file_mzf_header_init(&hdr, 0x01, "MEMEXT S32", T_BODY, 0x2000, 0x2003, "saved by MemExt");
    uint32_t written = 0;
    TEST_ASSERT_EQUAL_INT(MEMEXT_FILE_SAVE_OK, memext_file_save(s_file, &hdr, data, T_BODY, &written));
    TEST_ASSERT_EQUAL_UINT32(T_BODY, written);

    st_HANDLER h;
    memset(&h, 0, sizeof(h));
    TEST_ASSERT_NOT_NULL_MESSAGE(generic_driver_open_memory_from_file(&h, &g_memory_driver_realloc, s_file),
                                 "the saved file was opened");
    const en_MZF_ERROR verr = mzf_file_validate(&h);
    st_MZF_HEADER mzfhdr;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, mzf_read_header(&h, &mzfhdr));
    char name[MZF_FILE_NAME_LENGTH + 1];
    mzf_tools_get_fname(&mzfhdr, name);
    /* výpis před kontrolami: při selhání ukáže, co knihovna ze souboru přečetla */
    printf("mzf_file_validate: %s; type 0x%02X, name '%s', size %u, load 0x%04X, exec 0x%04X\n",
           mzf_error_string(verr), mzfhdr.ftype, name, (unsigned) mzfhdr.fsize, (unsigned) mzfhdr.fstrt,
           (unsigned) mzfhdr.fexec);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MZF_OK, verr, "mzf_file_validate() accepts the file");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x01, mzfhdr.ftype, "file type");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("MEMEXT S32", name, "file name");
    TEST_ASSERT_EQUAL_UINT16_MESSAGE(T_BODY, mzfhdr.fsize, "size");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x2000, mzfhdr.fstrt, "load address");
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(0x2003, mzfhdr.fexec, "exec address");
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE("saved by MemExt", mzfhdr.cmnt, 15, "comment");

    uint8_t body[T_BODY];
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, mzf_read_body(&h, body, mzfhdr.fsize));
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(data, body, T_BODY, "body = saved memory");
    generic_driver_close(&h);
}


/**
 * @brief Jméno s malými písmeny a znakem mimo ASCII: hlavička v Sharp MZ ASCII, čtení vrátí ASCII (krok S33).
 *
 * memext_file_mzf_header_init() převádí jméno mzf_tools_set_fname(), knihovna
 * mzf ho čte mzf_tools_get_fname() (kazeta, CMT hack): malá písmena se vrátí
 * beze změny, "ž" (mimo ASCII) jako mezera. Do kroku S33 byly v hlavičce bajty
 * jména bez převodu (malé "e" jako 65h, "ž" jako dva bajty UTF-8).
 */
void test_memext_save_name_read_back(void)
{
    uint8_t data[4] = {1, 2, 3, 4};
    st_MEMEXT_MZF_HEADER hdr;
    memext_file_mzf_header_init(&hdr, 0x01, "Memext s32 \xc5\xbe", sizeof(data), 0x1200, 0x1200, NULL);
    TEST_ASSERT_EQUAL_INT(MEMEXT_FILE_SAVE_OK, memext_file_save(s_file, &hdr, data, sizeof(data), NULL));

    st_HANDLER h;
    memset(&h, 0, sizeof(h));
    TEST_ASSERT_NOT_NULL(generic_driver_open_memory_from_file(&h, &g_memory_driver_realloc, s_file));
    st_MZF_HEADER mzfhdr;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, mzf_read_header(&h, &mzfhdr));
    char name[MZF_FILE_NAME_LENGTH + 1];
    mzf_tools_get_fname(&mzfhdr, name);
    printf("name bytes:");
    for (int i = 0; i < MZF_FILE_NAME_LENGTH; i++) printf(" %02X", mzfhdr.fname.name[i]);
    printf("; terminator %02X; read back '%s'\n", mzfhdr.fname.terminator, name);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x92, mzfhdr.fname.name[1], "'e' in Sharp MZ ASCII");
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x0D, mzfhdr.fname.terminator, "0Dh at 11h");
    TEST_ASSERT_EQUAL_STRING_MESSAGE("Memext s32  ", name, "name read back by mzf_tools_get_fname()");
    generic_driver_close(&h);
}


int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    memory_driver_init();
    UNITY_BEGIN();
    RUN_TEST(test_memext_save_is_read_as_mzf);
    RUN_TEST(test_memext_save_name_read_back);
    int result = UNITY_END();
    mztest_teardown();
    return result;
}
