/**
 * @file   media_unsaved.h
 * @brief  Neuložitelné změny médií: důvod selhání uložení a výslovné zahození.
 *
 * Pravidlo (README "Jeden soubor, jeden zapisovatel"): vlastní neuložené
 * změny média se neztratí bez výslovného zahození. Zásah uživatele, který
 * médium zavře nebo mu odpojí zálohu (vysunutí, výměna obrazu, odpojení,
 * změna nastavení RAM disku), změny nejdřív uloží; když uložení selže,
 * zásah se odmítne a nic se nezmění.
 *
 * Modul nese dvě věci:
 *
 * - **Poslední selhání uložení** (media_unsaved_note()): místo, kde zápis
 *   souboru selhal (FDD, Quick Disk, záloha RAM disku), zapíše médium,
 *   cestu a důvod. Odmítnutý zásah ho předá uživateli (dialog v GUI,
 *   chyba MCP), aby bylo vidět, co se ztratí a proč.
 * - **Výslovné zahození** (media_unsaved_discard_begin() až
 *   media_unsaved_discard_end()): zásah s volbou "without saving" (GUI)
 *   nebo `discard_unsaved` (MCP) běží v tomto režimu se seznamem médií,
 *   jejichž zahození uživatel povolil (st_MEDIA_UNSAVED_ALLOW). Uložení se
 *   zkusí jako vždy (co jde uložit, uloží se); povolené médium, jehož
 *   uložení selže, své změny zahodí místo odmítnutí
 *   (media_unsaved_discard_failed()). Jiné médium, které uložit nejde, zásah
 *   dál odmítne: zahodí se jen to, co uživatel viděl v dialogu (GUI) nebo
 *   co MCP příkaz zavírá (M1b). Médium zahozené jednou se v témže zásahu už
 *   znovu neukládá (media_unsaved_discarded()), takže se chyba neopakuje.
 *   Řádek o zahození jde na stderr až po provedeném zásahu
 *   (media_unsaved_discard_end() s `committed`), odmítnutý zásah nezahodil nic.
 *
 * Jádro je bez lokalizačních maker: jméno média i důvod jsou anglické,
 * jméno pro uživatele skládá UI z druhu a čísla (en_MEDIA_UNSAVED_KIND).
 *
 * @par Vlákna
 * Zásahy běží v emu vlákně (device_request_poll(), příkazy MCP). Ukládání
 * při ukončení emulátoru (jiné vlákno) jen zapisuje poslední selhání.
 * Stav chrání vlastní zámek, režim zahození čte a mění jen vlákno zásahu.
 */

#ifndef MEDIA_UNSAVED_H
#define MEDIA_UNSAVED_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Délka cesty v záznamu selhání (včetně nuly), jako DEVICE_REQUEST_STR_MAX. */
#define MEDIA_UNSAVED_PATH_MAX 1024

    /** @brief Délka důvodu selhání (včetně nuly). */
#define MEDIA_UNSAVED_REASON_MAX 512

    /**
     * @brief Médium, jehož změny nešlo uložit.
     */
    typedef enum en_MEDIA_UNSAVED_KIND {
        MEDIA_UNSAVED_KIND_NONE = 0,    /**< Neznámé (záloha RAM disku, než volající doplní médium). */
        MEDIA_UNSAVED_KIND_FDD,         /**< Disketová mechanika; číslo = FDC_GLOBAL_DRIVE_NO() (0-7). */
        MEDIA_UNSAVED_KIND_QD,          /**< Quick Disk (hlavní mechanika); číslo 0. */
        MEDIA_UNSAVED_KIND_MZ1R18,      /**< Uživatelské MZ-1R18 (záloha SRAM); číslo 0. */
        MEDIA_UNSAVED_KIND_PEZIK,       /**< Pezik; číslo = RAMDISK_PEZIK_68 (0) nebo RAMDISK_PEZIK_E8 (1). */
        MEDIA_UNSAVED_KIND_COUNT        /**< Počet druhů (meze polí). */
    } en_MEDIA_UNSAVED_KIND;

    /**
     * @brief Zásah, který se kvůli neuložitelným změnám odmítl (text tlačítka zahození v GUI).
     */
    typedef enum en_MEDIA_UNSAVED_ACTION {
        MEDIA_UNSAVED_ACTION_EJECT = 0,     /**< Vysunutí obrazu ("Eject without saving"). */
        MEDIA_UNSAVED_ACTION_REPLACE,       /**< Vložení jiného obrazu přes vložený ("Replace without saving"). */
        MEDIA_UNSAVED_ACTION_DISCONNECT,    /**< Odpojení nebo přepnutí zařízení ("Disconnect without saving"). */
        MEDIA_UNSAVED_ACTION_CHANGE         /**< Změna nastavení RAM disku ("Change without saving"). */
    } en_MEDIA_UNSAVED_ACTION;

    /**
     * @brief Média, jejichž neuložitelné změny smí zásah zahodit.
     *
     * Bitová maska čísel médií pro každý druh (bit = číslo média 0 až 30).
     * Struktura nevlastní paměť, kopíruje se přiřazením; nulová = nic.
     */
    typedef struct st_MEDIA_UNSAVED_ALLOW {
        unsigned mask[MEDIA_UNSAVED_KIND_COUNT]; /**< Maska čísel médií podle en_MEDIA_UNSAVED_KIND. */
    } st_MEDIA_UNSAVED_ALLOW;

    /**
     * @brief Povolí zahození změn média.
     * @param a     Seznam (nesmí být NULL).
     * @param kind  Médium (NONE a mimo rozsah se ignoruje).
     * @param index Číslo média 0 až 30 (jiné se ignoruje).
     */
    void media_unsaved_allow_add(st_MEDIA_UNSAVED_ALLOW *a, en_MEDIA_UNSAVED_KIND kind, int index);

    /**
     * @brief Povoluje seznam zahození aspoň jednoho média?
     * @param a Seznam (NULL = ne).
     * @return true = aspoň jedno médium.
     */
    bool media_unsaved_allow_any(const st_MEDIA_UNSAVED_ALLOW *a);

    /**
     * @brief Záznam posledního selhání uložení média.
     *
     * @invariant `valid` == false: ostatní členy nemají význam. `path`
     *            a `reason` jsou vždy ukončené nulou.
     */
    typedef struct st_MEDIA_UNSAVED_ERROR {
        bool                  valid;                            /**< true = záznam platí. */
        en_MEDIA_UNSAVED_KIND kind;                             /**< Médium (NONE = neznámé). */
        int                   index;                            /**< Číslo média podle druhu (viz en_MEDIA_UNSAVED_KIND). */
        char                  path[MEDIA_UNSAVED_PATH_MAX];     /**< Soubor, do kterého se nepodařilo uložit ("" = neznámý). */
        char                  reason[MEDIA_UNSAVED_REASON_MAX]; /**< Anglický důvod (hlášení chyby, errno). */
    } st_MEDIA_UNSAVED_ERROR;

    /**
     * @brief Zapíše poslední selhání uložení média.
     *
     * Volá ho místo, kde zápis souboru selhal nebo se odmítl. Přepíše
     * předchozí záznam. Nic neohlašuje (hlášení zůstává na volajícím).
     *
     * @param kind  Médium (NONE, když ho volající nezná; doplní ho
     *              media_unsaved_note_kind()).
     * @param index Číslo média podle druhu.
     * @param path  Soubor (NULL = "").
     * @param fmt   Důvod ve stylu printf (anglicky), NULL = "".
     * @note Libovolné vlákno.
     */
    void media_unsaved_note(en_MEDIA_UNSAVED_KIND kind, int index, const char *path, const char *fmt, ...)
#ifdef __GNUC__
        __attribute__((format(printf, 4, 5)))
#endif
        ;

    /**
     * @brief Doplní médium do posledního záznamu selhání, který ho nezná.
     *
     * Pro zálohy RAM disků: zápis souboru (ramdisk_save_backup_file()) neví,
     * čí záloha to je; volající po selhání doplní druh a číslo. Záznam
     * s už známým médiem se nemění.
     *
     * @param kind  Médium.
     * @param index Číslo média.
     * @note Libovolné vlákno.
     */
    void media_unsaved_note_kind(en_MEDIA_UNSAVED_KIND kind, int index);

    /**
     * @brief Zahodí záznam posledního selhání (před každým zásahem).
     * @note Libovolné vlákno.
     */
    void media_unsaved_note_clear(void);

    /**
     * @brief Kopie posledního záznamu selhání.
     * @param out Výstup (nesmí být NULL); bez záznamu `valid` == false.
     * @return true = záznam platí.
     * @note Libovolné vlákno.
     */
    bool media_unsaved_last(st_MEDIA_UNSAVED_ERROR *out);

    /**
     * @brief Anglické jméno média pro stderr a MCP ("FDD 0", "Quick Disk", "MZ-1R18", "Pezik 0E8h").
     * @param kind  Médium.
     * @param index Číslo média.
     * @param buf   Výstup (nesmí být NULL).
     * @param size  Velikost výstupu.
     * @return @p buf.
     */
    const char *media_unsaved_kind_name(en_MEDIA_UNSAVED_KIND kind, int index, char *buf, unsigned size);

    /**
     * @brief Zahájí zásah s výslovným zahozením neuložitelných změn.
     *
     * Do media_unsaved_discard_end() vrací media_unsaved_discard_failed()
     * true jen pro média z @p allow a media_unsaved_discarding() true.
     *
     * @param allow Média, jejichž změny smí zásah zahodit (zkopíruje se;
     *              NULL = žádné).
     * @pre Vlákno zásahu (emu vlákno); zahození neběží (nevnořuje se).
     * @post Seznam zahozených médií je prázdný.
     */
    void media_unsaved_discard_begin(const st_MEDIA_UNSAVED_ALLOW *allow);

    /**
     * @brief Ukončí zásah s výslovným zahozením.
     *
     * Provedený zásah (@p committed) zapíše o každém zahozeném médiu řádek
     * na stderr (médium, soubor, důvod). Odmítnutý zásah nezměnil nic
     * (fáze 2 neproběhla), proto řádky nepíše a vrátí 0.
     *
     * @param committed true = zásah proběhl (výsledek 0).
     * @return Počet médií, jejichž změny zásah zahodil (0 = nic se neztratilo).
     * @pre Vlákno, které volalo media_unsaved_discard_begin().
     * @post Seznam zahozených médií platí do příštího begin
     *       (media_unsaved_discarded_get()); bez @p committed je prázdný.
     */
    int media_unsaved_discard_end(bool committed);

    /**
     * @brief Médium ze seznamu zahozených posledního zásahu (po media_unsaved_discard_end()).
     * @param i     Pořadí 0 až počet - 1.
     * @param kind  Výstup druhu (smí být NULL).
     * @param index Výstup čísla (smí být NULL).
     * @return true = položka existuje.
     */
    bool media_unsaved_discarded_get(int i, en_MEDIA_UNSAVED_KIND *kind, int *index);

    /**
     * @brief Běží zásah s výslovným zahozením?
     *
     * Místa, která selhání uložení hlásí oknem se zprávou, ho v tomto režimu
     * hlásí jen na stderr: uživatel o chybě ví a změny zahodit chce.
     * @return true = mezi media_unsaved_discard_begin() a _end().
     */
    bool media_unsaved_discarding(void);

    /**
     * @brief Uložení média selhalo: zahodit jeho změny místo odmítnutí?
     *
     * Při výslovném zahození média, které seznam povoluje, si zapamatuje
     * médium, soubor a důvod (řádek na stderr napíše
     * media_unsaved_discard_end() u provedeného zásahu) a vrátí true;
     * volající pak pokračuje, jako by se uložilo (změny nezapíše). Jinak
     * (zahození neběží, médium v seznamu není) vrátí false a volající zásah
     * odmítne.
     *
     * @param kind  Médium.
     * @param index Číslo média.
     * @param path  Soubor média (NULL = "").
     * @return true = změny se zahodí, false = odmítnout.
     */
    bool media_unsaved_discard_failed(en_MEDIA_UNSAVED_KIND kind, int index, const char *path);

    /**
     * @brief Zahodilo médium v tomto zásahu už své změny?
     *
     * Druhé uložení téhož média v jednom zásahu (fáze uložení předem a pak
     * funkce, která ukládá sama) se pak nezkouší: změny jsou zahozené a další
     * pokus by jen opakoval chybu.
     *
     * @param kind  Médium.
     * @param index Číslo média.
     * @return true = při výslovném zahození médium změny už zahodilo.
     */
    bool media_unsaved_discarded(en_MEDIA_UNSAVED_KIND kind, int index);

#ifdef __cplusplus
}
#endif

#endif /* MEDIA_UNSAVED_H */
