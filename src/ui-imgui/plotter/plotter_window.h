/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file plotter_window.h
 * @brief GUI okno plotteru Sharp MZ-1P16 - deklarace.
 *
 * Okno se živým náhledem kresby plotteru (buffer tahů @ref g_mz1p16
 * kreslený přes ImGui DrawList), jednou nástrojovou lištou (Save...,
 * Clear paper, tlačítka plotteru Reset, Paper feed a Self-test, Zoom,
 * Show carriage) a stavovým řádkem (připojení, poloha, barva a stav pera,
 * Busy / Idle, počet tahů).
 *
 * Okno je jen v sestavách se Z80 PIO (MZ-800, MZ-1500), stejně jako
 * tiskárna Centronics; v ostatních jsou funkce prázdné.
 *
 * Vztah okno <-> plotter (S12 Z2): v GUI je okno připojením plotteru.
 * Otevření okna plotter připojí, zavření (křížek, Esc) odpojí; volba
 * --mz1p16 nebo INI [MZ1P16] active při startu okno rovnou otevřou.
 * Položky nabídky HW & Devices > Printer okno jen otevírají a zavírají.
 * V režimu --headless se okno nekreslí a připojení určuje jen start.
 *
 * Volby okna (zoom náhledu a Show carriage) se ukládají do INI sekce
 * [PLOTTER_UI] (imgui_plotter_window_cfg_init()).
 */

#ifndef PLOTTER_WINDOW_H_INCLUDED
#define PLOTTER_WINDOW_H_INCLUDED

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Render okna plotteru MZ-1P16.
     *
     * Vykreslí okno se živým náhledem kresby a ovládáním a drží rovnost
     * "okno otevřené = plotter připojený": otevření okna zařadí připojení,
     * zavření odpojení (mz1p16_request_set_active(), jednou na změnu);
     * v prvním snímku po startu plotter zapnutý volbou --mz1p16 nebo INI
     * okno otevře; změna připojení mimo okno okno otevře nebo zavře.
     * Zavřené okno nic nekreslí, jen uvolní tlačítko Paper feed, pokud
     * zůstalo držené.
     *
     * Esc zavře okno, když má fokus a není otevřený dotaz, souborový
     * dialog ani se nepíše do pole hodnoty zoomu (ui_window_escape_pressed()).
     *
     * @param p_open Ukazatel na viditelnost okna (ImGui idiom); při zavření
     *               křížkem nebo Esc se nastaví na false, při startu se
     *               zapnutým plotterem na true. NULL = okno bez křížku.
     *
     * @pre Kontext ImGui aktivní (mezi NewFrame a Render), UI vlákno. Volá
     *      se KAŽDÝ snímek, i se zavřeným oknem (jinak by zavření neodpojilo).
     * @post Může zařadit připojení nebo odpojení; tlačítka zařadí reset,
     *       Paper feed a self-test přes emu vlákno (mz1p16_request.h);
     *       Save... zapíše PNG z UI vlákna. Na archu bez Z80 PIO nic nedělá.
     */
    void imgui_plotter_window(bool *p_open);

    /**
     * @brief Zaregistruje INI sekci okna [PLOTTER_UI] v hlavní konfiguraci a načte z ní volby.
     *
     * Volá se jednou při startu UI (sdlapp_imgui_video.cpp), i v režimu
     * --headless, aby uložení INI sekci nepřepsalo. Druhé volání nic nedělá.
     *
     * @pre g_cfgmain existuje (cfgmain proběhl).
     * @post Zoom a Show carriage mají hodnoty z INI (nebo výchozí 1,50 a zapnuto).
     */
    void imgui_plotter_window_cfg_init(void);

    /**
     * @brief Zaregistruje prvky voleb okna do daného modulu konfigurace.
     *
     * Prvky: `zoom` (FLOAT 0,1 až 3,0, výchozí 1,5) a `show_carriage`
     * (BOOL, výchozí 1). Registrace propaguje výchozí hodnoty do voleb okna.
     *
     * @param cmod Modul konfigurace (st_CFGMODULE*); NULL = nic.
     * @post Volby okna jsou svázané s prvky modulu (propagace a uložení).
     */
    void plotter_window_register_persistence(void *cmod);

    /** @brief Stav okna vnucený prohlídkou oken a testy (plotter_window_test_request()). */
    typedef enum
    {
        PLOTTER_WINDOW_TEST_NONE = 0,     /**< Nic; zavře vnucený dotaz. */
        PLOTTER_WINDOW_TEST_CONFIRM_CLEAR /**< Otevře dotaz Clear Paper? (jako tlačítko Clear paper s kresbou). */
    } en_PLOTTER_WINDOW_TEST_REQUEST;

    /**
     * @brief Vnutí oknu stav pro prohlídku oken (snímek dotazu) a testy.
     * @param what Požadovaný stav.
     * @pre UI vlákno.
     * @post Při příštím kreslení okna je dotaz otevřený (CONFIRM_CLEAR) nebo zavřený (NONE).
     */
    void plotter_window_test_request(en_PLOTTER_WINDOW_TEST_REQUEST what);

#ifdef MZTEST_HEADLESS
    /**
     * @brief [test] Uloží kresbu do PNG stejnou cestou jako potvrzený dialog Save....
     * @param path Cílový soubor (UTF-8).
     * @return true = soubor je zapsaný (stavový řádek hlásí úspěch); false = chyba (modál Save Failed).
     */
    bool plotter_window_test_save_png(const char *path);

    /** @brief [test] Hláška výsledku ve stavovém řádku (prázdná = žádná). */
    const char *plotter_window_test_status(void);

    /** @brief [test] Je otevřený modál chyby uložení? */
    bool plotter_window_test_error_open(void);

    /** @brief [test] Text modálu chyby uložení. */
    const char *plotter_window_test_error_text(void);

    /** @brief [test] Je otevřený dotaz "Clear Paper?". */
    bool plotter_window_test_confirm_open(void);

    /** @brief [test] Je otevřený dotaz "Run Self-test?" (Self-test nad kresbou). */
    bool plotter_window_test_confirm_selftest_open(void);

    /** @brief [test] Zoom náhledu (px na krok motoru). */
    float plotter_window_test_zoom(void);

    /**
     * @brief [test] Nastaví zoom náhledu.
     * @param zoom Hodnota (ořízne se do 0,1 až 3,0 při kreslení).
     */
    void plotter_window_test_set_zoom(float zoom);

    /** @brief [test] Volba Show carriage. */
    bool plotter_window_test_show_carriage(void);

    /** @brief [test] Kolik tahů náhled nakreslil v posledním snímku (po ořezu na viditelnou část). */
    uint32_t plotter_window_test_drawn(void);

    /**
     * @brief [test] Vrátí hlídání vztahu okno <-> připojení do stavu před prvním snímkem (jako nový start aplikace).
     * @post Příští volání imgui_plotter_window() se chová jako první snímek po startu.
     */
    void plotter_window_test_reset_connection(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* PLOTTER_WINDOW_H_INCLUDED */
