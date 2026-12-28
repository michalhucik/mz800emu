/**
 * @file   ui_shortcut.h
 * @brief  Text klávesových zkratek podle platformy: na macOS "⌘" místo "Ctrl".
 *
 * ImGui na macOS prohazuje klávesy Cmd a Ctrl (io.ConfigMacOSXBehaviors),
 * takže zkratka testovaná přes io.KeyCtrl nebo ImGuiMod_Ctrl se tam mačká
 * s Cmd. Zdrojové texty a překlady zůstávají s "Ctrl"; převádí se až
 * kreslený text. Bubliny (ui_tooltip() a příbuzné, ovl_tooltip()) a klávesové
 * štítky (ui_keycap(), ovl_keycap()) si text převedou samy, u zkratky
 * položky ImGui::MenuItem() a u textu ve stavovém řádku volá
 * ui_shortcut_text() volající.
 *
 * Hlavička nemá stav ani vlastní překladovou jednotku.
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

#ifndef UI_SHORTCUT_H
#define UI_SHORTCUT_H

#include <string.h>

#include <string>

#include "libs/imgui/imgui.h"

/** @brief Znak klávesy Cmd (U+2318) v UTF-8; mají ho písma Inter i JetBrains Mono. */
#define UI_SHORTCUT_CMD "\xE2\x8C\x98"

/**
 * @brief Převede text se zkratkami na tvar pro macOS.
 *
 * Nahradí každé "Ctrl" a německé "Strg" (překlady) znakem U+2318, pokud za
 * ním následuje "+", i oddělené mezerami ("Ctrl+S", "Ctrl + click"), a před
 * ním není písmeno ASCII. Samotné "Ctrl" bez "+" zůstává. Výsledek není
 * nikdy delší než vstup.
 *
 * @param text Text v UTF-8; NULL = prázdný výsledek.
 * @return Převedený text.
 * @note Nezávisí na platformě ani na kontextu ImGui.
 */
static inline std::string ui_shortcut_text_mac(const char *text)
{
    std::string out;
    if (!text) return out;
    char prev = '\0';
    for (const char *p = text; *p;) {
        const bool in_word = (prev >= 'A' && prev <= 'Z') || (prev >= 'a' && prev <= 'z');
        if (!in_word && (strncmp(p, "Ctrl", 4) == 0 || strncmp(p, "Strg", 4) == 0)) {
            const char *next = p + 4;
            while (*next == ' ') next++;
            if (*next == '+') {
                out += UI_SHORTCUT_CMD;
                p += 4;
                prev = '\0';
                continue;
            }
        }
        prev = *p;
        out += *p++;
    }
    return out;
}

/**
 * @brief Text se zkratkami tak, jak se má ukázat uživateli na této platformě.
 *
 * Platformu bere z io.ConfigMacOSXBehaviors (na macOS zapnuté samo), takže
 * popisek vždy odpovídá klávese, kterou ImGui opravdu čeká.
 *
 * @param text Text v UTF-8, např. "Ctrl+Shift+B" nebo přeložená bublina; NULL = prázdný výsledek.
 * @return Na macOS ui_shortcut_text_mac(), jinde nezměněná kopie.
 * @pre Existuje kontext ImGui, UI vlákno.
 */
static inline std::string ui_shortcut_text(const char *text)
{
    if (ImGui::GetIO().ConfigMacOSXBehaviors) return ui_shortcut_text_mac(text);
    return std::string(text ? text : "");
}

#endif /* UI_SHORTCUT_H */
