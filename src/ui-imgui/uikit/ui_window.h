/**
 * @file   ui_window.h
 * @brief  Rám okna nástroje: stabilní ID, výchozí a nejmenší velikost, strop podle pracovní plochy, první umístění.
 *
 * Společné otevření okna nástroje. Jméno okna pro ImGui se skládá jako
 * `"<titulek>###<id>"`, takže ID okna (a s ním záznam polohy a velikosti
 * v souboru rozvržení) nezávisí na jazyku ani na textu titulku. Rozměry se
 * zadávají v logických pixelech (ui_scale.h). Okno formuláře nastavení
 * (UI_WINDOW_KIND_FORM) dostane širší okraj obsahu UI_WINDOW_PAD.
 *
 * ImGui počítá ID okna jen z textu za "###" (ImHashStr() značku samu do
 * otisku nezahrnuje, ověřeno v src/libs/imgui/imgui.cpp) a pod stejným
 * textem ukládá záznam `[Window][...]`. Okno se jménem `"<překlad>###X"` má
 * proto stejné ID i záznam jako dřívější okno se jménem `"X"`.
 *
 * Uložená poloha a velikost okna mají vždy přednost: výchozí velikost
 * i první umístění se uplatní jen u okna, které záznam v souboru rozvržení
 * nemá (ImGuiCond_FirstUseEver). Strop a minimum platí vždy.
 *
 * Souborové dialogy oken nástrojů se kreslí přes ui_file_dialog_display(),
 * které jim zadá výchozí a nejmenší velikost.
 *
 * @par Vlákna
 * Jen UI vlákno, uvnitř snímku ImGui.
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

#ifndef UI_WINDOW_H
#define UI_WINDOW_H

#ifndef __cplusplus
#include <stdbool.h>
#endif

/** @brief Největší délka jména okna složeného z titulku a ID, včetně ukončovací nuly. */
#define UI_WINDOW_NAME_MAX 512

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Způsob prvního umístění okna, které nemá uloženou polohu. */
typedef enum {
    UI_WINDOW_PLACE_PORTRAIT,   /**< Volné místo podél boků hlavního okna (auto_layout_first_use_portrait()). */
    UI_WINDOW_PLACE_NEAR_MOUSE, /**< U kurzoru myši, uvnitř hlavního okna (auto_layout_first_use_near_mouse()). */
    UI_WINDOW_PLACE_NONE        /**< Polohu neurčuje; zůstává na ImGui nebo na volajícím. */
} en_UI_WINDOW_PLACE;

/** @brief Druh okna: určuje vnitřní okraj obsahu. */
typedef enum {
    UI_WINDOW_KIND_TOOL = 0, /**< Okno nástroje: hustý okraj globálního stylu (ui_theme.h). Výchozí. */
    UI_WINDOW_KIND_FORM      /**< Okno formuláře nastavení: okraj obsahu UI_WINDOW_PAD ze všech stran. */
} en_UI_WINDOW_KIND;

/**
 * @brief Popis okna nástroje pro ui_window_begin().
 *
 * Invarianty: `title` a `id` nejsou NULL a `id` není prázdné; `id` je
 * v aplikaci jedinečné a mezi verzemi se nemění (je klíčem záznamu
 * v souboru rozvržení). Rozměry jsou nezáporné.
 *
 * Řetězce stačí platné po dobu volání ui_window_begin() (kopírují se).
 */
typedef struct {
    const char *title;        /**< Přeložený titulek (UTF-8). Část od prvního "##" se zahodí, takže smí přijít
                               *   i text s příponou ID (překlad klíče tvaru "Titulek##neco"). */
    const char *id;           /**< Stabilní ID bez "###". Nové okno: krátké, `snake_case`. Okno, které dřív mělo
                               *   jméno odvozené z titulku: dřívější anglické jméno okna (včetně případné
                               *   přípony "##..."), aby záznam v souboru rozvržení platil dál. */
    float w, h;               /**< Výchozí velikost v logických px; 0 = osa podle obsahu. U okna s příznakem
                               *   ImGuiWindowFlags_AlwaysAutoResize slouží jen jako odhad pro první umístění. */
    float min_w, min_h;       /**< Nejmenší velikost v logických px; 0 = bez minima. */
    int flags;                /**< ImGuiWindowFlags. */
    en_UI_WINDOW_PLACE place; /**< První umístění. */
    en_UI_WINDOW_KIND kind;   /**< Druh okna (okraj obsahu); neuvedený = UI_WINDOW_KIND_TOOL. */
    bool self_sized;          /**< true = velikost, omezení velikosti a první umístění si okno nastavuje samo
                               *   (ImGui::SetNextWindowSize(), SetNextWindowSizeConstraints() před
                               *   ui_window_begin()); rám pak `w`, `h`, `min_w`, `min_h` a `place` nepoužije
                               *   a nic z toho nezapíše. Pro okno s vlastním výpočtem velikosti z metrik
                               *   písma (Virtual CMT, Tape check). Neuvedený = false. */
} st_UI_WINDOW_SPEC;

/**
 * @brief Otevře okno nástroje (obal ImGui::Begin()).
 *
 * Složí jméno `"<title>###<id>"`, nastaví výchozí velikost
 * (ImGuiCond_FirstUseEver, nejvýš velikost pracovní plochy), omezení
 * velikosti (minimum z popisu, maximum = pracovní plocha monitoru) a první
 * umístění podle `spec->place`. Pracovní plocha se bere z monitoru, na
 * kterém okno leží; u okna, které ještě neexistuje, z monitoru hlavního
 * okna. Je-li minimum větší než pracovní plocha, sníží se na ni.
 *
 * Okno druhu UI_WINDOW_KIND_FORM má vnitřní okraj obsahu
 * ui_px(UI_WINDOW_PAD); ostatní okraj globálního stylu. Okraj platí jen
 * pro toto okno (styl se po otevření vrací).
 *
 * Pro okno bez výchozí velikosti (`w` nebo `h` nulové) se k prvnímu
 * umístění použije odhad UI_WINDOW_PLACE_HINT_W x UI_WINDOW_PLACE_HINT_H.
 *
 * Okno s `self_sized` rám jen pojmenuje a otevře (okraj formuláře platí);
 * velikost, strop i první umístění nastavuje volající sám (strop podle
 * monitoru okna mu dá ui_window_work_area()).
 *
 * @param spec   Popis okna; nesmí být NULL.
 * @param p_open Příznak otevření předaný ImGui::Begin() (křížek v titulku); smí být NULL.
 * @return Návratová hodnota ImGui::Begin(): false = okno je sbalené nebo
 *         celé oříznuté a obsah se nemá kreslit.
 * @pre UI vlákno, mezi ImGui::NewFrame() a ImGui::Render().
 * @post Okno je otevřené na zásobníku ImGui; volající MUSÍ zavolat
 *       ui_window_end() bez ohledu na návratovou hodnotu.
 * @note Jméno delší než UI_WINDOW_NAME_MAX - 1 bajtů se zkrátí v titulku, ID zůstane celé.
 */
bool ui_window_begin(const st_UI_WINDOW_SPEC *spec, bool *p_open);

/**
 * @brief Uzavře okno otevřené ui_window_begin() (obal ImGui::End()).
 *
 * Zaznamená, zda je na konci okna otevřený některý popup a zda je vidět
 * kurzor navigace ImGui (obojí pro ui_window_escape_pressed() v příštím
 * snímku).
 *
 * Má-li okno (nebo jeho vnořené okno) fokus, vykoná globální zkratky
 * emulátoru (ui_window_global_shortcuts_run()), ale jen když nad žádným
 * oknem není otevřený popup (nabídka, roleta komba, modální dialog,
 * dotaz), žádný prvek není aktivní (textové pole, do kterého se píše,
 * tažení myší) a neběží přepínač oken ImGui (Ctrl+Tab). Zkratky platí
 * i pro sbalené okno s fokusem. Vlastní zkratky okna mají přednost: okno
 * je vyřídí dřív (před ui_window_end()) a klávesu zamkne
 * (ui_window_key_consume()).
 *
 * @pre Předcházelo párové volání ui_window_begin() ve stejném snímku, nebo
 *      ImGui::Begin() okna, které chce stejné chování Esc a zkratek bez
 *      rámu (okno Debugger, debugger_window.cpp).
 */
void ui_window_end(void);

/**
 * @brief Záznam o tom, o kolik okno v jedné ose samo vyrostlo (aby šlo velikost vrátit).
 *
 * Okno, které se kvůli obsahu samo zvětší (rozbalené vlastnosti v okně
 * Virtual CMT, otevřený panel v Memory Browseru), si zapamatuje přírůstek
 * a rozměr po něm. Až obsah místo přestane potřebovat, vrátí rozměr, ale
 * jen když ho uživatel mezitím nezměnil (skutečný rozměr se shoduje
 * s rozměrem po posledním růstu). Na ose ani směru (doleva, dolů) záznam
 * nezávisí; polohu okna řeší volající.
 *
 * @invariant grown == 0 <=> okno nevyrostlo (grown_size pak nic neznamená);
 *            grown > 0 => grown_size je rozměr po posledním růstu.
 */
typedef struct st_UI_WINDOW_GROWTH {
    float grown;      /**< o kolik px okno samo vyrostlo od začátku řady růstů; 0 = nevyrostlo */
    float grown_size; /**< rozměr okna v ose (px) po posledním růstu; liší-li se od skutečného, změnil ho uživatel */
} st_UI_WINDOW_GROWTH;

/**
 * @brief Má okno rozměr, na který ho naposledy zvětšil záznam (uživatel ho nezměnil)?
 * @param g Záznam; nesmí být NULL.
 * @param size_now Skutečný rozměr okna v ose (px).
 * @return true = okno vyrostlo a rozměr se od posledního růstu nezměnil (tolerance 1 px).
 */
bool ui_window_growth_untouched(const st_UI_WINDOW_GROWTH *g, float size_now);

/**
 * @brief Zapíše růst okna z rozměru @p size_before na @p size_after.
 *
 * Navazuje na předchozí růst, jen když okno mělo rozměr po něm
 * (ui_window_growth_untouched()); jinak začíná nová řada od @p size_before.
 * Růst menší než 0,5 px se nezapíše.
 *
 * @param g Záznam; nesmí být NULL.
 * @param size_before Rozměr okna před růstem (px).
 * @param size_after Rozměr okna po růstu (px).
 * @post Při zapsaném růstu g->grown_size == @p size_after.
 */
void ui_window_growth_note(st_UI_WINDOW_GROWTH *g, float size_before, float size_after);

/**
 * @brief Vrátí rozměr, o který okno samo vyrostlo, nejvýš na @p floor_size.
 *
 * Změnil-li uživatel rozměr od posledního růstu, nic nevrací a záznam
 * zahodí. Jinak je výsledek rozměr před řadou růstů, ale ne menší než
 * @p floor_size (nové minimum okna); záznam si nechá jen to, co zbylo
 * nevrácené.
 *
 * @param g Záznam; nesmí být NULL.
 * @param size_now Skutečný rozměr okna v ose (px).
 * @param floor_size Nejmenší přípustný výsledek (px); 0 = bez meze.
 * @return Nový rozměr okna (px), nejvýš @p size_now; rovná-li se @p size_now, okno se nemění.
 * @post Výsledek menší než @p size_now => g->grown_size == výsledek (nebo záznam prázdný).
 */
float ui_window_growth_take_back(st_UI_WINDOW_GROWTH *g, float size_now, float floor_size);

/**
 * @brief Zahodí záznam (okno se bere jako nezvětšené).
 * @param g Záznam; nesmí být NULL.
 */
void ui_window_growth_forget(st_UI_WINDOW_GROWTH *g);

/**
 * @brief Žádá uživatel zavření právě kresleného okna klávesou Esc?
 *
 * Ano, když je Esc právě stisknutý (bez opakování a bez modifikátorů),
 * okno nebo jeho vnořené okno má fokus a žádný prvek není aktivní
 * (rozepsané textové pole si Esc bere samo: vrací původní text). Otevřená
 * roleta komba, popup nebo modální dialog nad oknem mají fokus samy, Esc
 * tedy zavře jen je; to platí i ve snímku, ve kterém je Esc zavřel a fokus
 * se vrátil oknu (navigace ImGui zavírá nabídku hned na začátku snímku,
 * proto funkce vrací false, když na konci minulého snímku byl otevřený
 * popup; zaznamenává to ui_window_end()). Klávesy emulovaného stroje se netýká: ty hlavní okno
 * předává jen při vlastním fokusu (main_window_focus.h).
 *
 * Vedlejší účinek při návratu true: kurzor navigace ImGui, který zapnul až
 * tento stisk Esc (navigace ImGui při fokusu ve vnořeném okně z něj
 * vystoupí a kurzor ukáže), se zase vypne, aby po zavřeném okně nezůstal
 * rámeček fokusu. Kurzor viditelný už na konci minulého snímku (uživatel
 * navigoval klávesnicí) zůstane; viditelnost zaznamenává ui_window_end().
 *
 * @return true = okno se má zavřít stejně jako tlačítkem Cancel nebo křížkem.
 * @pre UI vlákno, uvnitř okna, PŘED kreslením jeho prvků (aktivní prvek se
 *      posuzuje ve stavu z minulého snímku; textové pole by jinak Esc
 *      zpracovalo dřív a přestalo být aktivní).
 */
bool ui_window_escape_pressed(void);

/**
 * @brief Byl na konci minulého snímku nad některým oknem otevřený popup (nabídka, roleta, modál)?
 *
 * Zaznamenává ui_window_end() (stejný záznam používá
 * ui_window_escape_pressed()). Pro vlastní klávesy okna: klávesa, kterou
 * navigace ImGui v tomto snímku potvrdila položku nabídky (Enter) nebo
 * nabídku zavřela (Esc), se v témže snímku nesmí dostat k oknu, kterému se
 * vrátil fokus; nabídka je v okamžiku, kdy okno klávesy čte, už zavřená.
 *
 * @return true = v minulém snímku byl otevřený popup (klávesy okna v tomto snímku nebrat).
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
bool ui_popup_was_open_last_frame(void);

/**
 * @brief Složí jméno okna pro ImGui z titulku a stabilního ID.
 *
 * Výsledek je `"<title bez části od prvního '##'>###<id>"`. Slouží i kódu,
 * který jméno okna potřebuje mimo ui_window_begin() (hledání okna, testy).
 *
 * @param[out] buf      Výstupní buffer; vždy ukončený nulou, je-li buf_size > 0.
 * @param      buf_size Velikost bufferu v bajtech.
 * @param      title    Titulek; NULL = prázdný.
 * @param      id       Stabilní ID bez "###"; NULL = prázdné.
 * @note Nevejde-li se jméno, zkrátí se titulek (na hranici znaku UTF-8); ID se zkrátí jen tehdy,
 *       když se samo nevejde.
 */
void ui_window_compose_name(char *buf, int buf_size, const char *title, const char *id);

/**
 * @brief Vykreslí souborový dialog ImGuiFileDialog s daným klíčem ve výchozí a nejmenší velikosti.
 *
 * Obal ImGuiFileDialog::Instance()->Display(key) pro okna nástrojů.
 * Dialog bez zadané velikosti se při prvním otevření (nový klíč nebo
 * titulek, bez záznamu v souboru rozvržení) přizpůsobí obsahu, který bere
 * dostupné místo, a otevře se jako okénko několik desítek pixelů velké.
 * Funkce proto zadá výchozí velikost UI_FILE_DIALOG_W x UI_FILE_DIALOG_H
 * (jen pro dialog bez uložené velikosti) a nejmenší velikost
 * UI_FILE_DIALOG_MIN_W x UI_FILE_DIALOG_MIN_H (vždy; opraví i malou
 * velikost uloženou dřív v souboru rozvržení). Obojí v logických px.
 * Při každém otevření dialog postaví na střed okna, ze kterého se volá
 * (mimo okno na střed hlavního okna), celý do pracovní plochy monitoru
 * tohoto okna; dál ho uživatel smí přesunout.
 *
 * @param key Klíč dialogu z OpenDialog().
 * @return Návratová hodnota Display(): true = uživatel dialog uzavřel
 *         (OK nebo Cancel), volající si přečte IsOk() a zavolá Close().
 * @pre UI vlákno, uvnitř snímku ImGui; volá se každý snímek na místě,
 *      odkud byl dialog otevřen (modální dialog patří k aktuálnímu oknu).
 */
bool ui_file_dialog_display(const char *key);

/**
 * @brief Zaznamená okno nástroje, ze kterého se právě otevírá dialog kreslený mimo okna.
 *
 * Globální souborový dialog (imgui_filechooser.cpp) kreslí main_window.cpp
 * na nejvyšší úrovni, ne okno, které o něj požádalo. Bez záznamu se otevře
 * na středu hlavního okna a jeho okno systému nemá s oknem nástroje žádný
 * vztah: okno nástroje vytažené mimo hlavní okno ho při překryvu zakryje
 * (zkoušky myší 13-0, K1: Save MZF file as z okna Virtual CMT). Funkce se
 * volá v okamžiku otevření dialogu a zapamatuje si kořenové okno, ve
 * kterém se právě kreslí (klik na tlačítko, položka nabídky okna; nabídka
 * a vnořené okno patří svému oknu). Volá-li se mimo okna (akce okna
 * odložená za jeho End(), jako akce okna Virtual CMT; dotaz kreslený na
 * nejvyšší úrovni; globální zkratka), bere okno s fokusem. Modál kreslený
 * mimo okna je hostitelem sám, a má-li vlastní okno systému s rodičem, je
 * rodičem dialogu tento rodič. ui_file_dialog_display_hosted() pak dialog
 * postaví nad toto okno. Hostitelem není hlavní okno emulátoru, jeho lišta
 * nabídek ani jiné nepřemístitelné okno (ImGuiWindowFlags_NoMove): tam
 * záznam zůstane prázdný a dialog se chová jako dřív.
 *
 * @pre UI vlákno. Mimo snímek ImGui nebo bez vhodného okna jen smaže dřívější záznam.
 * @post Záznam platí pro dialog, který se otevře vzápětí (než
 *       ui_file_dialog_display_hosted() uvidí dialog zavřený).
 * @note Volat jen z UI vlákna: čte stav ImGui. Dialog otevřený z jiného
 *       vlákna (emulace žádá soubor) hostitele nemá.
 */
void ui_dialog_host_capture(void);

/**
 * @brief Vykreslí souborový dialog kreslený mimo okno, které ho otevřelo, nad tímto oknem.
 *
 * Obal ImGuiFileDialog::Instance()->Display(key) pro dialog na nejvyšší
 * úrovni (globální výběr souboru). Dialog bez uložené velikosti dostane
 * UI_FILE_DIALOG_W x UI_FILE_DIALOG_H (jen když je otevřený: dřív volající
 * zadával velikost každý snímek a připadla dalšímu oknu snímku). Má-li
 * dialog hostitele (ui_dialog_host_capture()), jeho okno systému dostane
 * za rodiče okno systému hostitele (ImGuiWindowClass::ParentViewportId,
 * backend z něj dělá podřízené okno, které leží nad rodičem; pořadí, jak
 * ho vede ImGui, srovná ui_viewports_sync_order()) a při otevření se
 * postaví na střed hostitele, celý do pracovní plochy jeho monitoru; dál
 * ho uživatel smí přesunout. Zanikne-li okno systému hostitele za
 * otevřeného dialogu, dostane dialog výchozího rodiče. Bez hostitele
 * polohu ani rodiče neurčuje (střed hlavního okna při prvním použití
 * jako dřív).
 *
 * @param key Klíč dialogu z OpenDialog().
 * @return Návratová hodnota Display(): true = uživatel dialog uzavřel
 *         (OK nebo Cancel), volající si přečte IsOk() a zavolá Close().
 * @pre UI vlákno, uvnitř snímku ImGui, mimo okna; volá se každý snímek
 *      (i se zavřeným dialogem: tím se záznam hostitele ruší).
 * @note Záznam hostitele je jeden pro celý program (jeden globální dialog).
 */
bool ui_file_dialog_display_hosted(const char *key);

/**
 * @brief Funkce globálních zkratek emulátoru (aplikace registruje imgui_global_shortcuts()).
 *
 * Volá se uvnitř snímku ImGui z okna, které má fokus; sama si testuje
 * klávesy (ImGui::IsKeyPressed()) a vykoná zkratky.
 */
typedef void (*ui_global_shortcuts_fn)(void);

/**
 * @brief Zaregistruje globální zkratky emulátoru pro rám okna nástroje.
 *
 * Od registrace ui_window_end() vykoná zkratky i v okně nástroje, které
 * má fokus (podmínky viz ui_window_end()). Rám okna je součástí uikit,
 * který o emulátoru nic neví, proto zkratky dodává aplikace (hlavní okno,
 * main_window.cpp) a testy.
 *
 * @param fn Funkce zkratek; NULL = v oknech nástrojů se zkratky nevolají.
 * @pre UI vlákno.
 * @post ui_window_global_shortcuts_run() volá @p fn.
 */
void ui_window_set_global_shortcuts(ui_global_shortcuts_fn fn);

/**
 * @brief Vykoná globální zkratky nejvýš jednou za snímek.
 *
 * Jediné místo, kterým se zkratky volají: hlavní okno (při svém fokusu),
 * okno debuggeru (při svém fokusu) a rám okna nástroje (ui_window_end()).
 * Fokus má jen jedno okno, ale okno nástroje otevřené zkratkou z hlavního
 * okna dostane fokus ve stejném snímku: bez této pojistky by tentýž stisk
 * (Alt+S) okno otevřel a hned zase zavřel.
 *
 * @return true = zkratky v tomto volání proběhly; false = v tomto snímku
 *         už proběhly, nebo žádné nejsou zaregistrované.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
bool ui_window_global_shortcuts_run(void);

/**
 * @brief Zamkne klávesu do konce snímku: další dotazy ImGui::IsKeyPressed() na ni vrátí false.
 *
 * Pro okno, které vyřídilo vlastní zkratku se stejnou kombinací, jakou má
 * některá globální zkratka (Events: Alt+P, Breakpoints: Alt+B): globální
 * zkratky v ui_window_end() ji pak už nevykonají znovu. Zámek platí jen
 * pro tento snímek (ImGuiInputFlags_LockThisFrame).
 *
 * @param key Klávesa (ImGuiKey); jen pojmenovaná klávesa, ne modifikátor.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void ui_window_key_consume(int key);

/**
 * @brief Srovná pořadí oken systému, jak ho vede ImGui, se skutečností: podřízené okno leží nad svým rodičem.
 *
 * Backend SDL3 dělá z rodiče viewportu (ImGuiViewport::ParentViewportId)
 * rodiče okna systému (SDL_SetWindowParent()) a systém drží podřízené okno
 * vždy nad rodičem. ImGui si pořadí oken systému vede jen razítkem
 * poslední aktivace (ImGuiViewportP::LastFocusedStampCount) a podle něj
 * hledá viewport pod myší (imgui.cpp
 * FindHoveredViewportFromPlatformWindowStack()), kdykoli mu ho backend
 * nehlásí. Backend SDL3 ho hlásí (ImGuiBackendFlags_HasMouseHoveredViewport)
 * od ImGui 1.92.7 s ovladači videa windows a x11 (seznam
 * MouseCanUseGlobalState v imgui_impl_sdl3.cpp, mimo macOS), a to ne během
 * tahu s payloadem drag and drop; do 1.92.6 ho nehlásil nikdy (upstream
 * #9284). Hledání podle razítek tak platí při tahu s payloadem, pro viewport
 * s ImGuiViewportFlags_NoInputs a s ostatními ovladači. Podřízené okno
 * ukázané bez aktivace (modál nebo popup, který se nevešel do okna
 * hostitele: ImGuiViewportFlags_NoFocusOnAppearing) razítko při vzniku
 * dostane, ale jakmile systém potom aktivuje rodiče (okno nástroje se právě
 * otevřelo, návrat z jiné aplikace, zavřená nabídka), má rodič razítko
 * novější. V ploše rodiče pak ImGui při hledání podle razítek pokládá za
 * viewport pod myší rodiče, okno modálu přestane být oknem pod myší
 * a nereaguje v něm zvýraznění ani bubliny, dokud ho uživatel kliknutím
 * neaktivuje (S16: bubliny zakázaných tlačítek v Analyze recording,
 * s ImGui 1.92.6).
 *
 * Funkce dá každému viewportu se starším razítkem, než má jeho rodič,
 * razítko nové (od nejníže ležícího, pořadí sourozenců se zachová;
 * opakuje, dokud je co srovnat, takže platí i pro vnuky). Viewport bez
 * rodiče nebo s rodičem, který neexistuje, nechává.
 *
 * Nedělá nic bez oken systému (ImGuiConfigFlags_ViewportsEnable), bez
 * backendu, který vztah rodiče předává systému
 * (ImGuiBackendFlags_HasParentViewport), a na macOS (backend SDL3 tam
 * rodiče okna systému nenastavuje).
 *
 * @pre UI vlákno, aktuální kontext ImGui, mimo snímek (před ImGui::NewFrame(),
 *      který viewport pod myší určuje). Bez kontextu nedělá nic.
 * @post Žádný viewport nemá razítko aktivace starší než jeho rodič.
 * @note Vedlejší účinek: mění ImGuiViewportP::LastFocusedStampCount
 *       a ImGuiContext::ViewportFocusedStampCount. Razítko po aktivaci
 *       rodiče srovná až volání v dalším snímku (zpoždění jeden snímek).
 */
void ui_viewports_sync_order(void);

/**
 * @brief Nově vzniklé okno systému okna nástroje, které má fokus ImGui, se ukáže s aktivací.
 *
 * Okno, které při prvním Begin() leží počátkem v hlavním okně a nevejde
 * se do něj (okno nástroje otevřené poprvé, bez uložené polohy
 * a velikosti), dostane vlastní viewport až dodatečně a ImGui mu dá
 * ImGuiViewportFlags_NoFocusOnAppearing (imgui.cpp, Begin(): "Late create
 * viewport"); příznak pak viewportu zůstane. Backend takové okno systému
 * ukáže bez aktivace. Okno se stejnou polohou uloženou v nastavení ImGui
 * tento příznak nedostane a aktivuje se. Bez aktivace zůstane aktivním
 * oknem systému to, ze kterého uživatel okno otevřel. Je-li to nabídka ve
 * vlastním okně systému (podnabídka, která se nevešla do hlavního okna;
 * kliknutí na položku ji aktivuje, backend SDL3 příznak
 * ImGuiViewportFlags_NoFocusOnClick neobsluhuje), zanikne hned po kliknutí
 * a systém při zániku aktivního podřízeného okna aktivuje a zvedne jeho
 * vlastníka, hlavní okno emulátoru: nové okno nástroje se ukáže a vzápětí
 * je pod hlavním oknem (S18).
 *
 * Funkce příznak smaže viewportu, jehož okno systému ještě nevzniklo
 * a jehož okno ImGui je běžné okno s fokusem ImGui (fokus navigace má
 * ono nebo jeho potomek). Nechává: popupy, modály, nabídky, bubliny
 * a vnořená okna (drží se nad rodičem vztahem oken systému, S16), okna
 * s ImGuiWindowFlags_NoFocusOnAppearing (hlášky), okna bez fokusu ImGui
 * (okno, které jen narostlo přes hranu hlavního okna, nesmí brát fokus
 * systému), okno právě tažené myší a stav se stisknutým tlačítkem myši
 * (aktivace jiného okna systému uprostřed tahu), a první snímky po startu
 * (ImGui v nich fokus novým oknům systému nedává).
 *
 * Nedělá nic bez oken systému (ImGuiConfigFlags_ViewportsEnable).
 *
 * @pre UI vlákno, aktuální kontext ImGui, uvnitř snímku po vykreslení všech
 *      oken a před ImGui::Render() (okno systému vzniká v
 *      ImGui::UpdatePlatformWindows() za ním). Bez kontextu nedělá nic.
 * @post Viewport nového okna nástroje s fokusem ImGui nemá
 *       ImGuiViewportFlags_NoFocusOnAppearing; backend jeho okno systému
 *       ukáže s aktivací.
 * @note Vedlejší účinek: mění ImGuiViewport::Flags. Okno systému, které už
 *       existuje, se neaktivuje ani nezvedá.
 */
void ui_viewports_activate_new(void);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
#include "libs/imgui/imgui.h"

/**
 * @brief Pracovní plocha monitoru, na kterém okno leží (strop velikosti okna rámu).
 *
 * Stejné pravidlo jako strop ui_window_begin(): monitor viewportu okna;
 * u okna, které ještě neexistuje nebo nemá viewport, monitor hlavního
 * okna. Bez údajů o monitorech (testy, běh bez platformní vrstvy) vrací
 * ImGui náhradní monitor o velikosti hlavního viewportu; nulovou velikost
 * nahradí pracovní plocha hlavního viewportu.
 *
 * @param name Jméno okna pro ImGui (stačí část od "###"); NULL = hlavní okno.
 * @return Velikost pracovní plochy v px.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
ImVec2 ui_window_work_area(const char *name);
#endif

/** @brief Výchozí šířka souborového dialogu bez uložené velikosti (logické px, jako hlavní výběr souboru). */
#define UI_FILE_DIALOG_W 686.0f
/** @brief Výchozí výška souborového dialogu bez uložené velikosti (logické px). */
#define UI_FILE_DIALOG_H 439.0f
/** @brief Nejmenší šířka souborového dialogu (logické px). */
#define UI_FILE_DIALOG_MIN_W 457.0f
/** @brief Nejmenší výška souborového dialogu (logické px). */
#define UI_FILE_DIALOG_MIN_H 286.0f

/** @brief Odhad šířky okna bez výchozí velikosti pro první umístění (logické px). */
#define UI_WINDOW_PLACE_HINT_W 286.0f
/** @brief Odhad výšky okna bez výchozí velikosti pro první umístění (logické px). */
#define UI_WINDOW_PLACE_HINT_H 229.0f

#endif /* UI_WINDOW_H */
