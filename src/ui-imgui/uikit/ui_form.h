/**
 * @file   ui_form.h
 * @brief  Sdílené prvky formulářů: rozestupy z tokenů, formulář o dvou sloupcích, tlačítko, zaškrtávátko, patička dialogu.
 *
 * Globální styl ImGui je záměrně hustý (ui_theme.h). Formuláře si proto
 * výšku prvku a rozestupy nastavují samy z tokenů (ui_tokens.h):
 * ui_layout_push() dá prvkům ImGui výšku UI_CONTROL_H a rozestup UI_ROW_GAP,
 * ui_form_begin() a ui_dialog_footer_begin() ho volají samy.
 *
 * Skladba okna nastavení:
 * @code
 *   static const char *labels[] = { _("Mode"), _("File name") };
 *   if (ui_form_begin("snapshot", labels, 2)) {
 *       ui_form_section(_("Quick save"));
 *       ui_form_row(labels[0]);
 *       ImGui::Combo("##mode", ...);
 *       ui_form_row(labels[1]);
 *       ImGui::InputText("##name", ...);
 *       ui_form_hint(_("Without the extension."));
 *       ui_form_end();
 *   }
 *   const char *buttons[] = { _L("Cancel"), _L("OK") };
 *   ui_dialog_footer_begin(NULL, buttons, 2);
 *   if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) ...
 *   if (ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY)) ...
 *   ui_dialog_footer_end();
 * @endcode
 *
 * Všechny rozměry jsou v logických pixelech krát měřítko UI (ui_px()),
 * barvy z tokenů UI_COL_*. Zakázaný stav (ImGui::BeginDisabled()) prvky
 * kreslí průhledností stylu (style.DisabledAlpha) a na vstup nereagují.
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

#ifndef UI_FORM_H
#define UI_FORM_H

#ifdef __cplusplus
#include "libs/imgui/imgui.h"
#else
#include <stdbool.h>
#endif

/* ================================================================
 * Rozměry prvků formuláře v logických pixelech (na pixely převádí ui_px())
 * ================================================================ */

/** @brief Vodorovný vnitřní okraj textu v poli (pole, kombo, hodnota posuvníku). */
#define UI_CONTROL_PAD_X 8.0f
/** @brief Vodorovný vnitřní okraj popisku tlačítka s šířkou podle textu. */
#define UI_BUTTON_PAD_X 12.0f
/** @brief Tloušťka okraje prvku a oddělovací linky. */
#define UI_BORDER_W 1.0f
/** @brief Mezera mezi nejdelším popiskem formuláře a sloupcem prvků. */
#define UI_FORM_LABEL_GAP 16.0f
/** @brief Největší podíl šířky formuláře, který smí zabrat sloupec popisků; delší popisek se zalomí. */
#define UI_FORM_LABEL_MAX_FRAC 0.45f
/** @brief Nejmenší šířka textu popisku v úzkém formuláři (pod ni se sloupec popisků nezužuje). */
#define UI_FORM_LABEL_MIN_W 64.0f
/** @brief Nejmenší šířka sloupce prvků; užší formulář přeteče doprava (posuvník okna nebo širší okno). */
#define UI_FORM_CONTROL_MIN_W 160.0f
/** @brief Mezera mezi prvkem a nápovědou pod ním. */
#define UI_FORM_HINT_GAP 4.0f
/** @brief Mezera mezi nadpisem oddílu a linkou vpravo od něj. */
#define UI_FORM_SECTION_LINE_GAP 12.0f
/** @brief Prostrkání verzálek nadpisu oddílu jako podíl velikosti písma. */
#define UI_FORM_SECTION_TRACKING 0.08f
/** @brief Největší šířka okna, kterou ui_form_fit_window_width() navrhne; nad ni se popisky a texty zalamují nebo krátí. */
#define UI_FORM_WINDOW_MAX_W 760.0f
/** @brief Strana čtverce zaškrtávátka. */
#define UI_CHECKBOX_SIZE 18.0f
/** @brief Zaoblení rohů čtverce zaškrtávátka. */
#define UI_CHECKBOX_RADIUS 4.0f
/** @brief Nejmenší šířka tlačítka patičky dialogu. */
#define UI_FOOTER_BUTTON_MIN_W 88.0f
/** @brief Součet vodorovných okrajů tlačítka patičky (šířka = nejširší popisek + tato hodnota). */
#define UI_FOOTER_BUTTON_PAD_W 32.0f
/**
 * @brief Podíl bílé přimíchané do výplně hlavního tlačítka pod ukazatelem myši.
 * Malý, aby bílý text držel kontrast 4,5:1 i pod myší.
 */
#define UI_BUTTON_PRIMARY_HOVER_MIX 0.05f
/** @brief Poměr velikosti písma ikony ke straně jejího čtverce (kresba Lucide nevyplňuje celé em). */
#define UI_ICON_FONT_SCALE 1.2f

/**
 * @brief Druh tlačítka.
 */
typedef enum {
    UI_BUTTON_DEFAULT, /**< Běžné tlačítko: plocha UI_COL_RAISED, okraj UI_COL_BORDER_CONTROL. */
    UI_BUTTON_PRIMARY, /**< Hlavní akce okna: výplň UI_COL_ACCENT_FILL, text UI_COL_ON_ACCENT. Nejvýš jedno v okně. */
    UI_BUTTON_RUNNING, /**< Hlavní akce, která právě běží (stisk ji zastaví): výplň UI_COL_GREEN, text UI_COL_PANEL. */
    UI_BUTTON_DANGER   /**< Hlavní akce, která něco nevratně maže nebo nahrazuje: výplň UI_COL_RED_FILL, text UI_COL_ON_ACCENT.
                        *   V patičce dialogu Enter nedostává, viz ui_dialog_footer_button(). */
} en_UI_BUTTON;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Nastaví prvkům ImGui výšku a rozestupy z tokenů.
 *
 * Vloží na zásobník stylu `FramePadding` (výška pole, komba a posuvníku
 * ImGui vyjde přesně ui_px(UI_CONTROL_H); svislý okraj smí být o půl pixelu,
 * text se kreslí na celý pixel), `ItemSpacing` a `ItemInnerSpacing`
 * (ui_px(UI_ROW_GAP) v obou osách). Volání lze vnořovat.
 *
 * Formulář a patička dialogu si rozestupy nastavují samy; funkce je pro
 * prvky ImGui kreslené mimo ně (lišta, obsah okna mimo formulář).
 *
 * @pre UI vlákno, uvnitř okna ImGui; platné písmo je základní velikosti
 *      (výška se počítá z ImGui::GetFontSize()).
 * @post Na zásobníku stylu jsou tři položky; vyjme je ui_layout_pop().
 */
void ui_layout_push(void);

/**
 * @brief Vrátí styl nastavený ui_layout_push().
 * @pre Předcházelo párové ui_layout_push() ve stejném okně.
 */
void ui_layout_pop(void);

/**
 * @brief Nastaví svislou mezeru mezi spodní hranou předchozího řádku a příštím prvkem.
 *
 * Nahradí rozestup, který za předchozím prvkem nechal styl (ať byl
 * jakýkoli), danou mezerou. Na začátku obsahu okna (žádný předchozí prvek)
 * nedělá nic.
 *
 * @param logical_px Mezera v logických px (>= 0), např. UI_GROUP_GAP.
 * @pre Uvnitř okna, v běžném toku shora dolů (ne za ImGui::SameLine()).
 */
void ui_gap(float logical_px);

/**
 * @brief Otevře formulář o dvou sloupcích: popisek vlevo, ovládací prvek vpravo.
 *
 * Šířka formuláře je zbývající šířka obsahu okna. Sloupec popisků má šířku
 * nejdelšího popisku z @p labels + UI_FORM_LABEL_GAP, nejvýš
 * UI_FORM_LABEL_MAX_FRAC šířky formuláře (delší popisek se zalomí; text
 * popisku má vždy aspoň UI_FORM_LABEL_MIN_W). Zbytek je sloupec prvků,
 * nejméně UI_FORM_CONTROL_MIN_W: užší formulář přeteče doprava, sloupce se
 * nepřekryjí (okno s ImGuiWindowFlags_HorizontalScrollbar ukáže posuvník,
 * okno s automatickou velikostí se rozšíří).
 *
 * Uvnitř platí rozestupy ui_layout_push() a ID z @p id. Pole (textové
 * pole, kombo, pole cesty) mají uvnitř formuláře plochu UI_COL_CARD, pod
 * myší UI_COL_RAISED; okraj zůstává UI_COL_BORDER_CONTROL.
 *
 * @param id          Řetězec pro ID formuláře (ImGui::PushID()); NULL = "ui_form".
 * @param labels      Popisky všech řádků formuláře, už přeložené; smí být NULL při label_count 0.
 * @param label_count Počet popisků; 0 = formulář bez sloupce popisků.
 * @return true = formulář je otevřený a volající MUSÍ zavolat ui_form_end();
 *         false = okno se nekreslí (ImGui SkipItems), nic se neotevřelo a
 *         ui_form_end() se volat nesmí.
 * @pre Uvnitř okna; formuláře se nevnořují.
 */
bool ui_form_begin(const char *id, const char *const *labels, int label_count);

/**
 * @brief Řekne příštímu ui_form_begin(), jak široký sloupec prvků formulář potřebuje.
 *
 * Pro okno pevné šířky: sloupec popisků pak dostane zbytek šířky formuláře
 * (nejvýš šířku nejdelšího popisku, bez meze UI_FORM_LABEL_MAX_FRAC, a vždy
 * aspoň UI_FORM_LABEL_MIN_W pro text). Delší popisek se zalomí, prvky se
 * nezkrátí; krátké prvky naopak nechají dlouhý popisek na jednom řádku.
 * Platí pro jedno volání ui_form_begin().
 *
 * @param width_px Šířka, kterou potřebuje nejširší prvek formuláře, v pixelech; <= 0 = bez vlivu.
 * @pre Uvnitř okna, před ui_form_begin().
 */
void ui_form_set_next_control_need(float width_px);

/**
 * @brief Uzavře formulář: vrátí styl a ID.
 * @pre ui_form_begin() vrátila true.
 */
void ui_form_end(void);

/**
 * @brief Začne řádek formuláře s popiskem.
 *
 * Nakreslí popisek ve sloupci popisků (na účaří textu prvku, při přetečení
 * zalomený) a přesune kurzor na začátek sloupce prvků; další prvek dostane
 * šířku sloupce prvků (ImGui::SetNextItemWidth()). Další prvky téhož řádku
 * se přidávají přes ImGui::SameLine(); jejich šířku si volající dopočítá
 * z ui_form_control_width().
 *
 * @param label Přeložený popisek; NULL nebo prázdný = jako ui_form_row_nolabel().
 * @pre Uvnitř ui_form_begin() / ui_form_end(). Mimo formulář nedělá nic.
 * @post Poslední položkou ImGui je popisek (ImGui::GetItemRectMin() dá jeho levý horní roh).
 */
void ui_form_row(const char *label);

/**
 * @brief Začne řádek formuláře bez popisku: další prvek leží ve sloupci prvků a dostane jeho šířku.
 * @pre Uvnitř ui_form_begin() / ui_form_end(). Mimo formulář nedělá nic.
 */
void ui_form_row_nolabel(void);

/**
 * @brief Začne řádek formuláře přes celou šířku (bez sloupce popisků).
 *
 * Kurzor přesune na levou hranu formuláře; šířku dalšího prvku nenastavuje.
 * Slouží řádkům s vlastními sloupci (seznam zaškrtávátek s popisem).
 *
 * @pre Uvnitř otevřeného formuláře.
 */
void ui_form_row_wide(void);

/**
 * @brief Šířka okna formuláře, při které se popisky nezalomí a prvky nezkrátí.
 *
 * Počítá z nejdelšího popisku a z šířky, kterou potřebuje nejširší prvek
 * (ui_combo_fit_width(), ui_segmented_fit_width(), ...): sloupec popisků
 * se musí vejít do UI_FORM_LABEL_MAX_FRAC šířky formuláře a vedle něj
 * prvek; k tomu okraj okna UI_WINDOW_PAD z obou stran. Výsledek je nejméně
 * @p default_w a nejvýš UI_FORM_WINDOW_MAX_W. Určený pro `min_w` okna
 * s automatickou velikostí (st_UI_WINDOW_SPEC), aby delší překlad okno
 * rozšířil.
 *
 * @param default_w   Výchozí šířka okna v logických px.
 * @param labels      Popisky řádků formuláře (přeložené); smí být NULL.
 * @param label_count Počet popisků.
 * @param control_px  Šířka, kterou potřebuje nejširší prvek, v pixelech.
 * @return Šířka okna v logických px.
 * @pre UI vlákno, uvnitř snímku ImGui (měří se současným písmem; mimo okno je to základní písmo UI).
 */
float ui_form_fit_window_width(float default_w, const char *const *labels, int label_count, float control_px);

/**
 * @brief Oddělovací linka přes šířku obsahu okna s mezerou UI_GROUP_GAP nad i pod.
 * @pre Uvnitř okna, mimo formulář.
 */
void ui_divider(void);

/**
 * @brief Šířka sloupce prvků otevřeného formuláře.
 * @return Šířka v pixelech; 0 mimo formulář.
 */
float ui_form_control_width(void);

/**
 * @brief Nadpis oddílu formuláře: verzálky, UI_FONT_SMALL, vedlejší barva, vpravo linka k okraji formuláře.
 *
 * Před nadpisem je mezera UI_GROUP_GAP (ne na začátku formuláře), za ním
 * UI_ROW_GAP. Na verzálky se text převádí při kreslení (g_utf8_strup());
 * do překladu jde běžný text.
 *
 * @param caption Přeložený nadpis; NULL nebo prázdný = jen mezera a linka.
 * @pre Uvnitř ui_form_begin() / ui_form_end(). Mimo formulář nedělá nic.
 */
void ui_form_section(const char *caption);

/**
 * @brief Nadpis oddílu formuláře jako ui_form_section() s údajem na pravém konci linky.
 *
 * Údaj (UI_FONT_SMALL, vedlejší barva, bez převodu na verzálky) končí na
 * pravé hraně formuláře; linka vede od nadpisu k němu.
 *
 * @param caption Přeložený nadpis; NULL nebo prázdný = jen mezera a linka.
 * @param value   Text údaje, např. "512 kB"; NULL nebo prázdný = jako ui_form_section().
 * @pre Uvnitř ui_form_begin() / ui_form_end(). Mimo formulář nedělá nic.
 */
void ui_form_section_value(const char *caption, const char *value);

/**
 * @brief Nápověda pod prvkem: UI_FONT_SMALL, vedlejší barva, ve sloupci prvků, zalomená na jeho šířku.
 *
 * Od prvku nad sebou má mezeru UI_FORM_HINT_GAP.
 *
 * @param text Přeložený text; NULL nebo prázdný = nic.
 * @pre Uvnitř ui_form_begin() / ui_form_end(), po prvku řádku. Mimo formulář nedělá nic.
 */
void ui_form_hint(const char *text);

/**
 * @brief Nápověda přes celou šířku formuláře: jako ui_form_hint(), ale od levé hrany formuláře.
 *
 * Pro nápovědu k řádku přes celou šířku (ui_form_row_wide()), např. pod řadou tlačítek.
 *
 * @param text Přeložený text; NULL nebo prázdný = nic.
 * @pre Uvnitř ui_form_begin() / ui_form_end(), po prvku řádku. Mimo formulář nedělá nic.
 */
void ui_form_hint_wide(const char *text);

/**
 * @brief Nápověda přes celou šířku formuláře s vyhrazenou výškou: formulář neposkočí, když se text objeví, změní nebo zmizí.
 *
 * Kreslí @p text jako ui_form_hint_wide() a pod něj doplní prázdné místo do
 * výšky nejvyšší z variant (@p variants a @p text, každá zalomená na šířku
 * formuláře písmem nápovědy). Bez textu (NULL nebo prázdný) vyhradí stejnou
 * mezeru i výšku naprázdno. Volá se proto v každém snímku, i když není co
 * ukázat; varianty jsou všechny texty, které se na tom místě mohou objevit.
 *
 * Kreslený text zůstává posledním prvkem ImGui (ImGui::GetItemRectMin()
 * a spol. vrací jeho obdélník); bez textu se poslední prvek nemění.
 *
 * @param text          Přeložený text k nakreslení; NULL nebo prázdný = jen vyhrazené místo.
 * @param variants      Pole přeložených textů, podle kterých se měří výška; NULL = jen @p text. Prázdné položky se přeskočí.
 * @param variant_count Počet položek @p variants.
 * @pre Uvnitř ui_form_begin() / ui_form_end(), po prvku řádku. Mimo formulář nedělá nic.
 * @post Kurzor leží pod vyhrazeným místem; bez textu i bez neprázdné varianty se nestane nic.
 */
void ui_form_hint_wide_reserved(const char *text, const char *const *variants, int variant_count);

/**
 * @brief Začne zakázanou část formuláře (obal ImGui::BeginDisabled()).
 *
 * Popisky i prvky uvnitř se kreslí zesláble a prvky nereagují na myš ani
 * na klávesnici.
 *
 * @param disabled true = zakázat; false = stav se nemění (volání se přesto páruje).
 * @post Volající MUSÍ zavolat ui_form_disabled_end().
 */
void ui_form_disabled_begin(bool disabled);

/**
 * @brief Ukončí část začatou ui_form_disabled_begin() (obal ImGui::EndDisabled()).
 */
void ui_form_disabled_end(void);

/**
 * @brief Tlačítko výšky UI_CONTROL_H a šířky podle popisku.
 *
 * @param label Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @param kind  Druh tlačítka.
 * @return true = tlačítko bylo stisknuto (myš, mezerník nebo Enter při fokusu).
 * @pre Uvnitř okna. Funguje i mimo formulář.
 */
bool ui_button(const char *label, en_UI_BUTTON kind);

/**
 * @brief Tlačítko výšky UI_CONTROL_H s ikonou před popiskem.
 *
 * Ikona (čtverec UI_ICON_SIZE z písma ikon) a popisek jsou jako celek
 * vystředěné v tlačítku. Chybí-li písmo ikon nebo glyf, kreslí se jen
 * popisek (místo ikony se nevyhrazuje).
 *
 * @param label    Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @param icon     Kód ikony (ICON_LC_*); NULL = tlačítko bez ikony.
 * @param kind     Druh tlačítka.
 * @param width_px Šířka v pixelech; <= 0 = podle ikony a popisku (ui_button_icon_fit_width()).
 * @return true = tlačítko bylo stisknuto.
 * @pre Uvnitř okna.
 */
bool ui_button_icon(const char *label, const char *icon, en_UI_BUTTON kind, float width_px);

/**
 * @brief Šířka, kterou potřebuje ui_button_icon() pro daný popisek a ikonu.
 * @param label Popisek (část od "##" se nepočítá); NULL = prázdný.
 * @param icon  Kód ikony; NULL = bez ikony.
 * @return Šířka v pixelech včetně okrajů.
 * @pre Uvnitř snímku ImGui; měří se současným písmem.
 */
float ui_button_icon_fit_width(const char *label, const char *icon);

/**
 * @brief Zaškrtávátko: čtverec UI_CHECKBOX_SIZE svisle vystředěný v řádku výšky UI_CONTROL_H a popisek vpravo.
 *
 * Zaškrtnutý čtverec má výplň UI_COL_ACCENT a značku z písma ikon
 * (bez písma ikon značku nakreslí ImGui). Reaguje čtverec i popisek.
 *
 * @param label Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @param value Hodnota; nesmí být NULL.
 * @return true = hodnota se změnila.
 * @pre Uvnitř okna. Funguje i mimo formulář.
 */
bool ui_checkbox(const char *label, bool *value);

/**
 * @brief Otevře patičku dialogu: oddělovací linka, vlevo volitelná nápověda, vpravo tlačítka.
 *
 * Nad linkou i pod ní je mezera UI_GROUP_GAP. Tlačítka přidává
 * ui_dialog_footer_button() v pořadí zleva doprava; mají stejnou šířku
 * (nejširší popisek + UI_FOOTER_BUTTON_PAD_W, nejméně
 * UI_FOOTER_BUTTON_MIN_W), mezeru UI_ROW_GAP a poslední končí na pravém
 * okraji obsahu okna. Nápověda (UI_FONT_SMALL, vedlejší barva) leží vlevo
 * od tlačítek na jejich řádku, svisle vystředěná, jen když se tam vejde celá
 * na jeden řádek; jinak leží na vlastním řádku nad tlačítky a zalamuje se na
 * šířku obsahu okna (patička je pak o řádek nápovědy a UI_ROW_GAP vyšší).
 * Patička bez tlačítek má nápovědu zalomenou na šířku obsahu.
 *
 * Tlačítka širší než zbývající šířka obsahu přetečou doprava (okno
 * s automatickou velikostí tím rozšíří). Dialog s pevnou šířkou obsahu
 * může předem říct, do jaké šířky se musí vejít
 * (ui_dialog_footer_set_next_fit_width()).
 *
 * Šířka a poloha tlačítek se počítají z popisků v @p labels, tedy v témže
 * snímku: tlačítka jsou na místě už v prvním snímku okna i ve snímku po
 * změně jazyka.
 *
 * @param hint   Přeložená nápověda; NULL nebo prázdná = bez nápovědy.
 * @param labels Popisky všech tlačítek patičky v pořadí zleva doprava, tytéž řetězce,
 *               které pak dostane ui_dialog_footer_button() (část od "##" se do šířky nepočítá).
 *               Stačí platné po dobu volání. NULL = patička bez tlačítek.
 * @param count  Počet popisků; tolikrát se má volat ui_dialog_footer_button().
 * @pre Uvnitř okna, mimo formulář (po ui_form_end()); patičky se nevnořují.
 * @post Volající MUSÍ zavolat ui_dialog_footer_end().
 */
void ui_dialog_footer_begin(const char *hint, const char *const *labels, int count);

/**
 * @brief Otevře patičku dialogu jako ui_dialog_footer_begin(), místo nápovědy s chybovou hláškou.
 *
 * Hláška (UI_FONT_SMALL, barva UI_COL_RED_TEXT) leží jako nápověda
 * ui_dialog_footer_begin(): vlevo od tlačítek, když se tam vejde na jeden
 * řádek, jinak nad nimi zalomená na šířku obsahu; tlačítka nikdy
 * nepřekrývá a je vidět celá.
 *
 * @param error  Přeložená chybová hláška; NULL nebo prázdná = patička bez textu.
 * @param labels Popisky tlačítek, viz ui_dialog_footer_begin().
 * @param count  Počet popisků.
 * @pre Jako ui_dialog_footer_begin().
 * @post Volající MUSÍ zavolat ui_dialog_footer_end().
 */
void ui_dialog_footer_begin_error(const char *error, const char *const *labels, int count);

/**
 * @brief Otevře patičku dialogu jako ui_dialog_footer_begin(), místo nápovědy s klávesovým štítkem a textem.
 *
 * Štítek se zkratkou a text za ním (ui_hint_keycap()) leží vlevo od
 * tlačítek na jejich řádku, svisle vystředěné. Když se vedle tlačítek
 * nevejdou (dlouhý překlad, úzké okno), leží na vlastním řádku nad
 * tlačítky a text se zalamuje na šířku obsahu okna; tlačítka zůstávají
 * u pravého okraje.
 *
 * @param keys   Text zkratky, např. "Alt+G"; NULL nebo prázdný = jen text.
 * @param text   Přeložený text za štítkem; NULL nebo prázdný = jen štítek.
 * @param labels Popisky tlačítek, viz ui_dialog_footer_begin(). NULL = patička bez tlačítek.
 * @param count  Počet popisků.
 * @pre Jako ui_dialog_footer_begin().
 * @post Volající MUSÍ zavolat ui_dialog_footer_end().
 */
void ui_dialog_footer_begin_keycap(const char *keys, const char *text, const char *const *labels, int count);

/**
 * @brief Přidá tlačítko patičky dialogu.
 *
 * Hlavní tlačítko (UI_BUTTON_PRIMARY) se volá poslední, leží tedy úplně
 * vpravo. Vrací true i při stisku klávesy Enter (i na numerické
 * klávesnici, bez modifikátorů), když má okno patičky fokus a platí:
 * - fokus má okno patičky samo nebo jeho vnořené okno, ne popup nebo modál
 *   otevřený z něj (Enter v dotazu nad editorem patří dotazu);
 * - klávesu v tomto snímku nezamkl modál, který ji vyřídil
 *   (ui_modal_consume_keys());
 * - okno patičky se v tomto snímku neobjevuje (ImGuiWindow::Appearing):
 *   Enter, který zavřel souborový dialog a týmž snímkem otevřel modál
 *   (Load BIN Range), modál nepotvrdí;
 * - není zakázané (ImGui::BeginDisabled());
 * - fokus není v textovém poli s vlastním Enter
 *   (ImGuiInputTextFlags_EnterReturnsTrue nebo víceřádkové pole);
 * - Enter právě neaktivuje jiný prvek s viditelným fokusem klávesnice
 *   (jiné tlačítko, kombo); textové pole bez vlastního Enter se za takový
 *   prvek nepočítá.
 *
 * Tlačítko nevratné akce (UI_BUTTON_DANGER) Enter okna nedostává: stiskne ho
 * myš, nebo mezerník a Enter, když na něm stojí viditelný fokus klávesnice.
 *
 * @param label Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @param kind  Druh tlačítka.
 * @return true = tlačítko bylo stisknuto.
 * @pre Mezi ui_dialog_footer_begin() a ui_dialog_footer_end(); voláno nejvýš tolikrát,
 *      kolik popisků dostalo ui_dialog_footer_begin(), ve stejném pořadí.
 */
bool ui_dialog_footer_button(const char *label, en_UI_BUTTON kind);

/**
 * @brief Tlačítko patičky dialogu s volbou, zda reaguje na Enter.
 *
 * Jako ui_dialog_footer_button(); ta Enter dává jen tlačítku
 * UI_BUTTON_PRIMARY. Pro dialog, jehož Enter patří jinému tlačítku než
 * hlavnímu, nebo pro hlavní tlačítko, jehož Enter vyřizuje dialog sám.
 *
 * @param label       Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @param kind        Druh tlačítka.
 * @param takes_enter true = Enter za podmínek ui_dialog_footer_button() tlačítko stiskne; false = jen myš,
 *                    mezerník a Enter při fokusu klávesnice na tlačítku (běžné chování tlačítka ImGui).
 * @return true = tlačítko bylo stisknuto.
 * @pre Jako ui_dialog_footer_button().
 */
bool ui_dialog_footer_button_ex(const char *label, en_UI_BUTTON kind, bool takes_enter);

/**
 * @brief Uzavře patičku dialogu.
 * @pre Předcházelo párové ui_dialog_footer_begin().
 * @post Kurzor okna je pod patičkou.
 */
void ui_dialog_footer_end(void);

/**
 * @brief Zamkne klávesy Enter, Enter numerické klávesnice a Esc do konce snímku.
 *
 * Volá modál (dotaz, okénko), který se v tomto snímku zavírá. Stisk, který
 * modál vyřídil, pak v témže snímku nedostane nikdo další: ImGui::IsKeyPressed()
 * a ImGui::IsKeyDown() bez vlastníka klávesy vracejí false (ImGui::SetKeyOwner()
 * s ImGuiInputFlags_LockThisFrame). Bez zámku by po zavření modálu (ImGui vrací
 * fokus oknu pod ním hned) Enter potvrdil i hlavní tlačítko okna kresleného
 * později a Esc by zavřel okno, které se ptalo. Zamyká se jen klávesa, která
 * je právě dole; příští snímek platí zase běžná pravidla.
 *
 * @pre UI vlákno, uvnitř snímku ImGui.
 * @post Zamčená klávesa zůstává dole (ImGui::GetKeyData()), jen ji nikdo nevidí stisknutou.
 */
void ui_modal_consume_keys(void);

#ifdef __cplusplus
}

/**
 * @brief Tlačítko s danou velikostí a volbou zaoblených rohů (pro prvky složené z více částí).
 *
 * @param label   Popisek; část od "##" se nekreslí a slouží jako ID.
 * @param kind    Druh tlačítka.
 * @param size    Velikost v pixelech; složka <= 0 = šířka podle popisku, výška ui_px(UI_CONTROL_H).
 * @param corners Rohy, které se zaoblí (ImDrawFlags_RoundCorners*); 0 = všechny.
 * @return true = tlačítko bylo stisknuto.
 * @pre Uvnitř okna.
 */
bool ui_button_ex(const char *label, en_UI_BUTTON kind, ImVec2 size, ImDrawFlags corners);

/**
 * @brief Tlačítko s ikonou před popiskem a s danou šířkou i výškou.
 *
 * Jako ui_button_icon(), pro okna s vlastní mřížkou jiné výšky než
 * UI_CONTROL_H (Open... a Eject v decku okna Virtual CMT). Je-li při volání
 * nastavený příznak položky ImGuiItemFlags_NoNav, tlačítko po kliknutí myší
 * nedostane fokus navigace (platí pro všechna tlačítka tohoto modulu).
 *
 * @param label Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @param icon  Kód ikony (ICON_LC_*); NULL = tlačítko bez ikony.
 * @param kind  Druh tlačítka.
 * @param size  Velikost v pixelech; složka <= 0 = šířka podle ikony a popisku, výška ui_px(UI_CONTROL_H).
 * @return true = tlačítko bylo stisknuto.
 * @pre Uvnitř okna.
 */
bool ui_button_icon_sized(const char *label, const char *icon, en_UI_BUTTON kind, ImVec2 size);

/**
 * @brief Řekne příští patičce dialogu její šířku: šířku linky a hlášek a mez, do které se tlačítka musí vejít.
 *
 * Pro dialog, který si šířku obsahu počítá sám (dialogy a okno Tape check
 * okna Virtual CMT): patička pak nebere zbývající šířku obsahu okna (ta je
 * u okna s automatickou velikostí o snímek zpožděná a okno by se s linkou
 * přes celou šířku už nezúžilo), ale @p width_px od levé hrany obsahu;
 * poslední tlačítko končí na této hraně. Zároveň je to mez pro tlačítka
 * (Analyze recording: tři tlačítka s dlouhými popisky, při větším písmu
 * a delších překladech širší než dialog). Když se stejně široká
 * tlačítka do @p width_px nevejdou, dostane každé šířku podle svého popisku;
 * nevejdou-li se ani tak, zalomí se do více řad pod sebou, každá s pravým
 * okrajem na levé hraně obsahu + @p width_px (pořadí zůstává, hlavní
 * tlačítko je poslední v poslední řadě). Platí pro jedno otevření patičky.
 *
 * @param width_px Šířka v pixelech od levé hrany obsahu; <= 0 = bez omezení (výchozí chování).
 * @pre Uvnitř okna, před ui_dialog_footer_begin*().
 */
void ui_dialog_footer_set_next_fit_width(float width_px);

/** @brief Největší počet hlášek patičky ui_dialog_footer_begin_messages(). */
#define UI_FOOTER_MESSAGES_MAX 4

/** @brief Závažnost hlášky patičky dialogu (barva textu). */
typedef enum {
    UI_FOOTER_TONE_INFO = 0, /**< Poznámka, důvod zákazu akce: UI_COL_TEXT_SECONDARY. */
    UI_FOOTER_TONE_WARN,     /**< Varování, výzva: UI_COL_AMBER. */
    UI_FOOTER_TONE_ERROR,    /**< Chyba: UI_COL_RED_TEXT. */
} en_UI_FOOTER_TONE;

/**
 * @brief Hláška patičky dialogu (ui_dialog_footer_begin_messages()).
 * @invariant text platí po dobu volání ui_dialog_footer_begin_messages().
 */
typedef struct {
    const char *text;       /**< přeložený text; NULL nebo prázdný = hláška se vynechá */
    en_UI_FOOTER_TONE tone; /**< závažnost (barva textu) */
} st_UI_FOOTER_MESSAGE;

/**
 * @brief Otevře patičku dialogu s hláškami na vlastních řádcích nad tlačítky.
 *
 * Pro modál, jehož hláška se během práce mění (důvod zákazu hlavní akce,
 * varování, výzva po změně dat): hlášky (UI_FONT_SMALL) leží vždy nad
 * řadou tlačítek, každá zalomená na šířku obsahu, v pořadí z @p messages.
 * Bez jediné hlášky má řádek hlášek výšku jednoho řádku textu, aby dialog
 * při objevení hlášky neposkočil o celý řádek. Linka, mezery a tlačítka
 * jako ui_dialog_footer_begin(). Vlevo v řadě tlačítek smí být vedlejší
 * tlačítko ui_dialog_footer_left_button().
 *
 * @param messages Hlášky; smí být NULL při message_count 0.
 * @param message_count Počet hlášek (nejvýš UI_FOOTER_MESSAGES_MAX, další se nekreslí).
 * @param labels Popisky tlačítek, viz ui_dialog_footer_begin().
 * @param count  Počet popisků.
 * @pre Jako ui_dialog_footer_begin().
 * @post Volající MUSÍ zavolat ui_dialog_footer_end().
 */
void ui_dialog_footer_begin_messages(const st_UI_FOOTER_MESSAGE *messages, int message_count, const char *const *labels, int count);

/**
 * @brief Plocha hlášky naposledy otevřené patičky ui_dialog_footer_begin_messages().
 * @param index Pořadí hlášky v poli @p messages (i vynechané se počítají).
 * @return (x0, y0, x1, y1) v souřadnicích obrazovky; nulová u vynechané hlášky a mimo rozsah.
 * @pre Po ui_dialog_footer_begin_messages() v témže snímku.
 */
ImVec4 ui_dialog_footer_message_rect(int index);

/**
 * @brief Vedlejší tlačítko u levého okraje řady tlačítek patičky (Reload, Help).
 *
 * Šířka podle popisku a ikony; mezi levým tlačítkem a pravou skupinou
 * zůstává místo (pravá skupina se neposouvá). Na Enter nereaguje.
 *
 * @param label Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @param icon  Kód ikony (ICON_LC_*); NULL = bez ikony.
 * @return true = tlačítko bylo stisknuto.
 * @pre Mezi ui_dialog_footer_begin*() a ui_dialog_footer_end(); nejvýš jednou na patičku.
 */
bool ui_dialog_footer_left_button(const char *label, const char *icon);

/**
 * @brief Nakreslí ikonu z písma ikon (ui_font_icons()) vystředěnou ve čtverci.
 *
 * @param dl    Seznam kreslení.
 * @param pos   Levý horní roh čtverce.
 * @param size  Strana čtverce v pixelech.
 * @param icon  Kód ikony (ICON_LC_* z ui-imgui/overlay/res/IconsLucide.h).
 * @param color Barva (už s průhledností zakázaného stavu, viz ui_col()).
 * @return true = ikona se nakreslila; false = písmo ikon chybí, glyf v něm
 *         není nebo jsou parametry neplatné (volající nakreslí náhradu).
 */
bool ui_draw_icon(ImDrawList *dl, ImVec2 pos, float size, const char *icon, ImU32 color);

/**
 * @brief Výplň hlavního tlačítka podle stavu (token bez průhlednosti stylu).
 *
 * Klid UI_COL_ACCENT_FILL; pod myší o UI_BUTTON_PRIMARY_HOVER_MIX světlejší;
 * stisknuté ztmavené k ploše okna. Slouží kreslení a testům kontrastu.
 *
 * @param hovered Ukazatel myši je nad tlačítkem.
 * @param held    Tlačítko je stisknuté (má přednost před @p hovered).
 * @return Neprůhledná barva výplně.
 */
ImU32 ui_button_primary_fill(bool hovered, bool held);

/**
 * @brief Barva tokenu s průhledností platného stylu (zeslabení zakázaného prvku).
 * @param token Token UI_COL_*.
 * @return ImGui::GetColorU32(token): alfa násobená style.Alpha, uvnitř
 *         ImGui::BeginDisabled() tedy i style.DisabledAlpha.
 */
ImU32 ui_col(ImU32 token);

/**
 * @brief Tloušťka okraje prvku v pixelech.
 * @return ui_px(UI_BORDER_W), tedy nejméně 1.
 */
float ui_border_px(void);
#endif

#endif /* UI_FORM_H */
