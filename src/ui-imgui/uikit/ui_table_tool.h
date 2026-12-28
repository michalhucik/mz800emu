/**
 * @file   ui_table_tool.h
 * @brief  Sdílené prvky tabulkových nástrojů: nabídková lišta okna, nástrojová lišta, filtr s počtem, třístavové
 *         "vybrat vše", tabulka se zvýrazněným výběrem, prázdný stav, stavový řádek, seznam skupin, potvrzovací modál
 *         a modál zprávy.
 *
 * Okno tabulkového nástroje se skládá shora dolů z nabídkové lišty
 * (ui_tool_menubar_begin()), jedné řady nástrojů (ui_toolbar_begin()),
 * volitelného řádku formuláře přidání, těla (volitelně seznam skupin
 * ui_group_list() vlevo a tabulka ui_tool_table_begin() vpravo; bez řádků
 * ui_empty_state()) a stavového řádku (ui_statusline()). Tělo si pro
 * stavový řádek nechává dole výšku ui_statusline_height().
 *
 * Všechny rozměry jsou v logických pixelech krát měřítko UI (ui_px()),
 * barvy z tokenů (ui_tokens.h).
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

#ifndef UI_TABLE_TOOL_H
#define UI_TABLE_TOOL_H

#include <stddef.h>

#include "libs/imgui/imgui.h"

#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_widgets.h"

/* ================================================================
 * Rozměry prvků v logických pixelech (na pixely převádí ui_px())
 * ================================================================ */

/** @brief Výška řádku tabulky nástroje (ui_tool_table_row()). */
#define UI_TOOL_ROW_H 28.0f

/**
 * @brief Příznaky položky ImGui::Selectable() přes celý řádek tabulky nástroje (výška UI_TOOL_ROW_H).
 *
 * ImGui položku jinak svisle rozšíří o polovinu rozestupu prvků na každou
 * stranu. Řádky tabulky nástroje na sebe přímo navazují (svislý okraj buněk je
 * 0), takže by se sousední položky překryly a klik těsně nad společnou hranou
 * by vybral řádek pod ní. Další příznaky se přidávají operátorem |.
 *
 * @note Vyžaduje imgui_internal.h (ImGuiSelectableFlags_NoPadWithHalfSpacing).
 */
#define UI_TOOL_ROW_SELECTABLE_FLAGS (ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_NoPadWithHalfSpacing)
/** @brief Vodorovný vnitřní okraj buňky tabulky nástroje. */
#define UI_TOOL_CELL_PAD_X 8.0f
/** @brief Výška stavového řádku včetně linky nad ním. */
#define UI_STATUSLINE_H 24.0f
/** @brief Nejmenší mezera mezi levým a pravým textem stavového řádku. */
#define UI_STATUSLINE_GAP 16.0f
/** @brief Strana čtverce ikony prázdného stavu. */
#define UI_EMPTY_ICON 32.0f
/** @brief Velikost písma nadpisu prázdného stavu. */
#define UI_EMPTY_TITLE_FONT 14.0f
/** @brief Výška řádku seznamu skupin. */
#define UI_GROUP_ROW_H 28.0f
/** @brief Velikost písma jména skupiny. */
#define UI_GROUP_NAME_FONT 13.0f
/** @brief Vodorovný vnitřní okraj řádku seznamu skupin. */
#define UI_GROUP_PAD_X 10.0f
/** @brief Nejmenší šířka pole filtru v nástrojové liště (pod ni ho lišta nezúží). */
#define UI_FILTER_MIN_W 160.0f
/** @brief Počet číslic, pro který pole filtru v liště vždy rezervuje každou stranu počtu "N / N". */
#define UI_FILTER_COUNT_DIGITS 5
/** @brief Nejmenší šířka textové části filtru (užší pole přeteče doprava). */
#define UI_FILTER_TEXT_MIN_W 40.0f
/** @brief Šířka textu potvrzovacího modálu, po které se zalamuje. */
#define UI_CONFIRM_WRAP 420.0f
/** @brief Největší počet tlačítek voleb modálu ui_choice_modal() (bez Cancel). */
#define UI_CHOICE_MAX 3
/** @brief Nejmenší mezera mezi levou a pravou skupinou nástrojové lišty. */
#define UI_TOOLBAR_GROUP_GAP 16.0f

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Otevře nabídkovou lištu okna (obal ImGui::BeginMenuBar()).
 *
 * Nabídky a položky kreslí volající (ImGui::BeginMenu(), ImGui::MenuItem())
 * mezi ui_tool_menubar_begin() a ui_tool_menubar_end().
 *
 * @return true = lišta je otevřená a volající MUSÍ zavolat ui_tool_menubar_end();
 *         false = nekreslí se, ui_tool_menubar_end() se volat nesmí.
 * @pre Uvnitř okna otevřeného s příznakem ImGuiWindowFlags_MenuBar.
 */
bool ui_tool_menubar_begin(void);

/**
 * @brief Uzavře nabídkovou lištu okna.
 * @pre ui_tool_menubar_begin() vrátila true.
 */
void ui_tool_menubar_end(void);

/** @brief Svislý odstup plochého prvku pravé skupiny řádku nabídky od hran řádku v logických px. */
#define UI_MENUBAR_ITEM_INSET 1.0f
/** @brief Vnitřní vodorovný okraj plochého prvku pravé skupiny řádku nabídky v logických px. */
#define UI_MENUBAR_ITEM_PAD_X 4.0f
/** @brief Mezera mezi prvky pravé skupiny řádku nabídky a mezi ikonou a popiskem jejího přepínače v logických px. */
#define UI_MENUBAR_ITEM_GAP 4.0f

/**
 * @brief Úroveň zúžení pravé skupiny řádku nabídky (ui_menubar_right_begin()).
 *
 * Invariant: vyšší úroveň schovává vše, co schovává nižší.
 */
typedef enum en_UI_MENUBAR_LEVEL {
    UI_MENUBAR_LEVEL_FULL = 0, /**< Vše: texty i popisky přepínačů. */
    UI_MENUBAR_LEVEL_NO_TEXT,  /**< Bez textů ui_menubar_text(); popisky přepínačů zůstávají. */
    UI_MENUBAR_LEVEL_ICONS,    /**< Bez textů a bez popisků přepínačů s ikonou (zůstanou ikony s bublinou). */
    UI_MENUBAR_LEVEL__COUNT    /**< Počet úrovní. */
} en_UI_MENUBAR_LEVEL;

/**
 * @brief Začne pravou skupinu plochých prvků v řádku nabídky okna (vpravo vedle nabídek).
 *
 * Prvky skupiny (ui_menubar_icon_button(), ui_menubar_text(),
 * ui_menubar_toggle()) jsou bez rámečku, vysoké jako řádek nabídky bez
 * UI_MENUBAR_ITEM_INSET nahoře a dole, a kreslí se na pevná místa: výšku
 * řádku nabídky, rozměr obsahu okna ani polohu kurzoru nemění. Skupina je
 * zarovnaná k pravému okraji obsahu okna.
 *
 * Když se skupina vedle nabídek nevejde (mezera UI_TOOLBAR_GROUP_GAP),
 * zúží se po úrovních en_UI_MENUBAR_LEVEL: nejdřív zmizí texty, potom
 * popisky přepínačů. Šířky všech úrovní se berou z minulého snímku okna;
 * v prvním snímku okna (šířky nejsou známé) se prvky jen změří a nekreslí
 * se (vrací false, značky ui_test_mark() po nich neplatí). Nevejde-li se
 * ani nejužší úroveň, začne skupina za nabídkami a vpravo se ořízne; okno
 * tomu má zabránit minimální šířkou (viz ui_menubar_right_end()).
 *
 * Kliknutí myší prvku nedává fokus navigace (vrstva nabídky by jinak
 * převzala šipky klávesnice okna); klávesnicí jsou prvky dosažitelné
 * navigací řádku nabídky.
 *
 * @param id Řetězec pro ID skupiny; NULL = "ui_menubar_right".
 * @pre Mezi ui_tool_menubar_begin() (vrátila true) a ui_tool_menubar_end(), po poslední nabídce; nejvýš jednou na okno a snímek.
 * @post Volající MUSÍ zavolat ui_menubar_right_end().
 */
void ui_menubar_right_begin(const char *id);

/**
 * @brief Úroveň zúžení právě kreslené pravé skupiny řádku nabídky.
 *
 * Volající podle ní přesune do bubliny údaj, který se na dané úrovni
 * nekreslí (text ui_menubar_text() od UI_MENUBAR_LEVEL_NO_TEXT).
 *
 * @return Úroveň platná pro tento snímek.
 * @pre Mezi ui_menubar_right_begin() a ui_menubar_right_end().
 */
en_UI_MENUBAR_LEVEL ui_menubar_right_level(void);

/**
 * @brief Ploché ikonové tlačítko pravé skupiny řádku nabídky (kreslí se na všech úrovních).
 *
 * Bez rámečku a bez plochy; pod ukazatelem plocha UI_COL_RAISED, při
 * stisku UI_COL_PRESSED. Zakázané je průhlednější a bublinu ukazuje dál.
 *
 * @param id       Řetězec pro ID prvku ("##mb_page_prev").
 * @param icon     Kód ikony (ICON_LC_*).
 * @param fallback Text místo ikony bez písma ikon; NULL = nic.
 * @param enabled  false = zakázané, stisk se nehlásí.
 * @param tooltip  Přeložený text bubliny; NULL = žádná.
 * @return true = stisknuto (jen povolené a kreslené).
 * @pre Mezi ui_menubar_right_begin() a ui_menubar_right_end().
 */
bool ui_menubar_icon_button(const char *id, const char *icon, const char *fallback, bool enabled, const char *tooltip);

/**
 * @brief Text pravé skupiny řádku nabídky pevné šířky, zarovnaný vpravo (UI_FONT_SMALL, vedlejší barva).
 *
 * Kreslí se jen na úrovni UI_MENUBAR_LEVEL_FULL. Šířku určuje @p widest,
 * takže se prvky za textem při změně čísla neposouvají.
 *
 * @param text   Zobrazený text.
 * @param widest Nejširší text, který může místo něj přijít; NULL = @p text.
 * @pre Mezi ui_menubar_right_begin() a ui_menubar_right_end().
 * @post Na úrovni, kde se text nekreslí, a v měřicím snímku není poslední položkou ImGui.
 */
void ui_menubar_text(const char *text, const char *widest);

/**
 * @brief Plochý přepínač se stavem v pravé skupině řádku nabídky: ikona a popisek.
 *
 * Vypnutý je bez rámečku a bez plochy (pod ukazatelem UI_COL_RAISED).
 * Zapnutý má plochu UI_COL_SELECTED a akcentní linku u spodní hrany jako
 * ui_toolbar_toggle(), takže je stav poznat i bez barvy plochy. Na úrovni
 * UI_MENUBAR_LEVEL_ICONS se přepínač s dostupnou ikonou kreslí jen jako
 * ikona a popisek jde do bubliny jako její první řádek.
 *
 * @param label   Popisek; část od "##" se nekreslí a slouží jako ID.
 * @param icon    Kód ikony; NULL nebo nedostupná ikona = jen popisek (na všech úrovních).
 * @param state   Stav; stisk ho obrátí. Nesmí být NULL.
 * @param tooltip Přeložený text bubliny; NULL = žádná.
 * @return true = uživatel stav přepnul.
 * @pre Mezi ui_menubar_right_begin() a ui_menubar_right_end().
 */
bool ui_menubar_toggle(const char *label, const char *icon, bool *state, const char *tooltip);

/**
 * @brief Ukončí pravou skupinu řádku nabídky a uloží její šířky pro příští snímek.
 *
 * @return Nejmenší šířka okna v pixelech, při které se skupina na úrovni
 *         UI_MENUBAR_LEVEL_ICONS vejde vedle nabídek (od levé hrany okna po
 *         pravou včetně okrajů); volající ji má promítnout do minimální šířky okna.
 * @pre Předcházelo párové ui_menubar_right_begin().
 */
float ui_menubar_right_end(void);

/**
 * @brief Začne nástrojovou lištu: jedna řada prvků výšky UI_CONTROL_H.
 *
 * Prvky lišty (ui_toolbar_button(), ui_toolbar_text(), ui_filter_field()
 * a vlastní prvky ohlášené přes ui_toolbar_item()) se řadí zleva doprava
 * s mezerou UI_ROW_GAP. Prvky za ui_toolbar_right() tvoří pravou skupinu,
 * která končí na pravém okraji obsahu okna.
 *
 * Když se obě skupiny do šířky okna nevejdou, kreslí lišta tlačítka pravé
 * skupiny, která mají ikonu, jen jako ikonu (popisek je pak první větou
 * bubliny). Když nestačí ani to, zúží filtr levé skupiny (nejvýš na
 * UI_FILTER_MIN_W). Když nestačí ani to, pravá skupina začíná až za levou
 * a přeteče za okraj okna (ořízne se, nepřekryje levou skupinu).
 *
 * Šířka pravé skupiny se bere z minulého snímku (podle ID lišty); v prvním
 * snímku a ve snímku po změně jejího obsahu může skupina o snímek zaostat.
 *
 * @param id Řetězec pro ID lišty (ImGui::PushID()).
 * @pre Uvnitř okna; lišty se nevnořují.
 * @post Volající MUSÍ zavolat ui_toolbar_end().
 */
void ui_toolbar_begin(const char *id);

/**
 * @brief Tlačítko nástrojové lišty.
 *
 * @param label   Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @param icon    Kód ikony před popiskem (ICON_LC_*); NULL = bez ikony.
 * @param enabled false = tlačítko je zakázané (kreslí se průhledností stylu, bublinu ukazuje dál).
 * @param tooltip Přeložený text bubliny; NULL = žádná (u tlačítka zúženého na ikonu se ukáže aspoň popisek).
 * @return true = tlačítko bylo stisknuto.
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
bool ui_toolbar_button(const char *label, const char *icon, bool enabled, const char *tooltip);

/**
 * @brief Text nástrojové lišty (UI_FONT_SMALL, vedlejší barva), svisle vystředěný na výšku prvků.
 * @param text Přeložený text; NULL nebo prázdný = nic.
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
void ui_toolbar_text(const char *text);

/**
 * @brief Ohlásí liště vlastní prvek: umístí kurzor za předchozí prvek lišty.
 *
 * Volá se těsně před prvkem, který není z tohoto modulu (např. ui_checkbox()).
 *
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
void ui_toolbar_item(void);

/**
 * @brief Další prvky lišty se zarovnají k pravému okraji obsahu okna.
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end(); nejvýš jednou na lištu.
 */
void ui_toolbar_right(void);

/**
 * @brief Uzavře nástrojovou lištu.
 * @pre Předcházelo párové ui_toolbar_begin().
 * @post Kurzor okna je pod lištou; další prvek následuje s mezerou UI_ROW_GAP.
 */
void ui_toolbar_end(void);

/**
 * @brief Pole filtru: lupa, text se zástupným textem, křížek pro smazání a počet "zobrazeno / celkem" uvnitř pole vpravo.
 *
 * Pole má výšku UI_CONTROL_H a šířku @p width_logical. Uvnitř nástrojové
 * lišty se rozšíří tak, aby se vešel celý zástupný text, a lišta ho smí
 * zúžit (viz ui_toolbar_begin()); zástupný text, který se nevejde, se
 * zkrátí výpustkou. Šířka pole nezávisí na textu filtru ani na počtech
 * @p shown a @p total: místo pro počet se rezervuje pro tvar "N / N" s N
 * o UI_FILTER_COUNT_DIGITS číslicích, víc jen pro kapacitu ohlášenou
 * ui_filter_set_next_capacity() nebo pro počet, který se do rezervy
 * nevejde. Rezerva se pamatuje v okně a nikdy se nezmenší, takže prvky
 * lišty za polem stojí na místě při psaní do filtru, při přibývání záznamů
 * (999 -> 1000) i po smazání všech záznamů. Křížek je vidět jen u neprázdného textu a text smaže. Počet se kreslí neproporcionálním
 * písmem UI_FONT_SMALL vedlejší barvou. Uvnitř nástrojové lišty se pole
 * zařadí za předchozí prvek samo. Klávesa Esc v poli vrací text z doby před
 * úpravou (chování ImGui).
 *
 * @param id            Řetězec pro ID pole.
 * @param buf           Buffer textu filtru (UTF-8, ukončený nulou); upravuje se na místě.
 * @param buf_size      Velikost bufferu v bajtech.
 * @param placeholder   Přeložený zástupný text ("Filter by ..."); NULL = žádný.
 * @param shown         Počet řádků, které filtrem prošly.
 * @param total         Počet všech řádků.
 * @param width_logical Šířka pole v logických px.
 * @return true = text se v tomto snímku změnil (psaním nebo křížkem).
 * @pre Uvnitř okna; @p id a @p buf nejsou NULL, buf_size > 0.
 * @post Poslední položkou ImGui je celé pole.
 */
bool ui_filter_field(const char *id, char *buf, int buf_size, const char *placeholder, size_t shown, size_t total,
                     float width_logical);

/**
 * @brief Pole filtru jako ui_filter_field() s volbou ikony a se stavem chyby.
 *
 * Pro filtr, který není hledáním podřetězce, ale výrazem (ikona trychtýře),
 * a jehož text může být neplatný: při @p error má pole rámeček barvou
 * UI_COL_RED (i s fokusem a pod ukazatelem myši), takže chyba je vidět
 * i bez čtení hlášky. Hlášku samu ukazuje volající (stavový řádek).
 *
 * @param id            Řetězec pro ID pole.
 * @param buf           Buffer textu filtru (UTF-8, ukončený nulou); upravuje se na místě.
 * @param buf_size      Velikost bufferu v bajtech.
 * @param placeholder   Přeložený zástupný text; NULL = žádný.
 * @param shown         Počet řádků, které filtrem prošly.
 * @param total         Počet všech řádků.
 * @param width_logical Šířka pole v logických px.
 * @param icon          Kód ikony vlevo (ICON_LC_*); NULL = lupa jako u ui_filter_field().
 * @param error         true = text filtru je neplatný (červený rámeček).
 * @return true = text se v tomto snímku změnil (psaním nebo křížkem).
 * @pre Jako ui_filter_field().
 * @post Poslední položkou ImGui je celé pole.
 */
bool ui_filter_field_ex(const char *id, char *buf, int buf_size, const char *placeholder, size_t shown, size_t total,
                        float width_logical, const char *icon, bool error);

/**
 * @brief Ohlásí příštímu poli filtru největší počet záznamů, který může ukázat.
 *
 * Pole filtru v liště rezervuje místo pro počet o tolika číslicích, kolik
 * má @p capacity (nejméně UI_FILTER_COUNT_DIGITS). Pro okna nad ringem
 * s nastavitelnou kapacitou (Events, historie I/O Ports), kde počet může
 * přerůst výchozí rezervu.
 *
 * @param capacity Největší počet záznamů; 0 = jen výchozí rezerva.
 * @post Platí jen pro nejbližší ui_filter_field() nebo ui_filter_field_ex(), to údaj spotřebuje.
 */
void ui_filter_set_next_capacity(size_t capacity);

/**
 * @brief Obsahuje @p haystack podřetězec @p needle bez ohledu na velikost písmen?
 *
 * Velikost písmen se srovnává podle Unicode (g_utf8_casefold()), tedy i u
 * písmen s diakritikou; diakritika sama se nezanedbává ("zlut" není
 * v "žluť"). Čistě ASCII vstupy se porovnávají bez alokace.
 *
 * @param needle   Hledaný text (UTF-8); NULL nebo prázdný = shoda.
 * @param haystack Prohledávaný text (UTF-8); NULL = neshoda (kromě prázdné jehly).
 * @return true = shoda.
 */
bool ui_filter_match(const char *needle, const char *haystack);

/**
 * @brief Třístavové zaškrtávátko "vybrat vše" do buňky záhlaví tabulky.
 *
 * Kreslí prázdný čtverec (selected == 0), čtverec s pomlčkou (část) nebo
 * zaškrtnutý (selected >= total > 0). Stisk při stavu "vše" žádá zrušení
 * výběru, jinak výběr všech. Při total == 0 je prvek zakázaný.
 *
 * @param id       Řetězec pro ID prvku.
 * @param selected Počet vybraných mezi zobrazenými řádky.
 * @param total    Počet zobrazených řádků.
 * @return -1 = beze změny, 0 = zrušit výběr všech zobrazených, 1 = vybrat všechny zobrazené.
 * @pre Uvnitř buňky záhlaví tabulky (nebo kdekoli v okně).
 */
int ui_select_all_header(const char *id, size_t selected, size_t total);

/**
 * @brief Otevře tabulku nástroje (obal ImGui::BeginTable()) se sdíleným stylem a zamrzlým záhlavím.
 *
 * Tabulka vyplní zbývající plochu (šířku i výšku), má svislý posuv, pruhy
 * řádků, linky mezi řádky a měnitelné šířky sloupců; záhlaví při posuvu
 * zůstává. Řádky mají výšku UI_TOOL_ROW_H a prvky v nich výšku
 * UI_CONTROL_H. Sloupce nastavuje volající přes ImGui::TableSetupColumn()
 * hned po otevření, pak volá ui_tool_table_headers().
 *
 * @param id      Řetězec pro ID tabulky.
 * @param columns Počet sloupců (>= 1).
 * @param extra   Další příznaky ImGuiTableFlags (např. ImGuiTableFlags_NoSavedSettings).
 * @return true = tabulka je otevřená a volající MUSÍ zavolat ui_tool_table_end();
 *         false = nekreslí se, ui_tool_table_end() se volat nesmí.
 * @pre Uvnitř okna; tabulky nástroje se nevnořují.
 */
bool ui_tool_table_begin(const char *id, int columns, ImGuiTableFlags extra);

/**
 * @brief Otevře tabulku nástroje jako ui_tool_table_begin() s volbou vlastního svislého posuvu.
 *
 * S @p scroll false tabulka nemá vlastní posuv ani zamrzlé záhlaví a je
 * vysoká podle svých řádků: pro několik tabulek pod sebou v jedné rolovací
 * oblasti (tabulky skupin). ImGuiListClipper v ní ořezává podle rolovací
 * oblasti, ve které tabulka leží. Vzhled, výška řádku a ostatní chování
 * jako u ui_tool_table_begin().
 *
 * @param id      Řetězec pro ID tabulky.
 * @param columns Počet sloupců (>= 1).
 * @param extra   Další příznaky ImGuiTableFlags.
 * @param scroll  true = jako ui_tool_table_begin() (vyplní zbylou plochu, vlastní posuv); false = výška podle řádků, bez posuvu.
 * @return true = tabulka je otevřená a volající MUSÍ zavolat ui_tool_table_end(); false = nekreslí se.
 * @pre Uvnitř okna; tabulky nástroje se nevnořují.
 */
bool ui_tool_table_begin_ex(const char *id, int columns, ImGuiTableFlags extra, bool scroll);

/**
 * @brief Vykreslí řádek záhlaví: jména sloupců verzálkami, UI_FONT_SMALL, vedlejší barvou.
 *
 * Sloupec s prázdným jménem (nebo se jménem začínajícím "##") zůstane
 * prázdný; do něj může volající po návratu vložit vlastní prvek
 * (ImGui::TableSetColumnIndex() a ui_select_all_header()).
 *
 * @pre Po ui_tool_table_begin() a nastavení sloupců, před prvním řádkem.
 */
void ui_tool_table_headers(void);

/**
 * @brief Začne další řádek tabulky nástroje.
 *
 * Vybraný řádek má podklad UI_COL_SELECTED a akcentní pruh šířky
 * UI_ACCENT_LINE_W u levého okraje.
 *
 * @param selected true = řádek je vybraný.
 * @pre Uvnitř otevřené tabulky nástroje.
 * @post Aktuální je sloupec 0; další buňky volí volající přes ImGui::TableSetColumnIndex().
 */
void ui_tool_table_row(bool selected);

/**
 * @brief Textová buňka tabulky nástroje přes celou šířku a výšku buňky.
 *
 * Text je svisle vystředěný; text zarovnaný vlevo se při přetečení zkrátí
 * výpustkou, zarovnaný vpravo se ořízne hranou buňky. Buňka, která hlásí
 * dvojklik (@p double_clicked není NULL), má pod ukazatelem myši podklad,
 * aby šlo poznat, že ji lze upravit.
 *
 * @param id             Řetězec pro ID buňky (jedinečný v řádku).
 * @param text           Text; NULL = prázdný.
 * @param col_token      Token barvy textu (UI_COL_*).
 * @param mono           true = neproporcionálním písmem.
 * @param right          true = text zarovnaný k pravé hraně buňky.
 * @param double_clicked Výstup: true, když uživatel na buňku dvakrát klikl; smí být NULL.
 * @return true = buňka je pod ukazatelem myši.
 * @pre Uvnitř buňky otevřené tabulky nástroje.
 * @post Poslední položkou ImGui je buňka (lze navázat ui_tooltip() nebo kontextovou nabídkou).
 */
bool ui_tool_cell_text(const char *id, const char *text, unsigned int col_token, bool mono, bool right, bool *double_clicked);

/**
 * @brief Buňka tabulky nástroje s hex číslem: předpona "0x" vedlejší barvou, číslice hlavní barvou, neproporcionálně.
 *
 * Pro sloupec, jehož záhlaví neříká, že jde o hex (Address). Jinak se
 * chová jako ui_tool_cell_text().
 *
 * @param id             Řetězec pro ID buňky.
 * @param value          Hodnota.
 * @param digits         Počet číslic (doplní se nulami), 1 až 8.
 * @param double_clicked Výstup: true při dvojkliku; smí být NULL.
 * @return true = buňka je pod ukazatelem myši.
 * @pre Uvnitř buňky otevřené tabulky nástroje.
 * @post Poslední položkou ImGui je buňka.
 */
bool ui_tool_cell_hex(const char *id, unsigned int value, int digits, bool *double_clicked);

/**
 * @brief Malé tlačítko s ikonou do buňky tabulky (křížek smazání řádku apod.).
 *
 * Čtverec o straně UI_CONTROL_H bez plochy a okraje; ikona vedlejší barvou,
 * pod ukazatelem hlavní barvou na ploše UI_COL_RAISED. Bez písma ikon se
 * kreslí @p fallback jako text.
 *
 * @param id       Řetězec pro ID prvku.
 * @param icon     Kód ikony (ICON_LC_*).
 * @param fallback Text místo ikony, když písmo ikon chybí (např. "x").
 * @param tooltip  Přeložený text bubliny; NULL = žádná.
 * @return true = tlačítko bylo stisknuto.
 * @pre Uvnitř okna.
 */
bool ui_tool_icon_button(const char *id, const char *icon, const char *fallback, const char *tooltip);

/**
 * @brief Uzavře tabulku nástroje.
 * @pre ui_tool_table_begin() vrátila true.
 */
void ui_tool_table_end(void);

/**
 * @brief Prázdný stav vystředěný ve zbylé ploše: ikona, věta, nápověda a tlačítko.
 *
 * Blok je vodorovně i svisle uprostřed zbývající plochy obsahu okna (nebo
 * vnořeného okna). Nápověda se zalamuje na šířku plochy (nejvýš
 * UT_EMPTY_HINT_MAX_W) a každý její řádek je na středu zvlášť.
 *
 * @param icon   Kód ikony (ICON_LC_*), kreslí se vedlejší barvou ve čtverci UI_EMPTY_ICON; NULL = bez ikony.
 * @param title  Přeložená věta (UI_EMPTY_TITLE_FONT, hlavní barva); NULL = bez ní.
 * @param hint   Přeložená nápověda (UI_FONT_SMALL, vedlejší barva); NULL = bez ní.
 * @param action Popisek tlačítka (tvar z _L()); NULL = bez tlačítka.
 * @return true = tlačítko bylo stisknuto.
 * @pre Uvnitř okna.
 */
bool ui_empty_state(const char *icon, const char *title, const char *hint, const char *action);

/**
 * @brief Prázdný stav jako ui_empty_state() s volbou ikony tlačítka.
 *
 * ui_empty_state() dává tlačítku ikonu plus (tlačítko přidání); pro jinou
 * akci (např. "Clear Filter") se ikona zadá tady.
 *
 * @param icon        Kód ikony stavu; NULL = bez ikony.
 * @param title       Přeložená věta; NULL = bez ní.
 * @param hint        Přeložená nápověda; NULL = bez ní.
 * @param action      Popisek tlačítka (tvar z _L()); NULL = bez tlačítka.
 * @param action_icon Kód ikony tlačítka; NULL = tlačítko bez ikony.
 * @return true = tlačítko bylo stisknuto.
 * @pre Uvnitř okna.
 */
bool ui_empty_state_ex(const char *icon, const char *title, const char *hint, const char *action, const char *action_icon);

/**
 * @brief Stavový řádek: linka přes šířku obsahu a pod ní text vlevo a vpravo (UI_FONT_SMALL, vedlejší barva).
 *
 * Řádek má výšku UI_STATUSLINE_H. Levý text, který se nevejde vlevo od
 * pravého, se zkrátí výpustkou a celý je v bublině (místo něj vlastní
 * bublina, nastavil-li ji ui_statusline_set_next_left_tooltip()).
 *
 * @param left          Text vlevo (výsledek poslední akce); NULL nebo prázdný = nic.
 * @param left_is_error true = levý text barvou chyby (UI_COL_RED_TEXT).
 * @param right         Text vpravo (počty); NULL nebo prázdný = nic.
 * @pre Uvnitř okna; nad řádkem zbývá výška ui_statusline_height().
 */
void ui_statusline(const char *left, bool left_is_error, const char *right);

/**
 * @brief Stavový řádek jako ui_statusline() s volbou barvy levého textu podle stavu.
 *
 * Pro okno, které vlevo hlásí i úspěch akce (export, import): úspěch je
 * zelený, chyba červená, ostatní texty vedlejší barvou.
 *
 * @param left  Text vlevo; NULL nebo prázdný = nic.
 * @param tone  Barva levého textu: UI_STATUS_OK = UI_COL_GREEN_TEXT, UI_STATUS_WARN = UI_COL_AMBER,
 *              UI_STATUS_ERROR a UI_STATUS_REC = UI_COL_RED_TEXT, UI_STATUS_IDLE = UI_COL_TEXT_SECONDARY.
 * @param right Text vpravo (počty); NULL nebo prázdný = nic.
 * @pre Jako ui_statusline().
 */
void ui_statusline_tone(const char *left, en_UI_STATUS tone, const char *right);

/**
 * @brief Výška, kterou má tělo okna nechat dole pro ui_statusline(), včetně mezery nad ním.
 * @return Výška v pixelech.
 * @pre Uvnitř snímku ImGui.
 */
float ui_statusline_height(void);

/**
 * @brief Seznam skupin s počty (levý panel tabulkového nástroje).
 *
 * Panel má šířku @p width_logical a výšku zbývající plochy; vpravo ho od
 * tabulky dělí linka. Nahoře je popisek verzálkami, pod ním řádky výšky
 * UI_GROUP_ROW_H: jméno vlevo, počet vpravo neproporcionálním písmem
 * vedlejší barvou. Vybraný řádek má podklad UI_COL_SELECTED a akcentní
 * pruh vlevo; řádek s nulovým počtem má jméno vedlejší barvou. Další prvek
 * se klade vpravo od panelu přes ImGui::SameLine().
 *
 * @param id            Řetězec pro ID panelu.
 * @param caption       Přeložený popisek nad seznamem; NULL = bez něj.
 * @param names         Jména skupin (přeložená nebo zkratky).
 * @param counts        Počty řádků ve skupinách.
 * @param count         Počet skupin.
 * @param selected      Index vybrané skupiny; mimo rozsah = žádná.
 * @param width_logical Šířka panelu v logických px.
 * @return Index skupiny, na kterou uživatel klikl, jinak -1.
 * @pre Uvnitř okna; ukazatele nejsou NULL při count > 0.
 * @note [test] Řádky 0 až 5 nesou značky ui_test_mark() "ui.group0" až "ui.group5".
 */
int ui_group_list(const char *id, const char *caption, const char *const *names, const size_t *counts, int count,
                  int selected, float width_logical);

/** @brief Odsazení jedné úrovně vnoření řádku ui_group_panel_row() v logických px. */
#define UI_GROUP_INDENT 14.0f

/**
 * @brief Otevře levý panel se seznamy skupin, který si řádky skládá volající.
 *
 * Pro panel s více seznamy pod sebou nebo s řádky, které mají zaškrtávátko
 * a odsazení (ui_group_list() je jeho zvláštní případ s jedním seznamem).
 * Panel má šířku @p width_logical a výšku zbývající plochy, vlastní svislý
 * posuv a vpravo dělicí linku. Další prvek se klade vpravo od panelu přes
 * ImGui::SameLine().
 *
 * @param id            Řetězec pro ID panelu.
 * @param width_logical Šířka panelu v logických px.
 * @return true = panel se kreslí; false = je oříznutý. V obou případech volající MUSÍ zavolat ui_group_panel_end().
 * @pre Uvnitř okna; panely se nevnořují.
 */
bool ui_group_panel_begin(const char *id, float width_logical);

/**
 * @brief Popisek seznamu v levém panelu: verzálky, UI_FONT_SMALL, vedlejší barva, výška řádku UI_GROUP_ROW_H.
 * @param caption Přeložený popisek; NULL nebo prázdný = nic.
 * @pre Mezi ui_group_panel_begin(), která vrátila true, a ui_group_panel_end().
 */
void ui_group_panel_caption(const char *caption);

/**
 * @brief Řádek seznamu v levém panelu: volitelné zaškrtávátko, jméno a počet vpravo.
 *
 * Vzhled jako řádek ui_group_list(). Zaškrtávátko (@p checked není NULL)
 * leží před jménem; stisk na něm mění jen *checked a řádek nevybírá.
 * Jméno, které se nevejde před počet, se ořízne.
 *
 * @param id       Řetězec pro ID řádku (jedinečný v panelu).
 * @param name     Jméno (přeložené nebo zadané uživatelem); NULL = prázdné.
 * @param count    Počet vpravo.
 * @param selected true = řádek je vybraný (podklad a akcentní pruh).
 * @param indent   Úroveň vnoření (0 = bez odsazení); každá úroveň odsadí o UI_GROUP_INDENT.
 * @param checked  Stav zaškrtávátka; NULL = řádek bez zaškrtávátka.
 * @param[out] check_changed true, když uživatel zaškrtávátko přepnul; smí být NULL.
 * @return true = uživatel řádek vybral (stisk mimo zaškrtávátko).
 * @pre Mezi ui_group_panel_begin(), která vrátila true, a ui_group_panel_end().
 * @post Poslední položkou ImGui je řádek.
 */
bool ui_group_panel_row(const char *id, const char *name, size_t count, bool selected, int indent, bool *checked, bool *check_changed);

/**
 * @brief Uzavře levý panel a nakreslí jeho dělicí linku.
 * @pre Předcházelo párové ui_group_panel_begin() (bez ohledu na návratovou hodnotu).
 */
void ui_group_panel_end(void);

/**
 * @brief Potvrzovací modál se dvěma tlačítky: Cancel a potvrzení.
 *
 * Volá se každý snímek. Když je *open true, modál se otevře a drží, dokud
 * uživatel nerozhodne; pak se *open nastaví na false. Esc a Cancel ruší.
 * Enter potvrzuje jen s @p destructive false; nevratnou akci potvrdí myš, nebo
 * mezerník a Enter s viditelným fokusem klávesnice na tlačítku. Modál se otevírá uprostřed okna, ze kterého je volán. Text se zalamuje na UI_CONFIRM_WRAP, a to jen
 * na mezerách (jméno souboru se za tečkou nerozdělí; slovo delší než řádek se zlomí uvnitř); řádky dělí "\n".
 *
 * @param id            Stabilní ID modálu bez "###".
 * @param open          Řídí viditelnost; nesmí být NULL.
 * @param title         Přeložený titulek.
 * @param text          Přeložený text dotazu.
 * @param confirm_label Popisek potvrzovacího tlačítka (tvar z _L()).
 * @param destructive   true = potvrzení něco nevratně maže nebo nahrazuje (červené tlačítko), false = hlavní tlačítko.
 * @return 1 = potvrzeno, 0 = zrušeno, -1 = čeká (nebo modál není otevřený).
 * @note [test] Tlačítko poslední volby nese značku ui_test_mark() "ui.modal_ok".
 * @pre Uvnitř okna, na stejné úrovni zásobníku ID každý snímek.
 */
int ui_confirm_modal(const char *id, bool *open, const char *title, const char *text, const char *confirm_label,
                     bool destructive);

/**
 * @brief Modál s volbou z několika akcí a s tlačítkem Cancel.
 *
 * Jako ui_confirm_modal(), tlačítka jsou zleva Cancel a pak @p labels;
 * poslední z nich je hlavní (Enter ji zvolí jen s @p destructive false).
 *
 * @param id          Stabilní ID modálu bez "###".
 * @param open        Řídí viditelnost; nesmí být NULL.
 * @param title       Přeložený titulek.
 * @param text        Přeložený text dotazu.
 * @param labels      Popisky tlačítek voleb (tvar z _L()), 1 až UI_CHOICE_MAX.
 * @param count       Počet voleb.
 * @param destructive true = poslední volba je nevratná (červené tlačítko).
 * @return Index zvolené volby (0 až count - 1), -2 = zrušeno, -1 = čeká.
 * @pre Jako ui_confirm_modal().
 */
int ui_choice_modal(const char *id, bool *open, const char *title, const char *text, const char *const *labels, int count,
                    bool destructive);

/* ================================================================
 * Prvky oken záznamů (dávka 9)
 * ================================================================ */

/** @brief Výška pruhu stavu záznamu (ui_record_strip()). */
#define UI_RECORD_STRIP_H 44.0f
/** @brief Vodorovný vnitřní okraj pruhu stavu záznamu. */
#define UI_RECORD_STRIP_PAD_X 12.0f
/** @brief Velikost písma popisku stavu v pruhu záznamu (polotučné). */
#define UI_RECORD_LABEL_FONT 13.0f
/** @brief Mezera mezi popiskem pole a polem pod ním (ui_labeled_begin()). */
#define UI_LABELED_GAP 4.0f
/** @brief Mezera mezi poli s popisky v jedné řadě (klade ji volající přes ImGui::SameLine()). */
#define UI_LABELED_ROW_GAP 12.0f

/**
 * @brief Přepínací tlačítko nástrojové lišty: ikona a popisek, zapnutý stav má plochu výběru a akcentní linku dole.
 *
 * Vypnuté vypadá jako ui_toolbar_button(): popisek a ikona mají v obou
 * stavech hlavní barvu textu, tlumená by vypadala jako zakázaný prvek.
 * Zapnutý stav je poznat i bez barvy (linka u spodní hrany). V pravé skupině lišty, která se nevejde, se
 * kreslí jen ikona a popisek je první větou bubliny (jako u
 * ui_toolbar_button()).
 *
 * @param label   Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @param icon    Kód ikony (ICON_LC_*); NULL = bez ikony.
 * @param state   Stav; stisk ho obrátí. Nesmí být NULL.
 * @param tooltip Přeložený text bubliny; NULL = žádná.
 * @return true = uživatel stav přepnul.
 * @pre Uvnitř okna; v nástrojové liště se zařadí za předchozí prvek sám.
 * @post Poslední položkou ImGui je tlačítko.
 */
bool ui_toolbar_toggle(const char *label, const char *icon, bool *state, const char *tooltip);

/**
 * @brief Přepínací tlačítko se stavem jako ui_toolbar_toggle(), s danou šířkou a výškou.
 *
 * Pro okna, která prvky kladou na vlastní mřížku jiné výšky než
 * UI_CONTROL_H (deck okna Virtual CMT, jeho lišta menu): vzhled a chování
 * jsou sdílené (vypnuté jako tlačítko, zapnuté s plochou výběru
 * UI_COL_SELECTED a akcentní linkou u spodní hrany), rozměr určuje volající.
 * Popisek a ikona se kreslí na střed.
 *
 * @param label     Popisek; část od "##" se nekreslí a slouží jako ID (tvar z _L()).
 * @param icon      Kód ikony (ICON_LC_*); NULL = bez ikony.
 * @param state     Stav; stisk ho obrátí. Nesmí být NULL.
 * @param tooltip   Přeložený text bubliny; NULL = žádná.
 * @param width_px  Šířka v px; <= 0 = podle obsahu (ui_button_icon_fit_width()).
 * @param height_px Výška v px; <= 0 = ui_px(UI_CONTROL_H).
 * @return true = uživatel stav přepnul.
 * @pre Uvnitř okna; kreslí se na pozici kurzoru (v nástrojové liště se zařadí za předchozí prvek).
 * @post Poslední položkou ImGui je tlačítko.
 */
bool ui_toggle_button_sized(const char *label, const char *icon, bool *state, const char *tooltip, float width_px, float height_px);

/**
 * @brief Ikonové tlačítko nástrojové lišty: čtverec o straně UI_CONTROL_H s ikonou, bez popisku.
 *
 * Pro lištu, ve které se popisky nevejdou a akce mají ustálené ikony
 * (řízení emulace v okně Debugger). Vzhled jako vypnuté ui_toolbar_toggle()
 * (plocha UI_COL_RAISED, okraj UI_COL_BORDER_CONTROL, ikona hlavní barvou);
 * zakázané tlačítko kreslí průhlednost stylu a bublinu ukazuje dál. Co
 * tlačítko dělá (a jeho zkratku) říká jen bublina, proto je povinná. Bez
 * písma ikon se kreslí @p fallback jako text (tlačítko se rozšíří podle něj).
 *
 * @param id       Řetězec pro ID prvku (stabilní, např. "##dbg_continue").
 * @param icon     Kód ikony (ICON_LC_*).
 * @param fallback Krátký text místo ikony, když písmo ikon chybí; NULL = prázdné tlačítko.
 * @param enabled  false = tlačítko je zakázané.
 * @param tooltip  Přeložený text bubliny (akce a zkratka); NULL = žádná.
 * @return true = tlačítko bylo stisknuto (jen povolené).
 * @pre Uvnitř okna; v nástrojové liště se zařadí za předchozí prvek sám.
 * @post Poslední položkou ImGui je tlačítko.
 */
bool ui_toolbar_icon_button(const char *id, const char *icon, const char *fallback, bool enabled, const char *tooltip);

/**
 * @brief Ikonový přepínač nástrojové lišty: jako ui_toolbar_icon_button(), zapnutý stav jako ui_toolbar_toggle().
 *
 * Zapnutý stav má plochu UI_COL_SELECTED a akcentní linku u spodní hrany
 * (poznat i bez barvy). Pro tlačítko, které otevírá a zavírá jiné okno:
 * stav je viditelnost toho okna.
 *
 * @param id       Řetězec pro ID prvku.
 * @param icon     Kód ikony (ICON_LC_*).
 * @param fallback Krátký text místo ikony, když písmo ikon chybí; NULL = prázdné tlačítko.
 * @param state    Stav; stisk ho obrátí. Nesmí být NULL.
 * @param tooltip  Přeložený text bubliny; NULL = žádná.
 * @return true = uživatel stav přepnul.
 * @pre Uvnitř okna; v nástrojové liště se zařadí za předchozí prvek sám.
 * @post Poslední položkou ImGui je tlačítko.
 */
bool ui_toolbar_icon_toggle(const char *id, const char *icon, const char *fallback, bool *state, const char *tooltip);

/**
 * @brief Svislá dělicí linka mezi skupinami nástrojové lišty (1 px, barva UI_COL_BORDER).
 *
 * Linka má výšku UI_CONTROL_H zmenšenou o čtvrtinu, svisle vystředěnou; od
 * sousedních prvků ji dělí běžná mezera lišty UI_ROW_GAP.
 *
 * @pre Mezi ui_toolbar_begin() a ui_toolbar_end().
 */
void ui_toolbar_separator(void);

/**
 * @brief Rozměry a barvy ikonového tlačítka ui_icon_button_styled().
 *
 * Nulová složka znamená výchozí hodnotu ui_toolbar_icon_button(). Barvy jsou
 * tokeny UI_COL_* bez průhlednosti stylu.
 *
 * @invariant width_px, height_px a icon_px jsou v pixelech (ne logických).
 */
typedef struct {
    float width_px;       /**< šířka tlačítka v px; <= 0 = výška (čtverec) */
    float height_px;      /**< výška tlačítka v px; <= 0 = ui_px(UI_CONTROL_H) */
    float icon_px;        /**< strana ikony v px; <= 0 = ui_px(UI_ICON_SIZE) */
    unsigned int icon_col; /**< barva ikony povoleného tlačítka; 0 = UI_COL_TEXT */
    unsigned int on_fill;  /**< plocha zapnutého stavu; 0 = UI_COL_SELECTED */
    unsigned int on_line;  /**< akcentní linka zapnutého stavu u spodní hrany; 0 = UI_COL_ACCENT */
} st_UI_ICON_BUTTON_STYLE;

/**
 * @brief Ikonové tlačítko se vzhledem ui_toolbar_icon_button() a s rozměry a barvami volajícího.
 *
 * Pro okna, která prvky kladou na vlastní mřížku (transport okna Virtual
 * CMT): vzhled a chování jsou sdílené (plocha UI_COL_RAISED, okraj
 * UI_COL_BORDER_CONTROL, zapnutý stav s plochou a akcentní linkou u spodní
 * hrany, zakázané průhledností stylu), rozměr a barvu ikony určuje volající.
 * Šířka je pevná i bez písma ikon: náhradní text @p fallback se kreslí na
 * střed a ořízne se na tlačítko. Bublinu si volající ukáže sám (povinná:
 * tlačítko nemá popisek).
 *
 * Je-li při volání nastavený příznak položky ImGuiItemFlags_NoNav
 * (ImGui::PushItemFlag()), tlačítko po kliknutí myší nedostane fokus
 * navigace: mezerník ani Enter ho pak znovu nestisknou.
 *
 * @param id       Řetězec pro ID prvku (stabilní, např. "##cw_play").
 * @param icon     Kód ikony (ICON_LC_*).
 * @param fallback Krátký text místo ikony, když písmo ikon chybí; NULL = prázdné tlačítko.
 * @param on       true = kreslit zapnutý stav.
 * @param enabled  false = tlačítko je zakázané.
 * @param style    Rozměry a barvy; NULL = výchozí (jako ui_toolbar_icon_button()).
 * @return true = tlačítko bylo stisknuto (jen povolené).
 * @pre Uvnitř okna; kreslí se na pozici kurzoru (v nástrojové liště se zařadí za předchozí prvek).
 * @post Poslední položkou ImGui je tlačítko.
 */
bool ui_icon_button_styled(const char *id, const char *icon, const char *fallback, bool on, bool enabled, const st_UI_ICON_BUTTON_STYLE *style);

/**
 * @brief Přepínač "Follow" nástrojové lišty: drží rolovací tabulku záznamu na konci.
 *
 * Kreslí ui_toolbar_toggle() s popiskem "Follow". Stav sdílí s
 * ui_follow_apply(), která se volá uvnitř tabulky: zapnutý přepínač drží
 * tabulku na konci, odrolování uživatelem nahoru ho vypne, stisk ho zapne
 * a tabulka skočí na konec.
 *
 * @param follow Stav; nesmí být NULL.
 * @return true = uživatel stav přepnul stiskem.
 * @pre Jako ui_toolbar_toggle().
 */
bool ui_follow_toggle(bool *follow);

/**
 * @brief Drží rolovací oblast na konci, dokud je *follow zapnuté, a vypne ho, když uživatel odroluje nahoru.
 *
 * Volá se uvnitř rolovací tabulky (nebo vnořeného okna) po vykreslení
 * řádků, každý snímek. Odrolování nahoru se pozná tak, že svislý posun je
 * menší než v minulém snímku a zároveň není na konci (zkrácení obsahu,
 * např. po smazání záznamu, posun také zmenší, ale nechá ho na konci).
 * Nové řádky posun nezmenšují, takže přepínač nevypnou.
 *
 * @param follow Stav; nesmí být NULL.
 * @pre Uvnitř rolovací oblasti (aktuální okno ImGui je to, které roluje), po obsahu.
 * @post Při zapnutém *follow je na příští snímek vyžádán posun na konec obsahu.
 */
void ui_follow_apply(bool *follow);

/**
 * @brief Pruh stavu záznamu: karta přes zbývající šířku, výška UI_RECORD_STRIP_H.
 *
 * Vlevo kontrolka a @p label polotučně v barvě stavu, za ním @p info
 * (UI_FONT_SMALL, vedlejší barva); vpravo @p right neproporcionálním písmem
 * UI_FONT_SMALL hlavní barvou. Texty prvek nemění (verzálky dodává
 * volající). Co se nevejde vlevo od pravého textu, zkrátí se výpustkou.
 *
 * @param status Zobrazený stav (kontrolka a barva popisku).
 * @param label  Přeložený popisek stavu; NULL = prázdný.
 * @param info   Přeložený text za popiskem (rozsah záznamu); NULL nebo prázdný = nic.
 * @param right  Údaje vpravo (počty, paměť); NULL nebo prázdný = nic.
 * @pre Uvnitř okna.
 * @post Poslední položkou ImGui je celý pruh.
 */
void ui_record_strip(en_UI_STATUS status, const char *label, const char *info, const char *right);

/**
 * @brief Pruh stavu záznamu jako ui_record_strip() s varováním za textem @p info.
 *
 * @param status Zobrazený stav.
 * @param label  Přeložený popisek stavu; NULL = prázdný.
 * @param info   Přeložený text za popiskem; NULL nebo prázdný = nic.
 * @param warn   Přeložené varování (UI_FONT_SMALL, barva UI_COL_AMBER) za textem @p info; NULL nebo prázdné = nic.
 * @param right  Údaje vpravo; NULL nebo prázdný = nic.
 * @pre Uvnitř okna.
 * @post Poslední položkou ImGui je celý pruh.
 */
void ui_record_strip_ex(en_UI_STATUS status, const char *label, const char *info, const char *warn, const char *right);

/**
 * @brief Začne pole s popiskem NAD prvkem (jedno pole řady nastavení).
 *
 * Otevře skupinu, nakreslí popisek (UI_FONT_SMALL, vedlejší barva)
 * a pod ním s mezerou UI_LABELED_GAP nechá kurzor pro prvek; ten dostane
 * šířku @p width_logical (ImGui::SetNextItemWidth()). Další pole téže řady
 * se klade přes ImGui::SameLine(0, ui_px(UI_LABELED_ROW_GAP)); protože
 * popisek zabírá vždy stejnou výšku (i prázdný), mají prvky řady společnou
 * horní hranu. Prázdným popiskem se do řady zařadí i tlačítko. Uvnitř platí
 * rozestupy ui_layout_push() (výška prvků UI_CONTROL_H).
 *
 * @param label         Přeložený popisek; NULL nebo prázdný = jen místo pro něj.
 * @param width_logical Šířka prvku v logických px; <= 0 = šířku nenastavuje.
 * @pre Uvnitř okna; pole se nevnořují.
 * @post Volající MUSÍ zavolat ui_labeled_end().
 */
void ui_labeled_begin(const char *label, float width_logical);

/**
 * @brief Uzavře pole začaté ui_labeled_begin().
 * @post Poslední položkou ImGui je celé pole (popisek i prvek).
 */
void ui_labeled_end(void);

/**
 * @brief Výška pole s popiskem nad prvkem (popisek, mezera a prvek výšky UI_CONTROL_H).
 * @return Výška v pixelech.
 * @pre Uvnitř snímku ImGui.
 */
float ui_labeled_height(void);

/* ================================================================
 * Prvky oken dávky 10
 * ================================================================ */

/** @brief Výška pruhu upozornění (ui_notice_bar()) v logických px. */
#define UI_NOTICE_BAR_H 36.0f
/** @brief Vodorovný vnitřní okraj pruhu upozornění v logických px. */
#define UI_NOTICE_BAR_PAD_X 10.0f
/** @brief Průhlednost jantarového podkladu pruhu upozornění (0 až 255). */
#define UI_NOTICE_BAR_TINT_ALPHA 0x24

/**
 * @brief Pruh upozornění přes šířku obsahu: jantarový podklad a okraj, ikona varování, text a vpravo tlačítko.
 *
 * Pro stav, kdy obsah okna pod pruhem neodpovídá tomu, co uživatel
 * nastavil (výpis vznikl s jiným rozsahem), a jednou akcí se dá srovnat.
 * Pruh má výšku UI_NOTICE_BAR_H; text (UI_FONT_SMALL, hlavní barva) se
 * nevejde-li vedle tlačítka, zkrátí se výpustkou a celý je v bublině.
 * Tlačítko má šířku podle popisku a ikonu @p action_icon. Další prvek
 * okna následuje pod pruhem s mezerou UI_ROW_GAP.
 *
 * @param id          Řetězec pro ID pruhu.
 * @param text        Přeložený text upozornění; NULL = prázdný.
 * @param action      Popisek tlačítka (tvar z _L()); NULL = pruh bez tlačítka.
 * @param action_icon Kód ikony tlačítka (ICON_LC_*); NULL = bez ikony.
 * @return true = tlačítko bylo stisknuto.
 * @pre Uvnitř okna, mimo tabulku a nástrojovou lištu.
 * @post Poslední položkou ImGui je celý pruh (položka bez ID); kurzor je pod pruhem.
 * @note [test] Tlačítko nese značku ui_test_mark() "ui.notice_action", celý pruh "ui.notice".
 */
bool ui_notice_bar(const char *id, const char *text, const char *action, const char *action_icon);

/**
 * @brief Pasivní textová buňka tabulky nástroje: text svisle vystředěný na výšku řádku, bez reakce na myš.
 *
 * Na rozdíl od ui_tool_cell_text() buňka není položkou s chováním tlačítka,
 * takže klik projde na položku přes celý řádek (výběr řádku přes
 * ImGui::Selectable() s UI_TOOL_ROW_SELECTABLE_FLAGS), kterou okno
 * kreslí před buňkami. Text zarovnaný vlevo se při přetečení zkrátí
 * výpustkou.
 *
 * @param text      Text; NULL nebo prázdný = nic.
 * @param col_token Token barvy textu (UI_COL_*).
 * @param mono      true = neproporcionálním písmem.
 * @param right     true = zarovnat k pravé hraně buňky.
 * @pre Uvnitř buňky otevřené tabulky nástroje.
 */
void ui_tool_cell_static(const char *text, unsigned int col_token, bool mono, bool right);

/**
 * @brief Pasivní buňka s hex číslem: předpona "0x" vedlejší barvou, číslice barvou @p col_token, neproporcionálně.
 *
 * Jako ui_tool_cell_static(): klik projde na položku řádku.
 *
 * @param value     Hodnota.
 * @param digits    Počet číslic (doplní se nulami), 1 až 8.
 * @param col_token Token barvy číslic (UI_COL_*).
 * @pre Uvnitř buňky otevřené tabulky nástroje.
 */
void ui_tool_cell_static_hex(unsigned int value, int digits, unsigned int col_token);

/**
 * @brief Je ukazatel myši nad pravým textem naposledy kresleného stavového řádku?
 *
 * Pro bublinu k údajům vpravo (počty): ui_statusline() je kreslí jako text
 * bez položky ImGui, takže na ně ui_tooltip() navázat nejde.
 *
 * @return true = pravý text naposledy kresleného ui_statusline() / ui_statusline_tone() je pod
 *         ukazatelem myši a okno, ve kterém leží, je pod myší (ne překryté jiným oknem).
 * @pre Uvnitř stejného okna a snímku, hned po ui_statusline().
 */
bool ui_statusline_right_hovered(void);

/**
 * @brief Bublina k pravému textu naposledy kresleného stavového řádku, když je nad ním myš.
 *
 * Pravý text není položka ImGui (posledním prvkem řádku je výplň přes levou
 * část), takže ui_tooltip() za ui_statusline() bublinu neukáže nikdy. Tato
 * funkce testuje plochu pravého textu (ui_statusline_right_hovered()) a bublinu
 * ukáže hned (ui_tooltip_show()), zalomenou na UI_TOOLTIP_WRAP.
 *
 * @param text Přeložený text; NULL nebo prázdný = nic.
 * @pre Uvnitř stejného okna a snímku, hned po ui_statusline() / ui_statusline_tone() / ui_statusline_led().
 */
void ui_statusline_right_tooltip(const char *text);

/**
 * @brief Plocha pravého textu naposledy kresleného stavového řádku.
 *
 * Pro okno, které do pravého textu kreslí drobný prvek (vzorek barvy
 * plotteru): text je zarovnaný vpravo, takže x0 je jeho začátek a polohu
 * části textu volající dopočte šířkou předchozí části (ImGui::CalcTextSize()
 * písmem UI_FONT_SMALL). Svisle plocha pokrývá řádek pod linkou; text
 * výšky písma leží v ní uprostřed.
 *
 * @return (x0, y0, x1, y1) v souřadnicích obrazovky; nulová, když řádek pravý text neměl.
 * @pre Uvnitř stejného okna a snímku, hned po ui_statusline() / ui_statusline_tone() / ui_statusline_led().
 */
ImVec4 ui_statusline_right_rect(void);

/** @brief Výška proužku podílu (ui_tool_cell_bar()) v logických px. */
#define UI_TOOL_BAR_H 6.0f
/** @brief Mezera mezi kontrolkou a textem stavového řádku (ui_statusline_led()) v logických px. */
#define UI_STATUSLINE_LED_GAP 6.0f

/**
 * @brief Proužek podílu přes šířku buňky: podklad UI_COL_RAISED a akcentní výplň délky podle @p fraction.
 *
 * Jen zobrazení hodnoty, kterou ukazuje sousední buňka (procento). Proužek
 * má výšku UI_TOOL_BAR_H, leží svisle uprostřed řádku a nereaguje na myš
 * (klik projde na položku přes celý řádek jako u ui_tool_cell_static()).
 * Nenulový podíl má výplň aspoň 1 px, aby byl vidět.
 *
 * @param fraction Podíl 0 až 1 (mimo rozsah se ořízne; NaN = 0).
 * @pre Uvnitř buňky otevřené tabulky nástroje.
 */
void ui_tool_cell_bar(float fraction);

/**
 * @brief Řádek záhlaví jako ui_tool_table_headers() s bublinou u každého sloupce.
 *
 * Záhlaví nese chování ImGui (řazení klikem u tabulky s
 * ImGuiTableFlags_Sortable, změna šířky tahem); bublina se ukáže nad
 * záhlavím sloupce se zpožděním jako ui_tooltip().
 *
 * @param tips Přeložené texty bublin podle indexu sloupce (TableGetColumnCount() prvků);
 *             NULL v poli = sloupec bez bubliny; NULL místo pole = jako ui_tool_table_headers().
 * @pre Po ui_tool_table_begin() a nastavení sloupců, před prvním řádkem.
 */
void ui_tool_table_headers_tips(const char *const *tips);

/**
 * @brief Stavový řádek jako ui_statusline_tone() s kontrolkou před levým textem.
 *
 * Kontrolka (vzhled jako ui_led()) leží svisle uprostřed řádku u levého
 * okraje, levý text začíná za ní s mezerou UI_STATUSLINE_LED_GAP. Pro okno,
 * jehož stavový řádek ukazuje stav sběru (běží / stojí).
 *
 * @param led   Stav kontrolky.
 * @param left  Text vlevo; NULL nebo prázdný = jen kontrolka.
 * @param tone  Barva levého textu (jako u ui_statusline_tone()).
 * @param right Text vpravo (počty); NULL nebo prázdný = nic.
 * @pre Jako ui_statusline(); ui_statusline_right_hovered() platí i po tomto řádku.
 */
void ui_statusline_led(en_UI_STATUS led, const char *left, en_UI_STATUS tone, const char *right);

/** @brief Strana čtverce přepínače stavového řádku (ui_statusline_led_toggles()) v logických px. */
#define UI_STATUSLINE_TOGGLE 20.0f
/** @brief Strana ikony přepínače stavového řádku v logických px. */
#define UI_STATUSLINE_TOGGLE_ICON 14.0f
/** @brief Mezera mezi přepínači stavového řádku v logických px. */
#define UI_STATUSLINE_TOGGLE_GAP 4.0f
/** @brief Zaoblení rohů přepínače stavového řádku v logických px. */
#define UI_STATUSLINE_TOGGLE_RADIUS 4.0f

/**
 * @brief Jeden přepínač s ikonou ve stavovém řádku (ui_statusline_led_toggles()).
 *
 * @invariant @c id a @c state nejsou NULL; @c id je v okně jedinečné a stálé (např. "##dbg_sl_bp").
 * @note Řetězce i @c state vlastní volající; musí platit po dobu volání ui_statusline_led_toggles().
 */
typedef struct {
    const char *id;        /**< ID prvku ImGui (nekreslí se) */
    const char *icon;      /**< kód ikony (ICON_LC_*) */
    const char *fallback;  /**< krátký text místo ikony bez písma ikon; NULL = prázdný přepínač */
    bool *state;           /**< stav přepínače; stisk ho obrátí */
    const char *tooltip;   /**< přeložený text bubliny (povinný: přepínač nemá popisek); NULL = bez bubliny */
    const char *test_mark; /**< [test] jméno značky ui_test_mark(); NULL = bez značky */
} st_UI_STATUSLINE_TOGGLE;

/**
 * @brief Stavový řádek jako ui_statusline_led() s řadou malých přepínačů s ikonou vpravo místo pravého textu.
 *
 * Pro okno, jehož stavový řádek ukazuje i stav, který jde jedním klikem
 * přepnout (okno Debugger: otevřená okna Breakpoints, Memory Browser
 * a Disassembler). Přepínače jsou čtverce UI_STATUSLINE_TOGGLE s ikonou
 * UI_STATUSLINE_TOGGLE_ICON, mezi sebou UI_STATUSLINE_TOGGLE_GAP, zarovnané
 * k pravému okraji řádku a svisle uprostřed pod linkou. Před nimi je svislá
 * linka UI_COL_BORDER (jako mezi stavem a zprávou ui_statusline_state()),
 * na obou stranách mezera UI_ROW_GAP. Vypnutý přepínač nemá plochu ani
 * okraj (ikona UI_COL_TEXT_SECONDARY, pod myší plocha UI_COL_RAISED a ikona
 * UI_COL_TEXT); zapnutý má plochu UI_COL_SELECTED, ikonu UI_COL_TEXT
 * a akcentní linku u spodní hrany jako ui_toolbar_icon_toggle(). Levý text
 * dostane šířku, která před linkou zbude, a delší se zkrátí výpustkou
 * (bublina jako u ui_statusline_led(), i s ui_statusline_set_next_left_tooltip()).
 *
 * Přepínače nejsou kandidáti výchozího fokusu navigace
 * (ImGuiItemFlags_NoNavDefaultFocus, jako prvky nástrojové lišty); Tab
 * a šipky na ně dojdou.
 *
 * @param led    Stav kontrolky.
 * @param left   Text vlevo; NULL nebo prázdný = jen kontrolka.
 * @param tone   Barva levého textu (jako u ui_statusline_tone()).
 * @param toggles Pole přepínačů zleva doprava; NULL = žádné (pak jako ui_statusline_led() bez pravého textu).
 * @param count  Počet prvků @p toggles (záporný se bere jako 0).
 * @return Index přepínače, který uživatel v tomto snímku stiskl (jeho stav je už obrácený), jinak -1.
 * @pre Jako ui_statusline().
 * @post Stisknutému přepínači se obrátí @c *state; ostatní stavy se nemění.
 *       ui_statusline_right_hovered() vrací po tomto řádku false (pravý text není).
 */
int ui_statusline_led_toggles(en_UI_STATUS led, const char *left, en_UI_STATUS tone, const st_UI_STATUSLINE_TOGGLE *toggles, int count);

/**
 * @brief Dá příštímu stavovému řádku vlastní bublinu levé části místo zkráceného levého textu.
 *
 * Bez volání ukáže stavový řádek bublinu levé části jen tehdy, když se levý
 * text nevešel a je zkrácený výpustkou (bublina pak obsahuje celý levý text).
 * Po volání ukáže nad levou částí řádku (kontrolka a text) bublinu
 * ui_tooltip_show() s textem @p text vždy, zkrácený text nezkrácený.
 * Pro okno, jehož levý text je krátké shrnutí delší zprávy (výsledek
 * načtení souboru v okně Debugger).
 *
 * @param text Přeložený text bubliny; NULL nebo prázdný = bez vlastní bubliny
 *             (platí výchozí chování). Ukazatel musí platit do příštího
 *             ui_statusline() / ui_statusline_tone() / ui_statusline_led().
 * @pre UI vlákno, uvnitř snímku ImGui, před stavovým řádkem téhož okna.
 * @post Nastavení platí jen pro jeden stavový řádek (ten je spotřebuje).
 */
void ui_statusline_set_next_left_tooltip(const char *text);

/**
 * @brief Stavový řádek se stavem a zprávou: kontrolka a stav, za svislou linkou poslední zpráva, vpravo údaje.
 *
 * Pro okno, které dole ukazuje trvalý stav zařízení (Playing, Stopped) a
 * zároveň výsledek poslední akce (okno Virtual CMT). Kontrolka a text stavu
 * (hlavní barva textu) leží vlevo a nezkracují se; za nimi je svislá linka
 * UI_COL_BORDER a zpráva v barvě podle @p tone. Pravý text je zarovnaný
 * k pravému okraji jako u ui_statusline(). Zpráva dostane šířku, která mezi
 * stavem a pravým textem zbude (ui_statusline_state_message_width()); delší
 * se ořízne výpustkou. Bublina nad zprávou ukáže @p message_full, když se
 * liší od @p message nebo když se zpráva ořízla (pak celou @p message).
 * Barva zprávy stav kontrolky nemění: kontrolka patří stavu.
 *
 * @param led          Stav kontrolky.
 * @param state        Text stavu; NULL nebo prázdný = jen kontrolka.
 * @param message      Zobrazená zpráva (volající ji smí zkrátit sám, např. cestu uprostřed); NULL nebo prázdná = nic.
 * @param message_full Celá zpráva do bubliny; NULL = @p message.
 * @param tone         Barva zprávy (jako u ui_statusline_tone()).
 * @param right        Text vpravo; NULL nebo prázdný = nic.
 * @pre Jako ui_statusline(); ui_statusline_right_hovered() a ui_statusline_right_rect() platí i po tomto řádku.
 */
void ui_statusline_state(en_UI_STATUS led, const char *state, const char *message, const char *message_full, en_UI_STATUS tone,
                         const char *right);

/**
 * @brief Šířka, kterou ui_statusline_state() dá zprávě při daném stavu a pravém textu.
 *
 * Pro volajícího, který zprávu zkracuje sám (cesta uprostřed zprávy okna
 * Virtual CMT); šířku textu zprávy pak měří písmem UI_FONT_SMALL
 * (ImGui::PushFont(NULL, UI_FONT_SMALL)).
 *
 * @param state Text stavu (jako u ui_statusline_state()).
 * @param right Text vpravo.
 * @return Šířka v pixelech (>= 0).
 * @pre Uvnitř okna, na místě, kde se pak řádek kreslí (bere zbývající šířku obsahu).
 */
float ui_statusline_state_message_width(const char *state, const char *right);

/**
 * @brief Plochy částí naposledy kresleného ui_statusline_state().
 *
 * @param[out] led     Kontrolka; NULL = nezajímá.
 * @param[out] state   Text stavu (nulová plocha bez textu); NULL = nezajímá.
 * @param[out] message Zobrazená část zprávy (nulová plocha bez zprávy); NULL = nezajímá.
 * @pre Uvnitř stejného okna a snímku, hned po ui_statusline_state(). Plochy jsou (x0, y0, x1, y1) v souřadnicích obrazovky.
 */
void ui_statusline_state_rects(ImVec4 *led, ImVec4 *state, ImVec4 *message);

/**
 * @brief Modál se zprávou a jediným tlačítkem OK (chyba operace, výsledek).
 *
 * Volá se každý snímek. Když je *open true, modál se otevře uprostřed
 * okna, ze kterého je volán, a drží, dokud ho uživatel nezavře tlačítkem
 * OK, klávesou Enter nebo Esc; pak se *open nastaví na false. Klávesu,
 * která modál zavřela, nedostane okno pod ním (ui_modal_consume_keys()).
 * Text se zalamuje na UI_CONFIRM_WRAP jen na mezerách (jako ui_confirm_modal()).
 *
 * @param id    Stabilní ID modálu bez "###".
 * @param open  Řídí viditelnost; nesmí být NULL.
 * @param title Přeložený titulek.
 * @param text  Přeložený text zprávy.
 * @return 1 = zavřeno v tomto snímku, -1 = čeká (nebo modál není otevřený).
 * @pre Uvnitř okna, na stejné úrovni zásobníku ID každý snímek.
 */
int ui_message_modal(const char *id, bool *open, const char *title, const char *text);

/** @brief Kolik snímků po otevření drží ui_modal_center_next() modál na středu okna (modál s automatickou velikostí se ustálí). */
#define UI_MODAL_RECENTER_FRAMES 3

/**
 * @brief Umístí příští modál (ImGui::BeginPopupModal()) na střed okna, ze kterého se volá.
 *
 * Střed je střed kořenového okna právě kresleného okna (okna nástroje, ne
 * vnořeného okna a ne hlavního okna emulátoru). Bez počítadla platí poloha
 * jen při objevení modálu (ImGuiCond_Appearing). Modál s automatickou
 * velikostí, jehož obsah se v prvních snímcích ještě mění (zalamovaný text
 * závisí na šířce), by tak zůstal posunutý: s počítadlem se poloha nastavuje
 * každý snímek, dokud počítadlo neklesne na nulu (volající ho při otevření
 * nastaví na UI_MODAL_RECENTER_FRAMES), pak už jen při objevení, takže
 * modál jde přesunout.
 *
 * @param recenter_frames Počítadlo snímků se vnucenou polohou (funkce ho snižuje); NULL = jen při objevení.
 * @pre Uvnitř okna, těsně před ImGui::BeginPopupModal().
 */
void ui_modal_center_next(int *recenter_frames);

#ifdef __cplusplus
}

/**
 * @brief [test] Obdélníky částí naposledy kresleného ui_filter_field().
 * @param[out] field Rám celého pole; smí být NULL.
 * @param[out] count Obdélník textu počtu; smí být NULL.
 */
void ui_table_tool_test_filter_rects(ImVec4 *field, ImVec4 *count);

/**
 * @brief [test] Barva rámečku naposledy kresleného pole filtru.
 * @return Barva (po uplatnění průhlednosti stylu).
 */
ImU32 ui_table_tool_test_filter_border(void);

/**
 * @brief [test] Barva levého textu naposledy kresleného stavového řádku.
 * @return Barva (po uplatnění průhlednosti stylu); 0, když řádek levý text neměl.
 */
ImU32 ui_table_tool_test_statusline_color(void);

/**
 * @brief [test] Levý text naposledy kresleného stavového řádku (ui_statusline(), _tone(), _led()).
 * @return Kopie textu (nejvýš 511 bajtů); prázdný řetězec, když řádek levý text neměl. Platí do příštího stavového řádku.
 */
const char *ui_table_tool_test_statusline_left(void);

/**
 * @brief [test] Bublina záhlaví sloupce naposledy kresleného ui_tool_table_headers_tips().
 * @param column Index sloupce (do 31).
 * @return Text bubliny, jak ho dostal prvek (ukazatel volajícího); NULL = sloupec bez bubliny,
 *         záhlaví bez bublin nebo index mimo rozsah.
 */
const char *ui_table_tool_test_header_tip(int column);

/**
 * @brief [test] Obdélníky naposledy kresleného ui_tool_cell_bar().
 * @param[out] track Podklad proužku; smí být NULL.
 * @param[out] fill  Výplň proužku (nulová šířka u nulového podílu); smí být NULL.
 */
void ui_table_tool_test_bar_rects(ImVec4 *track, ImVec4 *fill);

/**
 * @brief [test] Kontrolka a začátek levého textu naposledy kresleného ui_statusline_led().
 * @param[out] led    Obdélník kontrolky (nulový u stavového řádku bez kontrolky); smí být NULL.
 * @param[out] left_x Vodorovná souřadnice začátku levého textu; smí být NULL.
 */
void ui_table_tool_test_statusline_led(ImVec4 *led, float *left_x);

/**
 * @brief [test] Stav naposledy kresleného ui_select_all_header().
 * @param[out] rect Rám prvku; smí být NULL.
 * @return 0 = prázdný, 1 = část, 2 = vše.
 */
int ui_table_tool_test_select_all(ImVec4 *rect);

/**
 * @brief [test] Obdélník bloku naposledy kresleného ui_empty_state() a plocha, ve které se středil.
 * @param[out] block Obdélník bloku; smí být NULL.
 * @param[out] area  Zbývající plocha v okamžiku volání; smí být NULL.
 */
void ui_table_tool_test_empty_rects(ImVec4 *block, ImVec4 *area);

/**
 * @brief [test] Nadpis naposledy kresleného ui_empty_state() (přeložený text, jak ho dostal).
 * @return Nadpis; NULL = žádný prázdný stav ještě nebyl nebo neměl nadpis. Ukazatel patří volajícímu prázdného stavu.
 */
const char *ui_table_tool_test_empty_title(void);

/**
 * @brief [test] Byla tlačítka pravé skupiny naposledy kreslené lišty zúžená na ikony?
 * @return true = ano.
 */
bool ui_table_tool_test_toolbar_compact(void);

/**
 * @brief [test] Obdélník popisku naposledy kresleného ui_labeled_begin().
 * @return Místo vyhrazené popisku (x0, y0, x1, y1) v souřadnicích obrazovky.
 */
ImVec4 ui_table_tool_test_labeled_rect(void);

/**
 * @brief [test] Naposledy kreslená pravá skupina řádku nabídky (ui_menubar_right_begin()).
 * @param[out] level Úroveň zúžení (en_UI_MENUBAR_LEVEL), nebo -1 pro měřicí snímek bez kreslení; smí být NULL.
 * @return Obdélník skupiny (x0, y0, x1, y1) v souřadnicích obrazovky: od prvního po poslední kreslený prvek,
 *         výška prvků; nulový pro měřicí snímek.
 */
ImVec4 ui_table_tool_test_menubar_right(int *level);

/**
 * @brief [test] Kolik přepínacích tlačítek se stavem (ui_toolbar_toggle(), ui_toggle_button_sized()) se kreslilo v tomto snímku.
 * @return Počet; 0 = žádné.
 * @pre Uvnitř snímku ImGui nebo po jeho konci (před dalším NewFrame()).
 */
int ui_table_tool_test_toggles_drawn(void);

/**
 * @brief [test] Kolik ikonových tlačítek (ui_toolbar_icon_button(), ui_toolbar_icon_toggle(), ui_icon_button_styled()) se
 *        kreslilo v právě běžícím nebo posledním dokončeném snímku.
 * @return Počet; 0, když se v tom snímku žádné nekreslilo.
 * @pre Uvnitř snímku ImGui nebo po jeho konci (před dalším NewFrame()).
 */
int ui_table_tool_test_icon_buttons_drawn(void);

/**
 * @brief Největší počet značek ui_test_mark() (další se tiše zahodí).
 *
 * Značky se neuvolňují a sčítají se přes všechna okna, která test kreslí
 * (okno Stack Regions jich má 33; test oken nad pamětí d11 s Memory
 * Browserem po kroku 11c přes 96), proto 192.
 */
#define UI_TEST_MARKS_MAX 192

/**
 * @brief [test] Zapamatuje obdélník poslední položky ImGui pod jménem.
 *
 * Pro testy oken bez okna systému, které potřebují kliknout na prvek
 * kreslený uvnitř funkce okna (tlačítko lišty). Okno značku volá hned po
 * prvku; cena je jedno porovnání ukazatele na značku a snímek.
 *
 * @param name Jméno značky: řetězcový literál (porovnává se ukazatel, pak text), např. "mcp_act.pause".
 * @pre Uvnitř okna, po prvku.
 */
void ui_test_mark(const char *name);

/**
 * @brief [test] Obdélník naposledy zapamatovaný pod jménem.
 * @param name Jméno značky.
 * @return Obdélník (x0, y0, x1, y1) v souřadnicích obrazovky; nulový, když značka neexistuje.
 */
ImVec4 ui_test_rect(const char *name);
#endif

#endif /* UI_TABLE_TOOL_H */
