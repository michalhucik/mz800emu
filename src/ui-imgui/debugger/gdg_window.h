/**
 * @file gdg_window.h
 * @brief Debugger: okno stavu GDG (GDG State).
 *
 * GDG je zákaznický obvod videa společný pro Sharp MZ-700, MZ-800
 * a MZ-1500. Stav se podle stroje liší (jiné módy, palety, PCG), proto má
 * okno společnou část (`gdg_window.cpp`: okno a oddíl Raster) a části podle
 * stroje (`gdg_window_mz800.cpp`, `gdg_window_mz700.cpp`,
 * `gdg_window_mz1500.cpp`), vybírané přes `#if MZARCH ==`.
 *
 * Část podle stroje kreslí celé tělo okna a sama určuje, kam v jejím
 * rozvržení přijde společný oddíl Raster (gdg_window_render_raster()).
 *
 * Viditelnost drží `g_gui->showGdgStateWindow`.
 *
 * License: GPLv3.
 */

#ifndef GDG_WINDOW_H
#define GDG_WINDOW_H

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * @brief Vykreslí okno GDG State.
 *
 * Volá se z `main_window.cpp` každý snímek, ve kterém je `*p_open` true.
 * Křížek a klávesa Esc nastaví `*p_open` na false.
 *
 * @param p_open  Příznak otevření (typicky `&g_gui->showGdgStateWindow`). Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_gdg_state_window(bool *p_open);

#ifdef __cplusplus
}

/**
 * @brief Vykreslí společný oddíl Raster (nadpis oddílu a tabulku hodnot) na místě kurzoru.
 *
 * Řádky: řádek paprsku, takt ve snímku, počet snímků, délka řádku v pxCLK,
 * na MZ-800 bit CKSW, signály HBLN, VBLN, HSYNC a VSYNC, signál Tempo,
 * dělič Tempo a dělič CTC0. Hodnoty se nezvýrazňují (rastr je bez
 * zvýraznění). Čte jen kopii z `gdg_mirror_raster_snapshot()`; stav GDG
 * nemění.
 *
 * Bit CKSW není v kopii rastru (je to registr jen MZ-800), proto ho část
 * podle stroje předává parametrem ze svého zrcadla registrů.
 *
 * @param cksw Stav bitu CKSW (0 nebo 1) pro řádek "CKSW"; záporná hodnota = stroj bit nemá
 *             a řádek se nekreslí (MZ-700, MZ-1500).
 * @pre UI vlákno, uvnitř okna GDG State; smí ležet v buňce tabulky ImGui (šířku bere z buňky).
 */
void gdg_window_render_raster(int cksw);
#endif

#endif /* GDG_WINDOW_H */
