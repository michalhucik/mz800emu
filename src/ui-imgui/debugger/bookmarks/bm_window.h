/*
 * File:   bm_window.h
 *
 * Bookmarks panel - samostatné dokovatelné ImGui okno pro správu
 * pojmenovaných adresových záložek (= dvojice user_input + comment).
 *
 * Funkce:
 *   - Tabulka všech záložek z úložiště bookmarks:
 *     výběr | Own | Label | Address | Comment | smazání řádku
 *   - Filtr v nástrojové liště: podřetězec bez ohledu na velikost písmen
 *     ve vstupu záložky, v dohledaném jménu symbolu, v komentáři a v adrese
 *   - Formulář přidání pod lištou (Bookmark, Insert PC, Comment, Cancel, Add)
 *   - Úprava buňky Label a Comment dvojklikem (Enter a ztráta fokusu
 *     zapíšou, Esc při fokusu v poli zruší)
 *   - Výběr zaškrtávátky a hromadné Delete (tlačítko i klávesa Delete)
 *   - Nabídka "File": Save, Save As..., Load..., Merge... (ImGuiFileDialog)
 *   - Tlačítko skoku ve sloupci Label: levý klik ukáže adresu v hlavním
 *     disassembleru, pravý klik nabídne okna disassembleru 1 až 5
 *
 * Visibilita drží g_gui->showBookmarksWindow.
 *
 * Refresh: každý frame čte aktuální storage. Threading: jen UI vlákno.
 *
 * ----------------------------- License -------------------------------------
 *
 * GPL-3.0-or-later, viz licence header v bm_window.cpp.
 *
 * ---------------------------------------------------------------------------
 */

#ifndef BM_WINDOW_H
#define BM_WINDOW_H

#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif


/**
 * @brief Render hlavního Bookmarks okna.
 *
 * Volá se z main_window každý frame, pokud `*p_open` je true.
 * Pokud uživatel okno zavře přes (X), ImGui vynuluje *p_open na
 * false - caller musí mít p_open ve své persistent struktuře.
 *
 * @param p_open Pointer na bool řídící viditelnost (typicky
 *               &g_gui->showBookmarksWindow).
 *
 * Side effects: může mutovat bookmarks storage (Add / Edit / Delete /
 *               Load / Merge).
 */
extern void bm_window_render ( bool *p_open );


/**
 * @brief Otevře okno Bookmarks, rozbalí formulář přidání a dá fokus do pole Bookmark.
 *
 * Nastaví g_gui->showBookmarksWindow na true; formulář se rozbalí
 * a fokus se přesune při nejbližším kreslení okna.
 *
 * @pre UI vlákno.
 */
extern void bm_window_open_with_focus_to_input ( void );


/**
 * @brief V1.E.6.A - otevře okno a požaduje focus na bookmark s daným ID.
 *
 * Použití: routing z Activity okna (= dvojklik na řádek s
 * entity_kind = DBGAPI_ENTITY_KIND_BOOKMARK). Nastaví show flag
 * a pending_focus_id; render-loop při dalším frame najde řádek
 * a scrollne na něj + označí jako selected.
 *
 * Pokud bookmark s daným ID neexistuje (= mezičasem smazán), spotřeba
 * je no-op (= žádný side effect kromě otevření okna). Hodnota 0 je
 * v current schema rezervovaná pro "no bookmark" - volání s bm_id=0
 * okno NEotevírá a nic neflagne (= silent no-op).
 *
 * Thread-safety: UI vlákno only (volá se z mcp_activity_window
 * dvojklikového handleru, který běží v render frame UI vlákna).
 *
 * @param bm_id  Bookmark.id z bookmarks storage.
 */
extern void bm_window_focus_id ( uint32_t bm_id );


/* Pro focus do disassembly instance používáme přímo veřejné API
 * dbg_disasm_show_in_slot (= sjednocené ensure-open + focus +
 * auto-disable Follow PC). Viz dbg_disassembled.h. */


#ifdef __cplusplus
}
#endif

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */

#endif /* BM_WINDOW_H */
