/**
 * @file   cg_test_util.cpp
 * @brief  Pomocníci testů okna Character Generator (viz cg_test_util.h).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* glib.h dřív než hlavičky jádra: ty ji vkládají uvnitř extern "C" (šablony C++ v glib) */
#include <glib.h>

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/hw-generic/memory/memory.h"
#include "emulator/hw-generic/memory/rom.h"
#include "emulator/mzarch/mz800/gdg/mz800_gdg.h"
#include "emulator/mzarch/mz800/gdg/mz800_video.h"

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"

#include "cg_test_util.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/** @brief Neproporcionální písmo (v aplikaci ho vrací myimgui.cpp). */
ImFont *myimgui_get_monospace_font(void)
{
    return ui_font_mono();
}

/* ================================================================
 * Stuby skoků do jiných oken a schránky
 * ================================================================ */

/** @brief Řádek ROM nainstalovaný při cw_test_setup_size() (pro cw_core_cgrom_restore()). */
static st_ROM_CONFIG_ROW *s_cw_saved_rom = NULL;

int s_cw_mb_calls = 0;
int s_cw_mb_kind = -1;
int s_cw_mb_sub = -1;
uint32_t s_cw_mb_offset = 0;

/** @brief Stub: skok do Memory Browseru (v aplikaci membrowser_window.cpp) si jen zapamatuje cíl. */
void membrowser_window_show_at(int region_kind, int sub_id, uint32_t offset)
{
    s_cw_mb_calls++;
    s_cw_mb_kind = region_kind;
    s_cw_mb_sub = sub_id;
    s_cw_mb_offset = offset;
}

char s_cw_clipboard[16384];

/** @brief Zápis do schránky testu. */
static void cw_clip_set(ImGuiContext *, const char *text)
{
    snprintf(s_cw_clipboard, sizeof(s_cw_clipboard), "%s", text ? text : "");
}

/** @brief Čtení schránky testu. */
static const char *cw_clip_get(ImGuiContext *)
{
    return s_cw_clipboard;
}

/* ================================================================
 * Kontext ImGui
 * ================================================================ */

ImGuiContext *s_cw_ctx = NULL;
bool s_cw_open = true;
st_CG_SNAPSHOT s_cw_snap;

/**
 * @brief Paměť kontextu, kterou alokátor testu při jeho zrušení neuvolní (cw_context_destroy()).
 *
 * uikit si pamatuje stav po snímcích (otevřený popup, kurzor navigace) jako dvojici ukazatel
 * kontextu + číslo snímku. Kdyby nový kontext dalšího testu dostal adresu zrušeného a stejné
 * číslo snímku, převzal by cizí stav. Proto se blok kontextu záměrně nevrací alokátoru.
 */
static void *s_ctx_keep = NULL;

/** @brief Alokace ImGui v testech (malloc). */
static void *cw_im_alloc(size_t size, void *)
{
    return malloc(size);
}

/** @brief Uvolnění paměti ImGui v testech: blok rušeného kontextu (s_ctx_keep) se neuvolní. */
static void cw_im_free(void *ptr, void *)
{
    if (ptr && ptr == s_ctx_keep) return;
    free(ptr);
}

/** @brief Tabulka barev standardního schématu (opis g_display_predef_colors). */
static const uint32_t k_std_table[16] = {0x000000, 0x4040ac, 0xd03400, 0xb40c8c, 0x406c00, 0x24ccff, 0xe8d430, 0xd0d0d0,
                                         0x848484, 0x008ce8, 0xff0000, 0xf054cc, 0x54ff54, 0x80ffff, 0xffff28, 0xffffff};

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 * @param w Šířka plochy displeje.
 * @param h Výška plochy displeje.
 * @return Kontext (je aktuální).
 */
static ImGuiContext *cw_context_create(float w, float h)
{
    ImGui::SetAllocatorFunctions(cw_im_alloc, cw_im_free, NULL);
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; /* jako aplikace (myimgui.cpp) */
    io.DisplaySize = ImVec2(w, h);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Platform_SetClipboardTextFn = cw_clip_set;
    ImGui::GetPlatformIO().Platform_GetClipboardTextFn = cw_clip_get;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/** @brief Zruší kontext z cw_context_create(). */
static void cw_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    s_ctx_keep = ctx;
    ImGui::DestroyContext(ctx);
    s_ctx_keep = NULL;
}

void cw_test_setup_size(float w, float h)
{
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    if (s_cw_saved_rom == NULL) s_cw_saved_rom = g_rom.rom_cfg;
    s_cw_ctx = cw_context_create(w, h);
    s_cw_open = true;
    cg_view_ui_test_reset();
    cg_window_test_reset();
    s_cw_mb_calls = 0;
    s_cw_mb_kind = -1;
    s_cw_mb_sub = -1;
    s_cw_mb_offset = 0;
    s_cw_clipboard[0] = 0;
    memset(&s_cw_snap, 0, sizeof(s_cw_snap));
    s_cw_direct = false;
    /* jádro: CG-RAM jako po startu MZ-800 (kopie CG-ROM), režim MZ-700 */
    cw_core_cgram_from_cgrom();
    cw_core_dmd(0x08);
    cw_core_row_addr_reset();
}

void cw_test_setup(void)
{
    cw_test_setup_size(2400.0f, 1600.0f);
}

void cw_test_teardown(void)
{
    cw_context_destroy(s_cw_ctx);
    s_cw_ctx = NULL;
    cw_core_cgrom_restore();
}

ImGuiWindow *cw_window(void)
{
    for (ImGuiWindow *w : GImGui->Windows)
        if (strstr(w->Name, "###cg_editor") && !(w->Flags & ImGuiWindowFlags_ChildWindow)) return w;
    return NULL;
}

bool s_cw_direct = false;

void cw_frame(void)
{
    ImGui::NewFrame();
    if (s_cw_open) {
        if (s_cw_direct) {
            cg_view_ui_render(&s_cw_snap, &s_cw_open);
        } else {
            cg_window_render(&s_cw_open);
        }
    }
    ImGui::EndFrame();
}

void cw_frames(int n)
{
    for (int i = 0; i < n; i++) cw_frame();
}

void cw_snap_mz700(void)
{
    s_cw_direct = true;
    memset(&s_cw_snap, 0, sizeof(s_cw_snap));
    s_cw_snap.machine = CG_MACHINE_MZ700;
    for (int i = 0; i < CG_SOURCE_COUNT; i++) {
        st_CG_SOURCE_INFO *s = &s_cw_snap.src[i];
        s->sets = 2;
        s->order = CG_BIT0_LEFT;
        s->region_kind = -1;
        s->bus_base = 0xFFFFFFFFu;
    }
    st_CG_SOURCE_INFO *rom = &s_cw_snap.src[CG_SOURCE_CGROM];
    rom->present = rom->available = true;
    rom->bytes = 4096;
    memset(rom->data, 0x5A, sizeof(rom->data));
    rom->region_kind = (int)REGION_KIND_CGROM;
    s_cw_snap.src[CG_SOURCE_PCG700_RAM].present = true;
    s_cw_snap.src[CG_SOURCE_PCG700_RAM].first_code = 0x80;
    s_cw_snap.src[CG_SOURCE_PCG700_RAM].rom_comparable = true;
    s_cw_snap.src[CG_SOURCE_PCG700_EFFECTIVE].present = true;
    s_cw_snap.src[CG_SOURCE_PCG700_EFFECTIVE].rom_comparable = true;
    s_cw_snap.src[CG_SOURCE_RAW].present = true;
    s_cw_snap.src[CG_SOURCE_RAW].sets = 1;
    memcpy(s_cw_snap.color_rgb, k_std_table, sizeof(k_std_table));
    s_cw_snap.cgrom_drawn = true; /* MZ-700 kreslí text z CG-ROM */
    s_cw_snap.valid = true;
}

/* ================================================================
 * Stav jádra
 * ================================================================ */

void cw_core_cgrom_fill(uint8_t seed)
{
    static uint8_t pat[0x1000];
    for (unsigned i = 0; i < 0x1000u; i++) pat[i] = (uint8_t)((i * 7u + seed) & 0xFFu);
    TEST_ASSERT_EQUAL_INT(0x1000, rom_cgrom_write(0, pat, 0x1000));
}

void cw_core_cgrom_restore(void)
{
    if (s_cw_saved_rom != NULL && g_rom.rom_cfg != s_cw_saved_rom) rom_reinstall(s_cw_saved_rom);
    rom_cgrom_revert();
}

uint8_t cw_core_cgrom_byte(uint32_t off)
{
    TEST_ASSERT_TRUE(off < 0x1000u);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(g_memory.ROM[0x1000u + off], g_rom.cgrom[off], "-- the two CG-ROM copies differ");
    return g_memory.ROM[0x1000u + off];
}

void cw_core_cgram_from_cgrom(void)
{
    memcpy(&g_memory.VRAM[0], &g_memory.ROM[0x1000], 0x1000);
}

void cw_core_cgram_set(uint32_t offset, const uint8_t *data, uint32_t len)
{
    memcpy(&g_memory.VRAM[offset], data, len);
}

void cw_core_dmd(uint8_t value)
{
    g_gdg.regDMD = value;
}

void cw_core_text_set(uint32_t offset, uint8_t code, uint8_t attr)
{
    g_memory.VRAM[0x1000u + (offset & 0x7FFu)] = code;
    g_memory.VRAM[0x1800u + (offset & 0x7FFu)] = attr;
}

void cw_core_row_addr(unsigned text_row, uint16_t value)
{
    for (unsigned y = 0; y < 8u; y++) g_gdg.row_addr_of_row[VIDEO_BEAM_CANVAS_FIRST_ROW + text_row * 8u + y] = value;
}

void cw_core_row_addr_reset(void)
{
    gdg_row_counter_rebuild();
}

/* ================================================================
 * Myš a klávesy
 * ================================================================ */

void cw_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    cw_frame();
}

void cw_click_at(ImVec2 p)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    cw_frame();
    io.AddMouseButtonEvent(0, true);
    cw_frame();
    io.AddMouseButtonEvent(0, false);
    cw_frame();
    cw_frame();
    cw_mouse_away();
}

ImVec2 cw_cell_center(unsigned col, unsigned row)
{
    const ImVec4 r = ui_test_rect("cg.sheet");
    const float cell = (float)(cg_view_ui_test_state()->zoom_px * 8);
    return ImVec2(r.x + ((float)col + 0.5f) * cell, r.y + ((float)row + 0.5f) * cell);
}

ImVec2 cw_scr_cell_center(unsigned col, unsigned row)
{
    const ImVec4 r = ui_test_rect("cg.screen");
    const float cell = (float)(cg_view_ui_test_state()->scr_zoom_px * 8);
    return ImVec2(r.x + ((float)col + 0.5f) * cell, r.y + ((float)row + 0.5f) * cell);
}

void cw_drag(ImVec2 a, ImVec2 b)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(a.x, a.y);
    cw_frame();
    io.AddMouseButtonEvent(0, true);
    cw_frame();
    io.AddMousePosEvent((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    cw_frame();
    io.AddMousePosEvent(b.x, b.y);
    cw_frame();
    io.AddMouseButtonEvent(0, false);
    cw_frames(2);
    cw_mouse_away();
}

void cw_wheel_at(ImVec2 p, float wheel)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    cw_frames(2);
    io.AddMouseWheelEvent(0.0f, wheel);
    cw_frame();
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    cw_frames(3);
}

void cw_focus_sheet_at(unsigned col, unsigned row)
{
    /* 30 snímků (0,5 s času ImGui) před klikem: dva kliky testu na tentýž znak by jinak ImGui
     * vyhodnotilo jako dvojklik, který přepne pohled na plátno */
    cw_frames(30);
    cw_click_at(cw_cell_center(col, row));
}

void cw_click_mark(const char *name)
{
    const ImVec4 r = ui_test_rect(name);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, name);
    cw_click_at(ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f));
}

void cw_choose_source(int source)
{
    static const char *const k_marks[CG_SOURCE_COUNT] = {"cg.src_0", "cg.src_1", "cg.src_2", "cg.src_3", "cg.src_4"};
    cw_click_mark("cg.source");
    /* nabídka je otevřená, myš mimo: klik na položku (popup zůstal otevřený po odsunutí myši) */
    const ImVec4 r = ui_test_rect(k_marks[source]);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, k_marks[source]);
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
    cw_frame();
    io.AddMouseButtonEvent(0, true);
    cw_frame();
    io.AddMouseButtonEvent(0, false);
    cw_frames(2);
    cw_mouse_away();
}

void cw_key_mod(ImGuiKey key, bool ctrl, bool shift)
{
    ImGuiIO &io = ImGui::GetIO();
    if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
    if (shift) io.AddKeyEvent(ImGuiMod_Shift, true);
    io.AddKeyEvent(key, true);
    cw_frame();
    io.AddKeyEvent(key, false);
    if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
    if (shift) io.AddKeyEvent(ImGuiMod_Shift, false);
    cw_frame();
}

void cw_escape(void)
{
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    cw_frame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    cw_frames(2);
}
