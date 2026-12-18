/*
 * test_open_folder.cpp - testy adresy složky pro správce souborů
 *
 * Testuje: písmena mimo ASCII v adrese file:// (ve Windows napřímo, jinde kódovaná),
 *          zachování kódovaných znaků ASCII a odmítnutí cesty, kterou převést nejde.
 *          Samotné otevření správce souborů se nezkouší.
 *
 * Licence: GPLv3
 */

#include <string.h>
#include <glib.h>

#include "ui-imgui/open_folder.h"

extern "C" {
#include "unity.h"
}

void setUp(void) {}
void tearDown(void) {}

/** @brief Dekóduje kopii adresy a porovná ji s očekáváním. */
static void check_decode(const char *uri, const char *expected)
{
    char *s = g_strdup(uri);
    open_folder_uri_decode_non_ascii(s);
    TEST_ASSERT_EQUAL_STRING(expected, s);
    g_free(s);
}

/* Bajty od 80h se dekódují, kódované znaky ASCII a neplatné sekvence zůstanou. */
static void test_decode_non_ascii(void)
{
    check_decode("file:///C:/Nastaven%C3%AD%20Ji%C5%99%c3%ad", "file:///C:/Nastaven\xC3\xAD%20Ji\xC5\x99\xC3\xAD");
    check_decode("file:///C:/a%23b%25c%20d", "file:///C:/a%23b%25c%20d");
    check_decode("x%", "x%");
    check_decode("x%C", "x%C");
    check_decode("x%G3%7F%80", "x%G3%7F\x80");
    check_decode("", "");
    open_folder_uri_decode_non_ascii(NULL);
}

/* Adresa skutečné cesty: ve Windows písmena napřímo, jinde beze změny proti glib. */
static void test_folder_uri(void)
{
#ifdef G_OS_WIN32
    char *uri = open_folder_uri("C:\\Data\\Nastaven\xC3\xAD #1 100%");
    TEST_ASSERT_EQUAL_STRING("file:///C:/Data/Nastaven\xC3\xAD%20%231%20100%25", uri);
#else
    char *uri = open_folder_uri("/data/Nastaven\xC3\xAD #1 100%");
    TEST_ASSERT_EQUAL_STRING("file:///data/Nastaven%C3%AD%20%231%20100%25", uri);
#endif
    g_free(uri);
}

/* Cestu bez adresy ohlásí jako chybu (správce souborů se nespustí). */
static void test_invalid_path(void)
{
    TEST_ASSERT_NULL(open_folder_uri(NULL));
    TEST_ASSERT_NULL(open_folder_uri("relative/dir"));
    TEST_ASSERT_FALSE(open_folder_in_file_manager(NULL));
    TEST_ASSERT_FALSE(open_folder_in_file_manager("relative/dir"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_decode_non_ascii);
    RUN_TEST(test_folder_uri);
    RUN_TEST(test_invalid_path);
    return UNITY_END();
}
