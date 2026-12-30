/**
 * @file   generic_driver.h
 * @author Michal Hucik <hucik@ordoz.com>
 * @version 2.3.0
 * @brief  Univerzální I/O abstrakce pro práci s datovými bloky (soubory, paměťové buffery).
 *
 * @par Historie:
 * Z verze 2.0.0 vznikly dvě větve: 2.1.x v projektu mzdisk (odtud bin2mzf)
 * a 2.0.x v TapeMZ a emulátoru mz800emu. Verze 2.2.0 obě spojuje.
 * - 2026-04-15: generic_driver_get_size() (2.1.0, mzdisk)
 * - 2026-04-19: kontrola přetečení uint32_t v offset + count v paměťových
 *   callbackách (2.1.1, mzdisk)
 * - 2026-04-19: kontrola výsledků ftell/fread v open_memory_from_file,
 *   NULL po alokaci driveru (2.1.2, mzdisk)
 * - 2026-04-20: výsledek fclose v zabudovaném close_file_cb (2.1.3, mzdisk)
 * - 2026-04-20: dokumentace vlastnictví filespec.filename (2.1.4, mzdisk)
 * - 2026-04-20: větev WINDOWS truncate přes _chsize_s() (2.1.5, mzdisk)
 * - 2026-11-09: memory_driver přes makra baseui_tools_mem_* (2.0.2, TapeMZ)
 * - 2026-11-26: s baseui otevírá soubory g_fopen(), cesta v UTF-8 i na Windows (2.0.3, mz800emu)
 * - 2026-12-05: save_memory hlásí neúplný zápis i chybu fflush a fclose,
 *   generic_driver_flush_file() (2.0.3, mz800emu)
 * - 2026-12-07: generic_driver_save_memory_safe(), obnovovací kopie média s náhradním
 *   adresářem, obnovení smazaného originálu; memspec.change_count (2.0.4, mz800emu)
 * - 2026-12-09: spojení větví 2.0.4 a 2.1.5 (2.2.0)
 * - 2026-12-17: čtení za koncem paměťového obrazu skončí chybou a obraz nezvětší,
 *   část přidaná při zvětšení je vynulovaná (2.2.1)
 * - 2026-12-18: GENERIC_DRIVER_SAVE_RESCUE_ONLY (2.3.0)
 *
 * Virtualizuje datovou vrstvu — nadřazená vrstva používá vždy stejné API
 * nezávisle na typu úložiště. Obsahuje definice datových typů, enumů,
 * callback prototypů a inline bootstrap funkcí.
 *
 * Předvolby pro podmíněnou kompilaci (definovat PŘED #include):
 *
 *   GENERIC_DRIVER_FILE    — povolit souborový handler (st_HANDLER_FILESPC)
 *   GENERIC_DRIVER_MEMORY  — povolit paměťový handler (st_HANDLER_MEMSPC)
 *
 *   GENERIC_DRIVER_FILE_CB — zabudované callbacky pro souborový driver
 *                            (open/close/read/write/truncate pro FILE*)
 *   GENERIC_DRIVER_MEMORY_CB — zabudované callbacky pro paměťový driver
 *                              (open/close/read/write/prepare/truncate
 *                               pro malloc buffer)
 *   GENERIC_DRIVER_MEMORY_CB_USE_REALLOC — povolí automatické zvětšování
 *                                          bufferu v zabudovaném prepare_cb
 *                                          (vyžaduje GENERIC_DRIVER_MEMORY_CB)
 *
 * @par Changelog:
 * - 2026-03-14: Proběhla kompletní kontrola kódu a refaktorizace. Vytvořeny unit testy.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2017-2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */


#ifndef GENERIC_DRIVER_H
#define GENERIC_DRIVER_H

#ifdef __cplusplus
extern "C" {
#endif


#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>


/** @brief Výchozí aktivace obou typů handlerů.
 *  Při použití v jiném projektu lze před #include definovat jen ty, které jsou potřeba. */
#ifndef GENERIC_DRIVER_NO_DEFAULTS
/** @brief Povolit souborový handler (st_HANDLER_FILESPC) */
#define GENERIC_DRIVER_FILE
/** @brief Povolit paměťový handler (st_HANDLER_MEMSPC) */
#define GENERIC_DRIVER_MEMORY
#endif


    /** @brief Chyba handleru — popisuje stav konkrétního otevřeného média */
    typedef enum en_HANDLER_ERROR {
        HANDLER_ERROR_NONE = 0,             /**< žádná chyba */
        HANDLER_ERROR_NOT_READY = 1,        /**< handler není připravený */
        HANDLER_ERROR_WRITE_PROTECTED = 2,  /**< handler je chráněný proti zápisu */
        HANDLER_ERROR_USER                  /**< první volná hodnota pro uživatelské chyby */
    } en_HANDLER_ERROR;


    /** @brief Chyba driveru — popisuje selhání I/O operace */
    typedef enum en_GENERIC_DRIVER_ERROR {
        GENERIC_DRIVER_ERROR_NONE = 0,          /**< žádná chyba */
        GENERIC_DRIVER_ERROR_NOT_READY,         /**< driver není připravený */
        GENERIC_DRIVER_ERROR_SEEK,              /**< chyba při hledání pozice (seek) */
        GENERIC_DRIVER_ERROR_READ,              /**< chyba při čtení */
        GENERIC_DRIVER_ERROR_WRITE,             /**< chyba při zápisu */
        GENERIC_DRIVER_ERROR_SIZE,              /**< chyba velikosti (offset + count > size) */
        GENERIC_DRIVER_ERROR_MALLOC,            /**< chyba alokace paměti (malloc) */
        GENERIC_DRIVER_ERROR_REALLOC,           /**< chyba realokace paměti (realloc) */
        GENERIC_DRIVER_ERROR_TRUNCATE,          /**< chyba při truncate operaci */
        GENERIC_DRIVER_ERROR_HANDLER_TYPE,      /**< nesprávný typ handleru */
        GENERIC_DRIVER_ERROR_HANDLER_IS_BUSY,   /**< handler je již otevřený */
        GENERIC_DRIVER_ERROR_FOPEN,             /**< chyba při otevírání souboru (fopen) */
        GENERIC_DRIVER_ERROR_CB_NOT_EXIST,      /**< požadovaný callback není nastaven */
        GENERIC_DRIVER_ERROR_UNKNOWN            /**< neznámá chyba */
    } en_GENERIC_DRIVER_ERROR;


    /** @brief Typ handleru (soubor / paměť) */
    typedef enum en_HANDLER_TYPE {
        HANDLER_TYPE_UNKNOWN = 0,   /**< neznámý / neinicializovaný typ */
        HANDLER_TYPE_FILE,          /**< souborový handler */
        HANDLER_TYPE_MEMORY,        /**< paměťový handler */
    } en_HANDLER_TYPE;


    /** @brief Stav handleru — používá se jako bitové pole (READY | READ_ONLY) */
    typedef enum en_HANDLER_STATUS {
        HANDLER_STATUS_NOT_READY = 0,   /**< handler není otevřený */
        HANDLER_STATUS_READY     = 1,   /**< handler je otevřený a připravený */
        HANDLER_STATUS_READ_ONLY = 2,   /**< ochrana proti zápisu */
    } en_HANDLER_STATUS;


    /** @brief Režim otevření souboru */
    typedef enum en_FILE_DRIVER_OPEN_MODE {
        FILE_DRIVER_OPMODE_RO = 0,  /**< jen čtení ("rb") */
        FILE_DRIVER_OPMODE_RW,      /**< čtení a zápis do existujícího ("r+b") */
        FILE_DRIVER_OPMODE_W,       /**< vytvoření / přepsání ("w+b") */
    } en_FILE_DRIVER_OPEN_MODE;


    /** @brief Specifikace paměťového handleru */
    typedef struct st_HANDLER_MEMSPC {
        uint8_t *ptr;               /**< ukazatel na alokovaný buffer */
        size_t open_size;           /**< požadovaná velikost při otevření */
        size_t size;                /**< aktuální velikost bufferu */
        int swelling_enabled;       /**< nenulová hodnota povoluje automatické zvětšování v prepare_cb */
        int updated;                /**< nenulová hodnota signalizuje, že proběhla WR operace */
        /**
         * Čítač zápisů, které změnily obsah obrazu (zvyšuje se spolu
         * s nastavením `updated` při zápisu, uložení ho nenuluje; přetéká).
         * Slouží jen k porovnání rovnosti: stejná hodnota = od jejího
         * přečtení se do obrazu nezapsalo (příprava ukončení, media_exit.h).
         */
        uint32_t change_count;
    } st_HANDLER_MEMSPC;


    /** @brief Specifikace souborového handleru */
    typedef struct st_HANDLER_FILESPC {
        FILE *fh;                   /**< systémový file pointer */
        en_FILE_DRIVER_OPEN_MODE open_mode; /**< režim otevření souboru */
        /**
         * @brief Cesta k souboru - **handler pouze drží pointer, nekopíruje** (audit M-35).
         *
         * Ownership: volající musí zajistit, že řetězec zůstává platný
         * po celou dobu života handleru. Pokud je zdroj dočasný
         * (např. std::string z ImGuiFileDialog, stack buffer, ...),
         * volající musí před předáním do open() buď:
         *  1) zkopírovat do stabilního bufferu a použít ten, nebo
         *  2) ihned po open() přepsat `h->spec.filespec.filename`
         *     ukazatelem na vlastní stabilní kopii (tak to dělá
         *     `mzdisk_session_open()` v GUI).
         *
         * Driver toto kritérium nevynucuje - není kontrolováno při
         * close. Knihovní uživatelé by měli preferovat fixní char[N]
         * allocated v sessions/contextech.
         */
        char *filename;
    } st_HANDLER_FILESPC;


    /** @brief Union pro handler-specifická data */
    typedef union un_HANDLER_SPEC {
#ifdef GENERIC_DRIVER_FILE
        st_HANDLER_FILESPC filespec;    /**< specifikace souborového handleru */
#endif
#ifdef GENERIC_DRIVER_MEMORY
        st_HANDLER_MEMSPC memspec;      /**< specifikace paměťového handleru */
#endif
    } un_HANDLER_SPEC;


    /** @brief Handler — reprezentuje jedno otevřené médium */
    typedef struct st_HANDLER {
        en_HANDLER_TYPE type;       /**< typ handleru (soubor / paměť) */
        en_HANDLER_STATUS status;   /**< stav handleru (bitové pole: READY | READ_ONLY) */
        en_HANDLER_ERROR err;       /**< chybový kód handleru */
        un_HANDLER_SPEC spec;       /**< handler-specifická data (union) */
        void *driver;               /**< zpětný ukazatel na přidružený st_DRIVER */
    } st_HANDLER;


    /** @brief Callback pro otevření média */
    typedef int (*generic_driver_open_cb )( st_HANDLER *h );
    /** @brief Callback pro uzavření média */
    typedef int (*generic_driver_close_cb )( st_HANDLER *h );
    /** @brief Callback pro přípravu I/O operace (nastavení přímého přístupu do bufferu) */
    typedef int (*generic_driver_prepare_cb )( st_HANDLER *h, uint32_t offset, void **prepared_buffer, uint32_t count_bytes );
    /** @brief Callback pro čtení dat z média */
    typedef int (*generic_driver_read_cb )( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t count_bytes, uint32_t *readlen );
    /** @brief Callback pro zápis dat do média */
    typedef int (*generic_driver_write_cb )( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t count_bytes, uint32_t *writelen );
    /** @brief Callback pro změnu velikosti média (truncate) */
    typedef int (*generic_driver_truncate_cb )( st_HANDLER *h, uint32_t new_size );


    /** @brief Driver — sada callbacků pro konkrétní typ I/O */
    typedef struct st_DRIVER {
        generic_driver_open_cb open_cb;         /**< callback pro otevření média */
        generic_driver_close_cb close_cb;       /**< callback pro uzavření média */
        generic_driver_read_cb read_cb;         /**< callback pro čtení dat */
        generic_driver_write_cb write_cb;       /**< callback pro zápis dat */
        generic_driver_prepare_cb prepare_cb;   /**< callback pro přípravu I/O (může být NULL) */
        generic_driver_truncate_cb truncate_cb; /**< callback pro truncate (může být NULL) */
        en_GENERIC_DRIVER_ERROR err;            /**< chybový kód driveru */
    } st_DRIVER;


    /** @name Jádrové API
     *  @{ */

    /** @brief Nastaví callbacky driveru. */
    extern void generic_driver_setup ( st_DRIVER *d, generic_driver_open_cb opcb, generic_driver_close_cb clcb, generic_driver_read_cb rdcb, generic_driver_write_cb wrcb, generic_driver_prepare_cb prepcb, generic_driver_truncate_cb trunccb );
    /** @brief Vrátí textovou chybovou zprávu pro aktuální stav handleru/driveru. */
    extern const char* generic_driver_error_message ( st_HANDLER *h, st_DRIVER *d );
    /** @brief Vynuluje nastavení handleru a přidělí mu požadovaný typ. */
    extern void generic_driver_register_handler ( st_HANDLER *h, en_HANDLER_TYPE type );
    /** @brief Otevře paměťové médium. */
    extern st_HANDLER* generic_driver_open_memory ( st_HANDLER *handler, st_DRIVER *d, uint32_t size );
    /** @brief Otevře souborové médium. */
    extern st_HANDLER* generic_driver_open_file ( st_HANDLER *handler, st_DRIVER *d, char *filename, en_FILE_DRIVER_OPEN_MODE open_mode );
    /** @brief Otevře paměťové médium a inicializuje ho obsahem souboru. */
    extern st_HANDLER* generic_driver_open_memory_from_file ( st_HANDLER *handler, st_DRIVER *d, const char *filename );
    /**
     * @brief Zapíše paměťový blok do nového nebo přepsaného souboru ("wb").
     *
     * Soubor se otevřením zkrátí, proto se hodí jen pro export do nového
     * souboru (WAV z kazety). Existující obraz média (FDD, Quick Disk) se
     * ukládá přes generic_driver_save_memory_safe().
     * EXIT_FAILURE i při krátkém zápisu nebo chybě fflush/fclose.
     */
    extern int generic_driver_save_memory ( st_HANDLER *h, char *filename );


    /**
     * @brief Fáze bezpečného uložení existujícího obrazu (generic_driver_save_memory_safe()).
     *
     * Slouží k hlášení, kde uložení selhalo, a k testovacímu vložení chyby
     * (generic_driver_test_save_fault()). Fáze RESCUE_* patří obnovovací
     * kopii (originál ještě nikdo neotevřel pro zápis), fáze ORIG_* přepisu
     * originálu (kopie je v té chvíli úplná a uzavřená).
     */
    typedef enum en_GENERIC_DRIVER_SAVE_PHASE {
        GENERIC_DRIVER_SAVE_PHASE_NONE = 0,     /**< žádné selhání (úspěch nebo ještě neproběhlo) */
        GENERIC_DRIVER_SAVE_PHASE_RESCUE_OPEN,  /**< vytvoření obnovovací kopie jako nového souboru (O_CREAT | O_EXCL) */
        GENERIC_DRIVER_SAVE_PHASE_RESCUE_WRITE, /**< zápis obrazu do kopie (i krátký zápis) */
        GENERIC_DRIVER_SAVE_PHASE_RESCUE_FLUSH, /**< fflush() kopie */
        GENERIC_DRIVER_SAVE_PHASE_RESCUE_SYNC,  /**< synchronizace kopie s úložištěm (fsync() / _commit()) */
        GENERIC_DRIVER_SAVE_PHASE_RESCUE_SIZE,  /**< kontrola délky kopie po synchronizaci */
        GENERIC_DRIVER_SAVE_PHASE_RESCUE_CLOSE, /**< fclose() kopie */
        GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN,    /**< otevření existujícího originálu pro zápis bez zkrácení ("r+b"), případně vytvoření chybějícího (GENERIC_DRIVER_SAVE_CREATE_MISSING) */
        GENERIC_DRIVER_SAVE_PHASE_ORIG_WRITE,   /**< zápis obrazu do originálu (i krátký zápis) */
        GENERIC_DRIVER_SAVE_PHASE_ORIG_FLUSH,   /**< fflush() originálu */
        GENERIC_DRIVER_SAVE_PHASE_ORIG_SYNC,    /**< synchronizace originálu s úložištěm */
        GENERIC_DRIVER_SAVE_PHASE_ORIG_TRUNCATE,/**< zjištění délky originálu, zkrácení na délku obrazu a synchronizace po zkrácení */
        GENERIC_DRIVER_SAVE_PHASE_ORIG_CLOSE,   /**< fclose() originálu */
        GENERIC_DRIVER_SAVE_PHASE_COUNT         /**< počet hodnot (meze polí) */
    } en_GENERIC_DRIVER_SAVE_PHASE;


    /**
     * @brief Obnovovací kopie obrazu jednoho média a výsledek posledního bezpečného uložení.
     *
     * Struktura patří médiu (mechanika FDD, Quick Disk), které obraz ukládá
     * přes generic_driver_save_memory_safe(); nulová struktura = žádná kopie.
     *
     * Vlastnictví:
     *  - `path` (řetězec) alokuje a uvolňuje jen knihovna
     *    (generic_driver_save_memory_safe(), generic_driver_rescue_forget()).
     *  - Soubor `path` je "naše" kopie: vytvořilo ho toto médium a jen ono ho
     *    smí smazat, a to jen v generic_driver_save_memory_safe() (po úspěšném
     *    přepisu originálu, nebo když ho nahradí novější úplná kopie).
     *    generic_driver_rescue_forget() soubor nechá na disku (zachráněná data)
     *    a jen ho přestane vést. Kopii, kterou uživatel uložil jinam, knihovna
     *    nikdy nevidí ani nemaže.
     *
     * Kopie leží vedle originálu, nebo (když tam vytvořit nejde)
     * v náhradním adresáři; pro vlastnictví ani opakování v tom není rozdíl.
     *
     * Invarianty:
     *  - `path` != NULL jen tehdy, když na disku zůstala úplná kopie obrazu
     *    z některého neúspěšného uložení (soubor byl zapsán, synchronizován,
     *    měl správnou délku a zavřel se bez chyby). Nedokončená kopie se
     *    nikdy nevede.
     *  - `fail_phase` == NONE právě po úspěšném uložení (pak `path` == NULL)
     *    nebo před prvním pokusem.
     *  - `fallback_phase` != NONE jen po uložení, ve kterém selhala kopie
     *    vedle originálu i kopie v náhradním adresáři (pak `fail_phase` je
     *    fáze RESCUE_* první z nich).
     *
     * Struktura se nesmí kopírovat přiřazením (dvojí uvolnění `path`).
     * Vlákna: bez zámků; pracuje s ní vždy jen vlákno, které médium ukládá
     * (emu vlákno nebo ukončování), pod zámkem stavu zařízení volajícího.
     */
    typedef struct st_GENERIC_DRIVER_RESCUE {
        char *path;                                 /**< úplná obnovovací kopie z posledního neúspěšného uložení (UTF-8), NULL = žádná */
        en_GENERIC_DRIVER_SAVE_PHASE fail_phase;    /**< fáze, ve které selhalo poslední uložení (NONE = úspěch) */
        int fail_errno;                             /**< errno první chyby posledního uložení (0 = neznámé nebo úspěch) */
        en_GENERIC_DRIVER_SAVE_PHASE fallback_phase;/**< fáze selhání kopie v náhradním adresáři v posledním uložení (NONE = nezkoušela se nebo uspěla; vytvoření adresáře = RESCUE_OPEN) */
        int fallback_errno;                         /**< errno selhání kopie v náhradním adresáři (0 = žádné) */
    } st_GENERIC_DRIVER_RESCUE;


    /**
     * @brief Volby generic_driver_save_memory_safe() (bitové příznaky).
     */
    typedef enum en_GENERIC_DRIVER_SAVE_FLAGS {
        GENERIC_DRIVER_SAVE_FLAGS_NONE = 0,         /**< originál musí existovat (chybí = ENOENT ve fázi ORIG_OPEN) */
        GENERIC_DRIVER_SAVE_CREATE_MISSING = 0x01,  /**< chybí-li originál (ENOENT), vytvořit ho výhradně jako nový soubor (O_CREAT | O_EXCL); soubor, který mezitím vznikl, se nepřepíše (EEXIST) */
        GENERIC_DRIVER_SAVE_RESCUE_ONLY = 0x02,     /**< jen obnovovací kopie (kroky 1 a 1b): originál se neotevře a funkce vrátí chybu, fáze ORIG_OPEN a errno ECANCELED. Pro originál, který volající nesmí přepsat (změnil ho jiný program) */
        GENERIC_DRIVER_SAVE_ATOMIC_REPLACE = 0x04, /**< Replace with a complete same-directory file. The file identity changes. */
    } en_GENERIC_DRIVER_SAVE_FLAGS;


    /**
     * @brief Bezpečně uloží paměťový obraz do existujícího souboru přes obnovovací kopii.
     *
     * Postup:
     *  1. **Obnovovací kopie** vedle originálu se jménem
     *     `<jméno bez přípony>.rescue-YYYYMMDD-HHMMSS[-N].<přípona>` (místní
     *     čas; N = 1, 2, ... při kolizi jména). Vytvoří se výhradně jako nový
     *     soubor (O_CREAT | O_EXCL; s GLib přes g_open(), cesta v UTF-8 i na
     *     Windows), zapíše se celý obraz, fflush(), synchronizace s úložištěm
     *     (fsync(), na Windows _commit()), kontrola délky a fclose(). Selže-li
     *     cokoli, nedokončená kopie se smaže, originál se neotevře a funkce
     *     vrátí chybu. Vede-li @p rescue už kopii z dřívějšího pokusu, která
     *     se délkou i obsahem bajt po bajtu shoduje s obrazem, použije se
     *     znovu (nic se nezapisuje). Jinak se vytvoří nová a stará se smaže
     *     až po úplném zapsání nové (stará zůstane, když nová selže).
     *  1b. **Náhradní adresář:** selže-li kopie vedle originálu v kterékoli
     *     fázi RESCUE_* (nezapisovatelný adresář, plný nebo jen pro čtení
     *     připojený svazek, ...) a je zadaný @p fallback_dir, adresář se
     *     vytvoří (i s rodiči) a kopie stejného jména (`<jméno bez
     *     přípony>.rescue-...<.přípona>`) vznikne tam stejným postupem. Pak
     *     uložení pokračuje přepisem originálu. Selže-li i náhradní kopie,
     *     uložení skončí chybou první kopie a originál se neotevře.
     *  2. **Přepis originálu** přes "r+b" (nezkracuje při otevření): zápis od
     *     začátku, fflush(), synchronizace, zkrácení na délku obrazu jen je-li
     *     soubor delší (po zkrácení ještě jedna synchronizace), fclose().
     *     Identita souboru i pevné odkazy zůstanou, nic se nepřejmenovává.
     *     Chybí-li originál (ENOENT) a @p flags obsahuje
     *     GENERIC_DRIVER_SAVE_CREATE_MISSING, vytvoří se výhradně jako nový
     *     soubor (O_CREAT | O_EXCL; soubor, který mezitím vznikl, se
     *     nepřepíše a uložení skončí EEXIST) a zapíše stejným postupem.
     *     S GENERIC_DRIVER_SAVE_RESCUE_ONLY se tento krok vynechá a funkce
     *     skončí chybou ORIG_OPEN s errno ECANCELED; `rescue->path` vede
     *     úplnou kopii.
     *  3. **Úspěch** = originál zapsaný a zavřený: kopie se smaže,
     *     `rescue->path` = NULL. Selhání přepisu originálu nechá kopii
     *     a její cestu v `rescue->path`; originál může být neúplný.
     *
     * Synchronizace s úložištěm (fsync(), _commit()), která skončí EINVAL,
     * ENOTSUP nebo EOPNOTSUPP, se nepočítá za chybu: souborový systém
     * synchronizaci nepodporuje (FUSE, sdílené složky virtuálních strojů,
     * některé síťové svazky) a data už jsou zapsaná (fflush() uspěl).
     * Ostatní chyby synchronizace uložení ukončí. Na POSIX se po vytvoření
     * kopie (a vytvořeného originálu) ještě synchronizuje jejich adresář
     * (best effort, výsledek uložení nemění); na Windows ne.
     *
     * Kopii vytvořit a ověřit znamená zapsat obraz dvakrát a mít na úložišti
     * místo na druhý obraz.
     *
     * @param h            Paměťový handler (HANDLER_TYPE_MEMORY, READY, ptr != NULL).
     * @param filename     Soubor obrazu (UTF-8).
     * @param fallback_dir Náhradní adresář kopie (UTF-8), NULL nebo "" = bez náhrady.
     * @param flags        en_GENERIC_DRIVER_SAVE_FLAGS.
     * @param rescue       Kopie média a výsledek (nesmí být NULL; nulová = bez kopie).
     * @return EXIT_SUCCESS = obraz je celý v originálu; EXIT_FAILURE = chyba
     *         (errno a `rescue->fail_errno` = první chyba, `rescue->fail_phase`
     *         = fáze; selhala-li i náhradní kopie, `rescue->fallback_phase`
     *         a `rescue->fallback_errno`; neplatný handler: fáze NONE a errno
     *         EINVAL).
     * @pre Volající ověřil, že do @p filename smí zapsat (vlastnictví souboru,
     *      ochrana, režim úložiště) a u CREATE_MISSING i to, že chybějící
     *      soubor smí znovu vytvořit.
     * @post Kopie v paměti ani `memspec.updated` se nemění (to dělá volající).
     *       Po chybě ve fázi RESCUE_* je originál beze změny a `rescue->path`
     *       vede jen dřívější úplnou kopii (nebo NULL); po chybě ve fázi
     *       ORIG_* vede úplnou kopii shodnou s obrazem (vedle originálu, nebo
     *       v @p fallback_dir).
     * @note Testovací vložení chyby: generic_driver_test_save_fault() nebo
     *       proměnná prostředí `MZ800EMU_TEST_SAVE_FAULT` (čte se jednou při
     *       prvním volání, jen v buildu s `MZ800EMU_TEST_HOOKS`, tj. volbou
     *       CMake `MZ_TEST_HOOKS`; distribuce ji nečte). Mimo ukládání nic
     *       nestojí. Počet selhání se
     *       počítá přes obě kopie: `rescue_write:1` nechá selhat jen kopii
     *       vedle originálu, náhradní uspěje.
     */
    extern int generic_driver_save_memory_safe ( st_HANDLER *h, const char *filename, const char *fallback_dir,
                                                 unsigned flags, st_GENERIC_DRIVER_RESCUE *rescue );

    /**
     * @brief Cesta k úplné obnovovací kopii média.
     * @param rescue Kopie média (NULL = žádná).
     * @return Cesta (UTF-8), NULL = žádná kopie. Platí do dalšího
     *         generic_driver_save_memory_safe() nebo generic_driver_rescue_forget()
     *         nad toutéž strukturou; řetězec vlastní struktura.
     */
    extern const char* generic_driver_rescue_path ( const st_GENERIC_DRIVER_RESCUE *rescue );

    /**
     * @brief Přestane vést obnovovací kopii; soubor kopie nechá na disku.
     *
     * Volá médium, které se zavírá nebo mění obraz: kopie patří dosavadnímu
     * obrazu a pozdější uložení jiného obrazu ji nesmí použít ani smazat.
     * @param rescue Kopie média (NULL = nic).
     * @post `rescue` je nulová struktura (path NULL, obě fáze NONE, obě errno 0).
     */
    extern void generic_driver_rescue_forget ( st_GENERIC_DRIVER_RESCUE *rescue );

    /**
     * @brief Anglický název fáze uložení pro stderr a důvod selhání.
     * @param phase Fáze.
     * @return Statický řetězec ("writing the rescue copy", "writing the image file", ...).
     */
    extern const char* generic_driver_save_phase_name ( en_GENERIC_DRIVER_SAVE_PHASE phase );

    /**
     * @brief Testovací vložení chyby do generic_driver_save_memory_safe().
     *
     * Při dosažení fáze @p phase operace selže, jako by selhalo volání
     * systému (zápis zapíše polovinu dat a skončí ENOSPC, flush ENOSPC,
     * otevření EACCES, ostatní EIO); u fází CLOSE se soubor přesto zavře.
     * Fáze ORIG_TRUNCATE se uplatní jen tehdy, když se originál zkracuje.
     * Nastavení přepíše i hodnotu z proměnné prostředí
     * `MZ800EMU_TEST_SAVE_FAULT` (`<fáze>[:<počet>]`, fáze: rescue_open,
     * rescue_write, rescue_flush, rescue_sync, rescue_size, rescue_close,
     * orig_open, orig_write, orig_flush, orig_sync, orig_truncate,
     * orig_close; bez počtu = pokaždé). Proměnnou prostředí čte jen build
     * s definicí `MZ800EMU_TEST_HOOKS` (volba CMake `MZ_TEST_HOOKS`, výchozí
     * zapnutá, `make dist` ji vypíná); tato funkce je v každém buildu, volají
     * ji jen testy.
     *
     * Počet se počítá přes všechna volání fáze, i přes kopii vedle originálu
     * a kopii v náhradním adresáři v jednom uložení.
     *
     * @param phase Fáze (NONE = vypnout).
     * @param count Kolikrát selhat (> 0), záporné = pokaždé, 0 = vypnout.
     * @post Vlastní errno vložené chyby (generic_driver_test_save_fault_errno())
     *       je zrušené (výchozí podle fáze).
     * @note Jen pro testy; bez zámku (nastavuje se před uložením ve vlákně
     *       testu nebo jednou z prostředí).
     */
    extern void generic_driver_test_save_fault ( en_GENERIC_DRIVER_SAVE_PHASE phase, int count );

    /**
     * @brief Testovací vložení chyby: errno, které vložená chyba ohlásí místo výchozího.
     *
     * Slouží hlavně k ověření, že synchronizace, která skončí EINVAL,
     * ENOTSUP nebo EOPNOTSUPP (souborový systém ji nepodporuje), se nepočítá
     * za chybu uložení. Platí do dalšího generic_driver_test_save_fault().
     * @param err errno (> 0), 0 = výchozí podle fáze.
     * @note Jen pro testy, bez zámku; proměnná prostředí ho nenastavuje.
     */
    extern void generic_driver_test_save_fault_errno ( int err );

    /**
     * @brief Dopíše vyrovnávací paměť souborového handleru do souboru (fflush()).
     *
     * Médium v režimu DIRECT zapisuje přes `FILE*` s vyrovnávací pamětí
     * stdio: bez dopsání by jiné médium, které soubor převezme, vidělo starý
     * obsah a pozdější fclose() by jeho zápis přepsal. Volá ho synchronizace
     * mechaniky (qdisk_sync_drive(), fdc_sync_drive()) před předáním
     * vlastnictví souboru (zapnutí ochrany, přepnutí režimu).
     * @param h Handler (souborový; jiný typ nebo zavřený soubor = nic k dopsání).
     * @return EXIT_SUCCESS dopsáno nebo nebylo co; EXIT_FAILURE fflush() selhal
     *         (errno podle CRT); volající předání odmítne.
     */
    extern int generic_driver_flush_file ( st_HANDLER *h );

    /** @brief Uzavře handler — zavolá close_cb driveru. */
    extern int generic_driver_close ( st_HANDLER *h );

    /** @brief Nastaví nebo zruší read-only příznak handleru. */
    extern void generic_driver_set_handler_readonly_status ( st_HANDLER *h, int readonly );

    /** @name Dvoustupňové I/O (prepare + ppread/ppwrite)
     *  @{ */
    /** @brief Připraví driver na následující I/O operaci; driver s realokací obraz zvětší i před čtením. */
    extern int generic_driver_prepare ( st_HANDLER *h, uint32_t offset, void **buffer, void *tmpbuffer, uint32_t size );
    /** @brief Čtení z již připraveného driveru (po zavolání generic_driver_prepare). */
    extern int generic_driver_ppread ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t size );
    /** @brief Zápis do již připraveného driveru (po zavolání generic_driver_prepare). */
    extern int generic_driver_ppwrite ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t size );
    /** @} */

    /** @name Jednokrokové I/O (interně volá prepare + ppread/ppwrite)
     *  @{ */
    /** @brief Jednokrokové čtení (interně volá prepare + ppread); za koncem paměťového obrazu chyba. */
    extern int generic_driver_read ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t buffer_size );
    /** @brief Jednokrokový zápis (interně volá prepare + ppwrite). */
    extern int generic_driver_write ( st_HANDLER *h, uint32_t offset, void *buffer, uint32_t buffer_size );
    /** @brief Změní velikost média (truncate). */
    extern int generic_driver_truncate ( st_HANDLER *h, uint32_t size );
    /** @} */

    /** @brief Přímé čtení s optimalizací pro paměťový handler (vyhnutí se kopírování); za koncem obrazu chyba. */
    extern int generic_driver_direct_read ( st_HANDLER *h, uint32_t offset, void **buffer, void *work_buffer, uint32_t buffer_size );

    /**
     * @brief Zjistí velikost média asociovaného s handlerem.
     *
     * Pro souborový handler použije fseek(SEEK_END) + ftell() a původní
     * pozici v souboru obnoví. Pro paměťový handler vrátí memspec.size.
     *
     * @param h Handler. Musí být otevřený (HANDLER_STATUS_READY).
     * @param size Výstup: velikost média v bajtech. Při chybě se nemění.
     * @return EXIT_SUCCESS při úspěchu, EXIT_FAILURE při NULL parametru,
     *         nepřipraveném handleru, neznámém typu handleru, NULL
     *         `fh`/`ptr` nebo chybě fseek/ftell. Chybové kódy handleru
     *         ani driveru nenastavuje; errno nastavuje jen CRT.
     *
     * @note Souborový handler: pozice v souboru se během volání dočasně
     *       mění, souběžný přístup ke stejnému handleru musí vyloučit
     *       volající. Velikost nad 4 GB se ořízne na uint32_t.
     * @since 2.1.0 (větev mzdisk), ve spojené větvi od 2.2.0.
     */
    extern int generic_driver_get_size ( st_HANDLER *h, uint32_t *size );

    /** @} */


    /** @name Zabudované callbacky (volitelné — aktivují se předvolbami)
     *  @{ */

#ifdef GENERIC_DRIVER_FILE_CB
    /** @brief Inicializuje souborový driver se zabudovanými callbacky. */
    extern st_DRIVER* generic_driver_file_init ( st_DRIVER *d );
#endif


#ifdef GENERIC_DRIVER_MEMORY_CB
    /** @brief Inicializuje paměťový driver se zabudovanými callbacky. */
    extern st_DRIVER* generic_driver_memory_init ( st_DRIVER *d );
#endif

    /** @} */


    /**
     * @brief Validační bootstrap pro paměťový handler.
     *
     * Ověří typ, stav a platnost bufferu před I/O operací.
     * Resetuje chybové kódy handleru i driveru.
     *
     * @param h ukazatel na handler
     * @return EXIT_SUCCESS pokud je handler připravený k operaci,
     *         EXIT_FAILURE pokud ne (s nastaveným chybovým kódem)
     */
    static inline int generic_driver_memory_operation_internal_bootstrap ( st_HANDLER *h ) {

        st_HANDLER_MEMSPC *memspec = &h->spec.memspec;
        st_DRIVER *d = (st_DRIVER *) h->driver;

        h->err = HANDLER_ERROR_NONE;
        d->err = GENERIC_DRIVER_ERROR_NONE;

        if ( h->type != HANDLER_TYPE_MEMORY ) {
            d->err = GENERIC_DRIVER_ERROR_HANDLER_TYPE;
            return EXIT_FAILURE;
        }

        if ( !( h->status & HANDLER_STATUS_READY ) ) {
            h->err = HANDLER_ERROR_NOT_READY;
            return EXIT_FAILURE;
        }

        if ( memspec->ptr == NULL ) {
            d->err = GENERIC_DRIVER_ERROR_NOT_READY;
            return EXIT_FAILURE;
        }

        return EXIT_SUCCESS;
    }


    /**
     * @brief Validační bootstrap pro souborový handler.
     *
     * Ověří typ, stav a platnost file pointeru před I/O operací.
     * Resetuje chybové kódy handleru i driveru.
     *
     * @param h ukazatel na handler
     * @return EXIT_SUCCESS pokud je handler připravený k operaci,
     *         EXIT_FAILURE pokud ne (s nastaveným chybovým kódem)
     */
    static inline int generic_driver_file_operation_internal_bootstrap ( st_HANDLER *h ) {

        st_HANDLER_FILESPC *filespec = &h->spec.filespec;
        st_DRIVER *d = (st_DRIVER *) h->driver;

        h->err = HANDLER_ERROR_NONE;
        d->err = GENERIC_DRIVER_ERROR_NONE;

        if ( h->type != HANDLER_TYPE_FILE ) {
            d->err = GENERIC_DRIVER_ERROR_HANDLER_TYPE;
            return EXIT_FAILURE;
        }

        if ( !( h->status & HANDLER_STATUS_READY ) ) {
            h->err = HANDLER_ERROR_NOT_READY;
            return EXIT_FAILURE;
        }

        if ( filespec->fh == NULL ) {
            d->err = GENERIC_DRIVER_ERROR_NOT_READY;
            return EXIT_FAILURE;
        }

        return EXIT_SUCCESS;
    }

    /** @brief Verze knihovny generic_driver. */
#define GENERIC_DRIVER_VERSION "2.3.0"

    /**
     * @brief Vrátí řetězec s verzí knihovny generic_driver.
     * @return Statický řetězec s verzí (např. "2.0.0").
     */
    extern const char* generic_driver_version ( void );

#ifdef __cplusplus
}
#endif

#endif /* GENERIC_DRIVER_H */
