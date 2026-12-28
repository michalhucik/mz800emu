/**
 * @file   ui_widgets.h
 * @brief  Sdílené prvky oken: pole cesty, rozbalovací pole, segmentový přepínač, posuvníky s hodnotou, číselné pole s kroky,
 *         záložky oddílů, ukazatel úrovně, přepínací tlačítko s ikonou, klávesový štítek, řádek seznamu,
 *         přepínací štítky, číselná pole hex a desítkově, informační řádek, tabulka se společným stylem,
 *         kontrolka a stavový pruh, tlačítko akce se zkratkou, text cesty, tabulka hodnot, tenký ukazatel průběhu.
 *
 * Doplňuje ui_form.h. Prvky fungují ve formuláři i mimo něj: výšku
 * (UI_CONTROL_H), rozestupy a barvy berou z tokenů, ne z právě platného
 * stylu ImGui. Šířku prvku určuje ImGui::SetNextItemWidth() (řádek
 * formuláře ji nastavuje sám); bez ní má pole cesty a posuvník výchozí
 * šířku položky ImGui a segmentový přepínač šířku podle popisků.
 *
 * Všechny rozměry jsou v logických pixelech krát měřítko UI (ui_px()).
 * Zakázaný stav (ImGui::BeginDisabled()) prvky kreslí průhledností stylu
 * a na vstup nereagují.
 *
 * @par Vlákna
 * Jen UI vlákno, uvnitř snímku ImGui a uvnitř okna.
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

#ifndef UI_WIDGETS_H
#define UI_WIDGETS_H

#ifdef __cplusplus
#include "libs/imgui/imgui.h"
#else
#include <stdbool.h>
#endif
#include <stddef.h>

#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"

/* ================================================================
 * Rozměry prvků v logických pixelech (na pixely převádí ui_px())
 * ================================================================ */

/** @brief Nejmenší šířka textové části pole cesty (užší prvek přeteče doprava). */
#define UI_PATH_FIELD_MIN_W 64.0f
/* UI_TOOLTIP_WRAP (šířka zalomení bubliny) je v ui_scale.h: potřebuje ji i UiTooltipScope z ui_fonts.h */
/** @brief Největší počet segmentů segmentového přepínače. */
#define UI_SEGMENT_MAX 8
/** @brief Tloušťka akcentní linky zvoleného segmentu a šířka akcentního pruhu vybraného řádku seznamu. */
#define UI_ACCENT_LINE_W 2.0f
/** @brief Poloměr jezdce posuvníku. */
#define UI_SLIDER_KNOB_R 7.0f
/** @brief Výška drážky posuvníku. */
#define UI_SLIDER_TRACK_H 4.0f
/** @brief Mezera mezi drážkou posuvníku a polem hodnoty. */
#define UI_SLIDER_VALUE_GAP 12.0f
/** @brief Nejmenší šířka pole hodnoty posuvníku. */
#define UI_SLIDER_VALUE_MIN_W 44.0f
/** @brief Nejmenší délka drážky posuvníku (užší prvek přeteče doprava). */
#define UI_SLIDER_TRACK_MIN_W 48.0f
/** @brief Vzdálenost horní hrany značky posuvníku (ui_slider_float_mark()) od středu drážky. */
#define UI_SLIDER_MARK_OFF 9.0f
/** @brief Výška značky posuvníku. */
#define UI_SLIDER_MARK_H 4.0f
/** @brief Hodnota reset_value, se kterou posuvník na dvojklik nereaguje. */
#define UI_SLIDER_NO_RESET (-3.0e38f)
/** @brief Nejmenší šířka textové části číselného pole s kroky. */
#define UI_STEPPER_FIELD_MIN_W 56.0f
/** @brief Místo navíc v textové části číselného pole (kurzor za nejširší hodnotou). */
#define UI_STEPPER_FIELD_SLACK 8.0f
/** @brief Mezera mezi číselným polem s kroky a textem rozsahu. */
#define UI_STEPPER_HINT_GAP 12.0f
/** @brief Strana čtverce ikony v tlačítku kroku a v přepínacím tlačítku. */
#define UI_ICON_SIZE 16.0f
/** @brief Největší počet záložek jedné lišty. */
#define UI_TABS_MAX 8
/** @brief Výška lišty záložek včetně linky pod ní. */
#define UI_TAB_H 32.0f
/** @brief Vodorovný vnitřní okraj záložky. */
#define UI_TAB_PAD_X 12.0f
/** @brief Mezera mezi záložkami. */
#define UI_TAB_GAP 4.0f
/** @brief Výška segmentu ukazatele úrovně. */
#define UI_METER_H 10.0f
/** @brief Šířka segmentu ukazatele úrovně (skutečná se dopočítá, aby segmenty vyplnily šířku prvku). */
#define UI_METER_SEG_W 6.0f
/** @brief Mezera mezi segmenty ukazatele úrovně. */
#define UI_METER_SEG_GAP 2.0f
/** @brief Výchozí šířka ukazatele úrovně, když ji volající nezadá. */
#define UI_METER_DEFAULT_W 96.0f
/** @brief Vodorovný vnitřní okraj klávesového štítku. */
#define UI_KEYCAP_PAD_X 6.0f
/** @brief Svislý vnitřní okraj klávesového štítku. */
#define UI_KEYCAP_PAD_Y 3.0f
/** @brief Zaoblení rohů klávesového štítku. */
#define UI_KEYCAP_RADIUS 4.0f
/** @brief Strana čtverce šipky rozbalovacího pole. */
#define UI_COMBO_CHEVRON 16.0f
/** @brief Výška řádku seznamu. */
#define UI_LIST_ROW_H 32.0f
/** @brief Vodorovný vnitřní okraj řádku seznamu a mezera mezi ikonou a textem. */
#define UI_LIST_ROW_PAD_X 12.0f
/** @brief Strana čtverce ikony zaškrtnutí vybraného řádku seznamu. */
#define UI_LIST_ROW_CHECK 16.0f
/** @brief Vodorovný vnitřní okraj přepínacího štítku. */
#define UI_CHIP_PAD_X 6.0f
/** @brief Největší počet štítků jedné řady ui_toggle_chips(). */
#define UI_CHIPS_MAX 16
/** @brief Místo navíc v číselném poli za nejširší hodnotou (kurzor). */
#define UI_NUM_FIELD_SLACK 6.0f
/** @brief Mezera mezi řádky informačního pásu (ui_info_row()). */
#define UI_INFO_ROW_GAP 4.0f
/** @brief Mezera mezi sloupcem jmen a sloupcem hodnot informačního pásu. */
#define UI_INFO_NAME_GAP 24.0f
/** @brief Výška řádku tabulky se společným stylem (ui_table_begin()). */
#define UI_TABLE_ROW_H 32.0f
/** @brief Výška řádku husté tabulky (ui_table_begin_ex()): výška ovládacího prvku bez svislého okraje buňky. */
#define UI_TABLE_ROW_DENSE_H 28.0f
/** @brief Vodorovný vnitřní okraj buňky tabulky. */
#define UI_TABLE_CELL_PAD_X 12.0f
/** @brief Průměr kontrolky (ui_led()). */
#define UI_LED_SIZE 10.0f
/** @brief Tloušťka kroužku kontrolky ve stavu UI_STATUS_IDLE. */
#define UI_LED_RING_W 1.5f
/** @brief Výška stavového pruhu (ui_status_strip()). */
#define UI_STATUS_STRIP_H 44.0f
/** @brief Vodorovný vnitřní okraj stavového pruhu. */
#define UI_STATUS_STRIP_PAD_X 12.0f
/** @brief Velikost písma popisku stavového pruhu (polotučné). */
#define UI_STATUS_LABEL_FONT 14.0f
/** @brief Velikost písma hodnoty stavového pruhu (neproporcionální). */
#define UI_STATUS_VALUE_FONT 18.0f
/** @brief Nejmenší šířka tlačítka akce, kterou vrací ui_action_fit_width(). */
#define UI_ACTION_MIN_W 200.0f
/** @brief Výška řádku tabulky hodnot (ui_value_row()). */
#define UI_VALUE_ROW_H 24.0f
/** @brief Mezera mezi hodnotou a sloupcem jednotek tabulky hodnot. */
#define UI_VALUE_UNIT_GAP 8.0f
/** @brief Nejmenší mezera mezi jménem a hodnotou v řádku tabulky hodnot (delší jméno se zkrátí výpustkou). */
#define UI_VALUE_NAME_GAP 12.0f
/** @brief Mezera mezi stavovým pruhem ovladače a informačními řádky pod ním. */
#define UI_STATUS_STRIP_GAP 12.0f
/** @brief Výška tenkého ukazatele průběhu (ui_progress_thin()). */
#define UI_PROGRESS_THIN_H 6.0f

/**
 * @brief Stav zobrazený kontrolkou (ui_led()), stavovým pruhem (ui_status_strip()) a barvou hodnoty informačního řádku.
 */
typedef enum {
    UI_STATUS_IDLE,  /**< Klid, vypnuto: dutý kroužek, vedlejší barva textu. */
    UI_STATUS_OK,    /**< Činnost v pořádku (přehrávání, záznam zvuku): plná zelená. */
    UI_STATUS_WARN,  /**< Pozor, přechodný stav (pauza, start, zápis): plná jantarová. */
    UI_STATUS_ERROR, /**< Chyba: plná červená. */
    UI_STATUS_REC    /**< Probíhá záznam: plná červená. */
} en_UI_STATUS;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Pole cesty s připojeným tlačítkem "Browse...".
 *
 * Textové pole a tlačítko tvoří jeden prvek šířky položky (společný okraj,
 * mezi nimi jen dělicí linka). Tlačítko má šířku podle přeloženého
 * popisku. Hodnota se kreslí neproporcionálním písmem, zástupný text
 * základním.
 *
 * Text, který se do pole nevejde (dlouhá cesta i zástupný text), se mimo
 * úpravu kreslí zkrácený s výpustkou na konci a celý je v tooltipu. Při
 * úpravě (pole má fokus) se text posouvá jako v běžném poli.
 *
 * @param id             Řetězec pro ID prvku.
 * @param buf            Buffer s cestou (UTF-8, ukončený nulou); upravuje se na místě.
 * @param buf_size       Velikost bufferu v bajtech.
 * @param placeholder    Zástupný text prázdného pole (přeložený); NULL = žádný.
 * @param browse_clicked Výstup: true, když bylo v tomto snímku stisknuto tlačítko, jinak false.
 *                       NULL = pole bez tlačítka.
 * @return true = uživatel změnil text.
 * @pre Uvnitř okna; @p id a @p buf nejsou NULL, buf_size > 0.
 */
bool ui_path_field(const char *id, char *buf, int buf_size, const char *placeholder, bool *browse_clicked);

/**
 * @brief Tooltip naposledy kresleného prvku s textem zalomeným na UI_TOOLTIP_WRAP.
 *
 * Ukáže se, když je ukazatel myši nad posledním prvkem po dobu obvyklou
 * pro tooltipy (ImGuiHoveredFlags_ForTooltip). U ostatních prvků ji ukáže
 * i fokus klávesové navigace; u pole pro psaní (ImGuiItemFlags_Inputable:
 * InputText, pole Drag a Slider) jen myš, jinak by bublina visela po celou
 * dobu psaní a zakrývala sousední prvky. Jakmile uživatel do textového pole
 * začne psát, bublina zmizí, i když nad polem stojí myš (po kliknutí do
 * pole), a vrátí se, až se myš nad polem pohne nebo pole fokus ztratí;
 * platí i pro pole uzavřené ve skupině ImGui::BeginGroup().
 * Zkratky v textu ukazuje na macOS se znakem ⌘ místo "Ctrl"
 * (ui_shortcut_text()); platí pro všechny bubliny této hlavičky.
 *
 * @param text Přeložený text; NULL nebo prázdný = nic.
 * @pre Uvnitř okna, hned po prvku, ke kterému tooltip patří.
 */
void ui_tooltip(const char *text);

/**
 * @brief Bublina s textem zalomeným na UI_TOOLTIP_WRAP hned, bez testu prvku a ukazatele myši.
 *
 * Pro plochy, které nejsou položkou ImGui (pravý text stavového řádku,
 * oblast v kresbě): o tom, zda je myš nad plochou, rozhoduje volající.
 * Vzhled a písmo jako ui_tooltip(); písmo se vyjme před koncem okna bubliny
 * (UiTooltipScope).
 *
 * @param text Přeložený text; NULL nebo prázdný = nic.
 * @pre Uvnitř snímku ImGui.
 * @post Text je k dispozici přes ui_widgets_test_tooltip_text() (testy).
 */
void ui_tooltip_show(const char *text);

/**
 * @brief Příští bublinu ukáže levým horním rohem v daném bodě místo u ukazatele myši.
 *
 * Bublina u ukazatele (výchozí poloha ImGui) leží vpravo dole od něj
 * a u velké plochy zakryje to, co uživatel právě čte (počítadlo času okna
 * kazety: jméno bloku a ukazatel průběhu vedle něj, S13). Volající proto
 * bublinu ukotví pod plochu. Platí pro jedinou další bublinu otevřenou
 * v tomto snímku přes UiTooltipScope, ui_tooltip_show() nebo
 * ui_tooltip_showf(); poloha se bere, jak je (ImGui ji u bubliny s danou
 * polohou do obrazovky nevrací).
 *
 * @param x Vodorovná poloha levého okraje bubliny (px obrazovky).
 * @param y Svislá poloha horního okraje bubliny (px obrazovky).
 * @pre Uvnitř snímku ImGui, bezprostředně před otevřením bubliny, která se
 *      v tomto snímku opravdu otevře (volající už ověřil ukazatel myši):
 *      jinak by polohu převzalo nejbližší další okno (ImGui::SetNextWindowPos()).
 */
void ui_tooltip_next_at(float x, float y);

/**
 * @brief Spojí ručně zalomené řádky textu bubliny do odstavců, které zalomí až bublina.
 *
 * Texty psané pro bublinu bez zalamování mají konce řádků uprostřed vět.
 * V bublině se zalamováním by se takový řádek zalomil sám a ruční konec by
 * za ním nechal krátký zbytek. Konec řádku se nahradí mezerou, když řádek
 * nekončí větou (. : ; ! ? ) ani ideografickou tečkou), je širší než 0,6
 * šířky zalomení a další řádek není prázdný ani položka výčtu ("- ",
 * "* ", číslo s tečkou). Krátké řádky (popisek a hodnota), odstavce
 * a výčty zůstávají. Mezi znaky písem bez mezer (od U+3000) se mezera
 * nevkládá.
 *
 * @param text     Text bubliny; NULL = prázdný výsledek.
 * @param wrap_w   Šířka, na kterou se bude zalamovat, v px (měří se platným písmem); <= 0 = nic se nespojuje.
 * @param[out] out Výsledek zakončený nulou.
 * @param out_size Velikost @p out v bajtech (> 0); delší text se od místa, kde se nevejde, kopíruje beze změny a zkrátí.
 * @return Délka výsledku v bajtech.
 * @pre Uvnitř snímku ImGui (měření textu).
 */
size_t ui_tooltip_reflow(const char *text, float wrap_w, char *out, size_t out_size);

/**
 * @brief ui_tooltip() s textem složeným podle formátu printf.
 *
 * Náhrada ImGui::SetItemTooltip(fmt, ...): podmínka zobrazení jako
 * ui_tooltip(), text se zalamuje na UI_TOOLTIP_WRAP.
 *
 * @param fmt Přeložený formát printf (nesmí být NULL), další parametry podle něj. Text delší než
 *            1023 bajtů se zkrátí.
 * @pre Uvnitř okna, hned po prvku, ke kterému tooltip patří.
 */
void ui_tooltipf(const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(gnu_printf, 1, 2)))
#endif
    ;

/**
 * @brief ui_tooltip_show() s textem složeným podle formátu printf.
 *
 * Náhrada ImGui::SetTooltip(fmt, ...): bublina hned, o zobrazení rozhoduje
 * volající; text se zalamuje na UI_TOOLTIP_WRAP.
 *
 * @param fmt Přeložený formát printf (nesmí být NULL), další parametry podle něj. Text delší než
 *            1023 bajtů se zkrátí.
 * @pre Uvnitř snímku ImGui.
 * @post Text je k dispozici přes ui_widgets_test_tooltip_text() (testy).
 */
void ui_tooltip_showf(const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(gnu_printf, 1, 2)))
#endif
    ;

/**
 * @brief Značka nápovědy za prvkem: ikona otazníku v kroužku vedlejší barvou s bublinou ui_tooltip().
 *
 * Klade se na řádek předchozího prvku (sama volá ImGui::SameLine()) a je
 * svisle vystředěná na výšku UI_CONTROL_H. Bez písma ikon se kreslí text
 * "(?)". Značka není zastávkou klávesnice.
 *
 * @param text Přeložený text bubliny; NULL nebo prázdný = značka se nekreslí.
 * @pre Uvnitř okna, hned po prvku, ke kterému nápověda patří.
 * @post Poslední položkou ImGui je značka.
 */
void ui_help_marker(const char *text);

/**
 * @brief Šířka, kterou ui_help_marker() zabere včetně mezery před značkou.
 * @return Šířka v pixelech.
 * @pre Uvnitř snímku ImGui.
 */
float ui_help_marker_width(void);

/**
 * @brief Otevře rozbalovací pole (obal ImGui::BeginCombo()) s tenkou šipkou z písma ikon.
 *
 * Chová se jako ImGui::BeginCombo(): položky kreslí volající
 * (ImGui::Selectable()) mezi ui_combo_begin() a ui_combo_end(). Pole má
 * výšku UI_CONTROL_H a šířku položky (ImGui::SetNextItemWidth(); ve
 * formuláři po ui_form_row() šířku sloupce prvků). Vpravo je šipka Lucide
 * chevron-down vedlejší barvou (bez písma ikon šipka ImGui). Náhled, který
 * se nevejde vlevo od šipky, se zkrátí výpustkou.
 *
 * @param id      Řetězec pro ID prvku (nekreslí se).
 * @param preview Přeložený text zvolené položky; NULL = prázdný.
 * @return true = roleta je otevřená a volající MUSÍ zavolat ui_combo_end();
 *         false = zavřená, ui_combo_end() se volat nesmí.
 * @pre Uvnitř okna; @p id není NULL.
 */
bool ui_combo_begin(const char *id, const char *preview);

/**
 * @brief Uzavře rozbalovací pole otevřené ui_combo_begin().
 * @pre ui_combo_begin() vrátila true.
 */
void ui_combo_end(void);

/**
 * @brief Rozbalovací pole nad seznamem textů: výběr jedné položky.
 *
 * Skládá ui_combo_begin(), položky ImGui::Selectable() a ui_combo_end().
 *
 * @param id    Řetězec pro ID prvku.
 * @param value Index zvolené položky; mimo rozsah = prázdný náhled.
 * @param items Přeložené texty položek (ne NULL).
 * @param count Počet položek.
 * @return true = uživatel zvolil jinou položku (*value se změnilo).
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 */
bool ui_combo(const char *id, int *value, const char *const *items, int count);

/**
 * @brief Šířka rozbalovacího pole, do které se vejde nejdelší z položek bez zkrácení.
 * @param items Přeložené texty položek; smí být NULL.
 * @param count Počet položek.
 * @return Šířka v pixelech (text + okraje + šipka).
 * @pre Uvnitř snímku ImGui; měří se současným písmem.
 */
float ui_combo_fit_width(const char *const *items, int count);

/**
 * @brief Šířka segmentového přepínače, do které se vejdou všechny popisky bez zkrácení.
 * @param labels Přeložené popisky segmentů.
 * @param count  Počet segmentů.
 * @return Šířka v pixelech (počet x nejširší popisek s okraji).
 * @pre Uvnitř snímku ImGui; měří se současným písmem.
 */
float ui_segmented_fit_width(const char *const *labels, int count);

/**
 * @brief Šířka pole cesty s tlačítkem, do které se vejde zástupný text bez zkrácení.
 * @param placeholder Přeložený zástupný text; NULL = prázdný.
 * @return Šířka v pixelech (text + okraje pole + tlačítko "Browse...").
 * @pre Uvnitř snímku ImGui; měří se současným písmem.
 */
float ui_path_field_fit_width(const char *placeholder);

/**
 * @brief Segmentový přepínač: jedna volba z několika, segmenty stejně široké přes šířku prvku.
 *
 * Zvolený segment má plochu UI_COL_SELECTED a akcentní linku dole. Celý
 * přepínač je jedna zastávka klávesy Tab; při fokusu mění volbu šipky
 * vlevo a vpravo (bez přetočení) a mezerník nebo Enter přejde na další
 * volbu (za poslední následuje první). Popisek, který se do segmentu
 * nevejde, se zkrátí výpustkou.
 *
 * @param id     Řetězec pro ID prvku.
 * @param labels Přeložené popisky segmentů.
 * @param count  Počet segmentů, 1 až UI_SEGMENT_MAX (přebytečné se nekreslí).
 * @param value  Index zvoleného segmentu. Záporná hodnota = žádný segment není zvolený (nekreslí se výběr;
 *               klik, šipka vpravo nebo mezerník zvolí segment). Hodnota nad rozsah se kreslí jako poslední
 *               segment a nemění se, dokud uživatel nezvolí.
 * @return true = volba se změnila.
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 */
bool ui_segmented(const char *id, const char *const *labels, int count, int *value);

/**
 * @brief Posuvník celého čísla s hodnotou v poli vpravo.
 *
 * Hodnota se kreslí neproporcionálním písmem zarovnaná vpravo v poli,
 * jehož šířka je podle nejširší hodnoty rozsahu. Myš mění hodnotu tažením
 * nebo klikem v pásmu drážky; při fokusu šipky vlevo a vpravo o 1, Home
 * a End na kraj rozsahu.
 *
 * Zápis číslem: klik na pole hodnoty nebo Ctrl+klik na drážku změní pole
 * hodnoty v textové pole s označeným číslem (bez jednotky). Enter, Tab
 * nebo klik jinam hodnotu potvrdí zaokrouhlenou na to, co posuvník
 * zobrazuje, a oříznutou do rozsahu; Esc nebo text, který nezačíná číslem,
 * hodnotu nezmění. Během psaní se hodnota nemění a Enter nepatří hlavnímu
 * tlačítku dialogu.
 *
 * @param id    Řetězec pro ID prvku.
 * @param value Hodnota; mimo rozsah se kreslí jako nejbližší platná a upraví se až zásahem uživatele.
 * @param min   Nejmenší hodnota.
 * @param max   Největší hodnota (větší než min).
 * @return true = hodnota se změnila.
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 */
bool ui_slider_int(const char *id, int *value, int min, int max);

/**
 * @brief Posuvník desetinného čísla s hodnotou v poli vpravo.
 *
 * Hodnota se kreslí neproporcionálním písmem ve formátu @p fmt zarovnaná
 * vpravo v poli, jehož šířka je podle nejširší z hodnot min, max
 * a reset_value; zápis číslem funguje jako u ui_slider_int(). Hodnota nastavená uživatelem se
 * zaokrouhlí na přesnost formátu (u "%.1f dB" na desetiny). Myš mění
 * hodnotu tažením nebo klikem v pásmu drážky; při fokusu šipky vlevo
 * a vpravo o jednotku posledního zobrazeného místa, Home a End na kraj
 * rozsahu. Dvojklik v pásmu drážky nastaví @p reset_value a drží ji do
 * puštění tlačítka myši.
 *
 * @param id          Řetězec pro ID prvku.
 * @param value       Hodnota; mimo rozsah se kreslí jako nejbližší platná a upraví se až zásahem uživatele.
 * @param min         Nejmenší hodnota.
 * @param max         Největší hodnota (větší než min).
 * @param fmt         Formát printf s jedním argumentem typu double, např. "%.1f dB" nebo "%.0f %%" (přeložený).
 * @param reset_value Hodnota po dvojkliku; mimo rozsah min až max (UI_SLIDER_NO_RESET) = dvojklik nic nedělá.
 * @return true = hodnota se změnila.
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 */
bool ui_slider_float(const char *id, float *value, float min, float max, const char *fmt, float reset_value);

/**
 * @brief Posuvník jako ui_slider_float(), jehož hodnota jde jen po násobcích kroku.
 *
 * Pro aplikaci, která bere jen násobky: tažení, šipky i zápis číslem dají
 * vždy `min + n * step`, takže pole nikdy neukáže hodnotu, která neplatí.
 * Krajní hodnoty @p min a @p max jsou dosažitelné vždy, i když @p max na
 * krok nevychází. Hodnotu od volajícího posuvník nezaokrouhlí, dokud ji
 * uživatel nezmění; šipka z ní jde na nejbližší násobek ve svém směru.
 *
 * @param id          Řetězec pro ID prvku.
 * @param value       Hodnota, viz ui_slider_float().
 * @param min         Nejmenší hodnota; od ní se krok počítá.
 * @param max         Největší hodnota (větší než min).
 * @param step        Krok hodnoty; <= 0 = bez kroku, jako ui_slider_float().
 * @param fmt         Formát hodnoty, viz ui_slider_float(); má mít dost míst, aby šel krok zobrazit přesně.
 * @param reset_value Hodnota po dvojkliku, viz ui_slider_float(); nastaví se přesně, na krok se nezaokrouhlí.
 * @return true = hodnota se změnila.
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 */
bool ui_slider_float_step(const char *id, float *value, float min, float max, float step, const char *fmt, float reset_value);

/**
 * @brief Posuvník jako ui_slider_float() se značkou na drážce a s přichycením tažení ke značce.
 *
 * Pod drážkou je na hodnotě @p mark_value krátká svislá značka. Tažení
 * myší, které vyjde nejvýš @p snap_range od značky, dá přesně
 * @p mark_value (klávesnice krokuje volně).
 *
 * @param id          Řetězec pro ID prvku.
 * @param value       Hodnota, viz ui_slider_float().
 * @param min         Nejmenší hodnota.
 * @param max         Největší hodnota (větší než min).
 * @param fmt         Formát hodnoty, viz ui_slider_float().
 * @param reset_value Hodnota po dvojkliku, viz ui_slider_float().
 * @param mark_value  Hodnota značky (uvnitř rozsahu).
 * @param snap_range  Šířka pásma přichycení na každou stranu od značky; 0 = bez přichycení.
 * @return true = hodnota se změnila.
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 */
bool ui_slider_float_mark(const char *id, float *value, float min, float max, const char *fmt, float reset_value,
                          float mark_value, float snap_range);

/**
 * @brief Nastaví nejmenší šířku pole hodnoty pro příští posuvník (ui_slider_int(), ui_slider_float()).
 *
 * Posuvníky s různým formátem hodnoty pod sebou tak dostanou stejně
 * široké pole hodnoty, a tím společné hrany drážek i polí. Platí pro
 * jeden posuvník; pole užší, než hodnoty potřebují, se nenastaví.
 *
 * @param width_px Šířka pole hodnoty v pixelech; <= 0 = bez vlivu.
 * @pre Uvnitř okna, před voláním posuvníku.
 */
void ui_slider_set_next_value_width(float width_px);

/**
 * @brief Číselné pole s tlačítky - a +; vpravo volitelný text rozsahu vedlejší barvou.
 *
 * Pole (neproporcionální písmo) a obě tlačítka tvoří jeden prvek se
 * společným okrajem; šířka pole je podle nejširší z hodnot min a max
 * (šířku položky od volajícího prvek nepoužívá). Ruční zápis se do
 * @p value zapíše až po dokončení pole (Enter, Tab, klik jinam) a teprve
 * tehdy se ořízne do rozsahu; Esc zápis zahodí, prázdné nebo nečíselné
 * pole hodnotu nemění. Tlačítka mění hodnotu o @p step v mezích rozsahu
 * a při držení krok opakují.
 *
 * @param id         Řetězec pro ID prvku.
 * @param value      Hodnota; mimo rozsah se zobrazí tak, jak je, a ořízne ji až zásah uživatele.
 * @param min        Nejmenší hodnota.
 * @param max        Největší hodnota (>= min).
 * @param step       Krok tlačítek (>= 1).
 * @param range_hint Text za polem (UI_FONT_SMALL, vedlejší barva), např. "1024 - 65535"; NULL nebo prázdný = nic.
 * @return true = hodnota se změnila.
 * @pre Uvnitř okna; @p id a @p value nejsou NULL.
 */
bool ui_stepper_int(const char *id, int *value, int min, int max, int step, const char *range_hint);

/**
 * @brief Otevře lištu záložek oddílů.
 *
 * Skladba (tělo záložky se kreslí mezi ui_tabs_begin() a ui_tabs_end()):
 * @code
 *   if (ui_tabs_begin("videorec_tabs")) {
 *       if (ui_tab(_L("General")))  { ui_tabs_body_begin("general");  ...; ui_tabs_body_end(); }
 *       if (ui_tab(_L("Markers")))  { ui_tabs_body_begin("markers");  ...; ui_tabs_body_end(); }
 *       ui_tabs_end();
 *   }
 * @endcode
 *
 * Lišta leží přes zbývající šířku obsahu okna a má výšku UI_TAB_H; pod
 * ní je linka. Záložka je text, aktivní má hlavní barvu textu a akcentní
 * linku. Zvolená záložka se pamatuje podle ID lišty po dobu běhu programu.
 *
 * Klávesnice: zastávkou klávesy Tab je jen aktivní záložka (z ní Tab
 * pokračuje do těla); při jejím fokusu šipky vlevo a vpravo přepínají
 * záložky. Nevybrané záložky reagují jen na myš.
 *
 * Tělo všech záložek má vyhrazenou plochu největší z nich, takže okno
 * s automatickou velikostí při přepnutí záložky rozměr nemění. Velikost
 * těla nevybrané záložky se zjistí tak, že ui_tab() pro ni v prvním snímku
 * lišty (a po změně měřítka UI nebo popisků) vrátí true a
 * ui_tabs_body_begin() její obsah vykreslí skrytě: oříznutý, zakázaný,
 * bez vlivu na rozvržení. Vyhrazená plocha se za běhu okna jen zvětšuje;
 * znovu se měří po zavření a otevření okna.
 *
 * @param id Řetězec pro ID lišty; v aplikaci jedinečný (podle něj cílí ui_tabs_request_select()).
 * @return true = lišta je otevřená a volající MUSÍ zavolat ui_tabs_end();
 *         false = okno se nekreslí, nic se neotevřelo.
 * @pre Uvnitř okna; lišty se nevnořují.
 */
bool ui_tabs_begin(const char *id);

/**
 * @brief Přidá záložku do otevřené lišty.
 *
 * @param label Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @return true = volající má vykreslit tělo záložky, a to uvnitř
 *         ui_tabs_body_begin() / ui_tabs_body_end(): záložka je aktivní,
 *         nebo se její tělo v tomto snímku měří (kreslí se skrytě).
 * @pre Mezi ui_tabs_begin() a ui_tabs_end(); nejvýš UI_TABS_MAX záložek.
 */
bool ui_tab(const char *label);

/**
 * @brief Označí záložku naposledy přidanou ui_tab() značkou chyby: tečkou barvy UI_COL_RED vpravo nahoře u popisku.
 *
 * Pro formulář, jehož neplatné pole leží na jiné než zvolené záložce.
 * Značka nemění šířku záložky ani změřené rozměry těl.
 *
 * @pre Hned po ui_tab() (před ui_tabs_body_begin() nebo po ui_tabs_body_end() téže záložky).
 */
void ui_tab_mark_error(void);

/**
 * @brief Uzavře lištu záložek a vyhradí pod ní plochu těla o velikosti největší záložky.
 * @pre ui_tabs_begin() vrátila true.
 * @post Kurzor okna je pod plochou těla; poslední položkou ImGui je plocha těla.
 */
void ui_tabs_end(void);

/**
 * @brief Začne tělo záložky, pro kterou ui_tab() právě vrátila true.
 *
 * Kurzor přesune pod lištu (mezera UI_GROUP_GAP). Tělo nevybrané záložky
 * se kreslí skrytě jen kvůli změření (viz ui_tabs_begin()); prvky v něm
 * nereagují na vstup a nic se z nich neukáže.
 *
 * @param id Řetězec pro ID těla (ImGui::PushID()).
 * @pre Hned po ui_tab(), která vrátila true; těla se nevnořují.
 * @post Volající MUSÍ zavolat ui_tabs_body_end().
 */
void ui_tabs_body_begin(const char *id);

/**
 * @brief Uzavře tělo záložky a započte jeho velikost do plochy vyhrazené pro všechna těla.
 * @pre Předcházelo párové ui_tabs_body_begin().
 */
void ui_tabs_body_end(void);

/**
 * @brief Je tělo, které se právě kreslí, skryté (jen se měří)?
 *
 * Pro obsah, jehož vykreslení má vedlejší účinek (čtení zařízení): ve
 * skrytém průchodu ho lze nahradit prvkem stejné velikosti.
 *
 * @return true = mezi ui_tabs_body_begin() a ui_tabs_body_end() nevybrané záložky.
 */
bool ui_tabs_body_hidden(void);

/**
 * @brief Požádá o přepnutí lišty záložek na danou záložku při jejím příštím vykreslení.
 *
 * Pro kód mimo okno (prohlídka oken, testy). Platí jedna žádost; další
 * volání ji přepíše.
 *
 * @param id    Řetězec ID lišty, stejný jako u ui_tabs_begin(); NULL žádost zruší.
 * @param index Index záložky od 0; mimo rozsah se ořízne na poslední záložku.
 */
void ui_tabs_request_select(const char *id, int index);

/**
 * @brief Lišta záložek bez těl: jen přepíná, obsah kreslí volající pod ní.
 *
 * Pro okno, jehož záložka vyplňuje zbytek okna tabulkou (tělo se nedá
 * změřit a plocha se nevyhrazuje). Vzhled, klávesnice a
 * ui_tabs_request_select() jako u ui_tabs_begin(). Pod lištou je mezera
 * UI_GROUP_GAP.
 *
 * @param id     Řetězec pro ID lišty; v aplikaci jedinečný.
 * @param labels Popisky záložek (tvar z _L()).
 * @param count  Počet záložek, 1 až UI_TABS_MAX.
 * @return Index zvolené záložky (platí pro obsah kreslený v tomto snímku); 0, když se okno nekreslí.
 * @pre Uvnitř okna; lišty se nevnořují.
 */
int ui_tabs_bar(const char *id, const char *const *labels, int count);

/** @brief Značka u jména záložky (tečka vpravo nahoře u popisku). */
typedef enum {
    UI_TAB_MARK_NONE = 0, /**< Bez značky. */
    UI_TAB_MARK_ACCENT,   /**< Tečka barvy UI_COL_ACCENT: na záložce je zapnuté něco, co platí i mimo ni. */
    UI_TAB_MARK_ERROR     /**< Tečka barvy UI_COL_RED: na záložce je neplatné pole. */
} en_UI_TAB_MARK;

/**
 * @brief Označí záložku naposledy přidanou ui_tab() značkou stavu.
 *
 * Značka nemění šířku záložky ani změřené rozměry těl. ui_tab_mark_error()
 * je totéž s UI_TAB_MARK_ERROR.
 *
 * @param mark Značka; UI_TAB_MARK_NONE = nic.
 * @pre Hned po ui_tab() (před ui_tabs_body_begin() nebo po ui_tabs_body_end() téže záložky).
 */
void ui_tab_mark(en_UI_TAB_MARK mark);

/**
 * @brief Lišta záložek bez těl jako ui_tabs_bar() se značkami stavu u jmen záložek.
 *
 * @param id     Řetězec pro ID lišty; v aplikaci jedinečný.
 * @param labels Popisky záložek (tvar z _L()).
 * @param count  Počet záložek, 1 až UI_TABS_MAX.
 * @param marks  Značky záložek (count položek); NULL = žádné.
 * @return Index zvolené záložky; 0, když se okno nekreslí.
 * @pre Jako ui_tabs_bar().
 */
int ui_tabs_bar_marked(const char *id, const char *const *labels, int count, const en_UI_TAB_MARK *marks);

/**
 * @brief Šířka lišty záložek, do které se vejdou všechny popisky.
 * @param labels Přeložené popisky záložek (část od "##" se nepočítá).
 * @param count  Počet záložek.
 * @return Šířka v pixelech.
 * @pre Uvnitř snímku ImGui; měří se současným písmem.
 */
float ui_tabs_fit_width(const char *const *labels, int count);

/**
 * @brief Ukazatel úrovně ze segmentů.
 *
 * Prvek má výšku řádku UI_CONTROL_H (segmenty výšky UI_METER_H jsou
 * svisle vystředěné), takže jde klást do řádku za posuvník. Počet
 * segmentů se řídí šířkou. Rozsvícený je podíl @p level segmentů,
 * zaokrouhleno na nejbližší celý; segmenty od podílu @p warn_from výše svítí
 * jantarově (UI_COL_AMBER), ostatní zeleně (UI_COL_GREEN), zhasnuté mají
 * barvu UI_COL_BORDER. Prvek není interaktivní; tooltip mu dá ui_tooltip().
 *
 * @param id            Řetězec pro ID prvku (vyhrazeno; prvek vstup nezpracovává). Smí být NULL.
 * @param level         Úroveň 0 až 1 (mimo rozsah se ořízne).
 * @param warn_from     Podíl šířky 0 až 1, od kterého jsou segmenty jantarové; hodnota nad 1 = bez jantarových.
 * @param width_logical Šířka v logických px; 0 = šířka položky (ImGui::SetNextItemWidth()), bez ní UI_METER_DEFAULT_W.
 * @pre Uvnitř okna.
 */
void ui_level_meter(const char *id, float level, float warn_from, float width_logical);

/**
 * @brief Přepínací tlačítko s ikonou: čtverec o straně UI_CONTROL_H.
 *
 * Vypnutý stav kreslí @p icon_off na ploše běžného tlačítka, zapnutý
 * @p icon_on na ploše UI_COL_SELECTED s akcentní linkou dole; stav je
 * tedy poznat z ikony i bez barvy. Bez písma ikon se místo ikony kreslí
 * prázdný, nebo vyplněný čtvereček.
 *
 * @param id       Řetězec pro ID prvku.
 * @param icon_off Kód ikony vypnutého stavu (ICON_LC_*).
 * @param icon_on  Kód ikony zapnutého stavu; má se od @p icon_off lišit.
 * @param state    Stav; klik (mezerník, Enter při fokusu) ho obrátí. Nesmí být NULL.
 * @param tooltip  Přeložený tooltip (zalomený jako ui_tooltip()); NULL = žádný.
 * @return true = uživatel stav přepnul.
 * @pre Uvnitř okna.
 */
bool ui_icon_toggle(const char *id, const char *icon_off, const char *icon_on, bool *state, const char *tooltip);

/**
 * @brief Odkaz v textu: text v barvě odkazů, pod myší podtržení a kurzor ruky.
 *
 * Prvek bez rámečku a bez odsazení, plocha je jen text, výška je výška
 * řádku textu (ImGui::GetTextLineHeight()), takže řádek tabulky s odkazem
 * není vyšší než řádek s textem. Barva je ImGuiCol_TextLink stylu
 * (UI_COL_ACCENT_TEXT, ui_theme.cpp), stejná jako u odkazů na web
 * (ImGui::TextLinkOpenURL()); ty ale mají podtržení vždy. Podtržení se
 * kreslí pod myší a při stisku. Aktivuje se klikem i navigací klávesnicí
 * (Enter nebo mezerník na prvku s fokusem navigace), jako tlačítko.
 * Bublinu kreslí volající (ui_tooltip_show() po prvku).
 *
 * @param label Text odkazu; může obsahovat "##" s příponou ID. NULL = nic.
 * @return true = odkaz byl v tomto snímku aktivován.
 * @pre Uvnitř okna.
 */
bool ui_link(const char *label);

/**
 * @brief [test] Obdélník odkazu ui_link() kresleného s podtržením v posledním započatém snímku.
 *
 * Volá se po ImGui::EndFrame() (nebo uvnitř snímku): snímek je ten, jehož
 * číslo má právě ImGuiContext::FrameCount.
 *
 * @return (x0, y0, x1, y1) v souřadnicích obrazovky; nulový, když v tom snímku žádný odkaz podtržení neměl.
 */
ImVec4 ui_link_test_underlined_rect(void);

/**
 * @brief Klávesový štítek: text zkratky v rámečku (UI_FONT_SMALL, vedlejší barva).
 *
 * Štítek je svisle vystředěný na řádek textu základního písma, takže jde
 * klást za text i za prvek přes ImGui::SameLine(). Na macOS ukáže místo
 * "Ctrl" znak ⌘ (ui_shortcut_text()).
 *
 * @param keys Text zkratky, např. "Alt+F"; NULL nebo prázdný = nic.
 * @pre Uvnitř okna.
 */
void ui_keycap(const char *keys);

/**
 * @brief Řádek nápovědy: klávesový štítek a za ním text (UI_FONT_SMALL, vedlejší barva).
 *
 * Text se zalamuje na pravý okraj obsahu okna; další řádky začínají pod
 * začátkem textu, ne pod štítkem.
 *
 * @param keys Text zkratky; NULL nebo prázdný = jen text.
 * @param text Přeložený text; NULL nebo prázdný = jen štítek.
 * @pre Uvnitř okna.
 */
void ui_hint_keycap(const char *keys, const char *text);

/**
 * @brief Pole cesty jen pro čtení s tlačítkem "Browse...".
 *
 * Vypadá a zkracuje text jako ui_path_field(); text jde označit
 * a zkopírovat, ale ne změnit (cestu určuje jen výběr souboru).
 *
 * @param id             Řetězec pro ID prvku.
 * @param text           Zobrazená cesta (UTF-8, ukončená nulou); nemění se.
 * @param placeholder    Zástupný text prázdného pole (přeložený); NULL = žádný.
 * @param browse_clicked Výstup: true, když bylo v tomto snímku stisknuto tlačítko. NULL = pole bez tlačítka.
 * @pre Uvnitř okna; @p id a @p text nejsou NULL.
 */
void ui_path_field_readonly(const char *id, const char *text, const char *placeholder, bool *browse_clicked);

/**
 * @brief Řada přepínacích štítků stejné šířky s neproporcionálním textem.
 *
 * Každý štítek je samostatný přepínač: klik (při fokusu mezerník nebo
 * Enter) obrátí states[i]. Zapnutý štítek má plochu UI_COL_SELECTED,
 * akcentní okraj, hlavní barvu textu a akcentní linku u spodní hrany
 * (stav je poznat i bez barvy); vypnutý je bez plochy, s okrajem
 * UI_COL_BORDER_CONTROL a vedlejší barvou textu.
 *
 * Štítky mají výšku UI_CONTROL_H a šířku nejširšího popisku s okraji
 * UI_CHIP_PAD_X, nejméně UI_CONTROL_H. Bez ImGui::SetNextItemWidth() mají
 * mezi sebou mezeru UI_ROW_GAP; se zadanou šířkou (řádek formuláře) se
 * rozloží tak, že první začíná na levé a poslední končí na pravé hraně
 * (mezera nejméně UI_ROW_GAP, užší šířka přeteče doprava).
 *
 * Klávesnice: zastávkou klávesy Tab je první štítek, mezi štítky se
 * přechází šipkami (navigace ImGui).
 *
 * @param id     Řetězec pro ID řady.
 * @param labels Popisky štítků (nepřekládají se: čísla portů, zkratky).
 * @param states Stavy štítků, pole o @p count prvcích; mění se na místě.
 * @param count  Počet štítků, 1 až UI_CHIPS_MAX (přebytečné se nekreslí).
 * @return true = uživatel v tomto snímku přepnul některý štítek.
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 * @post Poslední položkou ImGui je celá řada.
 */
bool ui_toggle_chips(const char *id, const char *const *labels, bool *states, int count);

/**
 * @brief Řada přepínacích štítků jako ui_toggle_chips(), ve které jdou jednotlivé štítky zakázat.
 *
 * Zakázaný štítek se kreslí průhledností zakázaného stavu (jako uvnitř
 * ImGui::BeginDisabled()), na klik ani klávesnici nereaguje a jeho stav
 * se nemění; ostatní štítky řady fungují dál. Šířka, rozestupy a vzhled
 * jsou stejné jako u ui_toggle_chips() (všechny štítky stejně široké,
 * i zakázané).
 *
 * @param id            Řetězec pro ID řady.
 * @param labels        Popisky štítků (nepřekládají se: zkratky).
 * @param states        Stavy štítků, pole o @p count prvcích; mění se na místě.
 * @param count         Počet štítků, 1 až UI_CHIPS_MAX.
 * @param disabled_mask Bit i = štítek i je zakázaný; 0 = jako ui_toggle_chips().
 * @return true = uživatel v tomto snímku přepnul některý (povolený) štítek.
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 * @post Poslední položkou ImGui je celá řada.
 */
bool ui_toggle_chips_ex(const char *id, const char *const *labels, bool *states, int count, unsigned int disabled_mask);

/**
 * @brief Šířka řady přepínacích štítků s mezerami UI_ROW_GAP.
 * @param labels Popisky štítků.
 * @param count  Počet štítků.
 * @return Šířka v pixelech.
 * @pre Uvnitř snímku ImGui (měří se neproporcionálním písmem současné velikosti).
 */
float ui_toggle_chips_fit_width(const char *const *labels, int count);

/**
 * @brief Svázaná dvojice polí pro jednu hodnotu 0 až @p max: hexadecimální s předponou "0x" uvnitř pole a desítkové.
 *
 * Obě pole ukazují touž hodnotu (hex doplněnou nulami na počet číslic
 * největší hodnoty, velkými písmeny). Zápis do jednoho pole mění hodnotu
 * hned při psaní, druhé pole ji tedy hned ukazuje. Hodnota předaná
 * volajícímu je vždy v rozsahu: text nad rozsah dává při psaní @p max,
 * rozepsaný text ale zůstává, jak ho uživatel napsal, a přepíše se
 * oříznutou hodnotou až po dokončení pole (Enter, Tab, klik jinam). Esc
 * vrátí hodnotu z doby před úpravou. Prázdné pole znamená 0. Hex pole
 * přijímá jen hexadecimální číslice (malá písmena převádí na velká),
 * desítkové jen číslice.
 *
 * Šířka polí je podle počtu číslic největší hodnoty (šířku položky od
 * volajícího prvek nepoužívá); když se @p max mění s jinou hodnotou okna,
 * drží šířku ui_hexdec_set_next_layout_max().
 *
 * @param id    Řetězec pro ID prvku.
 * @param value Hodnota; nad @p max se zobrazí tak, jak je, a ořízne ji až zásah uživatele.
 * @param max   Největší hodnota.
 * @return true = hodnota se v tomto snímku změnila.
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 * @post Poslední položkou ImGui je celá dvojice.
 */
bool ui_hexdec_field(const char *id, unsigned int *value, unsigned int max);

/**
 * @brief Nastaví příštímu ui_hexdec_field() hodnotu, podle které se počítá šířka polí a počet hex číslic.
 *
 * Pro pole, jehož největší hodnota se mění (velikost závislá na
 * počátku): šířka se drží podle největší možné hodnoty. Platí pro jedno
 * volání.
 *
 * @param layout_max Hodnota určující šířku; 0 = bez vlivu.
 */
void ui_hexdec_set_next_layout_max(unsigned int layout_max);

/**
 * @brief Šířka dvojice polí ui_hexdec_field() pro danou největší hodnotu.
 * @param layout_max Největší hodnota (určuje počet číslic).
 * @return Šířka v pixelech včetně mezery mezi poli.
 * @pre Uvnitř snímku ImGui.
 */
float ui_hexdec_field_width(unsigned int layout_max);

/**
 * @brief Malé hex pole pevného počtu číslic bez předpony.
 *
 * Pro sloupec nebo řádek, jehož popisek říká, že jde o hex. Hodnota se
 * kreslí doplněná nulami na @p digits číslic, velkými písmeny; pole víc
 * číslic nepřijme. Hodnota se mění hned při psaní, Esc vrátí hodnotu
 * z doby před úpravou, prázdné pole znamená 0.
 *
 * @param id     Řetězec pro ID prvku.
 * @param value  Hodnota 0 až 16^digits - 1 (větší se kreslí celá a zkrátí ji až zásah uživatele).
 * @param digits Počet číslic, 1 až 8.
 * @return true = hodnota se v tomto snímku změnila.
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 */
bool ui_hex_field(const char *id, unsigned int *value, int digits);

/**
 * @brief Hex pole pevného počtu číslic s předponou "0x" uvnitř pole (vedlejší barvou).
 *
 * Pro pole, jehož popisek neříká, že jde o hex. Jinak se chová jako ui_hex_field().
 *
 * @param id     Řetězec pro ID prvku.
 * @param value  Hodnota.
 * @param digits Počet číslic, 1 až 8.
 * @return true = hodnota se v tomto snímku změnila.
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 */
bool ui_hex_field_prefixed(const char *id, unsigned int *value, int digits);

/**
 * @brief Malé desítkové pole pro hodnotu 0 až @p max, šířky podle počtu číslic @p max.
 *
 * Chová se jako desítková polovina ui_hexdec_field(): hodnota volajícího
 * je vždy v rozsahu, rozepsaný text se ořízne po dokončení pole.
 *
 * @param id    Řetězec pro ID prvku.
 * @param value Hodnota.
 * @param max   Největší hodnota.
 * @return true = hodnota se v tomto snímku změnila.
 * @pre Uvnitř okna; ukazatele nejsou NULL.
 */
bool ui_dec_field(const char *id, unsigned int *value, unsigned int max);

/**
 * @brief Řádek "jméno hodnota" informačního pásu: UI_FONT_SMALL, jméno vedlejší barvou.
 *
 * Řádky kreslené po sobě (ve stejném okně a pod stejným zásobníkem ID)
 * mají hodnoty ve společném sloupci: jeho poloha je podle nejširšího
 * jména z minulého snímku (první snímek okna může mít sloupec užší).
 * Mezi řádky je mezera UI_INFO_ROW_GAP.
 *
 * @param name  Přeložené jméno údaje; NULL = prázdné.
 * @param value Hodnota; NULL = prázdná.
 * @param mono  true = hodnota neproporcionálním písmem (čísla, adresy).
 * @pre Uvnitř okna.
 */
void ui_info_row(const char *name, const char *value, bool mono);

/**
 * @brief Otevře tabulku se společným stylem (obal ImGui::BeginTable()).
 *
 * Záhlaví (ui_table_headers()) má plochu UI_COL_RAISED a text UI_FONT_SMALL
 * vedlejší barvou; řádky jsou jemně pruhované (lichý UI_COL_CARD), dělí
 * je linka UI_COL_BORDER a tabulku rámuje okraj téže barvy. Řádek
 * s ovládacím prvkem má výšku UI_TABLE_ROW_H. Uvnitř platí rozestupy
 * ui_layout_push(), takže pole mají výšku UI_CONTROL_H.
 *
 * Sloupce nastavuje volající přes ImGui::TableSetupColumn() hned po
 * otevření (výchozí šířka podle obsahu, ImGuiTableFlags_SizingFixedFit;
 * sloupec s ImGuiTableColumnFlags_WidthStretch vyplní zbytek).
 *
 * @param id      Řetězec pro ID tabulky.
 * @param columns Počet sloupců (>= 1).
 * @return true = tabulka je otevřená a volající MUSÍ zavolat ui_table_end();
 *         false = nekreslí se, ui_table_end() se volat nesmí.
 * @pre Uvnitř okna; tabulky ui_table se nevnořují.
 */
bool ui_table_begin(const char *id, int columns);

/**
 * @brief Otevře tabulku jako ui_table_begin() s danou výškou řádku.
 *
 * Pro tabulku s mnoha řádky, která se s výškou UI_TABLE_ROW_H nevejde na
 * obrazovku. Řádek s ovládacím prvkem není nikdy nižší než UI_CONTROL_H
 * (UI_TABLE_ROW_DENSE_H: prvky na sebe navazují, dělí je jen linka řádku).
 *
 * @param id           Řetězec pro ID tabulky.
 * @param columns      Počet sloupců (>= 1).
 * @param row_h_logical Výška řádku v logických px (UI_TABLE_ROW_H, UI_TABLE_ROW_DENSE_H).
 * @return Jako ui_table_begin().
 * @pre Jako ui_table_begin().
 */
bool ui_table_begin_ex(const char *id, int columns, float row_h_logical);

/**
 * @brief Vykreslí řádek záhlaví ze jmen sloupců daných ImGui::TableSetupColumn().
 * @pre Po ui_table_begin() a nastavení sloupců, před prvním řádkem.
 */
void ui_table_headers(void);

/**
 * @brief Začne další řádek tabulky; buňku volí volající přes ImGui::TableSetColumnIndex().
 * @pre Uvnitř otevřené tabulky.
 */
void ui_table_row(void);

/**
 * @brief Text buňky tabulky svisle vystředěný na výšku ovládacího prvku.
 * @param text      Text; NULL = nic.
 * @param mono      true = neproporcionálním písmem.
 * @param secondary true = vedlejší barvou.
 * @pre Uvnitř buňky otevřené tabulky.
 */
void ui_table_text(const char *text, bool mono, bool secondary);

/**
 * @brief Uzavře tabulku otevřenou ui_table_begin().
 * @pre ui_table_begin() vrátila true.
 */
void ui_table_end(void);

/**
 * @brief Kontrolka stavu: kruh o průměru UI_LED_SIZE svisle vystředěný na řádek textu základního písma.
 *
 * Ve stavu UI_STATUS_IDLE je to dutý kroužek vedlejší barvou, v ostatních
 * plný kruh v barvě stavu (zelená, jantarová, červená): klid se tedy liší
 * tvarem, ne jen barvou. Text za kontrolku se klade přes ImGui::SameLine().
 *
 * @param status Zobrazený stav.
 * @pre Uvnitř okna.
 */
void ui_led(en_UI_STATUS status);

/**
 * @brief Nakreslí kontrolku stavu (vzhled jako ui_led()) do čtverce, bez položky ImGui.
 *
 * Pro prvky, které kreslí kontrolku do vlastní plochy (stavový pruh,
 * stavový řádek s kontrolkou).
 *
 * @param dl     Seznam kreslení.
 * @param min    Levý horní roh čtverce.
 * @param d      Strana čtverce (průměr kontrolky) v pixelech.
 * @param status Stav: UI_STATUS_IDLE = dutý kroužek, jinak plný kruh v barvě stavu.
 * @pre Uvnitř snímku ImGui.
 */
void ui_led_draw(ImDrawList *dl, ImVec2 min, float d, en_UI_STATUS status);

/**
 * @brief Přepne v seznamu kreslení vzorkování textur na nejbližší bod (ostré pixely).
 *
 * Renderer ImGui od 1.92.8 vzorkuje textury vlastním samplerem (OpenGL3
 * přes glBindSampler(), SDLRenderer3 přes SDL_SetTextureScaleMode()), který
 * má přednost před filtrem nastaveným na textuře (glTexParameteri()
 * s GL_NEAREST). Textury, které se mají zvětšovat bez vyhlazení (znaky,
 * obrazovka v editorech CG a PCG), proto musí kreslení obalit dvojicí
 * ui_draw_sampler_nearest_begin() a ui_draw_sampler_nearest_end().
 *
 * Do @p dl vloží příkaz platform_io.DrawCallback_SetSamplerNearest. Když ho
 * renderer nenabízí (NULL, např. bez backendu v testech), nevloží nic.
 *
 * @param dl Seznam kreslení, do kterého se pak kreslí textura.
 * @pre Uvnitř snímku ImGui, renderer (je-li) inicializovaný.
 * @post Příkazy vložené do @p dl až do ui_draw_sampler_nearest_end() renderer
 *       kreslí se vzorkováním nejbližšího bodu.
 */
void ui_draw_sampler_nearest_begin(ImDrawList *dl);

/**
 * @brief Vrátí v seznamu kreslení vzorkování textur na výchozí lineární.
 *
 * Párová funkce k ui_draw_sampler_nearest_begin(); vkládá
 * platform_io.DrawCallback_SetSamplerLinear, když ho renderer nabízí.
 *
 * @param dl Týž seznam kreslení jako u ui_draw_sampler_nearest_begin().
 * @pre Uvnitř snímku ImGui.
 * @post Další příkazy v @p dl se vzorkují lineárně (výchozí stav rendereru).
 */
void ui_draw_sampler_nearest_end(ImDrawList *dl);

/**
 * @brief Stavový pruh ovladače: karta přes zbývající šířku obsahu okna, výška UI_STATUS_STRIP_H.
 *
 * Vlevo kontrolka (jako ui_led()) a za ní @p label polotučně velikostí
 * UI_STATUS_LABEL_FONT v barvě stavu; vpravo @p value neproporcionálním
 * písmem velikosti UI_STATUS_VALUE_FONT hlavní barvou. Prvek text nemění:
 * verzálky dodává volající (ui_text_upper()). Popisek, který se nevejde
 * vlevo od hodnoty, se zkrátí výpustkou.
 *
 * @param status Zobrazený stav (kontrolka a barva popisku).
 * @param label  Přeložený popisek stavu; NULL = prázdný.
 * @param value  Hodnota vpravo (čas); NULL nebo prázdná = nic.
 * @pre Uvnitř okna.
 * @post Poslední položkou ImGui je celý pruh.
 */
void ui_status_strip(en_UI_STATUS status, const char *label, const char *value);

/**
 * @brief Převede text na verzálky (UTF-8, podle pravidel g_utf8_strup()).
 *
 * Pro popisek stavového pruhu: do překladu jde běžný text, verzálky
 * vznikají až při kreslení.
 *
 * @param[out] buf  Výstup, vždy ukončený nulou (při nedostatku místa zkrácený na hranici znaku).
 * @param      size Velikost @p buf v bajtech (> 0).
 * @param      text Vstupní text; NULL = prázdný.
 */
void ui_text_upper(char *buf, int size, const char *text);

/**
 * @brief Tlačítko akce dané šířky a za ním klávesový štítek se zkratkou.
 *
 * Tlačítko má výšku UI_CONTROL_H; štítek (ui_keycap()) leží za ním
 * s mezerou UI_ROW_GAP na stejném řádku. Uvnitř ImGui::BeginDisabled() je
 * zakázané jen tlačítko: štítek se kreslí plnou barvou, zkratka je čitelná
 * i tehdy, když akce právě není dostupná.
 *
 * @param label    Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @param kind     Druh tlačítka.
 * @param width_px Šířka tlačítka v pixelech (ui_action_fit_width()); <= 0 = podle popisku.
 * @param shortcut Text zkratky, např. "Alt+O"; NULL nebo prázdný = bez štítku.
 * @return true = tlačítko bylo stisknuto.
 * @pre Uvnitř okna.
 * @post Poslední položkou ImGui je štítek, bez něj tlačítko.
 */
bool ui_action_button(const char *label, en_UI_BUTTON kind, float width_px, const char *shortcut);

/**
 * @brief Společná šířka tlačítek akcí: nejširší popisek s okraji, nejméně UI_ACTION_MIN_W.
 * @param labels Přeložené popisky (část od "##" se nepočítá); NULL položky se přeskočí.
 * @param count  Počet popisků.
 * @return Šířka v pixelech.
 * @pre Uvnitř snímku ImGui; měří se současným písmem.
 */
float ui_action_fit_width(const char *const *labels, int count);

/**
 * @brief Společná šířka tlačítek akcí pro řádky "tlačítko + zkratka", která se vejde do zbývající šířky obsahu okna.
 *
 * Vychází z ui_action_fit_width(); když by tlačítko s nejširším štítkem
 * zkratky přesáhlo zbývající šířku obsahu, šířku zmenší tak, aby řádek
 * skončil na pravém okraji obsahu (okno se delším překladem nerozšíří).
 *
 * @param labels         Přeložené popisky tlačítek.
 * @param label_count    Počet popisků.
 * @param shortcuts      Texty zkratek kreslených za tlačítky; smí být NULL.
 * @param shortcut_count Počet zkratek.
 * @return Šířka tlačítka v pixelech.
 * @pre Uvnitř okna, na začátku řádku (měří se zbývající šířka od kurzoru).
 */
float ui_action_row_width(const char *const *labels, int label_count, const char *const *shortcuts, int shortcut_count);

/**
 * @brief Šířka klávesového štítku, jak ho nakreslí ui_keycap().
 * @param keys Text zkratky; NULL nebo prázdný = 0.
 * @return Šířka v pixelech.
 * @pre Uvnitř snímku ImGui.
 */
float ui_keycap_width(const char *keys);

/**
 * @brief Cesta neproporcionálním písmem současné velikosti na jednom řádku.
 *
 * Cesta širší než @p max_width_px se zkrátí uprostřed: začátek, "..."
 * a konec, vždy po celých znacích UTF-8. Celá cesta je pak v bublině
 * (ui_tooltip()). Cesta, která se vejde, se kreslí beze změny a bublinu
 * nemá. Prázdná cesta zabere jen výšku řádku.
 *
 * @param path         Cesta (UTF-8); NULL = prázdná.
 * @param max_width_px Největší šířka v pixelech; <= 0 = zbývající šířka obsahu okna.
 * @pre Uvnitř okna.
 * @post Poslední položkou ImGui je vykreslený text.
 */
void ui_path_text(const char *path, float max_width_px);

/**
 * @brief Cesta jako ui_path_text() v dané barvě.
 * @param path         Cesta (UTF-8); NULL = prázdná.
 * @param max_width_px Největší šířka v pixelech; <= 0 = zbývající šířka obsahu okna.
 * @param col_token    Token barvy textu (UI_COL_*).
 * @pre Uvnitř okna.
 * @post Poslední položkou ImGui je vykreslený text.
 */
void ui_path_text_colored(const char *path, float max_width_px, unsigned int col_token);

/**
 * @brief Informační řádek jako ui_info_row() s hodnotou zalomenou na pravý okraj obsahu okna a s barvou podle stavu.
 *
 * Sloupec jmen sdílí s ui_info_row() a ui_info_row_path().
 *
 * @param name  Přeložené jméno údaje; NULL = prázdné.
 * @param value Hodnota; NULL = prázdná.
 * @param mono  true = hodnota neproporcionálním písmem.
 * @param tone  UI_STATUS_ERROR = barva textu chyby, UI_STATUS_WARN = jantarová, jinak hlavní barva textu.
 * @pre Uvnitř okna.
 * @post Poslední položkou ImGui je celý řádek.
 */
void ui_info_row_wrapped(const char *name, const char *value, bool mono, en_UI_STATUS tone);

/**
 * @brief Informační řádek s cestou: jméno jako u ui_info_row(), hodnota přes ui_path_text() do pravého okraje obsahu.
 * @param name Přeložené jméno údaje; NULL = prázdné.
 * @param path Cesta (UTF-8); NULL = prázdná.
 * @pre Uvnitř okna.
 * @post Poslední položkou ImGui je text cesty (bublinu jiného obsahu lze přidat přes ui_tooltip()).
 */
void ui_info_row_path(const char *name, const char *path);

/**
 * @brief Otevře tabulku hodnot: jméno vlevo, hodnota zarovnaná vpravo ke společné hraně, jednotka ve vlastním sloupci.
 *
 * Tabulka leží přes zbývající šířku obsahu okna. Sloupec jednotek je
 * u pravého okraje a má šířku nejširší z @p units; hodnoty končí
 * UI_VALUE_UNIT_GAP před ním (bez jednotek na pravém okraji). Řádky mají
 * výšku UI_VALUE_ROW_H a navazují bez mezery. Skupiny řádků odděluje
 * ui_value_table_divider().
 *
 * @param id         Řetězec pro ID tabulky (ImGui::PushID()).
 * @param units      Přeložené texty všech jednotek tabulky; smí být NULL při unit_count 0.
 * @param unit_count Počet jednotek; 0 = tabulka bez sloupce jednotek.
 * @return true = tabulka je otevřená a volající MUSÍ zavolat ui_value_table_end();
 *         false = okno se nekreslí, ui_value_table_end() se volat nesmí.
 * @pre Uvnitř okna; tabulky hodnot se nevnořují.
 */
bool ui_value_table_begin(const char *id, const char *const *units, int unit_count);

/**
 * @brief Řádek tabulky hodnot.
 *
 * Jméno se kreslí vedlejší barvou (při přetečení zkrácené výpustkou),
 * hodnota neproporcionálním písmem hlavní barvou, jednotka vedlejší barvou.
 *
 * @param name  Přeložené jméno; NULL = prázdné.
 * @param value Hodnota; NULL = prázdná.
 * @param unit  Jednotka; NULL = prázdná buňka.
 * @pre Mezi ui_value_table_begin() a ui_value_table_end().
 */
void ui_value_row(const char *name, const char *value, const char *unit);

/**
 * @brief Oddělovač skupin řádků tabulky hodnot: linka přes šířku tabulky s mezerou UI_ROW_GAP nad i pod.
 * @pre Mezi ui_value_table_begin() a ui_value_table_end().
 */
void ui_value_table_divider(void);

/**
 * @brief Uzavře tabulku hodnot.
 * @pre ui_value_table_begin() vrátila true.
 * @post Další prvek následuje s mezerou UI_ROW_GAP.
 */
void ui_value_table_end(void);

/**
 * @brief Tenký ukazatel průběhu přes zbývající šířku obsahu okna, výška UI_PROGRESS_THIN_H.
 *
 * Drážka má barvu UI_COL_RAISED, vyplněná část UI_COL_ACCENT. Prvek není interaktivní.
 *
 * @param fraction Podíl 0 až 1 (mimo rozsah se ořízne).
 * @pre Uvnitř okna.
 */
void ui_progress_thin(float fraction);

/**
 * @brief Číselné pole s kroky jako ui_stepper_int() s rychlým krokem a se zadanou šířkou pole.
 *
 * @param id             Řetězec pro ID prvku.
 * @param value          Hodnota, viz ui_stepper_int().
 * @param min            Nejmenší hodnota.
 * @param max            Největší hodnota (>= min).
 * @param step           Krok tlačítek (>= 1).
 * @param step_fast      Krok tlačítek při drženém Ctrl; <= 0 = jako @p step.
 * @param field_width_px Šířka textové části v pixelech (ui_stepper_field_width()); <= 0 = podle min a max.
 * @param range_hint     Text za polem (rozsah nebo jednotka); NULL nebo prázdný = nic.
 * @return true = hodnota se změnila.
 * @pre Uvnitř okna; @p id a @p value nejsou NULL.
 */
bool ui_stepper_int_ex(const char *id, int *value, int min, int max, int step, int step_fast, float field_width_px,
                       const char *range_hint);

/**
 * @brief Šířka textové části číselného pole s kroky pro daný rozsah.
 * @param min Nejmenší hodnota.
 * @param max Největší hodnota.
 * @return Šířka v pixelech (nejširší z obou hodnot s okraji, nejméně UI_STEPPER_FIELD_MIN_W).
 * @pre Uvnitř snímku ImGui.
 */
float ui_stepper_field_width(int min, int max);

/**
 * @brief Celková šířka číselného pole s kroky včetně tlačítek a textu za polem.
 * @param field_width_px Šířka textové části (ui_stepper_field_width()).
 * @param range_hint     Text za polem; NULL nebo prázdný = bez něj.
 * @return Šířka v pixelech.
 * @pre Uvnitř snímku ImGui.
 */
float ui_stepper_width(float field_width_px, const char *range_hint);

#ifdef __cplusplus
}

/**
 * @brief Řádek seznamu s výběrem: volitelná ikona, text, u vybraného akcentní pruh vlevo a zaškrtnutí vpravo.
 *
 * Řádek má výšku UI_LIST_ROW_H a šířku položky (bez
 * ImGui::SetNextItemWidth() zbývající šířku obsahu). Řádky na sebe
 * navazují bez mezery. Šipky nahoru a dolů posouvají fokus mezi řádky
 * (navigace ImGui), Enter nebo mezerník řádek s fokusem vybere. Ikona
 * zaškrtnutí je z písma ikon (ui_font_icons()); bez něj se nekreslí
 * a vybraný řádek značí plocha a pruh.
 *
 * @param id       Řetězec pro ID řádku (jedinečný v seznamu).
 * @param icon     Textura ikony; ImTextureID_Invalid = bez obrázku (místo zůstane, je-li icon_w > 0).
 * @param icon_w   Šířka ikony v logických px; 0 = řádek bez sloupce ikon.
 * @param icon_h   Výška ikony v logických px.
 * @param label    Přeložený text řádku; při přetečení se zkrátí výpustkou.
 * @param selected true = řádek je vybraný.
 * @return true = uživatel řádek zvolil (klik, Enter nebo mezerník); výběr si drží volající.
 * @pre Uvnitř okna; @p id není NULL.
 */
bool ui_list_row(const char *id, ImTextureID icon, float icon_w, float icon_h, const char *label, bool selected);

/**
 * @brief Šířka řádku seznamu, do které se vejde text bez zkrácení.
 * @param icon_w Šířka ikony v logických px; 0 = řádek bez sloupce ikon (jako u ui_list_row()).
 * @param label  Přeložený text řádku; NULL = prázdný.
 * @return Šířka v pixelech (okraje, ikona, text, místo pro zaškrtnutí).
 * @pre Uvnitř snímku ImGui; měří se současným písmem.
 */
float ui_list_row_fit_width(float icon_w, const char *label);

/**
 * @brief [test] Obdélníky částí naposledy kresleného číselného pole s kroky.
 *
 * @param[out] field Rám textové části; smí být NULL.
 * @param[out] minus Rám tlačítka -; smí být NULL.
 * @param[out] plus  Rám tlačítka +; smí být NULL.
 */
void ui_widgets_test_stepper_rects(ImVec4 *field, ImVec4 *minus, ImVec4 *plus);

/**
 * @brief [test] Obdélník naposledy kreslené záložky (ui_tab()).
 * @return Rám záložky (x0, y0, x1, y1) v souřadnicích obrazovky.
 */
ImVec4 ui_widgets_test_tab_rect(void);

/**
 * @brief [test] Značka, kterou dostala záložka naposledy kreslené lišty.
 * @param index Index záložky od 0.
 * @return Hodnota en_UI_TAB_MARK; UI_TAB_MARK_NONE pro index mimo rozsah.
 */
int ui_widgets_test_tab_mark(int index);

/**
 * @brief [test] Obdélníky částí naposledy kresleného posuvníku (ui_slider_int(), ui_slider_float()).
 *
 * @param[out] track Pásmo drážky (dráha středu jezdce je užší o UI_SLIDER_KNOB_R z obou stran); smí být NULL.
 * @param[out] box   Pole hodnoty; smí být NULL.
 */
void ui_widgets_test_slider_rects(ImVec4 *track, ImVec4 *box);

/**
 * @brief [test] Obdélníky částí naposledy kresleného pole cesty.
 *
 * @param[out] field  Rám textové části; smí být NULL.
 * @param[out] button Rám tlačítka (nulový u pole bez tlačítka); smí být NULL.
 * @param[out] text   Obdélník, do kterého se kreslil zkrácený text (levý
 *                    horní roh textu, pravá mez výpustky); nulový, když se
 *                    text vešel nebo se pole upravovalo. Smí být NULL.
 */
void ui_widgets_test_path_rects(ImVec4 *field, ImVec4 *button, ImVec4 *text);
/**
 * @brief [test] Obdélník štítku naposledy kreslené řady ui_toggle_chips().
 * @param index Index štítku od 0; mimo rozsah vrací nulový obdélník.
 * @return Rám štítku (x0, y0, x1, y1) v souřadnicích obrazovky.
 */
ImVec4 ui_widgets_test_chip_rect(int index);

/**
 * @brief [test] Obdélníky polí naposledy kresleného ui_hexdec_field().
 * @param[out] hex Rám hex pole včetně předpony; smí být NULL.
 * @param[out] dec Rám desítkového pole; smí být NULL.
 */
void ui_widgets_test_hexdec_rects(ImVec4 *hex, ImVec4 *dec);

/**
 * @brief [test] Levá hrana hodnoty naposledy kresleného ui_info_row().
 * @return Souřadnice x v pixelech obrazovky.
 */
float ui_widgets_test_info_value_x(void);

/**
 * @brief [test] Obdélníky naposledy kresleného ui_action_button().
 * @param[out] button Rám tlačítka; smí být NULL.
 * @param[out] keycap Rám štítku zkratky (nulový bez zkratky); smí být NULL.
 */
void ui_widgets_test_action_rects(ImVec4 *button, ImVec4 *keycap);

/**
 * @brief [test] Text, který naposledy nakreslil ui_path_text() (po případném zkrácení).
 * @return Řetězec platný do dalšího volání ui_path_text().
 */
const char *ui_widgets_test_path_text(void);

/**
 * @brief [test] Text bubliny, kterou v aktuálním snímku ImGui ukázal ui_tooltip() (nebo jiná bublina uikit).
 * @return Kopie textu platná do další bubliny; NULL = v tomto snímku žádná bublina uikit.
 * @pre Volat po kreslení snímku (mezi NewFrame() a příštím NewFrame()).
 */
const char *ui_widgets_test_tooltip_text(void);

/**
 * @brief [test] Obdélníky textů naposledy kresleného ui_value_row().
 * @param[out] value Obdélník hodnoty; smí být NULL.
 * @param[out] unit  Obdélník jednotky (nulová šířka bez jednotky); smí být NULL.
 */
void ui_widgets_test_value_row_rects(ImVec4 *value, ImVec4 *unit);
#endif

#endif /* UI_WIDGETS_H */
