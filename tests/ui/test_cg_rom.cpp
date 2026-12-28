/**
 * @file   test_cg_rom.cpp
 * @brief  Testy okna Character Generator: editace CG-ROM v běžícím stroji (skutečné jádro MZ-800).
 *
 * Zdroj CG-ROM je cílem editace jako CG-RAM: zápis jde přes lepidlo do regionu CG-ROM a jádro
 * mění obě kopie CG-ROM (paměť ROM pro procesor a data vykreslovače). Testy ověřují obě kopie
 * (cw_core_cgrom_byte()), krok undo, stav "CG-ROM modified" ve stavovém řádku (i u jiného
 * zdroje), pruhy upozornění 5 (MZ-800 z CG-ROM nekreslí) a 6 (MZ-700 s kreslením z karty
 * PCG-700), zákaz při Freeze, selhání zápisu, novou instalaci ROM a plnění stavu CG-ROM
 * v lepidle. Úklid CG-ROM dělá cw_test_teardown() (cw_core_cgrom_restore()).
 *
 * Nabídka CG-ROM: Revert selection a Revert everything (jen se zobrazeným zdrojem CG-ROM), Copy
 * to CG-RAM (krok undo patří CG-RAM, akce pruhu 5, zákaz při Freeze, MZ-700 bez položky), Save
 * as ROM, obraz uživatelské ROM 16 KB a Use as user-defined ROM (soubor v dočasném adresáři,
 * zásahy do ROM provede device_request_poll(); nastavení uživatelské ROM vrací tearDown()).
 *
 * Karta COMPARE: vestavěné varianty CG-ROM (i ve vývojovém režimu), předloha Installed ROM
 * u CG-RAM i při zmrazení, karta u zdroje CG-ROM, vestavěná varianta s jinou sadou a návrat
 * předlohy po změně zdroje na Memory region.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <string.h>

/* glib.h dřív než hlavičky jádra: ty ji vkládají uvnitř extern "C" (šablony C++ v glib) */
#include <glib.h>
#include <glib/gstdio.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "emulator/debugger/cg/cg_file.h"
#include "emulator/debugger/cg/cg_glyph.h"
#include "emulator/emulator.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/device_request.h"
#include "emulator/hw-generic/memory/memory.h"
#include "emulator/hw-generic/memory/rom.h"
#include "emulator/hw-generic/memory/rom_config.h"
#include "emulator/hw-generic/memory/rom_request.h"
#include "emulator/hw-generic/cmt/cmthack.h"

#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"

#include "cg_test_util.h"

/** @brief Offset znaku 41h první sady v CG-ROM. */
#define CH41 (0x41u * 8u)

void setUp(void)
{
    cw_test_setup();
}

static void ud_restore(void);

void tearDown(void)
{
    cw_test_teardown();
    /* nastavení uživatelské ROM až po vrácení CG-ROM (teardown přeinstaluje původní řádek) */
    ud_restore();
}

/** @brief Původní bajty znaku 41h (vestavěné pole nainstalované ROM). */
static void orig_41(uint8_t out[8])
{
    memcpy(out, &g_rom.cgrom_orig[CH41], 8);
}

/** @brief Bajty znaku 41h CG-ROM jádra (obě kopie musí být shodné). */
static void core_41(uint8_t out[8])
{
    for (unsigned i = 0; i < 8; i++) out[i] = cw_core_cgrom_byte(CH41 + i);
}

/** @brief Zdroj CG-ROM a výběr znaku 41h (sloupec 1, řádek 2 archu). */
static void cgrom_select_41(void)
{
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    cw_focus_sheet_at(1, 2);
}

/** @brief Delete nad znakem: obě kopie nuly, vestavěné pole ne, krok undo, stav upraveno; Ctrl+Z vše vrátí. */
static void test_delete_and_undo(void)
{
    uint8_t orig[8], now[8];
    const uint8_t zero[8] = {0};
    orig_41(orig);
    TEST_ASSERT_TRUE_MESSAGE(memcmp(orig, zero, 8) != 0, "-- character 41h of the installed ROM is not blank");
    cgrom_select_41();
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0, t->edit_blocked);
    cw_key_mod(ImGuiKey_Delete, false, false);
    core_41(now);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(zero, now, 8);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, &g_rom.cgrom_orig[CH41], 8);
    TEST_ASSERT_TRUE(rom_cgrom_is_modified());
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    TEST_ASSERT_TRUE(t->cgrom_modified);

    cw_key_mod(ImGuiKey_Z, true, false);
    cw_frames(2);
    core_41(now);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, now, 8);
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    TEST_ASSERT_TRUE(g_rom.cgrom == g_rom.cgrom_orig);
    TEST_ASSERT_FALSE(t->cgrom_modified);
}

/** @brief Myš na bod a jeden snímek. */
static void mouse_to(ImVec2 p)
{
    ImGui::GetIO().AddMousePosEvent(p.x, p.y);
    cw_frame();
}

/** @brief Stisk nebo puštění levého tlačítka a jeden snímek. */
static void mouse_left(bool down)
{
    ImGui::GetIO().AddMouseButtonEvent(0, down);
    cw_frame();
}

/** @brief Střed bodu (x, y) plátna na obrazovce (značka "cg.canvas" a háček cnv_px). */
static ImVec2 dot(int x, int y)
{
    const ImVec4 r = ui_test_rect("cg.canvas");
    const float px = (float)cg_view_ui_test_state()->cnv_px;
    return ImVec2(r.x + ((float)x + 0.5f) * px, r.y + ((float)y + 0.5f) * px);
}

/** @brief Tah tužkou na plátně CG-ROM mění obě kopie už během tahu; po puštění jeden krok undo. */
static void test_pencil_stroke(void)
{
    static const uint8_t zero[8] = {0};
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(CH41, zero, 8)); /* prázdný znak: tah je pak jednoznačný */
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cg_view_ui_opts()->view = CG_VIEW_SHEET;
    cw_frames(30);
    cw_click_at(cw_cell_center(1, 2));
    cg_view_ui_opts()->view = CG_VIEW_CANVAS;
    cw_frames(3);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1, t->cnv_w);
    mouse_to(dot(1, 1));
    mouse_left(true);
    TEST_ASSERT_EQUAL_HEX8(0x02, cw_core_cgrom_byte(CH41 + 1));
    mouse_to(dot(2, 1));
    TEST_ASSERT_EQUAL_HEX8(0x06, cw_core_cgrom_byte(CH41 + 1));
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    mouse_left(false);
    cw_frames(2);
    cw_mouse_away();
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_EQUAL_HEX8(0x00, cw_core_cgrom_byte(CH41 + 1));
}

/** @brief Pruh 5 u zdroje CG-ROM na MZ-800 (u CG-RAM ne); stav "CG-ROM modified" i po přepnutí na CG-RAM. */
static void test_notice_and_modified_everywhere(void)
{
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(5, t->notice);
    TEST_ASSERT_FALSE(t->cgrom_modified);
    cg_view_ui_opts()->source = CG_SOURCE_CGRAM;
    cw_frames(2);
    TEST_ASSERT_NOT_EQUAL(5, t->notice);

    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    cw_focus_sheet_at(1, 2);
    cw_key_mod(ImGuiKey_Delete, false, false);
    cw_frames(2);
    TEST_ASSERT_TRUE(t->cgrom_modified);
    cg_view_ui_opts()->source = CG_SOURCE_CGRAM;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGRAM, t->source);
    TEST_ASSERT_TRUE(t->cgrom_modified);
}

/** @brief Zdroj CG-ROM: editace povolená (0); Restore from CG-ROM je zakázané (nabídka se neotevře). */
static void test_restore_disabled_for_cgrom(void)
{
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    cgrom_select_41();
    TEST_ASSERT_EQUAL_INT(0, t->edit_blocked);
    cw_click_mark("cg.restore");
    cw_frames(1);
    TEST_ASSERT_EQUAL_INT(0, GImGui->OpenPopupStack.Size);
    TEST_ASSERT_EQUAL_UINT(0, cg_window_test_write_calls());
}

/** @brief Load characters do CG-ROM: 4096 B v obou kopiích, jeden krok undo; Ctrl+Z vrátí původní CG-ROM. */
static void test_load_into_cgrom(void)
{
    static uint8_t file[4096];
    for (unsigned i = 0; i < sizeof(file); i++) file[i] = (uint8_t)(i * 13u + 5u);
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    st_CG_TEST_LOAD o;
    memset(&o, 0, sizeof(o));
    o.count = 512;
    o.map = CG_FILE_MAP_LINEAR;
    TEST_ASSERT_EQUAL_INT(CG_FILE_OK, cg_view_ui_test_chars_load(file, sizeof(file), &o));
    for (unsigned i = 0; i < sizeof(file); i += 97) TEST_ASSERT_EQUAL_HEX8(file[i], cw_core_cgrom_byte(i));
    TEST_ASSERT_EQUAL_MEMORY(file, g_rom.cgrom, sizeof(file));
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(1, cg_view_ui_test_state()->undo_count);
    cw_key_mod(ImGuiKey_Z, true, false);
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
}

/** @brief Freeze: editace CG-ROM zakázaná (3), Delete nic nezapíše. */
static void test_freeze_blocks(void)
{
    uint8_t before[8], now[8];
    cgrom_select_41();
    cw_click_mark("cg.freeze");
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(3, t->edit_blocked);
    core_41(before);
    cw_key_mod(ImGuiKey_Delete, false, false);
    core_41(now);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(before, now, 8);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
}

/** @brief Zápis selže: obě kopie beze změny, žádný krok undo, chyba ve stavovém řádku. */
static void test_write_fails(void)
{
    uint8_t before[8], now[8];
    cgrom_select_41();
    core_41(before);
    cg_window_test_write_fail_from(1);
    cw_key_mod(ImGuiKey_Delete, false, false);
    core_41(now);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_HEX8_ARRAY(before, now, 8);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    TEST_ASSERT_EQUAL_STRING("Writing to the machine failed.", t->status_text);
}

/** @brief Jiný řádek ROM s vlastní CG-ROM (vestavěný, ne uživatelský), NULL = sestava ho nemá. */
static st_ROM_CONFIG_ROW *find_row_other_cgrom(const st_ROM_CONFIG_ROW *cur)
{
    for (st_ROM_CONFIG_ROW *r = g_rom_config->roms; r->type != ROM_CONFIG_TYPE_NONE; r++) {
        if (r->type != ROM_CONFIG_TYPE_ROM || !r->enabled) continue;
        if (r->flags & ROM_CONFIG_FLAG_USER_DEFINED) continue;
        if (!r->rom_cgrom || r == cur) continue;
        if (r->rom_cgrom == cur->rom_cgrom) continue;
        return r;
    }
    return NULL;
}

/**
 * @brief Nová instalace jiné ROM: snímek má nové jméno ROM a není upravený; Ctrl+Z starého kroku
 *        se provede s varováním o konfliktu a obě kopie zůstanou shodné.
 */
static void test_reinstall_other_rom(void)
{
    st_ROM_CONFIG_ROW *cur = g_rom.rom_cfg;
    st_ROM_CONFIG_ROW *other = find_row_other_cgrom(cur);
    if (!other) TEST_IGNORE_MESSAGE("no other predefined ROM with its own CG-ROM in this build");
    cgrom_select_41();
    cw_key_mod(ImGuiKey_Delete, false, false);
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->cgrom_modified);

    rom_reinstall(other);
    const st_CG_SNAPSHOT *s = cg_window_test_fill();
    TEST_ASSERT_EQUAL_STRING(other->description, s->rom_name);
    TEST_ASSERT_FALSE(s->cgrom_modified);
    cw_frames(2);
    TEST_ASSERT_FALSE(t->cgrom_modified);

    cw_key_mod(ImGuiKey_Z, true, false);
    cw_frames(2);
    for (unsigned i = 0; i < 8; i++) (void)cw_core_cgrom_byte(CH41 + i);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_WARN, t->status_tone);
}

/** @brief [náhrada zápisu] Počet volání. */
static int s_ovr_calls;
/** @brief [náhrada zápisu] Zdroj posledního volání. */
static int s_ovr_src;

/** @brief Náhrada zápisu lepidla pro ručně složený snímek: zapamatuje si zdroj, vždy uspěje. */
static bool write_override(en_CG_SOURCE src, const uint8_t *data, unsigned bytes, const st_CG_CHARSET *chars)
{
    (void)data;
    (void)bytes;
    (void)chars;
    s_ovr_calls++;
    s_ovr_src = (int)src;
    return true;
}

/** @brief Ručně složený snímek MZ-700: CG-ROM se edituje, pruh 5 ne; s kreslením z karty PCG-700 pruh 6. */
static void test_mz700_snapshot(void)
{
    cw_snap_mz700();
    s_cw_snap.src[CG_SOURCE_CGROM].writable = true;
    s_ovr_calls = 0;
    s_ovr_src = -1;
    cg_window_test_write_override(write_override);
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0, t->edit_blocked);
    TEST_ASSERT_EQUAL_INT(0, t->notice);
    cw_focus_sheet_at(1, 2);
    cw_key_mod(ImGuiKey_Delete, false, false);
    TEST_ASSERT_EQUAL_INT(1, s_ovr_calls);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGROM, s_ovr_src);

    s_cw_snap.pcg700_connected = true;
    s_cw_snap.pcg700_display = true;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(6, t->notice);
    cg_window_test_write_override(NULL);
}

/** @brief Lepidlo po zápisu do CG-ROM: původní CG-ROM, příznak úpravy, jméno ROM; zámek po plnění volný. */
static void test_glue_fill(void)
{
    uint8_t orig[8];
    orig_41(orig);
    uint8_t data[8];
    for (unsigned i = 0; i < 8; i++) data[i] = (uint8_t)~orig[i];
    const st_CG_SNAPSHOT *s = cg_window_test_fill();
    TEST_ASSERT_TRUE(s->cgrom_orig_valid);
    TEST_ASSERT_FALSE(s->cgrom_modified);
    TEST_ASSERT_FALSE(s->cgrom_drawn);
    TEST_ASSERT_TRUE(s->rom_name[0] != 0);
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(CH41, data, 8));
    s = cg_window_test_fill();
    TEST_ASSERT_FALSE(device_state_lock_held());
    TEST_ASSERT_TRUE(s->cgrom_orig_valid);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(orig, &s->cgrom_orig[CH41], 8);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(data, &s->src[CG_SOURCE_CGROM].data[CH41], 8);
    TEST_ASSERT_TRUE(s->cgrom_modified);
    TEST_ASSERT_TRUE(s->src[CG_SOURCE_CGROM].writable);
}

/* ================================================================
 * Nabídka CG-ROM
 * ================================================================ */

/** @brief Klik na bod (pohyb, stisk, puštění) bez úklidu myši; popup nad oknem zůstane, jak ho klik nechá. */
static void click_rect(const char *mark)
{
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

/**
 * @brief Zavře nabídku, kterou klik na zakázanou položku nechal otevřenou (Esc); potvrzovací modál nechá.
 *
 * Bez toho by další klik na tlačítko nabídky jen zavřel starý popup místo otevření nového.
 */
static void close_left_menu(void)
{
    if (cg_view_ui_test_state()->rom_confirm_open == 0 && GImGui->OpenPopupStack.Size > 0) cw_escape();
}

/**
 * @brief Otevře nabídku CG-ROM a klikne na položku.
 * @param mark Značka položky ("cg.rom_revert_sel", "cg.rom_revert_all", "cg.rom_save", "cg.rom_use").
 */
static void rom_menu(const char *mark)
{
    cw_click_mark("cg.rom_menu");
    click_rect(mark);
    close_left_menu();
}

/**
 * @brief Otevře nabídku CG-ROM, podmenu Copy to CG-RAM a klikne na položku.
 * @param mark "cg.rom_copy_sel" nebo "cg.rom_copy_all".
 */
static void rom_copy_menu(const char *mark)
{
    cw_click_mark("cg.rom_menu");
    const ImVec4 m = ui_test_rect("cg.rom_copy");
    TEST_ASSERT_TRUE_MESSAGE(m.z > m.x, "cg.rom_copy");
    ImGui::GetIO().AddMousePosEvent((m.x + m.z) * 0.5f, (m.y + m.w) * 0.5f);
    cw_frames(4); /* podmenu se otevře najetím */
    click_rect(mark);
    close_left_menu();
    close_left_menu(); /* podmenu i nabídka */
}

/** @brief Výběr znaků 41h a 42h (sloupce 1 a 2, řádek 2 archu) tažením. */
static void select_41_42(void)
{
    cw_frames(30);
    cw_drag(cw_cell_center(1, 2), cw_cell_center(2, 2));
    cw_frames(2);
}

/** @brief Zapíše do CG-ROM jádra bajty znaku ch obrácené proti nainstalované ROM. */
static void cgrom_invert_char(unsigned ch)
{
    uint8_t b[8];
    for (unsigned i = 0; i < 8; i++) b[i] = (uint8_t)~g_rom.cgrom_orig[ch * 8u + i];
    TEST_ASSERT_EQUAL_INT(8, rom_cgrom_write(ch * 8u, b, 8));
}

/** @brief Shoduje se znak ch CG-ROM jádra s nainstalovanou ROM? */
static bool cgrom_is_orig(unsigned ch)
{
    for (unsigned i = 0; i < 8; i++)
        if (cw_core_cgrom_byte(ch * 8u + i) != g_rom.cgrom_orig[ch * 8u + i]) return false;
    return true;
}

/**
 * @brief Revert selection vrátí jen znaky výběru, Revert everything se ptá a vrátí vše; oba jeden
 *        krok undo; bez úpravy jsou obě položky zakázané.
 */
static void test_rom_revert(void)
{
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    select_41_42();
    /* bez úpravy: položky zakázané, klik nic neudělá */
    rom_menu("cg.rom_revert_sel");
    rom_menu("cg.rom_revert_all");
    TEST_ASSERT_EQUAL_INT(0, t->rom_confirm_open);
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);

    cgrom_invert_char(0x41);
    cgrom_invert_char(0x42);
    cgrom_invert_char(0x43);
    cw_frames(2);
    TEST_ASSERT_TRUE(t->cgrom_modified);
    rom_menu("cg.rom_revert_sel");
    TEST_ASSERT_TRUE(cgrom_is_orig(0x41));
    TEST_ASSERT_TRUE(cgrom_is_orig(0x42));
    TEST_ASSERT_FALSE(cgrom_is_orig(0x43));
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);

    rom_menu("cg.rom_revert_all");
    TEST_ASSERT_EQUAL_INT(1, t->rom_confirm_open);
    cw_escape();
    TEST_ASSERT_EQUAL_INT(0, t->rom_confirm_open);
    TEST_ASSERT_TRUE(s_cw_open);
    TEST_ASSERT_FALSE(cgrom_is_orig(0x43));
    rom_menu("cg.rom_revert_all");
    cw_frames(3);
    cw_click_mark("ui.modal_ok");
    cw_frames(2);
    TEST_ASSERT_TRUE(cgrom_is_orig(0x43));
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    TEST_ASSERT_FALSE(t->cgrom_modified);
    TEST_ASSERT_EQUAL_UINT(2, t->undo_count);

    cw_key_mod(ImGuiKey_Z, true, false);
    cw_frames(2);
    TEST_ASSERT_FALSE(cgrom_is_orig(0x43));
    TEST_ASSERT_TRUE(cgrom_is_orig(0x41));
    TEST_ASSERT_TRUE(rom_cgrom_is_modified());
}

/** @brief Revert jde jen se zobrazeným zdrojem CG-ROM: u CG-RAM jsou položky zakázané. */
static void test_rom_revert_needs_cgrom_source(void)
{
    cgrom_invert_char(0x41);
    cg_view_ui_opts()->source = CG_SOURCE_CGRAM;
    select_41_42();
    rom_menu("cg.rom_revert_sel");
    rom_menu("cg.rom_revert_all");
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0, t->rom_confirm_open);
    TEST_ASSERT_FALSE(cgrom_is_orig(0x41));
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
}

/**
 * @brief Copy to CG-RAM > Selection se zdrojem CG-ROM zapíše jen znaky výběru do CG-RAM; krok undo
 *        patří CG-RAM (se zdrojem CG-ROM nejde vrátit, po přepnutí ano).
 */
static void test_rom_copy_selection(void)
{
    cgrom_invert_char(0x41);
    cgrom_invert_char(0x42);
    cgrom_invert_char(0x43);
    static uint8_t before[4096];
    memcpy(before, g_memory.VRAM, sizeof(before));
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    select_41_42();
    rom_copy_menu("cg.rom_copy_sel");
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_memory.ROM[0x1000u + CH41], &g_memory.VRAM[CH41], 16);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&before[0x43u * 8u], &g_memory.VRAM[0x43u * 8u], 8);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(before, g_memory.VRAM, CH41);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);

    /* krok patří CG-RAM: se zobrazenou CG-ROM se nevrátí */
    cw_key_mod(ImGuiKey_Z, true, false);
    cw_frames(2);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_memory.ROM[0x1000u + CH41], &g_memory.VRAM[CH41], 16);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);
    cg_view_ui_opts()->source = CG_SOURCE_CGRAM;
    cw_frames(2);
    cw_key_mod(ImGuiKey_Z, true, false);
    cw_frames(2);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(before, g_memory.VRAM, sizeof(before));
}

/** @brief Copy to CG-RAM > Everything se ptá, pak CG-RAM = CG-ROM; akce pruhu 5 otevře totéž potvrzení. */
static void test_rom_copy_everything_and_notice(void)
{
    for (unsigned ch = 0; ch < 512; ch += 37) cgrom_invert_char(ch);
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    rom_copy_menu("cg.rom_copy_all");
    TEST_ASSERT_EQUAL_INT(2, t->rom_confirm_open);
    cw_escape();
    TEST_ASSERT_EQUAL_INT(0, t->rom_confirm_open);
    TEST_ASSERT_TRUE(memcmp(&g_memory.ROM[0x1000], g_memory.VRAM, 4096) != 0);
    rom_copy_menu("cg.rom_copy_all");
    cw_frames(3);
    cw_click_mark("ui.modal_ok");
    cw_frames(2);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_memory.ROM[0x1000], g_memory.VRAM, 4096);
    TEST_ASSERT_EQUAL_UINT(1, t->undo_count);

    /* pruh upozornění 5: akce Copy to CG-RAM = potvrzení Everything */
    cw_core_cgram_from_cgrom();
    cgrom_invert_char(0x41);
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(5, t->notice);
    cw_click_mark("ui.notice_action");
    TEST_ASSERT_EQUAL_INT(2, t->rom_confirm_open);
    cw_frames(3);
    cw_click_mark("ui.modal_ok");
    cw_frames(2);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_memory.ROM[0x1000u + CH41], &g_memory.VRAM[CH41], 8);
}

/** @brief Při Freeze jsou Copy to CG-RAM i Revert zakázané. */
static void test_rom_menu_frozen(void)
{
    cgrom_invert_char(0x41);
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    select_41_42();
    cw_click_mark("cg.freeze");
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->frozen);
    static uint8_t before[4096];
    memcpy(before, g_memory.VRAM, sizeof(before));
    rom_copy_menu("cg.rom_copy_sel");
    rom_copy_menu("cg.rom_copy_all");
    rom_menu("cg.rom_revert_all");
    TEST_ASSERT_EQUAL_INT(0, t->rom_confirm_open);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(before, g_memory.VRAM, sizeof(before));
    TEST_ASSERT_FALSE(cgrom_is_orig(0x41));
    TEST_ASSERT_EQUAL_UINT(0, t->undo_count);
}

/** @brief Ručně složený snímek MZ-700 (bez CG-RAM): nabídka položku Copy to CG-RAM nekreslí. */
static void test_rom_menu_mz700_no_copy(void)
{
    cw_snap_mz700();
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    cw_click_mark("cg.rom_menu");
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_FALSE(t->rom_copy_item);
    cw_escape();
}

/** @brief Save as ROM: 4096 bajtů shodných s oběma kopiemi upravené CG-ROM. */
static void test_rom_save(void)
{
    cgrom_invert_char(0x41);
    cg_view_ui_opts()->source = CG_SOURCE_CGRAM; /* uložení nezávisí na zobrazeném zdroji */
    cw_frames(2);
    size_t len = 0;
    uint8_t *data = cg_view_ui_test_rom_save(&len);
    TEST_ASSERT_NOT_NULL(data);
    TEST_ASSERT_EQUAL_UINT(4096, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_memory.ROM[0x1000], data, 4096);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(g_rom.cgrom, data, 4096);
    g_free(data);
    /* totéž dá Save characters se zdrojem CG-ROM, celou sadou a pořadím emulátoru */
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    data = cg_view_ui_test_chars_save(0, 0, 512, false, &len);
    TEST_ASSERT_NOT_NULL(data);
    TEST_ASSERT_EQUAL_UINT(4096, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(g_rom.cgrom, data, 4096);
    g_free(data);
}

/** @brief Obraz 16 KB: dolní ROM ze zdroje (bez bajtu přepsaného v paměti ROM), upravená CG-ROM, horní ROM. */
static void test_rom_image(void)
{
    cgrom_invert_char(0x41);
    const uint8_t saved = g_memory.ROM[0x04D8];
    g_memory.ROM[0x04D8] = (uint8_t)~g_rom.mz700rom[0x04D8]; /* jako patch CMT hacku v paměti ROM */
    cw_frames(2);
    size_t len = 0;
    uint8_t *img = cg_view_ui_test_rom_image(&len);
    g_memory.ROM[0x04D8] = saved;
    TEST_ASSERT_NOT_NULL(img);
    TEST_ASSERT_EQUAL_UINT(0x4000, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(g_rom.mz700rom, img, 0x1000);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&g_memory.ROM[0x1000], img + 0x1000, 0x1000);
    TEST_ASSERT_FALSE(cgrom_is_orig(0x41));
    TEST_ASSERT_NOT_NULL(g_rom.mz800rom);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(g_rom.mz800rom, img + 0x2000, 0x2000);
    g_free(img);
}

/** @brief Uložené nastavení uživatelské ROM (úklid po testech, které ho mění). */
static struct {
    bool saved;
    en_ROM_BOOL allinone;
    char *allinone_fp, *mz700_fp, *cgrom_fp, *mz800_fp;
    en_ROM_CMTHACK cmthack_type;
    char *dir;
    char *path;
} s_ud;

/** @brief Uloží nastavení uživatelské ROM a připraví dočasný adresář s cestou souboru. */
static void ud_save(void)
{
    s_ud.saved = true;
    s_ud.allinone = g_rom.user_defined_allinone;
    s_ud.allinone_fp = g_strdup(g_rom.user_defined_allinone_fp);
    s_ud.mz700_fp = g_strdup(g_rom.user_defined_mz700_fp);
    s_ud.cgrom_fp = g_strdup(g_rom.user_defined_cgrom_fp);
    s_ud.mz800_fp = g_strdup(g_rom.user_defined_mz800_fp);
    s_ud.cmthack_type = g_rom.user_defined_cmthack_type;
    s_ud.dir = g_dir_make_tmp("cgrom-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(s_ud.dir);
    s_ud.path = g_build_filename(s_ud.dir, "user-rom.rom", NULL);
}

/** @brief Vrátí nastavení uživatelské ROM, smaže dočasný soubor a adresář, zahodí zásahy a výsledky. */
static void ud_restore(void)
{
    if (!s_ud.saved) return;
    device_request_clear();
    st_DEVICE_REQ_RESULT res;
    while (device_request_take_result(&res)) {
    }
    /* původní řádek ROM už přeinstaloval cw_test_teardown() */
    g_rom.user_defined_allinone = s_ud.allinone;
    rom_set_user_defined_filepath(&g_rom.user_defined_allinone_fp, s_ud.allinone_fp);
    rom_set_user_defined_filepath(&g_rom.user_defined_mz700_fp, s_ud.mz700_fp);
    rom_set_user_defined_filepath(&g_rom.user_defined_cgrom_fp, s_ud.cgrom_fp);
    rom_set_user_defined_filepath(&g_rom.user_defined_mz800_fp, s_ud.mz800_fp);
    g_rom.user_defined_cmthack_type = s_ud.cmthack_type;
    g_rom.user_defined_rom_loaded = ROM_BOOL_NO;
    g_free(s_ud.allinone_fp);
    g_free(s_ud.mz700_fp);
    g_free(s_ud.cgrom_fp);
    g_free(s_ud.mz800_fp);
    if (s_ud.path) (void)g_remove(s_ud.path);
    if (s_ud.dir) (void)g_rmdir(s_ud.dir);
    g_free(s_ud.path);
    g_free(s_ud.dir);
    memset(&s_ud, 0, sizeof(s_ud));
}

/** @brief Velikost souboru, -1 = nejde přečíst. */
static long file_size(const char *path)
{
    gchar *data = NULL;
    gsize len = 0;
    if (!g_file_get_contents(path, &data, &len, NULL)) return -1;
    g_free(data);
    return (long)len;
}

/**
 * @brief Use as user-defined ROM: soubor 16 KB, zásahy rom_set_user_defined a rom_select v tomto
 *        pořadí; po provedení je nainstalovaná uživatelská ROM s upravenou sadou a CG-ROM není upravená.
 */
static void test_rom_use_as_user(void)
{
    if (!cg_window_has_user_rom()) TEST_IGNORE_MESSAGE("no user-defined ROM row in this build");
    ud_save();
    cgrom_invert_char(0x41);
    static uint8_t edited[4096];
    memcpy(edited, &g_memory.ROM[0x1000], sizeof(edited));
    cw_frames(2);
    device_request_clear();
    TEST_ASSERT_TRUE(cg_view_ui_test_use_as_user_rom(s_ud.path));
    TEST_ASSERT_EQUAL_INT(0x4000, file_size(s_ud.path));
    const char *name = NULL;
    TEST_ASSERT_TRUE(device_request_test_take_pending(&name, NULL));
    TEST_ASSERT_EQUAL_STRING("rom_set_user_defined", name);
    TEST_ASSERT_TRUE(device_request_test_take_pending(&name, NULL));
    TEST_ASSERT_EQUAL_STRING("rom_select", name);
    TEST_ASSERT_FALSE(device_request_test_take_pending(&name, NULL));
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_STRING("Saved to user-rom.rom; selecting it as the user-defined ROM.", t->status_text);

    /* provedení: znovu zařadit a nechat vykonat jako vlákno emulace */
    TEST_ASSERT_TRUE(cg_window_use_as_user_rom(s_ud.path));
    device_request_poll();
    TEST_ASSERT_TRUE(ROM_CFG_TEST_FLAG(g_rom.rom_cfg, ROM_CONFIG_FLAG_USER_DEFINED));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(edited, &g_memory.ROM[0x1000], sizeof(edited));
    TEST_ASSERT_FALSE(rom_cgrom_is_modified());
    TEST_ASSERT_TRUE(g_rom.cgrom_orig == g_rom.rom_user_defined.cgrom);
    TEST_ASSERT_EQUAL(ROM_BOOL_YES, g_rom.user_defined_allinone);
    TEST_ASSERT_EQUAL_STRING(s_ud.path, g_rom.user_defined_allinone_fp);
    cw_frames(2);
    TEST_ASSERT_FALSE(t->cgrom_modified);
}

/** @brief Varianta patche CMT hacku: z vestavěné ROM s podporou hacku DEFAULT, z ROM bez podpory DISABLED. */
static void test_rom_use_cmthack_type(void)
{
    if (!cg_window_has_user_rom()) TEST_IGNORE_MESSAGE("no user-defined ROM row in this build");
    ud_save();
    TEST_ASSERT_FALSE(ROM_CFG_TEST_FLAG(g_rom.rom_cfg, ROM_CONFIG_FLAG_CMTHACK_INCOMP));
    g_rom.user_defined_cmthack_type = ROM_CMTHACK_DISABLED;
    cw_frames(2);
    TEST_ASSERT_TRUE(cg_view_ui_test_use_as_user_rom(s_ud.path));
    device_request_poll();
    TEST_ASSERT_EQUAL(ROM_CMTHACK_DEFAULT, g_rom.user_defined_cmthack_type);

    st_ROM_CONFIG_ROW *incomp = NULL;
    for (st_ROM_CONFIG_ROW *r = g_rom_config->roms; r->type != ROM_CONFIG_TYPE_NONE; r++) {
        if (r->type == ROM_CONFIG_TYPE_ROM && r->enabled && (r->flags & ROM_CONFIG_FLAG_CMTHACK_INCOMP) && !(r->flags & ROM_CONFIG_FLAG_USER_DEFINED)) {
            incomp = r;
            break;
        }
    }
    if (!incomp) TEST_IGNORE_MESSAGE("no ROM without CMT hack support in this build");
    rom_reinstall(incomp);
    g_rom.user_defined_cmthack_type = ROM_CMTHACK_DEFAULT;
    cw_frames(2);
    TEST_ASSERT_TRUE(cg_view_ui_test_use_as_user_rom(s_ud.path));
    device_request_poll();
    TEST_ASSERT_EQUAL(ROM_CMTHACK_DISABLED, g_rom.user_defined_cmthack_type);
}

/** @brief Řádek uživatelské ROM v konfiguraci (test selže, když sestava žádný nemá). */
static st_ROM_CONFIG_ROW *user_rom_row(void)
{
    for (st_ROM_CONFIG_ROW *r = g_rom_config->roms; r->type != ROM_CONFIG_TYPE_NONE; r++) {
        if (r->type == ROM_CONFIG_TYPE_ROM && (r->flags & ROM_CONFIG_FLAG_USER_DEFINED)) return r;
    }
    TEST_FAIL_MESSAGE("no user-defined ROM row");
    return NULL;
}

/**
 * @brief Nainstalovaná ROM z CMT hacku (uživatelská ROM, varianta Custom, hack zapnutý): akce
 *        odmítnutá, nic se nezapíše ani nezařadí, položka zakázaná; s vypnutým hackem povolená.
 *
 * Stav "nainstalovaná ROM je z hacku" se nastaví přímo (`g_rom.rom_cfg`, `g_cmthack`), bez
 * instalace souborů; úklid ho vrátí před ud_restore().
 */
static void test_rom_use_refused_with_cmthack_rom(void)
{
    if (!cg_window_has_user_rom()) TEST_IGNORE_MESSAGE("no user-defined ROM row in this build");
    ud_save();
    st_ROM_CONFIG_ROW *saved_cfg = g_rom.rom_cfg;
    const uint32_t saved_patch = (uint32_t)g_cmthack.load_patch_installed;
    g_rom.rom_cfg = user_rom_row();
    g_rom.user_defined_cmthack_type = ROM_CMTHACK_CUSTOM;
    g_cmthack.load_patch_installed = 1;

    st_CG_USER_ROM_PLAN plan;
    const bool have_plan = cg_window_user_rom_plan(&plan);
    cw_frames(2);
    device_request_clear();
    const bool direct = cg_window_use_as_user_rom(s_ud.path);
    const bool via_view = cg_view_ui_test_use_as_user_rom(s_ud.path);
    const char *name = NULL;
    const bool queued = device_request_test_take_pending(&name, NULL);
    const long size = file_size(s_ud.path);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    const int status_tone = t->status_tone;
    rom_menu("cg.rom_use");
    const int blocked_on = t->rom_use_blocked;
    const int confirm_on = t->rom_confirm_open;

    g_cmthack.load_patch_installed = 0; /* hack vypnutý: nainstalovaná je hlavní uživatelská ROM */
    cw_frames(2);
    cw_click_mark("cg.rom_menu");
    cw_escape();
    const int blocked_off = t->rom_use_blocked;

    g_cmthack.load_patch_installed = saved_patch;
    g_rom.rom_cfg = saved_cfg;

    TEST_ASSERT_TRUE(have_plan);
    TEST_ASSERT_TRUE(plan.from_cmthack);
    TEST_ASSERT_FALSE(direct);
    TEST_ASSERT_FALSE(via_view);
    TEST_ASSERT_FALSE(queued);
    TEST_ASSERT_EQUAL_INT(-1, size);
    TEST_ASSERT_EQUAL_INT(UI_STATUS_WARN, status_tone);
    TEST_ASSERT_EQUAL_INT(3, blocked_on);
    TEST_ASSERT_EQUAL_INT(0, confirm_on);
    TEST_ASSERT_EQUAL_INT(0, blocked_off);
}

/** @brief Ve Freeze je Use as user-defined ROM zakázané (nic se nezapíše), Save as ROM bere zmrazená data. */
static void test_rom_use_disabled_in_freeze(void)
{
    if (!cg_window_has_user_rom()) TEST_IGNORE_MESSAGE("no user-defined ROM row in this build");
    ud_save();
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    cw_click_mark("cg.freeze");
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->frozen);
    static uint8_t frozen[4096];
    memcpy(frozen, g_rom.cgrom, sizeof(frozen));
    cgrom_invert_char(0x41); /* stroj se změní, zmrazený pohled ne */
    cw_frames(2);

    rom_menu("cg.rom_use");
    TEST_ASSERT_EQUAL_INT(2, t->rom_use_blocked);
    TEST_ASSERT_EQUAL_INT(0, t->rom_confirm_open);
    device_request_clear();
    TEST_ASSERT_FALSE(cg_view_ui_test_use_as_user_rom(s_ud.path));
    TEST_ASSERT_EQUAL_INT(-1, file_size(s_ud.path));
    const char *name = NULL;
    TEST_ASSERT_FALSE(device_request_test_take_pending(&name, NULL));

    size_t len = 0;
    uint8_t *data = cg_view_ui_test_rom_save(&len);
    TEST_ASSERT_NOT_NULL(data);
    TEST_ASSERT_EQUAL_UINT(4096, len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(frozen, data, 4096);
    g_free(data);
}

/** @brief Potvrzení Use as user-defined ROM řekne, že uložená varianta Custom se změní na Default; bez Custom nic. */
static void test_rom_use_confirm_cmthack_note(void)
{
    if (!cg_window_has_user_rom()) TEST_IGNORE_MESSAGE("no user-defined ROM row in this build");
    ud_save();
    TEST_ASSERT_FALSE(ROM_CFG_TEST_FLAG(g_rom.rom_cfg, ROM_CONFIG_FLAG_USER_DEFINED));
    TEST_ASSERT_FALSE(ROM_CFG_TEST_FLAG(g_rom.rom_cfg, ROM_CONFIG_FLAG_CMTHACK_INCOMP));
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();

    g_rom.user_defined_cmthack_type = ROM_CMTHACK_CUSTOM;
    cw_frames(2);
    rom_menu("cg.rom_use");
    TEST_ASSERT_EQUAL_INT(3, t->rom_confirm_open);
    TEST_ASSERT_EQUAL_INT(1, t->rom_use_cmthack);
    cw_escape();

    g_rom.user_defined_cmthack_type = ROM_CMTHACK_DEFAULT;
    cw_frames(2);
    rom_menu("cg.rom_use");
    TEST_ASSERT_EQUAL_INT(3, t->rom_confirm_open);
    TEST_ASSERT_EQUAL_INT(0, t->rom_use_cmthack);
    cw_escape();
}

/** @brief Řada 1 lišty při šířce 820 s tlačítkem CG-ROM nepřeteče; Esc zavře potvrzení a okno zůstane. */
static void test_rom_row1_fits_820(void)
{
    cw_frames(2);
    for (int i = 0; i < 4; i++) {
        ImGui::NewFrame();
        ImGui::SetWindowSize("###cg_editor", ImVec2(820.0f, 760.0f));
        if (s_cw_open) cg_window_render(&s_cw_open);
        ImGui::EndFrame();
    }
    const ImVec4 rst = ui_test_rect("cg.restore");
    const ImVec4 rom = ui_test_rect("cg.rom_menu");
    const ImVec4 frz = ui_test_rect("cg.freeze");
    const ImVec4 exp = ui_test_rect("cg.export");
    ImGuiWindow *w = cw_window();
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_TRUE(rom.z > rom.x);
    TEST_ASSERT_TRUE_MESSAGE(rst.z <= rom.x, "-- Restore from CG-ROM and CG-ROM do not overlap");
    TEST_ASSERT_TRUE_MESSAGE(rom.z <= frz.x, "-- CG-ROM is left of Freeze");
    TEST_ASSERT_TRUE_MESSAGE(exp.z <= w->Pos.x + w->Size.x, "-- Export... stays inside the window");
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->row1_max_x <= t->row1_end_x + 0.5f);

    cgrom_invert_char(0x41);
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    cw_frames(2);
    rom_menu("cg.rom_revert_all");
    TEST_ASSERT_EQUAL_INT(1, t->rom_confirm_open);
    cw_escape();
    TEST_ASSERT_EQUAL_INT(0, t->rom_confirm_open);
    TEST_ASSERT_TRUE(s_cw_open);
}

/* ================================================================
 * Karta COMPARE: předloha
 * ================================================================ */

/**
 * @brief Vestavěné varianty: aspoň standardní ROM, žádné pole dvakrát; vývojové řádky jen ve vývojovém
 *        režimu (počet a jména vypíše test).
 */
static void test_rom_variants(void)
{
    const bool saved_dev = EMULATOR_TEST_DEVELOPMENT_MODE;
    emulator_set_development_mode(false);
    const st_CG_ROM_VARIANT *v = NULL;
    const unsigned n = cg_window_rom_variants(&v);
    TEST_ASSERT_TRUE(n >= 1);
    bool standard = false;
    char msg[160];
    for (unsigned i = 0; i < n; i++) {
        snprintf(msg, sizeof(msg), "variant %u: %s", i, v[i].name);
        TEST_MESSAGE(msg);
        if (v[i].data == g_rom_config->default_rom->rom_cgrom) standard = true;
        for (unsigned j = 0; j < i; j++) TEST_ASSERT_TRUE_MESSAGE(v[i].data != v[j].data, "-- no CG-ROM array twice");
    }
    TEST_ASSERT_TRUE_MESSAGE(standard, "-- the default ROM is among the variants");
    unsigned dev_rows = 0;
    for (const st_ROM_CONFIG_ROW *r = g_rom_config->roms; r->type != ROM_CONFIG_TYPE_NONE; r++)
        if (r->type == ROM_CONFIG_TYPE_ROM && r->enabled && r->rom_cgrom && (r->flags & ROM_CONFIG_FLAG_DEVELOPMENT)) dev_rows++;
    emulator_set_development_mode(true);
    const unsigned n_dev = cg_window_rom_variants(&v);
    snprintf(msg, sizeof(msg), "variants: %u, in development mode: %u", n, n_dev);
    TEST_MESSAGE(msg);
    TEST_ASSERT_TRUE(n_dev >= n);
    TEST_ASSERT_TRUE(n_dev <= n + dev_rows);
    if (dev_rows > 0) TEST_ASSERT_TRUE_MESSAGE(n_dev > n, "-- development rows with their own CG-ROM appear in development mode");
    emulator_set_development_mode(saved_dev);
}

/** @brief Zdroj CG-RAM: výchozí předloha CG-ROM; po úpravě CG-ROM a předloze Installed ROM srovnání i Differs proti původní sadě. */
static void test_cmp_installed_for_cgram(void)
{
    cg_view_ui_opts()->source = CG_SOURCE_CGRAM;
    cw_frames(2);
    cw_focus_sheet_at(1, 2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0, t->cmp_ref);
    TEST_ASSERT_EQUAL_INT(0, t->cmp_dots);
    TEST_ASSERT_EQUAL_UINT(0, t->n_differs);
    cgrom_invert_char(0x41);
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(64, t->cmp_dots);
    TEST_ASSERT_EQUAL_UINT(1, t->n_differs);
    cg_view_ui_test_set_cmp_ref(1);
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(1, t->cmp_ref);
    TEST_ASSERT_EQUAL_INT(0, t->cmp_dots);
    TEST_ASSERT_EQUAL_UINT(0, t->n_differs);
    /* předloha platí i při zmrazení: přepočet bez nových dat */
    cw_click_mark("cg.freeze");
    cg_view_ui_test_set_cmp_ref(0);
    cw_frames(2);
    TEST_ASSERT_EQUAL_UINT(1, t->n_differs);
}

/** @brief Zdroj CG-ROM: karta se kreslí s předlohou Installed ROM (bez položky CG-ROM); úprava znaku = rozdíl, Revert = shoda. */
static void test_cmp_cgrom_source(void)
{
    cg_view_ui_opts()->source = CG_SOURCE_CGROM;
    select_41_42();
    cw_focus_sheet_at(1, 2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_TRUE(t->cmp_shown);
    TEST_ASSERT_EQUAL_INT(1, t->cmp_ref);
    TEST_ASSERT_EQUAL_INT(1 + (int)cg_window_rom_variants(NULL), t->cmp_ref_count);
    TEST_ASSERT_EQUAL_INT(0, t->cmp_dots);
    cgrom_invert_char(0x41);
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(64, t->cmp_dots);
    TEST_ASSERT_EQUAL_UINT(1, t->n_differs);
    rom_menu("cg.rom_revert_sel");
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, t->cmp_dots);
    TEST_ASSERT_EQUAL_UINT(0, t->n_differs);
}

/** @brief Předloha = vestavěná varianta s jinou sadou: Differs počítá znaky odlišné od varianty a COMPARE ukazuje znak varianty. */
static void test_cmp_variant(void)
{
    const st_CG_ROM_VARIANT *v = NULL;
    const unsigned n = cg_window_rom_variants(&v);
    int pick = -1;
    for (unsigned i = 0; i < n && pick < 0; i++)
        if (memcmp(v[i].data, g_rom.cgrom_orig, 4096) != 0) pick = (int)i;
    if (pick < 0) TEST_IGNORE_MESSAGE("no built-in variant with a different character set");
    unsigned expect = 0;
    int ch_diff = -1;
    for (unsigned c = 0; c < 512; c++) {
        if (memcmp(&g_memory.VRAM[c * 8u], &v[pick].data[c * 8u], 8) != 0) {
            expect++;
            if (ch_diff < 0 && c < 256) ch_diff = (int)c;
        }
    }
    TEST_ASSERT_TRUE(expect > 0);
    cg_view_ui_opts()->source = CG_SOURCE_CGRAM;
    cg_view_ui_test_set_cmp_ref(2 + pick);
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(2 + pick, t->cmp_ref);
    TEST_ASSERT_EQUAL_UINT(expect, t->n_differs);
    if (ch_diff >= 0) {
        /* sada 1 v archu: sloupec = kód mod 32, řádek = kód div 32 */
        cw_focus_sheet_at((unsigned)ch_diff % 32u, (unsigned)ch_diff / 32u);
        TEST_ASSERT_EQUAL_INT(ch_diff, t->sel_first);
        const int dots = (int)cg_glyph_diff_dots(&g_memory.VRAM[(unsigned)ch_diff * 8u], &v[pick].data[(unsigned)ch_diff * 8u]);
        TEST_ASSERT_TRUE(dots > 0);
        TEST_ASSERT_EQUAL_INT(dots, t->cmp_dots);
    }
}

/** @brief Po změně zdroje na Memory region se předloha vrátí na CG-ROM a karta ukáže text bez srovnání. */
static void test_cmp_ref_reset_on_raw(void)
{
    cg_view_ui_opts()->source = CG_SOURCE_CGRAM;
    cg_view_ui_test_set_cmp_ref(1);
    cw_frames(2);
    const st_CG_VIEW_UI_TEST *t = cg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1, t->cmp_ref);
    cg_view_ui_opts()->source = CG_SOURCE_RAW;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, t->cmp_ref);
    TEST_ASSERT_FALSE(t->cmp_shown);
    TEST_ASSERT_EQUAL_INT(0, t->cmp_ref_count);
    cg_view_ui_opts()->source = CG_SOURCE_CGRAM;
    cw_frames(2);
    TEST_ASSERT_EQUAL_INT(0, t->cmp_ref);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();

    UNITY_BEGIN();
    RUN_TEST(test_delete_and_undo);
    RUN_TEST(test_pencil_stroke);
    RUN_TEST(test_notice_and_modified_everywhere);
    RUN_TEST(test_restore_disabled_for_cgrom);
    RUN_TEST(test_load_into_cgrom);
    RUN_TEST(test_freeze_blocks);
    RUN_TEST(test_write_fails);
    RUN_TEST(test_reinstall_other_rom);
    RUN_TEST(test_mz700_snapshot);
    RUN_TEST(test_glue_fill);
    RUN_TEST(test_rom_revert);
    RUN_TEST(test_rom_revert_needs_cgrom_source);
    RUN_TEST(test_rom_copy_selection);
    RUN_TEST(test_rom_copy_everything_and_notice);
    RUN_TEST(test_rom_menu_frozen);
    RUN_TEST(test_rom_menu_mz700_no_copy);
    RUN_TEST(test_rom_save);
    RUN_TEST(test_rom_image);
    RUN_TEST(test_rom_use_as_user);
    RUN_TEST(test_rom_use_cmthack_type);
    RUN_TEST(test_rom_use_refused_with_cmthack_rom);
    RUN_TEST(test_rom_use_disabled_in_freeze);
    RUN_TEST(test_rom_use_confirm_cmthack_note);
    RUN_TEST(test_rom_row1_fits_820);
    RUN_TEST(test_rom_variants);
    RUN_TEST(test_cmp_installed_for_cgram);
    RUN_TEST(test_cmp_cgrom_source);
    RUN_TEST(test_cmp_variant);
    RUN_TEST(test_cmp_ref_reset_on_raw);
    return UNITY_END();
}
