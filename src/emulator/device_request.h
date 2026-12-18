/**
 * @file device_request.h
 * @brief Fronta zásahů GUI do zařízení, provádí je emu vlákno.
 *
 * Menu a okna zařízení (FDC, QDisk, RAM disk, MemExt, IDE8, Unicard,
 * tiskárna, plotter, ROM, zadní DIP přepínač, Allow PSG1, joystick,
 * kazeta) dřív měnila stav stroje přímo z UI vlákna souběžně s emulací:
 * uvolňovala a realokovala buffery, zavírala soubory, četla data do paměti
 * rozšíření, přepisovala ROM. Emu vlákno přitom mohlo stejná data právě
 * používat.
 *
 * Nově UI zásah jen zařadí (device_request_submit(): funkce a kopie
 * argumentů) a provede ho emu vlákno v device_request_poll(): v per-event
 * bloku hlavní smyčky (CPU stojí mezi instrukcemi) a v obou paused
 * smyčkách v mzarch.c, tedy i v buildu bez debuggeru. UI na provedení
 * nečeká; nový stav ukáže nejpozději za jeden snímek.
 *
 * Při záznamu nebo přehrávání vstupů (replay_is_active()) emu vlákno zásah
 * neprovede a vrátí DEVICE_REQ_REJECTED_REPLAY: záznam by změnu nezopakoval.
 * Kontrola běží v emu vlákně v okamžiku provedení, takže ji nemůže obejít
 * start záznamu mezi zařazením a provedením.
 *
 * Zásah s výslovným zahozením (device_request_submit_discard()) nese ke
 * každému povolenému médiu pořadové číslo vložení, které uživatel viděl
 * v dialogu (media_unsaved.h). Emu vlákno těsně před provedením ověří
 * všechny (media_unsaved_allow_current()); když se kterékoli médium mezitím
 * vyměnilo, zásah neprovede a vrátí DEVICE_REQ_REJECTED_MEDIA_CHANGED.
 *
 * Zámek stavu zařízení (device_state_lock()): emu vlákno drží zámek po
 * dobu provádění zásahů, UI ho drží při kreslení menu a oken zařízení,
 * která čtou řetězce a buffery zařízení (cesty k obrazům, připojení).
 * Emu vlákno zámek jen zkouší (g_mutex_trylock): když ho UI právě drží,
 * zásahy počkají do dalšího volání poll. Emu vlákno tak na UI nikdy
 * nečeká; UI čeká nejvýš po dobu zásahů provedených v jednom pollu (zápis
 * souboru RAM disku, homing plotteru apod.).
 *
 * Modul je bez lokalizačních maker (jádro); hlášení pro uživatele skládá
 * UI z výsledků (device_request_take_result()).
 */

#ifndef DEVICE_REQUEST_H
#define DEVICE_REQUEST_H

#include <stdbool.h>
#include <stdint.h>

#include "media_unsaved.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Délka textového argumentu zásahu (včetně nuly), stačí na cestu. */
#define DEVICE_REQUEST_STR_MAX 1024

/** @brief Počet celočíselných argumentů zásahu (kazeta: rychlost bloku 4 + kontrola pásky 2). */
#define DEVICE_REQUEST_INT_ARGS 6

/** @brief Nejvyšší počet nevyzvednutých výsledků; starší se zahodí. */
#define DEVICE_REQUEST_RESULTS_MAX 32

/**
 * @brief Argumenty zásahu, kopírují se při zařazení.
 *
 * Význam položek určuje funkce zásahu. Struktura nevlastní žádnou paměť,
 * takže ji lze kopírovat přiřazením.
 *
 * @invariant `str` je vždy ukončený nulou (device_request_args_set_str()).
 */
typedef struct st_DEVICE_REQ_ARGS {
    int  i[DEVICE_REQUEST_INT_ARGS];   /**< Celočíselné argumenty (index zařízení, mechanika, volba). */
    char str[DEVICE_REQUEST_STR_MAX];  /**< Textový argument (cesta, režim), "" = žádný. */
    st_MEDIA_UNSAVED_ALLOW discard;    /**< Média, jejichž neuložitelné změny smí zásah zahodit (volba
                                        *   "... without saving"), každé s generací vložení, kterou
                                        *   uživatel viděl; neprázdný seznam = zásah běží mezi
                                        *   media_unsaved_discard_begin() a _end(), jen když všechny
                                        *   generace platí. Plní jen device_request_submit_discard(),
                                        *   jinak prázdný. */
    st_MEDIA_UNSAVED_ALLOW overwrite;  /**< Média, jejichž soubor změněný jiným programem smí zásah
                                        *   přepsat (volba "Overwrite the file"); generace a platnost
                                        *   jako u `discard`. Plní jen device_request_submit_overwrite()
                                        *   a ukončení (device_request_submit_host_overwrite()). */
} st_DEVICE_REQ_ARGS;

/**
 * @brief Zásah odmítnutý kvůli neuložitelným změnám média (podklad dialogu "... without saving").
 *
 * Zaznamená ho device_request_refuse_unsaved() z funkce zásahu; UI ho
 * vyzvedne (device_request_take_unsaved()), ukáže dialog a na přání
 * uživatele zásah zařadí znovu s výslovným zahozením
 * (device_request_submit_discard()).
 *
 * @invariant `fn` je funkce odmítnutého zásahu, `args` kopie jeho argumentů
 *            včetně média, která už uživatel dovolil zahodit (`args.discard`,
 *            odmítnutí opakovaného zásahu kvůli dalšímu médiu); `name` je
 *            statický řetězec. `generation` je pořadové číslo vložení média
 *            `error` (media_unsaved_generation()) v okamžiku odmítnutí;
 *            bez známého média 0.
 */
typedef struct st_DEVICE_REQ_UNSAVED {
    uint32_t                seq;     /**< Pořadové číslo odmítnutého zásahu. */
    const char             *name;    /**< Název zásahu (statický). */
    int                   (*fn)(const st_DEVICE_REQ_ARGS *args); /**< Funkce zásahu (device_request_fn_t). */
    st_DEVICE_REQ_ARGS      args;    /**< Kopie argumentů zásahu. */
    en_MEDIA_UNSAVED_ACTION action;  /**< Odmítnutý zásah (text tlačítka zahození). */
    st_MEDIA_UNSAVED_ERROR  error;   /**< Médium, soubor a důvod selhání uložení (media_unsaved_last()). */
    uint32_t                generation; /**< Generace média `error`, kterou dialog ukazuje (zachytí device_request_poll()). */
} st_DEVICE_REQ_UNSAVED;

/**
 * @brief Funkce zásahu, volá ji emu vlákno.
 *
 * @param args Kopie argumentů ze zařazení (platná jen během volání).
 * @return 0 = provedeno; záporná hodnota = chyba zásahu (význam podle
 *         funkce, hlášení pro uživatele obvykle ukáže zařízení samo).
 * @pre Emu vlákno drží zámek stavu zařízení; replay neběží (u zásahu
 *      device_request_submit_while_recording() smí běžet záznam vstupů).
 */
typedef int (*device_request_fn_t)(const st_DEVICE_REQ_ARGS *args);

/**
 * @brief Stav vyřízeného zásahu.
 */
typedef enum en_DEVICE_REQ_STATUS {
    DEVICE_REQ_DONE = 0,         /**< Funkce zásahu proběhla, `rc` je její návrat. */
    DEVICE_REQ_REJECTED_REPLAY,  /**< Neprovedeno: běží záznam nebo přehrávání vstupů. */
    DEVICE_REQ_REJECTED_MEDIA_CHANGED, /**< Neprovedeno: zásah s výslovným zahozením nesl souhlas pro
                                        *   médium, které se od dialogu vyměnilo (jiná generace,
                                        *   media_unsaved_allow_current()); stav stroje beze změny. */
} en_DEVICE_REQ_STATUS;

/**
 * @brief Výsledek vyřízeného zásahu.
 *
 * @invariant `seq` odpovídá návratu device_request_submit() pro tentýž
 *            zásah; `name` je ukazatel ze zařazení (statický řetězec).
 */
typedef struct st_DEVICE_REQ_RESULT {
    uint32_t             seq;     /**< Pořadové číslo zásahu (od 1). */
    const char          *name;    /**< Název zásahu pro log a testy (statický). */
    en_DEVICE_REQ_STATUS status;  /**< Provedeno, nebo odmítnuto. */
    int                  rc;      /**< Návrat funkce zásahu (jen DEVICE_REQ_DONE, jinak 0). */
} st_DEVICE_REQ_RESULT;

/**
 * @brief Vynuluje argumenty a nastaví textový argument.
 *
 * @param args Argumenty (nesmí být NULL).
 * @param str  Text (smí být NULL = ""); delší se ořízne na
 *             DEVICE_REQUEST_STR_MAX - 1 bajtů.
 * @return false, když se text nevešel celý (argumenty jsou i tak platné).
 * @post `args->i` jsou nulové, `args->str` je ukončený nulou.
 */
bool device_request_args_set_str(st_DEVICE_REQ_ARGS *args, const char *str);

/**
 * @brief Zařadí zásah pro emu vlákno.
 *
 * @param name Název zásahu (statický řetězec, ukládá se jen ukazatel).
 * @param fn   Funkce zásahu (nesmí být NULL).
 * @param args Argumenty, zkopírují se; smí být NULL (= nulové argumenty).
 * @return Pořadové číslo zásahu (od 1); 0 při `fn` == NULL (nezařazeno).
 *
 * @note Libovolné vlákno (typicky UI). Nečeká na provedení.
 * @post Při nenulovém návratu zásah čeká ve frontě; výsledek přijde přes
 *       device_request_take_result().
 */
uint32_t device_request_submit(const char *name, device_request_fn_t fn,
                               const st_DEVICE_REQ_ARGS *args);

/**
 * @brief Zařadí zásah, který mění jen data pro UI, ne stav emulovaného stroje.
 *
 * Jako device_request_submit() (pořadí, zámek stavu zařízení, výsledek,
 * odmítnutí při replay), ale zásah není akce uživatele a stav stroje
 * nemění: zařazení nepřepíše last_user_action (dbgapi_note_user_action())
 * a provedení nezvedne revizi stavu (STATE_REV_BUMP). Pro práci, kterou
 * UI zařazuje samo, např. dopočet délek bloků pro okno Virtual CMT
 * (cmt_request_lengths()).
 *
 * @param name Název zásahu (statický řetězec, ukládá se jen ukazatel).
 * @param fn   Funkce zásahu (nesmí být NULL); nesmí měnit stav stroje
 *             (state_rev.h), snapshot ani nic, co čte záznam vstupů.
 * @param args Argumenty, zkopírují se; smí být NULL (= nulové argumenty).
 * @return Pořadové číslo zásahu (od 1); 0 při `fn` == NULL (nezařazeno).
 *
 * @note Libovolné vlákno (typicky UI). Nečeká na provedení.
 */
uint32_t device_request_submit_ui_data(const char *name, device_request_fn_t fn,
                                       const st_DEVICE_REQ_ARGS *args);

/**
 * @brief Zařadí zásah, který jde provést i za záznamu vstupů.
 *
 * Jako device_request_submit(), ale za záznamu vstupů (REPLAY_MODE_RECORDING,
 * soubor `.mzr`) se zásah provede; při přehrávání se odmítne jako ostatní
 * (DEVICE_REQ_REJECTED_REPLAY). Jen pro zásah, jehož účinek na stroj
 * záznam zachytí jinou cestou (kabel sítě karty Unicard: fakt LINK jako
 * událost `unicard_net`). Osu historie kroku zpět takový zásah nepřeruší
 * (účinek osa zachytí stejně); v minulosti osy ji napřed zkrátí a dál
 * běží živě (replay_hist_live_from_here()).
 *
 * @param name Název zásahu (statický řetězec, ukládá se jen ukazatel).
 * @param fn   Funkce zásahu (nesmí být NULL).
 * @param args Argumenty, zkopírují se; smí být NULL.
 * @return Pořadové číslo zásahu (od 1); 0 při `fn` == NULL (nezařazeno).
 *
 * @note Libovolné vlákno (typicky UI). Nečeká na provedení.
 */
uint32_t device_request_submit_while_recording(const char *name, device_request_fn_t fn,
                                               const st_DEVICE_REQ_ARGS *args);

/**
 * @brief Zařadí zásah, který pracuje jen se soubory hostitele, ne se stavem stroje.
 *
 * Jako device_request_submit() (pořadí, zámek stavu zařízení, výsledek), ale
 * zásah se provede i za záznamu a přehrávání vstupů (DEVICE_REQ_REJECTED_REPLAY
 * nevrací), není akcí uživatele nad strojem (nepřepíše last_user_action),
 * nezvedne revizi stavu a nepřeruší osu historie. Pro uložení obrazů médií do
 * jejich souborů před ukončením (media_exit_request()): zápis souboru stav
 * emulovaného stroje nemění. Seznam výslovného zahození (`args.discard`) se
 * vyprázdní jako u device_request_submit().
 *
 * @param name Název zásahu (statický řetězec, ukládá se jen ukazatel).
 * @param fn   Funkce zásahu (nesmí být NULL); nesmí měnit stav stroje,
 *             vložená média (vysunout, vyměnit) ani nic, co čte záznam vstupů.
 * @param args Argumenty, zkopírují se; smí být NULL (= nulové argumenty).
 * @return Pořadové číslo zásahu (od 1); 0 při `fn` == NULL (nezařazeno).
 *
 * @note Libovolné vlákno (typicky UI). Nečeká na provedení.
 */
uint32_t device_request_submit_host(const char *name, device_request_fn_t fn,
                                    const st_DEVICE_REQ_ARGS *args);

/**
 * @brief Provede čekající zásahy (emu vlákno).
 *
 * Bez čekajícího zásahu jedno atomické čtení. Jinak zkusí zámek stavu
 * zařízení; když ho drží UI, vrátí se a zásahy provede další volání.
 * Zásahy se provádějí v pořadí zařazení; při aktivním replay se
 * neprovedou (DEVICE_REQ_REJECTED_REPLAY; zásah hostitele
 * device_request_submit_host() ano). Zásah s výslovným zahozením,
 * jehož souhlas patří jinému vložení média, než je dnes vložené
 * (media_unsaved_allow_current() pod zámkem stavu zařízení těsně před
 * voláním funkce), se neprovede (DEVICE_REQ_REJECTED_MEDIA_CHANGED, řádek
 * na stderr): funkce zásahu se nezavolá, revize stavu se nezvedne a osa
 * historie se nepřeruší. Odmítnutí kvůli neuložitelným změnám zachytí
 * s podkladem dialogu i generaci média (st_DEVICE_REQ_UNSAVED). Výsledek každého zásahu se
 * zařadí do fronty výsledků. Provedený zásah (mimo zásahy jen pro data UI
 * a zásahy hostitele)
 * přeruší osu historie řezem `device_changed`; zásah
 * device_request_submit_while_recording() ne (osa jeho účinek zachytí).
 *
 * @pre Emu vlákno mezi instrukcemi (per-event blok nebo paused smyčka);
 *      volající nedrží zámek stavu zařízení ani zámek fronty.
 * @note Vedlejší efekty podle funkcí zásahů.
 */
void device_request_poll(void);

/**
 * @brief Pořadové číslo zásahu, jehož funkci právě provádí volající vlákno.
 *
 * Funkce zásahu tak může vedle návratového kódu uložit podrobnější
 * výsledek pod pořadovým číslem, které UI zná z device_request_submit()
 * (např. výsledek úpravy pásky, cmt_request_get_edit_result()).
 *
 * @return Pořadové číslo (od 1) během volání funkce zásahu
 *         v device_request_poll(); 0 mimo ni a v jiném vlákně než emu.
 * @note Hodnotu zapisuje jen emu vlákno v device_request_poll() pod
 *       zámkem stavu zařízení; spolehlivá je jen pro kód volaný z funkce
 *       zásahu (stejné vlákno).
 */
uint32_t device_request_current_seq(void);

/**
 * @brief Funkce zásahu: odmítá se kvůli změnám média, které nejde uložit.
 *
 * Zaznamená odmítnutí pro dialog GUI: po návratu funkce zásahu ho
 * device_request_poll() uloží (jen poslední; starší nevyzvednuté se
 * přepíše) i s posledním selháním uložení (media_unsaved_last(); záznam
 * se před každým zásahem maže). Návratovou hodnotu zásahu (-1) vrací
 * funkce zásahu sama.
 *
 * @param action Odmítnutý zásah (text tlačítka zahození).
 * @pre Emu vlákno uvnitř funkce zásahu (device_request_poll()); jinde
 *      (příkaz MCP, start) nemá účinek.
 */
void device_request_refuse_unsaved(en_MEDIA_UNSAVED_ACTION action);

/**
 * @brief Vyzvedne poslední zásah odmítnutý kvůli neuložitelným změnám.
 *
 * Zveřejní se jen odmítnutí se zaznamenanou chybou uložení
 * (`out->error.valid` vždy true); odmítnutí bez ní device_request_poll()
 * jen vypíše na stderr, dialog by neměl co ukázat (revize R2).
 * @param out Výstup (nesmí být NULL).
 * @return true = vyzvednut (záznam se smaže); false = žádný.
 * @note Libovolné vlákno (UI každý snímek).
 */
bool device_request_take_unsaved(st_DEVICE_REQ_UNSAVED *out);

/**
 * @brief Zařadí odmítnutý zásah znovu s výslovným zahozením neuložitelných změn.
 *
 * Stejná funkce a argumenty jako odmítnutý zásah; do seznamu `args.discard`
 * přibude médium z odmítnutí (`u->error`, to ukázal dialog) s generací
 * `u->generation`; souhlasy z předchozích dialogů téhož zásahu si nesou své
 * generace dál. Když se kterékoli z těchto médií před provedením vyměnilo,
 * emu vlákno zásah neprovede (DEVICE_REQ_REJECTED_MEDIA_CHANGED). Zásah běží
 * v režimu media_unsaved_discard_begin(): co jde uložit, uloží se; změny
 * povolených médií, která uložit nejde, se zahodí (řádek na stderr). Když
 * uložit nejde ještě jiné médium, zásah se znovu odmítne s novým záznamem
 * (dialog pro to médium; povolená média si nese dál). Dřív (M1) zahodil
 * zásah všechna média, která uložit nešla, i ta, která dialog neukázal.
 *
 * @param u Odmítnutý zásah (device_request_take_unsaved()).
 * @return Pořadové číslo nového zásahu; 0 = @p u bez funkce nebo bez
 *         známého média (`u->error`), nic se nezařadí.
 * @note Libovolné vlákno (typicky UI po volbě "... without saving").
 */
uint32_t device_request_submit_discard(const st_DEVICE_REQ_UNSAVED *u);

/**
 * @brief Zařadí odmítnutý zásah znovu se souhlasem přepsat soubor změněný jiným programem.
 *
 * Jako device_request_submit_discard(), ale médium z odmítnutí přibude do
 * `args.overwrite`: jeho změny se uloží přes cizí změnu souboru
 * (media_unsaved_overwrite_begin()), nic se nezahodí. Souhlasy z dřívějších
 * dialogů téhož zásahu zůstávají.
 *
 * @param u Odmítnutý zásah s `error.file_changed`.
 * @return Pořadové číslo nového zásahu; 0 = @p u bez funkce, bez známého
 *         média nebo s jinou chybou než změněný soubor (nic se nezařadí).
 * @note Libovolné vlákno.
 */
uint32_t device_request_submit_overwrite(const st_DEVICE_REQ_UNSAVED *u);

/**
 * @brief Zásah hostitele (device_request_submit_host()) se souhlasem přepsat změněné soubory.
 *
 * @param name      Název zásahu (statický řetězec).
 * @param fn        Funkce zásahu (NULL = odmítnout).
 * @param overwrite Média s generací, kterou uživatel viděl (NULL = žádná). Souhlas pro médium,
 *                  které se mezitím vyměnilo, se jen neuplatní; zásah se provede.
 * @return Pořadové číslo, 0 = odmítnuto.
 * @note Libovolné vlákno.
 */
uint32_t device_request_submit_host_overwrite(const char *name, device_request_fn_t fn,
                                              const st_MEDIA_UNSAVED_ALLOW *overwrite);

/**
 * @brief Vyzvedne nejstarší výsledek vyřízeného zásahu.
 *
 * @param out Výstup (nesmí být NULL).
 * @return true = výsledek vyzvednut; false = žádný (`out` beze změny).
 * @note Libovolné vlákno (typicky UI každý snímek).
 */
bool device_request_take_result(st_DEVICE_REQ_RESULT *out);

/**
 * @brief Počet zásahů, které emu vlákno ještě nedokončilo.
 * @return Počet čekajících a právě prováděných zásahů (atomické čtení).
 */
int device_request_pending(void);

/**
 * @brief Zahodí čekající zásahy i nevyzvednuté výsledky.
 *
 * Pro ukončení emulátoru a testy; pořadové číslo se nenuluje.
 * @note Libovolné vlákno.
 */
void device_request_clear(void);

#ifdef MZTEST_HEADLESS
/**
 * @brief Jen testy: vyjme nejstarší čekající zásah bez provedení.
 *
 * Testy oken tak ověří, jaký zásah UI zařadilo (název a argumenty), aniž
 * by ho provedlo emu vlákno.
 *
 * @param[out] name Název zásahu (statický řetězec ze zařazení; NULL = nezajímá).
 * @param[out] args Kopie argumentů (NULL = nezajímá).
 * @return true = zásah vyjmut, false = fronta je prázdná.
 * @note Libovolné vlákno.
 */
bool device_request_test_take_pending(const char **name, st_DEVICE_REQ_ARGS *args);
#endif

/**
 * @brief Zamkne stav zařízení pro čtení z UI (blokující).
 *
 * UI ho drží při kreslení menu a oken zařízení, aby emu vlákno mezitím
 * neprovedlo zásah, který mění čtené řetězce a buffery. Zámek není
 * rekurzivní.
 *
 * @pre Volající zámek nedrží a během držení nečeká na emu vlákno
 *      (synchronní příkaz dbgapi by mohl čekat na emu vlákno, které čeká
 *      na tento zámek v jiné cestě než device_request_poll()).
 */
void device_state_lock(void);

/**
 * @brief Odemkne stav zařízení (pár k device_state_lock()).
 * @pre Volající zámek drží.
 */
void device_state_unlock(void);

/**
 * @brief Drží zámek stavu zařízení volající vlákno?
 *
 * Pro kód vlákna emulátoru, který mění stav čtený UI (např. připojení bloků
 * k pásce po záznamu) a volá se jak ze zásahu GUI / MCP (zámek už drží
 * device_request_poll() nebo dbgapi), tak z vlastní činnosti emulátoru
 * (zámek nedrží). Zámek není rekurzivní, proto se podle výsledku zamyká jen
 * tehdy, když ho vlákno ještě nedrží.
 *
 * @return true, pokud zámek drží volající vlákno (device_state_lock() nebo
 *         device_request_poll()); jinak false.
 * @note Libovolné vlákno; odpověď platí jen pro volající vlákno.
 */
bool device_state_lock_held(void);

#ifdef __cplusplus
}
#endif

#endif /* DEVICE_REQUEST_H */
