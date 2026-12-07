/*
 * File:   romdisk.h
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
 * @file romdisk.h
 * @brief ROM Disk: kazeta SRAM/ROM na portech 0F8h až 0FAh nebo 0A8h až 0AAh (jen MZ-800).
 *
 * Zařízení se sekvenčním přístupem podle báze (`hw/22-ramdisk.md`, oddíl
 * SRAM a "ROMdisk vs RAMdisk"): IN na bázi = REWIND (ukazatel na 0), IN na
 * bázi + 1 = bajt na ukazateli a ukazatel + 1, OUT na bázi + 2 = zápis, který
 * u ROM nemá účinek. Báze je 0F8h, nebo 0A8h (propojka na kazetě). IPL po
 * resetu zkouší jen 0F8h a program zavede jen s bajtem 0 = 0A5h (zápis 0A5h
 * a zpětné čtení v `@???RD`); na 0A8h ho spustí až příkaz monitoru `EB`.
 *
 * Tři stavy (rozhodnutí Michala 2026-12-06, plán R1):
 * - ROMDISK_STATE_DISCONNECTED: porty jsou volné (MZ-1R18, nebo duch sběrnice);
 * - ROMDISK_STATE_CONNECTED: obsah dává obraz uživatele (soubor jen pro
 *   čtení); na 0F8h až 0FAh má přednost před MZ-1R18, který tam pak není.
 *   Jen se souborem, který jde použít (plán R2): menu, INI i MCP stav bez
 *   něj nepřipustí, výjimkou je snapshot (viz romdisk_snapshot_apply());
 * - ROMDISK_STATE_UNICARD: obsah podává karta Unicard (zavaděč SROM firmwaru
 *   uc3 0.37). Porty dostane karta, za ní jako dřív MZ-1R18. Zavádění kartou
 *   (st_UNICARD.boot_srom_active) se uplatní při příštím resetu MZ nebo
 *   připojení karty. Jen v tomto stavu karta smí na 0A8h, 0A9h a 0F8h až 0FAh.
 *
 * Stav ROMDISK_STATE_UNICARD nahrazuje volbu `[UNICARD] boot_srom`, typ
 * ROMDISK_STATE_CONNECTED nahrazuje typ "ROM" u MZ-1R18. Převody starších INI
 * a snapshotů popisuje romdisk.c.
 *
 * Soubor MZF (romdisk_image_is_mzf()) se při načtení převede na obraz
 * s hlavičkou SRAM, který IPL zavede (romdisk_image_from_mzf(), plán R2);
 * soubor na disku se nemění. Obraz bez převodu se bere tak, jak je.
 * S volbou `mzf_loader` (plán R4, výchozí vypnutá) se MZF převede na obraz
 * s naším zavaděčem (romdisk_image_from_mzf_loader()): IPL zavede zavaděč
 * a ten MZF jako z kazety. Běžný ROM disk nic takového neumí; jde o obraz,
 * do kterého emulátor přidal kód zavaděče.
 *
 * Velikost obrazu: nejvýš ROMDISK_IMAGE_MAX bajtů. Ukazatel je 16bitový
 * a za koncem 64 KB přeteče na 0, za koncem souboru se čte FFh. Báze šířku
 * ukazatele ani obsah za koncem paměti kazety neuvádí; obojí je model
 * emulátoru `[neověřeno]`, převzatý z typu ROM u MZ-1R18 (port 0F9h čte
 * banku 0 s 16bitovým ukazatelem, ramdisk.c).
 *
 * Vlákna: stav mění jen emu vlákno (INI při startu, zásahy romdisk_request.h,
 * MCP přes dbgapi, snapshot); UI čte pod device_state_lock().
 */

#ifndef ROMDISK_H
#define ROMDISK_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include <glib.h>

#include "mzarch/mzarch_config.h"
#include "romdisk_image.h"


    /** @brief Nejvyšší velikost obrazu ROM disku v bajtech (16bitový ukazatel, model `[neověřeno]`). */
#define ROMDISK_IMAGE_MAX       0x10000u

    /** @brief Báze portů 0F8h (IPL po resetu zkouší jen ji). */
#define ROMDISK_BASE_F8         0xF8u
    /** @brief Alternativní báze portů 0A8h (jen příkaz monitoru `E`). */
#define ROMDISK_BASE_A8         0xA8u


    /**
     * @brief Stav zařízení ROM Disk.
     */
    typedef enum en_ROMDISK_STATE {
        ROMDISK_STATE_DISCONNECTED = 0, /**< Odpojeno: porty volné (výchozí). */
        ROMDISK_STATE_CONNECTED = 1,    /**< Obraz uživatele jen pro čtení na zvolené bázi. */
        ROMDISK_STATE_UNICARD = 2,      /**< Obsah podává karta Unicard (zavaděč SROM). */
        ROMDISK_STATE_COUNT             /**< Počet stavů (není stav). */
    } en_ROMDISK_STATE;


    /**
     * @brief Kdo obslouží přístup na port (romdisk_port_read(), romdisk_port_write()).
     */
    typedef enum en_ROMDISK_PORT {
        ROMDISK_PORT_NOT_MINE = 0,  /**< ROM Disk port nemá: přístup patří dalším zařízením (MZ-1R18), jinak duch sběrnice. */
        ROMDISK_PORT_DATA = 1,      /**< Čtení: na sběrnici je bajt `*data`. */
        ROMDISK_PORT_NO_DATA = 2    /**< Přístup převzat, data nikdo nebudí (čtení vrátí ducha sběrnice). */
    } en_ROMDISK_PORT;


    /**
     * @brief Stav zařízení ROM Disk (globální g_romdisk).
     *
     * Invarianty po romdisk_init(): `filepath` není NULL ("" = bez souboru);
     * `image` má ROMDISK_IMAGE_MAX bajtů, za `image_size` jsou FFh;
     * `base` je ROMDISK_BASE_F8 nebo ROMDISK_BASE_A8; `mzf.valid` = 1 jen
     * s obrazem převedeným z MZF. Ve stavu ROMDISK_STATE_CONNECTED je
     * `image_size` > 0, kromě dvou výjimek: stav ze snapshotu s nedostupným
     * souborem a přehrání záznamu vstupů, který nese prázdný připojený
     * obraz (položka `romdisk` délky 0, romdisk_replay_begin()).
     * Paměť i řetězec patří modulu; po dobu přehrání záznamu vstupů má
     * g_romdisk vlastní kopie a obraz i cestu hostitele drží úschova
     * (romdisk_replay_begin(), romdisk_replay_end()). Obraz se čte ze
     * souboru při volbě souboru, při startu, při přechodu do stavu
     * ROMDISK_STATE_CONNECTED a při změně báze obrazu se zavaděčem
     * (romdisk_set_base()); s obrazem ze záznamu vstupů nikdy. Zařízení do
     * souboru nikdy nezapisuje.
     */
    typedef struct st_ROMDISK {
        en_ROMDISK_STATE state; /**< Stav zařízení. */
        unsigned base;          /**< Báze portů (0F8h nebo 0A8h); platí ve stavu ROMDISK_STATE_CONNECTED. */
        char *filepath;         /**< Soubor obrazu v UTF-8 (relativní vůči cfg_dir nebo absolutní), "" = žádný. */
        uint8_t *image;         /**< Obraz (ROMDISK_IMAGE_MAX bajtů). */
        uint32_t image_size;    /**< Délka obrazu: bajtů ze souboru, u MZF 9 + FSIZE převedeného obrazu (0 = bez obrazu). */
        st_ROMDISK_MZF_INFO mzf; /**< Údaje o MZF, ze kterého obraz vznikl (`valid` = 0 u obrazu bez převodu). */
        int mzf_loader;         /**< Volba: MZF převádět s naším zavaděčem (1), nebo jako dosud (0, výchozí). */
        uint16_t pointer;       /**< Ukazatel čtení (REWIND ho nuluje, čtení a zápis ho zvyšují). */
    } st_ROMDISK;

    extern st_ROMDISK g_romdisk;


    /**
     * @brief Zaregistruje modul INI `[ROMDISK]`, načte nastavení, převede starší INI a načte obraz.
     *
     * Klíče: `state` (DISCONNECTED, CONNECTED, UNICARD; chybí-li, rozhodnou
     * starší klíče), `base` (F8, A8), `filepath`. Převod starších INI:
     * MZ-1R18 s typem "ROM" (ramdisk_take_legacy_rom_path()) dá stav
     * CONNECTED se stejným souborem na bázi 0F8h; `[UNICARD] boot_srom = 1`
     * rozhodne až unicard_init() přes háček romdisk_unicard_ini_hook()
     * a dá stav UNICARD (má přednost před převedeným typem ROM).
     * @pre Emu vlákno při startu, po ramdisk_init() a před unicard_init().
     * @post g_romdisk splňuje invarianty st_ROMDISK.
     */
    extern void romdisk_init ( void );

    /**
     * @brief Uvolní paměť zařízení při ukončení emulátoru (soubor se nezapisuje).
     */
    extern void romdisk_exit ( void );

    /**
     * @brief Nastaví stav zařízení (menu, MCP).
     *
     * Do stavu ROMDISK_STATE_CONNECTED se obraz znovu načte ze souboru
     * `filepath` (MZF se převede). Bez souboru, se souborem, který nejde
     * přečíst, s prázdným souborem nebo s odmítnutým MZF se stav nezmění
     * (plán R2; chybu se souborem ohlásí baseui_error(), obraz zůstane
     * prázdný). Stav ROMDISK_STATE_UNICARD i jeho opuštění se předá kartě
     * (unicard_set_boot_srom(); prvek INI `[UNICARD] boot_srom` dál nese
     * stejnou hodnotu kvůli starším verzím emulátoru). Ukazatel se nuluje.
     * @param state Nový stav.
     * @return 0 = nastaveno; -1 = neplatný stav; -2 = stav Connected bez
     *         použitelného souboru (stav beze změny).
     * @pre Emu vlákno (zásah romdisk_request_set_state(), dbgapi).
     * @post Prvek INI `[ROMDISK] state` odpovídá stavu.
     */
    extern int romdisk_set_state ( en_ROMDISK_STATE state );

    /**
     * @brief Nastaví bázi portů (0F8h nebo 0A8h) jako jedinou operaci.
     *
     * Obraz s naším zavaděčem (`mzf.loader`) se pro novou bázi sestaví
     * znovu ze souboru `filepath` (zavaděč čte z báze + 1), a to nejdřív
     * do vlastní paměti; teprve po úspěchu se pod device_state_lock()
     * převezme obraz, báze a prvek INI a ukazatel se vynuluje.
     *
     * Když soubor nejde otevřít, přečíst nebo převést:
     * - ve stavu ROMDISK_STATE_CONNECTED se změna odmítne (-2) a zařízení
     *   zůstane beze změny (obraz, délka, `mzf`, ukazatel, báze, stav,
     *   mapování portů i INI); chybu se souborem ohlásí baseui_error();
     * - v ostatních stavech (porty obraz nečtou) se báze i INI změní,
     *   obraz bude prázdný (jen řádek v logu) a sestaví se při připojení:
     *   romdisk_set_state() i romdisk_snapshot_apply() prázdný obraz
     *   načtou ze souboru pro aktuální bázi.
     *
     * Surový obraz a MZF bez zavaděče na bázi nezávisí: změní se jen
     * mapování portů, soubor se nečte a ukazatel zůstane. Stejná báze
     * obraz ani ukazatel nemění, jen nastaví prvek INI (báze za běhu se od
     * INI může lišit: snapshot ji nastavuje bez INI). Výslovná volba souboru
     * (romdisk_set_file()) má vlastní smlouvu.
     * @param base ROMDISK_BASE_F8 nebo ROMDISK_BASE_A8.
     * @return 0 = nastaveno (i stejná báze); -1 = neplatná báze; -2 = ve stavu
     *         CONNECTED obraz se zavaděčem nejde pro novou bázi sestavit
     *         (beze změny).
     * @pre Emu vlákno (jediný zapisovatel g_romdisk).
     * @post Při 0 prvek INI `[ROMDISK] base` odpovídá bázi; jinak beze změny.
     */
    extern int romdisk_set_base ( unsigned base );

    /**
     * @brief Zvolí soubor obrazu a načte ho.
     *
     * Soubor delší než ROMDISK_IMAGE_MAX se načte jen do této délky
     * a ohlásí se varování. MZF se převede (romdisk_image_from_mzf());
     * MZF jiného typu než 01h se převede s varováním v logu (IPL ho spustí
     * jako strojový kód). Neexistující nebo prázdný soubor a odmítnuté MZF
     * dají prázdný obraz (FFh) a hlášení. Ukazatel se nuluje. Ve stavu
     * ROMDISK_STATE_CONNECTED soubor, který nejde použít (i "" bez souboru),
     * ROM Disk odpojí (stav ROMDISK_STATE_DISCONNECTED, plán R2); jiný stav
     * se nemění.
     * @param path Cesta v UTF-8 (zkopíruje se); NULL nebo "" = bez souboru.
     * @return 0 = obraz načten (i prázdný bez souboru); -1 = soubor nejde
     *         použít (obraz je prázdný, cesta se i tak uloží).
     * @pre Emu vlákno.
     * @post Prvek INI `[ROMDISK] filepath` odpovídá cestě.
     */
    extern int romdisk_set_file ( const char *path );

    /**
     * @brief Zapne nebo vypne převod MZF s naším zavaděčem (plán R4) a obraz znovu načte.
     *
     * Obraz se znovu načte ze souboru (romdisk_set_file() se stejnou
     * cestou): ve stavu ROMDISK_STATE_CONNECTED soubor, který s novou volbou
     * nejde použít (např. MZF delší než 80A5h po vypnutí volby), ROM Disk
     * odpojí. Obraz bez převodu se nemění. Ukazatel se nuluje.
     * @param on 1 = zapnout, 0 = vypnout.
     * @return 0 = obraz načten (i bez souboru); -1 = soubor s novou volbou nejde použít.
     * @pre Emu vlákno.
     * @post Prvek INI `[ROMDISK] mzf_loader` odpovídá volbě.
     */
    extern int romdisk_set_mzf_loader ( int on );

    /**
     * @brief Smí uživatel zvolit stav ROMDISK_STATE_UNICARD?
     *
     * Jen s připojenou kartou, jejíž firmware má zavaděč karty
     * (st_UNICARD_FW_DESC.card_boot_loader, uc3 0.37).
     * @return 1 ano, 0 ne.
     */
    extern int romdisk_unicard_available ( void );

    /**
     * @brief Čtení CPU z portu, který obsluha portů nabízí ROM disku.
     *
     * Stav CONNECTED: báze = REWIND (data nebudí), báze + 1 = bajt obrazu.
     * Stav UNICARD: porty 0A8h, 0A9h, 0F8h, 0F9h nabídne kartě
     * (unicard_port_read_ex()). Jinak ROMDISK_PORT_NOT_MINE.
     * @param addr Celá adresa portu.
     * @param data Výstup: bajt (jen při ROMDISK_PORT_DATA).
     * @return Kdo přístup obslouží.
     * @pre Emu vlákno.
     */
    extern en_ROMDISK_PORT romdisk_port_read ( uint16_t addr, uint8_t *data );

    /**
     * @brief Zápis CPU na port, který obsluha portů nabízí ROM disku.
     *
     * Stav CONNECTED: báze + 2 = zápis bez účinku na obsah, ukazatel + 1
     * (jako typ ROM u MZ-1R18; `[neověřeno]` na kazetě). Stav UNICARD: port
     * 0FAh nabídne kartě (unicard_port_write_ex()). Jinak ROMDISK_PORT_NOT_MINE.
     * @param addr Celá adresa portu.
     * @param data Bajt.
     * @return Kdo přístup obslouží.
     * @pre Emu vlákno.
     */
    extern en_ROMDISK_PORT romdisk_port_write ( uint16_t addr, uint8_t data );

    /**
     * @brief Obsazuje ROM Disk (stav CONNECTED) port @p port_lsb?
     * @param port_lsb Dolní bajt adresy portu.
     * @return 1 ano, 0 ne.
     */
    extern int romdisk_port_is_mapped ( unsigned port_lsb );

    /**
     * @brief Háček pro unicard_init(): rozhodne o volbě `[UNICARD] boot_srom` ze staršího INI.
     *
     * INI s klíčem `[ROMDISK] state` rozhoduje samo (návrat = stav je
     * UNICARD). Bez něj `boot_srom` = 1 přepne ROM Disk do stavu UNICARD
     * a zapne `[UNICARD] fdc_hide_empty` (unicard_set_fdc_hide_empty()),
     * jak se karta chovala dřív.
     * @param ini_boot_srom Hodnota `[UNICARD] boot_srom` z INI.
     * @return Hodnota, kterou má karta převzít do st_UNICARD.boot_srom.
     * @pre Emu vlákno při startu, po romdisk_init().
     */
    extern int romdisk_unicard_ini_hook ( int ini_boot_srom );

    /**
     * @brief Text klíčového slova stavu pro INI a MCP ("DISCONNECTED", "CONNECTED", "UNICARD").
     * @param state Stav.
     * @return Statický řetězec; "" pro neplatný stav.
     */
    extern const char *romdisk_state_name ( en_ROMDISK_STATE state );

    /**
     * @brief Převede text (bez ohledu na velikost písmen) na stav.
     * @param name "DISCONNECTED", "CONNECTED", "UNICARD".
     * @return Stav, nebo -1 při neznámém textu.
     */
    extern int romdisk_state_from_name ( const char *name );

    /**
     * @brief Nastaví stav, bázi a ukazatel ze snapshotu bez zásahu do INI (snap_romdisk.c).
     *
     * Obraz (médium) se nemění: je to vlastnost hostitele jako u Quick Disku.
     * Přechod do stavu CONNECTED bez načteného obrazu obraz načte ze souboru
     * `filepath`; když soubor nejde použít, zůstane stav CONNECTED s prázdným
     * obrazem (FFh) a řádkem v logu, jako před plánem R2 (výjimka z pravidla
     * "Connected jen se souborem"; rozdíl cesty ohlásí snap_romdisk.c). Volbu karty (st_UNICARD.boot_srom) nastaví bez zápisu do
     * INI; volající připne hodnoty INI (snapshot_config_pin_ini_value()).
     * Volbu `mzf_loader` ze snapshotu nastaví bez zápisu do INI (jako bázi);
     * když se volba nebo u obrazu se zavaděčem báze změní, obraz se znovu
     * načte ze souboru (bez hlášení uživateli) a teprve pak se nastaví
     * ukazatel.
     *
     * Výjimka: s obrazem nasazeným ze záznamu vstupů (romdisk_replay_begin()
     * s daty) se soubor nečte nikdy - ani při změně volby nebo báze, ani
     * při přechodu do CONNECTED; obraz záznamu zůstává (startovní snapshot
     * i kontrolní bod přehrání).
     * @param state Stav ze snapshotu (neplatný = DISCONNECTED).
     * @param base Báze ze snapshotu (neplatná = 0F8h).
     * @param pointer Ukazatel ze snapshotu.
     * @param mzf_loader Volba ze snapshotu (0, 1), -1 = snapshot ji nenese (volba se nemění).
     * @pre Emu vlákno při načítání snapshotu.
     */
    extern void romdisk_snapshot_apply ( unsigned state, unsigned base, unsigned pointer, int mzf_loader );

    /**
     * @brief Začátek přehrání záznamu vstupů: uschová ROM disk hostitele a nasadí obraz záznamu.
     *
     * Uschová obraz hostitele (vlastnictví paměti přejde na úschovu), jeho
     * délku, údaje `mzf`, cestu, stav, bázi, ukazatel, volbu `mzf_loader`
     * a volbu karty st_UNICARD.boot_srom. Do g_romdisk dá vlastní obraz
     * přehrání: s @p data kopii @p size bajtů (zbytek FFh, `mzf` nulové,
     * cesta = @p name) a romdisk_snapshot_apply() pak soubor nečte; bez
     * @p data kopii obrazu hostitele (záznam ROM disk nenese, platí
     * dosavadní chování snapshotu). Stav, bázi, ukazatel a volby nastaví
     * až startovní snapshot. INI se nemění.
     *
     * Volání během přehrání (restart přehrání bez romdisk_replay_end())
     * úschovu nemění, jen nasadí obraz znovu.
     * @param data Obraz ze záznamu, NULL = záznam ROM disk nenese.
     * @param size Délka obrazu (nejvýš ROMDISK_IMAGE_MAX; 0 = prázdný obraz).
     * @param name Cesta souboru při záznamu (jen pro informaci; NULL = "").
     * @return 0 = nasazeno; -1 = @p size nad ROMDISK_IMAGE_MAX (beze změny).
     * @pre Emu vlákno, emulace stojí (replay_media_prepare()).
     * @post Úschova platí do romdisk_replay_end().
     */
    extern int romdisk_replay_begin ( const uint8_t *data, uint32_t size, const char *name );

    /**
     * @brief Konec přehrání: vrátí ROM disk hostitele z úschovy (romdisk_replay_begin()).
     *
     * Vrátí obraz, délku, `mzf`, cestu, stav, bázi, ukazatel, volbu
     * `mzf_loader` a st_UNICARD.boot_srom hostitele bez zápisu do INI
     * a bez čtení souboru; obraz přehrání uvolní. Bez úschovy nedělá nic
     * (každá úschova se vrací a uvolňuje právě jednou).
     * @pre Emu vlákno, emulace stojí nebo končí (replay_media_restore()).
     */
    extern void romdisk_replay_end ( void );

    /**
     * @brief Je nasazený obraz ze záznamu vstupů (romdisk_replay_begin() s daty)?
     * @return true = g_romdisk.image je obraz záznamu a soubor se nečte.
     * @pre Emu vlákno.
     */
    extern bool romdisk_replay_deployed ( void );

    /**
     * @brief Rozbor obrazu z pohledu IPL pro menu a MCP (romdisk_image_diagnose() nad g_romdisk).
     *
     * Podle pořadí IPL (plán R3): když IPL po resetu uvidí řadič FDC0 (je
     * připojený a karta Unicard ho neskryje, unicard_fdc_ipl_hide_predict()),
     * výsledek je ROMDISK_IPL_FDC_FIRST a rozbor samotného obrazu nese
     * `image_ipl` (romdisk_image_apply_fdc()).
     * @param d Výstup (bez obrazu a bez řadiče FDC ROMDISK_IPL_NO_IMAGE).
     * @pre Emu vlákno, nebo pod device_state_lock() (UI): čte i stav řadiče FDC a karty.
     */
    extern void romdisk_diagnose ( st_ROMDISK_DIAG *d );


#ifdef __cplusplus
}
#endif

#endif /* ROMDISK_H */
