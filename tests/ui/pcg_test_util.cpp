/**
 * @file   pcg_test_util.cpp
 * @brief  Společní pomocníci testů těla okna PCG Editor (viz pcg_test_util.h).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
#include "ui-imgui/debugger/pcg/pcg_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"

#include "pcg_test_util.h"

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

int s_mb_kind = -1;
int s_mb_sub = -1;
uint32_t s_mb_offset = 0;

/** @brief Stub: skok do Memory Browseru (v aplikaci membrowser_window.cpp) si jen zapamatuje cíl. */
void membrowser_window_show_at(int region_kind, int sub_id, uint32_t offset)
{
    s_mb_kind = region_kind;
    s_mb_sub = sub_id;
    s_mb_offset = offset;
}

int s_bp_calls = 0;
st_PCG_BP_SPEC s_bp_spec;
en_PCG_BP_RESULT s_bp_result = PCG_BP_RESULT_CREATED;

/** @brief Stub: vytvoření breakpointu (v aplikaci pcg_window.cpp) si zapamatuje popis a vrátí s_bp_result (ID 7, při neúspěchu -1). */
en_PCG_BP_RESULT pcg_window_break_on_write(const st_PCG_BP_SPEC *spec, int *out_id)
{
    s_bp_calls++;
    s_bp_spec = *spec;
    if (out_id) *out_id = s_bp_result != PCG_BP_RESULT_FAILED ? 7 : -1;
    return s_bp_result;
}

int s_wr_calls = 0;
st_PCG_EDIT_SET s_wr_set;
bool s_wr_apply = true;
bool s_wr_result = true;
int s_wr_fail_from = 0;
int s_pal_calls = 0;
uint8_t s_pal_last[8];
bool s_pal_result = true;

/**
 * @brief Stub: zápis znaků do stroje (v aplikaci pcg_window.cpp, příkaz fronty debuggeru).
 *
 * Zapamatuje si počet volání a poslední množinu; při `s_wr_apply` zkopíruje bajty znaků
 * z množiny do rovin testovacího snímku @ref s_snap (simulace stroje, okno je v příštím snímku
 * uvidí). Vrátí `s_wr_result`; od volání číslo `s_wr_fail_from` (je-li nenulové) vrací false.
 * Při false se snímek nemění (jako příkaz fronty, který při chybě nezapíše nic).
 */
bool pcg_window_write_chars(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_SET *chars)
{
    s_wr_calls++;
    s_wr_set = *chars;
    if (!s_wr_result || (s_wr_fail_from > 0 && s_wr_calls >= s_wr_fail_from)) return false;
    if (s_wr_apply) {
        uint8_t b[PCG_EDIT_CHAR_BYTES];
        for (unsigned c = 0; c < MZ1500_PCG_CHARS; c++) {
            if (!mz1500_pcg_edit_set_has(chars, c)) continue;
            mz1500_pcg_edit_char_get(plane, c, b);
            mz1500_pcg_edit_char_set(s_snap.plane, c, b, NULL);
        }
    }
    return true;
}

/**
 * @brief Stub: zápis palety do stroje (v aplikaci pcg_window.cpp, osm zápisů na port 0F1h).
 *
 * Zapamatuje si počet volání a poslední paletu; při `s_wr_apply` a úspěchu ji zapíše do
 * snímku @ref s_snap. Vrátí `s_pal_result`.
 */
bool pcg_window_write_palette(const uint8_t palette[8])
{
    s_pal_calls++;
    memcpy(s_pal_last, palette, sizeof(s_pal_last));
    if (!s_pal_result) return false;
    if (s_wr_apply) memcpy(s_snap.palette, palette, sizeof(s_snap.palette));
    return true;
}

char s_clipboard[8192];

/** @brief Zápis do schránky testu. */
static void pw_clip_set(ImGuiContext *, const char *text)
{
    snprintf(s_clipboard, sizeof(s_clipboard), "%s", text ? text : "");
}

/** @brief Čtení schránky testu. */
static const char *pw_clip_get(ImGuiContext *)
{
    return s_clipboard;
}

/* ================================================================
 * Kontext ImGui, snímek stavu
 * ================================================================ */

ImGuiContext *s_ctx = NULL;
bool s_open = true;
st_PCG_SNAPSHOT s_snap;

/**
 * @brief Paměť kontextu, kterou alokátor testu při jeho zrušení neuvolní (pw_context_destroy()).
 *
 * uikit si pamatuje stav po snímcích (otevřený popup, kurzor navigace) jako dvojici ukazatel
 * kontextu + číslo snímku. Kdyby nový kontext dalšího testu dostal adresu zrušeného, a stejné
 * číslo snímku, převzal by cizí stav (např. "minulý snímek byl otevřený popup" zablokuje klávesy).
 * Proto se blok kontextu záměrně nevrací alokátoru (na test jeden blok, do konce procesu).
 */
static void *s_ctx_keep = NULL;

/** @brief Alokace ImGui v testech (malloc). */
static void *pw_im_alloc(size_t size, void *)
{
    return malloc(size);
}

/** @brief Uvolnění paměti ImGui v testech: blok rušeného kontextu (s_ctx_keep) se neuvolní. */
static void pw_im_free(void *ptr, void *)
{
    if (ptr && ptr == s_ctx_keep) return;
    free(ptr);
}

const uint32_t k_std_table[16] = {
    0x000000, 0x4040ac, 0xd03400, 0xb40c8c, 0x406c00, 0x24ccff, 0xe8d430, 0xd0d0d0,
    0x848484, 0x008ce8, 0xff0000, 0xf054cc, 0x54ff54, 0x80ffff, 0xffff28, 0xffffff};

ImGuiContext *pw_context_create(float w, float h)
{
    ImGui::SetAllocatorFunctions(pw_im_alloc, pw_im_free, NULL);
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; /* jako aplikace (myimgui.cpp) */
    io.DisplaySize = ImVec2(w, h);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Platform_SetClipboardTextFn = pw_clip_set;
    ImGui::GetPlatformIO().Platform_GetClipboardTextFn = pw_clip_get;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

void pw_context_destroy(ImGuiContext *ctx)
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

void pw_test_setup(void)
{
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    s_ctx = pw_context_create(2400.0f, 1600.0f);
    s_open = true;
    pcg_view_ui_test_reset();
    s_mb_kind = -1;
    s_mb_sub = -1;
    s_mb_offset = 0;
    s_bp_calls = 0;
    memset(&s_bp_spec, 0, sizeof(s_bp_spec));
    s_bp_result = PCG_BP_RESULT_CREATED;
    s_wr_calls = 0;
    mz1500_pcg_edit_set_clear(&s_wr_set);
    s_wr_apply = true;
    s_wr_result = true;
    s_wr_fail_from = 0;
    s_pal_calls = 0;
    memset(s_pal_last, 0, sizeof(s_pal_last));
    s_pal_result = true;
    s_clipboard[0] = 0;
    pw_snap_reset();
}

void pw_test_teardown(void)
{
    pw_context_destroy(s_ctx);
    s_ctx = NULL;
}

ImGuiWindow *pw_window(void)
{
    for (ImGuiWindow *w : GImGui->Windows)
        if (strstr(w->Name, "###pcg_editor") && !(w->Flags & ImGuiWindowFlags_ChildWindow)) return w;
    return NULL;
}

void pw_frame(void)
{
    ImGui::NewFrame();
    if (s_open) pcg_view_ui_render(&s_snap, &s_open);
    ImGui::EndFrame();
}

void pw_frames(int n)
{
    for (int i = 0; i < n; i++) pw_frame();
}

void pw_snap_reset(void)
{
    memset(&s_snap, 0, sizeof(s_snap));
    for (int i = 0; i < 8; i++) s_snap.palette[i] = (uint8_t)i;
    memcpy(s_snap.color_rgb, k_std_table, sizeof(k_std_table));
    s_snap.dmd = 0x01;
    s_snap.valid = true;
}

/* ================================================================
 * Myš a klávesy
 * ================================================================ */

void pw_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    pw_frame();
}

ImVec2 pw_cell_center(unsigned col, unsigned row)
{
    const ImVec4 r = ui_test_rect("pcg.sheet");
    const float cell = pcg_view_ui_test_state()->cell_px;
    return ImVec2(r.x + ((float)col + 0.5f) * cell, r.y + ((float)row + 0.5f) * cell);
}

void pw_click_at(ImVec2 p)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    pw_frame();
    io.AddMouseButtonEvent(0, true);
    pw_frame();
    io.AddMouseButtonEvent(0, false);
    pw_frame();
    pw_frame();
    pw_mouse_away();
}

void pw_right_click_at(ImVec2 p)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    pw_frame();
    io.AddMouseButtonEvent(1, true);
    pw_frame();
    io.AddMouseButtonEvent(1, false);
    pw_frames(3);
}

void pw_drag(ImVec2 a, ImVec2 b)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(a.x, a.y);
    pw_frame();
    io.AddMouseButtonEvent(0, true);
    pw_frame();
    io.AddMousePosEvent((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    pw_frame();
    io.AddMousePosEvent(b.x, b.y);
    pw_frame();
    io.AddMouseButtonEvent(0, false);
    pw_frame();
    pw_frame();
    pw_mouse_away();
}

void pw_drag_button(ImVec2 a, ImVec2 b, int button)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(a.x, a.y);
    pw_frame();
    io.AddMouseButtonEvent(button, true);
    pw_frame();
    io.AddMousePosEvent((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    pw_frame();
    io.AddMousePosEvent(b.x, b.y);
    pw_frame();
    io.AddMouseButtonEvent(button, false);
    pw_frame();
    pw_frame();
    pw_mouse_away();
}

void pw_key_mod(ImGuiKey key, bool ctrl, bool shift)
{
    ImGuiIO &io = ImGui::GetIO();
    if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
    if (shift) io.AddKeyEvent(ImGuiMod_Shift, true);
    io.AddKeyEvent(key, true);
    pw_frame();
    io.AddKeyEvent(key, false);
    if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
    if (shift) io.AddKeyEvent(ImGuiMod_Shift, false);
    pw_frame();
}

void pw_nav_activate_keys(ImGuiKey key)
{
    /* šipky si arch a mapa přivlastní, kurzor navigace se jimi neukáže; zapne ho Tab, tady přímo */
    ImGui::SetNavCursorVisible(true);
    pw_key_mod(key, false, false);
    pw_frame();
}

void pw_focus_sheet_at(unsigned col, unsigned row)
{
    pw_frames(3);
    pw_click_at(pw_cell_center(col, row));
}

void pw_click_mark(const char *name)
{
    const ImVec4 r = ui_test_rect(name);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, name);
    pw_click_at(ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f));
}

void pw_escape(void)
{
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    pw_frame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    pw_frames(2);
}

void pw_wheel_at(ImVec2 p, float wheel, bool ctrl)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, true);
    pw_frames(2);
    io.AddMouseWheelEvent(0.0f, wheel);
    pw_frame();
    if (ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, false);
    pw_frames(3);
}

/* ================================================================
 * Obrazovka snímku
 * ================================================================ */

void pw_scr_set(unsigned x, unsigned y, unsigned code)
{
    const unsigned i = y * 40u + x;
    s_snap.vram_code[i] = (uint8_t)(code & 0xFFu);
    s_snap.vram_hi[i] = (uint8_t)(0x08u | ((code >> 2) & 0xC0u));
}

void pw_scr_obj_rows(unsigned x, unsigned y, unsigned n)
{
    pw_scr_set(x, y, n);
    pw_scr_set(x + 1u, y, n + 1u);
    pw_scr_set(x, y + 1u, n + 2u);
    pw_scr_set(x + 1u, y + 1u, n + 3u);
}
