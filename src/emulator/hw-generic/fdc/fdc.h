/**
 * @file fdc.h
 * @brief FDC subsystém - veřejné API.
 *
 * Pokrývá vrstvy BUS + Translation + Drives (mount stav). Vlastní chip
 * logiku deklaruje wd279x.h.
 *
 * Historicky existoval runtime dispatcher mezi dvěma implementacemi
 * (_old_ a _new_) volený za běhu; OLD byla po stabilizaci NEW odstraněna
 * a tenká dispatcher vrstva byla nakonec rozpuštěna - implementace z
 * `fdc_new.{c,h}` se sloučila přímo sem.
 *
 * ## State
 *
 * Stav drží pole `g_fdc[FDC_INSTANCE_COUNT]` struktur `st_FDC` (FDC0 =
 * primární, FDC1 = sekundární). Každá instance má:
 *  - `index` - vlastní index v poli (FDC0/FDC1).
 *  - `connected` - 0/1 podle toho zda je řadič připojený. Tento flag je
 *    dotazován z hot-path call sites (IORQ handler) a slouží k rychlé
 *    negaci volání impl.
 *  - `hd_patch` - 0/1 HD Patch obvod (port 0xDF EINT logika).
 *  - `bus_xlate` - polarita BUS translation vrstvy (INVERT/PASSTHROUGH).
 *  - `wd279x` - stav WD279x chipu (registry, buffer, state machine).
 *  - `drive[FDC_NUM_DRIVES]` - mechaniky 0..3 s mount stavem.
 *
 * @note Etapa 1: aktivní je pouze FDC0; FDC1 je inertní placeholder
 *       (disconnected), zatím bez napojení na IORQ/menu/konfiguraci.
 *
 * ## Macra
 *
 * `FDC_TEST_*`, `FDC_SET_*`, `FDC_CONNECTED`, `FDC_DISCONNECTED`
 * operují (zatím) nad `g_fdc[FDC0].connected`.
 *
 * `FDC_TEST_DRIVE_ID_MOUNTED(fdc, drive_id)` expanduje na volání funkce
 * `fdc_test_drive_id_mounted(fdc, drive_id)`.
 *
 * ## Stejný obraz ve více mechanikách
 *
 * Tentýž soubor obrazu smí být vložený ve více mechanikách (i přes oba
 * řadiče), ale platí invariant: **do jednoho souboru smí v každém okamžiku
 * zapisovat nejvýš jedna mechanika.** Shodu souboru určuje identita souboru
 * (fdc_fileid.h), ne text cesty.
 *
 *  - Vložení souboru, který už drží jiná mechanika, dostane ochranu proti
 *    zápisu kvůli sdílení (`shared_readonly`); emulovaný stroj vidí disketu
 *    chráněnou proti zápisu a mechanika do souboru nikdy nezapíše.
 *  - Ochranu takové mechaniky nejde sundat, dokud tentýž soubor drží jiná
 *    mechanika se zápisem (fdc_drive_set_write_protect() vrátí chybu,
 *    fdc_drive_write_blocker() řekne, která to je).
 *  - Ochrana kvůli sdílení se sama nesundá: zůstane, dokud ji uživatel
 *    nevypne (fdc_drive_set_write_protect(..., 0)) nebo dokud se z mechaniky
 *    obraz nevysune či nenahradí jiným. Do INI se neukládá; po startu se
 *    obrazy z INI vkládají v pořadí FDC0 FD0..FD3, FDC1 FD0..FD3 a ochranu
 *    dostane každá další mechanika se stejným souborem.
 *  - Obrazy nasazené z paměti (fdc_mount_dsk_buffer(), přehrání vstupů)
 *    soubor nedrží a pravidlo se jich netýká.
 *
 * Známá omezení:
 *  - Záznam vstupů: vloží-li emulovaný správce Unicard během nahrávání
 *    obraz, který už drží jiná mechanika, dostane ochranu kvůli sdílení.
 *    Při přehrání běží mechaniky nad kopiemi z paměti, kterých se pravidlo
 *    netýká, takže totéž vložení chráněné není a přehrání se od záznamu
 *    může rozejít. Záznamy pořízené dřív se nemění.
 *  - Návrat disket uživatele po přehrání vstupů (replay_media_restore())
 *    vkládá v pořadí mechanik; role zapisující a chráněné mechaniky se
 *    proti stavu před přehráním mohou prohodit. O data se nepřijde, obrazy
 *    se čtou znovu ze souboru.
 *
 * Kontrola běží jen při vložení, vysunutí a změně ochrany; čtení a zápis
 * sektorů se řídí jen polem `readonly` jako dřív.
 *
 * Mechaniky se v hlášeních číslují přes oba řadiče jako v příkazové řádce
 * (fdc_cli.h): 0-3 = FDC0, 4-7 = FDC1 (FDC_GLOBAL_DRIVE_NO()).
 *
 * ## Disk se neuloží do jiného souboru, než ze kterého byl načten
 *
 * Kopie obrazu z paměti (režimy cached a discard) se do souboru `filename`
 * zapíše jen tehdy, když je to tentýž soubor, ze kterého mechanika obraz
 * načetla (porovnání s identitou `fileid` z okamžiku vložení). Pole
 * `filename` se s vloženým obrazem za běžného provozu nerozchází (načtení
 * snapshotu vložená média nemění, snap_fdc.c); rozejít se může jen při
 * načtení snapshotu záznamu vstupů (přehrání staršího záznamu bez seznamu
 * médií, návrat na checkpoint při nahrávání), které jméno ze snapshotu
 * mechanice vrací. Pojistka je druhá obrana. Při neshodě se
 * nezapíše nic (uložení, reset, vysunutí, ukončení, "Save and switch"),
 * změny zůstanou v paměti s příznakem neuložených změn a uživatel dostane
 * zprávu; vysunutí nebo výměna obrazu pak tyto změny zahodí. Režim direct
 * zapisuje přes soubor otevřený při vložení a na `filename` už nesahá,
 * takže se ho pojistka netýká.
 *
 * License: GPLv3.
 */

#ifndef FDC_H
#define FDC_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <stdint.h>

#include "libs/generic_driver/generic_driver.h"
#include "libs/dsk/dsk.h"
#include "wd279x.h"
#include "fdc_fileid.h"

    /** Hodnota flagu `connected` - radič je připojený. */
#define FDC_CONNECTED 1
    /** Hodnota flagu `connected` - radič není připojený. */
#define FDC_DISCONNECTED 0

    /** Počet emulovaných mechanik (per instance). */
#define FDC_NUM_DRIVES 4

    /** Počet instancí FDC řadiče (FDC0 = standard, FDC1 = secondary). */
#define FDC_INSTANCE_COUNT 2

    /**
     * @brief Číslo mechaniky přes oba řadiče (0-3 = FDC0, 4-7 = FDC1), jako `--fdd<N>`.
     * @param fdc_index index řadiče (FDC0 / FDC1)
     * @param drive_id  index mechaniky (0..3)
     * @note Každý argument se vyhodnotí jednou; bez vedlejších efektů.
     */
#define FDC_GLOBAL_DRIVE_NO(fdc_index, drive_id) ((int)((fdc_index) * FDC_NUM_DRIVES + (drive_id)))

    /**
     * @brief Místo čísla mechaniky: soubor obrazu zapisuje jiné médium než disketa.
     *
     * Vrací ji fdc_drive_shared_with() a fdc_drive_take_share_notice(), když
     * do souboru zapisuje RAM disk, Quick Disk nebo disk IDE8 či GIDE
     * (mediafile_writer_find()). Hodnota leží hned za čísly mechanik.
     */
#define FDC_SHARE_OTHER_MEDIUM FDC_GLOBAL_DRIVE_NO(FDC_INSTANCE_COUNT, 0)

    /**
     * @brief Index instance FDC řadiče.
     *
     * Emulátor drží `FDC_INSTANCE_COUNT` nezávislých FDC řadičů v poli
     * `g_fdc`. FDC0 je primární WD279x na portech 0xD8h - 0xDFh, FDC1 je
     * sekundární (Unicard-suppressed) na portech 0x58h - 0x5Fh.
     *
     * @note Etapa 1: aktivní je pouze FDC0; FDC1 je inicializován jako
     *       inertní (disconnected) placeholder a zatím není napojen na
     *       IORQ, menu ani konfiguraci.
     */
    typedef enum en_FDC_INSTANCE
    {
        FDC0 = 0, /**< Primární WD279x, porty 0xD8h - 0xDFh. */
        FDC1 = 1  /**< Sekundární WD279x, porty 0x58h - 0x5Fh. */
    } en_FDC_INSTANCE;

    /**
     * @brief Polarita BUS translation vrstvy.
     *
     * Sharp default je INVERT - mezi CPU sběrnicí a chipem se XOR-uje 0xFF.
     * PASSTHROUGH je experimentální mód pro budoucí "true bus" ROM, kdy
     * chip vidí stejné bity jako CPU.
     */
    typedef enum en_FDC_BUS_XLATE
    {
        FDC_BUS_XLATE_INVERT      = 0, /**< Sharp default: XOR 0xFF na BUS <-> chip. */
        FDC_BUS_XLATE_PASSTHROUGH = 1  /**< Experimentální: žádná inverze (pro "true bus" ROM). */
    } en_FDC_BUS_XLATE;

    /**
     * @brief Storage mode per drive - jak je DSK obraz držen za běhu emu.
     *
     * Default je CACHED. DIRECT je pro power-users (sync s filesystem real-time).
     * DISCARD je pro testovací režim (změny zapomenuty při unmount/exit).
     */
    typedef enum en_FDC_STORAGE_MODE
    {
        FDC_STORAGE_CACHED  = 0, /**< DSK image v RAM, sync při reset/umount/exit/manual. */
        FDC_STORAGE_DIRECT  = 1, /**< Operace přímo na souboru přes file_driver (immediate writes). */
        FDC_STORAGE_DISCARD = 2  /**< DSK image v RAM, NIKDY se nesynchronizuje (R/W in-session). */
    } en_FDC_STORAGE_MODE;

    /**
     * @brief Stav jedné mechaniky (drive).
     *
     * Drží mount stav, cestu k DSK obrazu, handler (paměťový NEBO souborový
     * podle storage_mode) a načtenou geometrii. Po úspěšném mountu
     * platí (mounted == 1) && (handler_valid == 1).
     *
     * R/O state - pět příznaků:
     *  - user_readonly:   persistent user preference (cfgkey wd279x_fddX_readonly)
     *  - fs_readonly:     runtime auto-detected (FS write-protect attribute)
     *  - shared_readonly: ochrana kvůli sdílení - tentýž soubor byl při vložení
     *                     už v jiné mechanice (viz popis souboru), nebo do něj
     *                     zapisuje jiné médium (RAM disk, Quick Disk; E25 P2,
     *                     mediafile_writer.h); stav běhu, do INI se neukládá
     *  - replay_protect:  ochrana po přehrání záznamu vstupů: stroj běží dál
     *                     se stavem z přehrávání a mohl by zapisovat do
     *                     vráceného obrazu uživatele. Trvá do resetu od
     *                     uživatele, nového vložení nebo zrušení ochrany;
     *                     stav běhu, do INI se neukládá
     *  - readonly:        effective R/O = user_readonly OR fs_readonly OR
     *                     shared_readonly OR replay_protect (= co chip
     *                     respektuje pro WRITE odmítnutí)
     *
     * Invarianty:
     *  - mounted == 1   <=> filename neprázdné a handler je v READY stavu.
     *    Načtení snapshotu vložená média nemění (snap_fdc.c). Výjimka: při
     *    načtení snapshotu záznamu vstupů a u obrazu nasazeného z paměti se
     *    `mounted` a `filename` berou ze snapshotu a obraz se nemění;
     *    `filename` pak nemusí označovat soubor, jehož obsah mechanika drží.
     *    Co mechanika skutečně drží, říkají `handler_valid`, `file_backed`
     *    a `fileid`.
     *  - handler_valid == 1 vyžaduje generic_driver_close() před dalším open.
     *  - readonly == 1 mapuje na HANDLER_STATUS_READ_ONLY na handleru.
     *  - storage_mode == DIRECT vyžaduje file_driver (= file handle, ne mem buffer).
     *  - file_backed == 1 jen u obrazu vloženého ze souboru (fdc_mount_dskfile());
     *    jen tehdy je `fileid` neprázdná a platí handler_valid == 1. Obraz
     *    z paměti má file_backed == 0.
     *  - shared_readonly == 1 i replay_protect == 1 vyžaduje file_backed == 1
     *    a znamená readonly == 1.
     *  - Zapisovatelem souboru je mechanika bez vlastní ochrany (user, fs,
     *    shared), i když ji dočasně chrání replay_protect: soubor jí zůstává
     *    obsazený a po zrušení té ochrany do něj zapisuje dál.
     *  - cfg_keep == 1 jen u vloženého obrazu (mounted == 1); INI klíč cesty
     *    mechaniky pak drží hodnotu z doby před vložením.
     *  - force_discard == 1 jen u vloženého obrazu a znamená
     *    storage_mode == DISCARD.
     *  - Přes všechny mechaniky obou řadičů: mezi mechanikami se shodnou
     *    `fileid` má nejvýš jedna user, fs i shared ochranu vypnutou.
     *
     * Ownership:
     *  - Paměť bufferu (CACHED/DISCARD) nebo FILE* (DIRECT) vlastní generic_driver
     *    (uvolní ji generic_driver_close()).
     *  - Strukturu st_HANDLER vlastní st_FDDrive (alokována inline).
     *  - `fileid` vlastní st_FDDrive (uvolní ji odpojení obrazu).
     *  - `rescue` (cesta k obnovovací kopii) patří vloženému obrazu: vede ji
     *    jen ukládání kopie v paměti (fdc_drive_save_image() přes
     *    generic_driver_save_memory_safe()), soubor kopie smaže jen úspěšné
     *    uložení téhož obrazu nebo novější úplná kopie. Zavření obrazu
     *    (fdc_drive_close()) cestu zapomene a soubor kopie nechá na disku
     *    (zachráněná data). `rescue.path` != NULL jen u vloženého obrazu
     *    v paměti, jehož některé uložení selhalo při přepisu originálu
     *    a žádné pozdější uložení ještě neuspělo.
     *
     * Vlákna: stav mění emu vlákno (nebo příkaz MCP) pod device_state_lock();
     * UI ho čte pod stejným zámkem.
     */
    typedef struct st_FDDrive
    {
        unsigned mounted;            /**< 1 = drive má úspěšně otevřený DSK obraz. */
        char filename[1024];         /**< Cesta k DSK souboru (full path); u záznamu vstupů může nést jméno ze snapshotu (viz invarianty). */
        st_HANDLER handler;          /**< Handler s obsahem DSK obrazu (paměťový nebo souborový). */
        int handler_valid;           /**< 1 = handler je v platném stavu (otevřený, je nutné jej zavřít). */
        int readonly;                /**< Effective R/O = user_readonly || fs_readonly || shared_readonly || replay_protect (obraz z paměti: hodnota z nasazení nebo ze snapshotu). Chip odmítá WRITE. */
        int user_readonly;           /**< Persistent user pref z cfgkey wd279x_fddX_readonly. */
        int fs_readonly;             /**< Runtime auto-detect z FS atributů (write-protect). */
        int shared_readonly;         /**< 1 = ochrana kvůli sdílení: soubor byl při vložení už v jiné mechanice nebo do něj zapisuje jiné médium (E25 P2). */
        int replay_protect;          /**< 1 = ochrana po přehrání záznamu vstupů (fdc_drive_set_replay_protect()). */
        int file_backed;             /**< 1 = obraz je vložený ze souboru `filename` (ne z paměti). */
        int share_notice;            /**< Nevyzvednuté upozornění na sdílení: 0 = žádné, jinak číslo druhé mechaniky (0-7) nebo FDC_SHARE_OTHER_MEDIUM + 1; viz fdc_drive_take_share_notice(). */
        int cfg_keep;                /**< 1 = cesta obrazu se do INI nezapisuje (atribut FDC_MOUNT_KEEP_CFG): obraz karty Unicard nebo dočasný soubor MCP `bytes_b64`; platí i pro nové otevření téhož obrazu (změna read-only nebo režimu úložiště) a pro návrat po přehrání záznamu, zruší ho odpojení. */
        int force_discard;           /**< 1 = režim DISCARD bez ohledu na INI (atribut FDC_MOUNT_DISCARD, fdc_drive_set_discard(): karta Unicard s Read-only SD); platí jako `cfg_keep`. */
        st_FDC_FILEID fileid;        /**< Identita souboru obrazu z okamžiku vložení (prázdná bez file_backed). */
        st_FDC_FILEPRINT fileprint;  /**< Otisk obsahu souboru z vložení nebo posledního uložení (jen kopie v paměti ze souboru, jinak neplatný): podle něj uložení pozná, že soubor změnil jiný program. */
        st_GENERIC_DRIVER_RESCUE rescue; /**< Úplná obnovovací kopie obrazu z posledního neúspěšného uložení a jeho fáze (generic_driver_save_memory_safe(), fdc_drive_rescue_path()). */
        en_FDC_STORAGE_MODE storage_mode; /**< Cached / direct / discard. */
        st_DSK_GEOMETRY geometry;    /**< Geometrie DSK obrazu (tracks, sides, total_data_bytes...). */
        int geometry_valid;          /**< 1 = pole `geometry` obsahuje validní data načtená z DSK. */
        /* TODO (fáze C): timing model (motor spin-up, step rate,
         *                head settling). */
    } st_FDDrive;

    /**
     * @brief Stav jedné instance FDC řadiče.
     *
     * Sdružuje connected flag, HW konfiguraci (hd_patch / bus_xlate),
     * vlastní WD279x chip a 4 mechaniky. Emulátor drží
     * `FDC_INSTANCE_COUNT` těchto struktur v poli `g_fdc`.
     *
     * @invariant `index` je platný index do `g_fdc` (FDC0..FDC_INSTANCE_COUNT-1).
     * @invariant `connected` je vždy `FDC_CONNECTED` nebo
     *            `FDC_DISCONNECTED`.
     * @invariant `bus_xlate` je vždy `FDC_BUS_XLATE_INVERT` nebo
     *            `FDC_BUS_XLATE_PASSTHROUGH`.
     * @invariant `hd_patch` je 0 nebo 1.
     */
    typedef struct st_FDC
    {
        unsigned index;                 /**< Index instance v `g_fdc` (FDC0/FDC1). Nastavuje `fdc_init`. */
        unsigned connected;             /**< 0/1 - radič připojen na sběrnici. */
        int hd_patch;                   /**< 1 = HD Patch obvod (port 0xDF EINT). Typ `int` kvůli `cfgelement` BOOL bind (ukládá `int *`). */
        en_FDC_BUS_XLATE bus_xlate;     /**< Polarita BUS xlate vrstvy. */
        st_WD279X wd279x;               /**< Vrstva Chip. */
        st_FDDrive drive[FDC_NUM_DRIVES]; /**< Mechaniky 0..3. */
    } st_FDC;

    extern st_FDC g_fdc[FDC_INSTANCE_COUNT];

    /* Connected test/set makra.
     * TODO (Etapa 2): parametrizovat instancí FDC; nyní implicitně FDC0. */

    /** Test: FDC0 není připojený. */
#define FDC_TEST_NOT_CONNECTED (g_fdc[FDC0].connected != FDC_CONNECTED)
    /** Test: FDC0 (WD279x) je připojený. */
#define FDC_TEST_WD279X_CONNECTED (g_fdc[FDC0].connected == FDC_CONNECTED)

    /** Nastav FDC0 na "nepřipojeno". */
#define FDC_SET_NOT_CONNECTED() (g_fdc[FDC0].connected = FDC_DISCONNECTED)
    /** Nastav FDC0 na "WD279x připojen". */
#define FDC_SET_WD279X_CONNECTED() (g_fdc[FDC0].connected = FDC_CONNECTED)

    /**
     * @brief Test, zda je v dané mechanice nasazený DSK obraz.
     * @param fdc instance FDC řadiče
     * @param drive_id index mechaniky (0..3)
     */
#define FDC_TEST_DRIVE_ID_MOUNTED(fdc, drive_id) (fdc_test_drive_id_mounted((fdc), (drive_id)))

    /**
     * @brief Inicializuje FDC subsystém.
     *
     * Volá se jednou při startu emulátoru. Registruje cfgfile sekci FDC,
     * vytvoří implementační stav, mountne disky podle konfigurace.
     */
    extern void fdc_init(void);

    /**
     * @brief Reset FDC (HW reset emulovaného systému).
     *
     * Před resetem chipu sync cached DSK obrazů na disk (user očekává,
     * že reset nezahodí už zapsaná data). HW reset nezavírá DSK obrazy -
     * mount zůstává.
     */
    extern void fdc_reset(void);

    /**
     * @brief Ukončí FDC subsystém - uzavře všechny otevřené DSK soubory.
     *
     * Volá se při shutdown emulátoru (mzarch_platform_fn_exit()). Obrazy
     * uvolní BEZ ukládání (rc-save E2b): poslední pokus o uložení změn
     * udělala příprava ukončení (media_exit_at_exit(), media_exit.h) ve
     * chvíli, kdy média ještě držela buffery. Uvolnění tak znovu neotevře
     * originál, který příprava možná nechala neúplný, ani nesmaže
     * obnovovací kopii (jen ji zapomene, cestu vypíše na stderr). DIRECT
     * při zavření souboru dopíše vyrovnávací paměť stdio (fclose()).
     * INI klíče `wd279x_fddX_dskpath` se NEČISTÍ - persistovaný mount stav
     * se má zachovat pro příští start.
     *
     * @pre Emu vlákno v úklidu při konci emulace, po media_exit_at_exit().
     * @post Všechny mechaniky prázdné; neuložené změny v paměti jsou pryč.
     */
    extern void fdc_exit(void);

    /**
     * @brief Čte byte z FDC registru (port handler).
     *
     * BUS read handler dané instance (FDC0: porty 0xD8h-0xDFh, FDC1: porty
     * 0x58h-0x5Fh). Volá chip read a aplikuje inverze D0..D7 podle
     * `fdc->bus_xlate`.
     *
     * @param fdc instance FDC řadiče (NULL = no-op, vrátí 0)
     * @param i_addroffset offset registru (0..7)
     * @param io_data výstupní byte (po inverzi - hodnota na sběrnici)
     * @return 0 = OK
     */
    extern int fdc_read_byte(st_FDC *fdc, int i_addroffset, uint8_t *io_data);
    extern int fdc_is_active(const st_FDC *fdc);
    extern int fdc_set_sfd800(int enabled);
    extern int fdc_get_tolerate_invalid_dsk(void);
    extern void fdc_set_tolerate_invalid_dsk(int enabled);
    extern void fdc_advance_sfd800(void);

    /**
     * @brief Zapíše byte do FDC registru (port handler).
     *
     * BUS write handler dané instance. Aplikuje inverze D0..D7 vstupních
     * dat (BUS -> chip) a předá true-bus hodnotu chipu.
     *
     * @param fdc instance FDC řadiče (NULL = no-op, vrátí 0)
     * @param i_addroffset offset registru (0..7)
     * @param io_data vstupní byte (na sběrnici, před inverzí)
     * @return 0 = OK
     */
    extern int fdc_write_byte(st_FDC *fdc, int i_addroffset, uint8_t *io_data);

    /**
     * @brief Vrátí aktuální stav /INT signálu z FDC.
     *
     * Agreguje stav všech instancí (sdílená /INT linka). Etapa 1: vrací
     * pouze stav FDC0.
     *
     * @return 0 = INT není aktivní, nenulová = INT aktivní
     */
    extern int fdc_get_interrupt_state(void);

    /**
     * @brief Spustí UI dialog pro výběr DSK souboru pro danou mechaniku.
     * @param fdc instance FDC řadiče (NULL = no-op)
     * @param drive_id index mechaniky (0..3)
     */
    extern void fdc_ui_mount(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Odmountuje DSK z dané mechaniky.
     *
     * Zavře paměťový/file handler, vynuluje filename, mounted/handler_valid/
     * geometry_valid flagy a vyčistí INI klíč `wd279x_fddX_dskpath` (umount
     * se má persistovat). Pokud mechanika nebyla mountnutá, je operace no-op.
     *
     * @param fdc instance FDC řadiče (NULL = no-op)
     * @param drive_id index mechaniky (0..3)
     */
    extern void fdc_umount(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Aktualizuje UI informaci o nasazeném DSK.
     *
     * Volá se z implementace po změně stavu mechaniky.
     *
     * @param drive_id index mechaniky (0..3)
     * @param dsk_filename jméno DSK (nebo prázdný řetězec při umount)
     */
    extern void ui_fdc_set_dsk(unsigned drive_id, char *dsk_filename);

    /**
     * @brief Atributy vložení obrazu do mechaniky (fdc_mount_dskfile_ex()).
     *
     * FDC_MOUNT_KEEP_CFG a FDC_MOUNT_DISCARD jsou atributy mechaniky (pole
     * `cfg_keep` a `force_discard` v st_FDDrive): platí, dokud je obraz
     * vložený, nové otevření (fdc_drive_reopen()) a návrat po přehrání
     * záznamu je zachovají (fdc_drive_mount_attrs()), odpojení je zruší.
     * Totéž platí pro FDC_MOUNT_REPLAY_PROTECT (pole `replay_protect`).
     * FDC_MOUNT_INI_KEEP_ON_FAIL, FDC_MOUNT_RO_OVERRIDE a FDC_MOUNT_RO_ON
     * platí jen pro jedno volání.
     *
     * Ochrana z FDC_MOUNT_RO_OVERRIDE se do INI nezapisuje a mechanika si ji
     * nepamatuje: nové otevření téhož obrazu (fdc_drive_reopen(), změna
     * ochrany fdc_drive_set_write_protect(), režimu úložiště, konec přehrání)
     * vezme ochranu zase z INI. Je to stejné omezení jako u Quick Disku
     * (qdisk_mount_image_keep_cfg()); používá ho jen obraz z dočasného
     * souboru (MCP `media_insert` s `bytes_b64`).
     */
    typedef enum en_FDC_MOUNT_ATTR
    {
        FDC_MOUNT_KEEP_CFG = 0x01,         /**< Cesta se nezapíše do INI ani do historie médií; INI se nezmění ani při neúspěchu. Mechanika dostane `cfg_keep`. */
        FDC_MOUNT_DISCARD = 0x02,          /**< Obraz v režimu DISCARD bez ohledu na INI (zápisy jen v paměti). Mechanika dostane `force_discard`. */
        FDC_MOUNT_INI_KEEP_ON_FAIL = 0x04, /**< Neúspěšné otevření INI nevyčistí (návrat obrazu, jehož cestu INI drží: vrácení uživateli, konec přehrání). */
        FDC_MOUNT_RO_OVERRIDE = 0x08,      /**< Ochranu uživatele (`user_readonly`) pro toto vložení určí FDC_MOUNT_RO_ON místo INI klíče `<prefix>_fddX_readonly`; INI se nemění. `--fdd-readonly` chrání dál. */
        FDC_MOUNT_RO_ON = 0x10,            /**< S FDC_MOUNT_RO_OVERRIDE: 1 = vložit s ochranou proti zápisu, bez něj (0) bez ochrany uživatele. Bez FDC_MOUNT_RO_OVERRIDE se nebere v úvahu. */
        FDC_MOUNT_REPLAY_PROTECT = 0x20    /**< Obraz s ochranou po přehrání záznamu vstupů (`replay_protect`), vedle ostatních důvodů ochrany. */
    } en_FDC_MOUNT_ATTR;

    /**
     * @brief Mountne DSK soubor do dané mechaniky.
     *
     * Otevře DSK obraz - způsob závisí na storage_mode (cached/discard
     * -> memory driver, direct -> file driver). Načte geometrii a uloží
     * stav do `g_fdc[FDC0].drive[drive_id]`. Při remount nejdřív zavře předchozí
     * mount. Při neúspěchu open zůstává mechanika v umounted stavu.
     *
     * Úspěšné vložení zapíše cestu do historie naposledy vložených médií
     * (recent_media_add(RECENT_MEDIA_DSK)); nezapisuje se obnova vložení
     * z INI při startu (fdc_init()) a vložení obrazu, který v mechanice
     * už je (nové otevření přes fdc_drive_reopen() i vložení téže cesty).
     *
     * Pokud filename[0] == 0, provede umount (ekvivalent fdc_umount).
     *
     * INI: úspěšné vložení zapíše cestu do klíče `<prefix>_fdd<n>_dskpath`
     * (uloží se při ukončení), neúspěšné ho vyčistí. Jiné atributy vložení
     * (en_FDC_MOUNT_ATTR) má fdc_mount_dskfile_ex(). Volání této funkce
     * s cestou obrazu, který v mechanice už je, je nové vložení (uživatel):
     * cesta jde do INI a atributy mechaniky (`cfg_keep`, `force_discard`)
     * se zruší.
     *
     * Stejný obraz ve více mechanikách (viz popis souboru): drží-li tentýž
     * soubor už jiná mechanika, vloží se obraz s ochranou kvůli sdílení
     * (`shared_readonly`), na stderr se vypíše záznam a mechanika si zapamatuje
     * upozornění pro volajícího (fdc_drive_take_share_notice()); okno se
     * zprávou tato funkce neotevírá. Nové otevření obrazu, který v mechanice
     * už je, ochranu kvůli sdílení zachová (a vynutí ji, kdyby tentýž soubor
     * mezitím držela se zápisem jiná mechanika).
     *
     * Pořadové číslo vložení (media_unsaved_generation(), FDD
     * FDC_GLOBAL_DRIVE_NO()) se zvedne při zavření dosavadního obrazu i při
     * úspěšném vložení, i když jde o tutéž cestu: souhlas se zahozením změn
     * vydaný pro dřívější vložení pro nové neplatí (media_unsaved.h). Totéž
     * platí pro fdc_umount(), fdc_umount_keep_cfg(), fdc_mount_dsk_buffer()
     * a fdc_drive_reopen(); zápis sektoru generaci nemění.
     *
     * @param fdc instance FDC řadiče (NULL = no-op)
     * @param drive_id index mechaniky (0..3)
     * @param filename cesta k DSK souboru (prázdný řetězec = umount)
     * @pre Emu vlákno nebo pozastavená emulace; volající drží
     *      device_state_lock(), pokud běží UI.
     * @post Platí invariant jediné mechaniky se zápisem na soubor.
     */
    extern void fdc_mount_dskfile(st_FDC *fdc, unsigned drive_id, char *filename);

    /**
     * @brief Vloží DSK soubor jako fdc_mount_dskfile() s atributy vložení.
     *
     * fdc_mount_dskfile() je toto volání s @p attrs 0 (vložení uživatelem),
     * fdc_mount_dskfile_keep_cfg() s FDC_MOUNT_KEEP_CFG a
     * fdc_mount_dskfile_keep_cfg_discard() s FDC_MOUNT_KEEP_CFG |
     * FDC_MOUNT_DISCARD. Ostatní chování (sdílení, ochrana, historie médií
     * kromě FDC_MOUNT_KEEP_CFG, prázdné jméno = odpojení) je jako
     * u fdc_mount_dskfile().
     *
     * @param fdc      instance FDC řadiče (NULL = no-op)
     * @param drive_id index mechaniky (0..3)
     * @param filename cesta k DSK souboru (prázdný řetězec = umount, INI
     *                 klíč se vyčistí bez ohledu na @p attrs)
     * @param attrs    bitový součet en_FDC_MOUNT_ATTR
     * @pre Jako fdc_mount_dskfile().
     * @post Úspěch: `mounted == 1`, `cfg_keep` a `force_discard` podle
     *       @p attrs, INI klíč cesty zapsaný jen bez FDC_MOUNT_KEEP_CFG;
     *       `user_readonly` z INI (nebo s FDC_MOUNT_RO_OVERRIDE
     *       z FDC_MOUNT_RO_ON), vždy i z `--fdd-readonly`.
     *       Neúspěch: mechanika prázdná, INI klíč vyčištěný jen bez
     *       FDC_MOUNT_KEEP_CFG a FDC_MOUNT_INI_KEEP_ON_FAIL.
     */
    extern void fdc_mount_dskfile_ex(st_FDC *fdc, unsigned drive_id, char *filename, unsigned attrs);

    /**
     * @brief Atributy vložení, které mechanika drží (FDC_MOUNT_KEEP_CFG, FDC_MOUNT_DISCARD).
     *
     * Pro nové otevření téhož obrazu a pro návrat obrazu po přehrání záznamu
     * (fdc_mount_dskfile_ex()).
     *
     * @param fdc      instance FDC řadiče (NULL = 0)
     * @param drive_id index mechaniky (0..3; mimo rozsah = 0)
     * @return bitový součet en_FDC_MOUNT_ATTR; prázdná mechanika 0
     * @pre Emu vlákno nebo volající drží device_state_lock().
     */
    extern unsigned fdc_drive_mount_attrs(const st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Vloží DSK soubor jako fdc_mount_dskfile(), ale bez zápisu do INI.
     *
     * Pro obraz z dočasného souboru (MCP `media_insert` s `bytes_b64`):
     * INI klíč cesty mechaniky se nezmění ani při úspěchu, ani při
     * neúspěchu, takže příští start vloží obraz, který byl v INI předtím.
     * Mechanika si to pamatuje (`cfg_keep`), takže ani nové otevření téhož
     * obrazu (fdc_drive_reopen(): změna read-only, režimu úložiště) cestu
     * do INI nezapíše; vložení téže cesty přes fdc_mount_dskfile() ano.
     * Odpojení (fdc_umount()) klíč vyčistí jako vždy. Do historie
     * naposledy vložených médií se dočasný soubor nezapíše. Ostatní chování
     * (sdílení, ochrana, režim úložiště) je jako u fdc_mount_dskfile().
     *
     * @param fdc      instance FDC řadiče (NULL = no-op)
     * @param drive_id index mechaniky (0..3)
     * @param filename cesta k DSK souboru (neprázdná)
     * @pre Jako fdc_mount_dskfile().
     * @post Úspěch: `mounted == 1`, `cfg_keep == 1`; INI klíč beze změny.
     */
    extern void fdc_mount_dskfile_keep_cfg(st_FDC *fdc, unsigned drive_id, char *filename);

    /**
     * @brief Jako fdc_mount_dskfile_keep_cfg(), ale vždy v režimu DISCARD.
     *
     * Pro obraz, který vkládá karta Unicard s Read-only SD: obraz se načte do
     * paměti a zápisy emulovaného programu se do souboru nedostanou; ochrana
     * proti zápisu se řídí jako jindy (INI, atributy souboru, sdílení), Read-only
     * SD ji nepřidává. Režim úložiště z INI se nemění. Mechanika si DISCARD
     * pamatuje (`force_discard`): nové otevření ho zachová.
     *
     * @param fdc      instance FDC řadiče (NULL = no-op)
     * @param drive_id index mechaniky (0..3)
     * @param filename cesta k DSK souboru (neprázdná)
     * @pre Jako fdc_mount_dskfile().
     * @post Úspěch: `mounted == 1`, `cfg_keep == 1`, `force_discard == 1`,
     *       `storage_mode` DISCARD.
     */
    extern void fdc_mount_dskfile_keep_cfg_discard(st_FDC *fdc, unsigned drive_id, char *filename);

    /**
     * @brief Znovu otevře obraz, který v mechanice je (nová volba read-only nebo režimu úložiště).
     *
     * Jako fdc_mount_dskfile_ex() s cestou vloženého obrazu a atributy, které
     * mechanika má (fdc_drive_mount_attrs()): jde o nové otevření, ne o nové
     * vložení. Obraz s `cfg_keep` INI klíč cesty nezmění, obraz
     * s `force_discard` zůstane v režimu DISCARD i při jiném režimu úložiště
     * v INI; historie naposledy vložených médií se nemění. Ochrana kvůli
     * sdílení se zachová jako u fdc_mount_dskfile().
     *
     * @param fdc      instance FDC řadiče (NULL = no-op)
     * @param drive_id index mechaniky (0..3; mimo rozsah = no-op)
     * @pre Jako fdc_mount_dskfile(). Prázdná mechanika = no-op.
     * @post Úspěch: tentýž obraz otevřený podle aktuálního nastavení,
     *       `cfg_keep` a `force_discard` jako před voláním. Neúspěch otevření: mechanika
     *       prázdná (jako fdc_mount_dskfile()).
     */
    extern void fdc_drive_reopen(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Vložený obraz se přestane zapisovat do souboru (režim DISCARD za běhu).
     *
     * CACHED: změny se nejdřív zapíšou (fdc_sync_drive()), pak DISCARD.
     * DIRECT: obsah souboru se načte do paměti a pokračuje DISCARD. Jméno,
     * identita souboru, ochrana a geometrie se nemění; stav řadiče také.
     * Karta Unicard to volá při zapnutí Read-only SD pro mechaniky, které obsadila.
     * Mechanika pak drží `force_discard`: nové otevření DISCARD zachová.
     *
     * @param fdc      instance FDC řadiče
     * @param drive_id index mechaniky (0..3)
     * @return 1 = obraz je v režimu DISCARD, 0 = bez obrazu nebo chyba (při
     *         chybě alokace je mechanika prázdná)
     * @pre Emu vlákno nebo pozastavená emulace, device_state_lock() drží volající.
     */
    extern int fdc_drive_set_discard(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Kopie obsahu nasazeného DSK obrazu (záznam vstupů).
     *
     * U režimů cached a discard je to obsah paměťového obrazu (včetně změn
     * dosud nezapsaných do souboru), u direct obsah souboru (po fflush).
     *
     * @param fdc      instance FDC řadiče
     * @param drive_id index mechaniky (0..3)
     * @param[out] size velikost kopie v bajtech
     * @return nová kopie (g_free), nebo NULL (mechanika bez obrazu, chyba čtení)
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    extern uint8_t *fdc_drive_copy_image(st_FDC *fdc, unsigned drive_id, size_t *size);

    /**
     * @brief Nasadí DSK obraz z paměti bez zápisu do INI (přehrání vstupů).
     *
     * Předchozí obraz se zavře jako při běžném odpojení (cached se zapíše do
     * souboru). Nový obraz je paměťová kopie @p data v režimu discard: zápisy
     * emulovaného programu se do žádného souboru nedostanou. Hlavička DSK se
     * neopravuje (obraz je přesně ten ze záznamu). INI klíče mechaniky se
     * nemění, UI dostane @p label.
     *
     * @param fdc      instance FDC řadiče
     * @param drive_id index mechaniky (0..3)
     * @param data     obsah obrazu (zkopíruje se)
     * @param size     velikost v bajtech (> 0)
     * @param readonly 1 = jen pro čtení (WRITE odmítne)
     * @param label    jméno pro `filename` a UI (např. jméno původního souboru)
     * @return EXIT_SUCCESS; EXIT_FAILURE (alokace, neplatná geometrie) -
     *         mechanika pak zůstane bez obrazu
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    extern int fdc_mount_dsk_buffer(st_FDC *fdc, unsigned drive_id, const uint8_t *data, size_t size,
                                    int readonly, const char *label);

    /**
     * @brief Odpojí obraz bez zápisu do INI (přehrání vstupů).
     *
     * Jako fdc_umount() (cached se zapíše do souboru), ale INI klíč cesty
     * zůstane, takže obraz jde později vrátit přes fdc_mount_dskfile().
     *
     * @param fdc      instance FDC řadiče
     * @param drive_id index mechaniky (0..3)
     */
    extern void fdc_umount_keep_cfg(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Vrátí cestu k aktuálně mountnutému DSK pro danou mechaniku.
     *
     * @param fdc instance FDC řadiče (NULL = vrátí NULL)
     * @param drive_id index mechaniky (0..3)
     * @return ukazatel na vnitřní buffer, nebo NULL pokud drive_id > 3
     *
     * @note Vrácený ukazatel je platný pouze do dalšího volání
     *       `fdc_mount_dskfile` / `fdc_umount` pro stejnou mechaniku.
     */
    extern const char *fdc_get_dsk_filepath(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Test "mountnutí" disku v mechanice.
     *
     * Implementace makra `FDC_TEST_DRIVE_ID_MOUNTED`.
     *
     * @param fdc instance FDC řadiče (NULL = vrátí 0)
     * @param drive_id index mechaniky (0..3)
     * @return 0 = prázdná, nenulová = disk je nasazen
     */
    extern int fdc_test_drive_id_mounted(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Vrátí název cfgfile klíče DSK cesty pro danou mechaniku.
     *
     * Klíče FDC0: `wd279x_fdd0_dskpath` .. `wd279x_fdd3_dskpath`.
     * Klíče FDC1: `fdc1_fdd0_dskpath` .. `fdc1_fdd3_dskpath`. Statický
     * buffer per (instance, drive_id).
     *
     * @param fdc instance FDC řadiče (NULL = vrátí NULL)
     * @param drive_id index mechaniky (0..3)
     * @return ukazatel na C-string s názvem klíče, nebo NULL pokud
     *         drive_id mimo rozsah.
     */
    extern const char *fdc_dskpath_keyname(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Vrátí název cfgfile sekce pro danou instanci FDC.
     *
     * FDC0 používá historickou sekci "FDC", FDC1 sekci "FDC1".
     *
     * @param fdc instance FDC řadiče (NULL = vrátí "FDC")
     * @return statický C-string s názvem sekce, nikdy NULL.
     */
    extern const char *fdc_cfg_section_name(const st_FDC *fdc);

    /**
     * @brief Aktualizuje cfgfile element DSK cesty pro danou mechaniku.
     *
     * Volá se po mount/umount, aby cesta perzistovala do INI při exitu.
     *
     * @param fdc instance FDC řadiče (NULL = no-op)
     * @param drive_id index mechaniky (0..3)
     * @param value    C-string s cestou (NULL nebo prázdný = umounted).
     */
    extern void fdc_cfg_set_dskpath(st_FDC *fdc, unsigned drive_id, const char *value);

    /**
     * @brief Vrátí název cfgfile klíče "readonly" pro mechaniku.
     *
     * Klíče FDC0: `wd279x_fdd0_readonly` .. `wd279x_fdd3_readonly` (BOOL).
     * Klíče FDC1: `fdc1_fdd0_readonly` .. `fdc1_fdd3_readonly` (BOOL).
     * Persistent user preference - když ON, chip odmítá WRITE bez ohledu
     * na FS atributy souboru.
     *
     * @param fdc instance FDC řadiče (NULL = vrátí NULL)
     * @param drive_id index mechaniky (0..3)
     * @return ukazatel na C-string s názvem klíče, nebo NULL pokud mimo rozsah.
     */
    extern const char *fdc_readonly_keyname(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Vrátí aktuální hodnotu "readonly" cfgfile klíče.
     *
     * @param fdc instance FDC řadiče (NULL = vrátí 0)
     * @param drive_id index mechaniky (0..3)
     * @return 1 = user chce R/O, 0 = RW (default).
     */
    extern int fdc_cfg_get_readonly(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Aktualizuje "readonly" cfgfile klíč (= persist user toggle).
     *
     * @param fdc instance FDC řadiče (NULL = no-op)
     * @param drive_id index mechaniky (0..3)
     * @param value 0/1
     */
    extern void fdc_cfg_set_readonly(st_FDC *fdc, unsigned drive_id, int value);

    /**
     * @brief Vrátí název cfgfile klíče "storage_mode" pro mechaniku.
     *
     * Klíče FDC0: `wd279x_fdd0_storage_mode` .. `wd279x_fdd3_storage_mode` (TEXT).
     * Klíče FDC1: `fdc1_fdd0_storage_mode` .. `fdc1_fdd3_storage_mode` (TEXT).
     * Hodnoty: "cached" | "direct" | "discard". Default "cached".
     *
     * @param fdc instance FDC řadiče (NULL = vrátí NULL)
     * @param drive_id index mechaniky (0..3)
     */
    extern const char *fdc_storage_mode_keyname(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Vrátí aktuální hodnotu "storage_mode" cfgfile klíče jako TEXT.
     *
     * @param fdc instance FDC řadiče (NULL = vrátí "cached")
     * @param drive_id index mechaniky (0..3)
     * @return Statický TEXT string, nikdy NULL (default "cached").
     */
    extern const char *fdc_cfg_get_storage_mode(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Aktualizuje "storage_mode" cfgfile klíč.
     *
     * @param fdc instance FDC řadiče (NULL = no-op)
     * @param drive_id index mechaniky (0..3)
     * @param value TEXT hodnota ("cached" | "direct" | "discard")
     */
    extern void fdc_cfg_set_storage_mode(st_FDC *fdc, unsigned drive_id, const char *value);

    /**
     * @brief Vyžádá sync paměťového DSK obrazu do souboru pro danou mechaniku.
     *
     * Volá se z UI ("Sync now"), z reset cesty a z lifecycle exit. Kopii
     * ukládá pro storage_mode == CACHED s memspec.updated == 1 bezpečnou
     * operací generic_driver_save_memory_safe(): nejdřív úplná obnovovací
     * kopie vedle originálu (když tam nejde, v `<adresář profilu>/rescue`),
     * pak přepis originálu bez počátečního zkrácení; originál smazaný za
     * běhu se vytvoří znovu jako nový soubor (rc-save E2a). Selže-li kopie, originál zůstane beze změny; selže-li
     * přepis originálu, kopie zůstane (fdc_drive_rescue_path()) a důvod
     * selhání s její cestou zapíše media_unsaved_note(). V DIRECT dopíše
     * vyrovnávací paměť stdio do souboru (fflush(), E28 N23), aby předání
     * souboru jinému médiu mělo zápisy v souboru. Pro DISCARD mode no-op
     * (změny se zahodí).
     *
     * Zapisuje jen do souboru, ze kterého byl obraz načten (viz popis
     * souboru): když `filename` mechaniky označuje jiný soubor (po načtení
     * snapshotu záznamu vstupů), nezapíše nic, změny nechá v paměti, ohlásí to zprávou
     * uživateli a vrátí 0.
     *
     * @param fdc instance FDC řadiče (NULL = vrátí 0)
     * @param drive_id index mechaniky (0..3)
     * @return 1 = OK (nebo no-op), 0 = chyba zápisu nebo zápis odmítnutý
     *         pojistkou cílového souboru.
     */
    extern int fdc_sync_drive(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Uloží změny mechaniky před zavřením obrazu uživatelem (vysunutí, výměna).
     *
     * Fáze uložení předem (pravidlo dvou fází, E26c): zavření obrazu
     * (fdc_drive_close()) kopii CACHED ukládá, ale selhání jen ohlásí
     * a změny zahodí. Zásah uživatele, který obraz zavírá, proto volá tuto
     * funkci dřív: uloží změny (fdc_sync_drive(): CACHED se zapíše, DIRECT
     * fflush(), DISCARD nic) a když to nejde, zásah se odmítne a médium
     * i změny zůstanou. Při výslovném zahození (media_unsaved_discarding())
     * mechanika změny, které uložit nejde, zahodí (`memspec.updated` = 0
     * přes media_unsaved_discard_clear_updated(), řádek na stderr přes
     * media_unsaved_discard_failed()) a zavření je už neukládá. Když zásah
     * potom neproběhne (výsledek nenulový) a obraz zůstane vložený,
     * media_unsaved_discard_end() příznak změn vrátí: odmítnutý zásah
     * změny nezahodí.
     *
     * @param fdc      Řadič (NULL = 1).
     * @param drive_id Mechanika (0..3).
     * @return 1 = obraz smí zavřít (uloženo, nebylo co ukládat, prázdná
     *         mechanika, zahozeno); 0 = změny nejde uložit, zásah odmítnout
     *         (poslední selhání v media_unsaved_last()).
     * @pre Emu vlákno, zásah device_request nebo příkaz MCP pod device_state_lock().
     * @post Při 1 nemá mechanika neuložené změny, které by zavření ukládalo.
     */
    extern int fdc_drive_save_before_release(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Kontrola nového obrazu před výměnou vloženého obrazu uživatelem.
     *
     * Vložení zavírá dosavadní obraz dřív, než otevře nový; když nový
     * nejde otevřít, mechanika by zůstala prázdná. Zásah výměny proto
     * nejdřív zkusí nový soubor otevřít pro čtení a teprve pak ukládá
     * a mění (fdc_drive_save_before_release()). Prázdné mechaniky se
     * kontrola netýká (vložení chybného obrazu do prázdné mechaniky se
     * chová jako dřív). Soubor, který jde otevřít, ale není platný DSK,
     * kontrola nepozná (mechanika pak zůstane prázdná, dosavadní obraz je
     * uložený).
     *
     * @param fdc      Řadič.
     * @param drive_id Mechanika (0..3).
     * @param new_path Nový obraz (UTF-8).
     * @return 0 = pokračovat; -1 = mechanika drží obraz a nový nejde
     *         otevřít (výpis na stderr), nic se nemění.
     * @pre Jako fdc_drive_save_before_release().
     */
    extern int fdc_drive_check_replace(st_FDC *fdc, unsigned drive_id, const char *new_path);

    /**
     * @brief Test: má drive nesynchronizované změny (kandidát na "Sync now").
     *
     * @param fdc instance FDC řadiče (NULL = vrátí 0)
     * @param drive_id index mechaniky (0..3)
     * @return 1 = ano (relevantní pro UI sync-now action), 0 = ne.
     */
    extern int fdc_drive_has_unsaved_changes(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Test: je DSK soubor FS-write-protected.
     *
     * Použito pro UI: pokud true, R/O checkbox je disabled + zobrazí
     * že drive je R/O auto-detect, bez modifikace persistent user pref.
     *
     * @param fdc instance FDC řadiče (NULL = vrátí 0)
     * @param drive_id index mechaniky (0..3)
     * @return 1 = ano, 0 = ne.
     */
    extern int fdc_drive_fs_readonly(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Test: má drive RAM změny (= bypass storage_mode gate).
     *
     * Vrátí 1 i pro Discard mode pokud byly zapsány bajty. Použito
     * pro UI pre-switch dialog (Discard -> Cached/Direct s pending changes).
     *
     * @param fdc instance FDC řadiče (NULL = vrátí 0)
     * @param drive_id index mechaniky (0..3)
     * @return 1 = ano, 0 = ne.
     */
    extern int fdc_drive_has_ram_changes(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Vynucený zápis RAM bufferu do DSK souboru (bypass mode gate).
     *
     * Pro UI "Save and switch" v dialog při přepnutí z Discard módu.
     * Mechanika s ochranou kvůli sdílení (`shared_readonly`) do souboru
     * nezapíše nikdy: funkce vrátí 0. Nezapíše ani tehdy, když tentýž
     * soubor drží se zápisem jiná mechanika (fdc_drive_write_blocker();
     * se zprávou uživateli) - týká se mechaniky chráněné volbou uživatele
     * nebo právy souboru. Nezapíše ani tehdy, když soubor zapisuje jiné
     * médium (Quick Disk, RAM disk; mediafile_writer_find(), E26 N15, se
     * zprávou uživateli): kopie v paměti je starší než jeho zápisy. Nezapíše
     * ani obraz karty Unicard s Read-only SD (`force_discard`, E26b R1, se
     * zprávou uživateli): ten se na SD nesmí dostat. Stejně
     * tak nezapíše obraz nasazený
     * z paměti (soubor nedrží) a obraz, jehož `filename` označuje jiný
     * soubor, než ze kterého byl načten (viz popis souboru; se zprávou
     * uživateli). Příznak změn v paměti při odmítnutí zůstává.
     * Zapisuje stejnou bezpečnou operací jako fdc_sync_drive() (obnovovací
     * kopie, pak přepis originálu); selhání zapíše media_unsaved_note().
     *
     * @param fdc instance FDC řadiče (NULL = vrátí 0)
     * @param drive_id index mechaniky (0..3)
     * @return 1 = OK, 0 = chyba nebo odmítnuto.
     */
    extern int fdc_drive_force_save_to_file(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Cesta k úplné obnovovací kopii obrazu mechaniky.
     *
     * Kopii zapíše uložení obrazu v paměti (fdc_sync_drive(),
     * fdc_drive_force_save_to_file()) před přepisem originálu (vedle
     * originálu, nebo v `<adresář profilu>/rescue`, když vedle nejde); zůstane jen
     * tehdy, když přepis originálu selhal (originál může být neúplný), nebo
     * když po takovém selhání nešla vytvořit novější kopie (pak nese starší
     * stav obrazu).
     * Kopii vlastní vložený obraz: smaže ji až úspěšné uložení téhož obrazu
     * (nebo ji nahradí novější úplná kopie); zavření obrazu ji jen zapomene
     * a soubor nechá na disku.
     *
     * @param fdc      Řadič (NULL = NULL).
     * @param drive_id Mechanika (0..3; jinak NULL).
     * @return Cesta (UTF-8, vlastní ji mechanika; platí do dalšího uložení
     *         nebo zavření obrazu), NULL = žádná kopie.
     * @pre Emu vlákno nebo device_state_lock().
     */
    extern const char *fdc_drive_rescue_path(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Test: má mechanika ochranu proti zápisu kvůli sdílení obrazu.
     *
     * @param fdc instance FDC řadiče (NULL = vrátí 0)
     * @param drive_id index mechaniky (0..3)
     * @return 1 = ano (`shared_readonly`), 0 = ne nebo prázdná mechanika.
     * @pre Volající drží device_state_lock(), pokud není emu vlákno.
     */
    extern int fdc_drive_shared_readonly(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Zapisovatel souboru mezi mechanikami FDD pro ostatní média (E25 P2, mediafile_writer.h).
     *
     * Mechanika se zápisem (`file_backed`, bez ochrany user, fs a shared;
     * ochrana po přehrání záznamu nerozhoduje; režim úložiště
     * jiný než DISCARD; E25b H2: kdo do souboru nezapisuje, zapisovatelem
     * není) drží soubor s identitou @p id. Jen porovnává uložené identity,
     * na souborový systém nesahá.
     *
     * @param id Identita souboru (NULL nebo prázdná = NULL).
     * @return Anglický popis zapisovatele ("FDD drive"), NULL = žádná mechanika.
     * @pre Emu vlákno nebo inicializace.
     */
    extern const char *fdc_file_writer(const st_FDC_FILEID *id);

    /**
     * @brief Mechanika, se kterou tato sdílí soubor obrazu (pro poznámku v UI).
     *
     * Hledá jen pro mechaniku s ochranou kvůli sdílení. Drží-li soubor víc
     * jiných mechanik, vrátí tu se zápisem, jinak první v pořadí.
     *
     * @param fdc instance FDC řadiče (NULL = vrátí -1)
     * @param drive_id index mechaniky (0..3)
     * @return Číslo mechaniky přes oba řadiče (FDC_GLOBAL_DRIVE_NO(), 0-7);
     *         FDC_SHARE_OTHER_MEDIUM = do souboru zapisuje jiné médium;
     *         -1 = mechanika ochranu kvůli sdílení nemá, nebo soubor už nikdo
     *         jiný nedrží.
     * @pre Volající drží device_state_lock(), pokud není emu vlákno.
     * @note Porovnává uložené identity, na souborový systém nesahá.
     */
    extern int fdc_drive_shared_with(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Mechanika, která brání sundání ochrany proti zápisu.
     *
     * @param fdc instance FDC řadiče (NULL = vrátí -1)
     * @param drive_id index mechaniky (0..3)
     * @return Číslo jiné mechaniky přes oba řadiče (0-7), která drží tentýž
     *         soubor se zápisem (bez vlastní ochrany, i dočasně chráněná po
     *         přehrání záznamu); -1 = žádná taková není
     *         nebo mechanika nemá obraz ze souboru.
     * @pre Volající drží device_state_lock(), pokud není emu vlákno.
     * @note Porovnává uložené identity, na souborový systém nesahá.
     */
    extern int fdc_drive_write_blocker(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Chrání mechaniku přehrání záznamu vstupů?
     * @param fdc instance FDC řadiče (NULL = 0)
     * @param drive_id index mechaniky (0..3)
     * @return 1 = ano (`replay_protect`), jinak 0.
     * @pre Volající drží device_state_lock(), pokud není emu vlákno.
     */
    extern int fdc_drive_replay_protected(const st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Zapne nebo zruší ochranu vloženého obrazu po přehrání záznamu vstupů.
     *
     * Obraz se neotevírá znovu a volba uživatele, INI ani ostatní důvody
     * ochrany se nemění. Zapnutí předem uloží čekající změny kopie (CACHED);
     * když to nejde, zůstanou v kopii a uloží se po zrušení ochrany.
     * Mechanika bez obrazu ze souboru se nemění.
     *
     * @param fdc instance FDC řadiče (NULL = nic)
     * @param drive_id index mechaniky (0..3)
     * @param on 1 = zapnout, 0 = zrušit
     * @pre Emu vlákno pod device_state_lock() nebo v pauze.
     */
    extern void fdc_drive_set_replay_protect(st_FDC *fdc, unsigned drive_id, int on);

    /**
     * @brief Nastaví ochranu mechaniky proti zápisu (volba uživatele) a nasazený obraz znovu otevře.
     *
     * Jediná cesta, kterou se ochrana mění za běhu (menu, overlay; zásah
     * fdc_request_set_readonly()). Zapnutí: zapíše volbu do INI klíče
     * `<prefix>_fddX_readonly`. Vypnutí: zapíše volbu a zruší i ochranu kvůli
     * sdílení - pokud ale tentýž soubor drží jiná mechanika se zápisem
     * nebo do něj zapisuje jiné médium (RAM disk, Quick Disk;
     * mediafile_writer_find(), E25b H3), nezmění nic, ani INI, a vrátí
     * chybu. Prázdné mechanice se jen zapíše volba. Vypnutí ruší i ochranu
     * po přehrání záznamu (`replay_protect`); je-li jediným důvodem, obraz se
     * znovu neotevírá.
     *
     * Nové otevření čte soubor `filename`. Zrušení ochrany obrazu ze
     * souboru, jehož jméno neoznačuje soubor, ze kterého byl obraz načten
     * (snapshot záznamu vstupů; E26b R3, E26c S4), se odmítne celé.
     * Předem (E26c) se kopie se změnami (CACHED) uloží a ověří se, že
     * soubor jde otevřít; když uložení selže nebo soubor nejde otevřít
     * (smazaný soubor, obraz z paměti), nezmění se nic (E26c S1).
     * Když nové otevření přesto selže, vrátí se do INI předchozí volba
     * ochrany a cesta v INI zůstane (FDC_MOUNT_INI_KEEP_ON_FAIL); mechanika
     * je prázdná.
     *
     * @param fdc instance FDC řadiče
     * @param drive_id index mechaniky (0..3)
     * @param readonly 0 = povolit zápis, jinak chránit
     * @param[out] blocker při návratu -1 číslo mechaniky (0-7), která drží
     *             soubor se zápisem; jinak -1. Smí být NULL.
     * @return 0 = provedeno; -1 = odmítnuto kvůli jiné mechanice se zápisem;
     *         -2 = neplatný argument; -3 = odmítnuto, soubor zapisuje jiné
     *         médium (`blocker` = -1); -4 = odmítnuto, `filename` neoznačuje
     *         soubor načteného obrazu (nic se nezměnilo); -5 = soubor nejde
     *         znovu otevřít: zjištěno předem (nic se nezměnilo), nebo až při
     *         novém otevření (mechanika prázdná, INI s předchozí ochranou
     *         a cestou); -6 = kopii se změnami nejde uložit (nic se
     *         nezměnilo); -7 = zrušení ochrany obrazu v režimu DIRECT,
     *         jehož soubor nejde otevřít pro zápis (E27 N18, nic se
     *         nezměnilo; mechanika chráněná souborem jen pro čtení už
     *         při vložení, `fs_readonly`, volbu uloží a zůstane chráněná,
     *         E27b T1).
     * @pre Emu vlákno nebo pozastavená emulace; volající drží
     *      device_state_lock(), pokud běží UI.
     * @post Při 0 platí invariant jediné mechaniky se zápisem; cached změny
     *       obrazu se před novým otevřením zapsaly do souboru.
     */
    extern int fdc_drive_set_write_protect(st_FDC *fdc, unsigned drive_id, int readonly, int *blocker);

    /**
     * @brief Vyzvedne upozornění, že obraz byl vložen s ochranou kvůli sdílení.
     *
     * Upozornění vznikne ve fdc_mount_dskfile() a platí do vyzvednutí nebo
     * do odpojení obrazu. Volá ten, kdo vložení vyvolal a umí ho ohlásit
     * (zásah z GUI oknem se zprávou, MCP polem `warning`).
     *
     * @param fdc instance FDC řadiče (NULL = vrátí -1)
     * @param drive_id index mechaniky (0..3)
     * @return Číslo mechaniky (0-7), která soubor už držela;
     *         FDC_SHARE_OTHER_MEDIUM = do souboru zapisuje jiné médium;
     *         -1 = žádné upozornění.
     * @post Upozornění mechaniky je smazané.
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    extern int fdc_drive_take_share_notice(st_FDC *fdc, unsigned drive_id);

    /**
     * @brief Obnoví invariant jediné mechaniky se zápisem po zásahu, který přepsal pole `readonly`.
     *
     * Pojistka po načtení snapshotu. To vložená média ani pole `readonly`
     * mechaniky s obrazem ze souboru nemění (snap_fdc.c),
     * takže funkce za běžných okolností nic nezmění. Kdyby invariant přesto
     * neplatil: mechanice s ochranou kvůli sdílení vrátí readonly = 1;
     * kdyby tentýž soubor vycházel se zápisem ve více mechanikách, nechá
     * zápis první v pořadí (FDC0 FD0..FD3, FDC1 FD0..FD3) a ostatním dá
     * ochranu kvůli sdílení. Mechanik bez sdíleného souboru se netýká.
     *
     * @pre Emu vlákno nebo pozastavená emulace.
     */
    extern void fdc_enforce_single_writer(void);

#ifdef __cplusplus
}
#endif

#endif /* FDC_H */
