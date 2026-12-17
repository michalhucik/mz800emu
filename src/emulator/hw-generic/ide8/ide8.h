/*
 * File:   ide8.h
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 13. července 2018, 20:37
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

#ifndef IDE8_H
#define IDE8_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mzarch/mzarch.h"
#include "../fdc/fdc_fileid.h"

typedef enum en_IDE8_ADDR
{
    IDE8_ADDR_DATA = 0,

    IDE8_ADDR_ERROR = 1,    // read
    IDE8_ADDR_FEATURES = 1, // write

    IDE8_ADDR_SCOUNT = 2, // sector count
    IDE8_ADDR_SECTOR,     // sector number
    IDE8_ADDR_LCYL,
    IDE8_ADDR_HCYL,
    IDE8_ADDR_HEAD, // drive/head register

    IDE8_ADDR_STATUS = 7, // read
    IDE8_ADDR_COMMAND = 7 // write
} en_IDE8_ADDR;

typedef enum en_IDE8_STATE
{
    IDE8_STATE_DISCONNECTED = 0,
    IDE8_STATE_CONNECTED = 1
} en_IDE8_STATE;

typedef enum en_IDE8_DRIVE
{
    IDE8_DRIVE_MASTER = 0,
    IDE8_DRIVE_SLAVE = 1,
    IDE8_DRIVES_COUNT
} en_IDE8_DRIVE;

typedef enum en_IDE8_CMD
{
    IDE8_CMD_NONE = 0x00,
    IDE8_CMD_RESET = 0x10,
    IDE8_CMD_SECTOR_READ = 0x20,
    IDE8_CMD_SECTOR_WRITE = 0x30,
    IDE8_CMD_SET_FEATURES = 0xef,
} en_IDE8_CMD;

typedef enum en_IDE8_ADDRESSING
{
    IDE8_ADDRESSING_CHS = 0,
    IDE8_ADDRESSING_LBA = 1
} en_IDE8_ADDRESSING;

typedef enum en_IDE8_FEATURE
{
    IDE8_FEATURE_8BITON = 0x01,
    IDE8_FEATURE_8BITOFF = 0x81,
} en_IDE8_FEATURE;

typedef enum en_IDE8_BUSMODE
{
    IDE8_BUSMODE_16 = 0,
    IDE8_BUSMODE_8 = 1,
} en_IDE8_BUSMODE;

#define IDE8_STS_BUSY (0x01 << 7)
#define IDE8_STS_READY (0x01 << 6)
#define IDE8_STS_WRERROR (0x01 << 5)
#define IDE8_STS_SEEKOK (0x01 << 4)
#define IDE8_STS_DRQ (0x01 << 3)
#define IDE8_STS_CORRECTED (0x01 << 2)
#define IDE8_STS_INDEX (0x01 << 1)
#define IDE8_STS_ERROR (0x01 << 0)

#define IDE8_SECTOR_SIZE 512

/** @brief Počet sektorů jednoho příkazu při hodnotě 0 v registru počtu. */
#define IDE8_MAX_SECTOR_COUNT 256

/* Výchozí geometrie. IDE8_MAX_IMG_BLOCKS (500 MB) je mez, do které obraz
 * roste zápisem; sektory uvnitř většího obrazu od uživatele jsou dostupné. */
#define IDE8_DEFAULT_NIPOS_GEO_C 1000
#define IDE8_DEFAULT_NIPOS_GEO_H 16
#define IDE8_DEFAULT_NIPOS_GEO_S 64
#define IDE8_MAX_IMG_BLOCKS (IDE8_DEFAULT_NIPOS_GEO_C * IDE8_DEFAULT_NIPOS_GEO_H * IDE8_DEFAULT_NIPOS_GEO_S)

/* Default filenames pro IDE8 disky - per-arch (= aby MZ-800/MZ-700/MZ-1500
 * měl každý vlastní výchozí HDD obrazy a neházely se přes sebe v cfg_dir).
 *
 * MZARCH_NAME ("mz800" / "mz700" / "mz1500") je C string literál definovaný
 * přes target_compile_definitions v cmake/AddMzEmu.cmake; preprocessor
 * concatenuje sousední string literály do jednoho - výsledek je např.
 * "hdd0-mz800.img".
 *
 * Když config vrátí relativní cestu, ide8_drive_open_image() ji resolvuje
 * proti cfg_dir. Absolutní cesty (uživatelem vybrané ve file dialogu) se
 * použijí přímo. */
#define IDE8_DEFAULT_FILEPATH_DRIVE0 "hdd0-" MZARCH_NAME ".img"
#define IDE8_DEFAULT_FILEPATH_DRIVE1 "hdd1-" MZARCH_NAME ".img"

/**
 * @brief Jeden disk IDE8 (master nebo slave).
 *
 * Invariant: connected == IDE8_STATE_CONNECTED právě tehdy, když je obraz
 * otevřený (fp platný) a image_path ukazuje na jeho cestu; bez obrazu je
 * fp NULL a cmd není čtení ani zápis sektorů.
 */
typedef struct st_IDE8_DRIVE
{
    en_IDE8_STATE connected;  /**< obraz otevřený (IDE8_STATE_CONNECTED) */
    char *filepath;           /**< cesta obrazu z INI (`hdd0_filepath` / `hdd1_filepath`); mění ji jen INI, výběr obrazu v GUI (ide8_request_set_image()) a MCP `media_insert` (ide8_drive_insert_image()) */
    /**
     * Cesta obrazu, který je právě otevřený, jak ji dostala
     * ide8_drive_open_image() (relativní cesta bez rozřešení proti cfg_dir);
     * NULL = žádný otevřený obraz. Vlastní ji modul (g_strdup()), uvolní
     * ide8_drive_close_image(). Liší se od filepath během přehrávání
     * záznamu vstupů (dočasná kopie obrazu) a po otevření obrazu, které
     * filepath nemění (připojení disku, start z INI otevře právě filepath).
     */
    char *image_path;
    /**
     * 1 = image_path je dočasný soubor, který vytvořil emulátor sám,
     * otevřený přes ide8_drive_open_temp_image(); ide8_drive_close_image()
     * ho po zavření smaže. 0 = obraz zadaný uživatelem, INI nebo jiným modulem, nikdy se
     * nemaže. Invariant: 1 jen při otevřeném obrazu (image_path != NULL).
     */
    uint8_t image_is_temp;
    /**
     * 1 = do otevřeného obrazu se nezapisuje a příkaz SECTOR WRITE skončí
     * chybou: soubor má jiného zapisovatele (in_use), nejde otevřít
     * k zápisu, nebo si to vyžádal volající (IDE8_OPEN_READONLY).
     * Podle něj se vede evidence zapisovatelů (ide8_file_writer()).
     */
    uint8_t readonly;
    /**
     * 1 = obraz chrání přehrání záznamu vstupů: stroj běží dál se stavem
     * z přehrávání a mohl by zapisovat do vráceného obrazu uživatele. Trvá
     * do resetu od uživatele, nového vložení nebo zrušení v menu. Program
     * ho vidí jako `readonly`, zapisovatelem souboru ale disk zůstává.
     * Nastavuje ide8_drive_set_replay_protect(), do INI se neukládá.
     */
    uint8_t replay_protect;
    uint8_t in_use;           /**< 1 = readonly proto, že soubor při otevření zapisovalo jiné médium (mediafile_writer.h) */
    st_FDC_FILEID id;         /**< identita otevřeného souboru, bez obrazu prázdná; vlastní ji modul */
    en_IDE8_DRIVE drive_id;
    int geo_c;
    int geo_h;
    int geo_s;
    FILE *fp;                        /**< otevřený obraz bez bufferu v procesu, NULL = žádný */
    uint32_t total_blocks;           /**< počet celých sektorů v souboru obrazu; roste jen zápisem */
    uint8_t cache[IDE8_SECTOR_SIZE]; /**< data přenášeného sektoru */
    int data_pos;                    /**< poloha v cache; po skončeném přenosu 512 nebo 513 */
    int sector_count;                /**< kolik sektorů zbývá: při čtení za tím, který je v cache, při zápisu včetně přijímaného */
    en_IDE8_CMD cmd;
    en_IDE8_ADDRESSING addressing;
    en_IDE8_BUSMODE busmode;
    uint8_t status;
    uint32_t block;                  /**< číslo přenášeného sektoru od 0 (LBA) */
} st_IDE8_DRIVE;

typedef struct st_IDE8
{
    st_IDE8_DRIVE drive[IDE8_DRIVES_COUNT];
    en_IDE8_DRIVE selected;
    uint8_t regSECTOR_COUNT;
    uint8_t regSECTOR;
    uint16_t regCYLINDER;
    uint8_t regHEAD;
    uint8_t regFEATURES;
} st_IDE8;

extern st_IDE8 g_ide8;

#define IDE8_TEST_MASTER_CONNECTED (g_ide8.drive[IDE8_DRIVE_MASTER].connected == IDE8_STATE_CONNECTED)
#define IDE8_TEST_SLAVE_CONNECTED (g_ide8.drive[IDE8_DRIVE_SLAVE].connected == IDE8_STATE_CONNECTED)
#define IDE8_TEST_CONNECTED (IDE8_TEST_MASTER_CONNECTED || IDE8_TEST_SLAVE_CONNECTED)

#define IDE8_HEAD_BUSMODEMASK (0x01 << 6)
#define IDE8_HEAD_MSMASK (0x01 << 4)

#define ide8_drive_get_filepath(drive_id) (g_ide8.drive[drive_id].filepath)
/**
 * @brief Cesta právě otevřeného obrazu disku @p drive_id (st_IDE8_DRIVE::image_path), NULL = žádný.
 *
 * Platí do dalšího ide8_drive_open_image() / ide8_drive_close_image() téhož disku
 * (emu vlákno nebo pod device_state_lock()).
 */
#define ide8_drive_get_image_path(drive_id) (g_ide8.drive[drive_id].image_path)
#define ide8_drive_get_connected(drive_id) (g_ide8.drive[drive_id].connected)

#ifdef __cplusplus
extern "C"
{
#endif

    void ide8_init(void);
    /**
     * @brief Zavře obrazy obou disků a uvolní cesty z INI.
     * @pre Konfigurace jádra už je sebraná (cfgmain_exit_core()).
     * @post filepath obou disků je NULL; zámek stavu zařízení vezme, když ho volající nedrží.
     */
    void ide8_exit(void);
    void ide8_reset(void);

    uint8_t ide8_read_byte(en_IDE8_ADDR addr);
    void ide8_write_byte(en_IDE8_ADDR addr, uint8_t value);

    /**
     * @brief Připojí nebo odpojí disk na pokyn uživatele (menu, MCP).
     *
     * Připojení otevře obraz z INI a chybějící založí; když ho otevřít nejde,
     * disk zůstane odpojený. Volba se uloží do INI, i když ji dřív připnul
     * neúspěšný start nebo snapshot.
     *
     * @param drive_id  Disk.
     * @param connected Cílový stav; shodný se současným nic neotevírá ani nezavírá.
     * @pre Emu vlákno pod device_state_lock().
     */
    void ide8_drive_set_connected(en_IDE8_DRIVE drive_id, en_IDE8_STATE connected);
    /**
     * @brief Zavře otevřený obraz disku (nic, když žádný není).
     *
     * Byl-li obraz otevřený jako dočasný soubor emulátoru
     * (ide8_drive_open_temp_image(), image_is_temp), soubor po zavření
     * smaže (chyba smazání se jen vypíše na stderr, např. soubor už
     * smazaný). Jiný obraz se nikdy nemaže. Volá se při vysunutí, před
     * otevřením jiného obrazu (ide8_drive_open_image()), při odpojení disku
     * a při ukončení (ide8_exit()).
     *
     * @param drive Disk.
     * @post connected == IDE8_STATE_DISCONNECTED, fp == NULL,
     *       image_path == NULL, image_is_temp == 0, readonly == 0, replay_protect == 0,
     *       in_use == 0, id prázdná; rozdělaný přenos je
     *       zrušený (cmd IDE8_CMD_NONE, stav bez DRQ).
     */
    void ide8_drive_close_image(st_IDE8_DRIVE *drive);

    /**
     * @brief Skončí zápis programu na disk chybou? (readonly nebo replay_protect)
     * @param drive Disk.
     * @return true = ano; bez obrazu false.
     */
    bool ide8_drive_is_readonly(const st_IDE8_DRIVE *drive);

    /**
     * @brief Zapne nebo zruší ochranu disku po přehrání záznamu vstupů.
     *
     * Obraz se neotevírá znovu, INI ani st_IDE8_DRIVE::readonly se nemění.
     * Zapnutí zruší rozdělaný zápis sektoru (ide8_drive_check_transfer()).
     * @param drive Disk; bez obrazu se nic nezapne.
     * @param on    true = chránit.
     * @pre Emu vlákno pod device_state_lock() nebo v pauze.
     */
    void ide8_drive_set_replay_protect(st_IDE8_DRIVE *drive, bool on);

    /** @brief Volby ide8_drive_open_image_ex() (bitové příznaky). */
    typedef enum en_IDE8_OPEN
    {
        IDE8_OPEN_CREATE = 0x01,  /**< neexistující soubor založit jako prázdný obraz (jen na pokyn uživatele) */
        IDE8_OPEN_READONLY = 0x02 /**< do obrazu nezapisovat */
    } en_IDE8_OPEN;

    /**
     * @brief Otevře obraz disku (předtím zavře otevřený).
     *
     * Relativní @p filepath se rozřeší proti cfg_dir. Soubor smí mít jen
     * jednoho zapisovatele (mediafile_writer.h): když ho zapisuje jiné médium
     * nebo druhý disk IDE8, otevře se jen pro čtení (readonly, in_use);
     * stejně soubor, který nejde otevřít k zápisu (readonly).
     * st_IDE8_DRIVE::filepath (INI) se nemění.
     *
     * @param drive    Disk.
     * @param filepath Cesta obrazu v UTF-8 (smí být drive->filepath, nesmí
     *                 být drive->image_path - ten zavření obrazu uvolní).
     * @param flags    Příznaky en_IDE8_OPEN.
     * @return EXIT_SUCCESS = otevřeno: connected, image_path = kopie
     *         @p filepath; EXIT_FAILURE = obraz neexistuje (bez
     *         IDE8_OPEN_CREATE), nejde otevřít nebo přečíst (chyba na
     *         stderr), disk zůstane bez obrazu (image_path NULL).
     * @pre Emu vlákno pod device_state_lock(), nebo inicializace.
     */
    int ide8_drive_open_image_ex(st_IDE8_DRIVE *drive, const char *filepath, unsigned flags);

    /**
     * @brief Otevře obraz disku na pokyn uživatele: neexistující soubor založí.
     *
     * Totéž co ide8_drive_open_image_ex() s IDE8_OPEN_CREATE.
     */
    int ide8_drive_open_image(st_IDE8_DRIVE *drive, const char *filepath);

    /**
     * @brief Otevře obraz z INI bez pokynu uživatele (start, návrat po přehrávání).
     *
     * Chybějící soubor se nezaloží. Když obraz otevřít nejde, disk zůstane
     * odpojený, uživatel dostane zprávu a v INI zůstane připojený
     * (snapshot_config_pin_ini_value()), dokud připojení sám nezmění.
     *
     * @param drive Disk; otevírá se jeho filepath.
     * @param flags IDE8_OPEN_READONLY nebo 0.
     * @return Jako ide8_drive_open_image_ex().
     * @pre Emu vlákno pod device_state_lock(), nebo inicializace.
     */
    int ide8_drive_reopen_image(st_IDE8_DRIVE *drive, unsigned flags);

    /**
     * @brief Vysune obraz na pokyn uživatele: zavře ho a v INI zůstane disk odpojený.
     * @param drive Disk.
     * @pre Emu vlákno pod device_state_lock().
     */
    void ide8_drive_eject_image(st_IDE8_DRIVE *drive);

    /**
     * @brief Zapisuje některý disk IDE8 do souboru @p id? (mediafile_writer_find())
     * @param id Identita hledaného souboru.
     * @return Anglický popis zapisovatele, NULL = ne.
     * @pre Emu vlákno nebo inicializace.
     */
    const char *ide8_file_writer(const st_FDC_FILEID *id);

    /**
     * @brief Vloží obraz disku jako uživatel: otevře ho a cestu uloží do INI.
     *
     * Totéž, co výběr obrazu v GUI (ide8_request_set_image()): obraz otevře
     * ide8_drive_open_image() (předtím zavře otevřený) a po úspěchu nahradí
     * st_IDE8_DRIVE::filepath kopií @p filepath. Ta se při ukončení uloží do
     * INI (`hdd0_filepath` / `hdd1_filepath`; sběr hodnoty
     * cfgmain_exit_core(), zápis cfgmain_exit_finish()) a příští start
     * obraz otevře znovu. Volá ji MCP `media_insert` (slot `ide8`).
     *
     * @param drive    Disk.
     * @param filepath Cesta obrazu v UTF-8 (zkopíruje se; smí být relativní
     *                 vůči cfg_dir, nesmí být drive->image_path).
     * @return EXIT_SUCCESS = otevřeno a filepath = kopie @p filepath;
     *         EXIT_FAILURE = obraz nejde otevřít (jako ide8_drive_open_image():
     *         disk zůstane bez obrazu), filepath se nemění.
     * @pre Emu vlákno nebo pod device_state_lock().
     */
    int ide8_drive_insert_image(st_IDE8_DRIVE *drive, const char *filepath);

    /**
     * @brief Otevře dočasný soubor emulátoru jako obraz disku; při zavření ho smaže.
     *
     * Pro obraz, který emulátor sám vytvořil v adresáři pro dočasné
     * soubory (určeno pro MCP `media_insert` s `bytes_b64`, soubor
     * `mcp-media-XXXXXX`, volá ji debugger/dbgapi.c při
     * st_DBGAPI_MEDIA_PARAM::filepath_is_temp): otevře ho jako ide8_drive_open_image()
     * (st_IDE8_DRIVE::filepath, tedy INI, se nemění) a označí
     * image_is_temp, takže ide8_drive_close_image() soubor smaže při
     * vysunutí, vložení jiného obrazu, odpojení disku a ukončení. Na
     * Windows je otevřený soubor jinak nesmazatelný.
     *
     * @param drive    Disk.
     * @param filepath Cesta dočasného souboru (UTF-8, absolutní; zkopíruje
     *                 se). Smí to být jen soubor, který vytvořil emulátor
     *                 a nikdo jiný ho nepotřebuje - nikdy cesta od
     *                 uživatele ani z INI.
     * @return EXIT_SUCCESS = otevřeno, image_is_temp = 1;
     *         EXIT_FAILURE = nejde otevřít (jako ide8_drive_open_image()),
     *         soubor se nemaže (smaže ho volající).
     * @pre Emu vlákno nebo pod device_state_lock().
     */
    int ide8_drive_open_temp_image(st_IDE8_DRIVE *drive, const char *filepath);

    /**
     * @brief Zruší rozdělané čtení nebo zápis sektorů, které disk nemůže dokončit.
     *
     * Volá načtení snapshotu po obnově registrů: disk je bez obrazu,
     * přenášený sektor v otevřeném obrazu není povolený, nebo jde o zápis
     * na disk jen pro čtení.
     *
     * @param drive Disk.
     * @post Platí invariant st_IDE8_DRIVE; zrušený přenos má cmd
     *       IDE8_CMD_NONE a stav bez DRQ.
     */
    void ide8_drive_check_transfer(st_IDE8_DRIVE *drive);

    /**
     * @brief Velikost obrazu připojeného disku v bajtech (záznam vstupů).
     *
     * @param drive_id disk
     * @return velikost souboru, 0 = disk nepřipojený nebo prázdný, -1 = chyba souboru
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    int64_t ide8_drive_image_size(en_IDE8_DRIVE drive_id);

    /**
     * @brief Callback pro ide8_drive_read_image(): další úsek obsahu obrazu.
     * @param data úsek (platný jen během volání)
     * @param len  délka úseku v bajtech
     * @param user ukazatel volajícího
     */
    typedef void (*ide8_image_chunk_cb)(const uint8_t *data, size_t len, void *user);

    /**
     * @brief Projde obsah obrazu připojeného disku po úsecích (záznam vstupů).
     *
     * Čte otevřený soubor od začátku do konce po úsecích
     * (obraz může mít stovky MB, do paměti se celý nenačítá). Pozice souboru
     * se změní; každý příkaz IDE8 si ji nastavuje sám.
     *
     * @param drive_id disk
     * @param cb       volá se pro každý úsek v pořadí
     * @param user     předá se do @p cb
     * @return EXIT_SUCCESS; EXIT_FAILURE (disk nepřipojený nebo prázdný, chyba čtení)
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    int ide8_drive_read_image(en_IDE8_DRIVE drive_id, ide8_image_chunk_cb cb, void *user);

#ifdef __cplusplus
}
#endif

#endif /* IDE8_H */
