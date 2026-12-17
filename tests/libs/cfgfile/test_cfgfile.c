/**
 * @file   test_cfgfile.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 2.0.0
 * @brief  Testy knihovny cfgfile (INI konfiguracni system)
 *
 * Testuje hierarchii root/module/element, vsechny typy elementu
 * (KEYWORD, BOOL, TEXT, UNSIGNED, FLOAT), propagate/save cyklus,
 * handler/pointer binding, cfgelement_bind(), INI parsovani a zapis,
 * by_name wrappery, reset, chybove stavy a memory management.
 * Bezpečné ukládání (S38): přerušený zápis i chyba zápisu nechají původní
 * INI celé, běžné uložení v cestě s diakritikou a znaky mimo CP1250
 * nenechá dočasný soubor.
 *
 * Standalone test — cfgfile pouziva baseui_tools_file_open pro I/O,
 * proto se linkuje s TEST_ALL_OBJS.
 *
 * @par Changelog:
 * - 2026-03-14: Proběhla kompletní revize a refaktorizace. Vytvořeny unit testy.
 *
 * @par Licence:
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "mztest.h"
#include "mztest_tmpdir.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <setjmp.h>
#include <stdbool.h>
#include <time.h>
#include <sys/types.h>
#include <utime.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "libs/cfgfile/cfgroot.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgelement.h"
#include "baseui/baseui_tools.h"


/* ========================================================================
 * setUp / tearDown — volany pred/po kazdem testu
 * ======================================================================== */

/** @brief Docasny INI soubor pro testy parsovani a zapisu — cesta se konstruuje za behu */
static char *test_ini_file = NULL;


/**
 * @brief Inicializace pred kazdym testem (Unity setUp)
 */
void setUp ( void ) {
}


/**
 * @brief Uklid po kazdem testu — smaze docasny INI soubor
 */
void tearDown ( void ) {
    /* Po kazdem testu smazeme docasny INI soubor */
    if ( test_ini_file != NULL ) {
        /* Pouzijeme locale konverzi pro spravne smazani na vsech platformach */
        char *locale_path = baseui_tools_file_name_locale_from_utf8 ( test_ini_file );
        if ( locale_path != NULL ) {
            remove ( locale_path );
            baseui_tools_mem_free ( locale_path );
        };
    };
}


/* ========================================================================
 * Pomocne funkce
 * ======================================================================== */

/**
 * @brief Vytvori testovaci INI soubor s danym obsahem
 * @param content Textovy obsah INI souboru
 */
static void create_test_ini ( const char *content ) {
    FILE *fp = baseui_tools_file_open ( test_ini_file, "w" );
    TEST_ASSERT_NOT_NULL_MESSAGE ( fp, "Nelze vytvorit testovaci INI soubor" );
    fputs ( content, fp );
    fclose ( fp );
}


/**
 * @brief Otevre docasny INI soubor pro zapis (save)
 *
 * Nutne pred volanim cfgelement_save mimo cfgroot_save.
 *
 * @param r Ukazatel na cfgroot strukturu
 */
static void open_ini_for_save ( st_CFGROOT *r ) {
    r->ini_fp = baseui_tools_file_open ( test_ini_file, "w" );
    TEST_ASSERT_NOT_NULL_MESSAGE ( r->ini_fp, "Nelze otevrit docasny INI soubor pro save" );
}


/**
 * @brief Zavre docasny INI soubor po zapisu
 * @param r Ukazatel na cfgroot strukturu
 */
static void close_ini_after_save ( st_CFGROOT *r ) {
    if ( r->ini_fp != NULL ) {
        fclose ( r->ini_fp );
        r->ini_fp = NULL;
    };
}


/* ========================================================================
 * SMOKE TESTY — zakladni operace
 * ======================================================================== */

/** @brief Testuje vytvoreni a destrukci prazdneho cfgroot */
void test_root_new_destroy ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    TEST_ASSERT_NOT_NULL ( r );
    TEST_ASSERT_EQUAL_STRING ( test_ini_file, r->filename );
    TEST_ASSERT_EQUAL_INT ( 0, r->modules_count );
    TEST_ASSERT_NULL ( r->modules );
    cfgroot_destroy ( r );
}


/** @brief Testuje registraci modulu, duplicitni registraci a case-insensitive vyhledani */
void test_module_register_and_find ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );

    st_CFGMODULE *m1 = cfgroot_register_new_module ( r, "MODULE_A" );
    TEST_ASSERT_NOT_NULL ( m1 );
    TEST_ASSERT_EQUAL_INT ( 1, r->modules_count );

    st_CFGMODULE *m2 = cfgroot_register_new_module ( r, "MODULE_B" );
    TEST_ASSERT_NOT_NULL ( m2 );
    TEST_ASSERT_EQUAL_INT ( 2, r->modules_count );

    /* Duplicitni registrace — musi vratit NULL */
    st_CFGMODULE *m_dup = cfgroot_register_new_module ( r, "MODULE_A" );
    TEST_ASSERT_NULL ( m_dup );
    TEST_ASSERT_EQUAL_INT ( 2, r->modules_count );

    /* Vyhledani (case-insensitive) */
    TEST_ASSERT_EQUAL_PTR ( m1, cfgroot_get_module_by_name ( r, "module_a" ) );
    TEST_ASSERT_EQUAL_PTR ( m2, cfgroot_get_module_by_name ( r, "MODULE_B" ) );
    TEST_ASSERT_NULL ( cfgroot_get_module_by_name ( r, "NEEXISTUJE" ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje registraci elementu, duplicitni registraci a case-insensitive vyhledani */
void test_element_register_and_find ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    st_CFGELEMENT *e_bool = cfgmodule_register_new_element ( m, "flag", CFGENTYPE_BOOL, 1 );
    TEST_ASSERT_NOT_NULL ( e_bool );

    st_CFGELEMENT *e_text = cfgmodule_register_new_element ( m, "name", CFGENTYPE_TEXT, "default" );
    TEST_ASSERT_NOT_NULL ( e_text );

    /* Duplicitni registrace — NULL */
    st_CFGELEMENT *e_dup = cfgmodule_register_new_element ( m, "flag", CFGENTYPE_BOOL, 0 );
    TEST_ASSERT_NULL ( e_dup );

    /* Vyhledani (case-insensitive) */
    TEST_ASSERT_EQUAL_PTR ( e_bool, cfgmodule_get_element_by_name ( m, "FLAG" ) );
    TEST_ASSERT_EQUAL_PTR ( e_text, cfgmodule_get_element_by_name ( m, "name" ) );
    TEST_ASSERT_NULL ( cfgmodule_get_element_by_name ( m, "NEEXISTUJE" ) );

    cfgroot_destroy ( r );
}


/* ========================================================================
 * TESTY TYPU — BOOL
 * ======================================================================== */

/** @brief Testuje BOOL element — vychozi hodnota, nastaveni, normalizace na 0/1, reset */
void test_element_bool ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "enabled", CFGENTYPE_BOOL, 1 );
    TEST_ASSERT_NOT_NULL ( e );

    /* Vychozi hodnota */
    TEST_ASSERT_EQUAL_INT ( 1, cfgelement_get_bool_value ( e ) );
    TEST_ASSERT_EQUAL_INT ( 1, cfgelement_get_bool_default_value ( e ) );

    /* Nastaveni hodnoty */
    cfgelement_set_bool_value ( e, 0 );
    TEST_ASSERT_EQUAL_INT ( 0, cfgelement_get_bool_value ( e ) );
    TEST_ASSERT_EQUAL_INT ( 1, cfgelement_get_bool_default_value ( e ) );

    /* Normalizace na 0/1 — nenulova hodnota se musi prevest na 1 */
    cfgelement_set_bool_value ( e, 42 );
    TEST_ASSERT_EQUAL_INT ( 1, cfgelement_get_bool_value ( e ) );

    /* Reset na default */
    cfgelement_reset ( e );
    TEST_ASSERT_EQUAL_INT ( 1, cfgelement_get_bool_value ( e ) );

    cfgroot_destroy ( r );
}


/* ========================================================================
 * TESTY TYPU — TEXT
 * ======================================================================== */

/** @brief Testuje TEXT element — vychozi hodnota, nastaveni, reset */
void test_element_text ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "path", CFGENTYPE_TEXT, "/default/path" );
    TEST_ASSERT_NOT_NULL ( e );

    TEST_ASSERT_EQUAL_STRING ( "/default/path", cfgelement_get_text_value ( e ) );
    TEST_ASSERT_EQUAL_STRING ( "/default/path", cfgelement_get_text_default_value ( e ) );

    cfgelement_set_text_value ( e, "/new/path" );
    TEST_ASSERT_EQUAL_STRING ( "/new/path", cfgelement_get_text_value ( e ) );
    TEST_ASSERT_EQUAL_STRING ( "/default/path", cfgelement_get_text_default_value ( e ) );

    cfgelement_reset ( e );
    TEST_ASSERT_EQUAL_STRING ( "/default/path", cfgelement_get_text_value ( e ) );

    cfgroot_destroy ( r );
}


/* ========================================================================
 * TESTY TYPU — UNSIGNED
 * ======================================================================== */

/** @brief Testuje UNSIGNED element — vychozi hodnota, nastaveni, min/max validace, reset */
void test_element_unsigned ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "value", CFGENTYPE_UNSIGNED, 0x42, 0, 0xFF );
    TEST_ASSERT_NOT_NULL ( e );

    TEST_ASSERT_EQUAL_UINT ( 0x42, cfgelement_get_unsigned_value ( e ) );
    TEST_ASSERT_EQUAL_UINT ( 0x42, cfgelement_get_unsigned_default_value ( e ) );

    cfgelement_set_unsigned_value ( e, 0xAB );
    TEST_ASSERT_EQUAL_UINT ( 0xAB, cfgelement_get_unsigned_value ( e ) );

    /* Min/max validace */
    TEST_ASSERT_EQUAL_INT ( 0, cfgelement_property_test_unsigned_value ( e->ppu, 0x00 ) );
    TEST_ASSERT_EQUAL_INT ( 0, cfgelement_property_test_unsigned_value ( e->ppu, 0xFF ) );
    TEST_ASSERT_EQUAL_INT ( -1, cfgelement_property_test_unsigned_value ( e->ppu, 0x100 ) );

    cfgelement_reset ( e );
    TEST_ASSERT_EQUAL_UINT ( 0x42, cfgelement_get_unsigned_value ( e ) );

    cfgroot_destroy ( r );
}


/* ========================================================================
 * TESTY TYPU — KEYWORD
 * ======================================================================== */

/** @brief Testuje KEYWORD element — vychozi hodnota, nastaveni, vyhledani keyword->hodnota, reset */
void test_element_keyword ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "mode", CFGENTYPE_KEYWORD, 0,
        0, "normal",
        1, "turbo",
        2, "slow",
        -1 );
    TEST_ASSERT_NOT_NULL ( e );

    TEST_ASSERT_EQUAL_INT ( 0, cfgelement_get_keyword_value ( e ) );
    TEST_ASSERT_EQUAL_STRING ( "normal", cfgelement_get_keyword_by_value ( e ) );

    cfgelement_set_keyword_value ( e, 1 );
    TEST_ASSERT_EQUAL_INT ( 1, cfgelement_get_keyword_value ( e ) );
    TEST_ASSERT_EQUAL_STRING ( "turbo", cfgelement_get_keyword_by_value ( e ) );

    /* Vyhledani keyword -> hodnota (case-insensitive) */
    TEST_ASSERT_EQUAL_INT ( 2, cfgelement_property_get_value_by_keyword ( e->pkw, "SLOW" ) );
    TEST_ASSERT_EQUAL_INT ( -1, cfgelement_property_get_value_by_keyword ( e->pkw, "neexistuje" ) );

    cfgelement_reset ( e );
    TEST_ASSERT_EQUAL_INT ( 0, cfgelement_get_keyword_value ( e ) );

    cfgroot_destroy ( r );
}


/* ========================================================================
 * TESTY TYPU — FLOAT (novy typ)
 * ======================================================================== */

/** @brief Testuje FLOAT element — vychozi hodnota, nastaveni, min/max validace, reset */
void test_element_float ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "volume", CFGENTYPE_FLOAT, 0.5, 0.0, 1.0 );
    TEST_ASSERT_NOT_NULL ( e );

    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.5f, cfgelement_get_float_value ( e ) );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.5f, cfgelement_get_float_default_value ( e ) );

    cfgelement_set_float_value ( e, 0.75f );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.75f, cfgelement_get_float_value ( e ) );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.5f, cfgelement_get_float_default_value ( e ) );

    /* Min/max validace */
    TEST_ASSERT_EQUAL_INT ( 0, cfgelement_property_test_float_value ( e->ppf, 0.0f ) );
    TEST_ASSERT_EQUAL_INT ( 0, cfgelement_property_test_float_value ( e->ppf, 1.0f ) );
    TEST_ASSERT_EQUAL_INT ( -1, cfgelement_property_test_float_value ( e->ppf, -0.1f ) );
    TEST_ASSERT_EQUAL_INT ( -1, cfgelement_property_test_float_value ( e->ppf, 1.1f ) );

    cfgelement_reset ( e );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.5f, cfgelement_get_float_value ( e ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje presnost FLOAT elementu — male a velke hodnoty */
void test_element_float_precision ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    /* Test s malou hodnotou */
    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "gain", CFGENTYPE_FLOAT, 0.001, 0.0, 100.0 );
    TEST_ASSERT_FLOAT_WITHIN ( 0.0001f, 0.001f, cfgelement_get_float_value ( e ) );

    /* Test s velkou hodnotou */
    cfgelement_set_float_value ( e, 99.999f );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 99.999f, cfgelement_get_float_value ( e ) );

    cfgroot_destroy ( r );
}


/* ========================================================================
 * TESTY BIND — sjednocena vazba na promennou
 * ======================================================================== */

/** @brief Testuje bind BOOL elementu — propagate a save smer */
void test_bind_bool ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "flag", CFGENTYPE_BOOL, 1 );

    int app_var = 0;
    cfgelement_bind ( e, &app_var );

    /* Propagate: element -> aplikace */
    cfgmodule_propagate ( m );
    TEST_ASSERT_EQUAL_INT ( 1, app_var );

    /* Zmena v aplikaci a save: aplikace -> element */
    app_var = 0;
    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_INT ( 0, cfgelement_get_bool_value ( e ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje bind UNSIGNED elementu — propagate a save smer */
void test_bind_unsigned ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "addr", CFGENTYPE_UNSIGNED, 0xFF, 0, 0xFFFF );

    unsigned app_var = 0;
    cfgelement_bind ( e, &app_var );

    cfgmodule_propagate ( m );
    TEST_ASSERT_EQUAL_UINT ( 0xFF, app_var );

    app_var = 0x1234;
    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_UINT ( 0x1234, cfgelement_get_unsigned_value ( e ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje bind FLOAT elementu — propagate a save smer */
void test_bind_float ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "vol", CFGENTYPE_FLOAT, 0.5, 0.0, 1.0 );

    float app_var = 0.0f;
    cfgelement_bind ( e, &app_var );

    cfgmodule_propagate ( m );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.5f, app_var );

    app_var = 0.8f;
    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.8f, cfgelement_get_float_value ( e ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje bind TEXT elementu — propagate a save smer */
void test_bind_text ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "path", CFGENTYPE_TEXT, "/default" );

    char *app_var = NULL;
    cfgelement_bind ( e, &app_var );

    cfgmodule_propagate ( m );
    TEST_ASSERT_NOT_NULL ( app_var );
    TEST_ASSERT_EQUAL_STRING ( "/default", app_var );
    free ( app_var );
    app_var = NULL;

    /* Save smer: aplikace -> element */
    app_var = strdup ( "/changed" );
    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_STRING ( "/changed", cfgelement_get_text_value ( e ) );
    free ( app_var );

    cfgroot_destroy ( r );
}


/** @brief Testuje bind KEYWORD elementu — propagate a save smer */
void test_bind_keyword ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "mode", CFGENTYPE_KEYWORD, 0,
        0, "off",
        1, "on",
        -1 );

    int app_var = -1;
    cfgelement_bind ( e, &app_var );

    cfgmodule_propagate ( m );
    TEST_ASSERT_EQUAL_INT ( 0, app_var );

    app_var = 1;
    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_INT ( 1, cfgelement_get_keyword_value ( e ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje cfgelement_bind_separate jen se save ukazatelem (bez propagate handleru) */
void test_bind_separate_save_only ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "val", CFGENTYPE_UNSIGNED, 10, 0, 100 );

    unsigned save_var = 42;
    cfgelement_bind_separate ( e, NULL, &save_var );

    /* Propagate nema handler — promenna se nezmeni */
    unsigned before = save_var;
    cfgmodule_propagate ( m );
    TEST_ASSERT_EQUAL_UINT ( before, save_var );

    /* Save: z promenne do elementu */
    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_UINT ( 42, cfgelement_get_unsigned_value ( e ) );

    cfgroot_destroy ( r );
}


/* ========================================================================
 * TESTY BY_NAME WRAPPERY
 * ======================================================================== */

/** @brief Testuje by_name wrappery pro vsechny typy — aktualni a vychozi hodnoty */
void test_by_name_wrappers ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    cfgmodule_register_new_element ( m, "b", CFGENTYPE_BOOL, 1 );
    cfgmodule_register_new_element ( m, "t", CFGENTYPE_TEXT, "hello" );
    cfgmodule_register_new_element ( m, "u", CFGENTYPE_UNSIGNED, 0xAB, 0, 0xFF );
    cfgmodule_register_new_element ( m, "k", CFGENTYPE_KEYWORD, 2,
        1, "one",
        2, "two",
        3, "three",
        -1 );
    cfgmodule_register_new_element ( m, "f", CFGENTYPE_FLOAT, 3.14, 0.0, 100.0 );

    /* Aktualni hodnoty pres by_name */
    TEST_ASSERT_EQUAL_INT ( 1, cfgmodule_get_element_bool_value_by_name ( m, "b" ) );
    TEST_ASSERT_EQUAL_STRING ( "hello", cfgmodule_get_element_text_value_by_name ( m, "t" ) );
    TEST_ASSERT_EQUAL_UINT ( 0xAB, cfgmodule_get_element_unsigned_value_by_name ( m, "u" ) );
    TEST_ASSERT_EQUAL_INT ( 2, cfgmodule_get_element_keyword_value_by_name ( m, "k" ) );
    TEST_ASSERT_FLOAT_WITHIN ( 0.01f, 3.14f, cfgmodule_get_element_float_value_by_name ( m, "f" ) );

    /* Vychozi hodnoty pres by_name */
    TEST_ASSERT_EQUAL_INT ( 1, cfgmodule_get_element_bool_default_value_by_name ( m, "b" ) );
    TEST_ASSERT_EQUAL_STRING ( "hello", cfgmodule_get_element_text_default_value_by_name ( m, "t" ) );
    TEST_ASSERT_EQUAL_UINT ( 0xAB, cfgmodule_get_element_unsigned_default_value_by_name ( m, "u" ) );
    TEST_ASSERT_EQUAL_INT ( 2, cfgmodule_get_element_keyword_default_value_by_name ( m, "k" ) );
    TEST_ASSERT_FLOAT_WITHIN ( 0.01f, 3.14f, cfgmodule_get_element_float_default_value_by_name ( m, "f" ) );

    /* Keyword by value/default */
    TEST_ASSERT_EQUAL_STRING ( "two", cfgmodule_get_element_keyword_by_value_by_name ( m, "k" ) );
    TEST_ASSERT_EQUAL_STRING ( "two", cfgmodule_get_element_keyword_by_default_value_by_name ( m, "k" ) );

    cfgroot_destroy ( r );
}


/* ========================================================================
 * TESTY INI PARSE/SAVE — roundtrip
 * ======================================================================== */

/** @brief Testuje parsovani BOOL hodnoty z INI souboru */
void test_ini_parse_bool ( void ) {
    create_test_ini (
        "[TEST]\n"
        "enabled = 0\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    cfgmodule_register_new_element ( m, "enabled", CFGENTYPE_BOOL, 1 );

    int ret = cfgmodule_parse ( m );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, ret );
    TEST_ASSERT_EQUAL_INT ( 0, cfgmodule_get_element_bool_value_by_name ( m, "enabled" ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje parsovani TEXT hodnoty z INI souboru */
void test_ini_parse_text ( void ) {
    create_test_ini (
        "[PATHS]\n"
        "datadir = /usr/share/mz800\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "PATHS" );
    cfgmodule_register_new_element ( m, "datadir", CFGENTYPE_TEXT, "" );

    int ret = cfgmodule_parse ( m );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, ret );
    TEST_ASSERT_EQUAL_STRING ( "/usr/share/mz800", cfgmodule_get_element_text_value_by_name ( m, "datadir" ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje parsovani UNSIGNED hodnoty v hex formatu (0xFF) z INI souboru */
void test_ini_parse_unsigned_hex ( void ) {
    create_test_ini (
        "[TEST]\n"
        "addr = 0xFF\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    cfgmodule_register_new_element ( m, "addr", CFGENTYPE_UNSIGNED, 0, 0, 0xFFFF );

    int ret = cfgmodule_parse ( m );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, ret );
    TEST_ASSERT_EQUAL_UINT ( 0xFF, cfgmodule_get_element_unsigned_value_by_name ( m, "addr" ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje parsovani UNSIGNED hodnoty v hash formatu (#A0) z INI souboru */
void test_ini_parse_unsigned_hash ( void ) {
    create_test_ini (
        "[TEST]\n"
        "color = #A0\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    cfgmodule_register_new_element ( m, "color", CFGENTYPE_UNSIGNED, 0, 0, 0xFF );

    int ret = cfgmodule_parse ( m );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, ret );
    TEST_ASSERT_EQUAL_UINT ( 0xA0, cfgmodule_get_element_unsigned_value_by_name ( m, "color" ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje parsovani KEYWORD hodnoty z INI souboru */
void test_ini_parse_keyword ( void ) {
    create_test_ini (
        "[DISPLAY]\n"
        "mode = turbo\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "DISPLAY" );
    cfgmodule_register_new_element ( m, "mode", CFGENTYPE_KEYWORD, 0,
        0, "normal",
        1, "turbo",
        -1 );

    int ret = cfgmodule_parse ( m );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, ret );
    TEST_ASSERT_EQUAL_INT ( 1, cfgmodule_get_element_keyword_value_by_name ( m, "mode" ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje parsovani FLOAT hodnoty z INI souboru */
void test_ini_parse_float ( void ) {
    create_test_ini (
        "[AUDIO]\n"
        "volume = 0.75\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "AUDIO" );
    cfgmodule_register_new_element ( m, "volume", CFGENTYPE_FLOAT, 0.5, 0.0, 1.0 );

    int ret = cfgmodule_parse ( m );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, ret );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.75f, cfgmodule_get_element_float_value_by_name ( m, "volume" ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje parsovani FLOAT hodnoty ve vedecke notaci (1e-3) z INI souboru */
void test_ini_parse_float_scientific ( void ) {
    create_test_ini (
        "[TEST]\n"
        "small = 1e-3\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    cfgmodule_register_new_element ( m, "small", CFGENTYPE_FLOAT, 0.0, 0.0, 1.0 );

    int ret = cfgmodule_parse ( m );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, ret );
    TEST_ASSERT_FLOAT_WITHIN ( 0.0001f, 0.001f, cfgmodule_get_element_float_value_by_name ( m, "small" ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje parsovani z neexistujiciho INI souboru — hodnoty zustanou na vychozich */
void test_ini_parse_nonexistent_file ( void ) {
    char *nonexistent = g_build_filename ( g_get_tmp_dir (), "neexistujici_soubor_cfgfile_test.ini", NULL );
    st_CFGROOT *r = cfgroot_new ( nonexistent );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    cfgmodule_register_new_element ( m, "val", CFGENTYPE_BOOL, 1 );

    int ret = cfgmodule_parse ( m );
    TEST_ASSERT_EQUAL_INT ( EXIT_FAILURE, ret );

    /* Hodnota zustane na vychozi */
    TEST_ASSERT_EQUAL_INT ( 1, cfgmodule_get_element_bool_value_by_name ( m, "val" ) );

    cfgroot_destroy ( r );
    g_free ( nonexistent );
}


/** @brief Testuje case-insensitive parsovani nazvu modulu v INI souboru */
void test_ini_parse_module_case_insensitive ( void ) {
    create_test_ini (
        "[test]\n"
        "val = 0\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    cfgmodule_register_new_element ( m, "val", CFGENTYPE_BOOL, 1 );

    int ret = cfgmodule_parse ( m );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, ret );
    TEST_ASSERT_EQUAL_INT ( 0, cfgmodule_get_element_bool_value_by_name ( m, "val" ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje parsovani vice modulu z jednoho INI souboru */
void test_ini_parse_multiple_modules ( void ) {
    create_test_ini (
        "[MODULE_A]\n"
        "x = 1\n"
        "\n"
        "[MODULE_B]\n"
        "y = 0\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *ma = cfgroot_register_new_module ( r, "MODULE_A" );
    cfgmodule_register_new_element ( ma, "x", CFGENTYPE_BOOL, 0 );

    st_CFGMODULE *mb = cfgroot_register_new_module ( r, "MODULE_B" );
    cfgmodule_register_new_element ( mb, "y", CFGENTYPE_BOOL, 1 );

    cfgmodule_parse ( ma );
    cfgmodule_parse ( mb );

    TEST_ASSERT_EQUAL_INT ( 1, cfgmodule_get_element_bool_value_by_name ( ma, "x" ) );
    TEST_ASSERT_EQUAL_INT ( 0, cfgmodule_get_element_bool_value_by_name ( mb, "y" ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje parsovani UNSIGNED hodnoty mimo povoleny rozsah — pouzije se default */
void test_ini_parse_unsigned_out_of_range ( void ) {
    create_test_ini (
        "[TEST]\n"
        "val = 0xFF\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    /* Rozsah 0-100 — 0xFF je mimo */
    cfgmodule_register_new_element ( m, "val", CFGENTYPE_UNSIGNED, 0x42, 0, 100 );

    cfgmodule_parse ( m );

    /* Hodnota zustane na default, protoze INI hodnota je mimo rozsah */
    TEST_ASSERT_EQUAL_UINT ( 0x42, cfgmodule_get_element_unsigned_value_by_name ( m, "val" ) );

    cfgroot_destroy ( r );
}


/** @brief Testuje parsovani FLOAT hodnoty mimo povoleny rozsah — pouzije se default */
void test_ini_parse_float_out_of_range ( void ) {
    create_test_ini (
        "[TEST]\n"
        "vol = 1.5\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    cfgmodule_register_new_element ( m, "vol", CFGENTYPE_FLOAT, 0.5, 0.0, 1.0 );

    cfgmodule_parse ( m );

    /* Hodnota zustane na default, protoze 1.5 je mimo rozsah */
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.5f, cfgmodule_get_element_float_value_by_name ( m, "vol" ) );

    cfgroot_destroy ( r );
}


/** @brief Největší počet varování, která si test_warning_cb() zapamatuje. */
#define TEST_WARNINGS_MAX 16
/** @brief Varování přijatá test_warning_cb() v pořadí, jak přišla. */
static char s_test_warnings [ TEST_WARNINGS_MAX ][ 1024 ];
/** @brief Počet přijatých varování (i těch nad TEST_WARNINGS_MAX). */
static int s_test_warnings_count = 0;

/**
 * @brief Příjemce varování knihovny (cfgmodule_set_warning_handler()): uloží text do s_test_warnings.
 * @param message Text varování. @param data Nepoužito.
 */
static void test_warning_cb ( const char *message, void *data ) {
    (void) data;
    if ( s_test_warnings_count < TEST_WARNINGS_MAX ) {
        snprintf ( s_test_warnings [ s_test_warnings_count ], sizeof ( s_test_warnings [ 0 ] ), "%s", message );
    };
    s_test_warnings_count++;
}

/**
 * @brief Najde přijaté varování, které se týká klíče.
 * @param key Text "[SEKCE] klíč = '".
 * @return Text varování, nebo "" (žádné takové).
 */
static const char* test_warning_for ( const char *key ) {
    for ( int i = 0; i < s_test_warnings_count && i < TEST_WARNINGS_MAX; i++ ) {
        if ( strstr ( s_test_warnings [ i ], key ) ) return s_test_warnings [ i ];
    };
    return "";
}

/**
 * @brief Odmítnutá číselná hodnota z INI se ohlásí varováním, jednou na klíč, a element si nechá výchozí hodnotu.
 *
 * Past formátu: čísla se čtou vždy šestnáctkově, takže ručně psané
 * "tempo_bpm = 150" je 0x150 = 336, mimo mez 40 až 300, a hodnota se dřív
 * zahodila beze slova. Varování nese sekci, klíč, text hodnoty, jak byla
 * přečtena, meze a výchozí hodnotu. Ohlásí se i text, který není celý
 * šestnáctkové číslo (dřív se z něj vzala číslice od konce, nebo nula),
 * číslo s více než 8 číslicemi, FLOAT mimo meze nebo nečitelný a BOOL
 * jiný než 0 a 1. Platná hodnota (i bez prefixu) varování nedá.
 */
void test_ini_parse_rejected_value_warns ( void ) {
    create_test_ini (
        "[TEST]\n"
        "tempo_bpm = 150\n"
        "ok_plain = 64\n"
        "ok_prefix = 0x40\n"
        "junk = 12 bpm\n"
        "junk_head = zz12\n"
        "empty =\n"
        "long = 0x123456789\n"
        "vol = 1.5\n"
        "vol_text = loud\n"
        "flag = yes\n"
        "flag_ok = 1\n"
    );

    s_test_warnings_count = 0;
    cfgmodule_set_warning_handler ( test_warning_cb, NULL );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    cfgmodule_register_new_element ( m, "tempo_bpm", CFGENTYPE_UNSIGNED, 120, 40, 300 );
    cfgmodule_register_new_element ( m, "ok_plain", CFGENTYPE_UNSIGNED, 1, 0, 300 );
    cfgmodule_register_new_element ( m, "ok_prefix", CFGENTYPE_UNSIGNED, 1, 0, 300 );
    cfgmodule_register_new_element ( m, "junk", CFGENTYPE_UNSIGNED, 7, 0, 300 );
    cfgmodule_register_new_element ( m, "junk_head", CFGENTYPE_UNSIGNED, 7, 0, 300 );
    cfgmodule_register_new_element ( m, "empty", CFGENTYPE_UNSIGNED, 7, 0, 300 );
    cfgmodule_register_new_element ( m, "long", CFGENTYPE_UNSIGNED, 7, 0, 0xFFFFFFFF );
    cfgmodule_register_new_element ( m, "vol", CFGENTYPE_FLOAT, 0.5, 0.0, 1.0 );
    cfgmodule_register_new_element ( m, "vol_text", CFGENTYPE_FLOAT, 0.5, 0.0, 1.0 );
    cfgmodule_register_new_element ( m, "flag", CFGENTYPE_BOOL, 1 );
    cfgmodule_register_new_element ( m, "flag_ok", CFGENTYPE_BOOL, 0 );

    int ret = cfgmodule_parse ( m );
    cfgmodule_set_warning_handler ( NULL, NULL );

    unsigned tempo = cfgmodule_get_element_unsigned_value_by_name ( m, "tempo_bpm" );
    unsigned ok_plain = cfgmodule_get_element_unsigned_value_by_name ( m, "ok_plain" );
    unsigned ok_prefix = cfgmodule_get_element_unsigned_value_by_name ( m, "ok_prefix" );
    unsigned junk = cfgmodule_get_element_unsigned_value_by_name ( m, "junk" );
    unsigned junk_head = cfgmodule_get_element_unsigned_value_by_name ( m, "junk_head" );
    unsigned empty = cfgmodule_get_element_unsigned_value_by_name ( m, "empty" );
    unsigned longv = cfgmodule_get_element_unsigned_value_by_name ( m, "long" );
    float vol = cfgmodule_get_element_float_value_by_name ( m, "vol" );
    float vol_text = cfgmodule_get_element_float_value_by_name ( m, "vol_text" );
    int flag = cfgmodule_get_element_bool_value_by_name ( m, "flag" );
    int flag_ok = cfgmodule_get_element_bool_value_by_name ( m, "flag_ok" );
    cfgroot_destroy ( r );

    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, ret );

    /* hodnoty: odmítnuté nechávají výchozí, platné se načtou šestnáctkově */
    TEST_ASSERT_EQUAL_UINT ( 120, tempo );
    TEST_ASSERT_EQUAL_UINT ( 0x64, ok_plain );
    TEST_ASSERT_EQUAL_UINT ( 0x40, ok_prefix );
    TEST_ASSERT_EQUAL_UINT_MESSAGE ( 7, junk, "a value with other characters keeps the default" );
    TEST_ASSERT_EQUAL_UINT_MESSAGE ( 7, junk_head, "a value with other characters before the digits keeps the default" );
    TEST_ASSERT_EQUAL_UINT_MESSAGE ( 7, empty, "an empty value keeps the default" );
    TEST_ASSERT_EQUAL_UINT_MESSAGE ( 7, longv, "a number with more than 8 digits keeps the default" );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.5f, vol );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.5f, vol_text );
    TEST_ASSERT_EQUAL_INT ( 1, flag );
    TEST_ASSERT_EQUAL_INT ( 1, flag_ok );

    /* varování: jedno na odmítnutý klíč, žádné pro platné */
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 8, s_test_warnings_count, "one warning for each rejected key" );
    const char *w = test_warning_for ( "[TEST] tempo_bpm = '150'" );
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( w, "WARNING: config file '" ), w );
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( w, test_ini_file ), w );
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( w, "read as hexadecimal 0x150 (336)" ), w );
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( w, "out of the range 0x28 to 0x12c (40 to 300)" ), w );
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( w, "the default value 0x78 (120) is used" ), w );
    TEST_ASSERT_NOT_NULL ( strstr ( test_warning_for ( "[TEST] junk = '12 bpm'" ), "not a hexadecimal number" ) );
    TEST_ASSERT_NOT_NULL ( strstr ( test_warning_for ( "[TEST] junk_head = 'zz12'" ), "not a hexadecimal number" ) );
    TEST_ASSERT_NOT_NULL ( strstr ( test_warning_for ( "[TEST] empty = ''" ), "not a hexadecimal number" ) );
    TEST_ASSERT_NOT_NULL ( strstr ( test_warning_for ( "[TEST] long = '0x123456789'" ), "more than 8 digits" ) );
    TEST_ASSERT_NOT_NULL ( strstr ( test_warning_for ( "[TEST] vol = '1.5'" ), "read as 1.5, which is out of the range 0 to 1; the default value 0.5 is used" ) );
    TEST_ASSERT_NOT_NULL ( strstr ( test_warning_for ( "[TEST] vol_text = 'loud'" ), "not a number; the default value 0.5 is used" ) );
    TEST_ASSERT_NOT_NULL ( strstr ( test_warning_for ( "[TEST] flag = 'yes'" ), "expected 0 or 1; the default value 1 is used" ) );
    TEST_ASSERT_EQUAL_STRING ( "", test_warning_for ( "ok_plain" ) );
    TEST_ASSERT_EQUAL_STRING ( "", test_warning_for ( "ok_prefix" ) );
    TEST_ASSERT_EQUAL_STRING ( "", test_warning_for ( "flag_ok" ) );
}


/**
 * @brief Klíč, který modul neregistruje, se při čtení tiše přeskočí a při uložení ze souboru zmizí.
 *
 * Vzor: starší INI se zrušeným klíčem "[AUDIO] mute" (ztlumení se už
 * neukládá). Čtení skončí úspěchem, klíče před neznámým klíčem i za ním
 * se načtou a cfgroot_save() zapíše jen registrované prvky.
 */
void test_ini_parse_unknown_key_ignored ( void ) {
    create_test_ini (
        "[AUDIO]\n"
        "volume_master = 0x80000000\n"
        "mute = 1\n"
        "output_filter = 0\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "AUDIO" );
    cfgmodule_register_new_element ( m, "volume_master", CFGENTYPE_UNSIGNED, 0xFFFFFFFF, 0, 0xFFFFFFFF );
    cfgmodule_register_new_element ( m, "output_filter", CFGENTYPE_BOOL, 1 );

    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, cfgmodule_parse ( m ) );
    TEST_ASSERT_NULL ( cfgmodule_get_element_by_name ( m, "mute" ) );
    TEST_ASSERT_EQUAL_UINT ( 0x80000000, cfgmodule_get_element_unsigned_value_by_name ( m, "volume_master" ) );
    TEST_ASSERT_EQUAL_INT ( 0, cfgmodule_get_element_bool_value_by_name ( m, "output_filter" ) );

    cfgroot_save ( r );
    cfgroot_destroy ( r );

    gchar *saved = NULL;
    TEST_ASSERT_TRUE ( g_file_get_contents ( test_ini_file, &saved, NULL, NULL ) );
    TEST_ASSERT_NULL_MESSAGE ( strstr ( saved, "mute" ), "an unregistered key is not written back" );
    TEST_ASSERT_NOT_NULL ( strstr ( saved, "volume_master" ) );
    g_free ( saved );
}


/**
 * @brief Obsahuje uložený soubor celý řádek (konec řádku LF i CRLF)?
 * @param saved Obsah souboru. @param line Řádek bez konce řádku.
 * @return true = řádek začíná na začátku souboru nebo po konci řádku a končí koncem řádku.
 */
static bool test_saved_has_line ( const char *saved, const char *line ) {
    const size_t n = strlen ( line );
    for ( const char *p = strstr ( saved, line ); p; p = strstr ( p + 1, line ) ) {
        const bool starts = ( p == saved ) || ( p[ -1 ] == '\n' );
        if ( starts && ( p[ n ] == '\r' || p[ n ] == '\n' || p[ n ] == 0 ) ) return true;
    };
    return false;
}

/**
 * @brief Prvky BOOL vázané na proměnné typu bool (cfgelement_bind_bool()) se uloží jako 0 a 1 a čtení nezmění sousední bajty.
 *
 * Vzor vady (S20): struktura { bool auto_save; bool auto_load; } vázaná
 * přes cfgelement_bind() se ukládala jako int, tedy "auto_save = 257"
 * (0x0101 z obou polí), a při čtení se 4 B zápisem přepsala i sousední
 * pole. Struktura v testu má za třemi bool strážní bajty 0xA5.
 */
void test_bind_bool_variable ( void ) {
    struct {
        bool a;
        bool b;
        bool c;
        unsigned char guard [ 5 ];
    } v;
    memset ( &v, 0xA5, sizeof ( v ) );
    v.a = true;
    v.b = false;
    v.c = true;

    st_CFGROOT *r1 = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m1 = cfgroot_register_new_module ( r1, "BOOLS" );
    cfgelement_bind_bool ( cfgmodule_register_new_element ( m1, "a", CFGENTYPE_BOOL, 0 ), &v.a );
    cfgelement_bind_bool ( cfgmodule_register_new_element ( m1, "b", CFGENTYPE_BOOL, 1 ), &v.b );
    cfgelement_bind_bool ( cfgmodule_register_new_element ( m1, "c", CFGENTYPE_BOOL, 0 ), &v.c );
    cfgroot_save ( r1 );
    cfgroot_destroy ( r1 );

    gchar *saved = NULL;
    TEST_ASSERT_TRUE ( g_file_get_contents ( test_ini_file, &saved, NULL, NULL ) );
    TEST_ASSERT_TRUE_MESSAGE ( test_saved_has_line ( saved, "a = 1" ), saved );
    TEST_ASSERT_TRUE_MESSAGE ( test_saved_has_line ( saved, "b = 0" ), saved );
    TEST_ASSERT_TRUE_MESSAGE ( test_saved_has_line ( saved, "c = 1" ), saved );
    g_free ( saved );

    /* čtení do jiných hodnot: jen tři bool, stráže beze změny, žádné varování */
    v.a = false;
    v.b = true;
    v.c = false;
    s_test_warnings_count = 0;
    cfgmodule_set_warning_handler ( test_warning_cb, NULL );
    st_CFGROOT *r2 = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m2 = cfgroot_register_new_module ( r2, "BOOLS" );
    cfgelement_bind_bool ( cfgmodule_register_new_element ( m2, "a", CFGENTYPE_BOOL, 0 ), &v.a );
    cfgelement_bind_bool ( cfgmodule_register_new_element ( m2, "b", CFGENTYPE_BOOL, 1 ), &v.b );
    cfgelement_bind_bool ( cfgmodule_register_new_element ( m2, "c", CFGENTYPE_BOOL, 0 ), &v.c );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, cfgmodule_parse ( m2 ) );
    cfgmodule_propagate ( m2 );
    cfgmodule_set_warning_handler ( NULL, NULL );
    TEST_ASSERT_EQUAL_INT ( 0, s_test_warnings_count );
    TEST_ASSERT_TRUE ( v.a );
    TEST_ASSERT_FALSE ( v.b );
    TEST_ASSERT_TRUE ( v.c );
    for ( unsigned i = 0; i < sizeof ( v.guard ); i++ ) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE ( 0xA5, v.guard [ i ], "a byte after the bool variables is unchanged" );
    };

    /* připnutí hodnoty pracuje s bool jako 0/1 */
    st_CFGELEMENT *eb = cfgmodule_get_element_by_name ( m2, "b" );
    v.b = true;
    cfgelement_pin_save_value ( eb, 0 );
    TEST_ASSERT_TRUE ( eb->save_pin_active );
    TEST_ASSERT_EQUAL_UINT ( 1, eb->save_pin_runtime );
    cfgroot_save ( r2 );
    cfgroot_destroy ( r2 );
    TEST_ASSERT_TRUE ( g_file_get_contents ( test_ini_file, &saved, NULL, NULL ) );
    TEST_ASSERT_TRUE_MESSAGE ( test_saved_has_line ( saved, "b = 0" ), saved );
    g_free ( saved );
}


/* ========================================================================
 * TESTY SAVE/LOAD ROUNDTRIP
 * ======================================================================== */

/** @brief Testuje kompletni save/load roundtrip — ulozeni a zpetne nacteni vsech typu */
void test_ini_save_load_roundtrip ( void ) {
    /* Faze 1: vytvoreni a ulozeni */
    st_CFGROOT *r1 = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m1 = cfgroot_register_new_module ( r1, "SETTINGS" );

    cfgmodule_register_new_element ( m1, "enabled", CFGENTYPE_BOOL, 0 );
    cfgmodule_register_new_element ( m1, "path", CFGENTYPE_TEXT, "" );
    cfgmodule_register_new_element ( m1, "color", CFGENTYPE_UNSIGNED, 0, 0, 0xFFFF );
    cfgmodule_register_new_element ( m1, "speed", CFGENTYPE_KEYWORD, 0,
        0, "normal",
        1, "fast",
        -1 );
    cfgmodule_register_new_element ( m1, "volume", CFGENTYPE_FLOAT, 0.0, 0.0, 1.0 );

    /* Nastavime netrivialni hodnoty */
    st_CFGELEMENT *e;
    e = cfgmodule_get_element_by_name ( m1, "enabled" );
    cfgelement_set_bool_value ( e, 1 );
    e = cfgmodule_get_element_by_name ( m1, "path" );
    cfgelement_set_text_value ( e, "/home/test/data" );
    e = cfgmodule_get_element_by_name ( m1, "color" );
    cfgelement_set_unsigned_value ( e, 0xABCD );
    e = cfgmodule_get_element_by_name ( m1, "speed" );
    cfgelement_set_keyword_value ( e, 1 );
    e = cfgmodule_get_element_by_name ( m1, "volume" );
    cfgelement_set_float_value ( e, 0.75f );

    cfgroot_save ( r1 );
    cfgroot_destroy ( r1 );

    /* Faze 2: nacteni a overeni */
    st_CFGROOT *r2 = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m2 = cfgroot_register_new_module ( r2, "SETTINGS" );

    cfgmodule_register_new_element ( m2, "enabled", CFGENTYPE_BOOL, 0 );
    cfgmodule_register_new_element ( m2, "path", CFGENTYPE_TEXT, "" );
    cfgmodule_register_new_element ( m2, "color", CFGENTYPE_UNSIGNED, 0, 0, 0xFFFF );
    cfgmodule_register_new_element ( m2, "speed", CFGENTYPE_KEYWORD, 0,
        0, "normal",
        1, "fast",
        -1 );
    cfgmodule_register_new_element ( m2, "volume", CFGENTYPE_FLOAT, 0.0, 0.0, 1.0 );

    int ret = cfgmodule_parse ( m2 );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, ret );

    TEST_ASSERT_EQUAL_INT ( 1, cfgmodule_get_element_bool_value_by_name ( m2, "enabled" ) );
    TEST_ASSERT_EQUAL_STRING ( "/home/test/data", cfgmodule_get_element_text_value_by_name ( m2, "path" ) );
    TEST_ASSERT_EQUAL_UINT ( 0xABCD, cfgmodule_get_element_unsigned_value_by_name ( m2, "color" ) );
    TEST_ASSERT_EQUAL_INT ( 1, cfgmodule_get_element_keyword_value_by_name ( m2, "speed" ) );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.75f, cfgmodule_get_element_float_value_by_name ( m2, "volume" ) );

    cfgroot_destroy ( r2 );
}


/* ========================================================================
 * TESTY PROPAGATE CALLBACK
 * ======================================================================== */

/** @brief Pocitadlo volani propagate callbacku pro regresni test */
static int g_propagate_cb_called = 0;

/** @brief Data prijata propagate callbackem pro regresni test */
static void *g_propagate_cb_received_data = NULL;

/**
 * @brief Testovaci propagate callback — zaznamenava volani a prijata data
 * @param m Ukazatel na modul (nepouzito)
 * @param data Uzivatelska data predana callbacku
 */
static void test_propagate_cb ( void *m, void *data ) {
    (void) m;
    g_propagate_cb_called = 1;
    g_propagate_cb_received_data = data;
}

/** @brief Testuje regresni bug #1 — propagate_cb musi dostat propagate_data, ne save_data */
void test_module_propagate_cb_data ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    int propagate_data = 42;
    int save_data = 99;

    cfgmodule_set_propagate_cb ( m, test_propagate_cb, &propagate_data );
    cfgmodule_set_save_cb ( m, NULL, &save_data );

    g_propagate_cb_called = 0;
    g_propagate_cb_received_data = NULL;

    cfgmodule_propagate ( m );

    TEST_ASSERT_EQUAL_INT ( 1, g_propagate_cb_called );
    /* Musi dostat propagate_data, NE save_data */
    TEST_ASSERT_EQUAL_PTR ( &propagate_data, g_propagate_cb_received_data );

    cfgroot_destroy ( r );
}


/* ========================================================================
 * TESTY PROPAGATE/SAVE S HANDLERY
 * ======================================================================== */

/** @brief Testuje propagate a save pres set_handlers (stary zpusob vazby) */
void test_handler_propagate_and_save ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "val", CFGENTYPE_UNSIGNED, 0x42, 0, 0xFF );

    unsigned app_var = 0;
    cfgelement_set_handlers ( e, &app_var, &app_var );

    /* Propagate */
    cfgelement_propagate ( e );
    TEST_ASSERT_EQUAL_UINT ( 0x42, app_var );

    /* Save */
    app_var = 0xAB;
    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_UINT ( 0xAB, cfgelement_get_unsigned_value ( e ) );

    cfgroot_destroy ( r );
}


/**
 * @brief Připnutá INI hodnota: save zapisuje hodnotu před přepsáním,
 *        dokud proměnná drží hodnotu jen pro běh.
 */
void test_pin_save_value_keeps_ini ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "conn", CFGENTYPE_BOOL, 1 );

    int app_var = 1;
    cfgelement_set_handlers ( e, &app_var, &app_var );

    /* Snapshot přepíše proměnnou jen pro běh. */
    app_var = 0;
    cfgelement_pin_save_value ( e, 1 );

    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_INT ( 1, cfgelement_get_bool_value ( e ) );
    TEST_ASSERT_EQUAL_INT ( 0, app_var );

    cfgroot_destroy ( r );
}


/** @brief Změna proměnné po připnutí (uživatel v menu) se do INI uloží. */
void test_pin_save_value_user_change_wins ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "size", CFGENTYPE_UNSIGNED, 1, 0, 10 );

    unsigned app_var = 1;
    cfgelement_set_handlers ( e, &app_var, &app_var );

    app_var = 5;                        /* snapshot */
    cfgelement_pin_save_value ( e, 1 );
    app_var = 7;                        /* uživatel */

    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_UINT ( 7, cfgelement_get_unsigned_value ( e ) );

    /* Připnutí je zrušené: návrat na 5 se už uloží. */
    app_var = 5;
    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_UINT ( 5, cfgelement_get_unsigned_value ( e ) );

    cfgroot_destroy ( r );
}


/**
 * @brief Změna a návrat na hodnotu ze snapshotu se uloží, když aplikace po změně
 *        zavolá cfgroot_refresh_save_pins(); nezměněný prvek zůstane připnutý.
 */
void test_pin_save_value_refresh_after_change ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "conn", CFGENTYPE_BOOL, 0 );
    st_CFGELEMENT *other = cfgmodule_register_new_element ( m, "other", CFGENTYPE_BOOL, 0 );

    int app_var = 1, other_var = 1;     /* snapshot, v INI je 0 */
    cfgelement_set_handlers ( e, &app_var, &app_var );
    cfgelement_set_handlers ( other, &other_var, &other_var );
    cfgelement_pin_save_value ( e, 0 );
    cfgelement_pin_save_value ( other, 0 );

    cfgroot_refresh_save_pins ( r, CFGOWNER_ALL );
    TEST_ASSERT_EQUAL_INT ( 1, e->save_pin_active );

    app_var = 0;                        /* uživatel odpojil */
    cfgroot_refresh_save_pins ( r, CFGOWNER_UI );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, e->save_pin_active, "element of another owner is not touched" );
    cfgroot_refresh_save_pins ( r, CFGOWNER_CORE );
    app_var = 1;                        /* a znovu připojil */
    cfgroot_refresh_save_pins ( r, CFGOWNER_CORE );

    open_ini_for_save ( r );
    cfgelement_save ( e );
    cfgelement_save ( other );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_INT ( 1, cfgelement_get_bool_value ( e ) );
    TEST_ASSERT_EQUAL_INT ( 0, cfgelement_get_bool_value ( other ) );

    cfgroot_destroy ( r );
}


/** @brief Druhý snapshot po prvním zachová původní INI hodnotu. */
void test_pin_save_value_repeated_keeps_original ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );
    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "type", CFGENTYPE_KEYWORD, 0,
                                                        0, "A", 1, "B", 2, "C", -1 );

    int app_var = 0;
    cfgelement_set_handlers ( e, &app_var, &app_var );

    app_var = 1;                        /* snapshot 1 */
    cfgelement_pin_save_value ( e, 0 );
    int before = app_var;
    app_var = 2;                        /* snapshot 2 */
    cfgelement_pin_save_value ( e, ( unsigned ) before );

    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_INT ( 0, cfgelement_get_keyword_value ( e ) );

    /* Snapshot se stejnou hodnotou jako INI připnutí zruší. */
    before = app_var;
    app_var = 0;
    cfgelement_pin_save_value ( e, ( unsigned ) before );
    TEST_ASSERT_EQUAL_INT ( 0, e->save_pin_active );

    cfgroot_destroy ( r );
}


/** @brief Testuje propagate a save pres set_pointers pro TEXT element */
void test_pointer_propagate_and_save ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "dir", CFGENTYPE_TEXT, "/default" );

    char *app_var = NULL;
    cfgelement_set_pointers ( e, &app_var, &app_var );

    /* Propagate */
    cfgelement_propagate ( e );
    TEST_ASSERT_NOT_NULL ( app_var );
    TEST_ASSERT_EQUAL_STRING ( "/default", app_var );
    free ( app_var );

    /* Save */
    app_var = strdup ( "/custom" );
    open_ini_for_save ( r );
    cfgelement_save ( e );
    close_ini_after_save ( r );
    TEST_ASSERT_EQUAL_STRING ( "/custom", cfgelement_get_text_value ( e ) );
    free ( app_var );

    cfgroot_destroy ( r );
}


/* ========================================================================
 * TEST CFGROOT RESET
 * ======================================================================== */

/** @brief Testuje cfgroot_reset — vsechny elementy se vrati na vychozi hodnoty */
void test_root_reset ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_register_new_module ( r, "TEST" );

    st_CFGELEMENT *eb = cfgmodule_register_new_element ( m, "flag", CFGENTYPE_BOOL, 1 );
    st_CFGELEMENT *eu = cfgmodule_register_new_element ( m, "addr", CFGENTYPE_UNSIGNED, 0x10, 0, 0xFF );
    st_CFGELEMENT *ef = cfgmodule_register_new_element ( m, "vol", CFGENTYPE_FLOAT, 0.5, 0.0, 1.0 );

    cfgelement_set_bool_value ( eb, 0 );
    cfgelement_set_unsigned_value ( eu, 0xFF );
    cfgelement_set_float_value ( ef, 1.0f );

    cfgroot_reset ( r );

    TEST_ASSERT_EQUAL_INT ( 1, cfgelement_get_bool_value ( eb ) );
    TEST_ASSERT_EQUAL_UINT ( 0x10, cfgelement_get_unsigned_value ( eu ) );
    TEST_ASSERT_FLOAT_WITHIN ( 0.001f, 0.5f, cfgelement_get_float_value ( ef ) );

    cfgroot_destroy ( r );
}


/* ========================================================================
 * TEST DESTROY — spravne uvolneni pameti (nesmí crashnout)
 * ======================================================================== */

/** @brief Testuje destrukci slozite hierarchie — pokryva fix memory leaku (bug #3, #4, #5) */
void test_destroy_complex ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );

    st_CFGMODULE *m1 = cfgroot_register_new_module ( r, "MOD1" );
    cfgmodule_register_new_element ( m1, "a", CFGENTYPE_BOOL, 0 );
    cfgmodule_register_new_element ( m1, "b", CFGENTYPE_TEXT, "text" );
    cfgmodule_register_new_element ( m1, "c", CFGENTYPE_UNSIGNED, 0, 0, 100 );
    cfgmodule_register_new_element ( m1, "d", CFGENTYPE_KEYWORD, 0,
        0, "zero",
        1, "one",
        -1 );
    cfgmodule_register_new_element ( m1, "e", CFGENTYPE_FLOAT, 0.0, -100.0, 100.0 );

    st_CFGMODULE *m2 = cfgroot_register_new_module ( r, "MOD2" );
    cfgmodule_register_new_element ( m2, "x", CFGENTYPE_TEXT, "world" );
    cfgmodule_register_new_element ( m2, "y", CFGENTYPE_FLOAT, 1.0, 0.0, 10.0 );

    /* Musi probhnout bez crashe — pokryva fix memory leaku (bug #3, #4, #5) */
    cfgroot_destroy ( r );
}


/** @brief Testuje destrukci NULL ukazatele — nesmi crashnout */
void test_destroy_null ( void ) {
    /* Destrukce NULL nesmí crashnout */
    cfgroot_destroy ( NULL );
}


/* ========================================================================
 * TESTY BEZPEČNÉHO UKLÁDÁNÍ (dočasný soubor a přejmenování)
 * ======================================================================== */

/** @brief Obsah INI před přerušeným uložením (musí zůstat beze změny). */
static const char *const SAFE_SAVE_ORIGINAL =
    "\n[ALPHA]\nvalue = 0x11\n\n[BETA]\nvalue = 0x22\n\n[GAMMA]\nvalue = 0x33\n\n";

/** @brief Index modulu, po jehož zápisu háček zasáhne. */
static int g_safe_save_hook_at = -1;

/** @brief Návrat z přerušeného cfgroot_save() (napodobení konce procesu). */
static jmp_buf g_safe_save_jmp;


/** @brief Háček: po modulu g_safe_save_hook_at ohlásí chybu zápisu. */
static int safe_save_hook_error ( st_CFGROOT *r, int module_index, void *data ) {
    (void) r;
    (void) data;
    return ( module_index == g_safe_save_hook_at ) ? 1 : 0;
}


/** @brief Háček: po modulu g_safe_save_hook_at vyskočí ze zápisu (jako konec procesu uprostřed zápisu). */
static int safe_save_hook_abort ( st_CFGROOT *r, int module_index, void *data ) {
    (void) r;
    (void) data;
    if ( module_index == g_safe_save_hook_at ) longjmp ( g_safe_save_jmp, 1 );
    return 0;
}


/**
 * @brief Root se třemi moduly ALPHA, BETA, GAMMA (UNSIGNED value = 0xA1, 0xB2, 0xC3).
 * @param filename Cesta INI (UTF-8); ukazatel si root drží.
 * @return Nový root (uvolnit cfgroot_destroy()).
 */
static st_CFGROOT *safe_save_root ( const char *filename ) {
    static const char *names[] = { "ALPHA", "BETA", "GAMMA" };
    static const unsigned values[] = { 0xA1, 0xB2, 0xC3 };
    st_CFGROOT *r = cfgroot_new ( filename );
    int i;
    for ( i = 0; i < 3; i++ ) {
        st_CFGMODULE *m = cfgroot_register_new_module ( r, (char *) names[i] );
        st_CFGELEMENT *e = cfgmodule_register_new_element ( m, "value", CFGENTYPE_UNSIGNED, 0, 0, 0xFFFF );
        cfgelement_set_unsigned_value ( e, values[i] );
    };
    return r;
}


/**
 * @brief Zapíše soubor s daným obsahem (binárně, bajty beze změny).
 * @param path Cesta (UTF-8). @param content Obsah.
 */
static void safe_save_write_file ( const char *path, const char *content ) {
    GError *err = NULL;
    gboolean ok = g_file_set_contents ( path, content, -1, &err );
    TEST_ASSERT_TRUE_MESSAGE ( ok, err ? err->message : "g_file_set_contents" );
}


/**
 * @brief Přečte celý soubor (binárně).
 * @param path Cesta (UTF-8).
 * @return Obsah (uvolnit g_free()), nebo NULL, když soubor nejde přečíst.
 */
static gchar *safe_save_read_file ( const char *path ) {
    gchar *text = NULL;
    if ( !g_file_get_contents ( path, &text, NULL, NULL ) ) return NULL;
    return text;
}


/**
 * @brief Vypíše jména položek adresáře (seřazená, oddělená ", ").
 * @param dir Adresář (UTF-8).
 * @param[out] count Počet položek.
 * @return Text (uvolnit g_free()).
 */
static gchar *safe_save_list_dir ( const char *dir, int *count ) {
    GDir *d = g_dir_open ( dir, 0, NULL );
    TEST_ASSERT_NOT_NULL ( d );
    GPtrArray *names = g_ptr_array_new_with_free_func ( g_free );
    const gchar *n;
    while ( ( n = g_dir_read_name ( d ) ) != NULL ) g_ptr_array_add ( names, g_strdup ( n ) );
    g_dir_close ( d );
    g_ptr_array_sort ( names, (GCompareFunc) g_strcmp0 );
    *count = (int) names->len;
    g_ptr_array_add ( names, NULL );
    gchar *s = g_strjoinv ( ", ", (gchar **) names->pdata );
    g_ptr_array_free ( names, TRUE );
    return s;
}


/**
 * @brief Založí podadresář s diakritikou a znaky mimo CP1250 v dočasném adresáři testu.
 * @param tmpl Šablona dočasného adresáře (mztest_tmpdir_make()).
 * @return Cesta podadresáře (uvolnit g_free()).
 */
static gchar *safe_save_make_dir ( const char *tmpl ) {
    const char *base = mztest_tmpdir_make ( tmpl );
    TEST_ASSERT_NOT_NULL ( base );
    /* "Příliš žluťoučký" (CP1250) + řečtina a japonština (mimo CP1250) */
    gchar *dir = g_build_filename ( base, "P\xc5\x99\xc3\xadli\xc5\xa1 \xc5\xbelu\xc5\xa5ou\xc4\x8dk\xc3\xbd "
                                          "\xce\x95\xce\xbb\xce\xbb\xce\xb7\xce\xbd\xce\xb9\xce\xba\xce\xac "
                                          "\xe6\x97\xa5\xe6\x9c\xac", NULL );
    TEST_ASSERT_EQUAL_INT ( 0, g_mkdir_with_parents ( dir, 0755 ) );
    return dir;
}


/**
 * @brief Uložení INI přerušené uprostřed zápisu (konec procesu) nechá původní INI celé.
 *
 * Háček vyskočí ze zápisu po druhém modulu (longjmp): nic za tím místem se
 * neprovede, jako když proces uprostřed zápisu skončí. Dřív cfgroot_save()
 * otevřelo cíl "w" (zkrácení na 0 B) a zapisovalo přímo do něj.
 */
void test_save_interrupted_keeps_original ( void ) {
    gchar *dir = safe_save_make_dir ( "cfgroot_abort_XXXXXX" );
    gchar *ini = g_build_filename ( dir, "emu.ini", NULL );
    safe_save_write_file ( ini, SAFE_SAVE_ORIGINAL );

    st_CFGROOT *r = safe_save_root ( ini );
    g_safe_save_hook_at = 1;
    cfgroot_set_save_hook ( safe_save_hook_abort, NULL );
    if ( setjmp ( g_safe_save_jmp ) == 0 ) {
        cfgroot_save ( r );
        cfgroot_set_save_hook ( NULL, NULL );
        TEST_FAIL_MESSAGE ( "the save hook did not interrupt cfgroot_save()" );
    };
    cfgroot_set_save_hook ( NULL, NULL );

    gchar *text = safe_save_read_file ( ini );
    TEST_ASSERT_NOT_NULL ( text );
    TEST_ASSERT_EQUAL_STRING_MESSAGE ( SAFE_SAVE_ORIGINAL, text,
                                       "INI after the save was interrupted (expected the original content)" );
    g_free ( text );

    /* soubor otevřený přerušeným zápisem zavřít (jinak ho nejde smazat) */
    if ( r->ini_fp != NULL ) {
        fclose ( r->ini_fp );
        r->ini_fp = NULL;
    };
    cfgroot_destroy ( r );
    g_free ( ini );
    g_free ( dir );
}


/**
 * @brief Chyba zápisu při uložení INI nechá původní INI a smaže dočasný soubor.
 */
void test_save_write_error_keeps_original ( void ) {
    gchar *dir = safe_save_make_dir ( "cfgroot_error_XXXXXX" );
    gchar *ini = g_build_filename ( dir, "emu.ini", NULL );
    safe_save_write_file ( ini, SAFE_SAVE_ORIGINAL );

    st_CFGROOT *r = safe_save_root ( ini );
    g_safe_save_hook_at = 1;
    cfgroot_set_save_hook ( safe_save_hook_error, NULL );
    cfgroot_save ( r );
    cfgroot_set_save_hook ( NULL, NULL );
    TEST_ASSERT_NULL ( r->ini_fp );

    gchar *text = safe_save_read_file ( ini );
    TEST_ASSERT_NOT_NULL ( text );
    TEST_ASSERT_EQUAL_STRING_MESSAGE ( SAFE_SAVE_ORIGINAL, text,
                                       "INI after a write error (expected the original content)" );
    g_free ( text );

    int count = 0;
    gchar *list = safe_save_list_dir ( dir, &count );
    TEST_ASSERT_EQUAL_STRING_MESSAGE ( "emu.ini", list, "directory after a write error (expected only emu.ini)" );
    TEST_ASSERT_EQUAL_INT ( 1, count );
    g_free ( list );

    cfgroot_destroy ( r );
    g_free ( ini );
    g_free ( dir );
}


/**
 * @brief Běžné uložení v cestě s diakritikou a znaky mimo CP1250: nový i existující INI, žádný dočasný soubor.
 */
void test_save_replaces_utf8_path_no_temp ( void ) {
    gchar *dir = safe_save_make_dir ( "cfgroot_utf8_XXXXXX" );
    gchar *ini = g_build_filename ( dir, "nastaven\xc3\xad \xe6\x97\xa5.ini", NULL );

    /* 1. INI ještě neexistuje */
    st_CFGROOT *r = safe_save_root ( ini );
    cfgroot_save ( r );
    TEST_ASSERT_NULL ( r->ini_fp );
    gchar *first = safe_save_read_file ( ini );
    TEST_ASSERT_NOT_NULL_MESSAGE ( first, "INI not created" );
#ifdef _WIN32
    /* textový režim jako dřívější "w": konce řádků CRLF */
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( first, "[GAMMA]\r\nvalue = 0xc3\r\n" ), first );
#else
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( first, "[GAMMA]\nvalue = 0xc3\n" ), first );
#endif

    /* 2. INI existuje (původní obsah jiný): uložení ho nahradí */
    safe_save_write_file ( ini, SAFE_SAVE_ORIGINAL );
    st_CFGELEMENT *e = cfgmodule_get_element_by_name ( cfgroot_get_module_by_name ( r, "BETA" ), "value" );
    cfgelement_set_unsigned_value ( e, 0x1234 );
    cfgroot_save ( r );
    cfgroot_destroy ( r );

    st_CFGROOT *r2 = safe_save_root ( ini );
    int i;
    for ( i = 0; i < r2->modules_count; i++ ) {
        TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, cfgmodule_parse ( r2->modules[i] ) );
    };
    TEST_ASSERT_EQUAL_UINT ( 0xA1, cfgmodule_get_element_unsigned_value_by_name ( cfgroot_get_module_by_name ( r2, "ALPHA" ), "value" ) );
    TEST_ASSERT_EQUAL_UINT ( 0x1234, cfgmodule_get_element_unsigned_value_by_name ( cfgroot_get_module_by_name ( r2, "BETA" ), "value" ) );
    TEST_ASSERT_EQUAL_UINT ( 0xC3, cfgmodule_get_element_unsigned_value_by_name ( cfgroot_get_module_by_name ( r2, "GAMMA" ), "value" ) );
    cfgroot_destroy ( r2 );

    int count = 0;
    gchar *list = safe_save_list_dir ( dir, &count );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, count, list );
    g_free ( list );

    g_free ( first );
    g_free ( ini );
    g_free ( dir );
}


/**
 * @brief Ověří, že INI má po uložení nový obsah kořene safe_save_root() a v adresáři je jen INI.
 * @param dir Adresář INI. @param ini Cesta INI. @param what Popis případu pro hlášku.
 */
static void safe_save_assert_new_content ( const char *dir, const char *ini, const char *what ) {
    gchar *text = safe_save_read_file ( ini );
    TEST_ASSERT_NOT_NULL_MESSAGE ( text, what );
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( text, "value = 0xa1" ), what );
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( text, "value = 0xb2" ), what );
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( text, "value = 0xc3" ), what );
    TEST_ASSERT_NULL_MESSAGE ( strstr ( text, "0x11" ), what );
    g_free ( text );

    int count = 0;
    gchar *list = safe_save_list_dir ( dir, &count );
    TEST_ASSERT_EQUAL_STRING_MESSAGE ( "emu.ini", list, what );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 1, count, what );
    g_free ( list );
}


/**
 * @brief Náhradní přímý zápis: dočasný soubor nejde vytvořit, INI se přesto uloží.
 *
 * Testovací selhání CFGROOT_SAVE_FAULT_TEMP_CREATE napodobí adresář bez
 * práva založit soubor. INI existující i neexistující; v adresáři nezůstane
 * nic navíc.
 */
void test_save_fallback_when_temp_cannot_be_created ( void ) {
    gchar *dir = safe_save_make_dir ( "cfgroot_fb_create_XXXXXX" );
    gchar *ini = g_build_filename ( dir, "emu.ini", NULL );

    /* 1. INI existuje */
    safe_save_write_file ( ini, SAFE_SAVE_ORIGINAL );
    st_CFGROOT *r = safe_save_root ( ini );
    cfgroot_set_save_fault ( CFGROOT_SAVE_FAULT_TEMP_CREATE );
    cfgroot_save ( r );
    cfgroot_set_save_fault ( CFGROOT_SAVE_FAULT_NONE );
    TEST_ASSERT_NULL ( r->ini_fp );
    safe_save_assert_new_content ( dir, ini, "existing INI, temporary file cannot be created" );

    /* 2. INI neexistuje */
    TEST_ASSERT_EQUAL_INT ( 0, g_remove ( ini ) );
    cfgroot_set_save_fault ( CFGROOT_SAVE_FAULT_TEMP_CREATE );
    cfgroot_save ( r );
    cfgroot_set_save_fault ( CFGROOT_SAVE_FAULT_NONE );
    TEST_ASSERT_NULL ( r->ini_fp );
    safe_save_assert_new_content ( dir, ini, "no INI, temporary file cannot be created" );

    cfgroot_destroy ( r );
    g_free ( ini );
    g_free ( dir );
}


/**
 * @brief Náhradní přímý zápis: dočasný soubor nejde přejmenovat na cíl, INI se přesto uloží.
 *
 * Testovací selhání CFGROOT_SAVE_FAULT_RENAME napodobí cíl, který nejde
 * nahradit. Zapsaný dočasný soubor se musí smazat.
 */
void test_save_fallback_when_rename_fails ( void ) {
    gchar *dir = safe_save_make_dir ( "cfgroot_fb_rename_XXXXXX" );
    gchar *ini = g_build_filename ( dir, "emu.ini", NULL );
    safe_save_write_file ( ini, SAFE_SAVE_ORIGINAL );

    st_CFGROOT *r = safe_save_root ( ini );
    cfgroot_set_save_fault ( CFGROOT_SAVE_FAULT_RENAME );
    cfgroot_save ( r );
    cfgroot_set_save_fault ( CFGROOT_SAVE_FAULT_NONE );
    TEST_ASSERT_NULL ( r->ini_fp );
    safe_save_assert_new_content ( dir, ini, "temporary file cannot be renamed" );

    /* bez selhání uložení funguje dál běžnou cestou */
    st_CFGELEMENT *e = cfgmodule_get_element_by_name ( cfgroot_get_module_by_name ( r, "BETA" ), "value" );
    cfgelement_set_unsigned_value ( e, 0x1234 );
    cfgroot_save ( r );
    gchar *text = safe_save_read_file ( ini );
    TEST_ASSERT_NOT_NULL ( text );
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( text, "value = 0x1234" ), text );
    g_free ( text );

    cfgroot_destroy ( r );
    g_free ( ini );
    g_free ( dir );
}


#ifdef _WIN32
/**
 * @brief Windows: INI otevřené jiným uživatelem souboru nejde nahradit přejmenováním, uloží se přímým zápisem.
 *
 * Soubor otevřený knihovní funkcí fopen() nedovoluje smazání ani
 * nahrazení (sdílení bez FILE_SHARE_DELETE), zápis ale ano: g_rename()
 * selže doopravdy (bez testovacího selhání) a cfgroot_write() zapíše INI
 * přímo do cíle a dočasný soubor smaže.
 */
void test_save_fallback_when_target_is_held_open ( void ) {
    gchar *dir = safe_save_make_dir ( "cfgroot_fb_held_XXXXXX" );
    gchar *ini = g_build_filename ( dir, "emu.ini", NULL );
    safe_save_write_file ( ini, SAFE_SAVE_ORIGINAL );

    FILE *held = g_fopen ( ini, "rb" );
    TEST_ASSERT_NOT_NULL ( held );

    st_CFGROOT *r = safe_save_root ( ini );
    cfgroot_save ( r );
    TEST_ASSERT_NULL ( r->ini_fp );
    fclose ( held );
    safe_save_assert_new_content ( dir, ini, "INI held open by another reader" );

    cfgroot_destroy ( r );
    g_free ( ini );
    g_free ( dir );
}
#endif


/* ========================================================================
 * ÚKLID OPUŠTĚNÝCH DOČASNÝCH SOUBORŮ ULOŽENÍ
 * ======================================================================== */

/**
 * @brief Založí soubor (nebo adresář) v adresáři a posune mu čas změny do minulosti.
 * @param dir Adresář (UTF-8). @param name Jméno položky.
 * @param age_s Stáří v sekundách (záporné = čas změny v budoucnosti).
 * @param is_dir true = založit adresář.
 */
static void stale_make ( const char *dir, const char *name, long age_s, bool is_dir ) {
    gchar *path = g_build_filename ( dir, name, NULL );
    if ( is_dir ) {
        TEST_ASSERT_EQUAL_INT ( 0, g_mkdir ( path, 0755 ) );
    } else {
        safe_save_write_file ( path, "incomplete temporary file\n" );
    };
    struct utimbuf t;
    t.actime = time ( NULL ) - age_s;
    t.modtime = t.actime;
    int rc = g_utime ( path, &t );
    /* adresáři čas změny na Windows nastavit nemusí jít; úklid ho nesmí smazat ani starý, ani čerstvý */
    if ( !is_dir ) TEST_ASSERT_EQUAL_INT_MESSAGE ( 0, rc, name );
    g_free ( path );
}


/**
 * @brief Zjistí, zda položka adresáře existuje.
 * @param dir Adresář (UTF-8). @param name Jméno položky.
 * @return true = existuje.
 */
static bool stale_exists ( const char *dir, const char *name ) {
    gchar *path = g_build_filename ( dir, name, NULL );
    bool e = g_file_test ( path, G_FILE_TEST_EXISTS ) ? true : false;
    g_free ( path );
    return e;
}


/**
 * @brief Úklid smaže jen starý běžný soubor přesného jména "<INI>.tmp-XXXXXX".
 *
 * Zůstat musí: INI, čerstvý dočasný soubor (může patřit jiné běžící
 * instanci), soubor těsně pod mezí, soubor s časem v budoucnosti, jména
 * s jiným počtem znaků, s příponou navíc, s jiným znakem, dočasný soubor
 * jiného INI, adresář přesného jména a cizí soubor. Cesta s diakritikou
 * a znaky mimo CP1250.
 */
void test_stale_temp_files_removed_only_own_old ( void ) {
    gchar *dir = safe_save_make_dir ( "cfgroot_stale_XXXXXX" );
    gchar *ini = g_build_filename ( dir, "nastaven\xc3\xad.ini", NULL );
    safe_save_write_file ( ini, SAFE_SAVE_ORIGINAL );

    const long day = CFGROOT_STALE_TEMP_AGE_S;
    stale_make ( dir, "nastaven\xc3\xad.ini.tmp-OLD001", 3 * day, false );      /* smazat */
    stale_make ( dir, "nastaven\xc3\xad.ini.tmp-old9zZ", day + 60, false );     /* smazat (těsně nad mezí) */
    stale_make ( dir, "nastaven\xc3\xad.ini.tmp-NEW001", 0, false );
    stale_make ( dir, "nastaven\xc3\xad.ini.tmp-EDGE01", day - 600, false );
    stale_make ( dir, "nastaven\xc3\xad.ini.tmp-FUTUR1", -3 * day, false );
    stale_make ( dir, "nastaven\xc3\xad.ini.tmp-OLD01", 3 * day, false );
    stale_make ( dir, "nastaven\xc3\xad.ini.tmp-OLD0001", 3 * day, false );
    stale_make ( dir, "nastaven\xc3\xad.ini.tmp-OLD001.bak", 3 * day, false );
    stale_make ( dir, "nastaven\xc3\xad.ini.tmp-OL_001", 3 * day, false );
    stale_make ( dir, "jiny.ini.tmp-OLD001", 3 * day, false );
    stale_make ( dir, "nastaven\xc3\xad.ini.bak", 3 * day, false );
    stale_make ( dir, "nastaven\xc3\xad.ini.tmp-DIR001", 3 * day, true );

    st_CFGROOT *r = safe_save_root ( ini );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 2, cfgroot_remove_stale_temp_files ( r, CFGROOT_STALE_TEMP_AGE_S ),
                                    "number of removed stale temporary files" );

    int count = 0;
    gchar *list = safe_save_list_dir ( dir, &count );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 11, count, list );
    TEST_ASSERT_FALSE_MESSAGE ( stale_exists ( dir, "nastaven\xc3\xad.ini.tmp-OLD001" ), list );
    TEST_ASSERT_FALSE_MESSAGE ( stale_exists ( dir, "nastaven\xc3\xad.ini.tmp-old9zZ" ), list );
    TEST_ASSERT_TRUE_MESSAGE ( stale_exists ( dir, "nastaven\xc3\xad.ini.tmp-NEW001" ), list );
    TEST_ASSERT_TRUE_MESSAGE ( stale_exists ( dir, "nastaven\xc3\xad.ini.tmp-EDGE01" ), list );
    TEST_ASSERT_TRUE_MESSAGE ( stale_exists ( dir, "nastaven\xc3\xad.ini.tmp-FUTUR1" ), list );
    TEST_ASSERT_TRUE_MESSAGE ( stale_exists ( dir, "nastaven\xc3\xad.ini.tmp-OLD001.bak" ), list );
    TEST_ASSERT_TRUE_MESSAGE ( stale_exists ( dir, "nastaven\xc3\xad.ini.tmp-DIR001" ), list );
    TEST_ASSERT_TRUE_MESSAGE ( stale_exists ( dir, "jiny.ini.tmp-OLD001" ), list );
    g_free ( list );

    /* INI beze změny */
    gchar *text = safe_save_read_file ( ini );
    TEST_ASSERT_EQUAL_STRING ( SAFE_SAVE_ORIGINAL, text );
    g_free ( text );

    /* druhý průchod už nic nemaže; uložení funguje dál a nenechá dočasný soubor */
    TEST_ASSERT_EQUAL_INT ( 0, cfgroot_remove_stale_temp_files ( r, CFGROOT_STALE_TEMP_AGE_S ) );
    cfgroot_save ( r );
    list = safe_save_list_dir ( dir, &count );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 11, count, list );
    g_free ( list );

    /* mez 0: smaže i čerstvý a těsně podmezní soubor přesného jména, čas v budoucnosti a jiná jména ne */
    TEST_ASSERT_EQUAL_INT ( 2, cfgroot_remove_stale_temp_files ( r, 0 ) );
    list = safe_save_list_dir ( dir, &count );
    TEST_ASSERT_EQUAL_INT_MESSAGE ( 9, count, list );
    TEST_ASSERT_TRUE_MESSAGE ( stale_exists ( dir, "nastaven\xc3\xad.ini.tmp-FUTUR1" ), list );
    g_free ( list );

    cfgroot_destroy ( r );
    g_free ( ini );
    g_free ( dir );
}


/**
 * @brief Úklid nad INI v neexistujícím adresáři a nad kořenem bez jména nic neudělá.
 */
void test_stale_temp_files_missing_dir ( void ) {
    const char *base = mztest_tmpdir_make ( "cfgroot_stale_nodir_XXXXXX" );
    TEST_ASSERT_NOT_NULL ( base );
    gchar *ini = g_build_filename ( base, "missing", "emu.ini", NULL );
    st_CFGROOT *r = safe_save_root ( ini );
    TEST_ASSERT_EQUAL_INT ( 0, cfgroot_remove_stale_temp_files ( r, 0 ) );
    cfgroot_destroy ( r );
    g_free ( ini );

    st_CFGROOT *r2 = cfgroot_new ( NULL );
    TEST_ASSERT_EQUAL_INT ( 0, cfgroot_remove_stale_temp_files ( r2, 0 ) );
    cfgroot_destroy ( r2 );
}


/* ========================================================================
 * Vlastníci háčků (jádro / UI), sběr a zápis zvlášť, pozorovatel háčků
 * ======================================================================== */

/** @brief Záznam pozorovatele háčků: text "<druh><vlastník>:<SEKCE>[/<klíč>];" za každý háček. */
static GString *s_owner_log = NULL;

/**
 * @brief Pozorovatel háčků testů vlastníků: připíše háček do s_owner_log.
 * @param kind Druh háčku (P = propagate, S = save, velké písmeno M před ním = háček modulu).
 * @param owner Vlastník (c = jádro, u = UI). @param module_name Sekce.
 * @param element_name Klíč, nebo NULL. @param data Nepoužito.
 */
static void owner_observer ( en_CFGHOOK kind, en_CFGOWNER owner, const char *module_name, const char *element_name, void *data ) {
    (void) data;
    static const char *const kinds[] = { "P", "S", "MP", "MS" };
    g_string_append_printf ( s_owner_log, "%s%c:%s%s%s;", kinds[kind], ( owner == CFGOWNER_UI ) ? 'u' : 'c', module_name,
                             element_name ? "/" : "", element_name ? element_name : "" );
}

/** @brief Počitadlo volání callbacku save modulu v testech vlastníků. */
static int s_owner_modsave_calls = 0;

/** @brief Callback save modulu testů vlastníků: jen počítá volání. */
static void owner_modsave_cb ( void *m, void *data ) {
    (void) m;
    (void) data;
    s_owner_modsave_calls++;
}

/**
 * @brief Smíšená sekce: element i callback modulu dostane vlastníka podle registrace, sběr a přenos se řídí maskou.
 *
 * Vzor [DEBUGGER]: UI sekci založí a zaregistruje svůj klíč, jádro ji
 * najde (cfgroot_open_module()) a přidá své. Sběr vlastníka CFGOWNER_CORE
 * nesmí zavolat háček klíče UI a naopak; zápis (cfgroot_write()) nevolá
 * žádný háček a klíče jádra zapíše před klíče UI.
 */
void test_owner_mixed_module_collect_and_write ( void ) {
    unsigned ui_var = 0;
    unsigned core_var = 0;

    s_owner_log = g_string_new ( NULL );
    s_owner_modsave_calls = 0;
    cfgroot_set_hook_observer ( owner_observer, NULL );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    /* UI zakládá sekci první */
    st_CFGMODULE *m = cfgroot_open_module ( r, "MIXED", CFGOWNER_UI );
    st_CFGELEMENT *eu = cfgmodule_register_new_element ( m, "ui_key", CFGENTYPE_UNSIGNED, 1, 0, 100 );
    cfgelement_set_handlers ( eu, &ui_var, &ui_var );
    cfgmodule_set_save_cb ( m, owner_modsave_cb, NULL );
    /* jádro ji najde a přidá svůj klíč */
    st_CFGMODULE *m2 = cfgroot_open_module ( r, "MIXED", CFGOWNER_CORE );
    TEST_ASSERT_EQUAL_PTR ( m, m2 );
    TEST_ASSERT_EQUAL_INT ( 1, r->modules_count );
    st_CFGELEMENT *ec = cfgmodule_register_new_element ( m, "core_key", CFGENTYPE_UNSIGNED, 2, 0, 100 );
    cfgelement_set_handlers ( ec, &core_var, &core_var );

    TEST_ASSERT_EQUAL_INT ( CFGOWNER_UI, eu->owner );
    TEST_ASSERT_EQUAL_INT ( CFGOWNER_CORE, ec->owner );
    TEST_ASSERT_EQUAL_INT ( CFGOWNER_UI, m->save_cb_owner );

    /* přenos jen jádra: proměnná UI zůstane */
    cfgmodule_propagate_owner ( m, CFGOWNER_CORE );
    TEST_ASSERT_EQUAL_UINT ( 0, ui_var );
    TEST_ASSERT_EQUAL_UINT ( 2, core_var );
    TEST_ASSERT_EQUAL_STRING ( "Pc:MIXED/core_key;", s_owner_log->str );
    g_string_truncate ( s_owner_log, 0 );
    cfgmodule_propagate_owner ( m, CFGOWNER_UI );
    TEST_ASSERT_EQUAL_UINT ( 1, ui_var );
    TEST_ASSERT_EQUAL_STRING ( "Pu:MIXED/ui_key;", s_owner_log->str );
    g_string_truncate ( s_owner_log, 0 );

    /* sběr jádra: háček UI ani callback modulu (patří UI) se nevolá */
    ui_var = 11;
    core_var = 22;
    cfgroot_collect ( r, CFGOWNER_CORE );
    TEST_ASSERT_EQUAL_STRING ( "Sc:MIXED/core_key;", s_owner_log->str );
    TEST_ASSERT_EQUAL_INT ( 0, s_owner_modsave_calls );
    TEST_ASSERT_EQUAL_UINT ( 22, cfgelement_get_unsigned_value ( ec ) );
    TEST_ASSERT_EQUAL_UINT ( 1, cfgelement_get_unsigned_value ( eu ) );
    g_string_truncate ( s_owner_log, 0 );

    /* sběr UI */
    cfgroot_collect ( r, CFGOWNER_UI );
    TEST_ASSERT_EQUAL_STRING ( "MSu:MIXED;Su:MIXED/ui_key;", s_owner_log->str );
    TEST_ASSERT_EQUAL_INT ( 1, s_owner_modsave_calls );
    g_string_truncate ( s_owner_log, 0 );

    /* po sběru se proměnné změní: zápis je už nečte a žádný háček nevolá */
    ui_var = 99;
    core_var = 98;
    /* po sběru se změní i hodnota elementu jádra (úklid jádra mezi sběrem
     * a zápisem): do souboru jde hodnota zachycená sběrem */
    cfgelement_set_unsigned_value ( ec, 77 );
    TEST_ASSERT_NOT_NULL ( ec->collected_text );
    cfgroot_write ( r );
    TEST_ASSERT_EQUAL_STRING ( "", s_owner_log->str );
    TEST_ASSERT_EQUAL_INT ( 1, s_owner_modsave_calls );
    TEST_ASSERT_NULL_MESSAGE ( ec->collected_text, "cfgroot_write() discards the collected values" );

    gchar *saved = NULL;
    TEST_ASSERT_TRUE ( g_file_get_contents ( test_ini_file, &saved, NULL, NULL ) );
    const char *pc = strstr ( saved, "core_key = 0x16" );
    const char *pu = strstr ( saved, "ui_key = 0x0b" );
    TEST_ASSERT_NOT_NULL_MESSAGE ( pc, saved );
    TEST_ASSERT_NOT_NULL_MESSAGE ( pu, saved );
    TEST_ASSERT_TRUE_MESSAGE ( pc < pu, "core keys are written before UI keys of a mixed section" );
    g_free ( saved );

    /* zápis bez sběru: současná hodnota elementu */
    cfgroot_write ( r );
    saved = NULL;
    TEST_ASSERT_TRUE ( g_file_get_contents ( test_ini_file, &saved, NULL, NULL ) );
    TEST_ASSERT_NOT_NULL_MESSAGE ( strstr ( saved, "core_key = 0x4d" ), saved );
    g_free ( saved );

    cfgroot_set_hook_observer ( NULL, NULL );
    cfgroot_destroy ( r );
    g_string_free ( s_owner_log, TRUE );
    s_owner_log = NULL;
}

/**
 * @brief cfgmodule_parse_owner() načte jen klíče vlastníků v masce; cfgmodule_assign_owner() přeznačí celý modul.
 */
void test_owner_parse_and_assign ( void ) {
    create_test_ini (
        "[MIXED]\n"
        "core_key = 0x05\n"
        "ui_key = 0x06\n"
    );

    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *m = cfgroot_open_module ( r, "MIXED", CFGOWNER_UI );
    st_CFGELEMENT *eu = cfgmodule_register_new_element ( m, "ui_key", CFGENTYPE_UNSIGNED, 1, 0, 100 );
    TEST_ASSERT_EQUAL_INT ( CFGOWNER_UI, cfgmodule_set_registration_owner ( m, CFGOWNER_CORE ) );
    st_CFGELEMENT *ec = cfgmodule_register_new_element ( m, "core_key", CFGENTYPE_UNSIGNED, 2, 0, 100 );

    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, cfgmodule_parse_owner ( m, CFGOWNER_UI ) );
    TEST_ASSERT_EQUAL_UINT ( 6, cfgelement_get_unsigned_value ( eu ) );
    TEST_ASSERT_EQUAL_UINT ( 2, cfgelement_get_unsigned_value ( ec ) );
    TEST_ASSERT_NULL_MESSAGE ( r->ini_fp, "parsing must not use the shared file handle of the root" );

    /* hodnotu UI mezitím změní UI; čtení jádra ji nesmí vrátit na hodnotu ze souboru */
    cfgelement_set_unsigned_value ( eu, 7 );
    TEST_ASSERT_EQUAL_INT ( EXIT_SUCCESS, cfgmodule_parse_owner ( m, CFGOWNER_CORE ) );
    TEST_ASSERT_EQUAL_UINT ( 7, cfgelement_get_unsigned_value ( eu ) );
    TEST_ASSERT_EQUAL_UINT ( 5, cfgelement_get_unsigned_value ( ec ) );

    cfgmodule_assign_owner ( m, CFGOWNER_UI );
    TEST_ASSERT_EQUAL_INT ( CFGOWNER_UI, ec->owner );
    TEST_ASSERT_EQUAL_INT ( CFGOWNER_UI, m->reg_owner );
    TEST_ASSERT_EQUAL_INT ( CFGOWNER_UI, m->save_cb_owner );
    TEST_ASSERT_EQUAL_INT ( CFGOWNER_UI, m->propagate_cb_owner );

    cfgroot_destroy ( r );
}

/**
 * @brief cfgroot_move_module_to_end() přesune sekci na konec pořadí zápisu, ostatní pořadí zachová.
 */
void test_owner_move_module_to_end ( void ) {
    st_CFGROOT *r = cfgroot_new ( test_ini_file );
    st_CFGMODULE *a = cfgroot_register_new_module ( r, "A" );
    st_CFGMODULE *b = cfgroot_register_new_module ( r, "B" );
    st_CFGMODULE *c = cfgroot_register_new_module ( r, "C" );
    TEST_ASSERT_EQUAL_INT ( CFGOWNER_CORE, a->reg_owner );

    cfgroot_move_module_to_end ( r, a );
    TEST_ASSERT_EQUAL_PTR ( b, r->modules[0] );
    TEST_ASSERT_EQUAL_PTR ( c, r->modules[1] );
    TEST_ASSERT_EQUAL_PTR ( a, r->modules[2] );
    cfgroot_move_module_to_end ( r, a ); /* už poslední: beze změny */
    TEST_ASSERT_EQUAL_PTR ( a, r->modules[2] );
    cfgroot_move_module_to_end ( r, NULL );
    TEST_ASSERT_EQUAL_INT ( 3, r->modules_count );

    cfgroot_save ( r );
    cfgroot_destroy ( r );

    gchar *saved = NULL;
    TEST_ASSERT_TRUE ( g_file_get_contents ( test_ini_file, &saved, NULL, NULL ) );
    const char *pa = strstr ( saved, "[A]" );
    const char *pb = strstr ( saved, "[B]" );
    const char *pc = strstr ( saved, "[C]" );
    TEST_ASSERT_TRUE_MESSAGE ( pa && pb && pc && ( pb < pc ) && ( pc < pa ), saved );
    g_free ( saved );
}


/* ========================================================================
 * MAIN
 * ======================================================================== */

/**
 * @brief Hlavni funkce testoveho modulu cfgfile
 * @param argc Pocet argumentu prikazove radky
 * @param argv Argumenty prikazove radky
 * @return Navratovy kod Unity (0 = vsechny testy prosly)
 */
int main ( int argc, char *argv[] ) {

    mztest_parse_args ( argc, argv );
    mztest_init ();

    /* Konstrukce cesty k docasnemu INI souboru — platformne nezavisla */
    test_ini_file = g_build_filename ( g_get_tmp_dir (), "test_cfgfile.ini", NULL );

    UNITY_BEGIN();

    /* Smoke */
    RUN_TEST ( test_root_new_destroy );
    RUN_TEST ( test_module_register_and_find );
    RUN_TEST ( test_element_register_and_find );

    /* Typy */
    RUN_TEST ( test_element_bool );
    RUN_TEST ( test_element_text );
    RUN_TEST ( test_element_unsigned );
    RUN_TEST ( test_element_keyword );
    RUN_TEST ( test_element_float );
    RUN_TEST ( test_element_float_precision );

    /* Bind */
    RUN_TEST ( test_bind_bool );
    RUN_TEST ( test_bind_unsigned );
    RUN_TEST ( test_bind_float );
    RUN_TEST ( test_bind_text );
    RUN_TEST ( test_bind_keyword );
    RUN_TEST ( test_bind_separate_save_only );

    /* By_name wrappery */
    RUN_TEST ( test_by_name_wrappers );

    /* INI parsovani */
    RUN_TEST ( test_ini_parse_bool );
    RUN_TEST ( test_ini_parse_text );
    RUN_TEST ( test_ini_parse_unsigned_hex );
    RUN_TEST ( test_ini_parse_unsigned_hash );
    RUN_TEST ( test_ini_parse_keyword );
    RUN_TEST ( test_ini_parse_float );
    RUN_TEST ( test_ini_parse_float_scientific );
    RUN_TEST ( test_ini_parse_nonexistent_file );
    RUN_TEST ( test_ini_parse_module_case_insensitive );
    RUN_TEST ( test_ini_parse_multiple_modules );
    RUN_TEST ( test_ini_parse_unsigned_out_of_range );
    RUN_TEST ( test_ini_parse_float_out_of_range );
    RUN_TEST ( test_ini_parse_rejected_value_warns );
    RUN_TEST ( test_ini_parse_unknown_key_ignored );
    RUN_TEST ( test_bind_bool_variable );

    /* Save/load roundtrip */
    RUN_TEST ( test_ini_save_load_roundtrip );

    /* Regresni testy bugov */
    RUN_TEST ( test_module_propagate_cb_data );

    /* Propagate/save handlery */
    RUN_TEST ( test_handler_propagate_and_save );
    RUN_TEST ( test_pointer_propagate_and_save );
    RUN_TEST ( test_pin_save_value_keeps_ini );
    RUN_TEST ( test_pin_save_value_user_change_wins );
    RUN_TEST ( test_pin_save_value_refresh_after_change );
    RUN_TEST ( test_pin_save_value_repeated_keeps_original );

    /* Reset */
    RUN_TEST ( test_root_reset );

    /* Destroy / memory management */
    RUN_TEST ( test_destroy_complex );
    RUN_TEST ( test_destroy_null );

    /* Bezpečné ukládání (dočasný soubor a přejmenování) */
    RUN_TEST ( test_save_interrupted_keeps_original );
    RUN_TEST ( test_save_write_error_keeps_original );
    RUN_TEST ( test_save_replaces_utf8_path_no_temp );

    /* Náhradní přímý zápis (dočasný soubor nejde vytvořit nebo přejmenovat) */
    RUN_TEST ( test_save_fallback_when_temp_cannot_be_created );
    RUN_TEST ( test_save_fallback_when_rename_fails );
#ifdef _WIN32
    RUN_TEST ( test_save_fallback_when_target_is_held_open );
#endif

    /* Úklid opuštěných dočasných souborů uložení */
    RUN_TEST ( test_stale_temp_files_removed_only_own_old );
    RUN_TEST ( test_stale_temp_files_missing_dir );

    /* Vlastníci háčků, sběr a zápis zvlášť */
    RUN_TEST ( test_owner_mixed_module_collect_and_write );
    RUN_TEST ( test_owner_parse_and_assign );
    RUN_TEST ( test_owner_move_module_to_end );

    int result = UNITY_END();

    g_free ( test_ini_file );
    test_ini_file = NULL;

    return mztest_tmpdir_finish ( result );
}
