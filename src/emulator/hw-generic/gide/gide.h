/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file gide.h
 * @brief Zařízení GIDE (experimentální): karta ATA s hodinami RTC 72421 na portech MZ-700, MZ-800 a MZ-1500.
 *
 * Spojuje model karty (gide_card.h) se soubory obrazů (gide_image.h), s konfigurací
 * (sekce INI `[GIDE]`) a s obsluhou portů. Karta vznikla podle dokumentace a rovnic,
 * provoz na počítači Sharp není doložený.
 *
 * Porty: karta obsadí 16 portů od základny, budí jen offsety 5 až 15. Volá se jen
 * z větve `default` obsluhy portů platformy, tedy na portech, které nemá žádné jiné
 * zařízení. Odpojená karta stojí jedno porovnání (@ref GIDE_TEST_PORT), které nikdy
 * neplatí, a nemá vliv na otisk stroje ani na snapshot.
 *
 * Disky: `filepath` a `want_readonly` jsou volby uživatele (INI), `img` je právě
 * otevřený obraz. Obraz uživatele je otevřený jen u připojené karty; zavře-li se jen
 * pro běh (@ref gide_drive_close), vrátí ho až nové vložení, @ref gide_drive_reopen
 * nebo nové připojení karty. Vložení, vysunutí, přepnutí Read-only a změna základny
 * jsou u připojené karty vypnutí a zapnutí karty: rozdělané přenosy obou disků se
 * zahodí bez zápisu, hodiny (zálohované baterií) běží dál. Nové připojení karty hodiny
 * nastaví podle času hostitele.
 *
 * Jeden zapisovatel: obraz, do kterého už zapisuje jiné médium (mediafile_writer.h),
 * druhý disk karty nebo disk IDE8, se otevře jen pro čtení. Ochrana platí do dalšího
 * otevření.
 *
 * Vlákna: všechny funkce kromě @ref gide_port_peek patří emulačnímu vláknu (zásahy
 * z GUI přes device_request.h) nebo inicializaci a úklidu. Cesty a otevřené obrazy
 * smí jiné vlákno číst jen pod device_state_lock(); kdo mění obrazy, cesty nebo připojení,
 * musí ho proto držet. gide_init() a gide_exit() si ho vezmou samy, nedrží-li ho volající,
 * ostatní funkce ho čekají od volajícího.
 */
#ifndef GIDE_H
#define GIDE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "gide_card.h"
#include "gide_image.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Výchozí základna portů karty. */
#define GIDE_BASE_DEFAULT 0x80u
/** @brief Hodnota st_GIDE::port_match odpojené karty; `addr & 0F0h` jí nikdy není rovno. */
#define GIDE_PORT_NONE 0x100u

/**
 * @brief Jeden disk karty.
 *
 * Invarianty: `temp` i `replay_protect` jsou true jen s otevřeným obrazem; otevřený
 * obraz má `open_result` GIDE_IMG_OK. Vlastnictví: `filepath` i `img` patří struktuře.
 */
typedef struct st_GIDE_DRIVE {
    char *filepath;         /**< Cesta z INI (`hddN_filepath`), relativní vůči cfg_dir; "" = bez disku. Po gide_init() nikdy NULL. */
    unsigned want_readonly; /**< Volba uživatele Read-only z INI (`hddN_readonly`). */
    st_GIDE_IMAGE img;      /**< Otevřený obraz, nebo vynulovaný. */
    /**
     * Obraz uživatele chrání přehrání záznamu vstupů: stroj běží dál se stavem
     * z přehrávání a mohl by do něj zapisovat. Trvá do resetu od uživatele, nového
     * vložení nebo vypnutí volby Read-only. Zapisovatelem souboru disk zůstává
     * (@ref gide_file_writer hledí jen na `img.readonly`), do INI se neukládá.
     */
    bool replay_protect;
    bool temp;              /**< Obraz je dočasný soubor emulátoru, zavření ho smaže. */
    en_GIDE_IMG_RESULT open_result; /**< Proč obraz z INI není otevřený: chyba otevření, nebo GIDE_IMG_OK = zavřel se jen pro běh. */
} st_GIDE_DRIVE;

/**
 * @brief Stav zařízení GIDE.
 *
 * Invarianty: `base` je vždy povolená základna; `port_match` je `base` u připojené karty,
 * jinak @ref GIDE_PORT_NONE. `card` má smysl jen u připojené karty.
 */
typedef struct st_GIDE {
    unsigned connected;              /**< 1 = karta je připojená (INI `connected`). */
    unsigned base;                   /**< Základna portů (INI `base`). */
    unsigned port_match;             /**< Hodnota pro @ref GIDE_TEST_PORT. */
    st_GIDE_CARD card;               /**< Model karty. */
    st_GIDE_DRIVE drive[GIDE_UNITS]; /**< Disky: 0 = master, 1 = slave. */
} st_GIDE;

/** @brief Jediná instance zařízení. */
extern st_GIDE g_gide;

/**
 * @brief Patří port připojené kartě? (Včetně offsetů 0 až 4, které karta nebudí.)
 * @param addr Adresa portu, rozhodují bity A7 až A4.
 */
#define GIDE_TEST_PORT(addr) (((addr) & 0xF0u) == g_gide.port_match)

/**
 * @brief Registruje sekci INI `[GIDE]` a podle ní kartu případně připojí.
 *
 * Nepovolená základna se s varováním na stderr nahradí @ref GIDE_BASE_DEFAULT, připojení
 * platí dál. Chybějící obraz jako u @ref gide_set_connected.
 * @pre g_cfgmain existuje a sekci `[GIDE]` nemá; FDD, Quick Disk, RAM disky a IDE8 už
 *      mají obrazy z INI otevřené (kontrola zapisovatele).
 */
void gide_init(void);

/** @brief Zavře obrazy (dočasné smaže), uvolní cesty a kartu odpojí. INI nemění; opakované volání nevadí. */
void gide_exit(void);

/** @brief RESET stroje: reset disků a hodin podle @ref gide_card_reset; fáze karty zůstane. Odpojená karta nic. */
void gide_reset(void);

/**
 * @brief Čtení portu karty programem.
 *
 * Nebuzené bity (u RTC horní čtyři) mají hodnotu sběrnice před tímto čtením: s devbus
 * (MZ-700) podle jeho modelu nebuzené sběrnice, jinak poslední bajt na sběrnici.
 * @param addr  Adresa portu (A15 až A0; A11 až A8 vybírají registr RTC).
 * @param value Přečtený bajt; mění se jen při návratu true.
 * @return true = karta port budí; false = offset 0 až 4, port se chová jako nepřipojený.
 * @pre GIDE_TEST_PORT(addr); emu vlákno.
 */
bool gide_port_read(uint16_t addr, uint8_t *value);

/**
 * @brief Zápis programu na port karty.
 * @param addr  Adresa portu.
 * @param value Bajt.
 * @return true = karta zápis přijala; false = offset 0 až 4.
 * @pre GIDE_TEST_PORT(addr); emu vlákno.
 */
bool gide_port_write(uint16_t addr, uint8_t value);

/**
 * @brief Hodnota, kterou by vrátilo čtení portu, bez vedlejších účinků (debugger).
 *
 * Pracuje s kopií stavu karty. Smí se volat z emulačního vlákna i z vlákna UI bez
 * zámku, stejně jako port_read_no_se_cb() (okno Watch): souběh s během stroje může dát
 * hodnotu smíšenou ze dvou okamžiků, nic neuvolňuje ani nemění. Čas RTC proto bere
 * z replay_rtc_seconds(), ne z replay_rtc_now(), která patří jen emulačnímu vláknu.
 * @param addr   Adresa portu (kterákoli).
 * @param value  Bajt na sběrnici; mění se jen při návratu true.
 * @param driven Maska bitů, které budí karta (00h = žádný).
 * @return true = karta port budí; false = cizí port, odpojená karta nebo offset 0 až 4.
 */
bool gide_port_peek(uint16_t addr, uint8_t *value, uint8_t *driven);

/**
 * @brief Je základna povolená na této platformě?
 * @param base Základna: 10h, 20h, 30h, 40h, 80h, 90h, B0h; na MZ-700 i A0h.
 * @return true = povolená.
 */
bool gide_base_is_allowed(unsigned base);

/**
 * @brief Změní základnu (i v INI). Připojená karta se vypne a zapne, zavřené disky neotvírá.
 * @param base Nová základna; dosavadní hodnota nic nemění.
 * @return 0 = v pořádku, -1 = nepovolená základna, beze změny.
 */
int gide_set_base(unsigned base);

/**
 * @brief Připojí nebo odpojí kartu na pokyn uživatele (i v INI).
 *
 * Připojení otevře obrazy podle INI a nastaví hodiny podle času hostitele; obraz, který
 * otevřít nejde, vypíše na stderr, disk vynechá (důvod v st_GIDE_DRIVE::open_result) a
 * cestu v INI nechá. Připojená karta se
 * opakovaným připojením nemění. Odpojení zavře všechny obrazy (dočasné smaže).
 * @param on true = připojit.
 */
void gide_set_connected(bool on);

/**
 * @brief Připojí nebo odpojí kartu jen pro běh (načtení snapshotu).
 *
 * Obrazy neotvírá ani nezavírá: připojená karta dostane ty, které jsou právě otevřené
 * (například dočasné ze záznamu vstupů). Karta je pak jako po zapnutí, hodiny podle
 * času hostitele.
 *
 * Proměnné `connected` a `base` jsou svázané s INI; aby se tam hodnota jen pro běh
 * neuložila, připne volající původní hodnoty přes snapshot_config_pin_ini_value()
 * jako u jiných zařízení.
 * @param on   true = připojit.
 * @param base Základna; nepovolená se nahradí @ref GIDE_BASE_DEFAULT.
 */
void gide_set_connected_runtime(bool on, unsigned base);

/**
 * @brief Vloží obraz jako uživatel: ověří ho, cestu uloží do INI a otevře ho.
 *
 * U odpojené karty obraz jen ověří a uloží cestu; obraz, který v ní zůstal otevřený po
 * odpojení snapshotem, zavře.
 * @param unit Disk 0 nebo 1.
 * @param path Cesta (UTF-8, zkopíruje se), relativní vůči cfg_dir.
 * @return GIDE_IMG_OK, jinak důvod a nic se nezměnilo (dosavadní disk zůstane vložený).
 *         Neplatný disk a prázdná cesta = GIDE_IMG_ERR_OPEN. GIDE_IMG_ERR_IN_USE = soubor
 *         je dočasný obraz otevřený v některém disku karty (i pod jinou cestou).
 */
en_GIDE_IMG_RESULT gide_drive_insert(int unit, const char *path);

/**
 * @brief Otevře dočasný obraz emulátoru; INI nemění, zavření soubor smaže.
 *
 * Funguje i u odpojené karty (vrstva záznamu vstupů připraví obrazy dřív, než kartu
 * připojí snapshot).
 * @param unit     Disk 0 nebo 1.
 * @param path     Soubor, který vytvořil emulátor (nikdy soubor uživatele).
 * @param readonly true = jen pro čtení.
 * @return GIDE_IMG_OK; při chybě zůstane disk bez obrazu (disk uživatele se nevrátí)
 *         a soubor @p path smaže volající. GIDE_IMG_ERR_IN_USE = soubor patří uživateli
 *         karty (cesta z INI nebo otevřený obraz kteréhokoli disku, i pod jinou cestou);
 *         ten volající smazat nesmí.
 */
en_GIDE_IMG_RESULT gide_drive_open_temp(int unit, const char *path, bool readonly);

/**
 * @brief Zavře obraz jen pro tento běh; cesta v INI zůstane. Dočasný soubor smaže.
 * @param unit Disk 0 nebo 1; disk bez obrazu se nemění.
 */
void gide_drive_close(int unit);

/**
 * @brief Vysune disk: zavře obraz a cestu v INI smaže.
 * @param unit Disk 0 nebo 1.
 */
void gide_drive_eject(int unit);

/**
 * @brief Vloží znovu disk podle INI (výslovná volba uživatele).
 *
 * Neúspěch u zavřeného disku se zapíše do st_GIDE_DRIVE::open_result.
 * @param unit Disk 0 nebo 1.
 * @return Jako @ref gide_drive_insert; bez cesty v INI GIDE_IMG_ERR_OPEN.
 */
en_GIDE_IMG_RESULT gide_drive_reopen(int unit);

/**
 * @brief Nastaví volbu Read-only (INI) a otevřený obraz uživatele podle ní znovu otevře.
 *
 * Zavřený disk neotevře, dočasného obrazu se volba netýká. Dosavadní hodnota volby nic
 * nedělá (kartu nevypne).
 * @param unit Disk 0 nebo 1.
 * @param on   true = jen pro čtení. Vypnutí nesejme ochranu souboru ani ochranu kvůli
 *             jinému zapisovateli (@ref gide_drive_is_readonly); tu po jeho odchodu
 *             sejme @ref gide_drive_reopen. Ochranu po přehrání záznamu
 *             (`replay_protect`) sejme vždy, i když volba vypnutá už byla.
 * @return GIDE_IMG_OK; jinak volba platí, ale obraz už nejde otevřít a disk je zavřený.
 */
en_GIDE_IMG_RESULT gide_drive_set_readonly(int unit, bool on);

/**
 * @brief Skutečná ochrana otevřeného obrazu (volba, soubor, jiný zapisovatel, přehrání záznamu).
 * @param unit Disk 0 nebo 1.
 * @return true = zápis programu skončí chybou; bez obrazu false.
 */
bool gide_drive_is_readonly(int unit);

/**
 * @brief Zapne nebo zruší ochranu obrazu uživatele po přehrání záznamu vstupů.
 *
 * Obraz se neotevírá znovu, karta se nevypíná a INI se nemění. U disku bez obrazu
 * se ochrana nezapne.
 * @param unit Disk 0 nebo 1.
 * @param on   true = chránit.
 * @pre Emu vlákno pod device_state_lock() nebo v pauze.
 */
void gide_drive_set_replay_protect(int unit, bool on);

/**
 * @brief Cesta právě otevřeného obrazu, rozřešená vůči cfg_dir.
 * @param unit Disk 0 nebo 1.
 * @return Řetězec platný do zavření obrazu, NULL = bez obrazu.
 */
const char *gide_drive_open_path(int unit);

/**
 * @brief Velikost otevřeného obrazu.
 * @param unit Disk 0 nebo 1.
 * @return Bajty, 0 = bez obrazu.
 */
uint64_t gide_drive_image_size(int unit);

/**
 * @brief Projde obsah otevřeného obrazu po úsecích od začátku do konce.
 * @param unit Disk 0 nebo 1.
 * @param cb   Volá se pro každý úsek (data platí jen během volání); nenulový návrat
 *             čtení zastaví.
 * @param user Předá se do @p cb.
 * @return 0 = celý obraz, -1 = bez obrazu, chyba čtení nebo zastaveno.
 */
int gide_drive_read_image(int unit, int (*cb)(const uint8_t *d, size_t n, void *user), void *user);

/**
 * @brief Zapisuje do souboru některý disk karty? (Pro mediafile_writer_find().)
 * @param id Identita souboru.
 * @return Anglický popis (statický řetězec), NULL = ne. Obraz jen pro čtení se nepočítá.
 */
const char *gide_file_writer(const st_FDC_FILEID *id);

#ifdef __cplusplus
}
#endif

#endif /* GIDE_H */
