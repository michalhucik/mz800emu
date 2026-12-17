/**
 * @file   cfgroot.h
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 2.0.0
 * @brief  Korenova konfiguracni struktura — predstavuje jeden INI soubor
 *
 * Obsahuje kolekci modulu (sekci), kazdy s vlastnimi elementy.
 * Poskytuje operace pro vytvoreni/destrukci konfiguracniho stromu,
 * registraci modulu, propagate, save a reset.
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

#ifndef CFGROOT_H
#define CFGROOT_H

#ifdef __cplusplus
extern "C" {
#endif


#include <stdio.h>

#include "cfgmodule.h"

    /** @brief Korenova konfiguracni struktura — predstavuje jeden INI soubor */
    typedef struct st_CFGROOT {
        char *name;                 /**< Nazev konfigurace (volitelny) */
        int modules_count;          /**< Pocet registrovanych modulu */
        st_CFGMODULE **modules;     /**< Pole ukazatelu na moduly */

        /* INI soubor */
        const char *filename;       /**< Cesta k INI souboru */
        FILE *ini_fp;               /**< Souborovy deskriptor pro cteni/zapis */
    } st_CFGROOT;

    /** @brief Zkraceny typovy alias pro st_CFGROOT */
    typedef st_CFGROOT CFGR;

    /**
     * @brief Vytvori novou korenovou konfiguracni strukturu
     * @param filename Cesta k INI souboru (ulozi se ukazatel, nekopiruje se)
     * @return Ukazatel na novou strukturu (nikdy NULL — pri selhani alokace abort)
     */
    extern st_CFGROOT* cfgroot_new ( const char *filename );

    /**
     * @brief Znici celý konfiguracni strom — moduly, elementy, keyword tabulky
     * @param r Ukazatel na root k zniceni (bezpecne pro NULL)
     */
    extern void cfgroot_destroy ( st_CFGROOT *r );

    /**
     * @brief Resetuje vsechny moduly a elementy na vychozi hodnoty
     * @param r Ukazatel na root
     */
    extern void cfgroot_reset ( st_CFGROOT *r );

    /**
     * @brief Registruje novy modul (sekci [JMENO] v INI)
     * @param r Ukazatel na root
     * @param module_name Nazev modulu
     * @return Ukazatel na novy modul, nebo NULL pokud modul se stejnym jmenem jiz existuje
     */
    extern st_CFGMODULE* cfgroot_register_new_module ( st_CFGROOT *r, char *module_name );

    /**
     * @brief Vyhleda modul podle jmena (case-insensitive)
     * @param r Ukazatel na root
     * @param module_name Hledany nazev modulu
     * @return Ukazatel na modul, nebo NULL pokud neexistuje
     */
    extern st_CFGMODULE* cfgroot_get_module_by_name ( st_CFGROOT *r, char *module_name );

    /**
     * @brief Otevře modul pro registraci daného vlastníka (najde, nebo založí).
     *
     * Pro sekce se smíšenými klíči: první strana (UI nebo jádro) modul
     * založí, druhá ho najde. V obou případech nastaví vlastníka dalších
     * registrací na @p owner (cfgmodule_set_registration_owner()).
     *
     * @param r Ukazatel na root
     * @param module_name Nazev modulu
     * @param owner Vlastník elementů a callbacků, které volající zaregistruje
     * @return Ukazatel na modul (nikdy NULL)
     * @pre Volá jen jedno vlákno naráz (registrace není zamykaná); pořadí
     *      stran zajišťuje volající (UI registruje před startem vlákna
     *      emulátoru).
     */
    extern st_CFGMODULE* cfgroot_open_module ( st_CFGROOT *r, char *module_name, en_CFGOWNER owner );

    /**
     * @brief Přesune modul na konec pořadí zápisu (pořadí sekcí v INI).
     *
     * Sekce se zapisují v pořadí pole modulů, tedy v pořadí registrace.
     * Funkce drží dřívější pořadí sekcí u modulů, které se nově registrují
     * dřív (moduly UI před startem vlákna emulátoru): jádro je v místě
     * původní registrace přesune za dosud registrované moduly.
     *
     * @param r Ukazatel na root
     * @param m Modul kořene @p r, nebo NULL (pak funkce nic nedělá)
     * @pre Jako registrace modulu: nevolat souběžně s jinou registrací
     *      ani s ukládáním.
     */
    extern void cfgroot_move_module_to_end ( st_CFGROOT *r, st_CFGMODULE *m );

    /**
     * @brief Prenese hodnoty vsech elementu do aplikace (pres handlery/pointery/callbacky)
     * @param r Ukazatel na root
     */
    extern void cfgroot_propagate ( st_CFGROOT *r );

    /**
     * @brief Ulozi aktualni hodnoty vsech elementu do INI souboru
     *
     * Zapisuje do dočasného souboru "<INI>.tmp-XXXXXX" ve stejném adresáři
     * a po úspěšném zápisu a zavření ho přejmenuje na cíl (nahradí ho).
     * Při chybě zápisu zůstane původní INI beze změny a dočasný soubor se
     * smaže; kde dočasný soubor nejde vytvořit nebo přejmenovat (a u cíle,
     * který je symbolický odkaz), zapíše INI přímo do cíle jako dřív.
     * Podrobnosti v cfgroot.c.
     *
     * Je to sběr všech vlastníků (cfgroot_collect() s CFGOWNER_ALL) a zápis
     * (cfgroot_write()) na jednom vlákně: pro běh s jedním vláknem (testy)
     * a pro uložení za běhu. Kde háčky patří různým vláknům, volají se
     * obě fáze zvlášť, sběr na vlákně vlastníka.
     *
     * @param r Ukazatel na root (r->filename v UTF-8)
     * @pre Volá jen jedno vlákno naráz.
     * @post r->ini_fp == NULL.
     */
    extern void cfgroot_save ( st_CFGROOT *r );

    /**
     * @brief Sběr: načte z aplikace hodnoty elementů vybraných vlastníků.
     *
     * První fáze uložení. Pro každý modul v pořadí registrace zavolá
     * cfgmodule_collect(): háčky save jen vlastníků v masce. Soubor
     * neotvírá a nic nezapisuje.
     *
     * @param r Ukazatel na root
     * @param owners Maska vlastníků (en_CFGOWNER, CFGOWNER_ALL)
     * @pre Volá vlákno, kterému vlastníci v masce patří; souběžně neběží
     *      registrace modulů ani jiný sběr nebo zápis téhož kořene.
     */
    extern void cfgroot_collect ( st_CFGROOT *r, unsigned owners );

    /**
     * @brief Zruší připnutí hodnot, které se od připnutí změnily.
     *
     * Pro každý element vybraných vlastníků zavolá
     * cfgelement_refresh_save_pin(). Háčky nevolá, nic neukládá.
     *
     * @param r Ukazatel na root
     * @param owners Maska vlastníků (en_CFGOWNER, CFGOWNER_ALL)
     * @pre Volá vlákno, kterému vlastníci v masce patří (jako cfgroot_collect()).
     */
    extern void cfgroot_refresh_save_pins ( st_CFGROOT *r, unsigned owners );

    /**
     * @brief Zápis: uloží do INI souboru hodnoty, které elementy drží.
     *
     * Druhá fáze uložení: stejný postup jako cfgroot_save() (dočasný
     * soubor a přejmenování, náhradní přímý zápis, testovací háček), ale
     * bez háčků save. Zapíše hodnoty zachycené posledním sběrem (změna
     * hodnoty elementu po sběru se nezapíše), u elementů bez sběru jejich
     * současnou hodnotu. Zachycené hodnoty potom zahodí.
     *
     * @param r Ukazatel na root (r->filename v UTF-8)
     * @pre Volá jen jedno vlákno naráz; sběr ani registrace souběžně neběží.
     * @post r->ini_fp == NULL.
     */
    extern void cfgroot_write ( st_CFGROOT *r );

    /**
     * @brief Pozorovatel háčků konfigurace (kontrola vláken v testech).
     *
     * Volá se těsně před každým háčkem (callback nebo vazba na proměnnou
     * při propagate a při sběru), na vlákně, které háček volá.
     *
     * @param kind Druh háčku.
     * @param owner Vlastník háčku.
     * @param module_name Jméno sekce; platí jen po dobu volání.
     * @param element_name Jméno klíče, u háčku modulu NULL; platí jen po dobu volání.
     * @param data Data z cfgroot_set_hook_observer().
     */
    typedef void ( *cfgroot_hook_observer_t ) ( en_CFGHOOK kind, en_CFGOWNER owner, const char *module_name,
                                                const char *element_name, void *data );

    /**
     * @brief Nastaví nebo zruší pozorovatele háčků (testy a kontrolní běh).
     *
     * Pozorovatel je jeden pro celou knihovnu (všechny rooty); běžný
     * program ho nenastavuje (výchozí NULL, pak se nic nevolá).
     *
     * @param observer Pozorovatel, nebo NULL (zrušit).
     * @param data Data předaná pozorovateli; knihovna je nečte ani neuvolňuje.
     * @pre Nastavit před startem vláken, která konfiguraci používají, a
     *      za jejich běhu neměnit (ukazatel se čte bez zámku). Pozorovatel
     *      se volá z více vláken, synchronizaci si řeší sám.
     */
    extern void cfgroot_set_hook_observer ( cfgroot_hook_observer_t observer, void *data );

    /**
     * @brief Testovací háček cfgroot_save(), volaný po zápisu každého modulu.
     *
     * @param r Ukládaný root.
     * @param module_index Index právě zapsaného modulu (0 až modules_count - 1).
     * @param data Data z cfgroot_set_save_hook().
     * @return 0 = pokračovat; nenulová hodnota = zápis přerušit jako při chybě
     *         zápisu (cfgroot_save() pak nechá původní INI). Háček smí také
     *         ze zápisu vyskočit (longjmp) a tak napodobit konec procesu
     *         uprostřed zápisu; soubor r->ini_fp pak zůstane otevřený.
     */
    typedef int ( *cfgroot_save_hook_t ) ( st_CFGROOT *r, int module_index, void *data );

    /**
     * @brief Nastaví nebo zruší testovací háček ukládání (jen pro testy).
     *
     * Háček je globální pro všechny rooty; běžný program ho nenastavuje
     * (výchozí NULL = žádný háček).
     *
     * @param hook Háček, nebo NULL (zrušit).
     * @param data Data předaná háčku.
     * @pre Nevolat souběžně s cfgroot_save().
     */
    extern void cfgroot_set_save_hook ( cfgroot_save_hook_t hook, void *data );

    /**
     * @brief Testovací selhání kroků zápisu INI (bity masky pro cfgroot_set_save_fault()).
     */
    typedef enum en_CFGROOT_SAVE_FAULT {
        CFGROOT_SAVE_FAULT_NONE = 0,        /**< Žádné selhání (běžný stav). */
        CFGROOT_SAVE_FAULT_TEMP_CREATE = 1, /**< Dočasný soubor "nejde vytvořit": g_mkstemp_full() se nevolá,
                                                 jako adresář bez práva založit soubor. */
        CFGROOT_SAVE_FAULT_RENAME = 2       /**< Dočasný soubor "nejde přejmenovat" na cíl: g_rename() se nevolá,
                                                 jako cíl, který nejde nahradit. */
    } en_CFGROOT_SAVE_FAULT;

    /**
     * @brief Nastaví nebo zruší testovací selhání kroků zápisu INI (jen pro testy).
     *
     * Vynutí náhradní cestu cfgroot_write(): při nastaveném bitu se daný
     * krok neprovede a bere se jako neúspěšný, zápis pak pokračuje stejně
     * jako při skutečné chybě (dočasný soubor se smaže, INI se zapíše
     * přímo do cíle). Nastavení je globální pro všechny rooty; běžný
     * program ho nenastavuje (výchozí CFGROOT_SAVE_FAULT_NONE).
     *
     * @param faults Maska en_CFGROOT_SAVE_FAULT.
     * @pre Nevolat souběžně s cfgroot_save() ani cfgroot_write().
     */
    extern void cfgroot_set_save_fault ( unsigned faults );

    /** @brief Počet znaků, které se v dočasném souboru "<INI>.tmp-XXXXXX" dosazují za "XXXXXX". */
#define CFGROOT_TEMP_SUFFIX_LEN 6

    /**
     * @brief Nejmenší stáří (s), od kterého se dočasný soubor uložení INI bere jako opuštěný: 1 den.
     *
     * Dočasný soubor žije jen po dobu jednoho uložení (zápis několika
     * desítek KB a přejmenování). Mez je o řády delší, aby úklid nikdy
     * nesmazal soubor, do kterého právě zapisuje jiná běžící instance
     * emulátoru se stejným INI, ani při posunu hodin o hodiny (změna
     * času, síťový disk s jinými hodinami). Dřívější úklid nic nepřináší:
     * opuštěný soubor nevadí, jen zabírá místo.
     */
#define CFGROOT_STALE_TEMP_AGE_S ( 24L * 60L * 60L )

    /**
     * @brief Smaže opuštěné dočasné soubory uložení INI vedle souboru INI.
     *
     * Když proces skončí uprostřed cfgroot_write() (pád, násilné ukončení),
     * zůstane v adresáři INI neúplný soubor "<INI>.tmp-XXXXXX". Funkce
     * projde adresář souboru r->filename a smaže položky, pro které platí
     * vše: jméno je přesně jméno INI + ".tmp-" + CFGROOT_TEMP_SUFFIX_LEN
     * písmen nebo číslic ASCII; je to běžný soubor (ne adresář, ne
     * symbolický odkaz); poslední změna je nejméně @p min_age_s sekund
     * stará a není v budoucnosti. Nic jiného nemaže ani nemění; INI nečte.
     *
     * Chování při chybě: adresář, který nejde otevřít, a soubor, který
     * nejde smazat (drží ho jiný proces, chybí právo), se přeskočí bez
     * hlášení.
     *
     * @param r Ukazatel na root (r->filename v UTF-8; NULL nebo prázdné jméno = nic)
     * @param min_age_s Nejmenší stáří v sekundách (běžně CFGROOT_STALE_TEMP_AGE_S)
     * @return Počet smazaných souborů.
     * @pre Volat při startu, před prvním uložením tohoto kořene; souběžně
     *      neběží cfgroot_write() téhož kořene v tomto procesu.
     */
    extern int cfgroot_remove_stale_temp_files ( const st_CFGROOT *r, long min_age_s );


#ifdef __cplusplus
}
#endif

#endif /* CFGROOT_H */
