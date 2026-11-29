/*
 * dbg_disassembled.h — Sekce Disassembled hlavního okna debuggeru
 *
 * Nejdůležitější sekce debuggeru zobrazující disassemblovaný kód.
 * Skládá se ze tří částí:
 *
 * 1. HORNÍ TABULKA (HISTORIE)
 *    Ring buffer posledních vykonaných instrukcí. Pouze pro čtení.
 *    Po refreshi se automaticky scrolluje na nejnovější záznam.
 *
 * 2. DOLNÍ TABULKA (DISASSEMBLY)
 *    Disassemblovaná paměť od adresy focusu. Interaktivní:
 *    - Jednořádkový selektor (vždy 1 řádek aktivní = focus)
 *    - Navigace klávesnicí (UP/DOWN/PgUp/PgDown)
 *    - Context menu (Set as Breakpoint, Set as PC, Focus To..., etc.)
 *    - Double click / Enter → Inline Assembler
 *
 * 3. ŠOUPÁTKO (SLIDER)
 *    Adresní šoupátko ##dbg_addr_slider (0x0000 nahoře až 0xFFFF dole)
 *    přímo řídí adresu focusu; mění obsah dolní tabulky. Při držení za
 *    běhu emulace obchází Follow PC.
 *
 * Nad tabulkami je hlavička (nástrojová lišta: pole adresy, Follow PC,
 * T-states). Mezi horní a dolní tabulkou je táhlo, kterým uživatel
 * nastavuje počet viditelných řádků historie.
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

#include <stdint.h>
#include <stdbool.h>

#ifndef DBG_DISASSEMBLED_H
#define DBG_DISASSEMBLED_H

/**
 * @brief Opaque handle na instanci sekce Disassembled.
 *
 * Definice je v dbg_disassembled.cpp - volající nesahá přímo na fieldy.
 * Existuje globální singleton "main" instance, kterou používá hlavní
 * okno debuggeru. Sekundární okna (plán č. 7) si vytvoří vlastní
 * instance přes dbg_disasm_view_create().
 */
typedef struct DisassembledView DisassembledView;

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Vytvoří novou instanci sekce Disassembled.
 *
 * Alokuje strukturu DisassembledView, vynuluje cache a nastaví výchozí
 * hodnoty stavu. Hlavní singleton instance ("main") sdílí UI stav s
 * g_dbg_ui (focus_addr, selected_row, ...) - sekundární instance (okna
 * Disassembly #2 až #5) mají vlastní lokální stav.
 *
 * @param enable_history    true = renderovat horní tabulku historie + splitter
 * @param window_id         stabilní ID instance ("main", "2", ..., "5"),
 *                          držený řetězec musí žít po celou dobu existence
 *                          instance (statický string je OK)
 * @return                  ukazatel na novou instanci, NULL při chybě alokace
 *
 * @note Auto-follow PC řídí per-instance dynamic flag follow_pc (default
 *       ON pro "main", OFF pro sekundární). Uživatel ho přepíná v hlavičce
 *       view. Hlavní instance používá shim dbg_disassembled_render(), který
 *       získá lazy-vytvořený singleton "main".
 */
DisassembledView *dbg_disasm_view_create(bool enable_history,
                                         const char *window_id);

/**
 * @brief Uvolní instanci a vynuluje její buffery.
 *
 * @param self ukazatel na instanci, smí být NULL (no-op)
 */
void dbg_disasm_view_destroy(DisassembledView *self);

/**
 * @brief Vykreslí instanci sekce Disassembled do aktuálního ImGui kontejneru.
 *
 * @param self           instance (nesmí být NULL)
 * @param section_height dostupná výška sekce v pixelech
 *
 * @pre Volat pouze z UI vlákna mezi začátkem a koncem framu ImGui.
 */
void dbg_disasm_view_render(DisassembledView *self, float section_height);

/**
 * @brief Spočítá doporučenou výchozí šířku okna obsahujícího výpis.
 *
 * Největší z šířek:
 *   - hlavičky (pole adresy na 16 číslic a dva ikonové přepínače),
 *   - tabulky výpisu písmem výpisu (sloupce, okraj a rámeček plochy výpisu,
 *     mezera, adresní šoupátko),
 * plus okraj okna z obou stran, a 361 logických px (šířka oken před
 * hlavičkou s textovými přepínači). Nezávisí na jazyce (S12 Z3).
 *
 * Hodnota slouží výchozí velikosti okna při prvním otevření (bez záznamu
 * v souboru rozvržení).
 *
 * @param include_table_extras true = počítat i se sloupcem T-states
 * @return doporučená šířka v px (při platném měřítku UI)
 * @pre Volat pouze z UI vlákna mezi NewFrame a EndFrame ImGui; platí základní písmo UI.
 */
float dbg_disasm_view_compute_default_width(bool include_table_extras);

/**
 * @brief Nejmenší šířka okna, ve které se vejde celá hlavička výpisu (pole adresy na 16 číslic a ikonové přepínače; nezávisí na jazyce).
 * @return šířka v px (při platném měřítku UI)
 * @pre Jako dbg_disasm_view_compute_default_width().
 */
float dbg_disasm_view_compute_min_width(void);

/**
 * @brief Zjistí, zda zadaná adresa leží v některém aktuálně rendrovaném
 *        řádku dolní tabulky (= viditelné instrukci včetně mid-instruction
 *        pozice pro vícebajtové opcody).
 *
 * Cache se aktualizuje při každém renderu - vrací stav z posledního
 * dokončeného framu.
 *
 * @param self instance (nesmí být NULL)
 * @param addr cílová adresa
 * @return     true pokud addr leží uvnitř některého řádku
 */
bool dbg_disasm_view_is_addr_visible(const DisassembledView *self,
                                     uint16_t addr);

/**
 * @brief Vrátí pointer na hlavní DisassembledView instanci (= "main"
 *        v hlavním Debugger okně), nebo NULL pokud ještě nebyla
 *        vytvořena (= debugger_window se ještě neotevřel ani jednou).
 *
 * Lifetime: instance je file-static singleton, žije po celou session.
 * Caller pointer nesmí free.
 *
 * Použití: integrace z jiných UI modulů (= Bookmarks, sekundární okna)
 * které potřebují focus na main view bez závislosti na file-static
 * implementačním detailu.
 *
 * @return pointer na main view nebo NULL
 */
DisassembledView *dbg_disasm_view_get_main(void);

/**
 * @brief Nastaví focus_addr instance.
 *
 * Slouží zejména pro restore stavu po startu (load z config). Resetuje
 * selected_row na 0 a vyžádá refresh disassembly cache. Pro hlavní
 * instanci ("main") zapisuje do g_dbg_ui.focus_addr (= viditelné i
 * konzumentům čtoucím g_dbg_ui přímo).
 *
 * @param self instance (nesmí být NULL)
 * @param addr nová adresa focusu
 */
void dbg_disasm_view_set_focus_addr(DisassembledView *self, uint16_t addr);

/**
 * @brief Vrací aktuální focus_addr instance.
 *
 * Slouží zejména pro save stavu (export do config). Pro hlavní instanci
 * vrací g_dbg_ui.focus_addr.
 *
 * @param self instance (nesmí být NULL)
 * @return     adresa focusu
 */
uint16_t dbg_disasm_view_get_focus_addr(const DisassembledView *self);

/**
 * @brief Vrací adresu instrukce na vybraném řádku instance (cíl Run to Cursor, F4).
 *
 * Hodnota se obnovuje při každém vykreslení instance; před prvním
 * vykreslením je 0x0000. Pro hlavní instanci je totožná s
 * g_dbg_ui.selected_addr.
 *
 * @param self instance; NULL = 0
 * @return adresa vybraného řádku
 */
uint16_t dbg_disasm_view_get_selected_addr(const DisassembledView *self);

/**
 * @brief Aplikuje uživatelské focus na danou adresu v této instanci.
 *
 * Vysokoúrovňová varianta @ref dbg_disasm_view_set_focus_addr určená
 * pro user-iniciované akce (= context menu, Focus to dialog, bookmarks,
 * další UI cesty kde uživatel explicitně skočil na adresu).
 *
 * Provádí navíc oproti low-level setteru:
 *   - Auto-disable @c follow_pc pokud je zapnutý a emulátor NENÍ v pauze.
 *     Bez toho by Follow PC v dalším framu okamžitě přepsal focus_addr
 *     zpět na PC a uživatelovo focus by zmizelo. Pokud je emulátor
 *     v pauze, follow_pc se zachovává (= nemá bezprostřední side effect
 *     a uživatel ho explicitně OFF nechtěl).
 *   - Set focus_addr a selected_row=0
 *   - dbg_refresh_request() (= force cache rebuild v dalším framu)
 *
 * Pro low-level set bez auto-disable (= interní animation tick, slider
 * drag, klávesová navigace) použij @ref dbg_disasm_view_set_focus_addr.
 *
 * @param self instance (smí být NULL = no-op)
 * @param addr cílová adresa
 */
void dbg_disasm_view_focus_to(DisassembledView *self, uint16_t addr);

struct st_DBG_FOCUS_SYNC;

/**
 * @brief Srovná výpis instance se stavem CPU na začátku snímku okna (společná cesta okna Debugger a oken #2 až #5).
 *
 * O krocích rozhoduje dbg_focus_sync_frame() (pravidla a jejich pořadí viz
 * dbg_focus_sync.h): první otevření, přechod z běhu do pauzy, reset, změna
 * PC v pauze (krokování F7 / F8, doběh Run to Cursor; když PC není mezi
 * zobrazenými řádky této instance, výpis jde na PC, jinak jen obnova dat)
 * a čekající žádost o skok. Funkce kroky provede:
 *  - posun na PC: adresa fokusu = PC, výběr na prvním řádku, záznamy PgDn
 *    zneplatněné; s @p follow_only jen se zapnutým Follow PC v pauze (za
 *    běhu výpis s Follow PC sleduje PC sám, bez Follow PC výpis stojí);
 *  - žádost o skok: dbg_disasm_view_focus_to();
 *  - obnova dat: dbg_refresh_request().
 *
 * Dřív srovnávalo jen okno Debugger hlavní výpis; okna #2 až #5 po kroku
 * v pauze výpis nesrovnala a PC z výpisu zmizelo i se zapnutým Follow PC
 * (S8 Z2).
 *
 * @param self        instance; NULL = nic (stav @p sync se neaktualizuje)
 * @param sync        stav srovnávání okna (jeden na okno, žije s ním); NULL = nic
 * @param first_open  true = okno se v tomto snímku otevírá poprvé (výpis na PC)
 * @param follow_only true = posun na PC jen se zapnutým Follow PC (okna #2 až
 *                    #5); false = vždy (okno Debugger, dosavadní chování)
 * @pre UI vlákno, jednou za snímek, ve kterém se okno kreslí, před kreslením výpisu.
 * @post @p sync nese hodnoty tohoto snímku (dbg_focus_sync_frame()).
 */
void dbg_disasm_view_cpu_sync(DisassembledView *self, struct st_DBG_FOCUS_SYNC *sync, bool first_open, bool follow_only);

/**
 * @brief Zajistí otevření cílové disasm instance + focus na adresu.
 *
 * Vysokoúrovňový helper pro "Show in Disassembly #N" menu položky a
 * bookmarks. Sjednocuje "ensure window open" + "focus + auto-disable
 * follow_pc" do jednoho volání nezávisle na cílovém slotu.
 *
 * Mapování slotů:
 *   - @c slot_idx == 0 = main DisassembledView (= disasm v hlavním
 *     debug okně). Pokud je hlavní debug okno zavřené, otevře ho přes
 *     @c debugger_show_main_window_request. Následně @ref dbg_disasm_view_focus_to
 *     na main instanci (pokud už existuje).
 *   - @c slot_idx 1..4 = sekundární okna Disassembly #2..#5. Deleguje
 *     na @c dbg_extra_disasm_show_window(slot_idx + 1, addr), který
 *     interně řeší ensure-open, persisted_focus pro lazy create
 *     i auto-disable follow_pc na běžící instanci.
 *
 * Mimo rozsah 0..4 = no-op.
 *
 * @param slot_idx 0 = main, 1..4 = extra
 * @param addr     cílová adresa
 */
void dbg_disasm_show_in_slot(int slot_idx, uint16_t addr);

/**
 * @brief Nastaví per-instance flag follow_pc.
 *
 * Pokud true, instance auto-jumps na PC při běhu emulace (= auto-follow).
 * Platí pro všechny instance (hlavní i sekundární) - každá má vlastní
 * follow_pc flag. Default: ON pro "main", OFF pro sekundární okna.
 *
 * @param self    instance (nesmí být NULL)
 * @param enable  nová hodnota flagu
 */
void dbg_disasm_view_set_follow_pc(DisassembledView *self, bool enable);

/**
 * @brief Vrátí aktuální hodnotu per-instance flagu follow_pc.
 *
 * @param self instance (nesmí být NULL)
 * @return     true pokud auto-follow PC povoleno
 */
bool dbg_disasm_view_get_follow_pc(const DisassembledView *self);

/**
 * @brief Nastaví per-instance flag show_tstates.
 *
 * Pokud true, render přidá 5. sloupec T-states do dolní disasm tabulky.
 * Default OFF; uživatel přepíná z hlavičky disasm view.
 *
 * @param self    instance (nesmí být NULL)
 * @param enable  nová hodnota flagu
 */
void dbg_disasm_view_set_show_tstates(DisassembledView *self, bool enable);

/**
 * @brief Vrátí aktuální hodnotu per-instance flagu show_tstates.
 *
 * @param self instance (nesmí být NULL)
 * @return     true pokud T-states sloupec povolen
 */
bool dbg_disasm_view_get_show_tstates(const DisassembledView *self);

/* ---------------------------------------------------------------------------
 * Backward-compat C-API - tenké obaly nad singleton hlavní instancí.
 *
 * Hlavní okno debuggeru (debugger_window.cpp) volá tyto funkce přímo,
 * bez explicitní instance. Singleton "main" se vytvoří lazy při první
 * kompletní cestě dbg_disassembled_render().
 * ------------------------------------------------------------------------- */

/**
 * @brief Vykreslí hlavní singleton instanci sekce Disassembled.
 *
 * Lazy-inicializuje singleton při prvním volání. Volá se z debugger_window.cpp
 * uvnitř středové části okna.
 *
 * @param section_height dostupná výška sekce v pixelech
 */
void dbg_disassembled_render(float section_height);

/**
 * @brief Srovná hlavní výpis okna Debugger se stavem CPU (dbg_disasm_view_cpu_sync() s follow_only = false).
 *
 * Hlavní instanci založí (a přenese do ní uložené hodnoty), když ještě
 * neexistuje: při prvním otevření okna se srovnání provede před prvním
 * dbg_disassembled_render() v témže snímku.
 *
 * @param sync       stav srovnávání okna Debugger (i se žádostmi o skok); NULL = nic
 * @param first_open true = stav UI debuggeru se v tomto snímku teprve inicializuje
 * @pre UI vlákno, jednou za vykreslený snímek okna Debugger, před dbg_disassembled_render().
 * @post Viz dbg_disasm_view_cpu_sync(); při selhání alokace instance se nic nestane.
 */
void dbg_disassembled_cpu_sync(struct st_DBG_FOCUS_SYNC *sync, bool first_open);

/**
 * @brief Registrace cfgmain klíčů pro persist hlavní disasm instance.
 *
 * Zaregistruje klíče @c disasm_main_follow_pc, @c disasm_main_show_tstates
 * a @c disasm_main_history_rows v zadaném cfgmain modulu (obvykle DEBUGGER)
 * s výchozími hodnotami:
 *   - follow_pc = 1 (hlavní okno sleduje PC; přepínač v hlavičce)
 *   - show_tstates = 0
 *   - history_rows = 3 (počet viditelných řádků historie, 1 až 32)
 *
 * Při loadu cfgmain z .ini se hodnoty uloží do interního static
 * úložiště modulu. Při lazy-create singleton hlavní instance v
 * @c dbg_disassembled_render se pak aplikují přes setters DisassembledView.
 * V každém framu se naopak aktuální hodnoty čtou z instance zpět do
 * static úložiště - shutdown save zapíše aktuální stav.
 *
 * Volá ui_debugger_cfg_init() (debugger_cfg.cpp) na vlákně UI při startu,
 * nad modulem DEBUGGER otevřeným pro vlastníka CFGOWNER_UI; prvky tak
 * dostanou vlastníka UI a jejich háčky volá jen hlavní vlákno.
 *
 * @param cmod Modul konfigurace (ukazatel na st_CFGMODULE, sekce DEBUGGER); NULL = nic.
 * @pre Vlákno UI, před prvním kreslením hlavního okna Disassembly (hodnoty
 *      se do instance přenesou jednou, při jejím prvním použití).
 */
void dbg_disassembled_register_cfg(void *cmod);

/**
 * @brief [test] Příští kreslení hlavní instance znovu přenese hodnoty z konfigurace.
 *
 * Hodnoty Follow PC, T-states a počet řádků historie se do hlavní instance
 * přenášejí jednou za běh programu; test tím napodobí nový start.
 *
 * @pre Vlákno UI (v testu jediné vlákno).
 */
void dbg_disassembled_test_reapply_persisted(void);

/**
 * @brief Per-frame inicializace sdíleného UI stavu debuggeru pro disasm sekce.
 *
 * Zajistí, že před prvním renderem libovolné disasm view (hlavní okno
 * nebo sekundární #2-5) v aktuálním ImGui framu je provedeno:
 *   - jednorázová inicializace `g_dbg_ui` (debugger_ui_state_init),
 *   - jeden běh refresh kontroleru (dbg_refresh_tick), který nastaví
 *     `g_dbg_ui.refresh.should_refresh` pro celý frame.
 *
 * Funkce je idempotentní v rámci jednoho framu - opakované volání
 * v témže framu (detekce přes ImGui::GetFrameCount()) je no-op. To
 * umožňuje volat ji bezpodmínečně z více míst (debugger_window i
 * dbg_extra_disasm_render_all) bez duplicitního refreshe.
 *
 * Bez této funkce by sekundární disasm okno otevřené bez hlavního
 * okna debuggeru nikdy neviděl `should_refresh == true` (refresh tick
 * se historicky volal jen z imgui_debugger_window) a jeho cache by
 * zůstala nulová - tabulka by zobrazovala samé `0x00`.
 *
 * @pre Volat pouze z UI vlákna mezi začátkem a koncem ImGui framu.
 */
void dbg_disassembled_frame_init(void);

/**
 * @brief Test viditelnosti adresy na hlavní singleton instanci.
 *
 * Tenký obal nad dbg_disasm_view_is_addr_visible() pro hlavní instanci.
 * Pokud singleton ještě neexistuje (před prvním renderem), vrátí false.
 *
 * @param addr cílová adresa
 * @return     true pokud addr leží uvnitř některého rendrovaného řádku
 */
bool dbg_dasm_is_addr_visible(uint16_t addr);


/**
 * Lightweight reprezentace jedné disassemblované instrukce. Používá se
 * pro Code Preview v Edit Breakpoint panelu a obecně tam, kde caller
 * potřebuje on-demand disasm bez sdílené cache rendrované disasm tabulky.
 */
typedef struct {
    uint16_t addr;          /**< Adresa instrukce */
    int length;             /**< Délka v bajtech (1-4) */
    uint8_t bytes[4];       /**< Raw bajty (jen prvních length validních) */
    char mnemonic[64];      /**< Zformátovaná mnemonika (lowercase) */
} DbgDasmLine;

/**
 * Disassembluje jednu instrukci na adrese a zapíše do out. Čte paměť
 * přes debugger_dasm_read_cb (= bezpečná read cesta bez vedlejších
 * efektů). Vždy vrací true (chybové stavy nejsou - přečte cokoliv,
 * v nejhorším z80ex_dasm vrátí "??" pro neznámý opcode).
 *
 * Stateless - nepoužívá žádný stav instance DisassembledView.
 */
bool dbg_dasm_get_line(uint16_t addr, DbgDasmLine *out);

/**
 * @brief [test] Údaje instance z posledního vykresleného snímku (geometrie, písma, texty bublin).
 *
 * Plní je dbg_disasm_view_render() při každém snímku; testy bez okna
 * systému z nich čtou polohu prvků (kliknutí, tah šoupátka) a ověřují
 * rozměry. Obdélníky jsou (x0, y0, x1, y1) v souřadnicích obrazovky.
 *
 * Invarianty: hodnoty platí pro poslední snímek, ve kterém se instance
 * kreslila; obdélník prvku, který se nekreslil, je nulový.
 */
typedef struct {
    float text_font_size;     /**< Velikost písma okna, do kterého se výpis kreslí (px). */
    float list_font_size;     /**< Velikost písma řádků výpisu (px). */
    float hist_font_size;     /**< Velikost písma řádků historie (px); 0 = instance bez historie. */
    float hist_row_h;         /**< Výška řádku historie (px). */
    float hist_cut_top;       /**< O kolik px je horní viditelný řádek historie uříznutý shora (0 = celý). */
    float hist_cut_bottom;    /**< O kolik px je dolní viditelný řádek historie uříznutý zdola (0 = celý). */
    int   hist_rows_visible;  /**< Počet celých viditelných řádků historie. */
    float view_right;         /**< Pravý okraj obsahu okna, do kterého se výpis kreslí (px obrazovky). */
    float header_field[4];    /**< Pole Address or symbol. */
    float header_follow[4];   /**< Přepínač Follow PC. */
    float header_tstates[4];  /**< Přepínač T-states (poslední prvek hlavičky). */
    float slider[4];          /**< Adresní šoupátko ##dbg_addr_slider. */
    unsigned slider_track_col;/**< Barva drážky šoupátka (ImU32), se kterou se kreslilo. */
    unsigned slider_grab_col; /**< Barva jezdce šoupátka v klidu (ImU32), se kterou se kreslilo. */
    float list_row0[4];       /**< První řádek výpisu. */
    float list_row_h;         /**< Výška řádku výpisu (px). */
    char  bpt_tip_line[128];  /**< První řádek popisu breakpointu v naposledy kreslené bublině řádku. */
    char  bpt_menu_label[128];/**< Jméno breakpointu v naposledy kreslené podnabídce Quick action on... */
    float hist_mnem_last[4];  /**< Mnemonika posledního (nejnovějšího, viditelného) řádku historie; nulový bez historie. */
    int   hist_tip_kind;      /**< Bublina historie naposledy kreslená v posledním snímku: 0 žádná, 1 registry
                                   (mnemonika řádku), 2 obecná "History of already executed instructions",
                                   3 symbol (adresa řádku). */
} DbgDisasmViewTestInfo;

/**
 * @brief [test] Zkopíruje údaje instance z posledního snímku.
 * @param self Instance; NULL = výstup se vynuluje.
 * @param[out] out Výstup; nesmí být NULL.
 */
void dbg_disasm_view_test_info(const DisassembledView *self, DbgDisasmViewTestInfo *out);

#ifdef __cplusplus
}
#endif

#endif /* DBG_DISASSEMBLED_H */
