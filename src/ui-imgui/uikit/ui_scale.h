/**
 * @file   ui_scale.h
 * @brief  Měřítko UI: součin měřítka monitoru a ručního měřítka, převod logických pixelů na skutečné.
 *
 * Měřítko UI = měřítko monitoru x ruční měřítko (procenta / 100). Měřítko
 * monitoru dodává vrstva okna (SDL), ruční měřítko nastavení uživatele;
 * modul obě složky drží zvlášť a vydává jejich součin (ui_scale_get()).
 * Rozměry v kódu oken se zadávají v logických pixelech a na skutečné je
 * převádí ui_px() a ui_px2().
 *
 * Bez nastavení (headless běh, běh bez okna, testy) je měřítko 1,0.
 *
 * Do ImGui se měřítko přenáší voláním ui_scale_apply_to_imgui(): základní
 * velikost písma je UI_FONT_BASE logických pixelů a ImGui ji násobí oběma
 * složkami měřítka. Velikost předaná ImGui::PushFont(font, velikost) je
 * proto vždy v logických pixelech (ImGui ji násobí stejně); kód, který
 * potřebuje přesnou velikost ve skutečných pixelech (overlay menu), musí
 * násobení po dobu svého kreslení vypnout (overlay_style_push()).
 *
 * Ruční měřítko se ukládá v INI (sekce `[UI]`, klíč `ui_scale_percent`,
 * ui_scale_cfg.h) a mění se položkou menu Interface > UI Scale.
 *
 * @par Vlákna
 * Jen UI vlákno; stav modulu není chráněný zámkem. Výjimkou je dvojice
 * ui_scale_set_user_percent() a ui_scale_request_apply(): smí je volat
 * i jiné vlákno (propagace hodnoty z INI), do ImGui se změna přenese až
 * v UI vlákně voláním ui_scale_apply_pending().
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

#ifndef UI_SCALE_H
#define UI_SCALE_H

#ifdef __cplusplus
#include "libs/imgui/imgui.h"
#else
#include <stdbool.h>
#endif

/** @brief Nejmenší ruční měřítko UI v procentech. */
#define UI_SCALE_USER_MIN 75
/** @brief Největší ruční měřítko UI v procentech. */
#define UI_SCALE_USER_MAX 150
/** @brief Výchozí ruční měřítko UI v procentech. */
#define UI_SCALE_USER_DEFAULT 100

/** @brief Nejmenší měřítko monitoru, které se bere jako platné; menší hodnota se nahradí 1,0. */
#define UI_SCALE_MONITOR_MIN 0.5f
/** @brief Největší měřítko monitoru, které se bere jako platné; větší hodnota se nahradí 1,0. */
#define UI_SCALE_MONITOR_MAX 4.0f

/**
 * @brief Jediná největší šířka textu bubliny (tooltipu) v logických px; delší text se zalamuje.
 *
 * Platí pro všechny bubliny oken (ui_tooltip(), ui_tooltip_show(),
 * UiTooltipScope); přímá volání ImGui::SetTooltip() a BeginTooltip()
 * v src/ui-imgui zakazuje test ui-tooltip-lint. Overlay menu má vlastní
 * OVL_TOOLTIP_WRAP.
 */
#define UI_TOOLTIP_WRAP 360.0f

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Spočítá měřítko UI ze dvou složek, bez vlivu na stav modulu.
 *
 * @param monitor_scale Měřítko monitoru (1,0 = 100 %). Hodnota mimo
 *                      UI_SCALE_MONITOR_MIN až UI_SCALE_MONITOR_MAX (meze
 *                      samy jsou platné), nula, záporná, nekonečná nebo NaN
 *                      se bere jako 1,0.
 * @param user_percent  Ruční měřítko v procentech; ořízne se do
 *                      UI_SCALE_USER_MIN až UI_SCALE_USER_MAX.
 * @return monitor_scale * user_percent / 100 po uvedených úpravách; vždy
 *         konečné kladné číslo v rozsahu 0,375 až 6,0.
 */
float ui_scale_compute(float monitor_scale, int user_percent);

/**
 * @brief Měřítko monitoru pro UI z měřítka okna a hustoty pixelů.
 *
 * Okno s vysokou hustotou pixelů (macOS, displej Retina) má rozměry
 * v bodech a měřítko okna v sobě hustotu už nese. Rozměry UI jsou také
 * v bodech a hustotu při kreslení přidá ImGui, proto se jí měřítko dělí;
 * jinak by bylo UI tolikrát větší. Bez vysoké hustoty je hustota 1,0
 * a výsledek je měřítko okna.
 *
 * @param display_scale Měřítko okna (SDL_GetWindowDisplayScale()); 0 = nezjištěno.
 * @param pixel_density Hustota pixelů okna (SDL_GetWindowPixelDensity());
 *                      hodnota, která není konečné kladné číslo, se bere jako 1,0.
 * @return display_scale / pixel_density; neplatné display_scale vrací beze
 *         změny (nahradí ho ui_scale_set_monitor()).
 */
float ui_scale_monitor_from_window(float display_scale, float pixel_density);

/**
 * @brief Nastaví měřítko monitoru.
 *
 * Neplatná hodnota (viz ui_scale_compute()) se uloží jako 1,0. Styl ImGui
 * se nemění; projeví se až voláním, které měřítko do ImGui přenese.
 *
 * @param monitor_scale Měřítko monitoru (1,0 = 100 %).
 * @post ui_scale_get() vrací součin s ručním měřítkem.
 */
void ui_scale_set_monitor(float monitor_scale);

/**
 * @brief Vrátí uložené měřítko monitoru.
 * @return Hodnota v rozsahu UI_SCALE_MONITOR_MIN až UI_SCALE_MONITOR_MAX; výchozí 1,0.
 */
float ui_scale_get_monitor(void);

/**
 * @brief Nastaví ruční měřítko UI.
 * @param percent Procenta; hodnota se ořízne do UI_SCALE_USER_MIN až UI_SCALE_USER_MAX.
 * @post ui_scale_get_user_percent() vrací oříznutou hodnotu. Styl ImGui se
 *       nemění (viz ui_scale_request_apply() a ui_scale_apply_to_imgui()).
 * @note Smí volat libovolné vlákno (hodnota je atomická).
 */
void ui_scale_set_user_percent(int percent);

/**
 * @brief Vrátí ruční měřítko UI.
 * @return Procenta v rozsahu UI_SCALE_USER_MIN až UI_SCALE_USER_MAX; výchozí UI_SCALE_USER_DEFAULT.
 */
int ui_scale_get_user_percent(void);

/**
 * @brief Vrátí měřítko UI (měřítko monitoru x ruční měřítko).
 * @return ui_scale_compute() nad uloženými složkami; výchozí 1,0.
 */
float ui_scale_get(void);

/**
 * @brief Převede rozměr z logických pixelů na skutečné.
 *
 * @param logical_px Rozměr v logických pixelech; smí být záporný (odsazení).
 * @return logical_px * ui_scale_get() zaokrouhlené na celé pixely (polovina
 *         směrem od nuly); nenulový vstup dá v absolutní hodnotě nejméně 1
 *         (tenká linka nezmizí), nula dá nulu.
 */
float ui_px(float logical_px);

/**
 * @brief Přenese měřítko UI do stylu aktuálního kontextu ImGui (písmo, barvy a rozměry stylu).
 *
 * Naplní styl vzhledem oken v měřítku ui_scale_get() (ui_theme_apply():
 * barvy z tokenů, odsazení a rozestupy v logických pixelech) a nastaví
 * `style.FontSizeBase = UI_FONT_BASE`, `style.FontScaleDpi` na měřítko
 * monitoru a `style.FontScaleMain` na ruční měřítko (procenta / 100);
 * ImGui::GetFontSize() pak vrací UI_FONT_BASE * ui_scale_get() zaokrouhlené
 * na celé pixely. Dřívější přímé úpravy stylu se zahodí.
 *
 * Volá se po startu a po každé změně měřítka (ui_scale_set_monitor(),
 * ui_scale_set_user_percent()). Volání je idempotentní: hodnoty se zapisují,
 * nenásobí (styl se pokaždé staví z čerstvého základu). Uvnitř snímku se nová velikost projeví nejpozději od dalšího
 * ImGui::NewFrame().
 *
 * @pre UI vlákno. Bez aktuálního kontextu ImGui nedělá nic. Nevolat mezi
 *      overlay_style_push() a overlay_style_pop() (overlay tam měřítko
 *      písma dočasně vypíná a při návratu by zapsané hodnoty přepsal).
 * @post Styl aktuálního kontextu nese vzhled oken a měřítko písma podle stavu modulu.
 */
void ui_scale_apply_to_imgui(void);

/**
 * @brief Požádá o přenesení měřítka UI do ImGui na začátku dalšího snímku.
 *
 * Bezpečná cesta pro změnu měřítka z místa, kde se ui_scale_apply_to_imgui()
 * volat nesmí nebo nemá (uprostřed kreslení, jiné vlákno): žádost vyřídí
 * ui_scale_apply_pending() v UI vlákně mimo snímek.
 *
 * @note Smí volat libovolné vlákno (příznak je atomický).
 * @post Nejbližší ui_scale_apply_pending() zavolá ui_scale_apply_to_imgui().
 */
void ui_scale_request_apply(void);

/**
 * @brief Šířka vstupního pole, do kterého se vejde vzorový text aktuálním písmem.
 *
 * Pro pole s pevným počtem znaků (hex adresa, počet): šířka se odvozuje od
 * skutečné šířky textu, takže nezávisí na písmu ani na měřítku. Vzorek má
 * nést nejširší očekávané znaky (u hex čísel písmeno D, u desítkových nulu).
 *
 * @param sample Vzorový text (UTF-8); NULL nebo prázdný = jen okraje pole.
 * @return Šířka textu + 2 x `style.FramePadding.x` + 2 logické pixely
 *         rezervy pro kurzor, zaokrouhleno nahoru na celé pixely.
 * @pre UI vlákno, uvnitř snímku ImGui (měří se právě platným písmem).
 */
float ui_field_width(const char *sample);

/**
 * @brief Vyřídí žádost z ui_scale_request_apply(), pokud nějaká čeká.
 *
 * Volá se jednou za snímek před ImGui::NewFrame() (mimo kreslení, tedy
 * i mimo kreslení overlay menu). Bez čekající žádosti nedělá nic.
 *
 * @return true = žádost čekala a měřítko bylo přeneseno (ui_scale_apply_to_imgui()).
 * @pre UI vlákno; mimo snímek ImGui.
 */
bool ui_scale_apply_pending(void);

#ifdef __cplusplus
}

/**
 * @brief Převede dvojici rozměrů z logických pixelů na skutečné.
 * @param logical_w Šířka v logických pixelech.
 * @param logical_h Výška v logických pixelech.
 * @return ImVec2(ui_px(logical_w), ui_px(logical_h)).
 */
ImVec2 ui_px2(float logical_w, float logical_h);
#endif

#endif /* UI_SCALE_H */
