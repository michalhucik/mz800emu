/**
 * @file unicard_request.h
 * @brief Zásahy GUI do Unicardu přes emu vlákno (device_request.h).
 *
 * Menu Unicard, výběr SD root a dialogy reinicializace runtime (nesoulad
 * runtime s firmware, volba verze manageru) dřív volaly
 * unicard_set_connected(), unicard_set_fw(), reinicializaci a další přímo
 * z UI vlákna; odpojení zavírá soubory a adresáře, se kterými emulovaný
 * Unicard právě pracuje, reinicializace přepisuje a maže soubory
 * v `{SD}/unicard/`. Tyto funkce zásah jen zařadí; provede ho emu vlákno
 * v device_request_poll() (při aktivním replay ho odmítne).
 *
 * Výsledek reinicializace ohlásí UI podle názvu zásahu
 * (UNICARD_REQUEST_NAME_*) a návratu `rc` (0 = úspěch).
 *
 * Připojení, odpojení, změna firmwaru a SD root, které by uvolnily médium
 * se změnami, jež nejde uložit (unicard_take_refused_unsaved()), skončí
 * `rc` -1 s odmítnutím kvůli neuloženým změnám
 * (device_request_refuse_unsaved(), dialog "Disconnect without saving" u
 * odpojení, jinak "Change without saving");
 * zásah zařazený znovu se souhlasem (device_request_submit_discard())
 * změny zahodí a proběhne (rc-save2 F3).
 *
 * Všechny funkce: libovolné vlákno (typicky UI), nečekají na provedení,
 * vrací pořadové číslo zásahu (device_request_submit()), 0 = nezařazeno.
 */

#ifndef UNICARD_REQUEST_H
#define UNICARD_REQUEST_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Název zásahu: reinicializace pro zvolený firmware a připojení (dialog nesouladu). */
#define UNICARD_REQUEST_NAME_REINIT_CONNECT "unicard_reinit_connect"
/** @brief Název zásahu: reinicializace runtime zvoleného firmwaru (dialog volby, unicard_request_reinit_fw()). */
#define UNICARD_REQUEST_NAME_REINIT_FW "unicard_reinit_fw"
/** @brief Název zásahu: reinicializace bez dialogu (stroj s jediným firmwarem: výchozí firmware stroje). */
#define UNICARD_REQUEST_NAME_REINIT_DEFAULT "unicard_reinit_default"

/**
 * @brief Zařadí připojení nebo odpojení (unicard_set_connected()).
 * @param connected 0 = odpojit, jinak připojit (s kontrolou runtime podle
 *                  nastavení; nesoulad otevře dialog).
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 */
uint32_t unicard_request_set_connected(int connected);

/**
 * @brief Zařadí připojení bez kontroly runtime (dialog nesouladu, Continue).
 *
 * unicard_bypass_runtime_check_once() a unicard_set_connected().
 * @return Pořadové číslo zásahu (od 1).
 */
uint32_t unicard_request_connect_bypass_check(void);

/**
 * @brief Zařadí změnu simulovaného firmware (unicard_set_fw()).
 * @param fw_id Identifikátor z registru (unicard_fw.h); neznámý = nezařadí se.
 *              Firmware, který na stroji neexistuje, emu vlákno odmítne
 *              (unicard_set_fw() ho ignoruje).
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 */
uint32_t unicard_request_set_fw(const char *fw_id);

/**
 * @brief Zařadí změnu režimu jen pro čtení SD (unicard_set_readonly()).
 * @param readonly 0 = zápis povolen, jinak jen čtení.
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 */
uint32_t unicard_request_set_readonly(int readonly);

/**
 * @brief Zařadí volbu spravovaného FDC (unicard_set_managed_fdc()).
 * @param managed_fdc en_UNICARD_MANAGED_FDC (jiná hodnota = nezařadí se).
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 */
uint32_t unicard_request_set_managed_fdc(int managed_fdc);

/**
 * @brief Zařadí volbu kontroly runtime při připojení
 *        (unicard_set_runtime_check_on_connect(), zapíše i INI).
 * @param enabled 0 = bez kontroly, jinak kontrolovat.
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 */
uint32_t unicard_request_set_runtime_check(int enabled);

/**
 * @brief Zařadí volbu automatické výměny obrazu Quick Disku karty
 *        (unicard_set_qd_auto_change(), do INI při ukončení).
 *
 * Mění chování stroje: za záznamu nebo přehrání vstupů emu vlákno zásah
 * odmítne (DEVICE_REQ_REJECTED_REPLAY, device_request.h).
 * @param enabled 0 = bez výměny, jinak jako karta.
 * @return Pořadové číslo zásahu (od 1).
 */
uint32_t unicard_request_set_qd_auto_change(int enabled);

/**
 * @brief Zařadí volbu skrývání prázdné mechaniky A před IPL
 *        (unicard_set_fdc_hide_empty(), do INI hned).
 *
 * Zavádění kartou dřív nastavovala volba boot_srom; od plánu R1 ho volí
 * ROM Disk ve stavu Unicard (romdisk_request.h). Uplatní se při příštím
 * resetu MZ. Mění chování stroje: za záznamu nebo přehrání vstupů emu
 * vlákno zásah odmítne (DEVICE_REQ_REJECTED_REPLAY, device_request.h).
 * @param enabled 0 = karta na řadič FDC nesahá (výchozí), jinak jako karta.
 * @return Pořadové číslo zásahu (od 1).
 */
uint32_t unicard_request_set_fdc_hide_empty(int enabled);

/**
 * @brief Zařadí zapojení nebo vytažení síťového kabelu karty
 *        (unicard_set_net_cable(), do INI při ukončení).
 *
 * Za záznamu vstupů se zásah provede (device_request_submit_while_recording()):
 * modul vidí změnu jako fakt LINK a ten se zapíše do záznamu jako událost
 * `unicard_net`. Při přehrávání vstupů emu vlákno zásah odmítne
 * (DEVICE_REQ_REJECTED_REPLAY, device_request.h).
 * @param cable 0 = vytažený, jinak zapojený.
 * @return Pořadové číslo zásahu (od 1).
 */
uint32_t unicard_request_set_net_cable(int cable);

/**
 * @brief Zařadí změnu jednoho klíče pravidel sítě (unicard_set_net_rule()).
 *
 * Volající (GUI) hodnotu ověří předem (unicard_net_policy_check_key());
 * emu vlákno ji ověří znovu a neplatnou odmítne (zásah vrátí -1, nic se
 * nezmění). Za záznamu vstupů se zásah provede (zákazy vidí modul jako
 * fakta, která záznam zapíše), při přehrávání se odmítne
 * (DEVICE_REQ_REJECTED_REPLAY).
 * @param key `net_profile`, `net_allow` nebo `net_deny` (jiný = nezařadí se, vrátí 0).
 * @param value Nová hodnota (zkopíruje se; nejvýš DEVICE_REQUEST_STR_MAX - 1 bajtů, delší se nezařadí).
 * @return Pořadové číslo zásahu (od 1), 0 = nezařazeno.
 */
uint32_t unicard_request_set_net_rule(const char *key, const char *value);

/**
 * @brief Zařadí změnu SD root adresáře (unicard_apply_sd_root()).
 * @param path Adresář (zkopíruje se; NULL nebo "" = nezařadí se).
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument,
 *         nebo cesta delší než DEVICE_REQUEST_STR_MAX - 1 bajtů:
 *         neořezává se).
 */
uint32_t unicard_request_set_sd_root(const char *path);

/**
 * @brief Zařadí reinicializaci runtime v `{SD}/unicard/`.
 *
 * @param name UNICARD_REQUEST_NAME_REINIT_DEFAULT (výchozí firmware stroje)
 *             nebo UNICARD_REQUEST_NAME_REINIT_CONNECT (zvolený firmware
 *             a po úspěchu připojení). Jiný řetězec = nezařadí se.
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 */
uint32_t unicard_request_reinit(const char *name);

/**
 * @brief Zařadí reinicializaci runtime v `{SD}/unicard/` pro daný firmware.
 *
 * Volba nezávisí na právě emulovaném firmwaru (dialog volby verze
 * manageru). Výsledek nese název UNICARD_REQUEST_NAME_REINIT_FW.
 * @param fw_id Identifikátor z registru; neznámý = nezařadí se.
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 */
uint32_t unicard_request_reinit_fw(const char *fw_id);

#ifdef __cplusplus
}
#endif

#endif /* UNICARD_REQUEST_H */
