/**
 * @file   mzfatal.h
 * @brief  Neinteraktivní režim chyb: assert, abort() a pád procesu bez dialogu.
 *
 * Test nebo emulátor spuštěný skriptem nesmí po chybě zůstat viset na
 * dialogu, který musí odkliknout člověk. Po mzfatal_enable() se neúspěšný
 * assert, abort() i pád procesu zapíší jedním řádkem na stderr (a do
 * souboru, je-li zadán) a proces sám skončí vyhrazeným návratovým kódem.
 * Bez zapnutí se chování procesu nemění.
 *
 * Tvar záznamu (jeden řádek, hned zapsaný):
 * @code
 * MZFATAL kind=assert program=<tag> pid=<n> file=<f> line=<n> expr=<text>
 * MZFATAL kind=abort program=<tag> pid=<n>
 * MZFATAL kind=crash program=<tag> pid=<n> code=0x<hex> addr=0x<hex>
 * MZFATAL kind=message program=<tag> pid=<n> level=<error|warning|info> text=<text>
 * @endcode
 * Znaky konce řádku v textu jsou nahrazené dvojicí znaků "\n".
 *
 * Modul je čisté C bez závislosti na ImGui, SDL a GLib. Zápis záznamu
 * nealokuje paměť, nebere zámky a nepoužívá stdio (smí běžet v obsluze
 * signálu i výjimky).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 */

#ifndef MZFATAL_H
#define MZFATAL_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Návratový kód procesu po neúspěšném assertu hlášeném přes mzfatal_report(). */
#define MZFATAL_EXIT_ASSERT 70
/** @brief Návratový kód procesu po abort() (i po assertu CRT, který abort() volá). */
#define MZFATAL_EXIT_ABORT 71
/** @brief Návratový kód procesu po pádu (neošetřená výjimka, SIGSEGV, SIGFPE, SIGILL, SIGBUS). */
#define MZFATAL_EXIT_CRASH 72

/**
 * @brief Zapne neinteraktivní režim chyb pro tento proces.
 *
 * Windows: asserty CRT jdou na stderr (_set_error_mode), systém neukazuje
 * okna o pádu (SetErrorMode), abort() nevolá hlášení chyb
 * (_set_abort_behavior; jen UCRT a MSVC, msvcrt.dll funkci nemá), SIGABRT a neošetřená výjimka
 * (SetUnhandledExceptionFilter) zapíší záznam a ukončí proces.
 * Jinde: obsluha SIGABRT, SIGSEGV, SIGFPE, SIGILL a SIGBUS.
 *
 * @param program_tag Jméno programu do záznamu (zkopíruje se, nejvýš 63 znaků);
 *                    NULL = "?". Při opakovaném volání platí poslední ne-NULL.
 * @param log_path    Soubor, do kterého se záznamy připisují (na konec);
 *                    NULL = jen stderr. Soubor se otevře hned; při opakovaném
 *                    volání se otevře jen tehdy, pokud ještě žádný otevřený není.
 * @post mzfatal_is_enabled() vrací true. Nejde-li soubor otevřít, režim se
 *       přesto zapne (záznamy jdou jen na stderr) a na stderr se vypíše důvod.
 * @note Volat co nejdřív v main() nebo z konstruktoru; opakované volání je
 *       bezpečné. Režim nejde vypnout. Volat z jednoho vlákna.
 */
void mzfatal_enable(const char *program_tag, const char *log_path);

/**
 * @brief Zjistí, zda je neinteraktivní režim chyb zapnutý.
 * @return true po mzfatal_enable().
 * @note Libovolné vlákno.
 */
bool mzfatal_is_enabled(void);

/**
 * @brief Zapíše záznam o chybě; v zapnutém režimu ukončí proces.
 *
 * @param kind Druh záznamu ("assert"); NULL = "assert".
 * @param expr Text výrazu nebo popis chyby; NULL = vynechá se.
 * @param file Zdrojový soubor; NULL = vynechá se.
 * @param line Řádek zdrojového souboru (zapisuje se jen s file).
 * @post Zapnutý režim: funkce se nevrátí, proces skončí kódem
 *       MZFATAL_EXIT_ASSERT bez volání atexit. Běžný režim: záznam jde jen
 *       na stderr a funkce se vrátí.
 * @note Libovolné vlákno; nealokuje a nebere zámky.
 */
void mzfatal_report(const char *kind, const char *expr, const char *file, int line);

/**
 * @brief Cíl makra IM_ASSERT (viz mzfatal_imconfig.h): neúspěšný assert ImGui.
 *
 * Zapnutý režim: mzfatal_report("assert", ...) a konec procesu kódem
 * MZFATAL_EXIT_ASSERT. Běžný režim: totéž co assert() - na Windows funkce
 * CRT _assert() (dialog nebo stderr podle typu aplikace; po volbě Ignore
 * se vrátí), jinde výpis na stderr a abort().
 *
 * @param expr Text výrazu.
 * @param file Zdrojový soubor.
 * @param line Řádek.
 * @note Libovolné vlákno.
 */
void mzfatal_imgui_assert(const char *expr, const char *file, int line);

/**
 * @brief Zapne nebo vypne přebírání modálních hlášek programu do záznamu.
 *
 * Samostatný přepínač vedle mzfatal_enable(): testy UI mají režim chyb
 * zapnutý, ale frontu hlášek potřebují zkoumat, proto hlášky nepřebírají.
 *
 * @param capture true = mzfatal_message() hlášku zapíše a vrátí true.
 * @note Hlášky se přebírají jen tehdy, je-li zároveň zapnutý režim chyb.
 */
void mzfatal_set_message_capture(bool capture);

/**
 * @brief Nabídne modální hlášku programu k zápisu místo zobrazení.
 *
 * @param level Úroveň hlášky ("error", "warning", "info"); NULL = "info".
 * @param text  Text hlášky; NULL = prázdný.
 * @return true = hláška je zapsaná záznamem kind=message a nemá se zobrazit;
 *         false = režim hlášky nepřebírá, volající ji zobrazí jako dřív.
 * @note Libovolné vlákno; nealokuje a nebere zámky. Proces neukončuje.
 */
bool mzfatal_message(const char *level, const char *text);

#ifdef __cplusplus
}
#endif

#endif /* MZFATAL_H */
