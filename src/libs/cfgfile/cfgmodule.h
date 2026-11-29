/**
 * @file   cfgmodule.h
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 2.0.0
 * @brief  Konfiguracni modul — jedna sekce [JMENO] v INI souboru
 *
 * Obsahuje kolekci elementu (klic=hodnota) a volitelne callbacky
 * pro propagate a save. Poskytuje by_name convenience wrappery
 * pro pristup k hodnotam elementu podle jmena.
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

#ifndef CFGMODULE_H
#define CFGMODULE_H

#ifdef __cplusplus
extern "C" {
#endif

#include "cfgelement.h"

    /* Forward deklarace — modul odkazuje na svuj nadrazeny root */
    struct st_CFGROOT;


    /** @brief Typ callbacku volaneho pri propagaci modulu */
    typedef void (*cfgmodule_propagate_cb_t ) (void *m, void *data );

    /** @brief Typ callbacku volaneho pri ukladani modulu */
    typedef void (*cfgmodule_save_cb_t ) (void *m, void *data );


    /** @brief Struktura callbacku pro propagaci modulu */
    typedef struct st_CFGMODPROPCB {
        cfgmodule_propagate_cb_t exec;  /**< Ukazatel na callback funkci */
        void *data;                     /**< Uzivatelska data predana callbacku */
    } st_CFGMODPROPCB;


    /** @brief Struktura callbacku pro ukladani modulu */
    typedef struct st_CFGMODSAVECB {
        cfgmodule_save_cb_t exec;       /**< Ukazatel na callback funkci */
        void *data;                     /**< Uzivatelska data predana callbacku */
    } st_CFGMODSAVECB;


    /** @brief Konfiguracni modul — jedna sekce [JMENO] v INI souboru */
    typedef struct st_CFGMODULE {
        char *name;                     /**< Nazev sekce v INI souboru */

        struct st_CFGROOT *parent;      /**< Ukazatel na nadrazeny root */

        int elements_count;             /**< Pocet registrovanych elementu */
        st_CFGELEMENT **elements;       /**< Pole ukazatelu na elementy */

        st_CFGMODPROPCB propagate_cb;   /**< Callback volany po propagate celeho modulu */
        st_CFGMODSAVECB save_cb;        /**< Callback volany pred save celeho modulu */

        /**
         * Vlastník, kterého dostanou elementy a callbacky modulu registrované
         * od této chvíle (cfgmodule_set_registration_owner()). Nový modul
         * má CFGOWNER_CORE. Sekce se smíšenými klíči (jádro i UI) ho mezi
         * registracemi mění; již registrované elementy si vlastníka nechávají.
         */
        en_CFGOWNER reg_owner;
        en_CFGOWNER propagate_cb_owner; /**< Vlastník propagate_cb (reg_owner při cfgmodule_set_propagate_cb()) */
        en_CFGOWNER save_cb_owner;      /**< Vlastník save_cb (reg_owner při cfgmodule_set_save_cb()) */

    } st_CFGMODULE;

    /** @brief Zkraceny typovy alias pro st_CFGMODULE */
    typedef st_CFGMODULE CFGMOD;


    /**
     * @brief Registruje callback volany po propagaci vsech elementu modulu
     * @param m Ukazatel na modul
     * @param cbexec Ukazatel na callback funkci
     * @param cbdata Uzivatelska data predana callbacku
     */
    extern void cfgmodule_set_propagate_cb ( st_CFGMODULE *m, cfgmodule_propagate_cb_t cbexec, void *cbdata );

    /**
     * @brief Registruje callback volany pred ulozenim vsech elementu modulu
     * @param m Ukazatel na modul
     * @param cbexec Ukazatel na callback funkci
     * @param cbdata Uzivatelska data predana callbacku
     */
    extern void cfgmodule_set_save_cb ( st_CFGMODULE *m, cfgmodule_save_cb_t cbexec, void *cbdata );

    /**
     * @brief Resetuje vsechny elementy modulu na vychozi hodnoty
     * @param m Ukazatel na modul
     */
    extern void cfgmodule_reset ( st_CFGMODULE *m );

    /**
     * @brief Registruje novy element v modulu
     *
     * Variabilni parametry podle typu:
     * - CFGENTYPE_KEYWORD:  default_value, pak seznam paru (int hodnota, char* keyword), ukonceny -1
     * - CFGENTYPE_BOOL:     default_value (int, 0 nebo 1)
     * - CFGENTYPE_TEXT:     default_value (char*)
     * - CFGENTYPE_UNSIGNED: default_value (int), min (int), max (int)
     * - CFGENTYPE_FLOAT:    default_value (double!), min (double!), max (double!)
     *
     * POZNAMKA: pro CFGENTYPE_FLOAT pouzivejte double literaly (0.5, ne 0.5f),
     * protoze C variadic promotion automaticky konvertuje float na double.
     *
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu (klic v INI)
     * @param type Typ elementu
     * @param ... Variabilni parametry podle typu
     * @return Ukazatel na novy element, nebo NULL pokud jmeno jiz existuje
     */
    extern st_CFGELEMENT* cfgmodule_register_new_element ( st_CFGMODULE *m, char *element_name, en_CFGELEMENTTYPE type, ... );

    /**
     * @brief Vyhleda element podle jmena (case-insensitive)
     * @param m Ukazatel na modul
     * @param element_name Hledany nazev elementu
     * @return Ukazatel na element, nebo NULL pokud neexistuje
     */
    extern st_CFGELEMENT* cfgmodule_get_element_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati aktualni unsigned hodnotu elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Aktualni unsigned hodnota
     */
    extern unsigned cfgmodule_get_element_unsigned_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati aktualni textovou hodnotu elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Ukazatel na textovy retezec (vlastneny elementem)
     */
    extern char* cfgmodule_get_element_text_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati aktualni bool hodnotu elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Aktualni hodnota (0 nebo 1)
     */
    extern int cfgmodule_get_element_bool_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati aktualni keyword hodnotu elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Aktualni ciselna hodnota keyword
     */
    extern int cfgmodule_get_element_keyword_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati aktualni float hodnotu elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Aktualni float hodnota
     */
    extern float cfgmodule_get_element_float_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati vychozi unsigned hodnotu elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Vychozi unsigned hodnota
     */
    extern unsigned cfgmodule_get_element_unsigned_default_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati vychozi textovou hodnotu elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Ukazatel na vychozi textovy retezec (vlastneny elementem)
     */
    extern char* cfgmodule_get_element_text_default_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati vychozi bool hodnotu elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Vychozi hodnota (0 nebo 1)
     */
    extern int cfgmodule_get_element_bool_default_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati vychozi keyword hodnotu elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Vychozi ciselna hodnota keyword
     */
    extern int cfgmodule_get_element_keyword_default_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati vychozi float hodnotu elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Vychozi float hodnota
     */
    extern float cfgmodule_get_element_float_default_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati textovy keyword aktualni hodnoty elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Textovy keyword, nebo NULL
     */
    extern char* cfgmodule_get_element_keyword_by_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Vrati textovy keyword vychozi hodnoty elementu podle jmena
     * @param m Ukazatel na modul
     * @param element_name Nazev elementu
     * @return Textovy keyword, nebo NULL
     */
    extern char* cfgmodule_get_element_keyword_by_default_value_by_name ( st_CFGMODULE *m, char *element_name );

    /**
     * @brief Nastaví vlastníka pro další registrace v modulu.
     *
     * Elementy registrované po volání (cfgmodule_register_new_element())
     * a callbacky modulu nastavené po volání dostanou vlastníka @p owner.
     * Dřív registrované elementy a callbacky se nemění.
     *
     * @param m Ukazatel na modul
     * @param owner Nový vlastník registrací
     * @return Předchozí vlastník registrací
     * @pre Volá vlákno, které právě v modulu registruje (registrace není zamykaná).
     */
    extern en_CFGOWNER cfgmodule_set_registration_owner ( st_CFGMODULE *m, en_CFGOWNER owner );

    /**
     * @brief Přidělí celý modul jednomu vlastníkovi.
     *
     * Přeznačí všechny dosud registrované elementy a oba callbacky modulu
     * a nastaví téhož vlastníka i pro další registrace. Pro modul, jehož
     * registrační kód o vlastnících neví.
     *
     * @param m Ukazatel na modul
     * @param owner Vlastník celého modulu
     * @pre Jako registrace: nevolat souběžně s háčky ani s jinou registrací modulu.
     */
    extern void cfgmodule_assign_owner ( st_CFGMODULE *m, en_CFGOWNER owner );

    /**
     * @brief Prenese hodnoty vsech elementu modulu do aplikace
     *
     * Totéž co cfgmodule_propagate_owner() s maskou CFGOWNER_ALL.
     *
     * @param m Ukazatel na modul
     */
    extern void cfgmodule_propagate ( st_CFGMODULE *m );

    /**
     * @brief Přenese do aplikace hodnoty elementů vybraných vlastníků.
     *
     * Volá háčky propagate jen elementů, jejichž vlastník je v masce,
     * a callback modulu jen tehdy, je-li v masce jeho vlastník.
     *
     * @param m Ukazatel na modul
     * @param owners Maska vlastníků (en_CFGOWNER, CFGOWNER_ALL)
     * @pre Volá vlákno, kterému vlastníci v masce patří.
     */
    extern void cfgmodule_propagate_owner ( st_CFGMODULE *m, unsigned owners );

    /**
     * @brief Ulozi vsechny elementy modulu do INI souboru
     *
     * Sběr všech vlastníků (cfgmodule_collect() s CFGOWNER_ALL) a zápis
     * (cfgmodule_write()).
     *
     * @param m Ukazatel na modul
     * @pre Kořen má otevřený soubor pro zápis (r->ini_fp != NULL).
     */
    extern void cfgmodule_save ( st_CFGMODULE *m );

    /**
     * @brief Sběr: načte z aplikace hodnoty elementů vybraných vlastníků.
     *
     * Zavolá callback save modulu (je-li jeho vlastník v masce) a pak
     * cfgelement_collect() elementů, jejichž vlastník je v masce, v pořadí
     * registrace. Do souboru nezapisuje.
     *
     * @param m Ukazatel na modul
     * @param owners Maska vlastníků (en_CFGOWNER, CFGOWNER_ALL)
     * @pre Volá vlákno, kterému vlastníci v masce patří.
     */
    extern void cfgmodule_collect ( st_CFGMODULE *m, unsigned owners );

    /**
     * @brief Zápis: vypíše sekci modulu z hodnot, které elementy drží.
     *
     * Žádný háček nevolá. Elementy vlastníka CFGOWNER_CORE vypíše před
     * elementy CFGOWNER_UI (v každé skupině pořadí registrace), takže
     * pořadí klíčů smíšené sekce nezávisí na tom, kdo ji založil.
     *
     * @param m Ukazatel na modul
     * @pre Kořen má otevřený soubor pro zápis (r->ini_fp != NULL).
     */
    extern void cfgmodule_write ( st_CFGMODULE *m );

    /**
     * @brief Parsuje INI soubor a nastavi hodnoty elementu modulu
     *
     * Hodnotu, kterou nejde použít (UNSIGNED: není celá šestnáctkové
     * číslo nebo je mimo meze; FLOAT: není číslo nebo je mimo meze; BOOL:
     * nezačíná 0 ani 1), element nedostane, zůstane mu výchozí, a čtení
     * ji ohlásí varováním (cfgmodule_set_warning_handler()). Čísla typu
     * UNSIGNED se čtou vždy šestnáctkově, i bez prefixu 0x.
     *
     * Totéž co cfgmodule_parse_owner() s maskou CFGOWNER_ALL.
     *
     * @param m Ukazatel na modul
     * @return EXIT_SUCCESS pri uspechu, EXIT_FAILURE pri chybe
     */
    extern int cfgmodule_parse ( st_CFGMODULE *m );

    /**
     * @brief Načte z INI souboru hodnoty elementů vybraných vlastníků.
     *
     * Jako cfgmodule_parse(), ale klíče, jejichž element patří vlastníkovi
     * mimo masku, přeskočí (jejich hodnotu nemění ani nehlásí). Soubor
     * čte přes vlastní popisovač, sdílený stav kořene nepoužívá.
     *
     * @param m Ukazatel na modul
     * @param owners Maska vlastníků (en_CFGOWNER, CFGOWNER_ALL)
     * @return EXIT_SUCCESS pri uspechu, EXIT_FAILURE pri chybe
     * @pre Volá vlákno, kterému vlastníci v masce patří; registrace
     *      elementů modulu při tom neběží na jiném vlákně.
     */
    extern int cfgmodule_parse_owner ( st_CFGMODULE *m, unsigned owners );

    /**
     * @brief Příjemce varování o hodnotě z INI souboru, kterou čtení odmítlo.
     *
     * @param message Jeden řádek anglického textu bez konce řádku: "WARNING:
     *        config file '<soubor>', [<sekce>] <klíč> = '<text hodnoty>':
     *        <důvod a použitá výchozí hodnota>". Platí jen po dobu volání.
     * @param data Uživatelská data z cfgmodule_set_warning_handler().
     */
    typedef void (*cfgmodule_warning_cb_t ) ( const char *message, void *data );

    /**
     * @brief Nastaví příjemce varování o odmítnutých hodnotách (cfgmodule_parse()).
     *
     * Bez příjemce (výchozí stav, nebo @p cb NULL) jdou varování na stderr,
     * každé na vlastní řádek. Příjemce je jeden pro celou knihovnu.
     *
     * @param cb Příjemce, nebo NULL = stderr.
     * @param data Uživatelská data předávaná příjemci; knihovna je nečte
     *        ani neuvolňuje, musí platit, dokud je příjemce nastavený.
     * @note Nastavení není zamykané: volat ze stejného vlákna, které čte
     *       konfiguraci. Příjemce se volá ve vlákně, které volá cfgmodule_parse().
     */
    extern void cfgmodule_set_warning_handler ( cfgmodule_warning_cb_t cb, void *data );


#ifdef __cplusplus
}
#endif

#endif /* CFGMODULE_H */
