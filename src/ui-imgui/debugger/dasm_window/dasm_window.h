/**
 * @file dasm_window.h
 * @brief Okno Disassembler: statický výpis zadaného rozsahu adres a jeho export do zdrojového textu.
 *
 * Uživatel zadá rozsah From a To, stiskne Disassemble a dostane výpis
 * jen pro čtení (adresa, bajty, návěští, instrukce) s automatickými
 * návěštími, volitelně se jmény z databáze symbolů a s rozlišením kódu
 * a dat podle Memory Heatmap. Výpis jde uložit (Save..., dialekty pasmo,
 * sjasmplus, sdcc-asz80) nebo zkopírovat do schránky. Okno je jediné
 * (`###dasm_window`); není to živý pohled disassembly okna Debugger.
 *
 * Stav okna je v dasm_window.cpp; poloha a velikost se ukládají do
 * souboru rozvržení ImGui pod stálým ID, volby do sekce [DASM_WINDOW]
 * konfigurace.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef DASM_WINDOW_H
#define DASM_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Vykreslí okno Disassembler, je-li otevřené (g_gui->showDisassemblerWindow).
 *
 * Volá se každý snímek z hlavního okna; zavřené okno nic nekreslí. Výpis
 * vzniká jen na vyžádání uživatele (Disassemble, F5, Refresh, Focus to
 * target); paměť se pak čte z UI vlákna přes aktuální mapování CPU.
 *
 * @pre UI vlákno, mezi ImGui::NewFrame() a ImGui::Render(); g_gui != NULL.
 */
void dasm_window_render(void);

/**
 * @brief Registruje klíče sekce [DASM_WINDOW] konfigurace.
 *
 * Klíče: range_from, range_to, use_symdb, use_cdl, save_dialect,
 * save_include_org, save_include_bytes, save_uppercase, save_path. Volá se
 * z debugger_init() po založení modulu.
 *
 * @param cmod_void Modul konfigurace (st_CFGMODULE *, předaný jako void *, aby hlavička
 *                  nemusela vkládat cfgfile); NULL = nic.
 * @post Před zápisem INI se stav okna zkopíruje do klíčů (obsluha uložení modulu).
 */
void dasm_window_register_persistence(void *cmod_void);

/**
 * @brief Uplatní hodnoty načtené z konfigurace ve stavu okna (rozsah, štítky, volby uložení, cesta).
 *
 * Volá se po cfgmodule_propagate() v debugger_init(). Výpis nevytváří.
 */
void dasm_window_apply_persisted(void);

/**
 * @brief [test] Funkce čtení paměti pro výpis.
 * @param addr      Adresa.
 * @param user_data Nepoužito (NULL).
 * @return Bajt.
 */
typedef uint8_t (*dasm_window_read_fn)(uint16_t addr, void *user_data);

/** @brief [test] Náhradní čtení paměti místo aktuálního mapování CPU; NULL = paměť CPU. */
void dasm_window_test_set_reader(dasm_window_read_fn fn);
/** @brief [test] Zapíše do polí From a To (jako by je napsal uživatel); výpis nemění. */
void dasm_window_test_set_range(uint16_t from, uint16_t to);
/** @brief [test] Nastaví štítky Symbols a Heatmap data (jako klik); výpis nemění. */
void dasm_window_test_set_sources(bool use_symdb, bool use_cdl);
/** @brief [test] Totéž co Disassemble. @return true = výpis vznikl (false při From > To). */
bool dasm_window_test_run(void);
/** @brief [test] Totéž co Copy (vypsaný výpis do schránky ImGui). */
void dasm_window_test_copy(void);
/** @brief [test] Vrátí okno do výchozího stavu: bez výpisu, rozsah 0x0000 až 0x00FF, štítky vypnuté, bez hlášení. */
void dasm_window_test_reset(void);
/** @brief [test] Zapíše cestu do pole File modálu uložení. */
void dasm_window_test_set_save_path(const char *path);
/** @brief [test] Současná cesta pole File. @return Ukazatel do stavu okna (platí do další změny). */
const char *dasm_window_test_save_path(void);
/** @brief [test] Zvolí dialekt exportu (0 = pasmo, 1 = sjasmplus, 2 = sdcc-asz80; jiná hodnota = beze změny). */
void dasm_window_test_set_dialect(int dialect);
/** @brief [test] Byl v posledním snímku vidět pruh upozornění? */
bool dasm_window_test_notice_shown(void);
/** @brief [test] Byl v posledním snímku otevřený modál uložení? */
bool dasm_window_test_save_open(void);
/**
 * @brief [test] Výsledek poslední akce ve stavovém řádku.
 * @param[out] tone en_UI_STATUS výsledku; smí být NULL.
 * @return Text; prázdný = stavový řádek ukazuje počty.
 */
const char *dasm_window_test_status(int *tone);
/** @brief [test] Počet řádků vypsaného výpisu. @return -1 = nic vypsáno. */
int dasm_window_test_rows(void);

#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* DASM_WINDOW_H */
