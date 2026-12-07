/**
 * @file romdisk_request.h
 * @brief Zásahy GUI do ROM disku přes emu vlákno (device_request.h).
 *
 * Menu ROM Disk a výběr souboru mění stav zařízení, které emu vlákno právě
 * čte přes porty (obraz, ukazatel). Tyto funkce zásah jen zařadí; provede ho
 * emu vlákno v device_request_poll(). Za záznamu i přehrání vstupů ho
 * odmítne (DEVICE_REQ_REJECTED_REPLAY), jako u ostatních zařízení.
 *
 * Všechny funkce: libovolné vlákno (typicky UI), nečekají na provedení,
 * vrací pořadové číslo zásahu (device_request_submit()), 0 = nezařazeno.
 */

#ifndef ROMDISK_REQUEST_H
#define ROMDISK_REQUEST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Zařadí změnu stavu ROM disku (romdisk_set_state()).
 * @param state en_ROMDISK_STATE.
 * @return Pořadové číslo zásahu; 0 = neplatný stav.
 */
uint32_t romdisk_request_set_state(int state);

/**
 * @brief Zařadí změnu báze portů (romdisk_set_base()).
 *
 * Výsledek zásahu rc -2: ve stavu Connected obraz s naším zavaděčem nejde
 * pro novou bázi znovu sestavit (soubor chybí nebo nejde převést; hlášení
 * ukáže romdisk_set_base()), zařízení zůstane beze změny.
 * @param base ROMDISK_BASE_F8 nebo ROMDISK_BASE_A8.
 * @return Pořadové číslo zásahu; 0 = neplatná báze.
 */
uint32_t romdisk_request_set_base(unsigned base);

/**
 * @brief Zařadí zapnutí nebo vypnutí převodu MZF s naším zavaděčem (romdisk_set_mzf_loader(), plán R4).
 *
 * Výsledek zásahu rc -1: soubor s novou volbou nejde použít (hlášení ukáže
 * romdisk_set_file(), Connected se odpojí).
 * @param on 1 = zapnout, 0 = vypnout.
 * @return Pořadové číslo zásahu.
 */
uint32_t romdisk_request_set_mzf_loader(int on);

/**
 * @brief Zařadí volbu souboru obrazu (romdisk_set_file()) a volitelně připojení.
 *
 * Výsledek zásahu rc -1: soubor nejde použít (cesta se i tak uloží, obraz
 * je prázdný, Connected se odpojí; hlášení ukáže romdisk_set_file()); rc -2:
 * soubor se načetl, ale připojení ho při novém načtení už nepřijalo
 * (romdisk_set_state()).
 * @param path Cesta v UTF-8 (zkopíruje se).
 * @param connect 1 = po načtení přepnout do stavu Connected (jen se souborem,
 *        který jde použít), 0 = stav beze změny.
 * @return Pořadové číslo zásahu; 0 = cesta NULL nebo delší než
 *         DEVICE_REQUEST_STR_MAX - 1 bajtů (neořezává se).
 */
uint32_t romdisk_request_set_file(const char *path, int connect);

#ifdef __cplusplus
}
#endif

#endif /* ROMDISK_REQUEST_H */
