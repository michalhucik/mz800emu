/**
 * @file mzarch_request.h
 * @brief Zásahy GUI do přepínačů stroje přes emu vlákno (device_request.h).
 *
 * Zadní DIP přepínač SW1 (Mode 700 Compat.) a HW experiment Allow PSG1
 * dřív měnilo menu Devices přímo z UI vlákna: mzarch_mode_sw_set() mění
 * stav, který čte GDG při každém přístupu, mz800_mz800_hwcompat_allow_psg1()
 * inicializuje druhý PSG, do kterého emu vlákno zapisuje. Tyto funkce
 * zásah jen zařadí; provede ho emu vlákno v device_request_poll() (při
 * aktivním replay ho odmítne, záznam by změnu nezopakoval).
 *
 * Všechny funkce: libovolné vlákno (typicky UI), nečekají na provedení,
 * vrací pořadové číslo zásahu (device_request_submit()), 0 = nezařazeno.
 */

#ifndef MZARCH_REQUEST_H
#define MZARCH_REQUEST_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Zařadí přepnutí SW1 (mzarch_mode_sw_set()).
 * @param mode en_MZ800_MODE_SW (MZ800_MODE_SW_MZ700 nebo MZ800_MODE_SW_MZ800;
 *        jiná hodnota = nezařadí se).
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (neplatný argument).
 * @note V buildu MZ-700 je provedení no-op (přepínač neexistuje).
 */
uint32_t mzarch_request_mode_sw_set(int mode);

#if MZARCH == 800
/**
 * @brief Zařadí zapnutí nebo vypnutí druhého PSG
 *        (mz800_mz800_hwcompat_allow_psg1()).
 * @param allow true = PSG1 povolit (stereo).
 * @return Pořadové číslo zásahu (od 1).
 */
uint32_t mzarch_request_allow_psg1(bool allow);

/**
 * @brief Zařadí osazení nebo odpojení rozšíření VRAM MZ-1R25
 *        (mz800_memory_set_exvram()) a překreslení obrazu.
 * @param installed true = osazeno (32 KB VRAM), false = jen 16 KB.
 * @return Pořadové číslo zásahu (od 1).
 */
uint32_t mzarch_request_exvram(bool installed);
#endif

/**
 * @brief Zařadí reset a spuštění programu MZF (mzarch_main_reset_and_run_mzf()).
 *
 * Totéž co volba `--run-mzf` při startu; zařízení v BC určuje nastavení
 * `[CMT] run_mzf_device`. Emu vlákno soubor ověří ještě před resetem (celá
 * hlavička a tělo podle její délky): při chybě ukáže zprávu a program
 * v emulátoru běží dál. Pozastavená emulace zůstane pozastavená.
 *
 * @param path Soubor MZF (UTF-8, zkopíruje se).
 * @return Pořadové číslo zásahu (od 1); 0 = nezařazeno (prázdná nebo příliš dlouhá cesta).
 */
uint32_t mzarch_request_run_mzf(const char *path);

/**
 * @brief Reset vyžádaný uživatelem v GUI (F12, menu Reset, F11 pod
 *        debuggerem Windows).
 *
 * Zaznamená akci uživatele "reset" (dbgapi_note_user_action(), jen build
 * s debuggerem; last_user_action) a zavolá
 * mzarch_platform_fn_reset_request(). Reset přes MCP a frontu dbgapi
 * tudy nejde, eviduje ho fronta sama.
 *
 * @note Volá UI vlákno.
 */
void mzarch_request_user_reset(void);

#ifdef __cplusplus
}
#endif

#endif /* MZARCH_REQUEST_H */
