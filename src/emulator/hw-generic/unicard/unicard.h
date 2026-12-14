/* 
 * File:   unicard.h
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 21. června 2018, 16:08
 * 
 * 
 * ----------------------------- License -------------------------------------
 * 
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
 * 
 * ---------------------------------------------------------------------------
 */

/**
 * @file unicard.h
 * @brief Rozhraní jádra karty Unicard: nastavení, připojení, porty a služby hostitele pro moduly firmwaru.
 *
 * Globální stav karty je g_unicard (st_UNICARD); firmware vybírá registr
 * unicard_fw.h. Funkce jsou pro emu vlákno, pokud jejich dokumentace
 * neříká jinak (čtení textu pro UI pod device_state_lock()).
 */


#ifndef UNICARD_H
#define UNICARD_H

#ifdef __cplusplus
extern "C" {
#endif

#define UNICARD_EMULATED

#include <stdio.h>
#include <stdint.h>
#include <glib.h>

#include "mzarch/mzarch_config.h"  /* MZ_PLATFORM_SUFFIX per-arch */
#include "unicard_hostfs.h"
#include "unicard_fw.h"
#include "media_unsaved.h"           /* st_MEDIA_UNSAVED_ALLOW */

    typedef struct st_UNICARD_RTC {
        uint8_t hour;
        uint8_t min;
        uint8_t sec;
        uint8_t day;
        uint16_t year;
        uint8_t month;
    } st_UNICARD_RTC;


    typedef enum en_UNICARD_CONNECTION {
        UNICARD_CONNECTION_DISCONNECTED = 0,
        UNICARD_CONNECTION_CONNECTED = 1
    } en_UNICARD_CONNECTION;


    /**
     * Global state pro pending runtime-mismatch dialog.
     *
     * Nastaveno v unicard_set_connected pokud byl detekován nesoulad
     * mezi obsahem SD runtime a aktuálním firmwarem. UI vrstva
     * (menu_unicard.cpp) v dalším render frame otevře modal dialog
     * s nabídkou {Reinit, Continue, Cancel}.
     *
     * Hodnoty: 0 = žádný dialog, 1 = dialog čeká; výsledek kontroly je
     * v g_unicard_runtime_mismatch_state. (Do opravy hodnota nesla přímo
     * en_UNICARD_RUNTIME_CHECK a NO_DIR = 0 dialog neotevřel.)
     */
    extern int g_unicard_runtime_mismatch_pending;

    /**
     * @brief Výsledek kontroly runtime pro dialog nesouladu (en_UNICARD_RUNTIME_CHECK).
     *
     * Platí, když g_unicard_runtime_mismatch_pending je 1:
     *   UNICARD_RUNTIME_CHECK_NO_DIR     = kořen SD existuje, `{SD}/unicard/` ne,
     *   UNICARD_RUNTIME_CHECK_DETECTED   = SD má runtime jiného firmwaru
     *                                      (g_unicard_runtime_mismatch_detected),
     *   UNICARD_RUNTIME_CHECK_UNKNOWN    = runtime žádný firmware nepoznal.
     */
    extern int g_unicard_runtime_mismatch_state;

    /**
     * @brief Firmware, jehož runtime kontrola našla (pro dialog nesouladu).
     *
     * Platí, když g_unicard_runtime_mismatch_state je
     * UNICARD_RUNTIME_CHECK_DETECTED; jinak NULL.
     */
    extern const st_UNICARD_FW_DESC *g_unicard_runtime_mismatch_detected;

    /**
     * @brief Který FDC řadič spravuje Unicard API (mount DSK do FDC).
     *
     * Unicard API příkazy pro FDD mount/umount se propagují do zvolené
     * instance FDC. NONE = příkazy se nepropagují (Unicard FDD operace
     * jsou no-op). Změna nastavení ovlivní jen budoucí operace - již
     * namountované obrazy zůstávají beze změny.
     */
    typedef enum en_UNICARD_MANAGED_FDC {
        UNICARD_MANAGED_FDC_NONE = 0, /**< Unicard FDD příkazy se nepropagují. */
        UNICARD_MANAGED_FDC_FDC0 = 1, /**< Primární FDC (porty 0xD8-0xDF). Default. */
        UNICARD_MANAGED_FDC_FDC1 = 2  /**< Sekundární FDC (porty 0x58-0x5F). */
    } en_UNICARD_MANAGED_FDC;

    typedef struct st_UNICARD {
        en_UNICARD_CONNECTION connected;
        //char *sd_root;
        char *work_dir; // na unikarte je to vlastnost FatFS
        int readonly;   /* R/O režim emulované SD karty (1 = blokovat zápisy) */

        /** Emulovaný firmware (popisovač z registru unicard_fw.h). Po
         *  unicard_init() vždy platný a dostupný na stroji. */
        const st_UNICARD_FW_DESC *fw;

        /* Pokud true (default), při Connect se ověří, zda obsah
         * {SD}/unicard/ patří nastavenému firmwaru (runtime_is_mine
         * popisovače). Nesoulad triggeruje dialog s nabídkou
         * reinicializace. */
        int runtime_check_on_connect;

        /* Který FDC řadič spravuje Unicard API (en_UNICARD_MANAGED_FDC).
         * Default FDC0. Typ int kvůli cfgelement INT bind. */
        int managed_fdc;

        /**
         * Automatická výměna obrazu Quick Disku karty (volba uživatele,
         * INI `[UNICARD] qd_auto_change`, výchozí 1). 1 = jako karta: po
         * vypnutí motoru a čase `QD_CHANGE` firmware otevře další stranu
         * obrazu (`hra_A.mzq` -> `hra_B.mzq`); 0 = obraz zůstává (odchylka,
         * kterou si zvolí uživatel). Mění chování stroje: je ve snapshotu
         * a v otisku stavu (unicard_state_hash()), za záznamu a přehrání
         * vstupů se nemění (zásah device_request se odmítne).
         */
        int qd_auto_change;

        /**
         * Síťový kabel karty (volba uživatele, INI `[UNICARD] net_cable`,
         * výchozí 1 = zapojený). Předává se vrstvě sítě hostitele
         * (unicard_net_host_set_cable()). Snapshot ji neukládá ani neobnovuje;
         * za záznamu a přehrání vstupů se nemění (zásah se odmítne).
         */
        int net_cable;

        /**
         * Starý klíč INI `[UNICARD] net_allow_loopback` (výchozí 0), jen kvůli
         * migraci: hodnota 1 se při startu převede na výjimku
         * UNICARD_NET_LOOPBACK_RULE v `net_allow` a vynuluje se. Po startu
         * vždy 0.
         */
        int net_allow_loopback;

        /**
         * Rezerva volného místa na disku hostitele pod kořenem SD v MiB (INI
         * `[UNICARD] sd_min_free_mb`, výchozí UNICARD_SD_MIN_FREE_MB_DEFAULT,
         * 0 = vypnuto). Zápis karty, který by rezervu načal, se zkrátí jako
         * na plné kartě; volné místo hlášené kartě je o rezervu menší
         * (unicard_ff.h). Čte emu vlákno.
         */
        unsigned sd_min_free_mb;

        /**
         * Zavádění manažeru zavaděčem karty SROM: 1 = ROM Disk ve stavu
         * Unicard (romdisk.h, ROMDISK_STATE_UNICARD, plán R1), výchozí 0.
         * Nastavuje ho ROM Disk (romdisk_set_state(), převod staršího INI
         * romdisk_unicard_ini_hook()); prvek INI `[UNICARD] boot_srom` nese
         * stejnou hodnotu kvůli starším verzím emulátoru (vzor `fw_version`).
         * Týká se jen firmwaru, který zavaděč SROM má
         * (st_UNICARD_FW_DESC.card_boot_loader, uc3 0.37): 1 = jako skutečná
         * karta (po resetu IPL zavede manažer z F8h/F9h), 0 = karta zavaděč
         * SROM nepodává, na 0A8h, 0A9h ani 0F8h až 0FAh nesahá a Quick Disk
         * dostane zavaděč `mzfloader.mzq` (RESET a Q). Uplatní se při
         * připojení karty a při resetu MZ (boot_srom_active); registrace
         * portů 0A8h a 0A9h se řídí touto hodnotou hned.
         */
        int boot_srom;

        /**
         * Hodnota boot_srom, která platí do příštího resetu MZ (převzatá při
         * připojení karty a při resetu, unicard_reset()). Podle ní modul
         * podává zavaděč SROM a jádro volí zavaděč na Quick Disku. Je ve
         * snapshotu; za záznamu a přehrání vstupů se boot_srom nemění.
         */
        int boot_srom_active;

        /**
         * Skrývat prázdnou mechaniku A řadiče FDC před IPL (volba uživatele,
         * INI `[UNICARD] fdc_hide_empty`, výchozí 0; rozhodnutí Michala
         * 2026-12-06). Týká se jen firmwaru, který to dělá
         * (st_UNICARD_FW_DESC.fdc_hide_empty, uc3 0.37): 1 = jako karta
         * (registr stopy 0A5h čte FFh při prázdné mechanice A spravovaného
         * řadiče nebo s `/unicard/fd0disabled.cfg`), 0 = karta na řadič FDC
         * emulátoru nesahá. Nezávislá na ROM disku. Uplatní se při připojení
         * karty a při resetu MZ (fdc_hide_empty_active).
         */
        int fdc_hide_empty;

        /**
         * Hodnota fdc_hide_empty, která platí do příštího resetu MZ (převzatá
         * při připojení karty a při resetu, unicard_reset()). Je ve snapshotu;
         * za záznamu a přehrání vstupů se fdc_hide_empty nemění.
         */
        int fdc_hide_empty_active;
    } st_UNICARD;

    /** @brief Výchozí rezerva volného místa na disku SD [MiB]. */
#define UNICARD_SD_MIN_FREE_MB_DEFAULT 1024u
    /** @brief Nejvyšší rezerva volného místa na disku SD [MiB] (1 TiB). */
#define UNICARD_SD_MIN_FREE_MB_MAX 1048576u
    /** @brief Výjimka v `net_allow`, na kterou se migruje `net_allow_loopback = 1`. */
#define UNICARD_NET_LOOPBACK_RULE "127.0.0.0/8:*"

    /**
     * @brief Nastavení virtuálního serveru DHCP pro modul firmwaru (INI `[UNICARD] net_dhcp_*`).
     *
     * Adresy IPv4 v pořadí hostitele (unicard_net_host.h). Hodnoty karta jen
     * zobrazí (adresa, maska, brána, servery DNS pro program); spojení i překlad
     * jmen jdou přes hostitele bez ohledu na ně.
     */
    typedef struct st_UNICARD_NET_DHCP {
        uint32_t ip;        /**< Adresa pro kartu s DHCP; 0 = v síti není server DHCP. */
        uint32_t netmask;   /**< Maska sítě. */
        uint32_t gateway;   /**< Brána. */
        uint32_t dns;       /**< První server DNS. */
        uint32_t dns2;      /**< Druhý server DNS; 0 = žádný. */
    } st_UNICARD_NET_DHCP;

    extern st_UNICARD g_unicard;

    extern void unicard_init ( void );
    extern void unicard_exit ( void );
    /**
     * @brief Reset stroje u připojené karty: reset MZ v modulu firmwaru a znovu vložení zavaděče Quick Disk.
     *
     * Napřed převezme volbu boot_srom do boot_srom_active (E18); když se tím
     * u firmwaru se zavaděčem SROM změní způsob zavádění a karta nemá obraz
     * Quick Disku, přepne Quick Disk na zavaděč Unicard nebo zpět na MZ-1F11.
     * Mechanika Quick Disk typu UNICARD dostane zavaděč z aktuálního kořene SD
     * (nebo náhradní zavaděč firmwaru). Při přehrávání záznamu vstupů zůstane jméno obrazu
     * (pole `filename`, je v otisku stavu) to ze záznamu, takže přehrání
     * s jiným kořenem SD se neliší.
     * @pre Emu vlákno.
     */
    extern void unicard_reset ( void );
    extern char* unicard_get_mzfloader_image_filepath ( void );
    /**
     * @brief Připojí nebo odpojí Unicard (menu, MCP, start podle INI).
     *
     * Podrobnosti u definice (unicard.c): zavaděč Quick Disku, kontrola
     * běhových souborů; při odpojení se mechaniky FDD, které karta drží,
     * a Quick Disk vrátí uživateli (E24). Parametr `conn`: požadovaný stav;
     * stejný jako dosavadní = nic. Médium se změnami, které nejde uložit
     * (Quick Disk uživatele, který by zapnutí převzalo, obraz karty v FDD,
     * který by vypnutí zavřelo), zásah odmítne: stav karty zůstane
     * a unicard_take_refused_unsaved() vrátí 1 (rc-save2 F3). Obraz
     * `qd.cfg`, který firmware se zavaděčem SROM vkládá až během zapnutí,
     * zapnutí nezastaví: když Quick Disk uživatele převzít nejde, karta je
     * připojená, Quick Disk zůstane uživateli a emulátor to ohlásí zprávou
     * (revize R1). Souhlas se zahozením (media_unsaved_discard_begin())
     * platí jen pro médium, které zásah opravdu zavřel (revize R3).
     * @pre Emu vlákno nebo inicializace.
     */
    extern void unicard_set_connected ( en_UNICARD_CONNECTION conn );

    /**
     * @brief Odmítla karta poslední zásah kvůli neuložitelným změnám média? (rc-save2 F3)
     *
     * Zapnutí, vypnutí, změna firmwaru nebo kořene SD (unicard_set_connected(),
     * unicard_set_fw(), unicard_apply_sd_root()) neuvolní médium, jehož
     * změny nejde uložit: Quick Disk uživatele, který zapnutí převezme,
     * a obrazy karty v mechanikách FDD, které vypnutí zavře. Zásah pak nic
     * nezmění. Volající (zásah GUI, příkaz MCP) podle výsledku ukáže dialog
     * "... without saving" nebo vrátí chybu neuložených změn; podrobnosti
     * selhání má media_unsaved_last().
     * Příznak nastavují jen tyto kontroly (ne MOUNT firmwaru, reset MZ ani
     * vložení obrazu `qd.cfg`) a smaže ho začátek každé z těch tří funkcí,
     * i když se nic nemění; zásahy GUI a MCP ho navíc mažou před voláním
     * (revize R2).
     * @return 1 = odmítnuto kvůli neuložitelným změnám (od posledního volání
     *         nebo od začátku posledního zásahu), 0 = ne.
     * @post Příznak je smazaný.
     * @pre Emu vlákno.
     */
    extern int unicard_take_refused_unsaved ( void );

    /**
     * @brief Přidá média, která by zapnutí nebo vypnutí karty uvolnilo, do seznamu povolených k zahození (rc-save2 F3).
     *
     * Pro příkaz MCP `periph_attach` / `periph_detach` kind=unicard
     * s `discard_unsaved`: Quick Disk uživatele (MZ-1F11 s obrazem; zapnutí
     * ho může převzít) a obrazy, které karta drží v mechanikách FDD
     * (vypnutí je zavře), každé s aktuální generací vložení
     * (media_unsaved_generation()). Jiná média (mechaniky FDD uživatele,
     * do kterých firmware při zapnutí vkládá obrazy karty) se nepřidají:
     * jejich neuložitelné změny karta dál odmítne.
     * @param allow Seznam, do kterého se přidá (NULL = nic).
     * @pre Emu vlákno.
     */
    extern void unicard_release_allow ( st_MEDIA_UNSAVED_ALLOW *allow );

    /**
     * @brief Vrátí, který FDC řadič Unicard API spravuje.
     * @return en_UNICARD_MANAGED_FDC (NONE / FDC0 / FDC1).
     */
    extern en_UNICARD_MANAGED_FDC unicard_get_managed_fdc ( void );

    /**
     * @brief Nastaví, který FDC řadič Unicard API spravuje.
     *
     * Ovlivní jen budoucí FDD operace; již namountované obrazy zůstávají
     * a mechaniky, které karta drží, patří dál kartě v dosavadním řadiči:
     * vrácení uživateli i Read-only SD míří tam (E24 F1).
     * Hodnota se persistuje do INI (cfg klíč `managed_fdc`).
     *
     * @param managed_fdc NONE / FDC0 / FDC1.
     */
    extern void unicard_set_managed_fdc ( en_UNICARD_MANAGED_FDC managed_fdc );

    /**
     * @brief Kořen SD karty na hostiteli.
     *
     * Relativní hodnota prvku INI `sd_root` (výchozí UNICARD_DEFAULT_SD_ROOT)
     * se převádí vůči konfiguračnímu adresáři (`--cfg-dir`, jinak adresář
     * programu), ne vůči aktuálnímu adresáři procesu; absolutní cesta
     * platí beze změny.
     *
     * @return Neprázdná cesta; vlastní ji modul, NEUVOLŇOVAT. Platí do
     *         další změny kořene (unicard_set_sd_root_dirpath()).
     */
    extern char* unicard_get_sd_root_dirpath ( void );

    /**
     * @brief Nastaví kořen SD karty (uloží se do INI tak, jak je zadaný).
     *
     * @param dirpath Cesta (relativní vůči cfg_dir, nebo absolutní);
     *                NULL nebo "" = beze změny.
     * @post unicard_get_sd_root_dirpath() vrací převedenou cestu; dřívější
     *       ukazatel z getteru je neplatný.
     * @pre Emu vlákno (zásah unicard_request) nebo inicializace.
     */
    extern void unicard_set_sd_root_dirpath ( char *dirpath );

    /**
     * @brief Emulovaný firmware.
     * @return Popisovač; NULL, když pro stroj není sestavený žádný modul
     *         firmwaru (unicard_available() = 0).
     */
    extern const st_UNICARD_FW_DESC* unicard_get_fw ( void );

    /**
     * @brief Je karta na tomto stroji dostupná (sestavený aspoň jeden modul firmwaru pro stroj)?
     *
     * Bez modulu (build s vypnutým MZ_UNICARD_FW_* pro všechny firmwary stroje)
     * karta nejde připojit (unicard_set_connected() připojení odmítne), menu
     * je neaktivní, snapshot ji ukládá jako odpojenou a INI drží volbu
     * uživatele beze změny.
     * @return 1 dostupná, 0 ne.
     */
    extern int unicard_available ( void );

    /**
     * @brief Nastaví emulovaný firmware.
     *
     * Pokud je nový firmware jiný než aktuální a Unicard je právě
     * connected, provede force disconnect + reconnect (otevřené file
     * handles se zavřou): chování repozitáře závisí na firmwaru a průběžné
     * přepnutí by klientovi dalo nekonzistentní pohled. Má-li firmware
     * starý kód (legacy_code), zapíše ho do INI `fw_version`.
     *
     * Firmware, který na stroji neexistuje (available_on), se nevolí
     * (varování, beze změny). NULL = nic. Když by vypnutí a nové zapnutí
     * uvolnilo médium se změnami, které nejde uložit, firmware zůstane
     * a unicard_take_refused_unsaved() vrátí 1 (rc-save2 F3). Když se karta
     * po změně znovu nepřipojí (kontrola běhových souborů), médium, které
     * zůstalo vložené, si změny ponechá i se souhlasem se zahozením
     * (media_unsaved_discard_keep_unreleased(), revize R3).
     *
     * @param fw Popisovač z registru.
     * @pre Emu vlákno nebo inicializace.
     */
    extern void unicard_set_fw ( const st_UNICARD_FW_DESC *fw );

    /**
     * Výsledek kontroly runtime v {SD}/unicard/.
     *
     * Slouží pro vyhodnocení shody s aktuálním firmwarem při Connect.
     */
    typedef enum en_UNICARD_RUNTIME_CHECK {
        /// SD/unicard/ neexistuje (= prvotní setup, install bez dotazu)
        UNICARD_RUNTIME_CHECK_NO_DIR = 0,
        /// SD/unicard/ existuje a runtime patří firmwaru z registru
        UNICARD_RUNTIME_CHECK_DETECTED = 1,
        /// SD/unicard/ existuje, ale runtime žádný firmware nepoznal
        UNICARD_RUNTIME_CHECK_UNKNOWN = 3
    } en_UNICARD_RUNTIME_CHECK;

    /**
     * @brief Zjistí, kterému firmwaru patří runtime v {SD}/unicard/.
     *
     * Každý firmware dostupný na stroji posoudí runtime svým
     * runtime_is_mine(); vyhrává první v pořadí registru.
     *
     * @param[out] detected Nalezený firmware (jen při DETECTED), jinak NULL;
     *                      smí být NULL.
     * @return Výsledek kontroly.
     */
    extern en_UNICARD_RUNTIME_CHECK unicard_detect_runtime_fw ( const st_UNICARD_FW_DESC **detected );

    /**
     * @brief Smaže runtime všech firmwarů v {SD}/unicard/ a nainstaluje runtime firmwaru @p fw.
     *
     * Maže soubory z runtime_files všech popisovačů v registru (všechny
     * varianty manažeru, mzfloader.mzq, mzfloader.cfg). Volba @p fw je
     * nezávislá na aktuálním firmwaru - dovoluje z menu nainstalovat
     * runtime verze, kterou karta právě nesimuluje.
     *
     * Předpoklady: platný SD root path (Unicard nemusí být CONNECTED,
     * funkce čte path z config přímo).
     *
     * @param fw Popisovač z registru (NULL = chyba).
     * @return EXIT_SUCCESS / EXIT_FAILURE
     */
    extern int unicard_reinit_sd_for_fw ( const st_UNICARD_FW_DESC *fw );

    /**
     * Convenience wrapper - unicard_reinit_sd_for_fw ( unicard_get_fw ( ) ).
     * @return EXIT_SUCCESS / EXIT_FAILURE (jako unicard_reinit_sd_for_fw()).
     */
    extern int unicard_reinit_sd_for_current_fw ( void );

    /**
     * @brief Vytvoří adresář na SD, pokud neexistuje (pomocník runtime_install modulů).
     * @param dirpath Cesta (UTF-8).
     * @param description Text do výpisu na stdout při vytvoření.
     * @return EXIT_SUCCESS, nebo EXIT_FAILURE (nejde vytvořit, není adresář).
     */
    extern int unicard_init_sd_dir ( const char *dirpath, const char *description );

    /**
     * @brief Vytvoří soubor s daným obsahem, pokud neexistuje (existující nepřepíše).
     * @param filepath Cesta (UTF-8).
     * @param src Obsah.
     * @param size Délka obsahu.
     * @return EXIT_SUCCESS, nebo EXIT_FAILURE při chybě zápisu.
     */
    extern int unicard_init_sd_file ( const char *filepath, const uint8_t *src, uint32_t size );

    /**
     * @brief Vytvoří `{SD}/unicard/mzfloader.cfg` s cestou k manažeru (pokud neexistuje).
     *
     * Obsah: `/unicard/<mgr_name>` a 0Dh.
     * @param sd_root Kořen SD.
     * @param mgr_name Jméno souboru manažeru v `{SD}/unicard/`.
     * @return EXIT_SUCCESS / EXIT_FAILURE.
     */
    extern int unicard_init_sd_loader_cfg ( const char *sd_root, const char *mgr_name );

    /**
     * @brief Ukazuje `mzfloader.cfg` na `/unicard/<mgr_name>`?
     *
     * Porovnává text do prvního 0Dh (pomocník runtime_is_mine modulů).
     * @param unimgr_dir Cesta k `{SD}/unicard/`.
     * @param mgr_name Jméno souboru manažeru.
     * @return 1 ano, 0 ne (i když soubor chybí).
     */
    extern int unicard_runtime_cfg_points_to ( const char *unimgr_dir, const char *mgr_name );

    /**
     * @brief Nese `mzfloader.mzq` zavaděč daného jména?
     *
     * Soubor se rozebere knihovnou qd jako obraz MZQ (qd_dir_open()) a porovná
     * se jméno prvního souboru na disku: nejvýš 16 znaků do první 0Dh nebo 00h.
     * Soubor, který není obraz MZQ se souborem, nebo je větší než
     * QD_MZQ_MAX_SIZE, dá 0.
     * @param unimgr_dir Cesta k `{SD}/unicard/`.
     * @param loader_name Jméno zavaděče (např. "SC3SROM").
     * @return 1 ano, 0 ne (i když soubor chybí).
     */
    extern int unicard_runtime_loader_is ( const char *unimgr_dir, const char *loader_name );

    /**
     * One-shot bypass runtime check pro příští unicard_set_connected.
     *
     * Použito v mismatch dialogu při volbě "Continue" - user chce
     * pokračovat s vědomě mismatchnutým SD obsahem; bez bypassu by
     * příští set_connected znovu detekoval mismatch a otevřel dialog
     * (nekonečná smyčka).
     */
    extern void unicard_bypass_runtime_check_once ( void );

    /**
     * Vrátí 1 pokud je zapnutá kontrola shody SD runtime s nastavenou
     * verzí firmware při Connect, 0 jinak.
     */
    extern int unicard_get_runtime_check_on_connect ( void );

    /**
     * @brief Zabalí MZF do obrazu MZQ s jedním souborem (zavaděč karty Unicard).
     *
     * Obraz skládá knihovna qd (zapisovač bloků MZQ, src/libs/qd/qd.h):
     * blok s počtem 2, blok hlavičky souboru (příznak 00h, 64 B) a blok
     * těla (příznak 05h); každý blok začíná `00 16 16 A5` a končí textem
     * `CRC` jako v každém obrazu MZQ (emulace SIO skutečné CRC nečte).
     *
     * Hlavička souboru vzniká z hlavičky MZF převodem
     * qd_file_header_from_mzf() bez změny typu: typ a jméno 17 B beze
     * změny, bajty 12h a 13h nuly, z komentáře MZF jen prvních 38 B
     * (zbytek se ztratí).
     *
     * Tělo má délku větší z velikosti v hlavičce MZF a skutečné délky dat
     * za hlavičkou: kratší data se doplní nulami (pracovní oblast za daty
     * SROM MZF), delší se nezkracují. Velikost v hlavičce souboru zůstává
     * z MZF.
     *
     * Výsledná velikost MZQ = 92 + délka těla bajtů.
     *
     * @param mzf_data    MZF binární data (128 B hlavička a data)
     * @param mzf_size    velikost MZF souboru (musí být >= 128)
     * @param out_buff    výstupní MZQ buffer (alokuje volající)
     * @param out_buff_size velikost out_buff (musí být >= 92 + délka těla)
     * @return Velikost zapsaného obrazu MZQ (= 92 + délka těla);
     *         0 při chybě (NULL, MZF kratší než 128 B, tělo nad 65 535 B,
     *         malý buffer, selhání alokace) - pak se do out_buff nic
     *         nezapíše a chyba jde na stderr.
     */
    extern uint32_t unicard_make_mzq_from_mzf ( const uint8_t *mzf_data, uint32_t mzf_size,
                                                  uint8_t *out_buff, uint32_t out_buff_size );

    /**
     * Sestaví náhradní zavaděč (MZQ) pro situaci, kdy
     * {SD}/unicard/mzfloader.mzq neexistuje a chceme přesto bootovat.
     *
     * Obraz dodá aktuální firmware (fallback_loader popisovače); firmware
     * bez náhradního zavaděče vrací 0 a qdisk mount skončí původní chybou.
     *
     * @param out_buff      výstupní MZQ buffer (caller alokuje)
     * @param out_buff_size velikost out_buff (doporučeno >= 92 + 0x10000)
     * @return Velikost zapsaného MZQ image (>0), nebo 0 pokud náhradní
     *         zavaděč není (firmware ho nemá, malý buffer).
     */
    extern uint32_t unicard_build_fallback_mzq ( uint8_t *out_buff, uint32_t out_buff_size );

    /**
     * Zapne/vypne kontrolu shody SD runtime s firmware verzí při Connect.
     *
     * @param enabled 1 = zapnout (default), 0 = vypnout
     */
    extern void unicard_set_runtime_check_on_connect ( int enabled );

    /**
     * Manuální reinicializace runtime souborů v {SD}/unicard/.
     *
     * Vytvoří chybějící soubory runtime aktuálního firmwaru
     * (runtime_install popisovače) v {SD}/unicard/. Existující
     * soubory zůstávají nedotčené.
     *
     * Automatický init při unicard_set_connected běží jen pokud
     * neexistuje SD root - tato funkce je manuální cestou volaná
     * z topmenu (= "Reinitialize Runtime") když user chce obnovit
     * smazaný runtime soubor v existující SD struktuře.
     *
     * Předpoklady: Unicard musí být CONNECTED (= platný SD root path).
     *
     * @return  EXIT_SUCCESS / EXIT_FAILURE.
     */
    extern int unicard_reinit_sd_runtime ( void );

    /**
     * @brief Reaguje připojená karta na port (50h, 51h; 52h a 53h jen s firmwarem se zrcadly)?
     * @param port_lsb Dolní bajt adresy portu.
     * @return 1 = port obsluhuje karta, 0 = ne (sběrnice MZ).
     * @pre Emu vlákno.
     */
    extern int unicard_port_is_mapped ( uint8_t port_lsb );

    /**
     * @brief Čtení z portu mimo 50h až 53h, který obsluha portů stroje nabízí kartě.
     *
     * Bez připojené karty, nebo když firmware takové porty nemá (port_read je
     * NULL), vrátí UNICARD_FW_PORT_NOT_MINE a obsluha portů pokračuje jako bez
     * karty.
     * @param addr Celá adresa portu.
     * @param data Výstup: bajt na sběrnici (jen při UNICARD_FW_PORT_DATA).
     * @return Kdo přístup obslouží (en_UNICARD_FW_PORT).
     * @pre Emu vlákno.
     */
    extern en_UNICARD_FW_PORT unicard_port_read_ex ( uint16_t addr, uint8_t *data );

    /**
     * @brief Zápis na port mimo 50h až 53h, který obsluha portů stroje nabízí kartě.
     *
     * Volá se před zařízeními stroje na tomtéž portu.
     * @param addr Celá adresa portu.
     * @param data Bajt.
     * @return UNICARD_FW_PORT_NOT_MINE = zápis dostanou i zařízení stroje, jinak ho
     *         převzala karta.
     * @pre Emu vlákno.
     */
    extern en_UNICARD_FW_PORT unicard_port_write_ex ( uint16_t addr, uint8_t data );

    /**
     * @brief Prodlouží zápis procesoru na port mimo 50h až 53h, který firmware karty odposlouchává.
     *
     * Volá obsluha zápisu na port stroje (mz700_iorq.c, mz1500_iorq.c) u každého
     * zápisu procesoru. Bez připojené karty, s firmwarem bez `snoop_wait`
     * (st_UNICARD_FW_DESC) a při přístupu debuggeru (devbus_access_is_debugger())
     * nedělá nic. Jinak přidá do právě běžícího cyklu I/O tolik čekacích taktů,
     * kolik vrátí modul firmwaru (z80_add_wait_states(), saturovaná
     * g_mzarch_main.instruction_wait_tstates).
     * @param addr Celá adresa portu (A15 až A0).
     * @pre Emu vlákno, uvnitř cyklu I/O procesoru.
     */
    extern void unicard_snoop_write_wait ( uint16_t addr );

    /**
     * @brief Má připojená karta vlastní porty mimo 50h až 53h (firmware s port_read)?
     *
     * Pro přehled vlastníků sběrnice (mz800_bus_owners): které porty to jsou,
     * ví obsluha portů stroje.
     * @return 1 ano, 0 ne.
     */
    extern int unicard_has_extra_ports ( void );

    /**
     * @brief Blok stavu karty aktivního firmwaru (st_UNICARD_FW_DESC.state_save).
     * @return Nový blok (g_byte_array_unref volající), NULL bez připojené karty
     *         nebo u firmwaru, který stav neukládá.
     * @pre Emu vlákno (nebo emulace v pauze).
     */
    extern GByteArray* unicard_state_blob ( void );

    /**
     * @brief Nastaví firmware, připojení a stav karty ze snapshotu (načtení, krok zpět).
     *
     * Dosavadní firmware, je-li jiný, zavře své soubory bez zápisu (state_load
     * s NULL). Nastaví `g_unicard.fw` a `g_unicard.connected` přímo (bez
     * kontroly runtime, bez přepnutí Quick Disku: ten nese vlastní snapshot).
     * Připojená karta dostane blok (`blob` NULL = stav po zapnutí bez zápisu
     * na SD), odpojená stav po zapnutí.
     * @param fw Firmware (dostupný na stroji).
     * @param connected Připojení ze snapshotu.
     * @param blob Blok stavu, nebo NULL.
     * @param len Délka bloku.
     * @return Výsledek state_load (0 obnoveno, 1 chybí soubor nebo adresář na
     *         hostiteli, -1 blok neplatný: karta ve stavu po zapnutí); 0 u odpojené
     *         karty a firmwaru bez state_load.
     * @pre Emu vlákno, emulace v pauze; kořen SD nastavený.
     */
    extern int unicard_state_apply ( const st_UNICARD_FW_DESC *fw, en_UNICARD_CONNECTION connected, const uint8_t *blob, size_t len );

    /**
     * @brief Jako unicard_state_apply(), s připojením karty z doby před načtením.
     *
     * unicard_state_apply() je toto volání s @p prev_connected rovným
     * `g_unicard.connected`. Načtení snapshotu nastaví `g_unicard.connected`
     * dřív, proto předá připojení z doby před načtením samo. Jen když stav
     * kartu zapíná (@p prev_connected odpojená, @p connected připojená)
     * a nepřehrává se záznam vstupů, dostane prázdná mechanika Quick Disku
     * typu UNICARD obraz karty ze stavu (unicard_host_qd_state_sync()):
     * snapshot Quick Disku se načítá dřív a otevřel ji, když karta ještě
     * připojená nebyla (E24c C).
     * @param fw Firmware (dostupný na stroji).
     * @param prev_connected Připojení karty před načtením.
     * @param connected Připojení ze snapshotu.
     * @param blob Blok stavu, nebo NULL.
     * @param len Délka bloku.
     * @return Jako unicard_state_apply().
     * @pre Jako unicard_state_apply().
     */
    extern int unicard_state_apply_ex ( const st_UNICARD_FW_DESC *fw, en_UNICARD_CONNECTION prev_connected,
                                        en_UNICARD_CONNECTION connected, const uint8_t *blob, size_t len );

    /**
     * @brief Smíření karty po načtení snapshotu: volba Quick Disku uživatele (E25 P1, N13).
     *
     * Snapshot, který kartu připojí, ji připojí mimo unicard_set_connected():
     * převzetí Quick Disku kartou (unicard_qd_card_take()) se nevolá a volba
     * uživatele z doby před načtením by se při odpojení karty nevrátila.
     * Převzetí se pozná podle mechaniky před načtením a po něm (E26 N13),
     * ne podle připojení karty: když karta teď připojená je a drží Quick
     * Disk (připojený typu UNICARD), ale před načtením ho nedržela (karta
     * odpojená, nebo připojená s Quick Diskem uživatele), uloží se jako
     * volba uživatele připojení a typ Quick Disku z doby před načtením
     * a připnou se do INI (jako při převzetí). Mechanika, kterou karta
     * držela už před načtením, si nechá dosavadní volbu uživatele. Jinak
     * nic. Mechaniky FDD karty se tu neřeší: snapshot vložená média FDD
     * nemění, vlastnictví karty se po načtení ověřuje proti skutečnému
     * médiu (unicard_card_fdc_valid()).
     * @param prev_card_connected 1 = karta byla před načtením připojená.
     * @param qd_connected `g_qdisk.connected` před načtením.
     * @param qd_type `g_qdisk.type` před načtením.
     * @pre Emu vlákno v pauze, po handlerech všech komponent (snapshot_mgr.c).
     * @post Odpojení karty vrátí Quick Disk do stavu před načtením.
     */
    extern void unicard_after_snapshot_load ( int prev_card_connected, unsigned qd_connected, unsigned qd_type );

    /**
     * @brief Příspěvek karty do otisku stavu stroje (machine_hash, část `unicard`).
     *
     * Připojení, identifikátor firmwaru a blok stavu (unicard_state_blob()).
     * Dva stejné stavy karty dávají stejný příspěvek.
     * @param cs Rozpracovaný SHA-256.
     */
    extern void unicard_state_hash ( GChecksum *cs );

    /**
     * @brief Zavádí se manažer karty přes Quick Disk se zavaděčem `mzfloader.mzq`?
     *
     * Ano s každou připojenou kartou: zavaděč `mzfloader.mzq` mají všechny
     * firmwary, uc3 0.37 vedle zavaděče SROM bez ohledu na volbu boot_srom
     * (E18). Bez připojené karty Quick Disk na zavaděč Unicard přepnout nejde.
     * @return 1 ano, 0 ne.
     */
    extern int unicard_qd_loader_available ( void );

    /**
     * @brief Obsluhuje připojená karta zápis na porty mimo 50h až 53h (st_UNICARD_FW_DESC.port_write)?
     *
     * Pro tabulku vlastníků sběrnice (uc3 0.37 SROM, uc3 0.26 na MZ-1500 banka RAM disku 0A9h).
     * @return 1 ano, 0 ne (i odpojená karta).
     */
    extern int unicard_has_port_write ( void );

    /**
     * @brief RAM disk emulátoru na portech E9h až EBh a F8h až FAh (MZ-1R18) pro modul firmwaru.
     *
     * RAM disk karty (`ramdisc.cfg`) zastupuje v emulátoru MZ-1R18 (rozhodnutí
     * R4 projektu): modul se tak dozví, jestli karta "má obraz", a přečte jeho
     * začátek. Obsah RAM disku nemění.
     * @param buf Výstup: prvních `len` bajtů banky 0 (může být NULL, pak se nečte).
     * @param len Počet bajtů (nejvýš velikost banky).
     * @return 1 = MZ-1R18 je připojený (a `buf` vyplněný), 0 = není nebo ho stroj nemá.
     * @pre Emu vlákno.
     */
    extern int unicard_host_ramdisk_peek ( uint8_t *buf, unsigned len );

    /**
     * @brief Řadič FDC spravovaný kartou (managed_fdc) pro modul firmwaru: registr stopy a mechanika 0.
     *
     * Řadič karty zastupuje WD279x emulátoru (rozhodnutí R4); modul se tak
     * dozví stav, podle kterého firmware odpovídá na čtení registru stopy.
     * Stav řadiče nemění.
     * @param track Výstup: registr stopy, jak ho čte CPU (po převodu sběrnice řadiče); může být NULL.
     * @param drive0_mounted Výstup: 1 = v mechanice 0 je obraz, 0 = prázdná; může být NULL.
     * @return Dolní bajt portu registru stopy (0D9h u FDC0, 59h u FDC1), 0 = karta
     *         žádný řadič nespravuje nebo spravovaný řadič není připojený.
     * @pre Emu vlákno.
     */
    extern uint8_t unicard_host_fdc_track ( uint8_t *track, int *drive0_mounted );

    /**
     * @brief Karta stáhla signál /RESET: reset stroje vyvolaný emulovaným hardwarem.
     *
     * Pro moduly firmwaru (uc3 0.37: BOOT, GDGSYNC). Reset proběhne před další
     * instrukcí mimo záznam vstupů (mzarch_main_hw_reset_request()), takže je
     * při přehrání záznamu ve stejném bodě; reset pak zavolá i unicard_reset().
     * @pre Emu vlákno (obsluha portu karty).
     */
    extern void unicard_machine_reset_request ( void );

    /**
     * @brief Počet volání unicard_machine_reset_request() od startu programu (pro testy).
     * @return Počet.
     */
    extern unsigned unicard_machine_reset_request_count ( void );

    /**
     * @brief Zápis procesoru na port karty 50h až 53h.
     *
     * Předá bajt modulu firmwaru (zrcadla 52h a 53h jen s `mirror_ports`)
     * a přidá čekací takty karty (st_UNICARD_FW_DESC.port_wait), mimo přístup
     * debuggeru.
     * @param port Celá adresa portu.
     * @param data Bajt.
     * @pre Emu vlákno, karta připojená.
     */
    extern void unicard_write_byte ( uint16_t port, uint8_t data );

    /**
     * @brief Čtení procesoru z portu karty 50h až 53h.
     *
     * Bajt vrátí modul firmwaru (zrcadla 52h a 53h jen s `mirror_ports`, jinak
     * 00h); přidá čekací takty karty (st_UNICARD_FW_DESC.port_wait), mimo
     * přístup debuggeru.
     * @param port Celá adresa portu.
     * @return Bajt na sběrnici.
     * @pre Emu vlákno, karta připojená.
     */
    extern uint8_t unicard_read_byte ( uint16_t port );

    /**
     * @brief Aktuální čas pro RTC Unicardu (příkazy RTCGETD / RTCGETT).
     *
     * Mimo záznam a přehrání vstupů je to místní čas hostitele; při záznamu
     * a přehrání čas ze základu záznamu + emulovaného času
     * (replay_rtc_now()), aby přehrání vidělo stejné hodiny.
     *
     * @param[out] rtc Složky času (rok celý, měsíc 1-12).
     * @pre Emu vlákno.
     */
    extern void unicard_read_rtc ( st_UNICARD_RTC *rtc );

    /**
     * @brief Aktuální čas UTC hostitele pro hodiny karty (NTP firmwaru 0.37).
     *
     * Mimo záznam a přehrání vstupů je to systémový čas hostitele; při
     * záznamu a přehrání UTC ze základu záznamu a posunu pásma v manifestu +
     * emulovaného času (replay_rtc_utc_now()), stejné jako u unicard_read_rtc().
     *
     * @return Sekundy od 1. 1. 1970 UTC.
     * @pre Emu vlákno.
     */
    extern int64_t unicard_read_rtc_utc ( void );





    /**
     * @brief Vloží nebo vysune obraz diskety na příkaz emulovaného správce Unicard.
     *
     * Míří na řadič spravovaný Unicard API (bez něj nedělá nic). Cesta se
     * převádí vůči kořeni SD karty; cesta mimo kořen nebo neexistující soubor
     * mechaniku nezmění (záznam na stderr). Vložení i vysunutí provede
     * unicard_fdc_mount_host() (firmware uc1, E24b G4): cesta karty nejde do
     * INI ani do historie naposledy vložených médií, karta mechaniku drží
     * (s Read-only SD obraz v paměti) a odpojení karty ji vrátí uživateli.
     * Soubor, který existuje, ale nejde otevřít (není platný DSK), vrátí
     * mechaniku uživateli (E24c D). Platí pravidla sdíleného obrazu (fdc.h).
     *
     * Výměnu obrazu provede pod device_state_lock(): uvolňuje paměť mechaniky
     * (jméno, identita souboru), kterou UI čte pod týmž zámkem. Zámek si vezme
     * sama, pokud ho volající vlákno ještě nedrží (device_state_lock_held()).
     *
     * @param drive_id Mechanika (0..3).
     * @param filepath Cesta na SD kartě (UTF-8); "" = vysunout.
     * @pre Emu vlákno. UI vlákno pod zámkem na emu vlákno nečeká
     *      (device_request.h), takže čekání na zámek skončí.
     */
    extern void unicard_fdc_mount ( uint8_t drive_id, char *filepath );

    /**
     * @brief Cesta k obrazu DSK v mechanice řadiče spravovaného Unicard API.
     * @param drive_id Mechanika (0..3).
     * @return Cesta (vlastní ji FDC, platí do výměny obrazu), NULL když
     *         Unicard žádný řadič nespravuje nebo mechanika nemá obraz.
     * @pre Emu vlákno.
     */
    extern const char* unicard_managed_fdc_dsk_filepath ( int drive_id );

    /**
     * @brief Vloží do řadiče spravovaného Unicard API obraz zadaný cestou hostitele, nebo mechaniku vysune.
     *
     * Pro moduly firmwaru, které cestu na SD vyhodnocují samy (unicard_ff).
     * Do historie naposledy vložených médií se nezapisuje a cesta se nezapíše
     * do INI (fdc_mount_dskfile_keep_cfg(), vysunutí fdc_umount_keep_cfg()):
     * INI drží obraz uživatele, unicard_host_fdc_release() ho vrátí. Zámek
     * stavu zařízení jako unicard_fdc_mount().
     * Karta od té chvíle mechaniku v tomto řadiči drží (vložený obraz, nebo
     * prázdnou mechaniku po vysunutí); když obraz nejde otevřít (není platný
     * DSK), dostane mechaniku zpět uživatel jako po unicard_host_fdc_release()
     * (E24c D). S Read-only SD se obraz vloží s vynuceným DISCARD
     * (fdc_mount_dskfile_keep_cfg_discard()). Když ji karta držela
     * v jiném řadiči (změna Managed FDC), tam ji nejdřív vrátí uživateli
     * (E24 F1).
     * Mechaniku uživatele (karta ji nedrží) s obrazem, jehož změny nejde
     * uložit (fdc_drive_save_before_release()), karta nepřevezme: nic se
     * nezmění, mechanika zůstane uživateli i se změnami a funkce vrátí -1
     * (media-unsaved M1; dřív se změny ztratily). Moduly uc3 pak MOUNT
     * ukončí chybou jako u chybějící konfigurace jednotky. Totéž platí
     * pro obraz, který do mechaniky vložila karta (režim cached podle
     * nastavení mechaniky): MOUNT jiného obrazu ani vysunutí ho se změnami,
     * které nejde uložit, nezavře (rc-save2 F3).
     * @param drive_id Mechanika (0..3).
     * @param host_path Úplná cesta k DSK na hostiteli (UTF-8); NULL nebo "" = vysunout.
     * @return 1 = řadič existuje a příkaz se provedl, 0 = Unicard žádný řadič
     *         nespravuje, mechanika mimo 0..3 nebo emulátor končí; -1 =
     *         obraz v mechanice (uživatele nebo karty) má změny, které nejde
     *         uložit (nic se nezměnilo).
     * @pre Emu vlákno.
     */
    extern int unicard_fdc_mount_host ( uint8_t drive_id, const char *host_path );

    /**
     * @brief Vrátí mechaniku, kterou karta drží, do nastavení uživatele (obraz z INI, jinak prázdná).
     *
     * Pro moduly, které mechaniku obsadily unicard_fdc_mount_host() (INI drží
     * obraz uživatele). Řadič je ten, ve kterém karta mechaniku drží, ne
     * aktuální Managed FDC (E24 F1). Mechanika, kterou karta nedrží (nikdy,
     * nebo do ní mezitím zasáhl uživatel, F3), se nezmění. Do historie médií
     * se nezapisuje. Když obraz uživatele z INI chybí nebo nejde otevřít,
     * mechanika zůstane prázdná a INI se nezmění (E24c E). Při ukončení
     * emulátoru nic nedělá.
     * @param drive_id Mechanika (0..3).
     * @return 1 provedeno (i když nebylo co vracet), 0 ne (mechanika mimo
     *         0..3, emulátor končí).
     * @pre Emu vlákno.
     */
    extern int unicard_host_fdc_release ( uint8_t drive_id );

    /**
     * @brief Vloží do Quick Disku emulátoru obraz karty, nebo ho vrátí uživateli.
     *
     * Karta, která zavádí zavaděčem SROM (card_boot_loader s boot_srom_active,
     * E18): s cestou Quick Disk typu UNICARD s obrazem karty (zápis přímo do
     * souboru, ochrana jen podle souboru, INI beze změny), NULL po obrazu
     * karty: Quick Disk se vrátí na MZ-1F11 podle nastavení (zavaděč
     * `mzfloader.mzq`, který uživatel zvolil v menu, zůstává). Když uživatel
     * po převzetí kartou zvolil Quick Disk sám (mechanika už není typu
     * UNICARD), jeho volba platí do příštího zapnutí karty: obraz karty se
     * nevloží a výsledek je 0 (E24 F4). Převzetí kartou nechá v INI připojení
     * a typ uživatele, vrácení je obnoví (E24 F6). Zavádění přes
     * Quick Disk (ostatní firmwary, 0.37 bez boot_srom): mechanika typu UNICARD
     * dostane obraz karty místo zavaděče, NULL: zase zavaděč (reset MZ ho pak
     * znovu nevkládá, dokud je obraz karty, unicard_reset()); mechaniku, kterou
     * uživatel po převzetí přepnul sám (není typu UNICARD), nechá a výsledek
     * je 0 (E24b G3). Obraz uživatele se změnami, které nejde uložit, karta
     * nepřevezme: zůstane v mechanice a výsledek je 0 (rc-save2 F3; dřív se
     * zavřel bez kontroly). Do historie médií se nezapisuje. Při
     * přehrání záznamu se zachová jméno obrazu ze záznamu, je-li to tentýž
     * soubor vůči kořeni SD.
     * @param host_path Úplná cesta k obrazu MZQ na hostiteli, NULL = bez obrazu.
     * @return 1 = obraz je vložený, 0 = ne.
     * @pre Emu vlákno.
     */
    extern int unicard_host_qd_attach ( const char *host_path );

    /**
     * @brief Obraz Quick Disku karty pro qdisk_open() (mechanika typu UNICARD).
     *
     * U firmwaru se zavaděčem na Quick Disku má obraz karty přednost před zavaděčem.
     * @return Cesta, NULL = karta obraz nemá (nebo není připojená).
     */
    extern const char* unicard_card_qd_path ( void );

    /**
     * @brief Vloží obraz karty do druhé mechaniky Quick Disk emulátoru, nebo ji vyprázdní.
     *
     * Pro firmware, jehož Quick Disk je na vlastních portech vedle vestavěné
     * mechaniky stroje (qdisk_aux_open(); mapa portů stroje ji obsluhuje jen
     * s obrazem). Obraz se otevře pro čtení i zápis, zápis jde rovnou do
     * souboru a ukončí osu historie (`unicard_sd`). Hlavní mechaniky
     * (g_qdisk) ani INI se netýká, do historie médií se nezapisuje.
     * Odpojená karta: mechanika se jen vyprázdní.
     * @param host_path Úplná cesta k obrazu MZQ na hostiteli, NULL = vyprázdnit.
     * @return 1 = obraz je vložený, 0 = ne.
     * @pre Emu vlákno.
     */
    extern int unicard_host_qd_aux_attach ( const char *host_path );

    /**
     * @brief Připíše do bloku stavu karty stav druhé mechaniky (SIO, hlava; bez obrazu a cesty).
     *
     * Formát: bajt připravenosti, ukazatele registrů (2), WR (2 x 8), RR (2 x 3),
     * status, pozice hlavy (32 bitů), součet (16 bitů).
     * @param out Výstup.
     */
    extern void unicard_host_qd_aux_state_put ( GByteArray *out );

    /**
     * @brief Přečte stav druhé mechaniky (unicard_host_qd_aux_state_put()) a nastaví ho.
     *
     * Obraz musí modul vložit předem (unicard_host_qd_aux_attach()); bez
     * vloženého obrazu se stav jen přeskočí.
     * @param r Kurzor bloku stavu.
     * @return 1 = stav byl uložený s obrazem, 0 = bez obrazu nebo chyba čtení (r->err).
     */
    extern int unicard_host_qd_aux_state_get ( struct st_UNICARD_STATE_R *r );

    /**
     * @brief Zapíše do bloku stavu karty stav stopy QDF druhé mechaniky (qdisk_aux_track_io_get()).
     *
     * Rozšíření emulátoru (E4b qd-lib, firmware QDF nezná): 2x u64 času,
     * režim, pohyb hlavy, CRC vysílače a přijímače a jejich pomocné bajty;
     * u obrazu MZQ i bez obrazu se zapíše také (pevná délka).
     * @param out Výstup.
     */
    extern void unicard_host_qd_aux_track_put ( GByteArray *out );

    /**
     * @brief Přečte stav stopy QDF druhé mechaniky (unicard_host_qd_aux_track_put()) a nastaví ho.
     * @param r Kurzor bloku; NULL = blok bez stavu stopy (starší verze): vynulovat.
     * @post Při chybě čtení (r->err) se stav stopy vynuluje.
     */
    extern void unicard_host_qd_aux_track_get ( struct st_UNICARD_STATE_R *r );

    /**
     * @brief Vymění obraz Quick Disku karty v hlavní mechanice (strana obrazu, E9d).
     *
     * Jako unicard_host_qd_attach() s cestou, navíc při přehrání záznamu
     * vstupů jméno obrazu (pole `filename`, je v otisku stavu) dostane
     * stejnou předponu jako jméno ze záznamu: obraz z jiného kořene SD
     * dává po výměně týž otisk. Stav SIO mechaniky se nemění, hlava je na
     * začátku obrazu.
     * @param host_path Úplná cesta k novému obrazu MZQ na hostiteli (ne NULL).
     * @return 1 = obraz je vložený, 0 = ne (mechanika je pak bez obrazu karty).
     * @pre Emu vlákno; karta obraz v hlavní mechanice má (unicard_card_qd_path()).
     */
    extern int unicard_host_qd_swap ( const char *host_path );

    /**
     * @brief Obnova stavu karty (state_load modulu): hlavní mechanika dostane obraz karty ze stavu.
     *
     * Nastaví cestu obrazu karty (unicard_card_qd_path_set()). Je-li Quick
     * Disk typu UNICARD a nese obraz z jiného souboru (podle identity souboru,
     * ne jména), vloží obraz ze stavu (unicard_host_qd_attach()); obraz
     * z paměti (přehrání záznamu vstupů) nemění. Prázdnou mechaniku mění jen
     * tehdy, když stav kartu zapíná mimo přehrávání záznamu
     * (unicard_state_apply_ex(), E24c C); mechaniku vysunutou uživatelem
     * nebo přehráním nechá prázdnou. Poloha hlavy a bity
     * HEAD_HOME a SYNC se zachovají (snapshot Quick Disku je obnovil dřív).
     * Snapshot Quick Disku vložené médium nemění, takže bez toho by po
     * výměně strany (E9d) zůstala v mechanice strana z doby po uložení.
     * @param host_path Úplná cesta obrazu karty ze stavu, NULL = karta obraz nemá.
     * @return 1 = obraz se vložil znovu, 0 = nic se neměnilo.
     * @pre Emu vlákno; snapshot Quick Disku je už načtený.
     */
    extern int unicard_host_qd_state_sync ( const char *host_path );

    /**
     * @brief Vymění obraz karty ve druhé mechanice Quick Disk se zachováním stavu SIO (E9d).
     *
     * Jako unicard_host_qd_aux_attach(), ale registry SIO zůstanou (firmware
     * při výměně obrazu SIO neinicializuje); hlava je na začátku obrazu.
     * @param host_path Úplná cesta k novému obrazu MZQ na hostiteli (ne NULL).
     * @return 1 = obraz je vložený, 0 = ne (mechanika je pak prázdná).
     * @pre Emu vlákno.
     */
    extern int unicard_host_qd_aux_swap ( const char *host_path );

    /**
     * @brief Zápis WR5 kanálu B do SIO mechaniky Quick Disk (hák z qdisk.c).
     *
     * Předá zápis modulu firmwaru (st_UNICARD_FW_DESC.qd_wr5b), jen když
     * mechanika nese obraz karty: druhá mechanika vždy, hlavní jen typu
     * UNICARD s obrazem karty (unicard_card_qd_path()), ne se zavaděčem ani
     * s obrazem uživatele. Bez připojené karty nebo háku nic.
     * @param aux 1 = druhá mechanika (qdisk_aux_*), 0 = hlavní (g_qdisk).
     * @param wr5 Zapsaná hodnota.
     * @pre Emu vlákno (zápis na port).
     */
    extern void unicard_qd_wr5b ( int aux, uint8_t wr5 );

    /**
     * @brief Konec snímku emulace: per-frame hák modulu firmwaru (st_UNICARD_FW_DESC.frame).
     *
     * Volá se z mzarch.c na konci každého snímku; bez připojené karty nebo
     * háku nic. Snímky běží jen s emulací, takže odpočty modulu jsou
     * deterministické (záznam a přehrání vstupů).
     * @pre Emu vlákno; nesmí vést k přístupu na porty (konec snímku).
     */
    extern void unicard_on_screen_done ( void );

    /**
     * @brief Výsledek unicard_rkey_shell().
     */
    typedef enum en_UNICARD_RKEY {
        UNICARD_RKEY_OK = 0,            /**< Kódy předány firmwaru; výstupy platí. */
        UNICARD_RKEY_NOT_CONNECTED = -1,/**< Karta není připojená. */
        UNICARD_RKEY_NO_QUEUE = -2      /**< Firmware karty frontu vzdálených kláves nemá (st_UNICARD_FW_DESC.rkey_shell NULL). */
    } en_UNICARD_RKEY;

    /**
     * @brief Vloží kódy do fronty vzdálených kláves karty (příkaz RKEY) jako shell karty.
     *
     * Předá požadavek háčku modulu firmwaru (st_UNICARD_FW_DESC.rkey_shell);
     * délku fronty a chování při plné frontě určuje modul. Vnější vstup:
     * volá ho nástroj MCP `emu_unicard_rkey` (příkaz dbgapi
     * DBGAPI_CMD_UNICARD_RKEY, záznam vstupů ho ukládá a přehrává).
     * @param clear 1 = nejdřív vyprázdnit frontu.
     * @param codes Kódy (smí být NULL při `count` 0).
     * @param count Počet kódů.
     * @param added Výstup (smí být NULL): kolik kódů fronta přijala (jen při UNICARD_RKEY_OK).
     * @param queued Výstup (smí být NULL): kolik kódů čeká po operaci (jen při UNICARD_RKEY_OK).
     * @param capacity Výstup (smí být NULL): délka fronty (jen při UNICARD_RKEY_OK).
     * @return en_UNICARD_RKEY; při chybě se stav karty nemění.
     * @pre Emu vlákno.
     */
    extern en_UNICARD_RKEY unicard_rkey_shell ( int clear, const uint8_t *codes, size_t count, size_t *added, unsigned *queued, unsigned *capacity );

    /**
     * @brief Nastaví automatickou výměnu obrazu Quick Disku karty (st_UNICARD.qd_auto_change).
     *
     * Uplatní se hned (rozhoduje modul při uplynutí odpočtu); do INI se
     * hodnota zapíše při ukončení emulátoru (handler prvku).
     * @param enabled 0 = vypnuto, jinak zapnuto.
     * @pre Emu vlákno (zásah unicard_request_set_qd_auto_change()).
     */
    extern void unicard_set_qd_auto_change ( int enabled );

    /**
     * @brief Je zapnutá automatická výměna obrazu Quick Disku karty?
     * @return 1 ano, 0 ne.
     */
    extern int unicard_get_qd_auto_change ( void );

    /**
     * @brief Nastaví zavádění manažeru zavaděčem karty SROM (st_UNICARD.boot_srom).
     *
     * Volá ho ROM Disk při změně stavu (romdisk_set_state(): stav Unicard
     * = 1, jinak 0); jinde jen testy. Uplatní se při příštím resetu MZ nebo
     * připojení karty (změna za běhu nic nepřerušuje); do INI se zapíše
     * hned. Zápis proběhne pod device_state_lock() (menu čte volbu pod týmž
     * zámkem): drží-li ho volající (zásah z menu), použije se, jinak ho
     * funkce vezme a pustí.
     * @param enabled 0 = vypnuto (výchozí), jinak zapnuto.
     * @pre Emu vlákno.
     * @post st_UNICARD.boot_srom a prvek INI odpovídají @p enabled.
     */
    extern void unicard_set_boot_srom ( int enabled );

    /**
     * @brief Háček, kterým unicard_init() nechá rozhodnout o `[UNICARD] boot_srom` ze staršího INI.
     * @param ini_boot_srom Hodnota z INI (0 / 1).
     * @return Hodnota st_UNICARD.boot_srom, kterou karta převezme.
     */
    typedef int ( *unicard_boot_srom_ini_hook_t ) ( int ini_boot_srom );

    /**
     * @brief Zaregistruje háček pro volbu `[UNICARD] boot_srom` při startu (ROM Disk, romdisk_init()).
     *
     * Bez háčku (stroj bez ROM disku) platí hodnota z INI jako dřív.
     * @param hook Háček, NULL = žádný.
     * @pre Emu vlákno při startu, před unicard_init().
     */
    extern void unicard_set_boot_srom_ini_hook ( unicard_boot_srom_ini_hook_t hook );

    /**
     * @brief Je zapnuté zavádění manažeru zavaděčem karty SROM (volba)?
     * @return 1 ano, 0 ne.
     */
    extern int unicard_get_boot_srom ( void );

    /**
     * @brief Nastaví skrývání prázdné mechaniky A před IPL (st_UNICARD.fdc_hide_empty).
     *
     * Uplatní se při příštím resetu MZ nebo připojení karty; do INI se
     * zapíše hned. Zápis pod device_state_lock() jako unicard_set_boot_srom().
     * @param enabled 0 = vypnuto (výchozí), jinak zapnuto.
     * @pre Emu vlákno (zásah unicard_request_set_fdc_hide_empty(), MCP, převod
     *      staršího INI).
     * @post st_UNICARD.fdc_hide_empty a prvek INI odpovídají @p enabled.
     */
    extern void unicard_set_fdc_hide_empty ( int enabled );

    /**
     * @brief Je zapnuté skrývání prázdné mechaniky A před IPL (volba)?
     * @return 1 ano, 0 ne.
     */
    extern int unicard_get_fdc_hide_empty ( void );

    /**
     * @brief Platí do příštího resetu MZ skrývání prázdné mechaniky A? (st_UNICARD.fdc_hide_empty_active)
     * @return 1 ano, 0 ne.
     */
    extern int unicard_get_fdc_hide_empty_active ( void );

    /**
     * @brief Má volba skrývání prázdné mechaniky A smysl? (připojená karta s firmwarem, který to dělá)
     * @return 1 ano, 0 ne (menu volbu zašedí, MCP ji přijme, ale bez účinku).
     */
    extern int unicard_fdc_hide_empty_available ( void );

    /**
     * @brief Skryje karta po příštím resetu MZ řadič FDC0 před detekcí FD v IPL (`@???FD`)? (rozbor ROM disku, plán R3)
     *
     * Předpověď podle stavu, který platí po resetu: připojená karta
     * s firmwarem, který mechaniku skrývá (st_UNICARD_FW_DESC.fdc_hide_empty),
     * zapnutá volba st_UNICARD.fdc_hide_empty (resetem se z ní stane
     * fdc_hide_empty_active), karta spravuje FDC0 (IPL čte registr stopy
     * jen na 0D9h) a FDC0 je připojený. Pak karta řadič skryje s prázdnou
     * mechanikou A; s obrazem v ní jen podle st_UNICARD_FW_DESC.fdc_hide_drive_a.
     * Na SD nic nečte, stav karty nemění.
     * @return 1 = skryje, 0 = neskryje, -1 = mechanika A má obraz a firmware
     *         ještě nezjistil, jestli je na SD `/unicard/fd0disabled.cfg`.
     * @pre Emu vlákno, nebo vlákno UI pod device_state_lock().
     */
    extern int unicard_fdc_ipl_hide_predict ( void );

    /**
     * @brief Platí do příštího resetu MZ zavádění zavaděčem SROM? (st_UNICARD.boot_srom_active)
     *
     * Modul firmwaru se zavaděčem SROM podle ní zavaděč podává nebo ne.
     * @return 1 ano, 0 ne.
     */
    extern int unicard_get_boot_srom_active ( void );

    /**
     * @brief Zapojí nebo vytáhne síťový kabel karty (st_UNICARD.net_cable).
     *
     * Nastaví i prvek INI (emu_settings_get vidí novou hodnotu) a vrstvu sítě
     * hostitele (unicard_net_host_set_cable(): změna = fakt LINK pro modul).
     * Do INI se hodnota zapíše při ukončení emulátoru.
     * @param cable 0 = vytažený, jinak zapojený.
     * @pre Emu vlákno (zásah unicard_request_set_net_cable(), dbgapi SETTINGS_SET).
     */
    extern void unicard_set_net_cable ( int cable );

    /**
     * @brief Je síťový kabel karty zapojený?
     * @return 1 ano, 0 ne.
     */
    extern int unicard_get_net_cable ( void );

    /**
     * @brief Hodnota starého klíče `net_allow_loopback` (st_UNICARD.net_allow_loopback).
     * @return Po startu vždy 0 (hodnota 1 se migruje do `net_allow`).
     */
    extern int unicard_get_net_allow_loopback ( void );

    /**
     * @brief Nastaví jeden klíč pravidel sítě (`net_profile`, `net_allow`, `net_deny`).
     *
     * Neplatná hodnota se odmítne celá a zůstane poslední hodnota. Platná
     * hodnota se zapíše do prvku INI (bez mezer na okrajích; do souboru při
     * ukončení emulátoru) a pravidla předají vrstvě hostitele
     * (unicard_net_host_set_policy(): platí hned, spojení, která neprojdou,
     * se ukončí). Jsou-li jiné klíče z INI neplatné, síť zůstane vypnutá
     * (unicard_get_net_rules_error()).
     * @param key Jméno prvku v `[UNICARD]`.
     * @param value Nová hodnota (NULL = prázdná).
     * @param[out] err Při -1 nový text chyby anglicky (g_free); smí být NULL.
     * @return 0 = nastaveno, -1 = neplatná hodnota, -2 = klíč nepatří k pravidlům sítě.
     * @pre Emu vlákno (zásah unicard_request_set_net_rule(), dbgapi SETTINGS_SET).
     * @note Zápis probíhá pod device_state_lock(): drží-li ho volající (zásah
     *       z menu), použije se, jinak (MCP) ho funkce vezme sama. UI tak
     *       nikdy nečte uvolněný text prvku ani chyby (vypůjčené ukazatele
     *       unicard_get_net_rule() a unicard_get_net_rules_error()).
     */
    extern int unicard_set_net_rule ( const char *key, const char *value, char **err );

    /**
     * @brief Text klíče pravidel sítě, jak je v INI.
     * @param key `net_profile`, `net_allow` nebo `net_deny`.
     * @return Text vlastněný prvkem INI (platný do další změny), NULL = jiný klíč.
     * @pre Emu vlákno nebo vlákno UI pod device_state_lock().
     */
    extern const char *unicard_get_net_rule ( const char *key );

    /**
     * @brief Chyba pravidel sítě, kvůli které je živá síť vypnutá.
     * @return Text anglicky (vlastní karta, platný do další změny pravidel), NULL = pravidla platná.
     * @pre Emu vlákno nebo vlákno UI pod device_state_lock().
     */
    extern const char *unicard_get_net_rules_error ( void );

    /**
     * @brief Rezerva volného místa na disku SD (st_UNICARD.sd_min_free_mb).
     * @return MiB, 0 = vypnuto.
     */
    extern unsigned unicard_get_sd_min_free_mb ( void );

    /**
     * @brief Nastaví rezervu volného místa na disku SD (i prvek INI, je-li karta inicializovaná).
     * @param mb MiB (0 = vypnuto), nad UNICARD_SD_MIN_FREE_MB_MAX se ořízne.
     * @pre Emu vlákno (testy přímo).
     */
    extern void unicard_set_sd_min_free_mb ( unsigned mb );

    /**
     * @brief Nastavení virtuálního serveru DHCP z INI (`net_dhcp_ip`, `net_dhcp_netmask`,
     *        `net_dhcp_gateway`, `net_dhcp_dns`, `net_dhcp_dns2`).
     *
     * Neplatný text v INI nahradí výchozí hodnotou (s varováním při startu).
     * Čte aktuální hodnoty prvků, takže změna INI za běhu platí od příštího
     * dotazu modulu (karta: od příštího DHCP). Při přehrávání vstupů vrací
     * nastavení ze záznamu (unicard_set_net_dhcp_override()), ne z INI.
     * Modul firmwaru čte nastavení jen tímto voláním.
     * @param out Výstup.
     * @pre Po unicard_init(); emu vlákno.
     */
    extern void unicard_get_net_dhcp ( st_UNICARD_NET_DHCP *out );

    /**
     * @brief Nastavení DHCP z INI bez ohledu na přehrávání (pro manifest záznamu vstupů).
     * @param out Výstup.
     * @pre Po unicard_init(); emu vlákno.
     */
    extern void unicard_get_net_dhcp_ini ( st_UNICARD_NET_DHCP *out );

    /**
     * @brief Výchozí nastavení DHCP (hodnoty prvků `net_dhcp_*` bez INI).
     *
     * Přehrání záznamu bez klíče manifestu `unicard_net_dhcp` (starší záznam)
     * je použije místo INI.
     * @param out Výstup.
     */
    extern void unicard_get_net_dhcp_defaults ( st_UNICARD_NET_DHCP *out );

    /**
     * @brief Přehrávání vstupů: nastavení DHCP ze záznamu místo INI.
     *
     * Dokud platí, unicard_get_net_dhcp() vrací @p d (kopii), takže karta
     * při přehrání dostane od virtuálního serveru totéž co při záznamu.
     * @param d Nastavení (zkopíruje se), NULL = zase z INI.
     * @pre Emu vlákno.
     */
    extern void unicard_set_net_dhcp_override ( const st_UNICARD_NET_DHCP *d );

    /**
     * @brief Nastaví cestu obrazu Quick Disku karty bez akce na mechanice (obnova stavu ze snapshotu).
     * @param host_path Cesta, NULL nebo "" = žádný.
     */
    extern void unicard_card_qd_path_set ( const char *host_path );

    /**
     * @brief Vkládat obraz Quick Disku karty jako kopii v paměti (Read-only SD)?
     *
     * qdisk_open() podle toho otevírá obraz karty v režimu DISCARD (zápisy
     * programu zůstanou v paměti) místo DIRECT. Platí pro každé další vložení.
     * @return 1 = karta připojená a Read-only SD zapnuté, jinak 0.
     */
    extern int unicard_card_qd_discard ( void );

    /**
     * @brief Kopie média mechaniky Quick Disk karty a poloha hlavy.
     * @param aux 0 = hlavní mechanika, jinak druhá.
     * @param[out] size Velikost (0 bez média), ne NULL.
     * @param[out] pos Poloha hlavy v obrazu, může být NULL.
     * @return Nová kopie (g_free), NULL = bez média, karta nepřipojená.
     * @pre Emu vlákno.
     */
    extern uint8_t* unicard_host_qd_medium_copy ( int aux, uint32_t *size, uint32_t *pos );

    /**
     * @brief Poloha hlavy mechaniky Quick Disk karty (bajt obrazu, který přijde na řadu).
     *
     * Z háku zápisu WR5 (unicard_qd_wr5b()) je to ještě poloha před vypnutím
     * motoru: mechanika emulátoru vrací hlavu na začátek až po háku.
     * @param aux 0 = hlavní mechanika, jinak druhá.
     * @return Poloha v obrazu (0 bez média).
     * @pre Emu vlákno.
     */
    extern uint32_t unicard_host_qd_head_pos ( int aux );

    /**
     * @brief Mechanika Quick Disk karty bez média: porty zůstanou kartě, obsah dodá modul.
     *
     * Obecná "mechanika karty bez média" (firmware nemá otevřený obraz, ale
     * mechaniku nevrátil). Do mechaniky se vloží zapisovatelné médium
     * z paměti bez souboru (režim DISCARD, jméno `[unicard:no-medium]`):
     * zápisy programu zůstanou v paměti a na SD nejdou. Stav SIO, poloha
     * hlavy a synchronizace se nemění. Hlavní mechanika zůstává kartě
     * (cesta obrazu karty se nemění, bez ní dostane jméno média), takže
     * zápis WR5 dál jde modulu (unicard_qd_wr5b()). Ukončí ho další vložení
     * obrazu do téže mechaniky (attach, výměna, synchronizace po snapshotu).
     * @param aux 0 = hlavní mechanika (musí být typu UNICARD), jinak druhá.
     * @param data Obsah média (zkopíruje se), ne NULL.
     * @param size Velikost v bajtech (> 0).
     * @return 1 = vloženo, 0 = ne (mechanika beze změny, nebo prázdná při chybě alokace).
     * @pre Emu vlákno.
     */
    extern int unicard_host_qd_no_medium ( int aux, const uint8_t *data, uint32_t size );

    /**
     * @brief Média karty v zařízeních emulátoru se přestanou zapisovat na SD (zapnutí Read-only SD).
     *
     * Quick Disk karty (hlavní mechanika s obrazem karty i druhá mechanika),
     * mechaniky FDC, které karta drží s vlastním obrazem (v řadiči, kam ho
     * vložila, ne v aktuálním Managed FDC; obraz, který tam mezitím vložil
     * uživatel, ne, E24 F1 a F3), a RAM disk karty přejdou
     * do režimu kopie v paměti (DISCARD; RAM disk bez zpětného zápisu). Co
     * program zapsal dřív, už v souborech je (DIRECT) nebo se zapíše při
     * přepnutí (CACHED). Ochranu proti zápisu program nevidí. Vypnutí Read-only
     * SD média nevrací: zapisovat do souborů začnou až po novém vložení (MOUNT,
     * reset MZ, výměna strany, připojení karty).
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    extern void unicard_host_media_discard ( void );

    /**
     * @brief Připojí RAM disk karty jako overlay MZ-1R18 emulátoru, nebo overlay odpojí.
     *
     * ramdisk_std_attach_external() / ramdisk_std_detach_external(). Overlay
     * je samostatné médium karty; uživatelské médium MZ-1R18 (INI, menu, MCP)
     * se nemění a po odpojení overlay je zase aktivní (E23). Změněné bloky
     * obrazu se zapíšou po 1 s klidu (ramdisk_on_screen_done()); s Read-only
     * SD se nezapisuje nic (ramdisk_std_set_external_discard()). Při ukončení
     * emulátoru nic nedělá. Když nový obraz připojit nejde (dosavadní nejde
     * uložit, nový nejde otevřít nebo přečíst), nezmění se nic a dosavadní
     * overlay zůstane aktivní. Odpojení (@p host_path NULL, i při odpojení
     * karty) s obrazem, který nejde uložit, počká na odložený zápis a dokončí
     * ho ramdisk_on_screen_done() (E21 R07), modul si vlastnictví RAM disku
     * pamatovat nemusí. Opětovné připojení téhož obrazu (MOUNT 4) přečte
     * aktuální data (E21 N04). Zapisovatelný obraz (ne `readonly`, ne
     * Read-only SD), do jehož souboru už zapisuje jiné médium (MZ-1R18
     * uživatele, Pezik, Quick Disk, FDD; ramdisk_writer_conflict()), se
     * nepřipojí a vrátí 0 jako neotevřitelný obraz (E25b); výjimkou je
     * načtení snapshotu a start z INI (ramdisk_writers_yielding()), kde
     * médium uživatele ustoupí.
     * @param host_path Úplná cesta k obrazu MZR, NULL = vrátit MZ-1R18 podle nastavení.
     * @param mask Maska bank (podle velikosti obrazu).
     * @param readonly 1 = obraz jen pro čtení.
     * @return 1 = obraz připojený, 0 = ne (i při vrácení).
     * @pre Emu vlákno.
     */
    extern int unicard_host_ramdisk_attach ( const char *host_path, unsigned mask, int readonly );

    /**
     * @brief Obraz RAM disku, který karta odmítla připojit, protože do jeho souboru zapisuje jiné médium (E25c K2).
     *
     * Odmítnutí (unicard_host_ramdisk_attach()) nesmí být tiché: ukazuje ho
     * menu Unicard, stav MCP `media_state` a varování výsledku MCP
     * `periph_attach unicard`. Záznam platí do dalšího připojení nebo
     * odpojení obrazu RAM disku kartou, do zapnutí nebo vypnutí karty a do
     * načtení snapshotu (unicard_ramdisk_refused_clear()).
     * @return Cesta obrazu na hostiteli (vlastní modul, platí do další změny
     *         záznamu), NULL = karta obraz neodmítla.
     * @pre Emu vlákno, nebo vlákno UI pod device_state_lock().
     */
    extern const char *unicard_ramdisk_refused_path ( void );

    /**
     * @brief Zruší záznam o odmítnutém obrazu RAM disku karty (E25c K2, K3).
     *
     * Volá ho načtení snapshotu (snap_unicard_load()) na jednom místě, před
     * větvemi podle obsahu: stav karty dává snapshot (se stavem firmwaru
     * `fw_state` i bez něj), dřívější odmítnutí po něm neplatí. V režimu
     * ustoupení karta obraz neodmítá, takže se záznam při načtení znovu
     * nevytvoří.
     * @post unicard_ramdisk_refused_path() vrací NULL.
     * @pre Emu vlákno pod device_state_lock().
     */
    extern void unicard_ramdisk_refused_clear ( void );

    /**
     * @brief Zapíše hned změněné bloky RAM disku karty na SD (ramdisk_std_flush_external()).
     *
     * Pro reset MZ u firmwaru, který při resetu změny RAM disku zapisuje (uc3
     * 0.37 `emu_RAMDISC_reset`). Bez obrazu karty v MZ-1R18 nic.
     * @pre Emu vlákno.
     */
    extern void unicard_host_ramdisk_flush ( void );

    /**
     * @brief Způsob zápisu RAM disku karty na SD (ramdisk_std_set_external_writeback()).
     *
     * Modul ho nastaví po unicard_host_ramdisk_attach() podle svého firmwaru
     * (výchozí: bloky s odpočtem 50 snímků jako cache 0.37).
     * @param single_page 1 = jedna stránka 512 B (zápis při přístupu na jinou stránku).
     * @param timeout_frames Snímků klidu do zápisu.
     * @pre Emu vlákno.
     */
    extern void unicard_host_ramdisk_writeback ( int single_page, unsigned timeout_frames );

    /**
     * @brief Nastaví banku 64 KB RAM disku karty v MZ-1R18 (jako zápis na 0E9h).
     *
     * Pro firmware, jehož RAM disk má banku na jiném portu (sestavení 0.26
     * pro MZ-1500: 0A9h, 0E9h je tam PSG). Jen když MZ-1R18 nese obraz karty.
     * @param value Banka (maskuje se velikostí obrazu).
     * @pre Emu vlákno.
     */
    extern void unicard_host_ramdisk_bank ( uint8_t value );
    void unicard_ui_select_sd_root_directory(void);

    /**
     * @brief Změní SD root adresář; připojený Unicard se znovu připojí.
     *
     * Stejný adresář jako dosavadní root = nic. Připojený Unicard se
     * odpojí (zavře handly starého rootu), nastaví se nový root, a pokud
     * root nemá runtime `{SD}/unicard/`, vytvoří se; pak se Unicard znovu
     * připojí. Odpojený Unicard jen převezme nový root pro příští Connect.
     * Když by odpojení a nové připojení uvolnilo médium se změnami, které
     * nejde uložit, root zůstane a unicard_take_refused_unsaved() vrátí 1
     * (rc-save2 F3). Médium, které po nepovedeném novém připojení zůstalo
     * vložené, si změny ponechá i se souhlasem se zahozením (revize R3).
     *
     * @param dirpath Nový root (zkopíruje se; NULL nebo "" = nic).
     * @pre Emu vlákno (zásah device_request): odpojení zavírá soubory,
     *      se kterými pracuje emulovaný Unicard.
     */
    void unicard_apply_sd_root ( const char *dirpath );


    /* ------------------------------------------------------------------
     * R/O režim emulované SD karty
     *
     * Při aktivním read-only se blokují všechny modifikační operace
     * Unicard API (file write, truncate, mkdir, unlink, rename, utime,
     * file_open s write/create flagy). Operace vrátí FR_WRITE_PROTECTED
     * a vystaví per-session warning na konzoli (první výskyt info,
     * další potlačené do restartu emulátoru).
     * ------------------------------------------------------------------ */

    /**
     * Nastavení R/O režimu emulované SD karty (Read-only SD).
     *
     * Chrání soubory na SD, ne stav karty: zápisové operace Unicard API
     * selžou, jednotky karty (Quick Disk, FDD, RAM disk) obraz dostanou
     * a zapisují jen do paměti. Při zapnutí přepne média vložená kartou dřív
     * (unicard_host_media_discard()) a vystaví info zprávu do konzole.
     * Změna stavu resetuje per-session counter potlačení warningů.
     * @param readonly 0 = zápis povolen, jinak Read-only SD.
     * @pre Emu vlákno (unicard_request_set_readonly()) nebo inicializace.
     */
    extern void unicard_set_readonly ( int readonly );

    /**
     * Test aktuálního R/O stavu.
     *
     * @return  TRUE pokud je SD karta v R/O režimu.
     */
    extern int unicard_test_readonly ( void );

    /**
     * Vystavení per-session warningu o zablokované modifikační operaci.
     *
     * První volání v session vypíše g_warning, další jsou potlačené.
     * Counter se resetuje při restart emulátoru (statická proměnná v
     * .data segmentu) nebo při změně readonly flagu.
     */
    extern void unicard_warn_readonly_blocked ( void );

#define UNICARD_TEST_IS_CONNECTED ( g_unicard.connected == UNICARD_CONNECTION_CONNECTED )

/** @brief Výchozí kořen SD karty, relativní vůči konfiguračnímu adresáři
 * (unicard_get_sd_root_dirpath()). Obsahuje příponu platformy - každá
 * platforma má vlastní adresář (dřív sdílené "SD" dávalo zmatečný obsah
 * při přepínání mezi MZ-700/800/1500). */
#define UNICARD_DEFAULT_SD_ROOT     "SD-" MZ_PLATFORM_SUFFIX
#define UNICARD_DEFAULT_DIR_MODE     0775

#define UNICARD_UNIMGR_DIR                  "unicard"
    // /unicard/fd0.cfg
#define UNICARD_FDCFG_FILE1                 "/unicard/fd"
#define UNICARD_FDCFG_FILE2                 ".cfg"

#define UNICARD_UNIMGR_MZFLOADER_MZQ        "mzfloader.mzq"
#define UNICARD_UNIMGR_MZFLOADER_CFG        "mzfloader.cfg"

#ifdef __cplusplus
}
#endif

#endif /* UNICARD_H */

