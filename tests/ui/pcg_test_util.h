/**
 * @file   pcg_test_util.h
 * @brief  Společní pomocníci testů těla okna PCG Editor (kontext ImGui, snímek stavu, myš, klávesy, stuby).
 *
 * Testy okna se překládají s MZARCH=800, proto se lepidlo MZ-1500 (pcg_window.cpp)
 * nepřikládá: test plní snímek stavu (st_PCG_SNAPSHOT) sám a volá tělo okna přímo.
 * Tento modul drží to, co sdílí všechny testy okna: kontext ImGui bez okna a bez
 * rendereru, snímek @ref s_snap, příznak otevření @ref s_open, kreslení snímků, myš
 * a klávesy, zápis obrazovky do snímku a stuby skoků do jiných oken (zapamatují si cíl).
 *
 * Jména sdílených proměnných (`s_snap`, `s_open`, ...) zůstala z doby, kdy byly statické
 * v jednom testu; jsou to globály tohoto modulu.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#ifndef PCG_TEST_UTIL_H
#define PCG_TEST_UTIL_H

#include <stdint.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "ui-imgui/debugger/pcg/pcg_view_ui.h"
#include "ui-imgui/debugger/pcg/pcg_window.h"

/** @brief Poslední volání skoku do Memory Browseru: druh regionu (-1 = žádné). */
extern int s_mb_kind;
/** @brief sub_id posledního skoku do Memory Browseru. */
extern int s_mb_sub;
/** @brief Offset posledního skoku do Memory Browseru. */
extern uint32_t s_mb_offset;

/** @brief Počet volání stubu vytvoření breakpointu (pcg_window_break_on_write()). */
extern int s_bp_calls;
/** @brief Popis z posledního volání stubu vytvoření breakpointu. */
extern st_PCG_BP_SPEC s_bp_spec;
/** @brief Co stub vytvoření breakpointu vrátí (CREATED a EXISTS s ID 7); po pw_test_setup() PCG_BP_RESULT_CREATED. */
extern en_PCG_BP_RESULT s_bp_result;

/** @brief Počet volání stubu zápisu znaků do stroje (pcg_window_write_chars()). */
extern int s_wr_calls;
/** @brief Množina z posledního volání stubu zápisu znaků. */
extern st_PCG_EDIT_SET s_wr_set;
/** @brief Stub zápisu znaků i palety zkopíruje data do snímku s_snap (simulace stroje); po pw_test_setup() true. */
extern bool s_wr_apply;
/** @brief Co stub zápisu znaků vrátí; po pw_test_setup() true. */
extern bool s_wr_result;
/** @brief Stub zápisu znaků selže od tohoto pořadí volání (1 = první volání, počítá s_wr_calls); 0 = nikdy; po pw_test_setup() 0. */
extern int s_wr_fail_from;
/** @brief Počet volání stubu zápisu palety (pcg_window_write_palette()). */
extern int s_pal_calls;
/** @brief Paleta z posledního volání stubu zápisu palety. */
extern uint8_t s_pal_last[8];
/** @brief Co stub zápisu palety vrátí; po pw_test_setup() true. */
extern bool s_pal_result;

/** @brief Schránka testu (výchozí obsluha ImGui by ve Windows sahala do systémové schránky). */
extern char s_clipboard[8192];

/** @brief Testovací kontext ImGui (vytváří pw_test_setup()). */
extern ImGuiContext *s_ctx;
/** @brief Stav okna (jako g_gui->showPcgEditorWindow v aplikaci). */
extern bool s_open;
/** @brief Snímek stavu stroje, který test předává tělu. */
extern st_PCG_SNAPSHOT s_snap;

/** @brief Tabulka barev standardního schématu (opis g_display_predef_colors). */
extern const uint32_t k_std_table[16];

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 *
 * Nastaví alokátor ImGui testu: blok zrušeného kontextu (pw_context_destroy()) se nevrací,
 * takže žádný další kontext nedostane jeho adresu a nepřevezme stav, který si uikit pamatuje
 * k ukazateli kontextu (otevřený popup v minulém snímku a podobně).
 *
 * @param w Šířka plochy displeje.
 * @param h Výška plochy displeje.
 * @return Vytvořený kontext (je aktuální).
 */
ImGuiContext *pw_context_create(float w, float h);

/** @brief Zruší kontext z pw_context_create(). */
void pw_context_destroy(ImGuiContext *ctx);

/**
 * @brief Společná příprava testu okna: měřítko UI 1,0, kontext 2400 x 1600, okno otevřené,
 *        tělo ve výchozím stavu, stuby a schránka vynulované, snímek po resetu (pw_snap_reset()).
 */
void pw_test_setup(void);

/** @brief Společný úklid testu okna (zruší kontext). */
void pw_test_teardown(void);

/** @brief Okno PCG Editor (ImGui), nebo NULL. */
ImGuiWindow *pw_window(void);

/** @brief Jeden snímek s oknem PCG Editor (kreslí se jen při `s_open`). */
void pw_frame(void);

/** @brief Několik snímků pw_frame(). */
void pw_frames(int n);

/** @brief Snímek stavu po resetu: všechna pole vynulovaná, paleta identita, standardní tabulka barev, vrstva PCG zapnutá, platný. */
void pw_snap_reset(void);

/** @brief Odsune myš mimo okno (jeden snímek). */
void pw_mouse_away(void);

/** @brief Střed pozice (col, row) archu v souřadnicích obrazovky (podle značky "pcg.sheet"). */
ImVec2 pw_cell_center(unsigned col, unsigned row);

/** @brief Klikne levým tlačítkem do bodu (čtyři snímky), pak odsune myš. */
void pw_click_at(ImVec2 p);

/** @brief Pravý klik do bodu (otevře kontextovou nabídku); myš zůstane na místě. */
void pw_right_click_at(ImVec2 p);

/** @brief Tažení levým tlačítkem z bodu @p a do bodu @p b (přes střed), pak odsune myš. */
void pw_drag(ImVec2 a, ImVec2 b);

/**
 * @brief Tažení daným tlačítkem myši z bodu @p a do bodu @p b (přes střed, každý krok ve vlastním snímku), pak odsune myš.
 * @param a      Bod stisku.
 * @param b      Bod puštění.
 * @param button Tlačítko: 0 levé, 1 pravé.
 */
void pw_drag_button(ImVec2 a, ImVec2 b, int button);

/** @brief Stiskne a pustí klávesu s volitelnými modifikátory (dva snímky). */
void pw_key_mod(ImGuiKey key, bool ctrl, bool shift);

/**
 * @brief Aktivace prvku s fokusem z klávesnice: zapne kurzor navigace (jako po Tab) a stiskne a pustí @p key.
 *
 * Space aktivuje prvek s fokusem navigace, Enter ho aktivuje jako vstup; tlačítko myši se
 * nestiskne. Kreslí tři snímky.
 *
 * @param key ImGuiKey_Space nebo ImGuiKey_Enter.
 */
void pw_nav_activate_keys(ImGuiKey key);

/** @brief Klikne do archu na pozici (col, row): vybere ji a dá archu fokus. */
void pw_focus_sheet_at(unsigned col, unsigned row);

/** @brief Klikne doprostřed prvku se značkou ui_test_mark() (značka musí existovat, jinak test selže). */
void pw_click_mark(const char *name);

/** @brief Stiskne a pustí Esc (zavře otevřenou roletu nebo panel). */
void pw_escape(void);

/**
 * @brief Ctrl + kolečko v bodě @p p: snímek s Ctrl a kurzorem (obsah si přivlastní kolečko), pak otočení kolečkem.
 * @param p     Bod obrazovky.
 * @param wheel Otočení (kladné = nahoru).
 * @param ctrl  Držet Ctrl.
 */
void pw_wheel_at(ImVec2 p, float wheel, bool ctrl);

/** @brief Buňka obrazovky snímku (x, y) s povoleným PCG a 10bitovým kódem (bity 9 a 8 do PCGHI). */
void pw_scr_set(unsigned x, unsigned y, unsigned code);

/** @brief Objekt 2 x 2 po řádcích (n, n+1 / n+2, n+3) s levým horním rohem (x, y). */
void pw_scr_obj_rows(unsigned x, unsigned y, unsigned n);

#endif /* PCG_TEST_UTIL_H */
