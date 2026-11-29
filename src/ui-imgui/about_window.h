/**
 * @file   about_window.h
 * @brief  Okno About: verze, fotka stroje, poděkování, licence (about_window.cpp).
 *
 * Okno kreslí imgui_ShowAboutWindow() (deklarace i v imgui_windows.h).
 * Pomocné funkce jsou veřejné kvůli testům bez okna systému.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef ABOUT_WINDOW_H
#define ABOUT_WINDOW_H

#include <stdbool.h>
#include <stddef.h>

/** @brief První rok copyrightu emulátoru (začátek projektu). */
#define ABOUT_COPYRIGHT_FIRST_YEAR 2015

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Vykreslí okno About (verze, fotka stroje, poděkování, licence).
 *
 * Volá se každý snímek, dokud je *p_open true. Okno se otevírá rámem uikit
 * (ui_window_begin() / ui_window_end(), druh UI_WINDOW_KIND_FORM) a vždy
 * uzavře okno i styl, i když bitmapa fotky chybí (pak se fotka vynechá,
 * V266). Fotka se kreslí v logických px bitmapy krát měřítko UI, nejvýš
 * na šířku nejširšího textu okna (při zvětšení UI fotka okno nerozšíří).
 * Tlačítko Close, křížek a Esc (ui_window_escape_pressed()) nastaví
 * *p_open na false; při zavření se vynuluje postupné vypisování textu.
 *
 * @param p_open Viditelnost okna; nesmí být NULL.
 * @pre UI vlákno uvnitř snímku ImGui.
 */
void imgui_ShowAboutWindow(bool *p_open);

/**
 * @brief Složí řádek copyrightu s rokem sestavení: "© 2015 - <rok> - Michal Hučík - ORDOZ".
 *
 * Rok se bere z prvních čtyř číslic data sestavení ve tvaru "RRRR-MM-DD"
 * (cfgmain_get_build_date(), tedy __DATE__ při překladu cfgmain.c). Rok
 * nečitelný nebo nejvýš ABOUT_COPYRIGHT_FIRST_YEAR dá řádek s jediným
 * rokem "© 2015 - Michal Hučík - ORDOZ".
 *
 * @param build_date Datum sestavení "RRRR-MM-DD"; NULL = nečitelné.
 * @param[out] buf   Výstup (UTF-8, vždy ukončený nulou, je-li size > 0).
 * @param size       Velikost bufferu v bajtech.
 */
void about_window_copyright(const char *build_date, char *buf, size_t size);

/**
 * @brief [test] Obdélník fotky naposledy kresleného okna About.
 * @param[out] x0 Levá hrana; @param[out] y0 horní; @param[out] x1 pravá; @param[out] y1 dolní (px obrazovky).
 * @return true = fotka se v posledním snímku kreslila; false = nekreslila (výstupy beze změny).
 */
bool about_window_test_photo_rect(float *x0, float *y0, float *x1, float *y1);

#ifdef __cplusplus
}
#endif

#endif /* ABOUT_WINDOW_H */
