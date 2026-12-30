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
 * - **Náhradní adresář obnovovacích kopií** (media_unsaved_rescue_dir()):
 *   `<adresář profilu>/rescue` pro kopie obrazů, které vedle originálu
 *   vytvořit nejde.
 * - **Pořadové číslo vložení** (media_unsaved_generation()): souhlas se
 *   zahozením platí pro médium, které dialog ukázal, ne pro mechaniku.
 *   Každé médium (druh a číslo) má čítač, který zvedá vrstva zařízení
 *   (media_unsaved_generation_bump()) při každém skutečném zavření,
 *   vysunutí, výměně a vložení obrazu (i z paměti, i téže cesty nebo
 *   pevného odkazu na týž soubor), u RAM disku navíc při nahrazení obsahu
 *   nebo cílové zálohy. Běžný zápis sektoru ani odmítnutý zásah, po kterém
 *   médium zůstalo, číslo nemění. Čítač je mimo strukturu mechaniky, takže
 *   přežije její vynulování. Souhlas nese trojici druh, číslo a generace
 *   (st_MEDIA_UNSAVED_ALLOW); device_request_poll() před provedením zásahu
 *   ověří všechny trojice (media_unsaved_allow_current()) a při neshodě zásah
 *   neprovede (DEVICE_REQ_REJECTED_MEDIA_CHANGED). Vzor: kontrola pásky
 *   kazety (cmttmz_get_tape_serial()).
 *
 * Jádro je bez lokalizačních maker: jméno média i důvod jsou anglické,
 * jméno pro uživatele skládá UI z druhu a čísla (en_MEDIA_UNSAVED_KIND).
 *
 * @par Vlákna
 * Zásahy běží v emu vlákně (device_request_poll(), příkazy MCP). Ukládání
 * při ukončení emulátoru (jiné vlákno) jen zapisuje poslední selhání.
 * Stav chrání vlastní zámek, režim zahození čte a mění jen vlákno zásahu.
 * Čítače generací chrání týž zámek: zvedá je hlavně emu vlákno (zásahy,
 * MCP, snapshot, replay), start z INI a ukončení mohou běžet i v jiném
 * vlákně; čtou je emu vlákno a testy.
 */

#ifndef MEDIA_UNSAVED_H
#define MEDIA_UNSAVED_H

#include <stdbool.h>
#include <stdint.h>

#include "libs/generic_driver/generic_driver.h"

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
        MEDIA_UNSAVED_KIND_RRD,
        MEDIA_UNSAVED_KIND_COUNT        /**< Počet druhů (meze polí). */
    } en_MEDIA_UNSAVED_KIND;

    /**
     * @brief Zásah, který se kvůli neuložitelným změnám odmítl (text tlačítka zahození v GUI).
     */
    typedef enum en_MEDIA_UNSAVED_ACTION {
        MEDIA_UNSAVED_ACTION_EJECT = 0,     /**< Vysunutí obrazu ("Eject without saving"). */
        MEDIA_UNSAVED_ACTION_REPLACE,       /**< Vložení jiného obrazu přes vložený ("Replace without saving"). */
        MEDIA_UNSAVED_ACTION_DISCONNECT,    /**< Odpojení nebo přepnutí zařízení ("Disconnect without saving"). */
        MEDIA_UNSAVED_ACTION_CHANGE         /**< Změna nastavení RAM disku, připojení karty Unicard, změna jejího firmwaru nebo SD root ("Change without saving"). */
    } en_MEDIA_UNSAVED_ACTION;

    /** @brief Počet čísel médií jednoho druhu (0 až 30, jako bity masky st_MEDIA_UNSAVED_ALLOW). */
#define MEDIA_UNSAVED_INDEX_COUNT 31

    /**
     * @brief Média, jejichž neuložitelné změny smí zásah zahodit.
     *
     * Bitová maska čísel médií pro každý druh (bit = číslo média 0 až 30)
     * a ke každému povolenému médiu pořadové číslo vložení, pro které
     * souhlas platí (media_unsaved_generation()). Struktura nevlastní
     * paměť, kopíruje se přiřazením; nulová = nic.
     *
     * @invariant `gen[k][i]` má význam jen pro nastavený bit `i` v `mask[k]`.
     */
    typedef struct st_MEDIA_UNSAVED_ALLOW {
        unsigned mask[MEDIA_UNSAVED_KIND_COUNT];                            /**< Maska čísel médií podle en_MEDIA_UNSAVED_KIND. */
        uint32_t gen[MEDIA_UNSAVED_KIND_COUNT][MEDIA_UNSAVED_INDEX_COUNT]; /**< Generace média, pro kterou souhlas platí. */
    } st_MEDIA_UNSAVED_ALLOW;

    /**
     * @brief Povolí zahození změn média v jeho vložení @p generation.
     *
     * Opakované přidání téhož média přepíše generaci (platí poslední).
     *
     * @param a          Seznam (nesmí být NULL).
     * @param kind       Médium (NONE a mimo rozsah se ignoruje).
     * @param index      Číslo média 0 až 30 (jiné se ignoruje).
     * @param generation Pořadové číslo vložení, které uživatel viděl
     *                   (media_unsaved_generation() v okamžiku odmítnutí;
     *                   příkaz MCP v okamžiku provedení).
     */
    void media_unsaved_allow_add(st_MEDIA_UNSAVED_ALLOW *a, en_MEDIA_UNSAVED_KIND kind, int index, uint32_t generation);

    /**
     * @brief Platí všechny souhlasy seznamu pro dnes vložená média?
     *
     * Porovná generaci každého povoleného média s jeho čítačem
     * (media_unsaved_generation()).
     *
     * @param a     Seznam (NULL nebo prázdný = true).
     * @param kind  Výstup: první médium, jehož generace nesedí (smí být NULL;
     *              při true beze změny).
     * @param index Výstup: jeho číslo (smí být NULL; při true beze změny).
     * @return true = všechny souhlasy platí; false = aspoň jedno médium se
     *         od souhlasu vyměnilo.
     * @note Libovolné vlákno; spolehlivá odpověď jen pod zámkem stavu
     *       zařízení (device_state_lock()), kdy médium nikdo nemění.
     */
    bool media_unsaved_allow_current(const st_MEDIA_UNSAVED_ALLOW *a, en_MEDIA_UNSAVED_KIND *kind, int *index);

    /**
     * @brief Pořadové číslo vložení média (generace).
     *
     * Čítač začíná na 0 a mění ho jen media_unsaved_generation_bump().
     * Shoda dvou čtení znamená, že mezi nimi médium nikdo nezavřel, nevysunul,
     * nevyměnil ani nevložil (u RAM disku nenahradil obsah ani zálohu).
     *
     * @param kind  Médium (NONE a mimo rozsah = 0).
     * @param index Číslo média 0 až 30 (jiné = 0).
     * @return Generace (přetéká po 2^32 změnách; porovnává se jen rovnost).
     * @note Libovolné vlákno (zámek modulu).
     */
    uint32_t media_unsaved_generation(en_MEDIA_UNSAVED_KIND kind, int index);

    /**
     * @brief Médium se zavřelo, vyměnilo nebo vložilo: nová generace.
     *
     * Volá vrstva zařízení na místě, kterým každé takové přechody projdou
     * (FDD: zavření a otevření obrazu mechaniky, Quick Disk: totéž, RAM disk:
     * odpojení, připojení, nahrazení obsahu, změna zálohy, snapshot).
     * Zvednutí navíc nevadí (souhlas se jen odmítne), chybějící zvednutí by
     * dovolilo zahodit změny jiného média.
     *
     * @param kind  Médium (NONE a mimo rozsah se ignoruje).
     * @param index Číslo média 0 až 30 (jiné se ignoruje).
     * @post media_unsaved_generation() vrací hodnotu o 1 vyšší (modulo 2^32).
     * @note Libovolné vlákno (zámek modulu); nic neohlašuje.
     */
    void media_unsaved_generation_bump(en_MEDIA_UNSAVED_KIND kind, int index);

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
        bool                  file_changed;                     /**< true = uložení se odmítlo, protože soubor mezitím změnil jiný program (jde přepsat souhlasem, media_unsaved_overwrite_begin()). */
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
     * @brief Označí poslední záznam selhání: soubor mezitím změnil jiný program.
     *
     * Volá se hned po media_unsaved_note(); příznak zruší příští záznam.
     * Dialogy podle něj nabídnou přepsání souboru.
     * @note Libovolné vlákno.
     */
    void media_unsaved_note_file_changed(void);

    /**
     * @brief Anglický důvod pro uložení odmítnuté kvůli souboru změněnému jiným programem.
     * @param rescue Výsledek uložení s GENERIC_DRIVER_SAVE_RESCUE_ONLY (nesmí být NULL):
     *               podle něj text říká, kde je úplná kopie, nebo že nevznikla.
     * @return Text (g_free()).
     */
    char *media_unsaved_changed_reason(const st_GENERIC_DRIVER_RESCUE *rescue);

    /**
     * @brief Zahájí zásah, který smí přepsat soubor změněný jiným programem.
     *
     * Do media_unsaved_overwrite_end() vrací media_unsaved_overwrite_allowed()
     * true pro média z @p allow v témže vložení (volba "Overwrite").
     *
     * @param allow Média a jejich generace (zkopíruje se; NULL = žádná).
     * @pre Vlákno zásahu (emu vlákno); nevnořuje se.
     */
    void media_unsaved_overwrite_begin(const st_MEDIA_UNSAVED_ALLOW *allow);

    /**
     * @brief Ukončí zásah s povoleným přepsáním; souhlas dál neplatí.
     * @pre Vlákno, které volalo media_unsaved_overwrite_begin().
     */
    void media_unsaved_overwrite_end(void);

    /**
     * @brief Smí médium v tomto zásahu přepsat soubor změněný jiným programem?
     * @param kind  Médium.
     * @param index Číslo média.
     * @return true = uživatel přepsání tohoto vložení potvrdil.
     * @pre Vlákno zásahu; mimo zásah false.
     */
    bool media_unsaved_overwrite_allowed(en_MEDIA_UNSAVED_KIND kind, int index);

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
     * (fáze 2 neproběhla), proto řádky nepíše, vrátí příznaky neuložených
     * změn vynulované přes media_unsaved_discard_clear_updated() u médií,
     * která zůstala vložená (generace beze změny), a vrátí 0.
     *
     * @param committed true = zásah proběhl (výsledek 0).
     * @return Počet médií, jejichž změny zásah zahodil (0 = nic se neztratilo).
     * @pre Vlákno, které volalo media_unsaved_discard_begin().
     * @post Seznam zahozených médií platí do příštího begin
     *       (media_unsaved_discarded_get()); bez @p committed je prázdný.
     *       Seznam vynulovaných příznaků je prázdný.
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
     * @brief Vrátí zahození médií, která zásah nakonec nezavřel (revize rc-save2 R3).
     *
     * Kontrola před uvolněním (`*_save_before_release()`) při souhlasu se
     * zahozením vynuluje příznak změn dřív, než se ví, zda se médium
     * opravdu zavře. Zásah, který skončí úspěchem, ale médium nechá vložené
     * (karta Unicard se po změně firmwaru nebo kořene SD znovu nepřipojila
     * a Quick Disk uživatele nepřevzala), zavolá tuto funkci: médium se
     * stejnou generací jako při vynulování dostane příznak zpět, vypadne ze
     * seznamu zahozených (media_unsaved_discarded_get(), MCP
     * `discarded_unsaved`) a stderr dostane řádek. Zavřené nebo vyměněné
     * médium (jiná generace) zůstane zahozené.
     *
     * @return Počet médií, jejichž změny zůstaly.
     * @pre Vlákno zásahu; mimo režim zahození nic nedělá (vrátí 0).
     * @post Volat smí kdykoli během zásahu i opakovaně; vrácená média už
     *       nejsou v seznamu vynulovaných příznaků.
     */
    int media_unsaved_discard_keep_unreleased(void);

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
     * Při výslovném zahození média, které seznam povoluje a jehož generace
     * se od souhlasu nezměnila (media_unsaved_generation()), si zapamatuje
     * médium, soubor a důvod (řádek na stderr napíše
     * media_unsaved_discard_end() u provedeného zásahu) a vrátí true;
     * volající pak pokračuje, jako by se uložilo (změny nezapíše). Jinak
     * (zahození neběží, médium v seznamu není nebo je to už jiné vložení
     * téže mechaniky) vrátí false a volající zásah odmítne.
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

    /**
     * @brief Zahodí příznak neuložených změn média až do rozhodnutí o zásahu.
     *
     * Volá médium po media_unsaved_discard_failed() místo přímého vynulování
     * svého příznaku (`memspec.updated`): příznak vynuluje hned (zavření
     * v témže zásahu změny neuloží), ale zapamatuje si médium, jeho generaci
     * (media_unsaved_generation()) a adresu příznaku. Když zásah skončí
     * odmítnutím (media_unsaved_discard_end() bez `committed`) a médium je
     * stále totéž vložení (generace beze změny), příznak vrátí na 1: odmítnutý
     * zásah nesmí změny tiše zahodit (obraz zůstal vložený a jinak by se při
     * pozdějším zavření neuložil ani neukázal v dialogu). Médium, které zásah
     * mezitím zavřel nebo vyměnil (jiná generace), se nevrací.
     *
     * @param kind    Médium.
     * @param index   Číslo média.
     * @param updated Příznak neuložených změn média (NULL = nic). Musí žít,
     *                dokud médium drží totéž vložení (struktura mechaniky).
     * @pre Vlákno zásahu. Mimo zásah se zahozením (media_unsaved_discarding()
     *      false) jen vynuluje příznak a nic si nepamatuje.
     * @post `*updated` == 0.
     */
    void media_unsaved_discard_clear_updated(en_MEDIA_UNSAVED_KIND kind, int index, int *updated);

    /** @brief Podadresář profilu pro náhradní obnovovací kopie médií (media_unsaved_rescue_dir()). */
#define MEDIA_UNSAVED_RESCUE_SUBDIR "rescue"

    /**
     * @brief Náhradní adresář obnovovacích kopií obrazů médií: `<adresář profilu>/rescue`.
     *
     * Bezpečné uložení obrazu FDD a Quick Disku (generic_driver_save_memory_safe())
     * sem dá úplnou obnovovací kopii, když ji vedle originálu vytvořit nejde
     * (plán rc-save, rozhodnutí 5). Adresář profilu = `cfg_dir` aplikace
     * (sdlapp_paths_resolve_cfg(): výchozí adresář binárky, `--home-dir`,
     * `--cfg-dir`); adresář se tu nevytváří (vytvoří ho až uložení, které ho
     * potřebuje).
     *
     * @return Absolutní cesta v UTF-8 (g_free()), NULL = cesty aplikace nejsou
     *         nastavené (pak uložení náhradu nezkusí).
     * @note Cesty aplikace se nastavují při startu a pak nemění; volat smí
     *       kterékoli vlákno.
     */
    char *media_unsaved_rescue_dir(void);

#ifdef __cplusplus
}
#endif

#endif /* MEDIA_UNSAVED_H */
