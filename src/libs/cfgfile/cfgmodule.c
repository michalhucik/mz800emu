/**
 * @file   cfgmodule.c
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 2.0.0
 * @brief  Implementace konfiguracniho modulu (INI sekce)
 *
 * Obsahuje logiku pro registraci elementu, parsovani INI souboru,
 * propagate/save operace a by_name convenience wrappery.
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

#ifdef WINDOWS
#include<windows.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <unistd.h>
#include <glib/gstdio.h>

#include "cfgmodule.h"
#include "cfgcommon.h"
#include "cfgfile_internal.h"
#include "cfgroot.h"

#include "baseui/baseui.h"


/**
 * @brief Vytvori novy konfiguracni modul
 * @param parent Ukazatel na nadrazeny root
 * @param module_name Nazev modulu (INI sekce)
 * @return Ukazatel na novy modul (nikdy NULL — pri selhani alokace abort)
 */
st_CFGMODULE* cfgcommon_new_module ( struct st_CFGROOT *parent, char *module_name ) {

    st_CFGMODULE *m = malloc ( sizeof ( st_CFGMODULE ) );
    CFGCOMMON_MALLOC_ERROR ( m == NULL );
    memset ( m, 0x00, sizeof ( st_CFGMODULE ) );
    m->parent = parent;
    m->reg_owner = CFGOWNER_CORE;
    m->propagate_cb_owner = CFGOWNER_CORE;
    m->save_cb_owner = CFGOWNER_CORE;

    cfgcommon_set_text ( &m->name, module_name );

    return m;
}


/**
 * @brief Znici konfiguracni modul a uvolni vsechny jeho prostredky
 * @param m Ukazatel na modul k zniceni (bezpecne pro NULL)
 */
void cfgcommon_destroy_module ( st_CFGMODULE *m ) {

    if ( m == NULL ) return;

    int i;
    for ( i = 0; i < m->elements_count; i++ ) {
        st_CFGELEMENT *e = m->elements[i];
        cfgcommon_destroy_element ( e );
    };

    if ( m->elements != NULL ) {
        free ( m->elements );
    };

    if ( m->name != NULL ) {
        free ( m->name );
    };

    free ( m );
}


/**
 * @brief Registruje novy element v modulu
 *
 * Variabilni parametry:
 * - default_value
 * - pro CFGENTYPE_KEYWORD nasleduje seznam hodnot a keywordu, hodnota -1 znaci konec seznamu
 * - pro CFGENTYPE_UNSIGNED nasleduje min a max hodnota
 * - pro CFGENTYPE_FLOAT nasleduje min a max hodnota (double — variadic promotion)
 *
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu (klic v INI)
 * @param type Typ elementu
 * @param ... Variabilni parametry podle typu
 * @return Ukazatel na novy element, nebo NULL pokud jmeno jiz existuje
 */
st_CFGELEMENT* cfgmodule_register_new_element ( st_CFGMODULE *m, char *element_name, en_CFGELEMENTTYPE type, ... ) {

    assert ( m != NULL );

    if ( NULL != cfgmodule_get_element_by_name ( m, element_name ) ) return NULL;

    va_list args;
    va_start ( args, type );

    st_CFGELEMENT *e = cfgcommon_new_element ( m, element_name, type, args );
    va_end ( args );

    if ( NULL == e ) return NULL;

    unsigned elements_count = m->elements_count + 1;

    m->elements = realloc ( m->elements, elements_count * sizeof ( st_CFGELEMENT* ) );
    CFGCOMMON_MALLOC_ERROR ( m->elements == NULL );

    m->elements[ m->elements_count++ ] = e;

    return e;
}


/**
 * @brief Vyhleda element podle jmena (case-insensitive)
 * @param m Ukazatel na modul
 * @param element_name Hledany nazev elementu
 * @return Ukazatel na element, nebo NULL pokud neexistuje
 */
st_CFGELEMENT* cfgmodule_get_element_by_name ( st_CFGMODULE *m, char *element_name ) {

    assert ( m != NULL );

    int i;
    for ( i = 0; i < m->elements_count; i++ ) {
        st_CFGELEMENT *e = m->elements[i];
        if ( 0 == strcasecmp ( e->name, element_name ) ) return e;
    };
    return NULL;
}


/**
 * @brief Resetuje vsechny elementy modulu na vychozi hodnoty
 * @param m Ukazatel na modul
 */
void cfgmodule_reset ( st_CFGMODULE *m ) {

    assert ( m != NULL );

    int i;
    for ( i = 0; i < m->elements_count; i++ ) {
        st_CFGELEMENT *e = m->elements[i];
        cfgelement_reset ( e );
    };
}


/**
 * @brief Registruje callback volany po propagaci vsech elementu modulu
 * @param m Ukazatel na modul
 * @param cbexec Ukazatel na callback funkci
 * @param cbdata Uzivatelska data predana callbacku
 */
void cfgmodule_set_propagate_cb ( st_CFGMODULE *m, cfgmodule_propagate_cb_t cbexec, void *cbdata ) {

    assert ( m != NULL );

    m->propagate_cb.exec = cbexec;
    m->propagate_cb.data = cbdata;
    m->propagate_cb_owner = m->reg_owner;
}


/**
 * @brief Registruje callback volany pred ulozenim vsech elementu modulu
 * @param m Ukazatel na modul
 * @param cbexec Ukazatel na callback funkci
 * @param cbdata Uzivatelska data predana callbacku
 */
void cfgmodule_set_save_cb ( st_CFGMODULE *m, cfgmodule_save_cb_t cbexec, void *cbdata ) {

    assert ( m != NULL );

    m->save_cb.exec = cbexec;
    m->save_cb.data = cbdata;
    m->save_cb_owner = m->reg_owner;
}


/**
 * @brief Nastaví vlastníka pro další registrace v modulu (viz cfgmodule.h)
 * @param m Ukazatel na modul
 * @param owner Nový vlastník registrací
 * @return Předchozí vlastník registrací
 */
en_CFGOWNER cfgmodule_set_registration_owner ( st_CFGMODULE *m, en_CFGOWNER owner ) {

    assert ( m != NULL );
    assert ( ( owner == CFGOWNER_CORE ) || ( owner == CFGOWNER_UI ) );

    en_CFGOWNER previous = m->reg_owner;
    m->reg_owner = owner;
    return previous;
}


/**
 * @brief Přidělí celý modul jednomu vlastníkovi (viz cfgmodule.h)
 * @param m Ukazatel na modul
 * @param owner Vlastník celého modulu
 */
void cfgmodule_assign_owner ( st_CFGMODULE *m, en_CFGOWNER owner ) {

    assert ( m != NULL );
    assert ( ( owner == CFGOWNER_CORE ) || ( owner == CFGOWNER_UI ) );

    m->reg_owner = owner;
    m->propagate_cb_owner = owner;
    m->save_cb_owner = owner;

    int i;
    for ( i = 0; i < m->elements_count; i++ ) {
        m->elements[i]->owner = owner;
    };
}


/*
 * Cteni aktualnich hodnot elementu podle jmena
 */

/**
 * @brief Vrati aktualni unsigned hodnotu elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Aktualni unsigned hodnota
 */
unsigned cfgmodule_get_element_unsigned_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_unsigned_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/**
 * @brief Vrati aktualni textovou hodnotu elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Ukazatel na textovy retezec (vlastneny elementem)
 */
char* cfgmodule_get_element_text_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_text_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/**
 * @brief Vrati aktualni bool hodnotu elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Aktualni hodnota (0 nebo 1)
 */
int cfgmodule_get_element_bool_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_bool_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/**
 * @brief Vrati aktualni keyword hodnotu elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Aktualni ciselna hodnota keyword
 */
int cfgmodule_get_element_keyword_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_keyword_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/**
 * @brief Vrati aktualni float hodnotu elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Aktualni float hodnota
 */
float cfgmodule_get_element_float_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_float_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/*
 * Cteni vychozich hodnot elementu podle jmena
 */

/**
 * @brief Vrati vychozi textovou hodnotu elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Ukazatel na vychozi textovy retezec (vlastneny elementem)
 */
char* cfgmodule_get_element_text_default_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_text_default_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/**
 * @brief Vrati vychozi unsigned hodnotu elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Vychozi unsigned hodnota
 */
unsigned cfgmodule_get_element_unsigned_default_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_unsigned_default_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/**
 * @brief Vrati vychozi bool hodnotu elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Vychozi hodnota (0 nebo 1)
 */
int cfgmodule_get_element_bool_default_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_bool_default_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/**
 * @brief Vrati vychozi keyword hodnotu elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Vychozi ciselna hodnota keyword
 */
int cfgmodule_get_element_keyword_default_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_keyword_default_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/**
 * @brief Vrati vychozi float hodnotu elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Vychozi float hodnota
 */
float cfgmodule_get_element_float_default_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_float_default_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/*
 * KEYWORD: prevod hodnoty na textovy keyword podle jmena elementu
 */

/**
 * @brief Vrati textovy keyword aktualni hodnoty elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Textovy keyword, nebo NULL
 */
char* cfgmodule_get_element_keyword_by_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_keyword_by_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/**
 * @brief Vrati textovy keyword vychozi hodnoty elementu podle jmena
 * @param m Ukazatel na modul
 * @param element_name Nazev elementu
 * @return Textovy keyword, nebo NULL
 */
char* cfgmodule_get_element_keyword_by_default_value_by_name ( st_CFGMODULE *m, char *element_name ) {
    return cfgelement_get_keyword_by_default_value ( cfgmodule_get_element_by_name ( (CFGMOD *) m, element_name ) );
}


/**
 * @brief Prenese hodnoty vsech elementu modulu do aplikace
 * @param m Ukazatel na modul
 */
void cfgmodule_propagate ( st_CFGMODULE *m ) {
    cfgmodule_propagate_owner ( m, CFGOWNER_ALL );
}


/**
 * @brief Přenese do aplikace hodnoty elementů vybraných vlastníků (viz cfgmodule.h)
 * @param m Ukazatel na modul
 * @param owners Maska vlastníků
 */
void cfgmodule_propagate_owner ( st_CFGMODULE *m, unsigned owners ) {

    assert ( m != NULL );

    int i;
    for ( i = 0; i < m->elements_count; i++ ) {
        st_CFGELEMENT *e = m->elements[i];
        if ( 0 == ( (unsigned) e->owner & owners ) ) continue;
        cfgelement_propagate ( e );
    };

    if ( ( NULL != m->propagate_cb.exec ) && ( 0 != ( (unsigned) m->propagate_cb_owner & owners ) ) ) {
        cfgcommon_notify_hook ( CFGHOOK_MODULE_PROPAGATE, m->propagate_cb_owner, m->name, NULL );
        m->propagate_cb.exec ( m, m->propagate_cb.data );
    };
}


/**
 * @brief Ulozi vsechny elementy modulu do INI souboru
 *
 * Sběr všech vlastníků a zápis sekce.
 *
 * @param m Ukazatel na modul
 */
void cfgmodule_save ( st_CFGMODULE *m ) {
    cfgmodule_collect ( m, CFGOWNER_ALL );
    cfgmodule_write ( m );

    /* zachycené texty už nejsou potřeba (další zápis bez sběru by zapsal staré hodnoty) */
    int i;
    for ( i = 0; i < m->elements_count; i++ ) {
        cfgelement_discard_collected ( m->elements[i] );
    };
}


/**
 * @brief Sběr hodnot elementů vybraných vlastníků z aplikace (viz cfgmodule.h)
 * @param m Ukazatel na modul
 * @param owners Maska vlastníků
 */
void cfgmodule_collect ( st_CFGMODULE *m, unsigned owners ) {

    assert ( m != NULL );

    if ( ( NULL != m->save_cb.exec ) && ( 0 != ( (unsigned) m->save_cb_owner & owners ) ) ) {
        cfgcommon_notify_hook ( CFGHOOK_MODULE_SAVE, m->save_cb_owner, m->name, NULL );
        m->save_cb.exec ( m, m->save_cb.data );
    }

    int i;
    for ( i = 0; i < m->elements_count; i++ ) {
        st_CFGELEMENT *e = m->elements[i];
        if ( 0 == ( (unsigned) e->owner & owners ) ) continue;
        cfgelement_collect ( e );
    };
}


/**
 * @brief Zápis sekce modulu z hodnot uložených v elementech (viz cfgmodule.h)
 *
 * Dva průchody: nejdřív elementy jádra, potom elementy UI.
 *
 * @param m Ukazatel na modul
 */
void cfgmodule_write ( st_CFGMODULE *m ) {

    assert ( m != NULL );

    st_CFGROOT *r = m->parent;

    fprintf ( r->ini_fp, "[%s]\n", m->name );

    static const en_CFGOWNER order[] = { CFGOWNER_CORE, CFGOWNER_UI };
    unsigned pass;
    for ( pass = 0; pass < sizeof ( order ) / sizeof ( order[0] ); pass++ ) {
        int i;
        for ( i = 0; i < m->elements_count; i++ ) {
            st_CFGELEMENT *e = m->elements[i];
            if ( e->owner != order[pass] ) continue;
            cfgelement_write ( e );
        };
    };

    fprintf ( r->ini_fp, "\n" );
}


/**
 * @brief Najde prvni tisknutelny znak v retezci
 * @param str Vstupni retezec
 * @param str_length Delka retezce
 * @return Ukazatel na prvni tisknutelny znak
 */
static char* cfgcommon_search_first_char ( char *str, unsigned str_length ) {
    unsigned i;
    for ( i = 0; i < str_length; i++ ) {
        if ( *str > 0x20 ) break;
        str++;
    };
    return str;
}


/**
 * @brief Najde konec slova (prvni netisknutelny znak nebo '=')
 * @param str Vstupni retezec
 * @param str_length Delka retezce
 * @return Ukazatel na prvni znak za koncem slova
 */
static char* cfgcommon_search_word_end ( char *str, unsigned str_length ) {
    unsigned i;
    for ( i = 0; i < str_length; i++ ) {
        if ( ( *str <= 0x20 ) || ( *str == '=' ) ) break;
        str++;
    };
    return str;
}


/** @brief Maximalni delka radku v INI souboru (delsi radky jsou ignorovany) */
#define CFG_MAX_LINE_LENGTH     4096

/** @brief Největší délka jednoho varování o odmítnuté hodnotě (delší text se ořízne). */
#define CFG_WARNING_MAX_LENGTH  1024

/** @brief Největší počet šestnáctkových číslic hodnoty typu UNSIGNED (32 bitů). */
#define CFG_UNSIGNED_MAX_DIGITS 8

/** @brief Zaregistrovaný příjemce varování (cfgmodule_set_warning_handler()); NULL = výpis na stderr. */
static cfgmodule_warning_cb_t s_cfg_warning_cb = NULL;
/** @brief Uživatelská data předávaná příjemci s_cfg_warning_cb. */
static void *s_cfg_warning_data = NULL;


void cfgmodule_set_warning_handler ( cfgmodule_warning_cb_t cb, void *data ) {
    s_cfg_warning_cb = cb;
    s_cfg_warning_data = data;
}


/**
 * @brief Ohlásí hodnotu z INI souboru, kterou čtení odmítlo.
 *
 * Složí jeden řádek "WARNING: config file '<soubor>', [<sekce>] <klíč> =
 * '<text hodnoty>': <důvod>" a předá ho příjemci
 * (cfgmodule_set_warning_handler()), bez něj ho vypíše na stderr (stejná
 * cesta jako ostatní hlášení knihovny). Volá se jednou pro každý řádek
 * souboru s odmítnutou hodnotou, tedy jednou na klíč při načtení modulu.
 *
 * @param m Modul (sekce), ve kterém klíč leží; ne NULL.
 * @param e Element (klíč); ne NULL.
 * @param valtxt Text hodnoty tak, jak je v souboru (bez okolních mezer); ne NULL.
 * @param format Důvod odmítnutí (printf formát, anglicky) a jeho parametry.
 * @note Hodnotu elementu nemění. Delší text než CFG_WARNING_MAX_LENGTH se ořízne.
 */
static void cfgmodule_warn_rejected ( const st_CFGMODULE *m, const st_CFGELEMENT *e, const char *valtxt, const char *format, ... ) {
    char reason [ CFG_WARNING_MAX_LENGTH / 2 ];
    va_list args;
    va_start ( args, format );
    vsnprintf ( reason, sizeof ( reason ), format, args );
    va_end ( args );

    char message [ CFG_WARNING_MAX_LENGTH ];
    snprintf ( message, sizeof ( message ), "WARNING: config file '%s', [%s] %s = '%.200s': %s",
               ( m->parent && m->parent->filename ) ? m->parent->filename : "", m->name, e->name, valtxt, reason );

    if ( s_cfg_warning_cb ) {
        s_cfg_warning_cb ( message, s_cfg_warning_data );
    } else {
        fprintf ( stderr, "%s\n", message );
    };
}


/**
 * @brief Parsuje INI soubor a nastavi hodnoty elementu modulu
 *
 * Cte INI soubor radek po radku, hleda odpovidajici sekci a
 * nastavuje hodnoty elementu podle nalezenych klicu.
 *
 * Hodnota, kterou nejde použít, element nezmění (zůstane mu výchozí
 * hodnota) a ohlásí se jedním varováním na řádek souboru
 * (cfgmodule_set_warning_handler(), bez příjemce stderr):
 *  - UNSIGNED: čte se vždy šestnáctkově, s prefixem 0x, 0X nebo # i bez
 *    něj ("150" je 0x150 = 336). Odmítne se hodnota prázdná, s jiným
 *    znakem než šestnáctkovou číslicí, s více než 8 číslicemi a hodnota
 *    mimo meze elementu.
 *  - FLOAT: odmítne se text, který nezačíná číslem, a hodnota mimo meze.
 *  - BOOL: odmítne se text, který nezačíná znakem 0 nebo 1.
 * Neznámé klíčové slovo typu KEYWORD se nepoužije bez varování, prázdný
 * text typu TEXT také.
 *
 * Cesta INI (`m->parent->filename`) je v UTF-8; existence se zkouší
 * g_access(), otevření baseui_tools_file_open() (g_fopen()), takže INI
 * v adresáři s diakritikou se přečte nezávisle na locale CRT.
 *
 * @param m Ukazatel na modul
 * @return EXIT_SUCCESS pri uspechu, EXIT_FAILURE pri chybe (soubor
 *         neexistuje - bez hlášení; nejde otevřít - baseui_error())
 */
int cfgmodule_parse ( st_CFGMODULE *m ) {
    return cfgmodule_parse_owner ( m, CFGOWNER_ALL );
}


/**
 * @brief Načte z INI souboru hodnoty elementů vybraných vlastníků
 *
 * Chování jako cfgmodule_parse() (tam je popsané čtení a odmítnuté
 * hodnoty); klíč, jehož element patří vlastníkovi mimo masku, se přeskočí
 * beze změny hodnoty a bez varování. Soubor se čte přes místní popisovač
 * (r->ini_fp se nepoužívá), aby čtení jednoho vlákna nesdílelo stav kořene
 * s jiným vláknem.
 *
 * @param m Ukazatel na modul
 * @param owners Maska vlastníků (en_CFGOWNER, CFGOWNER_ALL)
 * @return EXIT_SUCCESS pri uspechu, EXIT_FAILURE pri chybe (soubor
 *         neexistuje - bez hlášení; nejde otevřít - baseui_error())
 */
int cfgmodule_parse_owner ( st_CFGMODULE *m, unsigned owners ) {

    assert ( m != NULL );

    st_CFGROOT *r = m->parent;

    /* Cesta v UTF-8: g_access() nezávisí na locale CRT (access() s UTF-8
     * v locale "C" soubor s diakritikou v cestě "nenajde"). */
    if ( g_access ( r->filename, F_OK ) == -1 ) return EXIT_FAILURE; /* Konfiguracni soubor neexistuje */

    FILE *fp = baseui_tools_file_open ( r->filename, "r" );
    if ( !fp ) {
        baseui_error ( "Can't open file '%s' to read: %s", r->filename, strerror ( errno ) );
        return EXIT_FAILURE;
    };

    char str_line [ CFG_MAX_LINE_LENGTH ];


    int flag_in_my_module = 0;
    int flag_ignore_long_line = 0;
    unsigned found_elements = 0;

    while ( fgets ( str_line, sizeof ( str_line ), fp ) ) {

        unsigned str_length = strlen ( str_line );

        if ( ( str_length == sizeof ( str_line ) - 1 ) && ( str_line [ str_length - 1 ] >= 0x20 ) ) {

            if ( ( flag_ignore_long_line == 0 ) && ( flag_in_my_module == 1 ) ) {
                /* Jsme na zacatku dlouheho radku - zjistime, zda na nem nezacina dalsi modul */

                char *str0 = cfgcommon_search_first_char ( str_line, str_length );
                if ( *str0 == '[' ) break; /* Koncime! zacina tu dalsi modul */
            };
            flag_ignore_long_line = 1;

        } else if ( flag_ignore_long_line == 1 ) {

            flag_ignore_long_line = 0;

        } else {

            while ( ( str_length > 0 ) && ( str_line[ str_length - 1 ] <= 0x20 ) ) {
                str_line[ str_length - 1 ] = 0x00;
                str_length--;
            };

            if ( str_length > 0 ) {
                char *word0 = cfgcommon_search_first_char ( str_line, str_length );

                if ( flag_in_my_module == 0 ) {

                    /* Hledame pozadovany modul */

                    if ( *word0 == '[' ) {
                        word0++;

                        unsigned str_length = strlen ( word0 );
                        if ( ( str_length > 0 ) && ( word0[ str_length - 1 ] == ']' ) ) {
                            word0[ str_length - 1 ] = 0x00;
                            str_length--;

                            if ( 0 == strcasecmp ( word0, m->name ) ) {
                                flag_in_my_module = 1;
                            };
                        };
                    };


                } else {

                    if ( *word0 == '[' ) break; /* Koncime! zacina tu dalsi modul */

                    char *element_name = word0;
                    /* Jiz jsme v pozadovanem modulu - provedeme analyzu celeho radku */
                    char *element_name_end = cfgcommon_search_word_end ( element_name, str_length );
                    int equating_found = 0;

                    char *element_valtxt = element_name_end;
                    if ( *element_name_end == '=' ) {
                        element_valtxt++;
                        equating_found = 1;
                    } else if ( *element_name_end != 0x00 ) {
                        element_valtxt++;
                    };
                    *element_name_end = 0x00;

                    str_length = strlen ( element_valtxt );

                    if ( equating_found != 1 ) {
                        element_valtxt = cfgcommon_search_first_char ( element_valtxt, str_length );
                        if ( *element_valtxt == '=' ) {
                            equating_found = 1;
                            element_valtxt++;
                            str_length = strlen ( element_valtxt );
                        };
                    };

                    /* Ignorujeme radky ve kterych za prvnim slovem nenasleduje '=' */
                    if ( equating_found == 1 ) {
                        element_valtxt = cfgcommon_search_first_char ( element_valtxt, str_length );
                        st_CFGELEMENT *e = cfgmodule_get_element_by_name ( m, element_name );
                        /* klíč cizího vlastníka: jeho hodnotu načte (nebo už načetl) vlastník sám */
                        if ( ( e != NULL ) && ( 0 != ( (unsigned) e->owner & owners ) ) ) {

                            found_elements++;

                            if ( e->type == CFGENTYPE_TEXT ) {

                                if ( strlen ( element_valtxt ) ) {
                                    cfgelement_set_text_value ( e, element_valtxt );
                                };

                            } else if ( e->type == CFGENTYPE_BOOL ) {

                                if ( *element_valtxt == '0' ) {
                                    cfgelement_set_bool_value ( e, 0 );
                                } else if ( *element_valtxt == '1' ) {
                                    cfgelement_set_bool_value ( e, 1 );
                                } else {
                                    cfgmodule_warn_rejected ( m, e, element_valtxt, "expected 0 or 1; the default value %d is used",
                                                              cfgelement_get_bool_value ( e ) );
                                };

                            } else if ( e->type == CFGENTYPE_KEYWORD ) {

                                int value = cfgelement_property_get_value_by_keyword ( e->pkw, element_valtxt );
                                if ( value != -1 ) {
                                    cfgelement_set_keyword_value ( e, value );
                                };

                            } else if ( e->type == CFGENTYPE_UNSIGNED ) {

                                /* text hodnoty i s prefixem, pro varování o odmítnuté hodnotě */
                                const char *element_valtxt_full = element_valtxt;

                                /* rozpoznani a odstraneni hex prefixu */
                                if ( strncmp ( element_valtxt, "0x", 2 ) == 0 ) {
                                    element_valtxt += 2;
                                } else if ( strncmp ( element_valtxt, "0X", 2 ) == 0 ) {
                                    element_valtxt += 2;
                                } else if ( *element_valtxt == '#' ) {
                                    element_valtxt++;
                                };

                                unsigned length = strlen ( element_valtxt );
                                const unsigned digits = length;
                                unsigned value = 0;
                                int bitpos = 0;

                                while ( length ) {

                                    char c = element_valtxt [ length - 1 ];
                                    unsigned position_value;

                                    if ( c >= '0' && c <= '9' ) {
                                        position_value = c - '0';
                                    } else if ( c >= 'a' && c <= 'f' ) {
                                        position_value = c - 'a' + 0x0a;
                                    } else if ( c >= 'A' && c <= 'F' ) {
                                        position_value = c - 'A' + 0x0a;
                                    } else {
                                        break;
                                    };

                                    /* víc číslic, než se vejde do 32 bitů: hodnota se odmítne níž, posun mimo rozsah typu se neprovádí */
                                    if ( bitpos < 4 * CFG_UNSIGNED_MAX_DIGITS ) value += position_value << bitpos;
                                    length--;
                                    bitpos += 4;
                                };

                                /* Čísla se čtou vždy šestnáctkově, i bez prefixu (formát souboru, zápis je 0x%02x).
                                 * Hodnota, která není celá šestnáctkové číslo (prázdná, jiný znak, víc než 8 číslic),
                                 * nebo leží mimo meze elementu, se nepoužije a ohlásí; element si nechá výchozí hodnotu. */
                                const unsigned current = cfgelement_get_unsigned_value ( e );
                                if ( ( length != 0 ) || ( digits == 0 ) ) {
                                    cfgmodule_warn_rejected ( m, e, element_valtxt_full,
                                                              "not a hexadecimal number (numbers in the configuration file are hexadecimal, with or without the 0x prefix); "
                                                              "the default value 0x%02x (%u) is used", current, current );
                                } else if ( digits > CFG_UNSIGNED_MAX_DIGITS ) {
                                    cfgmodule_warn_rejected ( m, e, element_valtxt_full,
                                                              "the hexadecimal number has more than %d digits; the default value 0x%02x (%u) is used",
                                                              CFG_UNSIGNED_MAX_DIGITS, current, current );
                                } else if ( -1 != cfgelement_property_test_unsigned_value ( e->ppu, value ) ) {
                                    cfgelement_set_unsigned_value ( e, value );
                                } else {
                                    cfgmodule_warn_rejected ( m, e, element_valtxt_full,
                                                              "read as hexadecimal 0x%02x (%u), which is out of the range 0x%02x to 0x%02x (%u to %u); "
                                                              "numbers in the configuration file are hexadecimal even without the 0x prefix; "
                                                              "the default value 0x%02x (%u) is used",
                                                              value, value, e->ppu->min, e->ppu->max, e->ppu->min, e->ppu->max, current, current );
                                };

                            } else if ( e->type == CFGENTYPE_FLOAT ) {

                                char *endptr = NULL;
                                float value = strtof ( element_valtxt, &endptr );
                                if ( endptr != element_valtxt ) {
                                    if ( -1 != cfgelement_property_test_float_value ( e->ppf, value ) ) {
                                        cfgelement_set_float_value ( e, value );
                                    } else {
                                        cfgmodule_warn_rejected ( m, e, element_valtxt,
                                                                  "read as %g, which is out of the range %g to %g; the default value %g is used",
                                                                  value, e->ppf->min, e->ppf->max, cfgelement_get_float_value ( e ) );
                                    };
                                } else {
                                    cfgmodule_warn_rejected ( m, e, element_valtxt, "not a number; the default value %g is used",
                                                              cfgelement_get_float_value ( e ) );
                                };
                            };
                        };
                    };
                };
            };
        };
    };

    fclose ( fp );

    return EXIT_SUCCESS;
}
