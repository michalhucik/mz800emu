/**
 * @file   media_exit.h
 * @brief  Příprava ukončení: poslední pokus o uložení obrazů FDD a Quick Disku.
 *
 * Při ukončení emulátoru drží mechaniky FDD a Quick Disk (hlavní mechanika)
 * v režimu CACHED obraz v paměti a změny ukládají do souboru. Dřív to dělalo
 * až zavření handleru (fdc_exit(), qdisk_exit()), které výsledek zahodilo
 * a paměť uvolnilo i po chybě. Modul odděluje obě věci (plán rc-save,
 * rozhodnutí 7 a 8):
 *
 * - **Příprava ukončení** (media_exit_prepare()): ve chvíli, kdy stroj už
 *   neběží (nebo stojí mezi instrukcemi) a média ještě drží své buffery,
 *   zkusí uložit každou mechaniku s neuloženými změnami stejnou cestou jako
 *   synchronizace (fdc_sync_drive(), qdisk_sync_drive(): úplná obnovovací
 *   kopie vedle originálu, náhradní kopie v `<adresář profilu>/rescue`,
 *   přepis originálu bez počátečního zkrácení). Výsledek po médiích vrátí
 *   ve st_MEDIA_EXIT_REPORT: mechanika, soubor, důvod a kde leží data
 *   (en_MEDIA_EXIT_DATA, zjištěno porovnáním kopie s obrazem v paměti).
 * - **Uvolnění** (fdc_exit(), qdisk_exit()): zavře handlery bez dalšího
 *   ukládání. Neotevře znovu poškozený originál ani nesmaže zachráněnou
 *   kopii (kopii jen zapomene, soubor zůstane).
 *
 * Kdo přípravu volá:
 *
 * - Úklid při konci emulace (emulator_exit_cleanup(), emu vlákno) volá
 *   media_exit_at_exit(): po vrácení hostitelských médií z přehrávání
 *   (replay_shutdown()) a před uvolněním zařízení. Platí pro všechny cesty
 *   běžného konce (headless, MCP pipe a TCP, `shutdown`, EOF, SIGINT,
 *   automatizace, `--record-frames`, zavření okna GUI). Při neuloženém
 *   médiu vypíše stav na stderr a volající nastaví kód procesu
 *   (AUTOMATION_EXIT_MEDIA_UNSAVED, jen když je zatím 0).
 * - GUI (rc-save E2c) může přípravu provést dřív, ještě se živými médii, přes
 *   frontu zásahů: media_exit_request() z vlákna UI, výsledek
 *   media_exit_take_report(). První požadavek pozastaví emulaci (stroj během
 *   dialogu stojí), opakovaný požadavek = Retry pauzu drží, zrušení ukončení
 *   (media_exit_cancel()) ji vrátí. Během přehrávání záznamu se požadavek
 *   odmítne (MEDIA_EXIT_STATUS_REJECTED_REPLAY): GUI přehrávání nejdřív
 *   zastaví. Rozhodnutí uživatele skončit bez uložení ("Quit anyway",
 *   media_exit_set_final()) platí jen pro média, která dialog ukázal, a jen
 *   v tomtéž vložení (media_unsaved_generation()); úklid je pak neukládá
 *   (žádný druhý pokus, který by přepsal výsledek) a kód procesu kvůli nim
 *   nemění (rozhodnutí 9 plánu). Ostatní média úklid uloží jako jindy.
 *   Dialog může obraz média uložit i do jiného souboru, který zvolí
 *   uživatel (media_exit_request_save_as(), "Save as..."); cesta média ani
 *   originál se tím nemění. Dialog a tok v GUI popisuje
 *   ui-imgui/devices/media_exit_dialog.h.
 *
 * Mimo rozsah: RAM disky (MZ-1R18, Pezik) mají vlastní zálohy, druhá
 * mechanika Quick Disku karty Unicard pracuje v režimu DIRECT (při zavření
 * jen fflush()).
 *
 * @par Vlákna
 * media_exit_prepare() a media_exit_at_exit() volá emu vlákno (zásah fronty
 * nebo úklid), nikdy souběžně s během stroje; zámek stavu zařízení si vezmou
 * samy, když ho volající nedrží. media_exit_request(), media_exit_cancel(),
 * media_exit_take_report(), media_exit_set_final(), media_exit_clear_final()
 * a media_exit_is_final() smí volat kterékoli vlákno (vlastní zámek modulu).
 *
 * Jádro je bez lokalizačních maker: důvody a výpisy jsou anglické, jméno
 * média pro uživatele skládá UI z druhu a čísla (en_MEDIA_UNSAVED_KIND).
 */

#ifndef MEDIA_EXIT_H
#define MEDIA_EXIT_H

#include <stdbool.h>
#include <stdint.h>

#include "media_unsaved.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /** @brief Nejvyšší počet médií ve výsledku přípravy (8 FDD + Quick Disk, s rezervou). */
#define MEDIA_EXIT_ITEMS_MAX 16

    /**
     * @brief Kde leží data média, jehož změny se nepodařilo uložit do originálu.
     *
     * Rozhoduje porovnání obnovovací kopie s obrazem v paměti (délka a bajty),
     * ne fáze chyby: kopie z dřívějšího neúspěšného uložení může nést starší
     * stav.
     */
    typedef enum en_MEDIA_EXIT_DATA {
        MEDIA_EXIT_DATA_RESCUED = 0,    /**< Úplná kopie aktuálního obrazu leží v `rescue` (originál může být neúplný). */
        MEDIA_EXIT_DATA_OLDER_COPY,     /**< Aktuální data nejde uložit; v `rescue` je jen kopie ze staršího neúspěšného uložení. */
        MEDIA_EXIT_DATA_LOST            /**< Aktuální data nejde uložit a žádná kopie neexistuje (ani v adresáři profilu). */
    } en_MEDIA_EXIT_DATA;

    /**
     * @brief Jak dopadl požadavek na přípravu ukončení z fronty (media_exit_request()).
     */
    typedef enum en_MEDIA_EXIT_STATUS {
        MEDIA_EXIT_STATUS_DONE = 0,         /**< Příprava proběhla; položky výsledku platí. */
        MEDIA_EXIT_STATUS_REJECTED_REPLAY   /**< Odmítnuto: běží přehrávání záznamu (mechaniky mohou držet hostitelské obrazy s daty ze záznamu). Nic se neuložilo ani nepozastavilo; GUI přehrávání zastaví a požádá znovu. */
    } en_MEDIA_EXIT_STATUS;

    /**
     * @brief Médium, jehož změny příprava ukončení neuložila.
     *
     * @invariant `path`, `reason` a `rescue` jsou ukončené nulou; `rescue`
     *            je prázdné právě u MEDIA_EXIT_DATA_LOST.
     */
    typedef struct st_MEDIA_EXIT_ITEM {
        en_MEDIA_UNSAVED_KIND kind;                             /**< Médium (FDD nebo QD). */
        int                   index;                            /**< Číslo média (FDD: FDC_GLOBAL_DRIVE_NO(), QD: 0). */
        uint32_t              generation;                       /**< Generace vložení při přípravě (media_unsaved_generation()); E2c podle ní pozná výměnu média. */
        uint32_t              changes;                          /**< Čítač zápisů do obrazu při přípravě (`memspec.change_count`); konečné rozhodnutí podle něj pozná zápis po dialogu. */
        char                  path[MEDIA_UNSAVED_PATH_MAX];     /**< Originál, do kterého se nepodařilo uložit. */
        char                  reason[MEDIA_UNSAVED_REASON_MAX]; /**< Anglický důvod (media_unsaved_last() po pokusu). */
        char                  rescue[MEDIA_UNSAVED_PATH_MAX];   /**< Obnovovací kopie ("" = žádná). */
        en_MEDIA_EXIT_DATA    data;                             /**< Kde leží data. */
        bool                  file_changed;                     /**< true = soubor mezitím změnil jiný program, proto se nepřepsal (st_MEDIA_UNSAVED_ERROR); souhlas dá media_exit_request_overwrite(). */
        bool                  discarded;                        /**< true = neukládalo se podle konečného rozhodnutí (media_exit_set_final(): uživatel médium v dialogu viděl a zvolil konec bez uložení). */
    } st_MEDIA_EXIT_ITEM;

    /**
     * @brief Výsledek jedné přípravy ukončení.
     *
     * Struktura nevlastní žádnou paměť a kopíruje se přiřazením.
     *
     * @invariant 0 <= `discarded` <= `count` <= MEDIA_EXIT_ITEMS_MAX; položky
     *            `item[0]` až `item[count - 1]` jsou platné; `discarded` =
     *            počet položek s příznakem `discarded`. Při
     *            MEDIA_EXIT_STATUS_REJECTED_REPLAY je `count` 0.
     */
    typedef struct st_MEDIA_EXIT_REPORT {
        uint32_t           seq;     /**< Pořadové číslo zásahu media_exit_request() (0 = příprava mimo frontu). */
        en_MEDIA_EXIT_STATUS status; /**< Výsledek požadavku z fronty (příprava mimo frontu: vždy MEDIA_EXIT_STATUS_DONE). */
        int                discarded; /**< Počet položek vynechaných podle konečného rozhodnutí (jen media_exit_at_exit()). */
        int                saved;   /**< Počet médií, jejichž změny tato příprava uložila. */
        int                count;   /**< Počet médií s neuloženými změnami (položky `item`, i vynechané). */
        st_MEDIA_EXIT_ITEM item[MEDIA_EXIT_ITEMS_MAX]; /**< Neuložená média v pořadí FDC0 FD0..FD3, FDC1 FD0..FD3, Quick Disk. */
    } st_MEDIA_EXIT_REPORT;

    /**
     * @brief Poslední pokus o uložení všech FDD a Quick Disku s neuloženými změnami.
     *
     * Pro každou mechaniku FDD (oba řadiče, i odpojený, který obraz drží)
     * a hlavní mechaniku Quick Disku zavolá synchronizaci (fdc_sync_drive(),
     * qdisk_sync_drive()): CACHED se změnami se uloží bezpečnou operací,
     * DIRECT dopíše vyrovnávací paměť stdio, DISCARD, ochrana proti zápisu,
     * obraz z přehrávání záznamu (DISCARD, nepochází ze souboru) a mechanika
     * bez změn nic neukládají. Pravidla volajících se nemění: pojistka cílového
     * souboru (fdc_drive_save_target_ok(), qdisk_save_target_ok()) obraz
     * do jiného souboru nezapíše.
     *
     * Médium, jehož uložení selhalo, přidá do @p out s důvodem
     * (media_unsaved_last()) a obnovovací kopií (fdc_drive_rescue_path(),
     * qdisk_rescue_path()); `data` určí porovnání kopie s obrazem v paměti.
     * Změny i kopie zůstávají (mechanika je dál drží), takže přípravu jde
     * opakovat (Retry) a úspěšné opakování kopii smaže.
     *
     * Konečné rozhodnutí (media_exit_set_final()) tu neplatí: příprava ukládá
     * všechna média (Retry).
     *
     * @param out Výsledek (nesmí být NULL); `seq` = 0, `status` DONE,
     *            `discarded` = 0.
     * @return Počet médií s neuloženými změnami (`out->count`).
     * @pre Emu vlákno: zásah fronty (device_request_poll()) nebo úklid při
     *      konci emulace; stroj neběží. Zámek stavu zařízení si funkce vezme,
     *      když ho volající nedrží.
     * @post Uložená média mají `memspec.updated` = 0 a žádnou kopii; ostatní
     *       své změny a kopii drží dál. Poslední selhání uložení
     *       (media_unsaved_last()) odpovídá poslednímu neuloženému médiu.
     * @note Řádky o jednotlivých chybách píše na stderr samo ukládání
     *       (fdc.c, qdisk.c); souhrn píše media_exit_print().
     */
    int media_exit_prepare(st_MEDIA_EXIT_REPORT *out);

    /**
     * @brief Příprava ukončení v úklidu při konci emulace (emulator_exit_cleanup()).
     *
     * Jako media_exit_prepare(), ale médium z konečného rozhodnutí uživatele
     * (media_exit_set_final(), E2c "Quit anyway") neukládá, pokud má stále
     * tutéž generaci vložení (media_unsaved_generation()): jen zjistí, kde
     * leží jeho data, a položku označí `discarded`. Médium, které dialog
     * neukázal, a médium vyměněné od dialogu (jiná generace) uloží jako
     * jindy. Výsledek vypíše na stderr (media_exit_print()).
     *
     * @param out Výsledek (nesmí být NULL).
     * @return Počet médií, jejichž požadované uložení se nedokončilo
     *         (`out->count - out->discarded`). Vynechaná média se
     *         nepočítají: uživatel uložení odvolal, kód procesu se kvůli nim
     *         nemění (rozhodnutí 9 plánu: "Quit anyway" = kód 0).
     * @pre Jako media_exit_prepare(): emu vlákno v úklidu, po
     *      replay_shutdown() a před fdc_exit() / qdisk_exit().
     */
    int media_exit_at_exit(st_MEDIA_EXIT_REPORT *out);

    /**
     * @brief Vypíše výsledek přípravy na stderr (anglicky).
     *
     * Pro každé neuložené médium dva řádky s předponou `[EXIT]`: jméno média,
     * originál a důvod; pak buď cesta k úplné kopii aktuálního obrazu
     * ("the complete current image was saved to '...'"), nebo výslovně, že
     * nová data uložit nejde ("the new data cannot be saved and is lost"),
     * případně s cestou ke starší kopii. Bez neuloženého média nic.
     *
     * @param r Výsledek (NULL = nic).
     */
    void media_exit_print(const st_MEDIA_EXIT_REPORT *r);

    /**
     * @brief Anglický název stavu dat pro výpisy a `result.json` ("rescued", "older_copy", "lost").
     * @param d Stav.
     * @return Statický řetězec ("unknown" mimo rozsah).
     */
    const char *media_exit_data_name(en_MEDIA_EXIT_DATA d);

    /**
     * @brief Požádá emu vlákno o přípravu ukončení (GUI, E2c).
     *
     * Zařadí zásah hostitele (device_request_submit_host()): emu vlákno ho
     * provede v nejbližším device_request_poll() (per-event blok i obě
     * paused smyčky), i za záznamu vstupů; stav stroje ani osa historie se
     * nemění. Při provedení:
     *
     * - **Přehrávání záznamu** (`g_replay_mode` == REPLAY_MODE_PLAYING):
     *   odmítne (výsledek se stavem MEDIA_EXIT_STATUS_REJECTED_REPLAY, `rc`
     *   zásahu -1), nic neuloží ani nepozastaví. Záznam bez seznamu médií
     *   (starý `.mzr`, replay_media_prepare() nic nevymění) nechává
     *   v mechanikách hostitelské obrazy, do kterých přehrávání zapisuje
     *   data ze záznamu; příprava by je uložila do souborů hostitele. GUI
     *   přehrávání nejdřív zastaví (hostitelská média se vrátí).
     * - Jinak první požadavek od posledního zrušení pozastaví emulaci, když
     *   běží (důvod EMU_PAUSE_REASON_MANUAL, emulator_pause(true), jako pauza
     *   z UI nebo MCP), a zapamatuje si, že pauzu způsobil on. Opakovaný
     *   požadavek (Retry) pauzu drží. Pak media_exit_prepare().
     *
     * Výsledek vyzvedne media_exit_take_report(); výsledek zásahu ve frontě
     * (device_request_take_result()) má `rc` = počet neuložených médií.
     *
     * @return Pořadové číslo zásahu (od 1), shodné s `seq` výsledku.
     * @note Libovolné vlákno (typicky UI). Nečeká na provedení.
     */
    uint32_t media_exit_request(void);

    /**
     * @brief Jako media_exit_request(), ale jedno médium smí přepsat soubor změněný jiným programem.
     *
     * Souhlas platí jen pro tuto přípravu a vložení @p generation; když se
     * médium mezitím vyměnilo, příprava proběhne bez souhlasu.
     *
     * @param kind       Médium položky s `file_changed`.
     * @param index      Číslo média.
     * @param generation Generace z položky dialogu.
     * @return Pořadové číslo zásahu, shodné s `seq` výsledku.
     * @note Libovolné vlákno. Nečeká na provedení.
     */
    uint32_t media_exit_request_overwrite(en_MEDIA_UNSAVED_KIND kind, int index, uint32_t generation);

    /**
     * @brief Vyzvedne výsledek poslední přípravy z media_exit_request().
     *
     * @param out Výstup (nesmí být NULL).
     * @return true = výsledek vyzvednut (každý jen jednou; `out->seq` určuje
     *         požadavek); false = žádný nový výsledek (`out` beze změny).
     * @note Libovolné vlákno.
     */
    bool media_exit_take_report(st_MEDIA_EXIT_REPORT *out);

    /**
     * @brief Zruší ukončení (E2c "Cancel quit"): zapomene konečné rozhodnutí a vrátí pauzu.
     *
     * Hned zapomene konečné rozhodnutí (media_exit_clear_final()). Pak
     * zařadí zásah hostitele, který na emu vlákně rozběhne emulaci, pokud ji
     * pozastavil media_exit_request() a od té doby stojí (emulator_pause(false));
     * když stála už před prvním požadavkem, nechá ji stát. Týž zásah zapomene
     * cíle úspěšných "Save as" (kontrola kolize media_exit_save_as()); jako
     * zásah fronty proběhne až po dříve zařazeném "Save as". Bez předchozího
     * požadavku jen zapomene rozhodnutí.
     *
     * @return Pořadové číslo zásahu (od 1).
     * @note Libovolné vlákno (typicky UI). Nečeká na provedení.
     */
    uint32_t media_exit_cancel(void);

    /**
     * @brief Konečné rozhodnutí o ukončení bez dalšího ukládání (E2c "Quit anyway").
     *
     * Zapamatuje si média z výsledku @p r, který dialog ukázal (`kind`,
     * `index`, `generation` a `changes` každé položky; nahradí dřívější
     * rozhodnutí). Úklid při konci emulace (media_exit_at_exit()) je pak
     * neuloží, pokud mají stále tutéž generaci vložení a do obrazu se od
     * přípravy nezapsalo (čítač `memspec.change_count` beze změny), a kód
     * procesu kvůli nim nezmění. Médium, do kterého emulace po přípravě
     * zapsala (rozběhnutá z MCP, skriptu nebo zkratkou během dialogu), a
     * ostatní média uloží jako jindy (chyba = kód 5 a výpis).
     *
     * @param r Výsledek, který dialog ukázal (NULL nebo `count` 0 = žádné
     *          médium, jako media_exit_clear_final()).
     * @note Libovolné vlákno (zámek modulu).
     */
    void media_exit_set_final(const st_MEDIA_EXIT_REPORT *r);

    /**
     * @brief Zapomene konečné rozhodnutí (media_exit_set_final()).
     * @note Libovolné vlákno.
     */
    void media_exit_clear_final(void);

    /**
     * @brief Platí konečné rozhodnutí aspoň pro jedno médium?
     * @return true = media_exit_set_final() s neprázdným výsledkem bez pozdějšího zrušení.
     * @note Libovolné vlákno.
     */
    bool media_exit_is_final(void);

    /**
     * @brief Má některá mechanika FDD nebo hlavní mechanika Quick Disku neuložené změny?
     *
     * Rychlá kontrola pro zavření okna GUI (E2c): bez neuložených změn se
     * aplikace ukončí hned jako dřív (příprava v úklidu nemá co ukládat
     * a nic nečeká na emu vlákno, ani když ještě neběží jeho smyčka). Počítá
     * jen obrazy v paměti (CACHED) se změnami, stejně jako příprava
     * (fdc_drive_has_unsaved_changes(), qdisk_drive_has_unsaved_changes());
     * DIRECT, DISCARD a obrazy záznamu se nepočítají.
     *
     * @return true = aspoň jedno médium má neuložené změny.
     * @note Libovolné vlákno; zámek stavu zařízení si vezme, když ho
     *       volající nedrží. Výsledek platí jen v okamžiku volání (běžící
     *       emulace může médium změnit hned potom; to pak uloží úklid).
     */
    bool media_exit_has_unsaved(void);

    /**
     * @brief Výsledek uložení obrazu do jiného souboru ("Save as..." v dialogu při ukončení, E2c).
     *
     * Struktura nevlastní žádnou paměť a kopíruje se přiřazením.
     *
     * @invariant `path` a `reason` jsou ukončené nulou; `reason` je prázdné
     *            právě při `ok`.
     */
    typedef struct st_MEDIA_EXIT_SAVE_AS {
        uint32_t              seq;                              /**< Pořadové číslo zásahu media_exit_request_save_as() (0 = volání mimo frontu). */
        en_MEDIA_UNSAVED_KIND kind;                             /**< Médium (FDD nebo QD). */
        int                   index;                            /**< Číslo média (FDD: FDC_GLOBAL_DRIVE_NO(), QD: 0). */
        uint32_t              generation;                       /**< Generace vložení, pro kterou se ukládalo (z položky dialogu). */
        bool                  ok;                               /**< true = celý obraz je v `path` a čtení zpět souhlasí s pamětí. */
        char                  path[MEDIA_UNSAVED_PATH_MAX];     /**< Cílový soubor (jak ho zadal uživatel). */
        char                  reason[MEDIA_UNSAVED_REASON_MAX]; /**< Anglický důvod odmítnutí nebo chyby ("" při úspěchu). */
    } st_MEDIA_EXIT_SAVE_AS;

    /**
     * @brief Uloží celý obraz média do jiného souboru (E2c "Save as...").
     *
     * Pro médium, jehož změny příprava ukončení neuložila: uživatel zvolí
     * jiný soubor a obraz v paměti se do něj zapíše celý. Originál, cesta
     * média (a tedy INI), změny v paměti (`memspec.updated`) ani obnovovací
     * kopie média se nemění; úklid při konci médium dál ukládá do originálu,
     * pokud ho konečné rozhodnutí (media_exit_set_final()) nevynechá.
     *
     * Odmítne (nic nezapíše):
     * - médium s jinou generací vložení, než ukázal dialog (vyměněné), nebo
     *   bez obrazu v paměti;
     * - cíl, který je originálem média, obrazem nebo zálohou jiného vloženého
     *   média (FDD, obě mechaniky Quick Disku, zapisovatelé RAM disků
     *   (ramdisk_file_writer()), páska kazety, otevřené obrazy disků IDE8
     *   a GIDE),
     *   výstupním souborem tiskárny, obnovovací kopií kteréhokoli média, nebo
     *   cílem dřívějšího úspěšného "Save as" jiného média v témže ukončení
     *   (do zrušení media_exit_cancel()) - identita souboru podle
     *   fdc_fileid.h, i přes jinou cestu nebo pevný odkaz;
     * - cíl uvnitř kořene SD karty připojené karty Unicard (soubory karty
     *   vidí program v emulátoru).
     *
     * Zápis: obraz se zapíše do nového jedinečného dočasného souboru vedle
     * cíle (`<cíl>.XXXXXX`, g_mkstemp_full(), tedy `O_EXCL`), synchronizuje
     * s úložištěm (`_commit` / `fsync`; nepodporovaná synchronizace EINVAL,
     * ENOTSUP, EOPNOTSUPP se nepočítá za chybu, jako v generic_driver),
     * zavře s kontrolou, přečte celý zpět a porovná délku i bajty; teprve pak
     * nahradí cíl přejmenováním (g_rename(), na Windows MoveFileExW
     * s MOVEFILE_REPLACE_EXISTING). Při chybě kteréhokoli kroku se dočasný
     * soubor smaže a cíl (existující i neexistující) zůstane beze změny.
     * Testovací vložení chyby (MZ800EMU_TEST_SAVE_FAULT) se na tento zápis
     * nevztahuje: zastupuje nedostupný originál.
     *
     * @param kind       Médium (MEDIA_UNSAVED_KIND_FDD nebo _QD).
     * @param index      Číslo média.
     * @param generation Generace vložení z položky dialogu (st_MEDIA_EXIT_ITEM).
     * @param path       Cílový soubor (UTF-8, nesmí být NULL ani prázdný).
     * @param out        Výsledek (nesmí být NULL); `seq` = 0.
     * @return true = uloženo a ověřeno (`out->ok`).
     * @post Při chybě je cíl beze změny a dočasný soubor smazaný. Při
     *       úspěchu si modul cíl zapamatuje pro kontrolu kolize dalších
     *       "Save as". Na stderr jeden řádek `[EXIT]` s výsledkem.
     * @pre Emu vlákno (zásah fronty) nebo test; zámek stavu zařízení si
     *      funkce vezme, když ho volající nedrží.
     */
    bool media_exit_save_as(en_MEDIA_UNSAVED_KIND kind, int index, uint32_t generation, const char *path,
                            st_MEDIA_EXIT_SAVE_AS *out);

    /**
     * @brief Drží emulátor soubor, takže se nesmí přepsat?
     *
     * Táž kontrola cíle jako u media_exit_save_as(), jen bez ukládaného média: vložená
     * média (i jen pro čtení), zálohy RAM disků, obraz připojeného ROM Disku, páska,
     * obrazy pevných disků, výstupy emulátoru, obnovovací kopie, kořen SD karty Unicardu
     * a cíle dřívějších "Save as".
     *
     * @param path Soubor (UTF-8), nemusí existovat.
     * @return Anglický důvod (statický řetězec), NULL = soubor je volný.
     * @pre Emu vlákno nebo test; zámek stavu zařízení si funkce vezme, když ho
     *      volající nedrží.
     */
    const char *media_exit_file_in_use(const char *path);

    /**
     * @brief Požádá emu vlákno o media_exit_save_as() (GUI, E2c).
     *
     * Zařadí zásah hostitele (device_request_submit_host(): provede se i za
     * záznamu vstupů, stav stroje ani osa historie se nemění); výsledek
     * vyzvedne media_exit_take_save_as().
     *
     * @param kind, index, generation, path Jako media_exit_save_as(); cesta
     *        se zkopíruje (delší než MEDIA_UNSAVED_PATH_MAX - 1 = odmítnutí
     *        v provedení s důvodem).
     * @return Pořadové číslo zásahu (od 1), shodné s `seq` výsledku.
     * @note Libovolné vlákno (typicky UI). Nečeká na provedení.
     */
    uint32_t media_exit_request_save_as(en_MEDIA_UNSAVED_KIND kind, int index, uint32_t generation, const char *path);

    /**
     * @brief Vyzvedne výsledek posledního media_exit_request_save_as().
     *
     * @param out Výstup (nesmí být NULL).
     * @return true = výsledek vyzvednut (každý jen jednou); false = žádný nový.
     * @note Libovolné vlákno.
     */
    bool media_exit_take_save_as(st_MEDIA_EXIT_SAVE_AS *out);

#ifdef MZTEST_HEADLESS
    /** @brief [test] Krok zápisu "Save as", který má selhat (media_exit_test_save_as_fault()). */
    typedef enum en_MEDIA_EXIT_TEST_SAVE_AS_FAULT {
        MEDIA_EXIT_TEST_SAVE_AS_FAULT_NONE = 0, /**< Bez vložené chyby. */
        MEDIA_EXIT_TEST_SAVE_AS_FAULT_WRITE,    /**< Zápis do dočasného souboru selže po první části (ENOSPC). */
        MEDIA_EXIT_TEST_SAVE_AS_FAULT_REPLACE   /**< Nahrazení cíle přejmenováním selže (EACCES). */
    } en_MEDIA_EXIT_TEST_SAVE_AS_FAULT;

    /**
     * @brief [test] Vloží chybu do příštích zápisů "Save as" (platí do dalšího volání).
     * @param fault Krok, který selže.
     */
    void media_exit_test_save_as_fault(en_MEDIA_EXIT_TEST_SAVE_AS_FAULT fault);
#endif

#ifdef __cplusplus
}
#endif

#endif /* MEDIA_EXIT_H */
