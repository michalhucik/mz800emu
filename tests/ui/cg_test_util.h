/**
 * @file   cg_test_util.h
 * @brief  Pomocníci testů okna Character Generator (kontext ImGui, kreslení snímků, myš, klávesy, stav jádra, stuby).
 *
 * Testy okna se překládají s MZARCH=800 a linkují skutečné jádro MZ-800: lepidlo okna
 * (cg_window.cpp) se přikládá a čte skutečné regiony CG-RAM a CG-ROM a registr DMD. Test běží
 * bez vlákna emulace, proto smí stav jádra (g_memory, g_gdg) nastavit přímo pomocníky
 * cw_core_*(). Kreslit jde přes lepidlo (cw_frame()) nebo přímo tělo s ručně složeným snímkem
 * (cw_frame_snap()). Skoky do jiných oken nahrazují stuby, které si zapamatují cíl.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#ifndef CG_TEST_UTIL_H
#define CG_TEST_UTIL_H

#include <stdint.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "ui-imgui/debugger/cg/cg_window.h"

/** @brief Testovací kontext ImGui (vytváří cw_test_setup()). */
extern ImGuiContext *s_cw_ctx;
/** @brief Stav okna (jako g_gui->showCgEditorWindow v aplikaci). */
extern bool s_cw_open;
/** @brief Ručně složený snímek pro cw_frame_snap() (testy těla bez lepidla). */
extern st_CG_SNAPSHOT s_cw_snap;

/** @brief Počet volání stubu skoku do Memory Browseru. */
extern int s_cw_mb_calls;
/** @brief Druh regionu posledního skoku do Memory Browseru (-1 = žádný). */
extern int s_cw_mb_kind;
/** @brief sub_id posledního skoku do Memory Browseru. */
extern int s_cw_mb_sub;
/** @brief Offset posledního skoku do Memory Browseru. */
extern uint32_t s_cw_mb_offset;
/** @brief Schránka testu (výchozí obsluha ImGui by ve Windows sahala do systémové schránky). */
extern char s_cw_clipboard[16384];

/**
 * @brief Společná příprava testu: měřítko UI 1,0, kontext @p w x @p h, okno otevřené, tělo a lepidlo
 *        ve výchozím stavu, stuby a schránka vynulované, CG-RAM jádra = kopie CG-ROM, DMD = 08h a čítač
 *        adresy řádku přestavěný pro tento režim (cw_core_row_addr_reset()).
 * @param w Šířka plochy displeje.
 * @param h Výška plochy displeje.
 */
void cw_test_setup_size(float w, float h);

/** @brief cw_test_setup_size() s plochou 2400 x 1600. */
void cw_test_setup(void);

/** @brief Společný úklid testu (zruší kontext, vrátí CG-ROM jádra do stavu po instalaci: cw_core_cgrom_restore()). */
void cw_test_teardown(void);

/** @brief Okno Character Generator (ImGui), nebo NULL. */
ImGuiWindow *cw_window(void);

/** @brief true = cw_frame() kreslí tělo přímo se snímkem @ref s_cw_snap (bez lepidla); po cw_test_setup() false. */
extern bool s_cw_direct;

/**
 * @brief Jeden snímek s oknem (kreslí se jen při `s_cw_open`): přes lepidlo (cg_window_render()),
 *        nebo při @ref s_cw_direct tělo přímo se snímkem @ref s_cw_snap.
 */
void cw_frame(void);

/** @brief Několik snímků cw_frame(). */
void cw_frames(int n);

/**
 * @brief Snímek @ref s_cw_snap jako na MZ-700 bez karty: CG-ROM (vzor 0x5A), zdroje PCG-700 přítomné a neplatné,
 *        surový zdroj přítomný, standardní barvy, `cgrom_drawn` (MZ-700 kreslí text z CG-ROM); zapne @ref s_cw_direct.
 */
void cw_snap_mz700(void);

/**
 * @brief Zapíše do celé CG-ROM jádra vzor: bajt i = (i * 7 + @p seed) & 0xFF.
 *
 * Zápis jde přes rom_cgrom_write() (obě kopie CG-ROM); úklid cw_core_cgrom_restore().
 */
void cw_core_cgrom_fill(uint8_t seed);

/**
 * @brief Vrátí CG-ROM jádra do stavu po instalaci: nainstalovaná ROM původního řádku a bez úpravy.
 *
 * Řádek ROM, který byl nainstalovaný při cw_test_setup_size(), se nainstaluje znovu, když se
 * mezitím změnil; úprava CG-ROM se zahodí (rom_cgrom_revert()). Pro úklid testů, které CG-ROM
 * upravují nebo instalují jinou ROM.
 */
void cw_core_cgrom_restore(void);

/**
 * @brief Bajt CG-ROM jádra na offsetu; test selže, když se obě kopie (paměť ROM a data vykreslovače) liší.
 * @param off Offset 0 až 0FFFh.
 * @return Bajt.
 */
uint8_t cw_core_cgrom_byte(uint32_t off);

/** @brief Zkopíruje CG-ROM jádra do CG-RAM (první 4 KB VRAM), jako to dělá ROM při startu MZ-800. */
void cw_core_cgram_from_cgrom(void);

/**
 * @brief Zapíše bajty do CG-RAM jádra (g_memory.VRAM).
 * @param offset Offset v CG-RAM.
 * @param data   Bajty.
 * @param len    Počet bajtů.
 */
void cw_core_cgram_set(uint32_t offset, const uint8_t *data, uint32_t len);

/** @brief Nastaví registr DMD jádra (g_gdg.regDMD). */
void cw_core_dmd(uint8_t value);

/**
 * @brief Zapíše buňku textu MZ-700 do roviny I jádra: kód na `VRAM[1000h + offset]`, atribut na `VRAM[1800h + offset]`.
 * @param offset Offset ve VRAM znaků (0 až 7FFh).
 * @param code   Kód znaku.
 * @param attr   Atribut.
 */
void cw_core_text_set(uint32_t offset, uint8_t code, uint8_t attr);

/**
 * @brief Nastaví čítač adresy řádku GDG (`g_gdg.row_addr_of_row[]`) všech 8 řádků rastru řádku textu.
 * @param text_row Řádek textu 0 až 24.
 * @param value    Hodnota čítače (offset řádku = (value * 40) mod 1024).
 */
void cw_core_row_addr(unsigned text_row, uint16_t value);

/** @brief Přestaví čítač adresy řádku podle současného DMD, jako by celý snímek běžel v tomto režimu (gdg_row_counter_rebuild()). */
void cw_core_row_addr_reset(void);

/** @brief Odsune myš mimo okno (jeden snímek). */
void cw_mouse_away(void);

/** @brief Klikne levým tlačítkem do bodu (čtyři snímky), pak odsune myš. */
void cw_click_at(ImVec2 p);

/** @brief Střed pozice (col, row) archu v souřadnicích obrazovky (podle značky "cg.sheet" a háčku zoom_px). */
ImVec2 cw_cell_center(unsigned col, unsigned row);

/** @brief Střed buňky (col, row) mapy pohledu Screen v souřadnicích obrazovky (podle značky "cg.screen" a háčku scr_zoom_px). */
ImVec2 cw_scr_cell_center(unsigned col, unsigned row);

/** @brief Tažení levým tlačítkem z bodu @p a do bodu @p b (přes střed), pak odsune myš. */
void cw_drag(ImVec2 a, ImVec2 b);

/**
 * @brief Ctrl + kolečko v bodě @p p (snímky s Ctrl a kurzorem, pak otočení kolečkem).
 * @param p     Bod obrazovky.
 * @param wheel Otočení (kladné = nahoru).
 */
void cw_wheel_at(ImVec2 p, float wheel);

/**
 * @brief Klikne do archu na pozici (col, row): vybere ji a dá archu fokus.
 *
 * Před klikem nechá uběhnout 30 snímků, aby dva kliky na tentýž znak nebyly dvojklik (ten přepne
 * pohled na plátno).
 */
void cw_focus_sheet_at(unsigned col, unsigned row);

/** @brief Klikne doprostřed prvku se značkou ui_test_mark() (značka musí existovat, jinak test selže). */
void cw_click_mark(const char *name);

/**
 * @brief Zvolí zdroj nabídkou Source: otevře ji kliknutím a klikne na položku zdroje (značka "cg.src_<n>").
 * @param source en_CG_SOURCE.
 */
void cw_choose_source(int source);

/** @brief Stiskne a pustí klávesu s volitelnými modifikátory (dva snímky). */
void cw_key_mod(ImGuiKey key, bool ctrl, bool shift);

/** @brief Stiskne a pustí Esc. */
void cw_escape(void);

#endif /* CG_TEST_UTIL_H */
