/**
 * @file   test_cg_edit.cpp
 * @brief  Testy editoru okna Character Generator (zápis do stroje, undo, nástroje, transformace, schránka) bez okna systému.
 *
 * Testy se překládají s MZARCH=800 a linkují skutečné jádro MZ-800: lepidlo okna
 * (cg_window.cpp) zapisuje do skutečné CG-RAM (g_memory.VRAM). V testu neběží vlákno emulace,
 * proto lepidlo pod MZTEST_HEADLESS vykoná příkaz fronty přímo přes dbgapi_emu_dispatch()
 * (skutečná obsluha příkazu). Snímky MZ-700 skládá test ručně a zápis nahrazuje háčkem
 * cg_window_test_write_override(). Polohy prvků se berou ze značek ui_test_mark(), stav těla
 * z háčku cg_view_ui_test_state().
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <float.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* glib.h dřív než hlavičky jádra: ty ji vkládají uvnitř extern "C" (šablony C++ v glib) */
#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "emulator/cfgmain.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/hw-generic/memory/memory.h"
#include "emulator/hw-generic/memory/rom.h"
#include "libs/cfgfile/cfgelement.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgroot.h"

#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

#include "cg_test_util.h"

void setUp(void)
{
    cw_test_setup();
}

void tearDown(void)
{
    cw_test_teardown();
}

/**
 * @brief Množina znaků z výčtu.
 * @param n   Počet znaků.
 * @param ... Indexy znaků (int).
 * @return Množina.
 */
static st_CG_CHARSET set_of(int n, ...)
{
    st_CG_CHARSET s;
    cg_charset_clear(&s);
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n; i++) cg_charset_add(&s, (unsigned)va_arg(ap, int));
    va_end(ap);
    return s;
}

/* ================================================================
 * Zápis do stroje lepidlem
 * ================================================================ */

/** @brief Zápis tří znaků do CG-RAM: 24 bajtů ve VRAM, nic jiného se nezmění (ani znaky mimo množinu). */
static void test_write_cgram_chars(void)
{
    static uint8_t data[0x1000];
    static uint8_t before[0x1000];
    memcpy(before, g_memory.VRAM, sizeof(before));
    memcpy(data, before, sizeof(data));
    for (unsigned i = 0; i < 8; i++) {
        data[0x41 * 8 + i] = (uint8_t)(0xA0 + i);
        data[0x42 * 8 + i] = (uint8_t)(0xB0 + i);
        data[0x1FF * 8 + i] = (uint8_t)(0xC0 + i);
        data[0x10 * 8 + i] ^= 0xFF; /* mimo množinu: nesmí se zapsat */
    }
    const st_CG_CHARSET s = set_of(3, 0x41, 0x42, 0x1FF);
    const unsigned calls = cg_window_test_write_calls();
    TEST_ASSERT_TRUE(cg_window_write(CG_SOURCE_CGRAM, data, sizeof(data), &s));
    TEST_ASSERT_EQUAL_UINT(calls + 1u, cg_window_test_write_calls());
    unsigned diff = 0;
    for (unsigned i = 0; i < 0x1000; i++)
        if (g_memory.VRAM[i] != before[i]) diff++;
    TEST_ASSERT_EQUAL_UINT(24, diff);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&data[0x41 * 8], &g_memory.VRAM[0x41 * 8], 16);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&data[0x1FF * 8], &g_memory.VRAM[0x1FF * 8], 8);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&before[0x10 * 8], &g_memory.VRAM[0x10 * 8], 8);
}

/** @brief Prázdná množina: true bez příkazu; surový zdroj a karta PCG-700 (na MZ-800 není): false. Zápis do CG-ROM zkouší ui-cg-rom. */
static void test_write_empty_and_readonly(void)
{
    static uint8_t data[0x1000];
    memcpy(data, g_memory.VRAM, sizeof(data));
    st_CG_CHARSET empty;
    cg_charset_clear(&empty);
    const unsigned calls = cg_window_test_write_calls();
    TEST_ASSERT_TRUE(cg_window_write(CG_SOURCE_CGRAM, data, sizeof(data), &empty));
    TEST_ASSERT_EQUAL_UINT(calls, cg_window_test_write_calls());
    const st_CG_CHARSET s = set_of(1, 0x41);
    TEST_ASSERT_FALSE(cg_window_write(CG_SOURCE_RAW, data, sizeof(data), &s));
    TEST_ASSERT_FALSE(cg_window_write(CG_SOURCE_PCG700_EFFECTIVE, data, sizeof(data), &s));
    TEST_ASSERT_FALSE(cg_window_write(CG_SOURCE_PCG700_RAM, data, 0x800, &s)); /* na MZ-800 karta PCG-700 není */
    /* znak mimo data zdroje */
    TEST_ASSERT_FALSE(cg_window_write(CG_SOURCE_CGRAM, data, 0x200, &s));
}

/** @brief Háček selhání: zápis vrátí false a paměť se nezmění. */
static void test_write_fail_hook(void)
{
    static uint8_t data[0x1000];
    static uint8_t before[0x1000];
    memcpy(before, g_memory.VRAM, sizeof(before));
    memcpy(data, before, sizeof(data));
    data[0x41 * 8] ^= 0xFF;
    const st_CG_CHARSET s = set_of(1, 0x41);
    cg_window_test_write_fail_from(1);
    TEST_ASSERT_FALSE(cg_window_write(CG_SOURCE_CGRAM, data, sizeof(data), &s));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(before, g_memory.VRAM, sizeof(before));
    cg_window_test_write_fail_from(0);
    TEST_ASSERT_TRUE(cg_window_write(CG_SOURCE_CGRAM, data, sizeof(data), &s));
    TEST_ASSERT_EQUAL_HEX8(data[0x41 * 8], g_memory.VRAM[0x41 * 8]);
}

/* ================================================================
 * Editace v těle: vymazání, undo, Freeze, zdroje jen ke čtení
 * ================================================================ */

/** @brief Offset znaku 41h sady 1 v CG-RAM (pozice archu: sloupec 1, řádek 2). */
#define CH41 (0x41u * 8u)
/** @brief Offset znaku 42h sady 1 v CG-RAM (sloupec 2, řádek 2). */
#define CH42 (0x42u * 8u)

/** @brief Vybere znaky 41h a 42h (tažení v archu); arch má pak fokus. */
static void select_41_42(void)
{
    cw_frames(3);
    cw_drag(cw_cell_center(1, 2), cw_cell_center(2, 2));
    TEST_ASSERT_EQUAL_INT(2, cg_view_ui_test_state()->sel_count);
}

/** @brief Je 8 bajtů znaku v CG-RAM nulových? */
static bool cgram_blank(uint32_t off)
{
    for (unsigned i = 0; i < 8; i++)
        if (g_memory.VRAM[off + i]) return false;
    return true;
}

/** @brief Delete nad výběrem 2 x 1: nuly v CG-RAM jedním příkazem, krok undo; Ctrl+Z vrátí, Ctrl+Y znovu; zápis okna není Changed. */
static void test_delete_undo_redo(void)
{
    uint8_t orig[16];
    memcpy(orig, &g_memory.VRAM[CH41], 16);
    TEST_ASSERT_FALSE(cgram_blank(CH41));
    select_41_42();
    const unsigned calls = cg_window_test_write_calls();
    cw_key_mod(ImGuiKey_Delete, false, false);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    TEST_ASSERT_TRUE(cgram_blank(CH42));
    TEST_ASSERT_EQUAL_UINT(calls + 1u, cg_window_test_write_calls());
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, t->n_changed, "-- characters written by the window are not marked Changed");
    TEST_ASSERT_EQUAL_UINT(2, t->n_differs);
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, &g_memory.VRAM[CH41], 16);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_UINT(1, t->redo_count);
    cw_key_mod(ImGuiKey_Y, true, false);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    TEST_ASSERT_TRUE(cgram_blank(CH42));
    cw_key_mod(ImGuiKey_Z, true, false);
    cw_key_mod(ImGuiKey_Z, true, true); /* Ctrl+Shift+Z = redo */
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
}

/** @brief Zápis selže: paměť beze změny, žádný krok undo, stavový řádek s chybou. */
static void test_write_fail_no_undo(void)
{
    uint8_t orig[16];
    memcpy(orig, &g_memory.VRAM[CH41], 16);
    select_41_42();
    cg_window_test_write_fail_from(1);
    cw_key_mod(ImGuiKey_Delete, false, false);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, &g_memory.VRAM[CH41], 16);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_ERROR, t->status_tone);
    TEST_ASSERT_EQUAL_STRING("Writing to the machine failed.", t->status_text);
}

/**
 * @brief Stroj v minulosti historie kroku zpět: úprava ani undo nic neodešlou (jádro by historii tiše zkrátilo),
 *        paměť a zásobník undo beze změny, stavový řádek řekne proč a co udělat; živě se pak zapíše.
 */
static void test_history_past_refuses(void)
{
    select_41_42();
    cw_key_mod(ImGuiKey_Delete, false, false);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);

    cg_window_test_hist_past(1);
    const unsigned calls = cg_window_test_write_calls();
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_EQUAL_UINT(calls, cg_window_test_write_calls());
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    TEST_ASSERT_EQUAL_INT(CG_WRITE_ERR_HISTORY_PAST, cg_window_write_error());
    TEST_ASSERT_EQUAL_INT(UI_STATUS_WARN, t->status_tone);
    TEST_ASSERT_EQUAL_STRING("The machine is in the past of the step-back history; use Go to end or Resume live here first.", t->status_text);

    /* jednorázová úprava v minulosti také nic */
    const uint8_t b = 0x5A;
    cw_core_cgram_set(CH41, &b, 1);
    cw_key_mod(ImGuiKey_Delete, false, false);
    TEST_ASSERT_EQUAL_HEX8(0x5A, g_memory.VRAM[CH41]);
    TEST_ASSERT_EQUAL_UINT(calls, cg_window_test_write_calls());
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);

    /* živě se zapíše */
    cg_window_test_hist_past(0);
    cw_key_mod(ImGuiKey_Delete, false, false);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    TEST_ASSERT_EQUAL_UINT(calls + 1u, cg_window_test_write_calls());
    TEST_ASSERT_EQUAL_INT(CG_WRITE_OK, cg_window_write_error());
}

/**
 * @brief Zápis odmítnutý záznamem vstupů v pauze mezi hranicemi snímků: stavový řádek řekne důvod a co udělat
 *        (ne obecnou chybu), paměť a zásobník undo beze změny.
 */
static void test_replay_pause_refusal_text(void)
{
    uint8_t orig[16];
    memcpy(orig, &g_memory.VRAM[CH41], 16);
    select_41_42();
    cg_window_test_write_fail_reason(CG_WRITE_ERR_REPLAY_PAUSE);
    cg_window_test_write_fail_from(1);
    cw_key_mod(ImGuiKey_Delete, false, false);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, &g_memory.VRAM[CH41], 16);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_WARN, t->status_tone);
    TEST_ASSERT_EQUAL_STRING("While recording a replay, edits are refused in a pause between frame boundaries; run the emulation and pause it again.",
                             t->status_text);
    /* obecná chyba má dál obecný text */
    cg_window_test_write_fail_reason(CG_WRITE_ERR_FAILED);
    cw_key_mod(ImGuiKey_Delete, false, false);
    TEST_ASSERT_EQUAL_STRING("Writing to the machine failed.", t->status_text);
}

/** @brief Freeze: Delete nic nezapíše (edit_blocked 3), Ctrl+Z také nic. */
static void test_freeze_blocks_edit(void)
{
    select_41_42();
    cw_key_mod(ImGuiKey_Delete, false, false);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    cw_click_mark("cg.freeze");
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->frozen);
    TEST_ASSERT_EQUAL_INT(3, t->edit_blocked);
    const uint8_t b = 0x5A;
    cw_core_cgram_set(0x10u * 8u, &b, 1); /* znak mimo výběr: kontrola, že Delete nic nezapsal */
    const unsigned calls = cg_window_test_write_calls();
    cw_focus_sheet_at(16, 0);
    cw_key_mod(ImGuiKey_Delete, false, false);
    TEST_ASSERT_EQUAL_HEX8(0x5A, g_memory.VRAM[0x10u * 8u]);
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    TEST_ASSERT_EQUAL_UINT(calls, cg_window_test_write_calls());
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    TEST_ASSERT_EQUAL_STRING("Unfreeze the view to edit.", t->status_text);
}

/** @brief Surový zdroj (region RAM): Delete nic (edit_blocked 2), RAM beze změny, žádný příkaz. */
static void test_raw_read_only(void)
{
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    o->source = CG_SOURCE_RAW;
    o->raw_kind = (int)REGION_KIND_RAM;
    o->raw_sub_id = 0;
    o->raw_offset = 0;
    uint8_t ram[16];
    memcpy(ram, &g_memory.RAM[CH41], 16);
    select_41_42();
    cw_key_mod(ImGuiKey_Delete, false, false);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_RAW, t->source);
    TEST_ASSERT_EQUAL_INT(2, t->edit_blocked);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ram, &g_memory.RAM[CH41], 16);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_UINT(0, cg_window_test_write_calls());
}

/** @brief Režim MZ-800 (DMD 00h): pruh upozornění 3, editace povolená a Delete zapíše. */
static void test_picture_mode_edit_allowed(void)
{
    cw_core_dmd(0x00);
    select_41_42();
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(3, t->notice);
    TEST_ASSERT_EQUAL_INT(0, t->edit_blocked);
    cw_key_mod(ImGuiKey_Delete, false, false);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    cw_core_dmd(0x08);
}

/** @brief Undo po změně programem: krok se provede, stavový řádek varuje, původní bajty zpět. */
static void test_undo_conflict_warns(void)
{
    uint8_t orig[16];
    memcpy(orig, &g_memory.VRAM[CH41], 16);
    select_41_42();
    cw_key_mod(ImGuiKey_Delete, false, false);
    const uint8_t b = 0x55;
    cw_core_cgram_set(CH42 + 3u, &b, 1); /* "program" přepíše znak 42h */
    cw_frames(2);
    cw_key_mod(ImGuiKey_Z, true, false);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, &g_memory.VRAM[CH41], 16);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_WARN, t->status_tone);
    TEST_ASSERT_EQUAL_STRING("1 character had been changed by the machine since; restored anyway.", t->status_text);
}

/**
 * @brief Zvolí rozsah Restore from CG-ROM: otevře nabídku tlačítkem a klikne na položku.
 * @param mark Značka položky ("cg.restore_char", "cg.restore_sel", "cg.restore_set", "cg.restore_all").
 */
static void restore_scope(const char *mark)
{
    cw_click_mark("cg.restore");
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, mark);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    cw_frame();
    io.AddMouseButtonEvent(0, true);
    cw_frame();
    io.AddMouseButtonEvent(0, false);
    cw_frames(2);
    cw_mouse_away();
}

/** @brief Liší se znak CG-RAM od CG-ROM? */
static bool differs(unsigned ch)
{
    return memcmp(&g_memory.VRAM[ch * 8u], &g_memory.ROM[0x1000u + ch * 8u], 8) != 0;
}

/** @brief Restore from CG-ROM: znak, výběr, sada (s potvrzením), vše; každé jeden krok undo; shodné znaky jen zpráva. */
static void test_restore_scopes(void)
{
    static const unsigned k_ch[3] = {0x41, 0x42, 0x141};
    for (int i = 0; i < 3; i++) {
        const uint8_t b = (uint8_t)(g_memory.VRAM[k_ch[i] * 8u + 2u] ^ 0x3Cu);
        cw_core_cgram_set(k_ch[i] * 8u + 2u, &b, 1);
    }
    select_41_42();
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(3, t->n_differs);

    restore_scope("cg.restore_char");
    TEST_ASSERT_FALSE(differs(0x41));
    TEST_ASSERT_TRUE(differs(0x42));
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_TRUE(differs(0x41));

    restore_scope("cg.restore_sel");
    TEST_ASSERT_FALSE(differs(0x41));
    TEST_ASSERT_FALSE(differs(0x42));
    TEST_ASSERT_TRUE(differs(0x141));
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_TRUE(differs(0x41) && differs(0x42));

    restore_scope("cg.restore_set");
    TEST_ASSERT_TRUE(t->restore_confirm_open);
    cw_escape();
    TEST_ASSERT_FALSE(t->restore_confirm_open);
    TEST_ASSERT_TRUE(s_cw_open);
    TEST_ASSERT_TRUE(differs(0x41) && differs(0x42) && differs(0x141));
    restore_scope("cg.restore_set");
    cw_frames(3);
    cw_click_mark("ui.modal_ok");
    cw_frames(2);
    TEST_ASSERT_FALSE(differs(0x41) || differs(0x42));
    TEST_ASSERT_TRUE(differs(0x141));
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_TRUE(differs(0x41) && differs(0x42));

    restore_scope("cg.restore_all");
    TEST_ASSERT_TRUE(t->restore_confirm_open);
    cw_frames(3);
    cw_click_mark("ui.modal_ok");
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(0, t->n_differs);
    cw_key_mod(ImGuiKey_Z, true, false);
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(3, t->n_differs);
    cw_key_mod(ImGuiKey_Y, true, false);
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(0, t->n_differs);

    /* nad shodnými znaky: zpráva, žádný zápis ani krok */
    const unsigned undo = t->undo_count;
    const unsigned calls = cg_window_test_write_calls();
    restore_scope("cg.restore_char");
    TEST_ASSERT_EQUAL_UINT(undo, t->undo_count);
    TEST_ASSERT_EQUAL_UINT(calls, cg_window_test_write_calls());
    TEST_ASSERT_EQUAL_STRING("The characters already match the CG-ROM.", t->status_text);
}

/** @brief Restore Character a Selection nad výběrem jen z prázdného místa (šířka 24): zpráva o výběru bez znaků, ne "already match"; nic se nezapíše. */
static void test_restore_empty_selection(void)
{
    cg_view_ui_opts()->sheet_width = 24;
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    cw_focus_sheet_at(20, 10);
    TEST_ASSERT_EQUAL_INT(-1, t->sel_first);
    const unsigned calls = cg_window_test_write_calls();
    restore_scope("cg.restore_char");
    TEST_ASSERT_EQUAL_STRING("The selection has no characters.", t->status_text);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_WARN, t->status_tone);
    restore_scope("cg.restore_sel");
    TEST_ASSERT_EQUAL_STRING("The selection has no characters.", t->status_text);
    TEST_ASSERT_EQUAL_UINT(calls, cg_window_test_write_calls());
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
}

/** @brief Ctrl+C nad výběrem s víc než 512 pozicemi (šířka 24, celý arch 24 x 22) ohlásí příliš velký výběr. */
static void test_copy_too_large_message(void)
{
    cg_view_ui_opts()->sheet_width = 24;
    cw_frames(3);
    cw_focus_sheet_at(0, 0);
    cw_key_mod(ImGuiKey_End, false, true);
    for (int i = 0; i < 6; i++) cw_key_mod(ImGuiKey_PageDown, false, true);
    cw_frame();
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(23, t->sel_col1);
    TEST_ASSERT_EQUAL_UINT(21, t->sel_row1);
    cw_key_mod(ImGuiKey_C, true, false);
    TEST_ASSERT_EQUAL_STRING("The selection is too large to copy the characters (at most 512 positions).", t->status_text);
}

/** @brief Počet volání náhrady zápisu. */
static int s_ovr_calls = 0;
/** @brief Zdroj posledního volání náhrady. */
static int s_ovr_src = -1;
/** @brief Množina posledního volání náhrady. */
static st_CG_CHARSET s_ovr_set;
/** @brief Data posledního volání náhrady (obraz celého zdroje, nejvýš 4096 bajtů). */
static uint8_t s_ovr_data[4096];

/** @brief Náhrada zápisu: zapamatuje si parametry a uspěje. */
static bool ovr_write(en_CG_SOURCE src, const uint8_t *data, unsigned bytes, const st_CG_CHARSET *chars)
{
    s_ovr_calls++;
    s_ovr_src = (int)src;
    s_ovr_set = *chars;
    memcpy(s_ovr_data, data, bytes < sizeof(s_ovr_data) ? bytes : sizeof(s_ovr_data));
    return true;
}

/** @brief Snímek MZ-700 s připojenou kartou: RAM karty (vzor 33h) editovatelná, CG-ROM se vzory na 400h a 0C00h; náhrada zápisu zapnutá. */
static void snap_mz700_editable(void)
{
    cw_snap_mz700();
    st_CG_SOURCE_INFO *ram = &s_cw_snap.src[CG_SOURCE_PCG700_RAM];
    ram->available = true;
    ram->writable = true;
    ram->bytes = 2048;
    ram->region_kind = (int)REGION_KIND_DEVICE;
    memset(ram->data, 0x33, 2048);
    st_CG_SOURCE_INFO *eff = &s_cw_snap.src[CG_SOURCE_PCG700_EFFECTIVE];
    eff->available = true;
    eff->bytes = 4096;
    s_cw_snap.pcg700_connected = true;
    s_cw_snap.pcg700_display = true;
    for (unsigned i = 0; i < 8; i++) s_cw_snap.src[CG_SOURCE_CGROM].data[0x400 + i] = (uint8_t)(0xE0 + i);
    for (unsigned i = 0; i < 8; i++) s_cw_snap.src[CG_SOURCE_CGROM].data[0xC00 + i] = (uint8_t)(0xD0 + i);
    s_ovr_calls = 0;
    s_ovr_src = -1;
    cg_charset_clear(&s_ovr_set);
    cg_window_test_write_override(ovr_write);
}

/** @brief Snímek MZ-700: Delete nad znakem 0 RAM karty volá náhradu s {0}; Restore Character bere offset 400h CG-ROM; efektivní generátor jen ke čtení. */
static void test_mz700_pcg_ram_edit(void)
{
    snap_mz700_editable();
    cg_view_ui_opts()->source = CG_SOURCE_PCG700_RAM;
    cw_focus_sheet_at(0, 0);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0, t->edit_blocked);
    cw_key_mod(ImGuiKey_Delete, false, false);
    TEST_ASSERT_EQUAL_INT(1, s_ovr_calls);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_PCG700_RAM, s_ovr_src);
    TEST_ASSERT_EQUAL_UINT(1, cg_charset_count(&s_ovr_set));
    TEST_ASSERT_TRUE(cg_charset_has(&s_ovr_set, 0));
    TEST_ASSERT_EACH_EQUAL_HEX8(0, s_ovr_data, 8);

    restore_scope("cg.restore_char");
    TEST_ASSERT_EQUAL_INT(2, s_ovr_calls);
    TEST_ASSERT_TRUE(cg_charset_has(&s_ovr_set, 0));
    const uint8_t want[8] = {0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, s_ovr_data, 8);

    cg_view_ui_opts()->source = CG_SOURCE_PCG700_EFFECTIVE;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(2, t->edit_blocked);
    cw_focus_sheet_at(0, 0);
    cw_key_mod(ImGuiKey_Delete, false, false);
    TEST_ASSERT_EQUAL_INT(2, s_ovr_calls);
}

/** @brief Snímek MZ-700: Restore Character nad prvním znakem sady 2 RAM karty (kód 80h sady 2, index 128) bere protějšek na 0C00h CG-ROM. */
static void test_mz700_restore_set2(void)
{
    snap_mz700_editable();
    cg_view_ui_opts()->source = CG_SOURCE_PCG700_RAM;
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    /* šířka 32, sady pod sebou: sada 1 (128 znaků) má řádky 0 až 3, sada 2 začíná řádkem 4 */
    cw_focus_sheet_at(0, 4);
    TEST_ASSERT_EQUAL_INT(128, t->sel_first);
    restore_scope("cg.restore_char");
    TEST_ASSERT_EQUAL_INT(1, s_ovr_calls);
    TEST_ASSERT_EQUAL_UINT(1, cg_charset_count(&s_ovr_set));
    TEST_ASSERT_TRUE(cg_charset_has(&s_ovr_set, 128));
    const uint8_t want[8] = {0xD0, 0xD1, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, &s_ovr_data[128 * 8], 8);
    /* znak 0 sady 1 se nezměnil */
    TEST_ASSERT_EACH_EQUAL_HEX8(0x33, s_ovr_data, 8);
}

/** @brief Krok undo cizího cíle (CG-RAM) nad snímkem MZ-700 s RAM karty: undo zakázané, Ctrl+Z nic nezapíše. */
static void test_undo_foreign_target(void)
{
    select_41_42();
    cw_key_mod(ImGuiKey_Delete, false, false);
    TEST_ASSERT_EQUAL_UINT(1, cg_view_ui_test_state()->undo_count);
    snap_mz700_editable();
    cg_view_ui_opts()->source = CG_SOURCE_PCG700_RAM;
    cw_focus_sheet_at(0, 0);
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_EQUAL_INT(0, s_ovr_calls);
    TEST_ASSERT_EQUAL_UINT(1, cg_view_ui_test_state()->undo_count);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    TEST_ASSERT_EQUAL_STRING("The last change belongs to another source.", cg_view_ui_test_state()->status_text);
}

/**
 * @brief Jeden snímek s oknem přes lepidlo a pevnou velikostí okna.
 * @param w Šířka okna.
 * @param h Výška okna.
 */
static void frame_sized(float w, float h)
{
    ImGui::NewFrame();
    ImGui::SetWindowSize("###cg_editor", ImVec2(w, h));
    if (s_cw_open) cg_window_render(&s_cw_open);
    ImGui::EndFrame();
}

/** @brief Řada 1 lišty při šířce okna 820 (s tlačítkem Restore from CG-ROM) nepřeteče: skupiny se nepřekrývají a nejdou přes okraj. */
static void test_row1_fits_820(void)
{
    cw_frames(2);
    for (int i = 0; i < 4; i++) frame_sized(820.0f, 760.0f);
    const ImVec4 src = ui_test_rect("cg.source");
    const ImVec4 rst = ui_test_rect("cg.restore");
    const ImVec4 exp = ui_test_rect("cg.export");
    ImGuiWindow *w = cw_window();
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_TRUE(rst.z > rst.x && exp.z > exp.x);
    TEST_ASSERT_TRUE_MESSAGE(src.z <= rst.x, "-- Source and Restore from CG-ROM do not overlap");
    TEST_ASSERT_TRUE_MESSAGE(exp.z <= w->Pos.x + w->Size.x, "-- Export PNG... stays inside the window");
}

/* ================================================================
 * Plátno a nástroje
 * ================================================================ */

/**
 * @brief Vybere obdélník pozic archu v pohledu Sheet a přepne na plátno.
 *
 * Před klikem počká 30 snímků: dva kliky testu na tentýž znak by jinak byly dvojklik.
 */
static void canvas_select(unsigned c0, unsigned r0, unsigned c1, unsigned r1)
{
    cg_view_ui_opts()->view = CG_VIEW_SHEET;
    cw_frames(30);
    if (c0 == c1 && r0 == r1) cw_click_at(cw_cell_center(c0, r0));
    else cw_drag(cw_cell_center(c0, r0), cw_cell_center(c1, r1));
    cg_view_ui_opts()->view = CG_VIEW_CANVAS;
    cw_frames(3);
}

/** @brief Střed bodu (x, y) plátna na obrazovce (značka "cg.canvas" a háček cnv_px). */
static ImVec2 dot(int x, int y)
{
    const ImVec4 r = ui_test_rect("cg.canvas");
    const float px = (float)cg_view_ui_test_state()->cnv_px;
    return ImVec2(r.x + ((float)x + 0.5f) * px, r.y + ((float)y + 0.5f) * px);
}

/** @brief Myš na bod a jeden snímek. */
static void mouse_to(ImVec2 p)
{
    ImGui::GetIO().AddMousePosEvent(p.x, p.y);
    cw_frame();
}

/** @brief Stisk nebo puštění tlačítka myši a jeden snímek. */
static void mouse_button(int button, bool down)
{
    ImGui::GetIO().AddMouseButtonEvent(button, down);
    cw_frame();
}

/** @brief Tažení tlačítkem z bodu a do bodu b (stisk, přesun, puštění), pak myš pryč. */
static void drag_button(ImVec2 a, ImVec2 b, int button)
{
    mouse_to(a);
    mouse_button(button, true);
    mouse_to(b);
    mouse_button(button, false);
    cw_frames(2);
    cw_mouse_away();
}

/** @brief Vynuluje znaky 41h a 42h v CG-RAM jádra. */
static void clear_41_42(void)
{
    static const uint8_t z[16] = {0};
    cw_core_cgram_set(CH41, z, 16);
}

/** @brief Přepnutí na plátno segmentem, dvojklikem a Enter; výběr 2 x 2 dá plátno 2 x 2, výběr 9 x 1 žádné. */
static void test_canvas_switch(void)
{
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(CG_VIEW_SHEET, t->view);
    const ImVec4 r = ui_test_rect("cg.view");
    TEST_ASSERT_TRUE(r.z > r.x);
    /* přepínač Sheet | Canvas | Screen: prostřední segment je Canvas */
    cw_click_at(ImVec2(r.x + (r.z - r.x) * 0.5f, (r.y + r.w) * 0.5f));
    TEST_ASSERT_EQUAL_INT(CG_VIEW_CANVAS, t->view);
    cw_click_at(ImVec2(r.x + (r.z - r.x) * (1.0f / 6.0f), (r.y + r.w) * 0.5f));
    TEST_ASSERT_EQUAL_INT(CG_VIEW_SHEET, t->view);

    /* dvojklik na znak */
    cw_frames(30);
    const ImVec2 p = cw_cell_center(1, 2);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    cw_frame();
    for (int i = 0; i < 2; i++) {
        mouse_button(0, true);
        mouse_button(0, false);
    }
    cw_frames(2);
    cw_mouse_away();
    TEST_ASSERT_EQUAL_INT(CG_VIEW_CANVAS, t->view);
    TEST_ASSERT_EQUAL_INT(1, t->cnv_w);

    /* Enter v archu */
    cg_view_ui_opts()->view = CG_VIEW_SHEET;
    cw_focus_sheet_at(0, 0);
    cw_key_mod(ImGuiKey_Enter, false, false);
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(CG_VIEW_CANVAS, t->view);

    canvas_select(0, 0, 1, 1);
    TEST_ASSERT_EQUAL_INT(2, t->cnv_w);
    TEST_ASSERT_EQUAL_INT(2, t->cnv_h);
    TEST_ASSERT_TRUE(t->cnv_px >= 1);
    canvas_select(0, 0, 8, 0);
    TEST_ASSERT_EQUAL_INT(0, t->cnv_w);
    TEST_ASSERT_EQUAL_INT(0, t->cnv_h);
}

/** @brief Tah tužkou přes tři body: body jsou ve VRAM už během tahu, po puštění jeden krok undo, Ctrl+Z vrátí celý tah. */
static void test_pencil_stroke_live(void)
{
    clear_41_42();
    canvas_select(1, 2, 1, 2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1, t->cnv_w);
    mouse_to(dot(1, 1));
    mouse_button(0, true);
    TEST_ASSERT_EQUAL_HEX8(0x02, g_memory.VRAM[CH41 + 1]);
    TEST_ASSERT_TRUE(t->cnv_busy);
    mouse_to(dot(2, 1));
    TEST_ASSERT_EQUAL_HEX8(0x06, g_memory.VRAM[CH41 + 1]);
    mouse_to(dot(3, 1));
    TEST_ASSERT_EQUAL_HEX8(0x0E, g_memory.VRAM[CH41 + 1]);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    mouse_button(0, false);
    cw_frames(2);
    TEST_ASSERT_FALSE(t->cnv_busy);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    cw_mouse_away();
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
}

/** @brief Pravé tlačítko tužky maže; guma maže oběma tlačítky. */
static void test_pencil_right_and_eraser(void)
{
    const uint8_t full[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    cw_core_cgram_set(CH41, full, 8);
    canvas_select(1, 2, 1, 2);
    drag_button(dot(0, 0), dot(2, 0), 1);
    TEST_ASSERT_EQUAL_HEX8(0xF8, g_memory.VRAM[CH41]);
    cw_click_mark("cg.tool_eraser");
    TEST_ASSERT_EQUAL_INT(CG_TOOL_ERASER, cg_view_ui_test_state()->cnv_tool);
    drag_button(dot(0, 1), dot(1, 1), 0);
    TEST_ASSERT_EQUAL_HEX8(0xFC, g_memory.VRAM[CH41 + 1]);
    drag_button(dot(0, 2), dot(0, 2), 1);
    TEST_ASSERT_EQUAL_HEX8(0xFE, g_memory.VRAM[CH41 + 2]);
    TEST_ASSERT_EQUAL_UINT(3, cg_view_ui_test_state()->undo_count);
}

/** @brief Tah přes hranici dvou znaků plátna změní oba a zapíše je jedním příkazem za snímek. */
static void test_stroke_across_chars(void)
{
    clear_41_42();
    canvas_select(1, 2, 2, 2);
    mouse_to(dot(6, 0));
    mouse_button(0, true);
    const unsigned calls = cg_window_test_write_calls();
    mouse_to(dot(9, 0));
    TEST_ASSERT_EQUAL_UINT(calls + 1u, cg_window_test_write_calls());
    TEST_ASSERT_EQUAL_HEX8(0xC0, g_memory.VRAM[CH41]);
    TEST_ASSERT_EQUAL_HEX8(0x03, g_memory.VRAM[CH42]);
    mouse_button(0, false);
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(1, cg_view_ui_test_state()->undo_count);
}

/** @brief Výplň uzavřené oblasti levým tlačítkem; pravým vyplní pozadím. */
static void test_fill_tool(void)
{
    const uint8_t box[8] = {0x3F, 0x21, 0x21, 0x21, 0x21, 0x3F, 0x00, 0x00};
    cw_core_cgram_set(CH41, box, 8);
    canvas_select(1, 2, 1, 2);
    cw_click_mark("cg.tool_fill");
    drag_button(dot(2, 2), dot(2, 2), 0);
    const uint8_t filled[8] = {0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x00, 0x00};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(filled, &g_memory.VRAM[CH41], 8);
    TEST_ASSERT_EQUAL_UINT(1, cg_view_ui_test_state()->undo_count);
    drag_button(dot(2, 2), dot(2, 2), 1);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
}

/** @brief Obdélník a čára tažením: paměť se mění až po puštění; Shift = plný; Esc náhled zruší a okno zůstane. */
static void test_rect_and_line_tools(void)
{
    clear_41_42();
    canvas_select(1, 2, 1, 2);
    cw_click_mark("cg.tool_rect");
    mouse_to(dot(1, 1));
    mouse_button(0, true);
    mouse_to(dot(4, 3));
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    TEST_ASSERT_TRUE(cg_view_ui_test_state()->cnv_busy);
    mouse_button(0, false);
    cw_frames(2);
    const uint8_t rect[8] = {0x00, 0x1E, 0x12, 0x1E, 0x00, 0x00, 0x00, 0x00};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(rect, &g_memory.VRAM[CH41], 8);

    /* plný obdélník: Shift při puštění */
    clear_41_42();
    cw_frames(2);
    mouse_to(dot(1, 1));
    mouse_button(0, true);
    mouse_to(dot(4, 3));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    cw_frame();
    mouse_button(0, false);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    cw_frames(2);
    const uint8_t frect[8] = {0x00, 0x1E, 0x1E, 0x1E, 0x00, 0x00, 0x00, 0x00};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(frect, &g_memory.VRAM[CH41], 8);

    /* čára */
    clear_41_42();
    cw_frames(2);
    cw_click_mark("cg.tool_line");
    drag_button(dot(0, 0), dot(7, 3), 0);
    const uint8_t line[8] = {0x03, 0x0C, 0x30, 0xC0, 0, 0, 0, 0};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(line, &g_memory.VRAM[CH41], 8);

    /* Esc během tažení: náhled zrušen, nic se nezapíše, okno zůstane otevřené */
    clear_41_42();
    cw_frames(2);
    const unsigned undo = cg_view_ui_test_state()->undo_count;
    mouse_to(dot(0, 0));
    mouse_button(0, true);
    mouse_to(dot(5, 5));
    cw_escape();
    TEST_ASSERT_TRUE(s_cw_open);
    mouse_button(0, false);
    cw_frames(2);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    TEST_ASSERT_EQUAL_UINT(undo, cg_view_ui_test_state()->undo_count);
    TEST_ASSERT_FALSE(cg_view_ui_test_state()->cnv_busy);
}

/** @brief Tah, přepnutí na Sheet s drženým tlačítkem: jeden krok undo, po puštění žádný další zápis, Ctrl+Z vrátí tah. */
static void test_stroke_hidden_canvas(void)
{
    clear_41_42();
    canvas_select(1, 2, 1, 2);
    mouse_to(dot(0, 0));
    mouse_button(0, true);
    mouse_to(dot(3, 0));
    TEST_ASSERT_EQUAL_HEX8(0x0F, g_memory.VRAM[CH41]);
    cg_view_ui_opts()->view = CG_VIEW_SHEET;
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    TEST_ASSERT_FALSE(t->cnv_busy);
    const unsigned calls = cg_window_test_write_calls();
    mouse_to(dot(5, 5));
    mouse_button(0, false);
    cw_frames(3);
    TEST_ASSERT_EQUAL_UINT(calls, cg_window_test_write_calls());
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    cw_mouse_away();
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
}

/** @brief Zápis selže uprostřed tahu: krok undo nese jen zapsané body, Ctrl+Z bez konfliktu je vrátí, další pohyb nic nezapíše. */
static void test_stroke_write_fails(void)
{
    clear_41_42();
    canvas_select(1, 2, 1, 2);
    cg_window_test_write_fail_from(3);
    mouse_to(dot(0, 0));
    mouse_button(0, true); /* zápis 1 */
    mouse_to(dot(1, 0));   /* zápis 2 */
    TEST_ASSERT_EQUAL_HEX8(0x03, g_memory.VRAM[CH41]);
    mouse_to(dot(2, 0)); /* zápis 3 selže */
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_HEX8(0x03, g_memory.VRAM[CH41]);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_ERROR, t->status_tone);
    cg_window_test_write_fail_from(0);
    const unsigned calls = cg_window_test_write_calls();
    mouse_to(dot(4, 0)); /* tlačítko stále držené: nic */
    TEST_ASSERT_EQUAL_UINT(calls, cg_window_test_write_calls());
    TEST_ASSERT_EQUAL_HEX8(0x03, g_memory.VRAM[CH41]);
    mouse_button(0, false);
    cw_frames(2);
    cw_mouse_away();
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    TEST_ASSERT_NOT_EQUAL(UI_STATUS_WARN, t->status_tone);
}

/**
 * @brief Neplatná poloha myši (myš mimo okna aplikace) během tahu: bod se nepočítá, tah nekreslí čáru k obřím
 *        souřadnicím; po návratu na týž bod a puštění zůstane jen původní bod a jeden krok undo.
 */
static void test_stroke_invalid_mouse_pos(void)
{
    clear_41_42();
    canvas_select(1, 2, 1, 2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    mouse_to(dot(1, 1));
    mouse_button(0, true);
    TEST_ASSERT_EQUAL_HEX8(0x02, g_memory.VRAM[CH41 + 1]);
    ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    cw_frame();
    cw_frame();
    TEST_ASSERT_TRUE(t->cnv_busy);
    TEST_ASSERT_EQUAL_INT(-1, t->cnv_hover_x);
    mouse_to(dot(1, 1));
    mouse_button(0, false);
    cw_frames(2);
    const uint8_t want[8] = {0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, &g_memory.VRAM[CH41], 8);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
}

/** @brief Freeze nad plátnem: nástroje zakázané, klik nic nezapíše. */
static void test_canvas_freeze(void)
{
    clear_41_42();
    canvas_select(1, 2, 1, 2);
    cw_click_mark("cg.freeze");
    TEST_ASSERT_TRUE(cg_view_ui_test_state()->frozen);
    const unsigned calls = cg_window_test_write_calls();
    drag_button(dot(1, 1), dot(4, 1), 0);
    TEST_ASSERT_EQUAL_UINT(calls, cg_window_test_write_calls());
    TEST_ASSERT_TRUE(cgram_blank(CH41));
    TEST_ASSERT_EQUAL_UINT(0, cg_view_ui_test_state()->undo_count);
    TEST_ASSERT_EQUAL_INT(3, cg_view_ui_test_state()->edit_blocked);
}

/** @brief Kolikrát globální zkratky viděly písmeno nástroje. */
static int s_glob_letters = 0;
/** @brief Kolikrát globální zkratky viděly šipku. */
static int s_glob_arrows = 0;

/** @brief Globální zkratky testu: počítají stisky písmen nástrojů a šipek, které okno nezamklo. */
static void global_keys(void)
{
    static const ImGuiKey letters[5] = {ImGuiKey_B, ImGuiKey_E, ImGuiKey_L, ImGuiKey_U, ImGuiKey_G};
    for (ImGuiKey k : letters)
        if (ImGui::IsKeyPressed(k, false)) s_glob_letters++;
    static const ImGuiKey arrows[4] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
    for (ImGuiKey k : arrows)
        if (ImGui::IsKeyPressed(k, false)) s_glob_arrows++;
}

/** @brief Globální zkratky testu: počítají stisky klávesy F, kterou okno nezamklo (do @ref s_glob_letters). */
static void global_f_key(void)
{
    if (ImGui::IsKeyPressed(ImGuiKey_F, false)) s_glob_letters++;
}

/** @brief Klávesy B, E, L, U, G volí nástroj; šipky posunou výběr, fokus zůstane v okně; vyřízené klávesy nedojdou ke globálním zkratkám. */
static void test_canvas_keys(void)
{
    canvas_select(1, 2, 1, 2);
    s_glob_letters = s_glob_arrows = 0;
    ui_window_set_global_shortcuts(global_keys);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    static const struct {
        ImGuiKey key;
        int tool;
    } k_keys[5] = {{ImGuiKey_E, CG_TOOL_ERASER}, {ImGuiKey_L, CG_TOOL_LINE}, {ImGuiKey_U, CG_TOOL_RECT}, {ImGuiKey_G, CG_TOOL_FILL}, {ImGuiKey_B, CG_TOOL_PENCIL}};
    for (int i = 0; i < 5; i++) {
        cw_key_mod(k_keys[i].key, false, false);
        TEST_ASSERT_EQUAL_INT(k_keys[i].tool, t->cnv_tool);
    }
    cw_key_mod(ImGuiKey_RightArrow, false, false);
    cw_frame();
    TEST_ASSERT_EQUAL_INT(0x42, t->sel_first);
    cw_key_mod(ImGuiKey_DownArrow, false, true);
    cw_frame();
    TEST_ASSERT_EQUAL_INT(2, t->sel_count);
    TEST_ASSERT_EQUAL_INT(1, t->cnv_w);
    TEST_ASSERT_EQUAL_INT(2, t->cnv_h);
    ui_window_set_global_shortcuts(NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_glob_letters, "-- the tool letters are consumed by the window");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_glob_arrows, "-- the arrows are consumed by the canvas");
    ImGuiWindow *nav = GImGui->NavWindow;
    TEST_ASSERT_NOT_NULL(nav);
    TEST_ASSERT_TRUE_MESSAGE(nav->RootWindow == cw_window(), "-- the focus stays in the window");
}

/** @brief Klávesa F v pohledu Canvas zmrazí a zase uvolní pohled (jako v pohledu Sheet); ke globálním zkratkám nedojde. */
static void test_canvas_freeze_key(void)
{
    canvas_select(1, 2, 1, 2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1, t->cnv_w);
    TEST_ASSERT_FALSE(t->frozen);
    s_glob_letters = 0;
    ui_window_set_global_shortcuts(global_f_key);
    cw_key_mod(ImGuiKey_F, false, false);
    cw_frame();
    TEST_ASSERT_TRUE(t->frozen);
    TEST_ASSERT_EQUAL_INT(3, t->edit_blocked);
    TEST_ASSERT_EQUAL_INT(CG_VIEW_CANVAS, t->view);
    cw_key_mod(ImGuiKey_F, false, false);
    cw_frame();
    TEST_ASSERT_FALSE(t->frozen);
    TEST_ASSERT_EQUAL_INT(0, t->edit_blocked);
    ui_window_set_global_shortcuts(NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_glob_letters, "-- F is consumed by the window");
}

/** @brief Písmena nástrojů při zakázané editaci (Freeze): nástroj se nezmění, klávesa se zamkne a stavový řádek řekne důvod. */
static void test_canvas_tool_keys_blocked(void)
{
    canvas_select(1, 2, 1, 2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    cw_click_mark("cg.freeze");
    TEST_ASSERT_EQUAL_INT(3, t->edit_blocked);
    const int tool = t->cnv_tool;
    s_glob_letters = s_glob_arrows = 0;
    ui_window_set_global_shortcuts(global_keys);
    static const ImGuiKey letters[5] = {ImGuiKey_B, ImGuiKey_E, ImGuiKey_L, ImGuiKey_U, ImGuiKey_G};
    for (ImGuiKey k : letters) {
        cw_key_mod(k, false, false);
        TEST_ASSERT_EQUAL_INT(tool, t->cnv_tool);
    }
    ui_window_set_global_shortcuts(NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_glob_letters, "-- the tool letters are consumed even when editing is blocked");
    TEST_ASSERT_EQUAL_INT(UI_STATUS_WARN, t->status_tone);
    TEST_ASSERT_EQUAL_STRING("Unfreeze the view to edit.", t->status_text);
}

/** @brief Shift + klik ve zmenšeném archu rozšíří výběr (kotva zůstane); Ctrl + kolečko nad plátnem mění zvětšení. */
static void test_mini_sheet_and_wheel(void)
{
    canvas_select(0, 0, 0, 0);
    const ImVec4 r = ui_test_rect("cg.mini");
    TEST_ASSERT_TRUE(r.z > r.x);
    const float cw = (r.z - r.x) / 32.0f;
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Shift, true);
    cw_frame();
    cw_click_at(ImVec2(r.x + 2.5f * cw, r.y + 1.5f * cw));
    io.AddKeyEvent(ImGuiMod_Shift, false);
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(0, t->sel_col0);
    TEST_ASSERT_EQUAL_UINT(0, t->sel_row0);
    TEST_ASSERT_EQUAL_UINT(2, t->sel_col1);
    TEST_ASSERT_EQUAL_UINT(1, t->sel_row1);
    TEST_ASSERT_EQUAL_INT(3, t->cnv_w);
    TEST_ASSERT_EQUAL_INT(2, t->cnv_h);
    /* klik bez Shift vybere jediný znak */
    cw_frames(30);
    cw_click_at(ImVec2(r.x + 5.5f * cw, r.y + 0.5f * cw));
    TEST_ASSERT_EQUAL_INT(5, t->sel_first);
    TEST_ASSERT_EQUAL_INT(1, t->sel_count);

    TEST_ASSERT_EQUAL_INT(0, cg_view_ui_opts()->cnv_zoom);
    cw_wheel_at(dot(3, 3), 1.0f);
    TEST_ASSERT_EQUAL_INT(1, cg_view_ui_opts()->cnv_zoom);
    cw_wheel_at(dot(3, 3), -1.0f);
    TEST_ASSERT_EQUAL_INT(0, cg_view_ui_opts()->cnv_zoom);
}

/** @brief Volby plátna v INI: sběr do prvků a přenesení hodnot prvků do voleb. */
static void test_canvas_ini(void)
{
    imgui_cg_window_cfg_init();
    CFGMOD *cmod = cfgroot_get_module_by_name(g_cfgmain, (char *)"CG_EDITOR_UI");
    TEST_ASSERT_NOT_NULL(cmod);
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    o->view = CG_VIEW_CANVAS;
    o->cnv_zoom = 5;
    o->cnv_grid = 0;
    o->cnv_tool = CG_TOOL_RECT;
    cfgmodule_collect(cmod, CFGOWNER_ALL);
    TEST_ASSERT_EQUAL_UINT(CG_VIEW_CANVAS, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"view"));
    TEST_ASSERT_EQUAL_UINT(5, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"cnv_zoom"));
    TEST_ASSERT_EQUAL_INT(0, cfgmodule_get_element_bool_value_by_name(cmod, (char *)"cnv_grid"));
    TEST_ASSERT_EQUAL_UINT(CG_TOOL_RECT, cfgmodule_get_element_unsigned_value_by_name(cmod, (char *)"cnv_tool"));
    cfgelement_set_unsigned_value(cfgmodule_get_element_by_name(cmod, (char *)"cnv_zoom"), 2);
    cfgelement_set_unsigned_value(cfgmodule_get_element_by_name(cmod, (char *)"cnv_tool"), CG_TOOL_FILL);
    cfgelement_set_unsigned_value(cfgmodule_get_element_by_name(cmod, (char *)"view"), CG_VIEW_SHEET);
    cfgmodule_propagate(cmod);
    TEST_ASSERT_EQUAL_INT(2, o->cnv_zoom);
    TEST_ASSERT_EQUAL_INT(CG_TOOL_FILL, o->cnv_tool);
    TEST_ASSERT_EQUAL_INT(CG_VIEW_SHEET, o->view);
}

/** @brief Pohled Canvas: okno 1920 x 1040 bez posuvníku; řada 2 při šířce 820 se zalomí a nepřeteče. */
static void test_canvas_layout(void)
{
    cw_test_teardown();
    cw_test_setup_size(1920.0f, 1040.0f);
    canvas_select(0, 0, 3, 3);
    cw_frames(3);
    ImGuiWindow *w = cw_window();
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, w->ScrollMax.y);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, w->ScrollMax.x);
    TEST_ASSERT_EQUAL_INT(4, cg_view_ui_test_state()->cnv_w);
    for (int i = 0; i < 4; i++) frame_sized(820.0f, 760.0f);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->row2_end_x > 0.0f);
    TEST_ASSERT_TRUE_MESSAGE(t->row2_max_x <= t->row2_end_x + 0.5f, "-- canvas row 2 fits into 820 px");
}

/** @brief Snímek MZ-700 a náhrada zápisu: tah nad znakem RAM karty volá náhradu s množinou {0}. */
static void test_mz700_canvas_stroke(void)
{
    snap_mz700_editable();
    memset(s_cw_snap.src[CG_SOURCE_PCG700_RAM].data, 0x00, 2048);
    cg_view_ui_opts()->source = CG_SOURCE_PCG700_RAM;
    canvas_select(0, 0, 0, 0);
    TEST_ASSERT_EQUAL_INT(1, cg_view_ui_test_state()->cnv_w);
    drag_button(dot(0, 0), dot(2, 0), 0);
    TEST_ASSERT_TRUE(s_ovr_calls >= 1);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_PCG700_RAM, s_ovr_src);
    TEST_ASSERT_EQUAL_UINT(1, cg_charset_count(&s_ovr_set));
    TEST_ASSERT_TRUE(cg_charset_has(&s_ovr_set, 0));
    TEST_ASSERT_EQUAL_HEX8(0x07, s_ovr_data[0]);
}

/* ================================================================
 * Transformace, schránka okna, prohození
 * ================================================================ */

/** @brief Nesymetrický vzor znaku: body (0, 0), (1, 0), (2, 0) a (0, 1) (levý bod = bit 0). */
static const uint8_t k_pat[8] = {0x07, 0x01, 0, 0, 0, 0, 0, 0};

/** @brief Zapíše vzor k_pat do znaku 41h a vybere ho (pohled Sheet, arch má fokus). */
static void pattern_41_selected(void)
{
    cw_core_cgram_set(CH41, k_pat, 8);
    cg_view_ui_opts()->view = CG_VIEW_SHEET;
    cw_focus_sheet_at(1, 2);
    TEST_ASSERT_EQUAL_INT(0x41, cg_view_ui_test_state()->sel_first);
}

/** @brief Každé tlačítko úprav jednou nad vzorem: bajty v CG-RAM, jeden krok undo, Ctrl+Z vrátí vzor. */
static void test_xform_buttons(void)
{
    static const struct {
        const char *mark;
        uint8_t want[8];
    } k_ops[9] = {
        {"cg.flip_h", {0xE0, 0x80, 0, 0, 0, 0, 0, 0}},
        {"cg.flip_v", {0, 0, 0, 0, 0, 0, 0x01, 0x07}},
        {"cg.rotate", {0xC0, 0x80, 0x80, 0, 0, 0, 0, 0}},
        {"cg.shift_left", {0x83, 0x80, 0, 0, 0, 0, 0, 0}},
        {"cg.shift_right", {0x0E, 0x02, 0, 0, 0, 0, 0, 0}},
        {"cg.shift_up", {0x01, 0, 0, 0, 0, 0, 0, 0x07}},
        {"cg.shift_down", {0, 0x07, 0x01, 0, 0, 0, 0, 0}},
        {"cg.invert", {0xF8, 0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
        {"cg.clear", {0, 0, 0, 0, 0, 0, 0, 0}},
    };
    pattern_41_selected();
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    for (int i = 0; i < 9; i++) {
        cw_click_mark(k_ops[i].mark);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(k_ops[i].want, &g_memory.VRAM[CH41], 8, k_ops[i].mark);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(1, t->undo_count, k_ops[i].mark);
        cw_key_mod(ImGuiKey_Z, true, false);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(k_pat, &g_memory.VRAM[CH41], 8, k_ops[i].mark);
        TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    }
}

/** @brief Klávesy úprav v pohledu Canvas: H, V, R, Ctrl+I, Delete, Ctrl + šipky (bod vypadne a vrátí se z druhé strany). */
static void test_xform_keys_canvas(void)
{
    static const struct {
        ImGuiKey key;
        bool ctrl;
        uint8_t want[8];
    } k_keys[8] = {
        {ImGuiKey_H, false, {0xE0, 0x80, 0, 0, 0, 0, 0, 0}},
        {ImGuiKey_V, false, {0, 0, 0, 0, 0, 0, 0x01, 0x07}},
        {ImGuiKey_R, false, {0xC0, 0x80, 0x80, 0, 0, 0, 0, 0}},
        {ImGuiKey_I, true, {0xF8, 0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}},
        {ImGuiKey_Delete, false, {0, 0, 0, 0, 0, 0, 0, 0}},
        {ImGuiKey_LeftArrow, true, {0x83, 0x80, 0, 0, 0, 0, 0, 0}},
        {ImGuiKey_UpArrow, true, {0x01, 0, 0, 0, 0, 0, 0, 0x07}},
        {ImGuiKey_DownArrow, true, {0, 0x07, 0x01, 0, 0, 0, 0, 0}},
    };
    cw_core_cgram_set(CH41, k_pat, 8);
    canvas_select(1, 2, 1, 2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    for (int i = 0; i < 8; i++) {
        cw_key_mod(k_keys[i].key, k_keys[i].ctrl, false);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(k_keys[i].want, &g_memory.VRAM[CH41], 8);
        TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
        cw_key_mod(ImGuiKey_Z, true, false);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(k_pat, &g_memory.VRAM[CH41], 8);
    }
    /* Ctrl + šipka posouvá obsah, ne výběr */
    TEST_ASSERT_EQUAL_INT(0x41, t->sel_first);
    TEST_ASSERT_EQUAL_INT(1, t->sel_count);
}

/** @brief Otočení výběru 2 x 1: tlačítko zakázané, R jen ohlásí důvod, nic se nezmění. */
static void test_rotate_needs_square(void)
{
    uint8_t orig[16];
    memcpy(orig, &g_memory.VRAM[CH41], 16);
    select_41_42();
    cw_click_mark("cg.rotate"); /* tlačítko je zakázané */
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, &g_memory.VRAM[CH41], 16);
    cw_key_mod(ImGuiKey_R, false, false);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, &g_memory.VRAM[CH41], 16);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_STRING("Rotation needs a square selection.", t->status_text);
}

/** @brief Ctrl+C a Ctrl+V jinam: shodné bajty, text Copy bytes ve schránce systému, výběr na vloženém obdélníku. */
static void test_copy_paste(void)
{
    pattern_41_selected();
    cw_key_mod(ImGuiKey_C, true, false);
    TEST_ASSERT_EQUAL_STRING("1:41: 07 01 00 00 00 00 00 00\n", s_cw_clipboard);
    cw_focus_sheet_at(16, 2); /* znak 50h */
    cw_key_mod(ImGuiKey_V, true, false);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(k_pat, &g_memory.VRAM[0x50u * 8u], 8);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(0x50, t->sel_first);
    TEST_ASSERT_EQUAL_INT(1, t->sel_count);
}

/** @brief Kopie ze zdroje CG-ROM a vložení do CG-RAM (tlačítky Copy a Paste). */
static void test_copy_cgrom_paste_cgram(void)
{
    const uint8_t rom_pat[8] = {0x11, 0x22, 0x44, 0x88, 0x88, 0x44, 0x22, 0x11};
    /* obě kopie CG-ROM jádra; úklid vrátí CG-ROM v cw_test_teardown() */
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(CH41, rom_pat, 8));
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_focus_sheet_at(1, 2);
    cw_click_mark("cg.copy");
    cg_view_ui_opts()->source = CG_SOURCE_CGRAM;
    cw_focus_sheet_at(0, 3); /* znak 60h */
    cw_click_mark("cg.paste");
    TEST_ASSERT_EQUAL_HEX8_ARRAY(rom_pat, &g_memory.VRAM[0x60u * 8u], 8);
    TEST_ASSERT_EQUAL_UINT(1, cg_view_ui_test_state()->undo_count);
}

/** @brief Kopie z regionu paměti s levým bodem v bitu 7 a vložení do CG-RAM: bajty bitově obrácené (obraz stejný). */
static void test_copy_raw_bit7_paste(void)
{
    static const uint8_t raw_pat[8] = {0x80, 0xC0, 0xE0, 0x01, 0x03, 0x00, 0x10, 0xFF};
    dbgapi_regions_refresh();
    st_REGION_DESC d;
    TEST_ASSERT_TRUE(dbgapi_regions_find_kind(REGION_KIND_RAM, 0, &d));
    TEST_ASSERT_EQUAL_INT(8, dbgapi_regions_write(d.id, 0x1200, raw_pat, 8));
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    o->source = CG_SOURCE_RAW;
    o->raw_kind = REGION_KIND_RAM;
    o->raw_sub_id = 0;
    o->raw_offset = 0x1200;
    o->raw_bit7 = 1;
    cw_focus_sheet_at(0, 0);
    cw_key_mod(ImGuiKey_C, true, false);
    o->source = CG_SOURCE_CGRAM;
    cw_focus_sheet_at(1, 2);
    cw_key_mod(ImGuiKey_V, true, false);
    const uint8_t want[8] = {0x01, 0x03, 0x07, 0x80, 0xC0, 0x00, 0x08, 0xFF};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, &g_memory.VRAM[CH41], 8);
}

/** @brief Vložení tvaru přes okraj archu nic nezmění a ohlásí důvod. */
static void test_paste_over_edge(void)
{
    select_41_42();
    cw_key_mod(ImGuiKey_C, true, false);
    uint8_t keep[8];
    memcpy(keep, &g_memory.VRAM[0x5Fu * 8u], 8);
    cw_focus_sheet_at(31, 2); /* znak 5Fh: poslední sloupec */
    cw_key_mod(ImGuiKey_V, true, false);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_HEX8_ARRAY(keep, &g_memory.VRAM[0x5Fu * 8u], 8);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_STRING("The copied characters do not fit into the sheet from here.", t->status_text);
}

/** @brief Prohození dvou znaků výběru tlačítkem Swap; jeden krok undo. */
static void test_swap_chars(void)
{
    uint8_t a[8], b[8];
    memcpy(a, &g_memory.VRAM[CH41], 8);
    memcpy(b, &g_memory.VRAM[CH42], 8);
    select_41_42();
    cw_click_mark("cg.swap");
    TEST_ASSERT_EQUAL_HEX8_ARRAY(b, &g_memory.VRAM[CH41], 8);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(a, &g_memory.VRAM[CH42], 8);
    TEST_ASSERT_EQUAL_UINT(1, cg_view_ui_test_state()->undo_count);
}

/** @brief Při Freeze kopie funguje (text i schránka okna) a vložení ne; po zrušení zmrazení vložení projde. */
static void test_freeze_copy_no_paste(void)
{
    pattern_41_selected();
    cw_click_mark("cg.freeze");
    TEST_ASSERT_TRUE(cg_view_ui_test_state()->frozen);
    cw_focus_sheet_at(1, 2);
    cw_key_mod(ImGuiKey_C, true, false);
    TEST_ASSERT_EQUAL_STRING("1:41: 07 01 00 00 00 00 00 00\n", s_cw_clipboard);
    uint8_t keep[8];
    memcpy(keep, &g_memory.VRAM[0x50u * 8u], 8);
    cw_focus_sheet_at(16, 2);
    cw_key_mod(ImGuiKey_V, true, false);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(keep, &g_memory.VRAM[0x50u * 8u], 8);
    TEST_ASSERT_EQUAL_STRING("Unfreeze the view to edit.", cg_view_ui_test_state()->status_text);
    cw_click_mark("cg.freeze");
    cw_focus_sheet_at(16, 2);
    cw_key_mod(ImGuiKey_V, true, false);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(k_pat, &g_memory.VRAM[0x50u * 8u], 8);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_write_cgram_chars);
    RUN_TEST(test_write_empty_and_readonly);
    RUN_TEST(test_write_fail_hook);
    RUN_TEST(test_delete_undo_redo);
    RUN_TEST(test_write_fail_no_undo);
    RUN_TEST(test_history_past_refuses);
    RUN_TEST(test_replay_pause_refusal_text);
    RUN_TEST(test_freeze_blocks_edit);
    RUN_TEST(test_raw_read_only);
    RUN_TEST(test_picture_mode_edit_allowed);
    RUN_TEST(test_undo_conflict_warns);
    RUN_TEST(test_restore_scopes);
    RUN_TEST(test_restore_empty_selection);
    RUN_TEST(test_copy_too_large_message);
    RUN_TEST(test_mz700_pcg_ram_edit);
    RUN_TEST(test_mz700_restore_set2);
    RUN_TEST(test_undo_foreign_target);
    RUN_TEST(test_row1_fits_820);
    RUN_TEST(test_canvas_switch);
    RUN_TEST(test_pencil_stroke_live);
    RUN_TEST(test_pencil_right_and_eraser);
    RUN_TEST(test_stroke_across_chars);
    RUN_TEST(test_fill_tool);
    RUN_TEST(test_rect_and_line_tools);
    RUN_TEST(test_stroke_hidden_canvas);
    RUN_TEST(test_stroke_write_fails);
    RUN_TEST(test_stroke_invalid_mouse_pos);
    RUN_TEST(test_canvas_freeze);
    RUN_TEST(test_canvas_keys);
    RUN_TEST(test_canvas_freeze_key);
    RUN_TEST(test_canvas_tool_keys_blocked);
    RUN_TEST(test_mini_sheet_and_wheel);
    RUN_TEST(test_canvas_ini);
    RUN_TEST(test_canvas_layout);
    RUN_TEST(test_mz700_canvas_stroke);
    RUN_TEST(test_xform_buttons);
    RUN_TEST(test_xform_keys_canvas);
    RUN_TEST(test_rotate_needs_square);
    RUN_TEST(test_copy_paste);
    RUN_TEST(test_copy_cgrom_paste_cgram);
    RUN_TEST(test_copy_raw_bit7_paste);
    RUN_TEST(test_paste_over_edge);
    RUN_TEST(test_swap_chars);
    RUN_TEST(test_freeze_copy_no_paste);
    return UNITY_END();
}
