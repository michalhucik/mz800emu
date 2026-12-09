/*
 * File:   unicard_fw.h
 * Author: Michal Hucik <hucik@ordoz.com>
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
 * @file unicard_fw.h
 * @brief Rozhraní modulu firmwaru karty Unicard a registr firmwarů.
 *
 * Každá emulovaná verze firmwaru je samostatný modul v adresáři
 * `fw/<id>/`. Modul obsahuje celé chování své verze (automat příkazů,
 * výpis adresáře, text verze, soubory runtime na SD) a navenek ho
 * zpřístupňuje jediným popisovačem st_UNICARD_FW_DESC. Společná vrstva
 * (unicard.c, unicard_hostfs.c, menu, snapshot, MCP) se smí rozhodovat
 * jen podle popisovače, nikdy podle konkrétní verze.
 *
 * Pravidla (devdoc/unicard/firmware-moduly.md):
 * - moduly se navzájem nevolají a nesdílejí kód chování; když dvě verze
 *   dělají totéž, kód se zkopíruje,
 * - odstranění firmwaru = smazat jeho adresář a jeho řádek v registru
 *   (unicard_fw_registry.c), přidání = nový adresář a nový řádek.
 */

#ifndef UNICARD_FW_H
#define UNICARD_FW_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>

#include <glib.h>


    /**
     * @brief Adresa portu karty, jak ji vidí modul firmwaru.
     *
     * Společná vrstva převede port Z80 na adresu (port - 50h). Zrcadla 52h
     * a 53h dostane jen modul, který je ohlásí v `mirror_ports`; ostatní
     * moduly dostávají jen 0 a 1.
     */
    typedef enum en_UNICARD_FW_ADDR {
        UNICARD_FW_ADDR_CMD = 0,        /**< Příkazový a stavový port (50h). */
        UNICARD_FW_ADDR_DATA = 1,       /**< Datový port (51h). */
        UNICARD_FW_ADDR_CMD_MIRROR = 2, /**< Zrcadlo příkazového portu (52h). */
        UNICARD_FW_ADDR_DATA_MIRROR = 3 /**< Zrcadlo datového portu (53h). */
    } en_UNICARD_FW_ADDR;


    /**
     * @brief Výsledek přístupu na volitelný port karty mimo 50h až 53h (port_read, port_write).
     *
     * Které porty mimo 50h až 53h společná vrstva modulu předá, určuje obsluha
     * portů stroje (např. mz800_iorq.c); modul rozhoduje, jestli je má v tu
     * chvíli registrované (ve firmwaru `IORDPortListAdd` / `IOWRPortListAdd`).
     */
    typedef enum en_UNICARD_FW_PORT {
        UNICARD_FW_PORT_NOT_MINE = 0, /**< Karta port nemá: přístup patří ostatním zařízením stroje (zápis smí karta jen odposlechnout). */
        UNICARD_FW_PORT_DATA = 1,     /**< Karta přístup převzala; čtení: na sběrnici dala bajt `*data`. */
        UNICARD_FW_PORT_NO_DATA = 2   /**< Karta přístup převzala, data nebudí: čtení vrátí to, co drží sběrnice MZ. Ostatní zařízení přístup nevidí. */
    } en_UNICARD_FW_PORT;


    /**
     * @brief Popisovač modulu firmwaru.
     *
     * Invarianty: `id` je v registru jedinečné a skládá se jen z malých
     * písmen, číslic, tečky a pomlčky; všechny ukazatele na funkce kromě
     * `write_ex`, `port_read`, `port_write`, `fdc_hide_drive_a`, `state_save`, `state_load`, `qd_wr5b`, `frame`,
     * `rkey_shell`, `port_wait`, `snoop_wait` a `fallback_loader` jsou neprázdné; `state_save` a `state_load` jsou obě, nebo žádná. Popisovač je konstanta s dobou
     * života programu.
     *
     * Vlákna: funkce read, write, write_ex, port_read, port_write, state_save, state_load, qd_wr5b, frame, rkey_shell, port_wait, snoop_wait, connect, disconnect, reset a runtime_*
     * volá jen emulátorové vlákno (nebo inicializace před jeho startem);
     * fdc_hide_drive_a i vlákno UI (pod device_state_lock()).
     */
    typedef struct st_UNICARD_FW_DESC {
        /** Identifikátor pro INI, snapshot, MCP a zásahy z UI (tvar "<řada>-<verze>", malá písmena, číslice, tečka, pomlčka). */
        const char *id;
        /** Jméno pro menu a hlášky; nepřekládá se. */
        const char *label;
        /** Popis runtime na SD pro dialogy a hlášky (např. "mgr V2.4 (uc1)"); nepřekládá se. */
        const char *runtime_label;
        /**
         * Hodnota starého INI klíče `fw_version` a pole `fw_emulated`
         * ve snapshotu, pod kterou se firmware ukládal před zavedením
         * registru; -1 = firmware ji nemá.
         */
        int legacy_code;

        /**
         * Porty 52h a 53h: 0 = karta na ně nereaguje (sběrnice MZ), 1 = firmware
         * je registruje a modul je dostává jako UNICARD_FW_ADDR_CMD_MIRROR
         * a UNICARD_FW_ADDR_DATA_MIRROR. Výchozí 0 (moduly, které zrcadla nemají,
         * položku nevyplňují).
         */
        int mirror_ports;

        /**
         * Karta umí zavádět sama přes své porty (port_read, port_write; uc3 0.37:
         * zavaděč SROM na F8h/F9h a A8h/A9h): 1 = ano, 0 = ne (výchozí; moduly bez
         * zavaděče SROM položku nevyplňují). Zavaděč SROM se podává jen s volbou
         * st_UNICARD.boot_srom = ROM Disk ve stavu Unicard (romdisk.h, plán R1;
         * platná do resetu MZ: unicard_get_boot_srom_active(), E18); pak Quick
         * Disk zůstává mechanikou MZ-1F11 podle nastavení. Jinak
         * (i bez SROM) společná vrstva při připojení karty přepne Quick Disk na
         * zavaděč Unicard `mzfloader.mzq` a po resetu ho vloží znovu.
         */
        int card_boot_loader;

        /**
         * Firmware při detekci FD v IPL skrývá prázdnou mechaniku A řadiče
         * FDC, který karta spravuje (registr stopy 0A5h čte FFh; uc3 0.37):
         * 1 = ano, 0 = ne (výchozí). Emulátor to dělá jen se zapnutou volbou
         * st_UNICARD.fdc_hide_empty (platná do resetu MZ:
         * unicard_get_fdc_hide_empty_active()); bez ní je řadič FDC zařízení
         * emulátoru a karta na něj nesahá.
         */
        int fdc_hide_empty;

        /**
         * Síťové rozhraní (ethernet): 1 = karta s tímto firmwarem má síť, volba
         * kabelu (st_UNICARD.net_cable) má smysl a menu ji nabízí; 0 = karta síť
         * nemá. Výchozí 0 (moduly bez sítě položku nevyplňují). Sítí hostitele
         * se modul připojuje sám (unicard_net_host.h).
         */
        int network_port;

        /**
         * @brief Existuje firmware pro daný stroj?
         * @param platform_numeric 700, 800 nebo 1500 (g_mzarch_platform_numeric).
         * @return 1 ano, 0 ne.
         */
        int ( *available_on ) ( int platform_numeric );

        /**
         * @brief Karta byla připojena (nebo firmware zvolen u připojené karty).
         *
         * Uvede repozitář do stavu po zapnutí karty. Pracovní adresář
         * nastaví na kořen SD.
         * @pre g_unicard.connected je CONNECTED.
         */
        void ( *connect ) ( void );

        /**
         * @brief Karta se odpojuje: zavře otevřené soubory a adresáře.
         *
         * Volá se i při ukončení programu a před přepnutím firmwaru.
         * Smí se volat opakovaně.
         */
        void ( *disconnect ) ( void );

        /**
         * @brief Reset stroje (signál /RESET) u připojené karty.
         */
        void ( *reset ) ( void );

        /**
         * @brief Zápis Z80 na port karty.
         * @param addr Port karty (zrcadla jen s `mirror_ports`).
         * @param data Zapisovaný bajt.
         */
        void ( *write ) ( en_UNICARD_FW_ADDR addr, uint8_t data );

        /**
         * @brief Zápis Z80 na port karty i s horním bajtem adresy (A8-A15).
         *
         * Volitelné (NULL = jen `write`). Firmware, který čte A8-A15 (uc3 0.37:
         * GDGSYNC bere hodnotu z registru B instrukce OUT (C),A), dostane
         * zápis touto cestou; společná vrstva pak `write` nevolá.
         * @param addr Port karty (zrcadla jen s `mirror_ports`).
         * @param data Zapisovaný bajt.
         * @param addr_hi Horní bajt adresy portu.
         */
        void ( *write_ex ) ( en_UNICARD_FW_ADDR addr, uint8_t data, uint8_t addr_hi );

        /**
         * @brief Čtení Z80 z portu karty.
         * @param addr Port karty (zrcadla jen s `mirror_ports`).
         * @return Bajt na sběrnici.
         */
        uint8_t ( *read ) ( en_UNICARD_FW_ADDR addr );

        /**
         * @brief Čtení Z80 z portu mimo 50h až 53h, který obsluha portů stroje předává kartě.
         *
         * Volitelné (NULL = karta takové porty nemá, společná vrstva vrátí
         * UNICARD_FW_PORT_NOT_MINE). Volá se jen s připojenou kartou.
         * @param addr Celá adresa portu (A15 až A0).
         * @param data Výstup: bajt na sběrnici (jen při UNICARD_FW_PORT_DATA).
         * @return Kdo přístup obslouží (en_UNICARD_FW_PORT).
         */
        en_UNICARD_FW_PORT ( *port_read ) ( uint16_t addr, uint8_t *data );

        /**
         * @brief Zápis Z80 na port mimo 50h až 53h, který obsluha portů stroje předává kartě.
         *
         * Volitelné (NULL = žádný). Volá se jen s připojenou kartou, před
         * zařízeními stroje na stejném portu.
         * @param addr Celá adresa portu (A15 až A0).
         * @param data Zapisovaný bajt.
         * @return UNICARD_FW_PORT_NOT_MINE = zápis dostanou i zařízení stroje (karta
         *         ho mohla jen odposlechnout); jiná hodnota = zápis převzala karta,
         *         zařízení stroje ho nevidí.
         */
        en_UNICARD_FW_PORT ( *port_write ) ( uint16_t addr, uint8_t data );

        /**
         * @brief Skryje karta řadič FDC před IPL i s obrazem v mechanice A? (rozbor ROM disku, plán R3)
         *
         * Volitelné (NULL = s obrazem v mechanice A karta řadič neskrývá). Má
         * smysl jen u firmwaru s `fdc_hide_empty`. Vrací jen to, co firmware
         * už zjistil: nic nečte ze SD a stav karty nemění, takže ji smí volat
         * i vlákno UI. Volá se jen s připojenou kartou.
         * @return 1 = skryje (uc3 0.37: `/unicard/fd0disabled.cfg` na SD), 0 = neskryje,
         *         -1 = firmware to ještě nezjistil (soubor nečetl).
         */
        int ( *fdc_hide_drive_a ) ( void );

        /**
         * @brief Uloží celý stav karty do neprůhledného bloku (snapshot, checkpoint kroku zpět, otisk stavu).
         *
         * Volitelné (NULL = modul stav neukládá; snapshot se pak chová jako před
         * zavedením bloku). Obsah a verzi formátu určuje modul (první bajt bloku
         * je verze formátu modulu). Blok nesmí obsahovat nic, co není stav
         * stroje (ukazatele, cesty na hostiteli mimo kořen SD); dva stejné stavy
         * dávají stejný blok (otisk stavu se z něj počítá). Na SD nic nezapisuje.
         * Volá se jen s připojenou kartou.
         * @param out Výstup (blok se připíše).
         */
        void ( *state_save ) ( GByteArray *out );

        /**
         * @brief Nastaví celý stav karty podle bloku z `state_save` (načtení snapshotu, krok zpět).
         *
         * Volitelné (jen spolu se `state_save`). Nejdřív zavře vše, co modul má
         * otevřené, **bez zápisu na SD** (neuložená cache se zahodí: platí stav
         * ze snapshotu). `data` NULL: stav karty hned po zapnutí (bez zápisu na
         * SD), použije se pro snapshot bez bloku nebo s jiným firmwarem. Soubory
         * a adresáře z bloku otevře znovu podle uložené cesty a pozice; obsah SD
         * se nemění.
         * @param data Blok, nebo NULL.
         * @param len Délka bloku.
         * @return 0 = stav obnoven; -1 = blok jiné verze nebo poškozený (modul je
         *         ve stavu po zapnutí); 1 = obnoven, ale některý soubor nebo
         *         adresář na hostiteli už nejde otevřít (zůstal zavřený).
         * @pre Kořen SD je nastavený (unicard_get_sd_root_dirpath()).
         */
        int ( *state_load ) ( const uint8_t *data, size_t len );

        /**
         * @brief Vytvoří chybějící soubory runtime firmwaru na SD.
         *
         * Existující soubory nepřepisuje. Adresář `{SD}/unicard/` vytvoří.
         * @param sd_root Kořen SD na hostiteli (UTF-8).
         * @return EXIT_SUCCESS, nebo EXIT_FAILURE při chybě zápisu.
         */
        int ( *runtime_install ) ( const char *sd_root );

        /**
         * @brief Patří runtime v `{SD}/unicard/` celý tomuto firmwaru?
         *
         * Odpověď "ano" jen tehdy, když jsou přítomné a konzistentní
         * všechny části runtime, podle kterých firmware svou instalaci
         * pozná (manažer, zavaděč, konfigurace zavaděče) pro aktuální stroj.
         * @param unimgr_dir Cesta k `{SD}/unicard/` (UTF-8, existuje).
         * @return 1 ano, 0 ne.
         */
        int ( *runtime_is_mine ) ( const char *unimgr_dir );

        /**
         * Jména souborů runtime v `{SD}/unicard/`, které reinicializace
         * smaže a vytvoří znovu; pole ukončené NULL.
         */
        const char * const *runtime_files;

        /**
         * @brief Náhradní zavaděč pro Quick Disk, když na SD chybí `mzfloader.mzq`.
         *
         * Může být NULL (firmware náhradní zavaděč nemá).
         * @param out_buff Výstupní buffer (obraz MZQ).
         * @param out_buff_size Velikost bufferu.
         * @return Délka obrazu MZQ, 0 = není nebo chyba.
         */
        uint32_t ( *fallback_loader ) ( uint8_t *out_buff, uint32_t out_buff_size );

        /**
         * @brief Program na MZ zapsal WR5 kanálu B SIO mechaniky Quick Disk s obrazem karty.
         *
         * Volitelné (NULL = modul o zápisech neví). Společná vrstva volá při
         * každém zápisu WR5 kanálu B (bit 7 = motor) mechaniky, která nese
         * obraz karty (unicard_qd_wr5b()): hlavní mechanika s obrazem karty
         * (unicard_card_qd_path()), nebo druhá mechanika (qdisk_aux_*). Zavaděč
         * ani obraz uživatele se nehlásí. Změny bitu 7 si modul hlídá sám proti
         * vlastní kopii registru (jako firmware), protože SIO emulátoru registry
         * nuluje i příkazem WR0, který firmware nevidí jako zápis WR5.
         * Volá se před vlastním zpracováním zápisu v SIO emulátoru.
         * @param wr5 Zapsaná hodnota WR5.
         */
        void ( *qd_wr5b ) ( uint8_t wr5 );

        /**
         * @brief Konec snímku emulace (odpočty karty v snímcích, deterministicky).
         *
         * Volitelné (NULL = modul nic nepočítá). Volá se jednou za snímek MZ
         * (unicard_on_screen_done()) jen s připojenou kartou, i v pauze ne.
         */
        void ( *frame ) ( void );

        /**
         * @brief Vzdálené klávesy pro program na MZ: příkaz shellu karty, který plní frontu příkazu RKEY.
         *
         * Volitelné (NULL = firmware frontu vzdálených kláves nemá; vložení
         * se odmítne). Chování (délka fronty, co při plné frontě, vyprázdnění)
         * určuje modul podle svého firmwaru; společná vrstva jen předá kódy
         * (unicard_rkey_shell(), nástroj MCP `emu_unicard_rkey`). Volá se jen
         * s připojenou kartou, na emulátorovém vlákně.
         * @param clear 1 = nejdřív vyprázdnit frontu, 0 = ne.
         * @param codes Kódy kláves ve frontě za sebou (smí být NULL při `count` 0).
         * @param count Počet kódů.
         * @param added Výstup: kolik kódů fronta přijala (zbytek se nevešel).
         * @param capacity Výstup: délka fronty firmwaru.
         * @return Počet kódů, které ve frontě čekají po operaci.
         */
        unsigned ( *rkey_shell ) ( int clear, const uint8_t *codes, size_t count, size_t *added, unsigned *capacity );

        /**
         * @brief Čekací takty přístupu procesoru na port karty 50h až 53h (signál /WAIT karty).
         *
         * Volitelné (NULL = karta přístup neprodlužuje; uc1 rev.60: neměřeno).
         * Společná vrstva volá při každém přístupu procesoru na port, který
         * karta obsluhuje (unicard_read_byte(), unicard_write_byte()), ne při
         * přístupu debuggeru. Skutečná karta odpovídá podle místa v hlavní
         * smyčce firmwaru, takže délka kolísá; modul vrací celé takty tak, aby
         * průměr přes mnoho přístupů seděl se změřeným průměrem (akumulátor
         * zlomku je stav modulu a patří do `state_save`, aby přehrání záznamu
         * a snapshot dávaly stejné délky).
         * @param addr Port karty (zrcadla jen s `mirror_ports`).
         * @param is_write 1 = zápis (OUT), 0 = čtení (IN).
         * @return Počet čekacích taktů T navíc proti portu bez zařízení.
         */
        unsigned ( *port_wait ) ( en_UNICARD_FW_ADDR addr, int is_write );

        /**
         * @brief Čekací takty zápisu procesoru na port mimo 50h až 53h, který firmware odposlouchává.
         *
         * Volitelné (NULL = odposlech zápis neprodlužuje). Volá ho obsluha
         * portů stroje (unicard_snoop_write_wait()), jen s připojenou kartou
         * a ne při přístupu debuggeru. Firmware uc3 0.26 až 0.36 drží /WAIT,
         * dokud zápis ze seznamu odposlouchávaných portů neobslouží (sdělení
         * vývojáře firmwaru, mail 2026-12-08).
         * @param addr Celá adresa portu (A15 až A0).
         * @return Počet čekacích taktů T navíc (0 = zápis karta neprodlužuje).
         */
        unsigned ( *snoop_wait ) ( uint16_t addr );
    } st_UNICARD_FW_DESC;


    /**
     * @brief Počet firmwarů v registru (bez ohledu na stroj).
     * @return Počet položek registru.
     */
    extern int unicard_fw_count ( void );

    /**
     * @brief Popisovač podle pořadí v registru.
     * @param index 0 .. unicard_fw_count() - 1.
     * @return Popisovač, nebo NULL mimo rozsah.
     */
    extern const st_UNICARD_FW_DESC* unicard_fw_get ( int index );

    /**
     * @brief Najde firmware podle identifikátoru.
     * @param id Identifikátor (NULL = nic).
     * @return Popisovač, nebo NULL.
     */
    extern const st_UNICARD_FW_DESC* unicard_fw_find ( const char *id );

    /**
     * @brief Najde firmware podle starého kódu (`fw_version`, `fw_emulated`).
     * @param legacy_code Kód >= 0.
     * @return Popisovač, nebo NULL.
     */
    extern const st_UNICARD_FW_DESC* unicard_fw_find_legacy ( int legacy_code );

    /**
     * @brief Výchozí firmware pro stroj (první záznam registru dostupný na stroji).
     *
     * Pořadí v registru proto určuje i výchozí volbu.
     * @param platform_numeric 700, 800 nebo 1500.
     * @return Popisovač; NULL jen když pro stroj není žádný firmware.
     */
    extern const st_UNICARD_FW_DESC* unicard_fw_default_for ( int platform_numeric );


#ifdef __cplusplus
}
#endif

#endif /* UNICARD_FW_H */
