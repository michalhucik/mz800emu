/**
 * @file qdisk_request.h
 * @brief Zásahy GUI do Quick Disku přes emu vlákno (device_request.h).
 *
 * Menu Quick Disk, file chooser mountu a popup přepnutí úložiště volají
 * tyto funkce místo přímých qdisk_close() / qdisk_open(), mountu
 * a zápisů do `g_qdisk`. Každá funkce jen zařadí zásah; provede ho emu
 * vlákno v device_request_poll() (při aktivním replay ho odmítne).
 *
 * Funkce `qdisk_request_*`: libovolné vlákno (typicky UI), nečekají na
 * provedení, vrací pořadové číslo zásahu (device_request_submit()),
 * 0 = nezařazeno. Výjimkou jsou qdisk_apply_connection()
 * a qdisk_switch_to_mz1f11_no_open(), které změnu provedou hned a volají
 * se jen z emu vlákna.
 */

#ifndef QDISK_REQUEST_H
#define QDISK_REQUEST_H

#include <stdbool.h>
#include <stdint.h>

#include "qdisk.h"  /* en_QDISK_NEW_IMAGE */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Způsob připojení Quick Disku (volby menu Quick Disk).
 */
typedef enum en_QDISK_REQ_CONNECTION {
    QDISK_REQ_DISCONNECTED = 0,  /**< Not Connected: zavřít a odpojit. */
    QDISK_REQ_MZ1F11,            /**< MZ-1F11 s obrazem .MZQ (typ IMAGE). */
    QDISK_REQ_VIRTUAL,           /**< Virtuální QD nad adresářem (typ VIRTUAL). */
    QDISK_REQ_UNICARD,           /**< Zavaděč Unicard (typ UNICARD, jen s připojeným Unicardem, jehož firmware zavádí přes QD: unicard_qd_loader_available()). */
} en_QDISK_REQ_CONNECTION;

/**
 * @brief Zařadí změnu způsobu připojení (stejná posloupnost jako dřív menu).
 * @param conn Způsob připojení (jiná hodnota = nezařadí se).
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 */
uint32_t qdisk_request_set_connection(en_QDISK_REQ_CONNECTION conn);

/**
 * @brief Jde způsob připojení teď provést?
 *
 * Kontrola bez vedlejších účinků, kterou zásah volá dřív, než cokoliv uloží
 * nebo zahodí (qdisk_save_before_release()): UNICARD potřebuje připojený
 * Unicard se zavaděčem QD (unicard_qd_loader_available()), ostatní platné
 * hodnoty projdou vždy. Táž kontrola je na začátku qdisk_apply_connection().
 *
 * @param conn Způsob připojení.
 * @return 0 = jde; -1 = neplatná hodnota, nebo UNICARD bez připojeného Unicardu.
 * @pre Jako qdisk_apply_connection().
 */
int qdisk_connection_check(en_QDISK_REQ_CONNECTION conn);

/**
 * @brief Provede změnu způsobu připojení hned (posloupnost volby v menu).
 *
 * Tělo zásahu qdisk_request_set_connection(); sdílí ho i MCP
 * `media_insert` se slotem `qd`, které běží v emu vlákně. MZ-1F11
 * a VIRTUAL odpojí zavaděč Unicard; MZ-1F11 a UNICARD po přepnutí
 * otevřou obraz z INI (qdisk_open()). Kroky přepnutí na MZ-1F11 před
 * otevřením obrazu jsou v qdisk_switch_to_mz1f11_no_open().
 *
 * @param conn Způsob připojení.
 * @return 0 = provedeno; -1 = neplatná hodnota, nebo UNICARD bez
 *         připojeného Unicardu (pak beze změny; qdisk_connection_check()).
 * @pre Emu vlákno (nebo zastavená emulace) a zámek device_state_lock(),
 *      pokud UI vlákno může současně číst stav mechaniky.
 * @post Při 0 platí `g_qdisk.connected` a `g_qdisk.type` podle @p conn
 *       (DISCONNECTED: jen odpojeno).
 */
int qdisk_apply_connection(en_QDISK_REQ_CONNECTION conn);

/**
 * @brief Přepne mechaniku na MZ-1F11 (typ IMAGE) bez otevření obrazu.
 *
 * Kroky volby MZ-1F11 v menu kromě závěrečného qdisk_open(): zavře
 * médium, připojí mechaniku, odpojí zavaděč Unicard a nastaví typ IMAGE
 * (typ mechaniky se tím změní i v INI). Obraz z nastavení se neotevírá,
 * cesta `mz1f11_std_filepath` v INI zůstane beze změny. Jediné místo
 * s těmito kroky: volá ho qdisk_apply_connection(QDISK_REQ_MZ1F11)
 * (pak otevře obraz z INI) i qdisk_mount_image_keep_cfg() (pak otevře
 * vlastní obraz).
 *
 * @pre Jako qdisk_apply_connection(): emu vlákno (nebo zastavená emulace)
 *      a zámek device_state_lock(), pokud UI vlákno může současně číst
 *      stav mechaniky.
 * @post `g_qdisk.connected` platí, `g_qdisk.type` je IMAGE, žádný obraz
 *       není otevřený, zavaděč Unicard je odpojený.
 */
void qdisk_switch_to_mz1f11_no_open(void);

/**
 * @brief Zařadí mount image nebo adresáře (qdisk_mount_path()).
 * @param path   Cesta (zkopíruje se; NULL nebo "" = nezařadí se).
 * @param is_dir 0 = soubor image, jinak adresář virtuálního QD.
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument,
 *         nebo cesta delší než DEVICE_REQUEST_STR_MAX - 1 bajtů:
 *         neořezává se).
 */
uint32_t qdisk_request_mount(const char *path, int is_dir);

/**
 * @brief Zařadí vytvoření nenaformátovaného obrazu .MZQ (QDISK_NEW_MZQ_BLANK).
 *
 * Soubor se přepíše; běží v emu vlákně, protože může jít o právě
 * nasazený obraz.
 *
 * @param path Cesta (zkopíruje se; NULL nebo "" = nezařadí se).
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument,
 *         nebo cesta delší než DEVICE_REQUEST_STR_MAX - 1 bajtů:
 *         neořezává se).
 */
uint32_t qdisk_request_create_image(const char *path);

/**
 * @brief Zařadí vytvoření nového obrazu daného druhu (qdisk_create_image_kind()).
 *
 * Soubor se přepíše; běží v emu vlákně, protože může jít o právě
 * nasazený obraz.
 *
 * @param path Cesta (zkopíruje se; NULL nebo "" = nezařadí se).
 * @param kind Druh obrazu (MZQ nebo QDF, prázdný nebo naformátovaný).
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument
 *         nebo druh, nebo cesta delší než DEVICE_REQUEST_STR_MAX - 1 bajtů:
 *         neořezává se).
 */
uint32_t qdisk_request_create_image_kind(const char *path, en_QDISK_NEW_IMAGE kind);

/**
 * @brief Zařadí uložení kopie obrazu mechaniky do souboru MZQ nebo QDF (qdisk_save_image_as()).
 *
 * V emu vlákně se kopie zapíše; chybu a převod, který něco nezachoval (u obrazu
 * vloženého z QDF do MZQ vždy: mezery stopy, případně vadné a vynechané bloky
 * a data mimo bloky), ohlásí uživateli okno se zprávou. Vložený obraz se nemění.
 *
 * @param path Cesta k novému souboru (zkopíruje se; NULL nebo "" = nezařadí se).
 * @param format QD_FORMAT_MZQ nebo QD_FORMAT_QDF.
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument,
 *         formát nebo cesta delší než DEVICE_REQUEST_STR_MAX - 1 bajtů).
 *         Výsledek zásahu (rc) je en_QDISK_SAVE_AS.
 */
uint32_t qdisk_request_save_as(const char *path, en_QD_FORMAT format);

/**
 * @brief Zařadí odpojení média (qdisk_umount()).
 *
 * Médium se zavře. Cesta v INI se smaže u mechaniky MZ-1F11 (typ IMAGE,
 * `mz1f11_std_filepath`) a u virtuálního QD (adresář); u zavaděče Unicard
 * (typ UNICARD) cesta MZ-1F11 zůstane, aby se obraz po přepnutí na
 * MZ-1F11 znovu otevřel.
 *
 * @return Pořadové číslo zásahu (od 1).
 */
uint32_t qdisk_request_umount(void);

/**
 * @brief Zařadí změnu ochrany proti zápisu (qdisk_set_write_protected()).
 * @param value 0 = zápis povolen, jinak chráněno.
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 */
uint32_t qdisk_request_set_write_protected(int value);

/**
 * @brief Zařadí zápis paměťového obrazu do souboru (qdisk_sync_drive()).
 * @return Pořadové číslo zásahu (od 1).
 */
uint32_t qdisk_request_sync(void);

/**
 * @brief Zařadí přepnutí režimu úložiště (qdisk_apply_storage_mode_switch()).
 * @param mode       "cached", "direct" nebo "discard" (jiná hodnota = nezařadí se).
 * @param save_first true = nejdřív zapsat paměťový obraz do souboru
 *                   (qdisk_drive_force_save_to_file(), popup "Save and switch").
 *                   Když se kopie se změnami neuloží (chyba, soubor zapisuje
 *                   jiné médium, E26 N15), režim se nepřepne a kopie zůstane;
 *                   výsledek zásahu je -1.
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 */
uint32_t qdisk_request_set_storage_mode(const char *mode, bool save_first);

#ifdef __cplusplus
}
#endif

#endif /* QDISK_REQUEST_H */
