/**
 * @file dbg_load_mzf.h
 * @brief Okno Debugger: File > Load MZF into RAM... (načtení MZF do paměti bez spuštění).
 *
 * Souborový dialog MZF (ui_file_dialog_display()) a načtení vybraného
 * souboru příkazem jádra DBGAPI_CMD_MEDIA_LOAD_MZF (týž příkaz jako MCP
 * media_load_mzf): hlavička a tělo se zapíšou do RAM na adresu fstrt
 * z hlavičky, registry CPU, mapování paměti ani periferie se nemění a
 * program se nespustí. Úspěch (jméno souboru, rozsah adres, velikost,
 * adresa spuštění) hlásí jen stavový řádek okna Debugger, celý text je
 * v jeho bublině; příčinu chyby ukáže modál s tlačítkem OK (a stavový
 * řádek "Not loaded: <soubor>").
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef DBG_LOAD_MZF_H
#define DBG_LOAD_MZF_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Otevře souborový dialog pro výběr MZF (položka File > Load MZF into RAM...).
 *
 * @post Dialog s klíčem "DbgLoadMzfFch" je otevřený (není-li otevřený jiný
 *       dialog IGFD); kreslí ho dbg_load_mzf_render().
 * @pre UI vlákno.
 */
void dbg_load_mzf_open_dialog(void);

/**
 * @brief Načte soubor MZF do RAM bez spuštění a připraví hlášku výsledku.
 *
 * Soubor nejdřív zkontroluje v UI (jde otevřít, hlavička 128 B, tělo
 * nejméně fsize): při chybě souboru se příkaz jádru nepošle, aby se
 * k hlášce okna nepřidalo okno zpráv jádra (baseui_error() v CMT hacku).
 * Pak odešle DBGAPI_CMD_MEDIA_LOAD_MZF do emu vlákna a čeká na výsledek
 * (limit vyzvednutí DBG_LOAD_MZF_TIMEOUT_MS; za běhu emulace emu vlákno
 * vyzvedá frontu na hranici snímku, v pauze hned). Úspěch: hláška
 * s jménem souboru, rozsahem 0xSSSS až 0xEEEE (fstrt a fstrt + fsize - 1),
 * velikostí a adresou spuštění fexec. Chyba podle out_result: -2 soubor
 * nejde otevřít nebo hlavička není platná, -3 tělo se nenačetlo, jinak
 * odmítnutí (záznam vstupů) nebo nevyzvednutí příkazu.
 *
 * @param path Cesta k souboru (UTF-8); NULL nebo prázdná = chyba bez
 *             odeslání příkazu.
 * @return true = soubor je v RAM; false = chyba (hláška ji popisuje).
 * @post Při chybě se modál s hláškou otevře v příštím volání
 *       dbg_load_mzf_render(); při úspěchu se modál neotevře (a dříve
 *       otevřený modál chyby se zavře). Krátký výsledek vrací
 *       dbg_load_mzf_status_text(), celou hlášku dbg_load_mzf_detail_text().
 * @pre UI vlákno; nesmí se volat z emu vlákna (čeká na něj).
 */
bool dbg_load_mzf_file(const char *path);

/**
 * @brief Nakreslí souborový dialog (je-li otevřený) a modál chyby načtení.
 *
 * Potvrzený dialog načte soubor (dbg_load_mzf_file()).
 *
 * @pre UI vlákno, uvnitř okna Debugger (dialog a modál se středí na něj),
 *      každý snímek na stejné úrovni zásobníku ID.
 */
void dbg_load_mzf_render(void);

/**
 * @brief Krátký výsledek posledního načtení pro stavový řádek okna Debugger.
 *
 * Úspěch: "Loaded <soubor>: 0xSSSS-0xEEEE, <velikost> B, exec 0xXXXX"
 * (stejná čísla jako hláška), chyba: "Not loaded: <soubor>" (příčinu
 * popisuje hláška). Text je přeložený a platí do dalšího načtení.
 *
 * @param[out] ok true = poslední načtení se povedlo; smí být NULL.
 * @return Text ukončený nulou; NULL = v tomto běhu se ještě nic nenačítalo.
 * @pre UI vlákno.
 */
const char *dbg_load_mzf_status_text(bool *ok);

/**
 * @brief Celá hláška posledního načtení pro bublinu stavového řádku okna Debugger.
 *
 * Úspěch: "<soubor> was loaded into RAM: 0xSSSS to 0xEEEE (<n> bytes),
 * start address 0xXXXX. The program was not started."; chyba: týž text
 * jako modál chyby. Text je přeložený a platí do dalšího načtení.
 *
 * @return Text ukončený nulou; NULL = v tomto běhu se ještě nic nenačítalo.
 * @pre UI vlákno.
 */
const char *dbg_load_mzf_detail_text(void);

#ifdef MZTEST_HEADLESS
/**
 * @brief Jen testy: text hlášky posledního načtení ("" = žádné).
 * @return Text ukončený nulou; platí do dalšího načtení.
 */
const char *dbg_load_mzf_test_result_text(void);

/**
 * @brief Jen testy: je modál chyby otevřený (nebo čeká na otevření)?
 * @return true = ano.
 */
bool dbg_load_mzf_test_result_open(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* DBG_LOAD_MZF_H */
