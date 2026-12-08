/*
 * File:   qdisk.h
 * Author: Michal Hucik <hucik@ordoz.com>
 *
 * Created on 11. února 2016, 18:04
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

#ifndef QDISK_H
#define QDISK_H

#include <stdint.h>

#ifdef WINDOWS
#define COMPILE_FOR_EMULATOR
#undef COMPILE_FOR_UNICARD
#undef FS_LAYER_FATFS
#elif LINUX
#define COMPILE_FOR_EMULATOR
#undef COMPILE_FOR_UNICARD
#undef FS_LAYER_FATFS
#else
#undef COMPILE_FOR_EMULATOR
#define COMPILE_FOR_UNICARD
#define FS_LAYER_FATFS
#endif

#ifdef COMPILE_FOR_EMULATOR
#include "libs/generic_driver/generic_driver.h"
#include "../fdc/fdc_fileid.h"

/**
 * @brief Storage mode pro IMAGE / UNICARD QD image.
 *
 * Volba se persistuje v INI klíči `mz1f11_storage_mode` (TEXT) a aplikuje se
 * při mount v `qdisk_open_image()`. Hodnota zůstává v `st_QDISK.storage_mode`
 * pro runtime větvení (flush guard, switch popup).
 *
 * Hodnoty:
 *  - `QDISK_STORAGE_CACHED`  (0): celé image v RAM (memory_driver), sync do
 *    souboru při reset / umount / exit / manual. Default.
 *  - `QDISK_STORAGE_DIRECT`  (1): immediate write-through na FILE*
 *    (file_driver). Žádný RAM buffer.
 *  - `QDISK_STORAGE_DISCARD` (2): celé image v RAM (memory_driver), ale NIKDY
 *    sync zpět. Pro test runs bez modifikace zdrojového souboru.
 *
 * Existuje jen v emulátor buildu (COMPILE_FOR_EMULATOR); UC FW build storage
 * mode nemá - FS_LAYER cesta je vždy ekvivalentní DIRECT.
 */
typedef enum en_QDISK_STORAGE_MODE
{
    QDISK_STORAGE_CACHED  = 0,
    QDISK_STORAGE_DIRECT  = 1,
    QDISK_STORAGE_DISCARD = 2
} en_QDISK_STORAGE_MODE;
#endif

// tuto hodnotu jseme kdysi v konferenci namerili jako max
// #define QDISK_FORMAT_SIZE            61454

// v teto velikosti se ke mne dostal udajne "lehce nafoukly" image od Mikese
#define QDISK_FORMAT_SIZE 82958

/*
 *  Podle provedenych mereni se povedlo na QD zapsat nad ramec formatu
 * jeste jeden MZF o velikosti 0x1a80
 *
 */
#define QDISK_IMAGE_MAX_SIZE (QDISK_FORMAT_SIZE + 84 + 0x1a80)

#define QDISK_DISCONNECTED 0
#define QDISK_CONNECTED 1

#define QDSIO_CHANNEL_A 0
#define QDSIO_CHANNEL_B 1

#define QDSTS_NO_DISC 0
#define QDSTS_IMG_READY 1
#define QDSTS_HEAD_HOME 2
#define QDSTS_IMG_SYNC 4
#define QDSTS_IMG_READONLY 8

#define QDISK_TYPE_IMAGE 0
#define QDISK_TYPE_VIRTUAL 1
#define QDISK_TYPE_UNICARD 2

#ifndef FS_LAYER_FATFS
#define QDISKK_FILENAME_LENGTH 1024
#endif

#define QDISK_VIRT_TEMP_FNAME "qd_temp.tmp"

#define QDISK_MZF_FILENAME_LENGTH 17

typedef enum en_QDSIO_ADDR
{
    QDSIO_ADDR_DATA_A = 0,
    QDSIO_ADDR_DATA_B,
    QDSIO_ADDR_CTRL_A,
    QDSIO_ADDR_CTRL_B
} en_QDSIO_ADDR;

typedef enum en_QDSIO_REGADRR
{
    QDSIO_REGADDR_0 = 0, /* zakladni prikazy */
    QDSIO_REGADDR_1,     /* nastaveni generovani interruptu a signalu Wait/Ready */
    QDSIO_REGADDR_2,     /* vektor preruseni (zastoupen jen u kanalu B) */
    QDSIO_REGADDR_3,     /* rizeni prijmu */
    QDSIO_REGADDR_4,     /* nastaveni vlastnosti prenosu */
    QDSIO_REGADDR_5,     /* nastaveni odesilani */
    QDSIO_REGADDR_6,     /* sync1 */
    QDSIO_REGADDR_7      /* sync2 */
} en_QDSIO_REGADRR;

typedef enum en_QDSIO_WR0CMD
{
    QDSIO_WR0CMD_NONE = 0,
    QDSIO_WR0CMD_SDLC_STOP,        /* ukoncit vysilani (pouze v rezimu SDLC) */
    QDSIO_WR0CMD_RESET_INTF,       /* reset priznaku preruseni */
    QDSIO_WR0CMD_RESET,            /* reset kanalu */
    QDSIO_WR0CMD_ENABLE_INT,       /* povol generovani interruptu pri dalsim prijatem znaku */
    QDSIO_WR0CMD_RESET_OUTBUF_INT, /* resetuj generovani interruptu pri prazdnem output bufferu */
    QDSIO_WR0CMD_RESET_ERRFL,      /* reset  priznaku chyby */
    QDSIO_WR0CMD_RETI              /* navrat z preruseni */
} en_QDSIO_WR0CMD;

typedef struct st_QDSIO_CHANNEL
{
    char name;
    en_QDSIO_REGADRR REG_addr;
    uint8_t Wreg[8];
    uint8_t Rreg[3];
} st_QDSIO_CHANNEL;

typedef enum st_QDISK_VRTSTS
{
    QDISK_VRTSTS_QDHEADER,
    QDISK_VRTSTS_MZFHEAD,
    QDISK_VRTSTS_MZFBODY,
    QDISK_VRTSTS_FREE_FILEAREA,
    QDISK_VRTSTS_WR_MZFHEAD,
    QDISK_VRTSTS_WR_MZFBODY,
    QDISK_VRTSTS_FORMATING,
} st_QDISK_VRTSTS;

/* 0x0000 - 0x0007 ( 8 bajtu ) */
typedef struct st_QDISK_HEADER
{
    uint8_t start_sign[4];     /* 0x00, 0x16, 0x16, 0xa5 */
    uint8_t file_blocks_count; /* pocet pouzitych bloku (resp. pocet souboru * 2) */
    uint8_t crc[3];            /* C, R, C */
} st_QDSTRT_BLOCK;

/* 0x0008 - 0x00051 ( 10 + 64 = 74 bajtu ) */
typedef struct st_QDISK_MZF_HEADER
{
    uint8_t start_sign[4];   /* 0x00, 0x16, 0x16, 0xa5 */
    uint8_t mzf_header_sign; /* 0x00 */
    uint16_t data_size;      /* 0x40, 0x00 - tzn: 64 bajtu */
    uint8_t mzf_ftype;
    uint8_t mzf_fname[16];
    uint8_t mzf_fname_end; /* 0x0d */
    uint8_t unused1[2];    /* 0x00 */
    uint16_t mzf_size;
    uint16_t mzf_start;
    uint16_t mzf_exec;
    uint8_t mzf_header_description[38]; /* Prvnich 38 bajtu z mzf description */
    uint8_t crc[3];                     /* C, R, C */
} st_QDISK_MZF_HEADER;

/* 0x0052 - 0x???? ( 10 + body_size bajtu ) */
typedef struct st_QDISK_MZF_BODY
{
    uint8_t start_sign[4];   /* 0x00, 0x16, 0x16, 0xa5 */
    uint8_t mzf_body_sign;   /* 0x05 */
    uint16_t data_size;      /* body_size */
    uint8_t mzf_body[65535]; /* body [ body_size ] */
    uint8_t crc[3];          /* C, R, C */
} st_QDISK_MZF_BODY;

typedef struct st_QDISK
{
    unsigned connected;
    unsigned type;
    unsigned status;

    st_QDSIO_CHANNEL channel[2];
#ifdef COMPILE_FOR_UNICARD
    /* UC FW build: drží FILE* handle nad otevřeným .mzq souborem v FATFS.
     * V emulátoru build se I/O cesta řeší přes generic_driver (st_HANDLER
     * handler níže), tohle pole tedy v emulátoru build neexistuje. */
    FILE *image_fp;
#endif
    uint16_t out_crc16;
    unsigned image_position;

    unsigned virt_status;
    unsigned virt_files_count;
    unsigned virt_file_num;
    char virt_saved_filename[QDISK_MZF_FILENAME_LENGTH + 4];
    uint16_t virt_mzfbody_size;
    FILE *mzf_fp;
#ifdef COMPILE_FOR_EMULATOR
    char *ui_std_filepath;
    char *ui_virt_filepath;
    int ui_wrprt;

    /* Fáze 1 (qdisk-rewrite): generic_driver napojení pro IMAGE / UNICARD.
     * VIRTUAL režim handler nepoužívá. Storage mode volba (CACHED / DIRECT
     * / DISCARD) přijde v pozdější fázi - aktuálně se vždy používá
     * g_memory_driver_static (= CACHED ekvivalent). */
    st_HANDLER handler;        /**< generic_driver handle pro IMAGE / UNICARD */
    int handler_valid;         /**< 1 = handler je otevřený, je třeba close */
    char filename[1024];       /**< plná cesta k aktuálně mountnutému image souboru; u obrazu z paměti jen jmenovka */

    /* Původ obrazu v handleru. Kopie z paměti se smí zapsat jen do souboru,
     * ze kterého byl obraz načten (qdisk_sync_drive(),
     * qdisk_drive_force_save_to_file()): `filename` totiž může po načtení
     * snapshotu záznamu vstupů nést jméno ze snapshotu (snap_qdisk.c).
     * Invarianty: file_backed != 0 jen při handler_valid != 0 a pak `fileid`
     * drží identitu souboru z okamžiku vložení; file_backed == 0 znamená
     * prázdnou `fileid`. replay_image != 0 jen při handler_valid != 0 a
     * file_backed == 0. Nastavuje vložení, nuluje zavření obrazu. */
    int file_backed;           /**< 1 = obraz byl načten ze souboru (režim cached, direct i discard) */
    int replay_image;          /**< 1 = obraz nasadil qdisk_mount_image_buffer() (přehrání vstupů) */
    st_FDC_FILEID fileid;      /**< identita souboru obrazu z okamžiku vložení (fdc_fileid.h); vlastní ji mechanika */
    /** Úplná obnovovací kopie obrazu z posledního neúspěšného uložení (generic_driver_save_memory_safe(),
     *  qdisk_rescue_path()). Patří vloženému obrazu: soubor kopie smaže jen úspěšné uložení téhož obrazu
     *  nebo novější úplná kopie; zavření obrazu (qdisk_image_origin_clear()) cestu zapomene a soubor
     *  nechá na disku. Druhá mechanika (qdisk_aux_*) kopii nevede (path NULL). */
    st_GENERIC_DRIVER_RESCUE rescue;

    /* Fáze 2 (qdisk-rewrite): 3-state Read-Only model (paralela k FDC).
     *
     *   user_readonly = persistentní user volba (CFGELM "mz1f11_write_protected")
     *   fs_readonly   = runtime auto-detekce z filesystému (W_OK access);
     *                   1 také pro obraz QDF (emulátor ho umí jen číst,
     *                   qdisk_qdf.h)
     *   shared_readonly = ochrana kvůli sdílení: do souboru už zapisuje jiné
     *                   médium (RAM disk, FDD, druhá mechanika karty; E25 P2,
     *                   mediafile_writer.h); stav běhu, do INI se neukládá
     *   readonly      = efektivní (= user_readonly || fs_readonly || shared_readonly)
     *
     * Status flag QDSTS_IMG_READONLY i handler.status READ_ONLY bit reflektují
     * efektivní hodnotu. Pole se přepočítává v qdisk_open_image() a v
     * qdisk_set_write_protected(); v qdisk_close() se vynulují. */
    int user_readonly;         /**< persistentní user pref (mirror CFGELM mz1f11_write_protected) */
    int fs_readonly;           /**< runtime: soubor nemá W_OK přístup, nebo jde o obraz QDF (jen pro čtení) */
    int shared_readonly;       /**< 1 = soubor obrazu má při vložení jiného zapisovatele (E25 P2); vynuluje zavření obrazu a zrušení ochrany bez jiného zapisovatele */
    int readonly;              /**< efektivní = user_readonly || fs_readonly || shared_readonly */

    /* Fáze 3 (qdisk-rewrite): volba storage mode (CACHED / DIRECT / DISCARD).
     * Hodnota se čte z CFGELM mz1f11_storage_mode v qdisk_open_image() a řídí
     * jaký generic_driver se použije pro mount + zda se flushne při close. */
    en_QDISK_STORAGE_MODE storage_mode; /**< aktuální storage mode mountnutého image */
#endif
} st_QDISK;

extern st_QDISK g_qdisk;


#define QDISK_TEST_CONNECTED (g_qdisk.connected == QDISK_CONNECTED)
#define QDISK_TEST_TYPE_IMAGE (g_qdisk.type == QDISK_TYPE_IMAGE)
#define QDISK_TEST_TYPE_VIRTUAL (g_qdisk.type == QDISK_TYPE_VIRTUAL)
#define QDISK_TEST_TYPE_UNICARD (g_qdisk.type == QDISK_TYPE_UNICARD)


#define QDISK_TEST_IS_WRITE_PROTECTED (g_qdisk.status & QDSTS_IMG_READONLY)

#define QDISK_SET_CONNECTED() (g_qdisk.connected = QDISK_CONNECTED)
#define QDISK_SET_DISCONNECTED() (g_qdisk.connected = QDISK_DISCONNECTED)

#define QDISK_SET_TYPE_IMAGE() (g_qdisk.type = QDISK_TYPE_IMAGE)
#define QDISK_SET_TYPE_VIRTUAL() (g_qdisk.type = QDISK_TYPE_VIRTUAL)
#define QDISK_SET_TYPE_UNICARD() (g_qdisk.type = QDISK_TYPE_UNICARD)

#ifdef COMPILE_FOR_EMULATOR
#define QDISK_TEST_STD_PATH_IS_SET (g_qdisk.ui_std_filepath != NULL && g_qdisk.ui_std_filepath[0] != 0)
#define QDISK_TEST_VIRT_PATH_IS_SET (g_qdisk.ui_virt_filepath != NULL && g_qdisk.ui_virt_filepath[0] != 0)
#define qdisc_get_ui_std_filepath() (g_qdisk.ui_std_filepath)
#define qdisc_get_ui_virt_filepath() (g_qdisk.ui_virt_filepath)
#endif


#ifdef __cplusplus
extern "C"
{
#endif

    void qdisk_init(void);
    /**
     * @brief Ukončí Quick Disk: zavře obraz hlavní mechaniky a druhou mechaniku karty.
     *
     * V emulátoru uvolní obraz hlavní mechaniky BEZ ukládání
     * (qdisk_release(), rc-save E2b): poslední pokus o uložení udělala
     * příprava ukončení (media_exit_at_exit()). Druhá mechanika karty
     * (DIRECT) dopíše vyrovnávací paměť stdio (qdisk_aux_close()). Uvolní
     * cesty pro menu.
     *
     * @pre Emu vlákno v úklidu při konci emulace, po media_exit_at_exit().
     */
    void qdisk_exit(void);
    uint8_t qdisk_read_byte(en_QDSIO_ADDR SIO_addr);
    void qdisk_write_byte(en_QDSIO_ADDR SIO_addr, uint8_t value);
    /**
     * @brief Zavře obraz hlavní mechaniky a předtím uloží změny (qdisk_sync_drive()).
     *
     * Výsledek uložení zahodí: zásahy uživatele ukládají předem
     * (qdisk_save_before_release()) a odmítnou se, když to nejde.
     * Obnovovací kopii jen zapomene (soubor zůstane). Pracuje jen
     * s připojenou mechanikou.
     */
    void qdisk_close(void);
#ifdef COMPILE_FOR_EMULATOR
    /**
     * @brief Uvolní obraz hlavní mechaniky bez ukládání (ukončení emulátoru).
     *
     * Jako qdisk_close(), ale bez qdisk_sync_drive(): změny v paměti zahodí
     * bez pokusu o zápis, neotevře znovu originál a obnovovací kopii nesmaže
     * (jen ji zapomene, cestu vypíše na stderr). DIRECT při zavření souboru
     * dopíše vyrovnávací paměť stdio (fclose()).
     *
     * @pre Emu vlákno; neuložené změny už řešila příprava ukončení
     *      (media_exit_prepare()) nebo je uživatel odvolal.
     * @post Mechanika bez obrazu (status bez QDSTS_IMG_READY).
     */
    void qdisk_release(void);
#endif
    void qdisk_open(void);
    void qdisk_ui_mount(void);
    void qdisk_umount(void);
    /** @brief Ochrana proti zápisu podle volby uživatele; viz Doxygen v qdisk.c (0 = provedeno, -1 = jiný zapisovatel, -2 = obraz nejde znovu načíst, -3 = jméno označuje jiný soubor). */
    int qdisk_set_write_protected(int value);
    /**
     * @brief Uloží jen volbu ochrany proti zápisu do nastavení (`mz1f11_write_protected`).
     *
     * Vložený obraz se nemění; volbu převezme až příští otevření obrazu
     * (MCP media_insert před qdisk_mount_path()).
     * @param value 1 = chránit, 0 = nechránit.
     */
    void qdisk_store_write_protected_pref(int value);
    void qdisk_create_image(char *filename);
    void qdisk_activate_unicard_boot_loader(void);
    void qdisk_deactivate_unicard_boot_loader(void);
    int qdisc_get_write_protected(void);

#ifdef COMPILE_FOR_EMULATOR
    /**
     * @brief Mount image nebo adresáře virtuálního QD (výběr z dialogu).
     *
     * Image (`is_dir` == 0, typ IMAGE): neexistující soubor se vytvoří
     * (nový obraz MZQ), pak qdisk_open_image() (cesta do INI). Neexistující
     * soubor s příponou .qdf se nevytvoří (vznikl by zapisovatelný MZQ
     * se jménem QDF): chyba přes baseui_error() a návrat -2, mechanika
     * se nemění. Adresář (`is_dir` != 0, typ VIRTUAL):
     * qdisk_virt_open_directory(). Obnoví cestu pro menu.
     * Je-li médium po otevření připravené, zapíše cestu do historie
     * naposledy vložených médií (recent_media_add(RECENT_MEDIA_QD)).
     *
     * @param path   Cesta (zkopíruje se).
     * @param is_dir 0 = soubor image, jinak adresář.
     * @return 0 = mount proveden (chyby otevření hlásí qdisk sám);
     *         -1 = prázdná cesta nebo typ mechaniky neodpovídá `is_dir`;
     *         -2 = nový obraz s příponou .qdf (nevytváří se).
     * @pre Emu vlákno (zásah device_request) nebo emulace nestojí
     *      uprostřed přístupu na QD.
     */
    int qdisk_mount_path(const char *path, int is_dir);

    /**
     * @brief Vloží existující obraz MZ-1F11 bez zápisu do nastavení (INI).
     *
     * Pro obraz z dočasného souboru (MCP `media_insert` s `bytes_b64`):
     * otevře obraz jako qdisk_mount_path(), ale `mz1f11_std_filepath`
     * a `mz1f11_write_protected` (CFGELM) se nezmění, příští start tedy
     * vloží obraz z INI. Ochrana proti zápisu @p readonly platí jen pro
     * vložený obraz (jako override zavaděče Unicard). Obraz se nevytváří
     * a do historie naposledy vložených médií se nezapisuje. Menu ukáže
     * cestu vloženého obrazu.
     *
     * Mechaniku, která není připojená jako MZ-1F11 (typ IMAGE), nejdřív
     * přepne stejnými kroky jako volba v menu
     * (qdisk_switch_to_mz1f11_no_open(), sdílí ji
     * qdisk_apply_connection(QDISK_REQ_MZ1F11)), jen bez otevření obrazu
     * z nastavení; typ mechaniky se tím změní i v INI. Cesta
     * `mz1f11_std_filepath` se nemění ani tehdy, když soubor z nastavení
     * neexistuje (volba v menu by ji smazala a ohlásila chybu).
     *
     * Omezení: každé qdisk_open() (např. změna režimu úložiště, nové
     * připojení mechaniky, načtení snapshotu se změnou typu, konec
     * přehrávání vstupů) otevře znovu obraz podle INI, ne tento obraz.
     *
     * @param path     Cesta k existujícímu souboru `.mzq` (zkopíruje se).
     * @param readonly 1 = ochrana proti zápisu, 0 = bez ochrany (souborová
     *                 ochrana souboru platí dál).
     * @param[out] switched Nepovinné (NULL): 1 = mechanika se přepnula na
     *                 MZ-1F11, jinak 0.
     * @return 0 = otevření provedeno (zda je obraz připravený, ukáže
     *         `g_qdisk.filename` / `status`; chybu hlásí qdisk sám);
     *         -1 = prázdná cesta (beze změny).
     * @pre Emu vlákno pod device_state_lock().
     * @post Mechanika je připojená jako MZ-1F11; úspěch: `g_qdisk.filename`
     *       = @p path. `mz1f11_std_filepath` a `mz1f11_write_protected`
     *       beze změny.
     */
    int qdisk_mount_image_keep_cfg(const char *path, int readonly, int *switched);

    /**
     * @brief Vrať aktuální storage mode jako string z CFGELM.
     *
     * Hodnota je vždy jedna z "cached"/"direct"/"discard" (CFGELM default
     * "cached" garantuje, že nevrací NULL nebo prázdný string).
     *
     * @return Konstantní string z CFGELM bufferu. NEUVOLŇOVAT.
     */
    const char *qdisk_get_storage_mode_str(void);

    /**
     * @brief Aplikuje switch storage mode - zapíše do CFGELM a remountuje.
     *
     * Volá `cfgelement_set_text_value(g_elm_storage_mode, target)` a pokud je
     * aktuálně mountnutý image, provede close + open (čte INI znovu, čímž se
     * aplikuje nový mode i nový driver). Bez popup logiky - volá se přímo
     * pokud není potřeba prompt (UI vrstva má vlastní switch popup).
     *
     * @param target_mode "cached" | "direct" | "discard". Neznámá hodnota =
     *                    fallback na CACHED (přes parser).
     */
    void qdisk_apply_storage_mode_switch(const char *target_mode);

    /**
     * @brief Existují aktuálně dirty RAM změny v memory bufferu?
     *
     * Pro switch popup trigger - oznámí, zda by switch mode v CACHED nebo
     * DISCARD znamenal ztrátu dat (memspec.updated && handler MEMORY).
     *
     * @return 1 = handler je memory + updated flag set, 0 = nic dirty
     *         (mounted DIRECT, nemountnut, nebo no writes since open).
     */
    int qdisk_drive_has_ram_changes(void);

    /**
     * @brief Existují neuložené změny, které čekají na flush do souboru?
     *
     * Veřejný equivalent interního flush-guard testu. Vrací 1 pouze pokud
     * by `qdisk_sync_drive()` měl skutečně co zapsat - tj. handler je MEMORY,
     * není R/O, storage_mode == CACHED a memspec.updated flag je set. Pro
     * UI accelerator (Save now menu item enable/disable) a snapshot save
     * warning hook.
     *
     * @return 1 = dirty (CACHED + memory + !RO + updated), 0 = clean nebo n/a.
     */
    int qdisk_drive_has_unsaved_changes(void);

    /**
     * @brief Flushne RAM buffer image souboru do souboru (jen pokud je co).
     *
     * Veřejný obal nad interním flush helperem. Provede save pouze pokud
     * `qdisk_drive_has_unsaved_changes()` vrací 1; jinak no-op s návratem 1.
     * Obraz DIRECT (souborový handler) nemá kopii k uložení: jeho zápisy
     * se dopíší z vyrovnávací paměti stdio (generic_driver_flush_file(),
     * E28 N23), aby je předání souboru jinému médiu mělo v souboru.
     * Po úspěšném flushi se `memspec.updated` vynuluje. Volat z UI vrstvy
     * (Save now), lifecycle hooků (close, motor-off, exit) a snapshot
     * save pre-flush.
     *
     * Kopie v paměti se ukládá bezpečnou operací generic_driver_save_memory_safe()
     * (rc-save E2a): nejdřív úplná obnovovací kopie vedle originálu (když tam
     * nejde, v `<adresář profilu>/rescue`), pak přepis originálu bez počátečního
     * zkrácení; originál smazaný za běhu se vytvoří znovu jako nový soubor. Selže-li kopie, originál zůstane beze
     * změny; selže-li přepis originálu, kopie zůstane (qdisk_rescue_path())
     * a důvod s její cestou zapíše media_unsaved_note().
     *
     * Zapisuje se jen do souboru, ze kterého byl obraz načten: když
     * `filename` označuje jiný soubor (identita souboru z vložení,
     * fdc_fileid.h) nebo obraz ze souboru nepochází, nezapíše se nic,
     * `memspec.updated` zůstane a uživatel dostane zprávu
     * (baseui_show_message_tr(); u obrazu z paměti jen záznam na stderr).
     *
     * @return 1 = OK (uloženo nebo dopsáno, nebo nebylo co), 0 = chyba zápisu
     *         (kterákoli fáze kopie nebo přepisu originálu, i krátký zápis),
     *         nebo zápis odmítnutý kvůli jinému cílovému souboru; změny pak
     *         zůstanou s příznakem `updated` a volající přechod odmítne.
     *         Selhání se zapíše jako poslední selhání uložení
     *         (media_unsaved_note(): soubor a důvod).
     * @pre Emu vlákno, pozastavená emulace nebo ukončování.
     */
    int qdisk_sync_drive(void);

    /**
     * @brief Uloží změny Quick Disku před zavřením obrazu uživatelem.
     *
     * Fáze uložení předem (pravidlo dvou fází, E26c) pro vysunutí, výměnu
     * obrazu a odpojení nebo přepnutí mechaniky: zavření (qdisk_close())
     * kopii CACHED ukládá, ale selhání jen ohlásí a změny zahodí. Zásah,
     * který obraz zavírá, proto volá tuto funkci dřív: uloží změny
     * (qdisk_sync_drive()) a když to nejde, zásah se odmítne a obraz
     * i změny zůstanou. Při výslovném zahození (media_unsaved_discarding())
     * mechanika změny, které uložit nejde, zahodí (`memspec.updated` = 0
     * přes media_unsaved_discard_clear_updated(), řádek na stderr přes
     * media_unsaved_discard_failed()) a zavření je už neukládá. Když zásah
     * potom neproběhne (výsledek nenulový) a obraz zůstane vložený,
     * media_unsaved_discard_end() příznak změn vrátí: odmítnutý zásah
     * změny nezahodí.
     *
     * @return 1 = obraz smí zavřít (uloženo, nebylo co ukládat, bez obrazu,
     *         zahozeno); 0 = změny nejde uložit, zásah odmítnout (poslední
     *         selhání v media_unsaved_last()).
     * @pre Emu vlákno, zásah device_request nebo příkaz MCP pod device_state_lock().
     * @post Při 1 nemá mechanika neuložené změny, které by zavření ukládalo.
     */
    int qdisk_save_before_release(void);

    /**
     * @brief Kontrola nového obrazu před výměnou vloženého obrazu Quick Disku.
     *
     * Vložení zavírá dosavadní obraz dřív, než otevře nový; když nový nejde
     * otevřít, mechanika by zůstala prázdná. Zásah výměny proto nejdřív
     * zkusí existující nový soubor otevřít pro čtení. Neexistující soubor
     * projde (vložení ho vytvoří jako dřív) a prázdné mechaniky se kontrola
     * netýká.
     *
     * @param new_path Nový obraz (UTF-8).
     * @return 0 = pokračovat; -1 = mechanika drží obraz a nový soubor
     *         existuje, ale nejde otevřít (výpis na stderr), nic se nemění.
     * @pre Jako qdisk_save_before_release().
     */
    int qdisk_check_replace(const char *new_path);

    /**
     * @brief Vynucený save RAM bufferu do souboru (bypass storage_mode gate).
     *
     * Uloží kopii bezpečnou operací jako qdisk_sync_drive() (obnovovací kopie,
     * pak přepis originálu; selhání zapíše media_unsaved_note()), pokud je handler
     * typu MEMORY a není R/O - bez ohledu na storage_mode (= zapíše i pro
     * DISCARD). Po úspěšném flushi se `memspec.updated` vynuluje. Použití:
     * "Save and switch" akce ve storage switch popupu (DISCARD -> jiný mod),
     * kde user explicitně chce uložit i přes aktuální DISCARD nastavení.
     *
     * Stejná pojistka cílového souboru jako u qdisk_sync_drive(): do jiného
     * souboru, než ze kterého byl obraz načten, se nezapíše nic. Nezapíše
     * se nic ani tehdy, když soubor zapisuje jiné médium (FDD, RAM disk,
     * druhá mechanika karty; E26 N15, se zprávou uživateli): kopie v paměti
     * je starší než jeho zápisy. Mechanika karty Unicard s obrazem ze
     * souboru (`QDISK_TEST_TYPE_UNICARD`) kopii neukládá nikdy (E26b R1,
     * se zprávou uživateli): kopii má jen s Read-only SD a ta se na SD
     * nesmí dostat. Kopie i příznak změn se při odmítnutí nemění.
     *
     * @return 1 = OK, 0 = neaplikovatelné (no handler / file / RO), zápis
     *         odmítnutý kvůli jinému cílovému souboru, jinému
     *         zapisovateli nebo mechanice karty, nebo chyba zápisu.
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    int qdisk_drive_force_save_to_file(void);

    /**
     * @brief Cesta k úplné obnovovací kopii obrazu Quick Disku.
     *
     * Kopii zapíše uložení obrazu v paměti (qdisk_sync_drive(),
     * qdisk_drive_force_save_to_file()) před přepisem originálu (vedle
     * originálu, nebo v `<adresář profilu>/rescue`, když vedle nejde); zůstane jen
     * tehdy, když přepis originálu selhal (originál může být neúplný), nebo
     * když po takovém selhání nešla vytvořit novější kopie. Kopii vlastní
     * vložený obraz: smaže ji až úspěšné uložení téhož obrazu (nebo ji
     * nahradí novější úplná kopie); zavření obrazu ji jen zapomene a soubor
     * nechá na disku.
     *
     * @return Cesta (UTF-8, vlastní ji mechanika; platí do dalšího uložení
     *         nebo zavření obrazu), NULL = žádná kopie.
     * @pre Emu vlákno nebo device_state_lock().
     */
    const char *qdisk_rescue_path(void);

    /**
     * @brief Kopie obsahu nasazeného QD obrazu (záznam vstupů).
     *
     * Jen typ IMAGE a UNICARD s otevřeným obrazem: u cached a discard obsah
     * paměti (včetně nezapsaných změn), u direct obsah souboru (po fflush).
     *
     * @param[out] size velikost kopie v bajtech
     * @return nová kopie (g_free), nebo NULL (bez obrazu, virtuální režim,
     *         chyba čtení)
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    uint8_t *qdisk_copy_image(size_t *size);

    /**
     * @brief Nasadí QD obraz z paměti bez zápisu do INI (přehrání vstupů).
     *
     * Předchozí obraz se zavře (cached se zapíše do souboru). Nový obraz je
     * paměťová kopie v režimu discard. Funguje i s odpojenou mechanikou:
     * přehrání ho nasazuje před načtením startovního snapshotu, který
     * připojení, stav a pozici obnoví.
     *
     * @param data     obsah (zkopíruje se)
     * @param size     velikost v bajtech (> 0)
     * @param readonly 1 = jen pro čtení
     * @param label    jméno pro `filename` (diagnostika)
     * @return EXIT_SUCCESS; EXIT_FAILURE (alokace) - pak bez obrazu
     * @pre Emu vlákno nebo pozastavená emulace.
     * @post Při úspěchu `replay_image` = 1 a `file_backed` = 0: obraz se do
     *       souboru nezapíše nikdy a pole média si bere z každého snapshotu
     *       (snap_qdisk.c). Quick Disk má novou generaci média
     *       (media_unsaved.h), stejně jako po každém vložení ze souboru
     *       a po každém zavření obrazu (qdisk_close()).
     */
    int qdisk_mount_image_buffer(const uint8_t *data, uint32_t size, int readonly, const char *label);

    /**
     * @brief Zavře obraz bez zápisu do INI (přehrání vstupů).
     *
     * Jako qdisk_close() (cached se zapíše do souboru), i když mechanika není
     * připojená; stav přejde na "bez disku". Původní obraz vrátí qdisk_open().
     * Držela-li mechanika obraz nebo jméno, dostane Quick Disk novou generaci
     * média (media_unsaved.h): dřívější souhlas se zahozením změn neplatí.
     */
    void qdisk_umount_keep_cfg(void);

    /**
     * @brief Stav Z80 SIO a hlavy druhé mechaniky (qdisk_aux_*) pro snapshot zařízení.
     *
     * Obraz ani jeho cesta v něm nejsou (cestu drží zařízení, které mechaniku
     * zapojilo, obsah je v souboru). `status` nese jen QDSTS_HEAD_HOME
     * a QDSTS_IMG_SYNC; připravenost určuje otevřený obraz.
     */
    typedef struct st_QDISK_SIO_STATE {
        uint8_t reg_addr[2];    /**< Ukazatel registru kanálu A a B (0 až 7). */
        uint8_t wreg[2][8];     /**< Zapisovatelné registry WR0 až WR7 kanálu A a B. */
        uint8_t rreg[2][3];     /**< Čtené registry RR0 až RR2 kanálu A a B. */
        uint8_t status;         /**< Bity QDSTS_*. */
        uint32_t image_position; /**< Pozice hlavy v obrazu (nejvýš QDISK_IMAGE_MAX_SIZE + 1). */
        uint16_t out_crc16;     /**< Stav součtu odchozích dat. */
    } st_QDISK_SIO_STATE;

    /**
     * @brief Otevře obraz ve druhé mechanice Quick Disk (zařízení s vlastním Quick Diskem).
     *
     * Druhá mechanika má stejný model SIO a média jako hlavní (g_qdisk), ale
     * nemá nastavení, menu ani okno: připojuje ji zařízení, které ji nese
     * (Unicard s Quick Diskem na vlastních portech), a mapa portů stroje ji
     * obsluhuje jen při qdisk_aux_is_ready(). Obraz se otevře pro čtení
     * i zápis v režimu DIRECT (zápis rovnou do souboru, vypnutí motoru
     * a zavření udělá fflush()); zápis ukončí osu historie (řez `unicard_sd`).
     * Soubor s jiným zapisovatelem se vloží jako kopie v paměti
     * (qdisk_aux_open_ex(), E25 P2). Předchozí obraz se nejdřív zavře, SIO a hlava jsou ve stavu po zapnutí.
     *
     * @param path Cesta v UTF-8 (zkopíruje se), NULL nebo "" = jen zavřít.
     * @return 0 = obraz otevřený; -1 = bez obrazu (prázdná cesta, soubor nejde
     *         otevřít pro čtení i zápis), mechanika je pak prázdná.
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    int qdisk_aux_open(const char *path);

    /**
     * @brief Jako qdisk_aux_open(), s volbou kopie v paměti.
     *
     * @param path Cesta v UTF-8, NULL nebo "" = jen zavřít.
     * @param discard 0 = DIRECT (zápis rovnou do souboru, jako
     *        qdisk_aux_open()); 1 = DISCARD: obraz se načte do paměti
     *        a zápisy emulovaného programu se do souboru nikdy nedostanou
     *        (karta Unicard s Read-only SD). Soubor, do kterého už zapisuje
     *        jiné médium (mediafile_writer.h, hlavní mechanika), se vloží
     *        jako DISCARD i při 0 (E25 P2).
     * @return 0 = obraz otevřený; -1 = bez obrazu (mechanika prázdná).
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    int qdisk_aux_open_ex(const char *path, int discard);

    /**
     * @brief Kopie média mechaniky karty a poloha hlavy.
     *
     * U obrazu v paměti (CACHED, DISCARD, obraz z paměti) obsah paměti, u
     * DIRECT obsah souboru po fflush() (přes generic_driver_read()).
     * @param aux 0 = hlavní mechanika (g_qdisk), jinak druhá (qdisk_aux_*).
     * @param[out] size Velikost kopie (0 bez média).
     * @param[out] pos Poloha hlavy (`image_position`), může být NULL.
     * @return Nová kopie (g_free), NULL = mechanika bez média nebo chyba čtení.
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    uint8_t *qdisk_card_medium_copy(int aux, uint32_t *size, uint32_t *pos);

    /**
     * @brief Médium mechaniky karty se přestane zapisovat do souboru (Read-only SD za běhu).
     *
     * DIRECT: obsah souboru se načte do paměti a obraz pokračuje v režimu
     * DISCARD; CACHED: nejdřív se zapíše (změny z doby před přepnutím patří
     * do souboru), pak DISCARD. Jméno, identita souboru, ochrana, SIO, hlava
     * a stav mechaniky se nemění.
     * @param aux 0 = hlavní mechanika, jinak druhá.
     * @return 1 = médium je v režimu DISCARD, 0 = bez média nebo chyba
     *         (při chybě alokace zůstane mechanika bez média).
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    int qdisk_card_to_discard(int aux);

    /**
     * @brief Vloží do mechaniky karty médium z paměti bez souboru (karta bez média).
     *
     * Zapisovatelné (bez ochrany proti zápisu), režim DISCARD, `file_backed`
     * = 0: zápisy zůstanou v paměti, do souboru nejdou nikdy. Registry SIO,
     * poloha hlavy, bity HEAD_HOME a SYNC a součet odchozích dat zůstanou
     * (u druhé mechaniky jen, když měla médium; jinak je nastaví volající
     * přes qdisk_aux_sio_state_set()). Hlavní mechanika musí být připojená.
     * @param aux 0 = hlavní mechanika, jinak druhá.
     * @param data Obsah média (zkopíruje se), nesmí být NULL.
     * @param size Velikost v bajtech (> 0).
     * @param label Jméno pro `filename` a UI.
     * @return 1 = vloženo, 0 = chyba (hlavní: nepřipojená; alokace).
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    int qdisk_card_open_buffer(int aux, const uint8_t *data, uint32_t size, const char *label);

    /**
     * @brief Zavře obraz druhé mechaniky (fflush() a zavření souboru), SIO do stavu po zapnutí.
     * @post qdisk_aux_is_ready() == 0.
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    void qdisk_aux_close(void);

    /**
     * @brief Zapisovatel souboru mezi mechanikami Quick Disku pro ostatní média (E25 P2, mediafile_writer.h).
     *
     * Hlavní mechanika: obraz ze souboru (`file_backed`) bez ochrany proti
     * zápisu a mimo režim DISCARD. Druhá mechanika karty: obraz ze souboru
     * mimo režim DISCARD (DIRECT zapisuje rovnou do souboru). Jen porovnává
     * uložené identity, na souborový systém nesahá.
     *
     * @param id Identita souboru (NULL nebo prázdná = NULL).
     * @return Anglický popis zapisovatele, NULL = žádná mechanika.
     * @pre Emu vlákno nebo inicializace.
     */
    extern const char *qdisk_file_writer(const st_FDC_FILEID *id);

    /**
     * @brief Má druhá mechanika otevřený obraz (zařízení dekóduje její porty)?
     * @return 1 = ano, 0 = ne.
     */
    int qdisk_aux_is_ready(void);

    /**
     * @brief Cesta obrazu ve druhé mechanice.
     * @return Cesta (vlastní ji qdisk.c, platí do dalšího qdisk_aux_open() / _close()),
     *         NULL bez obrazu.
     */
    const char *qdisk_aux_filename(void);

    /**
     * @brief Čtení registru SIO druhé mechaniky (jako qdisk_read_byte()).
     * @param SIO_addr Adresa registru (bity 0 a 1 portu).
     * @return Hodnota na sběrnici.
     * @pre qdisk_aux_is_ready() (jinak port nikdo nedekóduje).
     */
    uint8_t qdisk_aux_read_byte(en_QDSIO_ADDR SIO_addr);

    /**
     * @brief Zápis do registru SIO druhé mechaniky (jako qdisk_write_byte(), bez záznamu hwlog).
     * @param SIO_addr Adresa registru (bity 0 a 1 portu).
     * @param value Hodnota.
     * @pre qdisk_aux_is_ready().
     */
    void qdisk_aux_write_byte(en_QDSIO_ADDR SIO_addr, uint8_t value);

    /**
     * @brief Stav SIO a hlavy druhé mechaniky (snapshot zařízení).
     * @param[out] st Výstup; bez obrazu stav po zavření.
     */
    void qdisk_aux_sio_state_get(st_QDISK_SIO_STATE *st);

    /**
     * @brief Nastaví stav SIO a hlavy druhé mechaniky (načtení snapshotu zařízení).
     *
     * Jen s otevřeným obrazem (qdisk_aux_open() před tím), jinak nic.
     * Pozice hlavy se omezí na QDISK_IMAGE_MAX_SIZE + 1.
     * @param st Stav (qdisk_aux_sio_state_get()).
     */
    void qdisk_aux_sio_state_set(const st_QDISK_SIO_STATE *st);
#endif

#ifdef __cplusplus
}
#endif

#endif /* QDISK_H */
