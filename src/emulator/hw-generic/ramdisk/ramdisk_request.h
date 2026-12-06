/**
 * @file ramdisk_request.h
 * @brief Zásahy GUI do RAM disků (MZ-1R18, Pezik) přes emu vlákno.
 *
 * Menu Memory Disk, file chooser souboru MZ-1R18 a okno Pezik Settings
 * dřív volaly ramdisk_std_init(), ramdisk_pezik_connect() a odpojení přímo
 * z UI vlákna; ty uvolňují a realokují paměť disku, kterou emu vlákno
 * právě čte přes porty. Tyto funkce zásah jen zařadí (device_request.h);
 * provede ho emu vlákno v device_request_poll() (při aktivním replay ho
 * odmítne).
 *
 * Všechny funkce: libovolné vlákno (typicky UI), nečekají na provedení,
 * vrací pořadové číslo zásahu (device_request_submit()), 0 = nezařazeno.
 */

#ifndef RAMDISK_REQUEST_H
#define RAMDISK_REQUEST_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Hodnota typu nebo velikosti "beze změny" pro ramdisk_request_std_set(). */
#define RAMDISK_REQUEST_KEEP (-1)

/**
 * @brief Zařadí odpojení všech RAM disků uživatele (RAMDISK_DISCONNECT_ALL()).
 *
 * Odpojí uživatelské médium MZ-1R18 a oba Peziky (výsledek zásahu rc 0).
 * Overlay karty Unicard (obraz RAM disku karty) patří kartě a zůstane
 * aktivní, dokud ho karta neodpojí (ramdisk.h st_RAMDISKSTD, E23).
 * @return Pořadové číslo zásahu (od 1).
 */
uint32_t ramdisk_request_disconnect_all(void);

/**
 * @brief Zařadí připojení nebo novou konfiguraci MZ-1R18 (ramdisk_std_init()).
 *
 * Typ, velikost i cesta, které se nemění, se při provedení vezmou
 * z nastavení uživatele (ramdisk_std_user_config(), `g_ramdisk.std.filepath`),
 * nikdy z overlay karty Unicard. Mění se jen uživatelské médium; overlay
 * karty zůstane aktivní, dokud ho karta neodpojí (E23). Výsledek zásahu
 * rc -1: připojení odmítnuto kvůli Peziku 0E8h.
 *
 * @param type           RAMDISK_TYPE_STD, RAMDISK_TYPE_SRAM, nebo RAMDISK_REQUEST_KEEP;
 *                       RAMDISK_TYPE_ROM jen na stroji bez ROM disku (MZ-700,
 *                       MZ-1500; na MZ-800 ho nahradil ROM Disk, plán R1).
 * @param size           en_RAMDISK_BANKMASK, nebo RAMDISK_REQUEST_KEEP.
 * @param path           Soubor disku (zkopíruje se), NULL = beze změny.
 * @param disconnect_all true = nejdřív odpojit všechny RAM disky (volba
 *                       "MZ-1R18 Compatible").
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument,
 *         nebo cesta delší než DEVICE_REQUEST_STR_MAX - 1 bajtů:
 *         neořezává se).
 */
uint32_t ramdisk_request_std_set(int type, int size, const char *path, bool disconnect_all);

/**
 * @brief Zařadí odpojení všech RAM disků a připojení Pezika (volba menu).
 *
 * Pezik 0E8h při provedení nejdřív uvolní porty overlay karty: overlay
 * se uloží ještě před předčtením zálohy Peziku (ramdisk_std_presave_external(),
 * E28 N22: obraz karty a záloha mohou být týž soubor) a odpojí se až potom;
 * když overlay nejde uložit, nezmění se nic a výsledek zásahu je -1 (E23b B4).
 * @param pezik_type RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68 (jiná hodnota =
 *                   nezařadí se).
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 */
uint32_t ramdisk_request_pezik_connect(int pezik_type);

/**
 * @brief Zařadí konfiguraci Pezika z okna Pezik Settings (ramdisk_pezik_init()).
 *
 * @param pezik_type      RAMDISK_PEZIK_E8 nebo RAMDISK_PEZIK_68.
 * @param connect         0 = odpojit, jinak připojit.
 * @param portmask        Maska portů.
 * @param backuped        PEZIK_BACKUPED_YES / PEZIK_BACKUPED_NO.
 * @param path            Záložní soubor (zkopíruje se, NULL = "").
 * @param disconnect_std  true = před připojením odpojit MZ-1R18 (Pezik E8
 *                        sdílí porty 0E8h-0EFh), jen když je MZ-1R18
 *                        při provedení připojený. false a připojené
 *                        MZ-1R18 = Pezik 0E8h se nepřipojí, nezmění se nic
 *                        (ani overlay karty, ani nastavení Peziku) a výsledek
 *                        je -1 (E23c C1). Jinak overlay karty porty uvolní
 *                        (uloží se před předčtením zálohy, odpojí potom,
 *                        E28 N22); když ho nejde uložit, nezmění se nic
 *                        a výsledek je -1.
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument,
 *         nebo cesta delší než DEVICE_REQUEST_STR_MAX - 1 bajtů:
 *         neořezává se).
 */
uint32_t ramdisk_request_pezik_init(int pezik_type, int connect, int portmask, int backuped,
                                    const char *path, bool disconnect_std);

#ifdef __cplusplus
}
#endif

#endif /* RAMDISK_REQUEST_H */
