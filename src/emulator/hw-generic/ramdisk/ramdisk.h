/* 
 * File:   ramdisk.h
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 10. srpna 2015, 11:10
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

#ifndef RAMDISK_H
#define RAMDISK_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#include "mzarch/mzarch_config.h"  /* MZ_PLATFORM_SUFFIX per-arch */
#include "../fdc/fdc_fileid.h"      /* identita souboru (jeden zapisovatel, E25 P2) */

/* Default jmeno ramdisk image obsahuje arch suffix - kazda platforma
 * pouziva vlastni soubor (drive sdileny "rd.dat" pro vsechny archy
 * davaly zmateny vysledek pri prepinani targetu).
 *
 * Výchozí jména záložních souborů STD RAM disku a PEZIKů jsou relativní;
 * ramdisk_load_backup_file() a ramdisk_save_backup_file() je převádějí
 * vůči konfiguračnímu adresáři (--cfg-dir), ne vůči aktuálnímu adresáři
 * procesu. */
#define RAMDISK_DEFAULT_FILENAME          "rd-" MZ_PLATFORM_SUFFIX ".dat"
#define RAMDISK_PEZIK_E8_DEFAULT_FILENAME "pezik_e8.dat"
#define RAMDISK_PEZIK_68_DEFAULT_FILENAME "pezik_68.dat"


#define RAMDISK_IS_READONLY ( 1 << 1 )
#define RAMDISK_IS_IN_FILE ( 1 << 0 )

#define PEZIK_BACKUPED_NO       0
#define PEZIK_BACKUPED_YES      1


    /**
     * @brief Typ média MZ-1R18.
     *
     * Na stroji s ROM diskem (CFG_HWEXT_HAVE_ROMDISK, MZ-800) volí uživatel
     * jen STD a SRAM: typ ROM u uživatelského média zrušen (plán R1,
     * 2026-12-06), starší INI s typem "ROM" ramdisk_propagatecfg() převede
     * na STD a soubor předá ROM disku (ramdisk_take_legacy_rom_path(),
     * romdisk.h). Hodnota ROM zůstává pro overlay karty jen pro čtení
     * (ramdisk_std_attach_external()) a pro starší snapshot, který ji nese
     * (běží jako dřív, snap_ramdisk.c). Ostatní stroje (MZ-700, MZ-1500)
     * typ ROM u MZ-1R18 mají beze změny (R1b).
     */
    typedef enum en_RAMDISK_TYPE {
        RAMDISK_TYPE_STD = 0,                                       /**< Bez zálohy (Unbacked RAM Disk). */
        RAMDISK_TYPE_SRAM = RAMDISK_IS_IN_FILE,                     /**< Záloha v souboru pro čtení i zápis. */
        RAMDISK_TYPE_ROM = ( RAMDISK_IS_IN_FILE | RAMDISK_IS_READONLY ) /**< Soubor jen pro čtení (overlay karty, starší snapshot). */
    } en_RAMDISK_TYPE;

#define RAMDISK_PEZIK_E8 0x01
#define RAMDISK_PEZIK_68 0x00


    typedef enum en_RAMDISK_BANKMASK {
        RAMDISK_SIZE_64 = 0x00,
        RAMDISK_SIZE_256 = 0x03,
        RAMDISK_SIZE_512 = 0x07,
        RAMDISK_SIZE_1M = 0x0f,
        RAMDISK_SIZE_16M = 0xff
    } en_RAMDISK_BANKMASK;


#define RAMDISK_CONNECTED        1
#define RAMDISK_DISCONNECTED     0

/** @brief Parametr `readonly` funkce ramdisk_std_attach_external(): SRAM se změnami jen v paměti (Read-only SD, E25b). */
#define RAMDISK_EXT_ATTACH_DISCARD 2

/** @brief Délka jedné banky RAM disku v bajtech (64 KiB; Pezik má 8 bank, MZ-1R18 `size` + 1). */
#define RAMDISK_BANK_BYTES 0x10000u

/** @brief `backup_detached`: snapshot dal médiu jiný stav než svázané nastavení (E23b B1, E25 P-M), nebo zálohu při připojení nešlo přečíst (E27 N19: paměť se souborem nesouhlasí, do souboru se nezapisuje). */
#define RAMDISK_BACKUP_DETACHED_SNAPSHOT 1
/** @brief `backup_detached`: soubor zálohy zapisuje jiné médium, záloha ustoupila (E25b); sváže ji jen výslovná volba. */
#define RAMDISK_BACKUP_DETACHED_SHARED   2


    /**
     * @brief Média RAM disku, která zapisují do souboru (jeden zapisovatel, E25 P2, E25b).
     *
     * Index Peziku je RAMDISK_WRITER_PEZIK_68 + RAMDISK_PEZIK_* (68h = 0, 0E8h = 1).
     */
    typedef enum en_RAMDISK_WRITER {
        RAMDISK_WRITER_USER = 0,    /**< MZ-1R18 uživatele typu SRAM (záloha `std.filepath`). */
        RAMDISK_WRITER_EXT,         /**< Overlay karty Unicard typu SRAM bez Read-only SD (obraz `std.ext_filepath`). */
        RAMDISK_WRITER_PEZIK_68,    /**< Pezik 068h se zálohou. */
        RAMDISK_WRITER_PEZIK_E8,    /**< Pezik 0E8h se zálohou. */
        RAMDISK_WRITER_COUNT        /**< Počet médií. */
    } en_RAMDISK_WRITER;

/** @brief Bit média RAM disku v masce `ignore_mask` funkce ramdisk_writer_conflict(). */
#define RAMDISK_WRITER_BIT(w) ( 1u << (unsigned) (w) )
/** @brief Maska médií uživatele (MZ-1R18 a oba Peziky), která odpojí RAMDISK_DISCONNECT_ALL(). */
#define RAMDISK_WRITER_USER_MEDIA ( RAMDISK_WRITER_BIT ( RAMDISK_WRITER_USER ) | RAMDISK_WRITER_BIT ( RAMDISK_WRITER_PEZIK_68 ) | RAMDISK_WRITER_BIT ( RAMDISK_WRITER_PEZIK_E8 ) )


    /**
     * @brief Pezik (RAM disk na portech 0E8h nebo 068h).
     *
     * Invarianty: připojený Pezik má `memory` (8 x 64 KB). Bez
     * `backup_detached` platí `bound_connected` = `connected` (poslední
     * výslovná volba uživatele: INI, menu, okno Pezik); s `backup_detached`
     * se liší (snapshot) a do zálohy `filepath` se nezapisuje (E25 P-M,
     * jako E23b B1 u MZ-1R18). `filepath` patří modulu, po ramdisk_init()
     * nikdy NULL.
     */
    typedef struct st_RAMDISKPEZIK {
        unsigned connected;         /**< RAMDISK_CONNECTED / RAMDISK_DISCONNECTED (stav stroje, i ze snapshotu). */
        uint16_t latch;             /**< Adresa uvnitř Peziku (dolní bajt z portu, horní z masky). */
        unsigned portmask;          /**< Maska portů 01h-0FFh. */
        uint8_t *memory;            /**< Obsah (8 x 64 KB), NULL bez paměti. */
        unsigned backuped;          /**< PEZIK_BACKUPED_YES = záloha do souboru `filepath` (uživatelská preference). */
        char *filepath;             /**< Záložní soubor (relativní vůči cfg_dir nebo absolutní). */
        unsigned bound_connected;   /**< Připojení, se kterým je záloha svázaná: poslední výslovná volba uživatele (E25 P-M). */
        int backup_detached;        /**< 0 = záloha svázaná; RAMDISK_BACKUP_DETACHED_SNAPSHOT = snapshot dal Peziku jiné připojení než `bound_connected` (E25 P-M); RAMDISK_BACKUP_DETACHED_SHARED = soubor zálohy zapisuje jiné médium (E25b). Do zálohy se nezapisuje, dokud uživatel nastavení výslovně nezmění. */
    } st_RAMDISKPEZIK;


    /**
     * @brief Jedno médium MZ-1R18 (uživatelské nebo overlay karty): geometrie a paměť.
     *
     * Invariant: `memory` je NULL, nebo má (`size` + 1) x 64 KB bajtů.
     * Připojené médium (`connected` = 1) má `memory` různé od NULL. Paměť
     * patří modulu RAM disku (malloc / free).
     */
    typedef struct st_RAMDISKMEDIUM {
        unsigned connected;         /**< 1 = médium připojené (overlay: 1, dokud je připojený). */
        en_RAMDISK_TYPE type;       /**< STD (bez zálohy), SRAM (soubor pro čtení i zápis), ROM (soubor jen pro čtení). */
        en_RAMDISK_BANKMASK size;   /**< Maska bank: (size + 1) bank po 64 KB. */
        uint8_t *memory;            /**< Obsah média, NULL bez paměti. */
    } st_RAMDISKMEDIUM;


    /**
     * @brief MZ-1R18: uživatelské médium, overlay karty Unicard a adresa portů (E23).
     *
     * Dvě oddělená média:
     * - `user` a `filepath`: MZ-1R18 uživatele. Mění ho jen INI, menu, MCP,
     *   konflikt s Pezikem 0E8h a snapshot stroje (geometrie s připnutím INI
     *   jako u ostatních zařízení, snap_ramdisk.c). Karta, snapshot obrazu
     *   karty ani odpojení karty ho nemění. Do záložního souboru `filepath`
     *   se zapisuje jen paměť `user` s geometrií `user`.
     * - `ext` a `ext_filepath`: overlay, obraz RAM disku karty Unicard
     *   (ramdisk_std_attach_external()). Patří firmwaru karty a zapisuje
     *   se jen do svého obrazu `ext_filepath`.
     *
     * Aktivní médium, na které míří porty, se neukládá: odvozuje ho
     * ramdisk_std_active() (overlay, je-li připojený, jinak uživatelské).
     * `bank` a `offset` jsou adresa rozhraní portů a platí pro aktivní médium.
     *
     * Invarianty: `ext_filepath` != NULL právě tehdy, když je overlay
     * připojený (pak `ext.connected` = 1 a `ext.memory` != NULL); `bank` je
     * v rozsahu `size` aktivního média. Řetězce `filepath` a `ext_filepath`
     * patří modulu. Bez `backup_detached` platí `bound` = připojení, typ
     * a velikost `user` z poslední výslovné volby; s `backup_detached` se
     * `user` od `bound` liší a do `filepath` se nezapisuje (E23b B1).
     */
    typedef struct st_RAMDISKSTD {
        st_RAMDISKMEDIUM user;      /**< MZ-1R18 uživatele (INI [RAMDISK] mr1r18_pluged, mr1r18_type, mr1r18_size). */
        char *filepath;             /**< Záložní soubor uživatele (relativní vůči cfg_dir nebo absolutní); po ramdisk_init() nikdy NULL. */
        st_RAMDISKMEDIUM ext;       /**< Overlay karty Unicard, platí jen s `ext_filepath`. */
        char *ext_filepath;         /**< Obraz overlay na hostiteli (ramdisk_std_attach_external()), NULL = bez overlay. Změněné bloky se zapíšou po 1 s klidu (ramdisk_on_screen_done()). */
        uint16_t offset;            /**< Dolních 16 bitů adresy (porty 0EBh, 0EAh, 0F9h, 0FAh). */
        uint8_t bank;               /**< Banka (port 0E9h), maskovaná velikostí aktivního média. */
        st_RAMDISKMEDIUM bound;     /**< Nastavení, se kterým je záloha `filepath` svázaná: poslední výslovná volba uživatele (INI při startu, menu Memory Disk, okno Pezik); `memory` se nepoužívá (E23b B1). */
        int backup_detached;        /**< 0 = záloha svázaná; RAMDISK_BACKUP_DETACHED_SNAPSHOT = snapshot dal uživatelskému médiu jiné připojení, typ nebo velikost než `bound` (E23b B1); RAMDISK_BACKUP_DETACHED_SHARED = soubor zálohy zapisuje jiné médium (E25b). Do souboru se nezapisuje, dokud uživatel nastavení výslovně nezmění. */
    } st_RAMDISKSTD;


    /**
     * @brief Stav všech RAM disků stroje (globální g_ramdisk).
     *
     * Mění se jen na emu vláknu (zásahy GUI přes ramdisk_request.h), UI čte
     * pod device_state_lock().
     */
    typedef struct st_RAMDISK {
        st_RAMDISKSTD std;          /**< MZ-1R18: uživatelské médium, overlay karty a adresa portů (E23). */
        st_RAMDISKPEZIK pezik [ 2 ]; /**< Pezik na portech 0E8h (RAMDISK_PEZIK_E8) a 068h (RAMDISK_PEZIK_68). */
    } st_RAMDISK;

    extern st_RAMDISK g_ramdisk;

    /**
     * @brief Aktivní médium MZ-1R18: to, na které míří porty CPU (E23).
     *
     * Odvozuje se při každém volání: overlay karty, je-li připojený
     * (`g_ramdisk.std.ext_filepath`), jinak uživatelské médium. Ukazatel
     * platí do další změny overlay (připojení, odpojení).
     * @return Ukazatel do g_ramdisk.std (nikdy NULL).
     */
    static inline st_RAMDISKMEDIUM* ramdisk_std_active ( void ) {
        return g_ramdisk.std.ext_filepath ? &g_ramdisk.std.ext : &g_ramdisk.std.user;
    }

    extern void ramdisc_exit ( void );

    extern void ramdisk_init ( void );

    /**
     * @brief Nastaví uživatelské médium MZ-1R18 (INI, menu, MCP) a připojí nebo odpojí ho.
     *
     * Mění jen uživatelské médium (g_ramdisk.std.user, filepath). Overlay
     * karty Unicard se nemění; je-li připojený, zůstává aktivním médiem
     * a uživatelské médium se projeví až po jeho odpojení. Před změnou se
     * dosavadní SRAM uloží do dosavadního záložního souboru s dosavadní
     * geometrií (ramdisk_std_save() jen pro uživatelské médium). Při
     * připojení se paměť přizpůsobí velikosti (u STD zachované bajty
     * zůstanou, nové banky FFh); SRAM a ROM se celé načtou ze záložního
     * souboru, část za koncem krátkého nebo chybějícího souboru je FFh
     * (E26 P-M2: data dosavadního souboru se do nového nedostanou).
     * @param connect 1 = připojit, 0 = odpojit.
     * @param type Typ (STD, SRAM, ROM).
     * @param size Maska bank (velikost).
     * @param filepath Záložní soubor (relativní vůči cfg_dir nebo absolutní;
     *        "" = výchozí u připojení SRAM a ROM). Kopíruje se před jakoukoli
     *        změnou, smí to být i g_ramdisk.std.filepath (E23 N10).
     * @return 1 = provedeno (i odmítnuté připojení kvůli Peziku 0E8h, pak
     *         `user.connected` = 0 a typ, velikost i cesta beze změny);
     *         0 = dosavadní SRAM nejde uložit do dosavadní zálohy (E26b R2,
     *         chyba ohlášená): nic se nezměnilo, ani paměť a svázání zálohy.
     * @post Záloha je svázaná s výsledným stavem uživatelského média
     *       (`bound`, `backup_detached` = 0, E23b B1), i po odmítnutí
     *       kvůli Peziku 0E8h (E23c C4). Výjimka: zálohu, která existuje,
     *       ale nejde přečíst, médium připojí s pamětí FFh a zálohou
     *       odpojenou (RAMDISK_BACKUP_DETACHED_SNAPSHOT, E27 N19), aby ji
     *       uložení nepřepsalo; zásah z menu nebo MCP ji předčte
     *       (ramdisk_backup_preload()) a odmítne se dřív.
     * @pre Emu vlákno pod device_state_lock(), nebo inicializace.
     * @post `bank` je v rozsahu aktivního média.
     */
    extern int ramdisk_std_init ( int connect, en_RAMDISK_TYPE type, en_RAMDISK_BANKMASK size, char *filepath );

    /**
     * @brief Odpojí uživatelské médium MZ-1R18 (SRAM se uloží do záložního souboru).
     *
     * Overlay karty se nemění (patří firmwaru karty, odpojí ho jen
     * ramdisk_std_detach_external()).
     * @return 1 = odpojeno; 0 = SRAM nejde uložit do zálohy (E26b R2, chyba
     *         ohlášená): médium zůstane připojené i s pamětí.
     * @pre Emu vlákno pod device_state_lock(), nebo inicializace a konec.
     * @post Při 1 `user.connected` = 0, `user.memory` NULL; typ, velikost a cesta zůstanou.
     */
    extern int ramdisk_std_disconnect ( void );

    /**
     * @brief Uloží SRAM uživatelského MZ-1R18 do zálohy, pokud do ní zapisuje (bez odpojení).
     *
     * Pro zásahy, které musí před první změnou vědět, že uložení projde
     * (E26b R2). Neukládá odpojené médium, typy STD a ROM ani zálohu
     * odpojenou snapshotem nebo ustoupením (`backup_detached`). Při
     * výslovném zahození (media_unsaved_discarding()) paměť, kterou uložit
     * nejde, zahodí (řádek na stderr) a vrátí 1.
     * @return 1 = uloženo, není co ukládat nebo zahozeno; 0 = zápis selhal
     *         (ohlášeno; poslední selhání v media_unsaved_last()).
     * @pre Emu vlákno pod device_state_lock() nebo zásah device_request.
     * @note Stav média nemění.
     */
    extern int ramdisk_std_user_flush ( void );

    /**
     * @brief Uloží všechna uživatelská média (Peziky a MZ-1R18) do jejich záloh (bez odpojení).
     *
     * Jako ramdisk_std_user_flush() pro MZ-1R18 a obdobně pro oba Peziky
     * (jen připojený Pezik se zálohou, do které zapisuje). Overlay karty se
     * netýká. Při výslovném zahození (media_unsaved_discarding()) se uloží,
     * co jde; změny zahodí jen média, jejichž zahození zásah povoluje
     * (media_unsaved_discard_failed()), jiné neuložitelné médium vrátí 0.
     * @return 1 = vše uloženo, není co ukládat nebo zahozeno; 0 = některý
     *         zápis selhal (ohlášeno; další média se už neukládají).
     * @pre Emu vlákno pod device_state_lock() nebo zásah device_request.
     * @note Stav médií nemění.
     */
    extern int ramdisk_flush_user_media ( void );

    /**
     * @brief Odpojí oba Peziky a uživatelské MZ-1R18 (RAMDISK_DISCONNECT_ALL()).
     *
     * Dvě fáze (E26c): nejdřív uloží všechna média (ramdisk_flush_user_media());
     * když některé uložení selže, neodpojí nic (E26b R2). Pak je odpojí bez
     * dalšího ukládání (ramdisk_disconnect_all_presaved()). Overlay karty se
     * nemění.
     * @return 1 = vše odpojeno; 0 = uložení selhalo, nic se neodpojilo.
     * @pre Emu vlákno pod device_state_lock() nebo zásah device_request.
     */
    extern int ramdisk_disconnect_all ( void );

    /**
     * @brief Druhá fáze ramdisk_disconnect_all(): odpojí Peziky a MZ-1R18 bez ukládání.
     *
     * Paměť se zahodí bez zápisu do záloh; zálohy se svážou s odpojeným
     * stavem (`backup_detached` = 0) a zapisovatelé souborů se určí znovu.
     * @pre Volající v témže kroku emu vlákna (mezi tím program nic nezapíše)
     *      úspěšně uložil všechna média přes ramdisk_flush_user_media().
     *      Emu vlákno pod device_state_lock() nebo zásah device_request.
     * @post Peziky i uživatelské MZ-1R18 odpojené bez paměti.
     */
    extern void ramdisk_disconnect_all_presaved ( void );

    /**
     * @brief Druhá fáze odpojení uživatelského MZ-1R18: odpojí ho bez ukládání.
     * @pre Volající v témže kroku emu vlákna úspěšně uložil SRAM přes
     *      ramdisk_std_user_flush(). Emu vlákno pod device_state_lock()
     *      nebo zásah device_request.
     * @post Jako ramdisk_std_disconnect() při úspěchu.
     */
    extern void ramdisk_std_disconnect_presaved ( void );

    /**
     * @brief Po načtení snapshotu rozhodne, zda je záloha uživatele svázaná se souborem (E23b B1).
     *
     * Snapshot určuje stav stroje (připojení, typ a velikost uživatelského
     * MZ-1R18), obsah SRAM ale nenese. Když se stav ze snapshotu liší od
     * nastavení, se kterým je záloha svázaná (`bound`: INI nebo poslední
     * volba uživatele), nebo snapshot nesl stav "odpojeno od souboru",
     * záloha se do konce relace nezapisuje (ukončení, odpojení, změna
     * nastavení, reset): změny programu v SRAM se zahodí jako u Read-only.
     * Návrat ke svázanému stavu načte SRAM znovu ze zálohy (paměť mezitím
     * nesouhlasila se souborem); když záloha nejde přečíst, paměť se nezmění
     * a záloha zůstane odpojená (E27 N19). Změna stavu se ohlásí do logu
     * a událostí MCP `ramdisk.backup_detached`.
     * @param snap_detached Prvek `backup_detached` snapshotu: 0 nebo 1;
     *        -1 = starší snapshot bez prvku (rozhoduje jen porovnání s `bound`).
     * @pre Emu vlákno, načtení snapshotu po obnově geometrie a paměti
     *      uživatele (ramdisk_fit_buffers_after_load()).
     * @post `backup_detached` platí pro nový stav.
     */
    extern void ramdisk_std_load_backup_binding ( int snap_detached );

    /**
     * @brief Nastavení uživatelského média MZ-1R18 (připojení, typ, velikost).
     *
     * Hodnoty g_ramdisk.std.user bez ohledu na overlay karty. Menu a MCP
     * z nich berou "beze změny" (RAMDISK_REQUEST_KEEP).
     * @param connected Výstup (NULL = nezajímá).
     * @param type Výstup (NULL = nezajímá).
     * @param size Výstup (NULL = nezajímá).
     * @pre Emu vlákno, nebo UI pod device_state_lock().
     */
    extern void ramdisk_std_user_config ( int *connected, en_RAMDISK_TYPE *type, en_RAMDISK_BANKMASK *size );

    /**
     * @brief Uloží obě média MZ-1R18 (konec programu).
     *
     * Uživatelskou SRAM do záložního souboru uživatele s geometrií
     * uživatelského média, overlay typu SRAM (celý) do jeho obrazu bez
     * zkrácení souboru. Jiná kombinace paměti, geometrie a souboru zapsat
     * nejde: obě cesty berou médium i soubor jen ze své části
     * g_ramdisk.std (E23).
     * @pre Emu vlákno, nebo konec programu.
     */
    extern void ramdisk_std_save ( void );

    /**
     * @brief Připojí overlay: obraz RAM disku karty Unicard (`ramdisc.cfg`).
     *
     * Overlay se připojí místo dosavadního overlay; uživatelské médium se
     * nemění (zůstane v paměti i v záložním souboru a vrátí se po odpojení
     * overlay). Obraz `host_path`: maska bank `mask` (paměť (mask + 1)
     * x 64 KB, z obrazu se načte tolik bajtů, kratší obraz doplní FFh), typ
     * SRAM (zápisy se zapíšou zpět do obrazu bez zkrácení souboru) nebo
     * s `readonly` ROM. Nejde, když je připojený Pezik 0E8h. Dosavadní overlay
     * se uloží (celý) dřív, než se nový přečte, takže opětovné připojení
     * téhož obrazu (MOUNT 4) přečte aktuální data (E21 N04). Když uložení
     * selže (otevření, zápis, fclose), nový obraz nejde otevřít nebo čtení
     * skončí chybou I/O (ferror, E23 N11), nezmění se nic: dosavadní
     * aktivní médium zůstane i se změněnými bloky (invariant 4).
     * @param host_path Úplná cesta k obrazu na hostiteli (UTF-8).
     * @param mask Maska bank (0 = 64 KB ... FFh = 16 MB).
     * Overlay typu SRAM, jehož soubor už zapisuje jiné médium, vyřeší
     * ramdisk_writers_sync() (E25b: médium uživatele ustoupí, vůči Quick
     * Disku a FDD ustoupí overlay); odmítnutí patří volajícímu
     * (unicard_host_ramdisk_attach()).
     * @param readonly 0 = SRAM; 1 = obraz jen pro čtení (ROM);
     *        RAMDISK_EXT_ATTACH_DISCARD = SRAM, jehož změny zůstanou jen
     *        v paměti (Read-only SD karty) už od připojení, takže overlay
     *        soubor ani na okamžik nepřevezme.
     * @return 1 připojeno, 0 ne a beze změny (Pezik 0E8h, obraz nejde přečíst,
     *         dosavadní overlay nejde uložit, chybí paměť).
     * @pre Emu vlákno pod device_state_lock(), nebo inicializace.
     * @post Při 1: `bank` a `offset` 0, čekající odpojení zrušené.
     */
    extern int ramdisk_std_attach_external ( const char *host_path, unsigned mask, int readonly );

    /**
     * @brief Odpojí overlay (uloží ho); aktivním médiem se stane uživatelské.
     *
     * Bez overlay nedělá nic. Zapisovatelný overlay se před odpojením uloží
     * celý; když uložení selže (otevření, zápis, fclose), overlay zůstane
     * připojený se změněnými bloky, chyba se ohlásí (g_warning), po odpočtu
     * přijde další pokus o zápis po blocích (R07) a odpojení zůstane čekat:
     * jakmile odložený zápis všechny bloky zapíše, ramdisk_on_screen_done()
     * odpojení dokončí. Uživatelské médium se nemění ani nenačítá znovu:
     * jeho geometrie, obsah i soubor jsou celou dobu jeho (E23 invariant 3).
     * Nový overlay (ramdisk_std_attach_external()) čekající odpojení zruší.
     * @return 1 odpojeno (nebo nebylo co odpojit), 0 overlay nejde uložit,
     *         zůstal připojený a odpojení čeká na odložený zápis.
     * @pre Emu vlákno pod device_state_lock().
     * @post Při 1: `bank` je v rozsahu uživatelského média.
     */
    extern int ramdisk_std_detach_external ( void );

    /**
     * @brief Uvolní porty MZ-1R18 pro Pezik 0E8h: overlay karty uloží a odpojí (E23b B4).
     *
     * Pezik 0E8h a MZ-1R18 sdílejí porty 0E9h až 0EBh. Volba uživatele
     * (Pezik) má přednost jako ve 2.0.7, kde připojení Peziku MZ-1R18
     * odpojí; overlay karty ji neblokuje ani neobchází. Na rozdíl od
     * ramdisk_std_detach_external() nenechá čekající odpojení: když overlay
     * nejde uložit, nezmění se nic (E23 invariant 4) a požadavek selže.
     * Uživatelské médium se nemění. Zápis obrazu ukončí osu historie
     * (`unicard_sd`, E23c C2). Modul firmwaru karty se o uvolnění nedozví:
     * firmware nemá odpovídající stav (devdoc/unicard/firmware-moduly.md,
     * E23c C3).
     * @return 1 bez overlay nebo overlay uložený a odpojený, 0 overlay nejde
     *         uložit (zůstal připojený beze změny, chyba ohlášená, další
     *         pokus o odložený zápis po odpočtu).
     * @pre Emu vlákno pod device_state_lock().
     */
    extern int ramdisk_std_yield_external ( void );

    /**
     * @brief Fáze 1 uvolnění portů pro Pezik 0E8h: uloží overlay karty, ale nechá ho připojený (E28 N22).
     *
     * Zásah, který potom čte soubor (předčtení zálohy Peziku,
     * ramdisk_backup_preload()), musí vidět poslední zápis karty: obraz
     * karty a záloha Peziku mohou být týž soubor. Proto se overlay uloží
     * dřív, než se záloha předčte, a uvolní se až potom
     * (ramdisk_std_yield_external_presaved()), v témže kroku emu vlákna.
     * @return 1 bez overlay, uloženo, nebo Read-only SD karty (obsah jen
     *         v paměti); 0 overlay nejde uložit (chyba ohlášená, nic se
     *         nezměnilo).
     * @pre Emu vlákno pod device_state_lock().
     */
    extern int ramdisk_std_presave_external ( void );

    /**
     * @brief Fáze 2: uvolní porty overlay karty uloženého ramdisk_std_presave_external() (E28 N22).
     *
     * Overlay odpojí bez dalšího ukládání. Bez overlay nedělá nic.
     * @pre Týž krok emu vlákna jako úspěšné ramdisk_std_presave_external()
     *      (program mezi tím nic nezapsal).
     * @post Overlay karty odpojený (porty 0E9h až 0EBh volné pro Pezik 0E8h).
     */
    extern void ramdisk_std_yield_external_presaved ( void );

    /**
     * @brief Čeká odpojení overlay na odložený zápis (ramdisk_std_detach_external() vrátilo 0)?
     * @return 1 ano, 0 ne.
     * @pre Emu vlákno (snapshot).
     */
    extern int ramdisk_std_detach_pending ( void );

    /**
     * @brief Nastaví čekající odpojení overlay podle načteného snapshotu (E22, E23 N09).
     *
     * Čekání z doby před načtením patří stavu před načtením a ruší se
     * (`pending` = 0): snapshot s připojenou kartou nesmí po odloženém zápisu
     * přijít o obraz (E22). Snapshot pořízený během čekání (karta už odpojená,
     * overlay se ještě zapisuje) čekání obnoví (`pending` = 1), ale jen když
     * je teď připojený overlay téhož obrazu `host_path`; po zápisu se pak
     * vrátí uživatelské médium (N09). Obraz, změněné bloky ani odpočet se
     * nemění.
     * @param pending 1 = snapshot čekání měl, 0 = neměl (i starší snapshot).
     * @param host_path Obraz overlay ze snapshotu (NULL = žádný).
     * @pre Emu vlákno (načtení snapshotu).
     * @post Čekání je nastavené jen s připojeným overlay téhož obrazu.
     */
    extern void ramdisk_std_load_pending_detach ( int pending, const char *host_path );

    /**
     * @brief Konec snímku: odložený zápis obrazu zvenku (karta Unicard 0.37, rdcache.c `rdc_timeout`).
     *
     * Zápis MZ, který bajt obrazu zvenku změní, označí jeho blok 512 B
     * a nastaví odpočet 50 snímků. Po vypršení se jednou za snímek zapíše
     * na hostitele jeden změněný blok (nejnižší). Zápis ukončí osu historie
     * (`unicard_sd`). Když zápis bloku selže, blok zůstane změněný, chyba se
     * ohlásí (jednou do dalšího úspěchu) a další pokus přijde po novém
     * odpočtu. Bez obrazu zvenku jen dvě porovnání. Čeká-li odpojení obrazu
     * (ramdisk_std_detach_external() vrátilo 0), zkusí ho znovu, jakmile
     * nezbývá změněný blok ani odpočet (pod device_state_lock(), ukončí osu
     * historie; při další chybě po novém odpočtu).
     * @pre Emu vlákno, konec snímku (mzarch, mimo instrukci s I/O).
     */
    extern void ramdisk_on_screen_done ( void );

    /**
     * @brief Zapíše hned všechny změněné bloky obrazu zvenku (reset MZ: emu_RAMDISC_reset karty 0.37).
     *
     * Bez obrazu zvenku nic. Zápis ukončí osu historie. Chyba zápisu bloku
     * ukončí zápis (bloky od něj zůstanou změněné, nový odpočet).
     */
    extern void ramdisk_std_flush_external ( void );

    /**
     * @brief Stav obrazu zvenku pro snapshot: paměť, změněné bloky a odpočet zápisu.
     *
     * Obsah paměti je g_ramdisk.std.ext.memory (délka `mem_len`), cesta
     * g_ramdisk.std.ext_filepath.
     * @param[out] mem_len Délka paměti obrazu ((maska + 1) x 64 KB).
     * @param[out] dirty_len Délka bitmapy změněných bloků (bit = blok 512 B).
     * @param[out] timeout Zbývající snímky odpočtu (0 = neběží).
     * @param[out] flushing 1 = odpočet vypršel, zapisuje se blok za snímek.
     * @param[out] page Blok, který je v režimu jedné stránky (karta 0.26)
     *             "v bufferu karty" (přechod na jiný blok ho zapíše); jinak
     *             bez významu.
     * @return Bitmapa změněných bloků (patří modulu, platí do dalšího
     *         připojení nebo odpojení), NULL = žádný zapisovatelný obraz zvenku
     *         (výstupy se nemění).
     * @pre Emu vlákno pod device_state_lock() (snapshot).
     */
    extern const uint8_t* ramdisk_std_ext_state ( size_t *mem_len, size_t *dirty_len, unsigned *timeout, int *flushing,
                                                  size_t *page );

    /**
     * @brief Obnoví paměť obrazu zvenku ze snapshotu (stejný obraz, stejná velikost).
     *
     * Obnoví se, jen když je teď připojený tentýž obraz (cesta) se stejnou
     * velikostí a zapisovatelný (jinak bez změny, např. snapshot z jiné SD).
     * Bloky ke zpětnému zápisu: změněné při uložení, změněné teď a ty, jejichž
     * obsah se od nynější paměti liší (obraz na hostiteli mezitím mohl dostat
     * pozdější obsah); po odpočtu se zapíšou na hostitele, takže obraz dorovná
     * obnovenou paměť. Odpočet a zápis po blocích se obnoví (při změněných
     * blocích a zastaveném odpočtu začne nový). Režim bez zápisu (Read-only
     * SD karty) a režim jedné stránky se neobnovují: platí nynější nastavení.
     * Stránka v bufferu karty (režim jedné stránky) se obnoví z `page`;
     * starší snapshot bez ní (`page` < 0) ji odvodí z obnovené adresy RAM
     * disku (banka a ofset, jako ramdisk_std_set_external_writeback()), takže
     * první přechod na jinou stránku zapíše stránku na této adrese.
     * @param host_path Cesta obrazu ze snapshotu.
     * @param mem Paměť obrazu (délka `mem_len`).
     * @param mem_len Délka.
     * @param dirty Bitmapa změněných bloků ze snapshotu (NULL = žádné).
     * @param dirty_len Délka bitmapy.
     * @param timeout Odpočet ze snapshotu.
     * @param flushing Zápis po blocích ze snapshotu.
     * @param page Stránka v bufferu karty ze snapshotu, -1 = snapshot ji nemá.
     * @return 1 obnoveno, 0 ne (jiný obraz, velikost, obraz jen pro čtení, bez obrazu).
     * @pre Emu vlákno pod device_state_lock() (snapshot).
     */
    extern int ramdisk_std_ext_restore ( const char *host_path, const uint8_t *mem, size_t mem_len,
                                         const uint8_t *dirty, size_t dirty_len, unsigned timeout, int flushing,
                                         long page );

    /**
     * @brief Nastaví způsob zápisu obrazu zvenku na hostitele (podle firmwaru karty).
     *
     * Výchozí po ramdisk_std_attach_external(): bloky 512 B s odpočtem 50 snímků
     * klidu, pak blok za snímek (cache karty 0.37). `single_page` = 1: karta drží
     * jednu stránku 512 B (0.26): přístup (čtení i zápis) na jinou stránku změněnou
     * stránku hned zapíše a zruší odpočet; po odpočtu se zapíše ona. Když zápis
     * při přechodu stránky selže, stránka zůstane změněná a naplánuje se nový
     * odpočet (další pokus i bez dalších zápisů MZ). Zápis ukončí osu historie
     * (`unicard_sd`).
     * @param single_page 0 = bloky (cache), 1 = jedna stránka.
     * @param timeout_frames Snímků klidu do zápisu (0 = výchozí 50).
     * @pre Obraz zvenku připojený (jinak bez účinku do dalšího připojení).
     * @post Platí do odpojení obrazu (pak zase výchozí).
     */
    extern void ramdisk_std_set_external_writeback ( int single_page, unsigned timeout_frames );

    /**
     * @brief Obraz zvenku se nezapisuje zpět (karta Unicard s Read-only SD).
     *
     * 1: obsah RAM disku se mění jen v paměti, na hostitele nejde nic (ani
     * blok po odpočtu, ani celý obraz při uložení, resetu, odpojení nebo
     * ukončení) a osa historie kvůli němu nekončí. Typ RAM disku (SRAM / ROM)
     * se nemění, program ochranu nevidí. 0: zápis jako dřív (jen bloky změněné
     * od té chvíle; co se změnilo za ochrany, se zapíše až se změnou téhož bloku
     * nebo s celým obrazem).
     * @param discard 1 = nezapisovat, 0 = zapisovat.
     * @pre Obraz zvenku připojený (jinak bez účinku).
     * @post Platí do odpojení nebo nového připojení obrazu (pak zase 0).
     */
    extern void ramdisk_std_set_external_discard ( int discard );

    /**
     * @brief Načte záložní soubor RAM disku (relativní cesta vůči cfg_dir).
     *
     * Podrobný kontrakt včetně parametrů u definice v ramdisk.c.
     * @return 1 = načteno (i chybějící nebo kratší soubor), 0 = soubor
     *         existuje, ale nejde otevřít nebo přečíst, nebo nejde zjistit,
     *         zda existuje (jiná chyba otevření než ENOENT a ENOTDIR, např.
     *         nepřístupný adresář, E28 N24; paměť beze změny).
     */
    extern int ramdisk_load_backup_file ( uint8_t *memory, char *filepath, unsigned ramdisk_size );

    /**
     * @brief Fáze 1 zásahu, který připojí zálohu: přečte ji předem (E27 N19).
     *
     * Obsah souboru @p filepath (jako ramdisk_load_backup_file(): chybějící
     * soubor = nic, kratší = jen jeho délka) se uloží do dočasné paměti
     * a nejbližší ramdisk_load_backup_file() se stejnou cestou a délkou ho
     * vezme odtud, ne ze souboru. Zásah tak pozná nečitelnou zálohu dřív,
     * než cokoli změní, a odmítne se.
     * @param filepath Cesta zálohy (relativní vůči cfg_dir nebo absolutní).
     * @param ramdisk_size Délka paměti RAM disku v bajtech.
     * @return 1 = připraveno (i chybějící nebo kratší soubor), 0 = soubor
     *         existuje, ale nejde otevřít nebo přečíst (chyba ohlášená přes
     *         baseui_error(), nic připraveno není).
     * @pre Volat až po uložení dosavadních médií (fáze 1): uložení do téhož
     *      souboru by jinak předčtený obsah zastaralo.
     * @post Při 1 drží modul kopii do ramdisk_load_backup_file() nebo
     *       ramdisk_backup_preload_drop(); dřívější předčtení se zahodí.
     */
    extern int ramdisk_backup_preload ( const char *filepath, unsigned ramdisk_size );

    /**
     * @brief Zahodí nevyužité předčtení zálohy (konec zásahu, i odmítnutého).
     */
    extern void ramdisk_backup_preload_drop ( void );

    /**
     * @brief Uloží RAM disk do záložního souboru (relativní cesta vůči cfg_dir).
     *
     * Podrobný kontrakt včetně parametrů u definice v ramdisk.c.
     * @return 1 = uloženo, 0 = chyba (ohlášená přes baseui_error()).
     */
    extern int ramdisk_save_backup_file ( uint8_t *memory, char *filepath, unsigned ramdisk_size );

    /**
     * @brief Přizpůsobí buffery RAMdisků stavu převzatému ze snapshotu.
     *
     * Load snapshotu přepíše `user.connected`, `user.type` a `user.size`
     * hodnotami ze snapshotu, buffer ale zůstává alokovaný podle předchozí
     * konfigurace. Funkce buffer uživatelského média (re)alokuje na
     * `(size + 1) * 64 kB` (nově přidané banky vyplní 0FFh jako
     * ramdisk_std_init) a připojenému PEZIKu bez bufferu ho alokuje. Na
     * rozdíl od ramdisk_std_init() a ramdisk_pezik_connect() nečte ani
     * nezapisuje záložní soubory. Overlay karty se nemění. MZ-1R18 i oba
     * Peziky dostanou novou generaci média (media_unsaved_generation_bump()):
     * snapshot přepsal jejich stav, souhlas se zahozením změn vydaný před
     * načtením neplatí.
     *
     * @param std_alloc_size Velikost (bank mask), podle které byl buffer
     *        uživatelského média alokovaný před loadem; platí jen při
     *        `g_ramdisk.std.user.memory != NULL`.
     *
     * @post `g_ramdisk.std.user.memory` je NULL (odpojené a bez bufferu),
     *       nebo má `(g_ramdisk.std.user.size + 1) * 64 kB` bajtů; připojený
     *       PEZIK má buffer 8 * 64 kB; `bank` je v rozsahu aktivního média.
     * @note Při selhání alokace ukončí emulátor (stejně jako init).
     * @pre Emulátor je v pauze (volá load snapshotu).
     */
    extern void ramdisk_fit_buffers_after_load ( en_RAMDISK_BANKMASK std_alloc_size );

    /**
     * @brief Nastaví Pezik (INI, okno Pezik) a připojí nebo odpojí ho (výslovná volba uživatele).
     *
     * Odpojení uloží zálohu do dosavadního souboru (ne při `backup_detached`
     * ani u druhého zapisovatele souboru, E25). Připojení se řídí
     * ramdisk_pezik_connect(); připojený Pezik se zálohou odpojenou
     * snapshotem se znovu načte ze zálohy. Připojený Pezik, kterému se mění
     * záloha (jiná cesta, nebo zapnutá záloha), se nejdřív odpojí (paměť do
     * dosavadní zálohy podle stejných pravidel) a připojí znovu s daty nové
     * zálohy (E26 P-M2): paměť dosavadní zálohy se do nové nezapíše.
     * Když uložení do dosavadní zálohy selže, nic se nezmění (E26b R2):
     * Pezik zůstane připojený s pamětí, nastavení (a tím INI) beze změny.
     * Připojený Pezik se zálohou přepnutý na Pezik bez zálohy si paměť
     * nechá, ale nejdřív ji uloží do dosavadní zálohy (U3 media-unsaved;
     * dřív, i 2.0.7, se poslední změny ztratily).
     * Dvě fáze (E26c): uložení předem (ramdisk_pezik_init_flushes(),
     * ramdisk_pezik_flush_backup()), pak ramdisk_pezik_init_presaved().
     * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
     * @param connect 1 = připojit, 0 = odpojit.
     * @param portmask Maska portů.
     * @param backuped PEZIK_BACKUPED_YES / _NO (prázdná cesta = NO).
     * @param filepath Záložní soubor (kopíruje se).
     * @pre Emu vlákno pod device_state_lock(), nebo inicializace.
     * @return 1 = provedeno; 0 = uložení dosavadní zálohy selhalo (ohlášeno),
     *         nic se nezměnilo.
     * @post Při 1 je záloha svázaná s výsledným připojením (`bound_connected`,
     *       `backup_detached` = 0, nečitelná záloha výjimkou jako
     *       u ramdisk_pezik_connect()); jeden zapisovatel na soubor (E25 P2).
     */
    extern int ramdisk_pezik_init ( int pezik_type, int connect, int portmask, int backuped, char *filepath );

    /**
     * @brief Uloží ramdisk_pezik_init() s těmito argumenty dosavadní zálohu (odpojí Pezik)?
     *
     * Ano u připojeného Peziku, který se odpojuje, nebo dostává jinou zálohu
     * (jiná cesta, nebo zapnutá záloha; E26 P-M2).
     * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
     * @param connect 1 = připojit, 0 = odpojit.
     * @param backuped PEZIK_BACKUPED_YES / _NO (prázdná cesta = NO).
     * @param filepath Nová záloha (smí být NULL).
     * @return 1 = odpojí a předtím uloží, 0 = paměť zůstane.
     * @note Stav nemění.
     */
    extern int ramdisk_pezik_init_saves ( int pezik_type, int connect, int backuped, const char *filepath );

    /**
     * @brief Musí se před ramdisk_pezik_init() s těmito argumenty uložit dosavadní záloha?
     *
     * Ano, když ramdisk_pezik_init_saves() vrací 1 (odpojení, jiná záloha),
     * a navíc u připojeného Peziku, který do zálohy zapisuje a po změně
     * zálohu nepoužívá (bez zálohy nebo prázdná cesta): paměť zůstane, ale
     * do dosavadní zálohy by se už neuložila (U3 media-unsaved).
     * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
     * @param connect 1 = připojit, 0 = odpojit.
     * @param backuped PEZIK_BACKUPED_YES / _NO (prázdná cesta = NO).
     * @param filepath Nová záloha (smí být NULL).
     * @return 1 = uložit předem (ramdisk_pezik_flush_backup()), 0 = není co.
     * @note Stav nemění.
     */
    extern int ramdisk_pezik_init_flushes ( int pezik_type, int connect, int backuped, const char *filepath );

    /**
     * @brief Uloží paměť připojeného Peziku do jeho zálohy, pokud do ní zapisuje (bez odpojení).
     * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
     * @return 1 = uloženo nebo není co ukládat (odpojený, bez zálohy, záloha
     *         odpojená, prázdná cesta), nebo při výslovném zahození
     *         (media_unsaved_discarding()) zahozeno; 0 = zápis selhal (ohlášeno).
     * @pre Emu vlákno pod device_state_lock() nebo zásah device_request.
     * @note Stav Peziku nemění.
     */
    extern int ramdisk_pezik_flush_backup ( int pezik_type );

    /**
     * @brief Druhá fáze ramdisk_pezik_init(): provede změnu bez ukládání.
     *
     * Pezik, který ramdisk_pezik_init_saves() odpojuje, odpojí bez zápisu
     * do zálohy; jinak jako ramdisk_pezik_init().
     * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
     * @param connect 1 = připojit, 0 = odpojit.
     * @param portmask Maska portů.
     * @param backuped PEZIK_BACKUPED_YES / _NO (prázdná cesta = NO).
     * @param filepath Záložní soubor (kopíruje se).
     * @pre Když ramdisk_pezik_init_saves() vrací 1, volající v témže kroku
     *      emu vlákna úspěšně uložil zálohu (ramdisk_pezik_flush_backup()).
     *      Emu vlákno pod device_state_lock(), nebo inicializace.
     * @post Jako ramdisk_pezik_init() při úspěchu.
     */
    extern void ramdisk_pezik_init_presaved ( int pezik_type, int connect, int portmask, int backuped, char *filepath );

    /**
     * @brief Svázání zálohy Peziku po načtení snapshotu (E25 P-M).
     *
     * Záloha se odpojí od souboru, když ho snapshot nese (@p snap_detached 1),
     * nebo když se připojení ze snapshotu liší od svázaného (`bound_connected`);
     * pak se do souboru nezapisuje (ani při ukončení), dokud uživatel Pezik
     * výslovně nenastaví. Když se záloha znovu sváže (stav zase odpovídá),
     * připojený Pezik se zálohou se znovu načte ze souboru; když záloha nejde
     * přečíst, paměť se nezmění a záloha zůstane odpojená (E27 N19). Změnu
     * ohlásí do logu a událostí MCP `ramdisk.backup_detached` (`device`
     * "pezik_e8" nebo "pezik_68").
     * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
     * @param snap_detached 1 / 0 ze snapshotu, -1 = snapshot prvek nemá.
     * @pre Emu vlákno v pauze, paměť připojeného Peziku alokovaná.
     */
    extern void ramdisk_pezik_load_backup_binding ( int pezik_type, int snap_detached );

    /**
     * @brief Smíření RAM disků po načtení snapshotu (E25 P1, volá snapshot_mgr.c po všech handlerech).
     *
     * Handler snapshotu zapisuje připojení přímo. Potom:
     *  1. Pezik 0E8h a MZ-1R18 na stejných portech: když jsou po načtení
     *     připojené oba, vyhraje uživatelské MZ-1R18 (pravidlo
     *     ramdisk_pezik_connect()); overlay karty porty uvolní
     *     (ramdisk_std_yield_external(), pravidlo E23b B4: uloží neuložené
     *     bloky), a když uložení selže, overlay zůstane a Pezik 0E8h se
     *     odpojí. Odpojení Peziku zapíše zálohu jen bez `backup_detached`.
     *     Pezik 068h se s MZ-1R18 nekříží (souběh zůstává).
     *  2. Svázání zálohy Peziku 0E8h se přepočte (odpojení v bodě 1).
     *  3. Jeden zapisovatel na soubor (E25 P2) pro všechna média RAM disku;
     *     při kolizi ustoupí médium uživatele (E25b, ramdisk_writers_yield_begin()).
     * @pre Emu vlákno v pauze.
     * @post Pezik 0E8h není připojený současně s MZ-1R18 uživatele ani s overlay.
     */
    extern void ramdisk_after_snapshot_load ( void );

    /**
     * @brief Zapisovatel souboru mezi RAM disky pro ostatní média (E25 P2, mediafile_writer.h).
     *
     * Médium RAM disku, které soubor drží a zapíše do něj: MZ-1R18 uživatele
     * typu SRAM a Pezik se zálohou, obojí se svázanou zálohou (ne
     * `backup_detached`), overlay karty typu SRAM bez Read-only SD a ne jako
     * druhý zapisovatel (E25b H2: kdo nezapisuje, zapisovatelem není).
     * Porovnává uložené identity; identitu souboru, který při převzetí ještě
     * neexistoval, doplní (fdc_fileid_refresh(), E25b H1).
     * @param id Identita souboru (NULL nebo prázdná = NULL).
     * @return Anglický popis média, NULL = žádné.
     * @pre Emu vlákno nebo inicializace.
     */
    extern const char *ramdisk_file_writer ( const st_FDC_FILEID *id );

    /**
     * @brief Zapisuje do souboru @p path už jiné médium? (předběžná kontrola, E25b)
     *
     * Vstupní body volby uživatele (menu a MCP pro MZ-1R18 a Pezik, MOUNT 4
     * karty) se ptají dřív, než médium soubor převezmou, a kolizi odmítnou:
     * RAM disk ochranu proti zápisu nemá, takže by zápisy programu jinak
     * tiše zůstaly jen v paměti. Zapisovatel je jiný RAM disk
     * (ramdisk_file_writer()), Quick Disk nebo FDD (mediafile_writer_find()).
     * Kolizi zapíše na konzoli.
     * @param w Médium, které by soubor převzalo (samo se nepočítá).
     * @param path Cesta jako v nastavení (záloha relativně vůči cfg_dir) nebo
     *        obraz karty na hostiteli; NULL nebo "" = NULL.
     * @param ignore_mask RAMDISK_WRITER_BIT() médií, která zásah stejně odpojí.
     * @return Anglický popis zapisovatele, NULL = soubor volný.
     * @pre Emu vlákno pod device_state_lock() nebo zásah device_request.
     */
    extern const char *ramdisk_writer_conflict ( en_RAMDISK_WRITER w, const char *path, unsigned ignore_mask );

    /**
     * @brief Začne režim ustoupení: načtení snapshotu nebo start z INI (E25b).
     *
     * V režimu ustoupení karta Unicard obraz svého RAM disku při kolizi
     * souboru neodmítne (unicard_host_ramdisk_attach(); stav dává snapshot
     * nebo INI, ne program) a kolizi vyřeší ramdisk_writers_sync(): MZ-1R18
     * uživatele a Pezik ustoupí (záloha odpojená, RAMDISK_BACKUP_DETACHED_SHARED),
     * overlay karty ustoupí jen Quick Disku a FDD (obsah jen v paměti); vše
     * se ohlásí. Mimo režim ustoupení kolizi odmítají vstupní body předem
     * (ramdisk_writer_conflict()). Volání se párují
     * s ramdisk_writers_yield_end() a smějí se vnořit.
     * @pre Emu vlákno nebo inicializace.
     */
    extern void ramdisk_writers_yield_begin ( void );

    /** @brief Ukončí režim ustoupení (pár k ramdisk_writers_yield_begin()). */
    extern void ramdisk_writers_yield_end ( void );

    /** @brief 1 = běží načtení snapshotu nebo start z INI (ramdisk_writers_yield_begin()). @return 1 nebo 0. */
    extern int ramdisk_writers_yielding ( void );

    /**
     * @brief Zápis média RAM disku do jeho souboru, jak ho ukazuje menu a MCP (E25c K2).
     */
    typedef enum en_RAMDISK_FILE_STATE {
        RAMDISK_FILE_NONE = 0,  /**< médium nepřipojené nebo bez souboru (MZ-1R18 typu ROM, Pezik bez zálohy) */
        RAMDISK_FILE_WRITTEN,   /**< změny se zapisují do souboru */
        RAMDISK_FILE_SNAPSHOT,  /**< záloha odpojená, protože snapshot dal médiu jiný stav (RAMDISK_BACKUP_DETACHED_SNAPSHOT) */
        RAMDISK_FILE_SHARED,    /**< soubor zapisuje jiné médium a toto ustoupilo: změny jen v paměti (RAMDISK_BACKUP_DETACHED_SHARED, u overlay karty ustoupení Quick Disku nebo FDD) */
        RAMDISK_FILE_READ_ONLY, /**< jen overlay karty: obraz jen pro čtení nebo Read-only SD, do souboru se nezapisuje */
    } en_RAMDISK_FILE_STATE;

    /**
     * @brief Zjistí, jestli a proč médium RAM disku zapisuje do svého souboru (E25c K2).
     *
     * Pro menu, okno Pezik a stav MCP (`media_state`): ustoupení druhého
     * zapisovatele (E25b) nesmí být tiché. Overlay karty, který při startu
     * nebo načtení snapshotu ustoupil Quick Disku nebo FDD, zůstane bez
     * zápisu, dokud obraz drží (obnovit zápis nejde bezpečně: soubor může
     * mít novější data).
     * @param w Médium (en_RAMDISK_WRITER, ne RAMDISK_WRITER_COUNT).
     * @param path Výstup (volitelný, NULL = nechce): cesta souboru na
     *        hostiteli (zálohy relativně vůči cfg_dir), nový řetězec (g_free);
     *        při RAMDISK_FILE_NONE NULL.
     * @return Stav zápisu; neplatné @p w = RAMDISK_FILE_NONE.
     * @pre Emu vlákno, nebo vlákno UI pod device_state_lock().
     * @note Na souborový systém nesahá.
     */
    extern en_RAMDISK_FILE_STATE ramdisk_writer_file_state ( en_RAMDISK_WRITER w, char **path );

    /**
     * @brief Připojí Pezik @p pezik_type (paměť 8 x 64 KB, případně ze zálohy).
     *
     * Pezik 0E8h se vylučuje s uživatelským MZ-1R18 (pravidlo nastavení
     * uživatele jako ve 2.0.7): když je uživatelské médium připojené, Pezik
     * zůstane odpojený (volající ho má nejdřív odpojit). Overlay karty
     * pravidlo neblokuje: uvolní porty přes ramdisk_std_yield_external();
     * když overlay nejde uložit, Pezik zůstane odpojený (E23b B4). Je to
     * výslovná volba uživatele: Pezik už připojený snapshotem se zálohou
     * odpojenou od souboru (`backup_detached`) se znovu načte ze zálohy.
     * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
     * @pre Emu vlákno pod device_state_lock(), nebo inicializace.
     * @post `g_ramdisk.pezik[pezik_type].connected` říká, zda se připojil;
     *       záloha je svázaná s výsledkem (`backup_detached` = 0); jeden
     *       zapisovatel na soubor (E25 P2). Výjimka: zálohu, která existuje,
     *       ale nejde přečíst, nechá odpojenou (RAMDISK_BACKUP_DETACHED_SNAPSHOT,
     *       E27 N19; paměť připojeného Peziku beze změny, nového FFh), aby ji
     *       uložení nepřepsalo; zásah z menu ji předčte a odmítne se dřív.
     */
    extern void ramdisk_pezik_connect ( int pezik_type );

    /**
     * @brief Uloží připojený Pezik do zálohy (při ukončení, ramdisc_exit()).
     *
     * Jen se zálohou, bez `backup_detached` (E25 P-M) a jako jediný
     * zapisovatel souboru (E25 P2); jinak nic.
     * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
     * @pre Emu vlákno nebo ukončení.
     */
    extern void ramdisk_pezik_save ( unsigned pezik_type );

    /**
     * @brief Odpojí Pezik (výslovná volba uživatele: menu, RAMDISK_DISCONNECT_ALL()).
     *
     * Zálohu uloží jen bez `backup_detached` a jen jako jediný zapisovatel
     * souboru (E25); paměť uvolní. Když uložení selže, Pezik zůstane
     * připojený i s pamětí (E26b R2).
     * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
     * @return 1 = odpojeno; 0 = uložení zálohy selhalo (ohlášeno), nic se nezměnilo.
     * @pre Emu vlákno pod device_state_lock(), nebo inicializace.
     * @post Při 1 odpojený, záloha svázaná s odpojeným stavem (`backup_detached` = 0).
     */
    extern int ramdisk_pezik_disconnect ( int pezik_type );

    /**
     * @brief Vyzvedne soubor MZ-1R18 typu ROM ze staršího INI (převod na ROM Disk, plán R1).
     *
     * Jen stroj s ROM diskem (CFG_HWEXT_HAVE_ROMDISK; jinde vrací NULL).
     * ramdisk_propagatecfg() při startu změní připojený MZ-1R18 s typem
     * "ROM" na STD (Unbacked) a cestu si uloží; romdisk_init() ji vyzvedne
     * a vytvoří z ní ROM Disk na bázi 0F8h. Odpojený MZ-1R18 s typem ROM
     * se změní na STD bez převodu.
     * @return Cesta (g_malloc, uvolní volající), NULL = převod není; další
     *         volání vrátí NULL.
     * @pre Emu vlákno při startu, po ramdisk_init().
     */
    extern char *ramdisk_take_legacy_rom_path ( void );

    extern uint8_t ramdisk_std_read_byte ( unsigned addr );
    extern void ramdisk_std_write_byte ( unsigned addr, uint8_t value );

    extern uint8_t ramdisk_pezik_read_byte ( unsigned addr );
    extern void ramdisk_pezik_write_byte ( unsigned addr, uint8_t value );


/** @brief MZ-1R18 je na sběrnici: aktivní médium (overlay karty nebo uživatelské) je připojené. */
#define RAMDISK_TEST_STD_CONNECTED ( ramdisk_std_active ( )->connected )
/** @brief Uživatelské médium MZ-1R18 je připojené (nastavení uživatele, i pod overlay karty). */
#define RAMDISK_TEST_USER_CONNECTED ( g_ramdisk.std.user.connected )
#define RAMDISK_TEST_PEZIK_E8_CONNECTED ( g_ramdisk.pezik[RAMDISK_PEZIK_E8].connected )
#define RAMDISK_TEST_PEZIK_68_CONNECTED ( g_ramdisk.pezik[RAMDISK_PEZIK_68].connected )
#define RAMDISK_TEST_PEZIK_ANY_CONNECTED ( RAMDISK_TEST_PEZIK_E8_CONNECTED || RAMDISK_TEST_PEZIK_68_CONNECTED )
/** @brief Nastavení uživatele "Not Connected": uživatelské médium ani Pezik nejsou připojené (overlay karty se nepočítá). */
#define RAMDISK_TEST_NOT_CONNECTED ( !RAMDISK_TEST_USER_CONNECTED && !RAMDISK_TEST_PEZIK_ANY_CONNECTED )

/** @brief Velikost uživatelského média je `value` (menu). @param value Maska bank. */
#define RAMDISK_TEST_STD_SIZE(value) ( g_ramdisk.std.user.size == value )
/** @brief Typ uživatelského média je `value` (menu). @param value Typ. */
#define RAMDISK_TEST_STD_TYPE(value) ( g_ramdisk.std.user.type == value )

/** @brief Odpojí Peziky a uživatelské MZ-1R18; viz ramdisk_disconnect_all() (1 = odpojeno, 0 = nic se neodpojilo). */
#define RAMDISK_DISCONNECT_ALL() ramdisk_disconnect_all()

#ifdef __cplusplus
}
#endif

#endif /* RAMDISK_H */

