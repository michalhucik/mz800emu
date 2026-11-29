/**
 * @file   io_window.h
 * @brief  Okno I/O Ports: přehled portů podle zařízení a historie přístupů na porty.
 *
 * Okno má záložky Overview (seznam zařízení vlevo, tabulka portů s živou
 * hodnotou, bity, směrem a aktivitou vpravo; port s rozpisem bitů se dá
 * rozbalit) a History (tabulka zaznamenaných přístupů s filtrem výrazem
 * a detailem vybrané události). Rozvržení a chování popisuje hlavička
 * io_window.cpp.
 *
 * Viditelnost řídí g_gui->showIoWindow.
 *
 * @par Vlákna
 * Jen UI vlákno.
 *
 * @par Licence:
 * GPL-3.0-or-later.
 */

#ifndef IO_WINDOW_H
#define IO_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Vykreslí okno I/O Ports.
     *
     * Volá se každý snímek. Se zavřeným oknem (*p_open == false) jen
     * odhlásí okno ze sledování portů; po zavření křížkem ImGui nastaví
     * *p_open na false.
     *
     * @param p_open Příznak viditelnosti (obvykle &g_gui->showIoWindow); NULL = jako zavřené okno.
     *
     * Vedlejší efekty: přihlašuje a odhlašuje okno jako klienta sledování
     * portů (io_activity_tracking_set_client()), čte stav čipů, čítače
     * aktivity a ring historie bez zámku, posílá příkazy fronty dbgapi
     * (nulování čítačů, kapacita a vyprázdnění historie), zapisuje masku
     * zaznamenávaných portů, otevírá editor breakpointu a jiná okna
     * debuggeru.
     *
     * @pre UI vlákno, mezi ImGui::NewFrame() a ImGui::Render().
     */
    extern void io_window_render(bool *p_open);

    /**
     * @brief Přepne viditelnost okna (g_gui->showIoWindow); volá položka nabídky a zkratka.
     */
    extern void io_window_show_hide(void);

    /**
     * @brief Zaregistruje klíče okna do modulu konfigurace "IO_PORTS_PANEL".
     *
     * Klíče: `history_auto_follow` (bool, výchozí 1; přepínač Follow),
     * `tracking_active` (bool, výchozí 1; přepínač Track, uplatní se při
     * otevření okna), `detail_panel_height` (60 až 400, výchozí 160;
     * výška panelu detailu události v logických px), `heat_text_active`
     * a `heat_bg_hot` (prahy obarvení aktivity v přístupech za sekundu,
     * výchozí 1 a 10000).
     *
     * Klíče `history_capacity` a `record_mask` registruje jádro
     * (io_history_register_persistence()). Dřívější klíče `collapse_<sekce>`
     * zanikly se sbalováním sekcí.
     *
     * @param cmod_void Ukazatel na st_CFGMODULE (bez typu kvůli hlavičce společné pro C a C++); NULL = nic.
     * @pre Volat před cfgmodule_parse() a cfgmodule_propagate() modulu.
     */
    extern void io_window_register_persistence(void *cmod_void);

    /**
     * @brief Prahy obarvení aktivity (přístupy za sekundu) sdílené s oknem Bus Map.
     * @param text_active Výstup prahu "aktivní" (smí být NULL).
     * @param bg_hot      Výstup prahu "horký" (smí být NULL).
     */
    extern void io_window_heat_thresholds(int *text_active, int *bg_hot);

    /**
     * @brief Otevře okno I/O Ports na záložce Overview a posune tabulku na port.
     *
     * Skok z jiných oken (Bus Map, Events) a z historie tohoto okna. Port
     * se hledá podle adresy položky katalogu. V levém seznamu se vybere
     * zařízení portu, filtr, který by port skryl, se zruší, řádek portu se
     * posune doprostřed tabulky a krátce zvýrazní. Okno se vynese do
     * popředí. Když port s touto adresou v katalogu sestavy není, okno se
     * jen otevře na záložce Overview.
     *
     * @param addr Adresa položky katalogu: osmibitový port (dolní bajt), registr
     *             rodiny 0xCF<RR> jako 0xCF01 až 0xCF07, nebo adresa MMIO 0xE000 až 0xE008.
     * @pre Jen UI vlákno.
     */
    extern void io_window_request_show_port(uint16_t addr);

    /**
     * @brief [test] Vrátí stav okna do výchozího stavu (jako po startu programu bez konfigurace).
     */
    extern void io_window_test_reset(void);

    /**
     * @brief [test] Požádá o přepnutí záložky při příštím vykreslení.
     * @param tab 0 = Overview, 1 = History.
     */
    extern void io_window_test_select_tab(int tab);

    /**
     * @brief [test] Nastaví výraz filtru historie.
     * @param expr Výraz; NULL = prázdný.
     */
    extern void io_window_test_set_history_filter(const char *expr);

    /**
     * @brief [test] Záložka zvolená v naposledy kresleném snímku.
     * @return 0 = Overview, 1 = History.
     */
    extern int io_window_test_tab(void);

    /**
     * @brief [test] Zařízení vybrané v levém seznamu.
     * @return "all", stálé ID sekce (např. "gdg"), nebo "other".
     */
    extern const char *io_window_test_device(void);

    /**
     * @brief [test] Počet řádků tabulky Overview v naposledy sestaveném modelu (nadpisy sekcí, porty a řádky rozpisu bitů).
     * @return Počet řádků.
     */
    extern size_t io_window_test_overview_rows(void);

    /**
     * @brief [test] Počet portů, které prošly filtrem záložky Overview.
     * @param[out] total Počet všech portů sestavy; smí být NULL.
     * @return Počet portů po filtru.
     */
    extern size_t io_window_test_overview_ports(size_t *total);

    /**
     * @brief [test] Je rozbalený rozpis bitů některého portu s danou adresou?
     * @param addr Adresa položky katalogu.
     * @return true = ano.
     */
    extern bool io_window_test_expanded(uint16_t addr);

    /**
     * @brief [test] Text filtru záložky Overview.
     * @return Text (paměť vlastní okno).
     */
    extern const char *io_window_test_overview_filter(void);

    /**
     * @brief [test] Výraz filtru historie.
     * @return Text (paměť vlastní okno).
     */
    extern const char *io_window_test_history_filter(void);

    /**
     * @brief [test] Počet událostí historie, které prošly filtrem (řádky tabulky History).
     * @return Počet řádků.
     */
    extern size_t io_window_test_history_shown(void);

    /**
     * @brief [test] Čítač T-stavů vybrané události historie.
     * @return Hodnota cpu_cycle vybrané události, nebo -1, když nic není vybráno.
     */
    extern long long io_window_test_selected_cycle(void);

    /**
     * @brief [test] Stav přepínače Follow.
     * @return true = zapnutý.
     */
    extern bool io_window_test_follow(void);

    /**
     * @brief [test] Stav přepínače Track.
     * @return true = zapnutý.
     */
    extern bool io_window_test_tracking(void);

    /**
     * @brief [test] Počet řádků portů, které záložka Overview v posledním snímku nakreslila s barvou aktivity.
     * @param[out] hot Počet řádků s červeným podkladem ("horký" port); smí být NULL.
     * @return Počet řádků se zeleným textem aktivity (jen viditelné řádky tabulky).
     */
    extern int io_window_test_heat_rows(int *hot);

    /**
     * @brief [test] Počet zařízení v seznamu Device záložky Overview v posledním snímku.
     * @return Počet řádků seznamu bez řádku "All".
     */
    extern int io_window_test_devices_shown(void);

#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* IO_WINDOW_H */
