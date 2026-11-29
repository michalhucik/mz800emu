/**
 * @file membrowser_window.h
 * @brief Memory Browser - public API hlavního okna (V0 hex MVP).
 *
 * Nahrazuje "Memory Browser zatím neimplementováno" stub v
 * dbg_iconbar.cpp:288-294. Plná paleta regionů (Logical Z80, RAM,
 * ROM, CG-ROM, VRAM plane, MZ-700 char/attr, CG-RAM, PCG, Memext,
 * Ramdisk) přes dbgapi_regions_*. 8 encodings (Raw, Sharp EU/JP,
 * Display EU/JP, UTF-8 EU/JP, KOI8-CS). Editace + basic search.
 *
 * Multi-instance API (V3+): membrowser_view_create() s window_id.
 * V0 vytváří lazy singleton "main". Sekundární okna (Memory Browser
 * #2..#5) budou přidána V3 bez refaktoringu interní logiky - pattern
 * shodný s dbg_disassembled.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef MEMBROWSER_WINDOW_H
#define MEMBROWSER_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Opaque handle na instanci Memory Browser okna.
 *
 * Definice je v membrowser_window.cpp - volající nesahá na fieldy přímo.
 * V0: jediný singleton "main" lazy-vytvořený při prvním renderu.
 * V3+: API umožňuje 4 sekundární instance (#2..#5) s vlastním stavem.
 */
typedef struct MembrowserView MembrowserView;

/**
 * @brief Vytvoří novou instanci Memory Browser okna.
 *
 * Alokuje strukturu MembrowserView, vynuluje state, načte persisted
 * hodnoty (pro hlavní instanci "main") a registruje window_id pro
 * ImGui stable ID.
 *
 * @param window_id stabilní ID instance ("main", "2", ..., "5"),
 *                  držený řetězec musí žít po celou dobu existence
 *                  instance (statický string je OK).
 * @return Pointer na novou instanci, NULL při chybě alokace.
 */
MembrowserView *membrowser_view_create ( const char *window_id );

/**
 * @brief Uvolní instanci a před tím uloží state do persistu.
 *
 * Před smazáním oznámí zánik instance Char Inserteru
 * (membrowser_char_inserter_instance_closed()), který se od ní odpojí,
 * je-li jeho cílem.
 *
 * @param self Smí být NULL (no-op).
 * @post @p self je neplatný; Char Inserter na instanci neodkazuje.
 */
void membrowser_view_destroy ( MembrowserView *self );

/**
 * @brief Vykreslí instanci do aktuálního ImGui frame.
 *
 * Volá se per frame pokud okno má být viditelné. Po zavření krížkem
 * ImGui vynuluje *p_open na false.
 *
 * @param self  Instance (nesmí být NULL).
 * @param p_open Pointer na bool řídící viditelnost.
 *
 * @pre Volat pouze z UI vlákna mezi NewFrame a EndFrame.
 */
void membrowser_view_render ( MembrowserView *self, bool *p_open );

/* ---------------------------------------------------------------------------
 * Backward-compat C-API - tenké obaly nad singleton hlavní instancí + V3
 * multi-view API pro sekundární okna.
 *
 * main_window.cpp volá render hlavního okna přes membrowser_window_render()
 * a 4 sekundární okna přes @ref membrowser_window_render_all_secondary.
 * ------------------------------------------------------------------------- */

/**
 * @brief Render hlavního singleton Memory Browser okna (instance "main").
 *
 * Lazy-inicializuje singleton při prvním volání. Volá se z main_window.cpp
 * pokud g_gui->showMemoryBrowserWindow == true.
 *
 * @param p_open Pointer na bool řídící viditelnost
 *               (typicky &g_gui->showMemoryBrowserWindow).
 */
void membrowser_window_render ( bool *p_open );

/**
 * @brief V3 multi-view: render všech otevřených sekundárních oken (#2..#5).
 *
 * Iteruje @c g_gui->showMemoryBrowserWindowExtra[0..3]. Pro otevřené okno
 * lazy-vytvoří instanci, pro zavřené ji uvolní. Volá se z main_window.cpp
 * vždy (per-frame), funkce sama přeskočí zavřené sloty.
 *
 * @pre Volat pouze z UI vlákna mezi NewFrame a EndFrame.
 */
void membrowser_window_render_all_secondary ( void );

/**
 * @brief Toggle viditelnosti hlavního Memory Browser okna.
 *
 * Přepne g_gui->showMemoryBrowserWindow. Volá se z menu / shortcut Alt+E.
 */
void membrowser_window_show_hide ( void );

/**
 * @brief Registrace persist klíčů pro VŠECHNY instance Memory Browser oken
 *        a legacy fallback sekci.
 *
 * Volá se z debugger.c po vytvoření CFGMOD modulů. Interně registruje:
 *   - [MEMBROWSER_WINDOW_MAIN] -> slot 0 (main),
 *   - [MEMBROWSER_WINDOW_2..5] -> sloty 1..4 (sekundární okna),
 *   - [MEMBROWSER_WINDOW] (legacy) -> scratch slot - pokud sekce MAIN
 *     chybí v INI, hodnoty se zkopírují do MAIN slotu (jednorázová
 *     migrace; po prvním save bude zapsána MAIN a legacy už se neaplikuje),
 *   - [MEMORY_DIFF_WINDOW] -> okno Memory Diff (membrowser_diff_window_register_persistence()).
 *
 * Sekce se zaregistrují pomocí cfgroot_register_new_module - volajícímu
 * pošleme přes parametr ukazatel na funkci @ref membrowser_cfg_register_cb
 * nebo si modul najdeme sami; ve V3 použijeme přístup, kde si modul
 * registrujeme uvnitř (volajícímu stačí předat @c cfgroot pointer).
 *
 * @param cfgroot Ukazatel na CFGROOT (= g_cfgmain).
 */
void membrowser_window_register_persistence_all ( void *cfgroot );

/**
 * @brief DEPRECATED: zachovaná signatura pro zpětnou kompatibilitu.
 *
 * Předpokládá, že @p cmod je CFGMOD pro sekci @c [MEMBROWSER_WINDOW_MAIN]
 * a registruje persist klíče slotu 0 (main). Pro V3 multi-view použij
 * @ref membrowser_window_register_persistence_all místo toho - registruje
 * všechny sloty + legacy fallback. Tato funkce nadále existuje pro
 * případnou zpětnou kompatibilitu, ale nedoporučuje se její nové
 * použití (registruje jen MAIN slot, sekundární okna nemají persist).
 *
 * @param cmod CFGMOD pointer.
 */
void membrowser_window_register_persistence ( void *cmod );

/**
 * @brief Char Inserter API: vrátí cursor adresu + writable + encoding +
 *        region název zdrojové MB instance.
 *
 * Voláno per frame z @c membrowser_char_inserter_render() pro status řádek
 * "Target: MB #N @ 0xNNNN (Region: %s)". Pokud instance neexistuje (slot
 * nenaplněný, okno zavřené) nebo nemá platný region, vrátí false a
 * out-parametry zůstanou nezměněné.
 *
 * @param instance_idx           0..MB_INSTANCE_COUNT-1 (0 = main, 1..4 = #2..#5).
 * @param[out] cursor_addr_out   Aktuální cursor adresa instance.
 * @param[out] writable_out      true pokud region je R/W A edit_enabled.
 * @param[out] encoding_id_out   en_MEMBROWSER_ENCODING aktivní instance.
 * @param[out] region_name_buf   Buffer pro UTF-8 název regionu (nebo NULL).
 * @param      region_name_buf_sz Velikost @p region_name_buf (alespoň 64).
 * @return true pokud instance má platný region (out-parametry vyplněny).
 */
bool membrowser_window_get_cursor_info ( int instance_idx,
                                          uint32_t *cursor_addr_out,
                                          bool *writable_out,
                                          int *encoding_id_out,
                                          char *region_name_buf,
                                          unsigned long region_name_buf_sz );

/**
 * @brief Char Inserter API: zapíše jeden byte na cursor pos zdrojové MB
 *        instance + posune cursor + push undo + edited mark.
 *
 * Stejná write cesta jako hexview ASCII typing - reuse undo/edited stack.
 * Bezpečné volat jen z UI vlákna. Backend si vytvoří interně přes
 * @c membrowser_io_make_emu_backend.
 *
 * @param instance_idx 0..MB_INSTANCE_COUNT-1.
 * @param byte         Byte k zapsání.
 * @return true při úspěchu; false pokud: instance nenaplněná, region_id<0,
 *         RO region, edit_enabled=false, write_bytes selhání, cursor mimo
 *         region size, nebo paměť bajt nepřijala (ROM v regionu Logical Z80,
 *         zjištěno zpětným čtením; pak hláška ve stavovém řádku instance,
 *         bez undo a bez posunu kurzoru).
 */
bool membrowser_window_write_byte_at_cursor ( int instance_idx, uint8_t byte );

/**
 * @brief Aplikuje persistované / CLI overridy na @c g_gui flagy.
 *
 * Volá se ze @c sdlapp_imgui_video.cpp po vytvoření @c g_gui
 * (= analog @c event_viewer_window_apply_persisted). V0-leftovers F4
 * implementace propaguje CLI flag @c --memory-browser:
 * pokud přítomen, vynutí @c g_gui->showMemoryBrowserWindow = true.
 *
 * Per design persistence neukládá show/hide stav oken (existuje jako
 * standalone ImGui window state v imgui.ini). CLI override je tedy
 * primární cesta jak hlavní okno automaticky otevřít při startu.
 */
void membrowser_window_apply_persisted ( void );

/**
 * @brief Otevře hlavní Memory Browser na bajtu regionu.
 *
 * Přepne hlavní instanci na region (kind, sub_id), nastaví kurzor na
 * @p offset (hex view ho posune do viditelné části) a okno otevře
 * a zaostří. Instance se případně vytvoří. Region se dohledá při příštím
 * vykreslení; když v sestavě není, okno spadne na Logical jako při
 * odpojení periferie.
 *
 * @param region_kind en_REGION_KIND (dbgapi_regions.h).
 * @param sub_id      sub_id regionu.
 * @param offset      Offset v regionu.
 * @pre Volat z UI vlákna.
 * @post g_gui->showMemoryBrowserWindow == true; volba se uloží do persistu
 *       instance jako běžná změna regionu.
 */
void membrowser_window_show_at ( int region_kind, int sub_id, uint32_t offset );

/** @brief Výchozí šířka okna Memory Browser (všech pěti instancí) v logických px: hex pohled 16 bajtů na řádek se
 *  sloupcem ASCII a posuvníkem a malá rezerva (krok S19; dřív 1080 kvůli plné liště a oběma panelům). Je-li změřené
 *  minimum okna větší (jiný jazyk, region s komby bank, otevřený panel Regions nebo Layers, panel hledání), okno se
 *  na ně samo rozšíří. */
#define MB_WIN_W 640.0f
/** @brief Výchozí výška okna Memory Browser v logických px. */
#define MB_WIN_H 620.0f
/** @brief Nejmenší šířka okna Memory Browser v logických px, dokud ji okno nezměří samo (první snímky instance).
 *
 *  Skutečné minimum počítá okno každý snímek z řádku výpisu s otevřenými panely, lišty nástrojů, řádku nabídky a panelu hledání (viz
 *  view_update_min_width() v membrowser_window.cpp). Hodnota odpovídá měření anglicky při měřítku 1,0: řádek
 *  výpisu 609 px a okraje okna 2 x 8 px. */
#define MB_WIN_MIN_W 625.0f
/** @brief Nejmenší výška okna Memory Browser v logických px. */
#define MB_WIN_MIN_H 360.0f

struct st_MEMBROWSER_STATE;

/**
 * @brief [test] Stav instance Memory Browseru pro testy bez okna systému a pro prohlídku oken.
 *
 * @param instance_idx Index instance 0..MB_INSTANCE_COUNT-1.
 * @return Stav instance (smí se měnit, platí do zániku instance), nebo NULL, když instance neexistuje.
 * @pre Jen UI vlákno.
 */
struct st_MEMBROWSER_STATE *membrowser_window_test_state ( int instance_idx );

/**
 * @brief [test] Počet řádků tabulky výsledků hledání nakreslených v posledním kreslení tabulky.
 *
 * Tabulka kreslí jen viditelné řádky (ImGuiListClipper); test tím ověřuje ořez.
 *
 * @return Počet řádků.
 */
int membrowser_window_test_result_rows ( void );

/**
 * @brief [test] Zkrátil se v naposledy kresleném stavovém řádku některý úsek výpustkou, nebo se nevešel vůbec?
 * @return true = aspoň jeden úsek byl zkrácený nebo vynechaný.
 */
bool membrowser_window_test_status_truncated ( void );

/**
 * @brief [test] Text úseku režimu (MZ-700 / MZ-800) naposledy sestaveného stavového řádku.
 * @return Řetězec platný do dalšího kreslení stavového řádku; NULL v sestavě bez tohoto úseku (jen MZ-800 ho má).
 */
const char *membrowser_window_test_status_mode ( void );

/**
 * @brief [test] Stav okna, který si vyžádá prohlídka oken nebo test (membrowser_window_test_request()).
 */
typedef enum en_MB_TEST_REQUEST
{
    MB_TEST_REQ_NONE = 0, /**< Nic. */
    MB_TEST_REQ_PANELS,   /**< Panely regionů a vrstev, panel hledání s ukázkovými výsledky (vzor C3). */
    MB_TEST_REQ_FILL,     /**< Edit zapnutý a modál Fill Memory na kurzoru. */
    MB_TEST_REQ_SAVE,     /**< Modál Save BIN Range nad regionem. */
    MB_TEST_REQ_ANNOT,    /**< Modál Add Annotation na kurzoru. */
    MB_TEST_REQ_RESET     /**< Zpět: panely a hledání zavřené, výsledky smazané, Edit vypnutý. */
} en_MB_TEST_REQUEST;

/**
 * @brief [test] Vyžádá stav okna instance; provede se při jejím příštím kreslení (po dohledání regionu).
 *
 * Pro prohlídku oken (větev ui-tour) a testy: modály a ukázková data bez
 * klikání. Ukázkové výsledky hledání leží v současném regionu instance.
 *
 * @param instance_idx Index instance (0 = hlavní).
 * @param req          Požadovaný stav.
 * @pre Jen UI vlákno.
 */
void membrowser_window_test_request ( int instance_idx, en_MB_TEST_REQUEST req );

#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* MEMBROWSER_WINDOW_H */
