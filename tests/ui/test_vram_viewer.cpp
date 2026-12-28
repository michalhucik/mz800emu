/**
 * @file   test_vram_viewer.cpp
 * @brief  Testy okna VRAM Viewer nad skutečným jádrem MZ-800 (bez okna SDL, bez GL a bez vlákna emulace).
 *
 * Test nastavuje roviny a registry jádra přímo, kreslí okno přes lepidlo a čte stav těla
 * z vram_viewer_view_test_state(); polohy prvků jsou ze značek ui_test_mark().
 *
 * @par Licence:
 * GPL-3.0-or-later.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* glib.h dřív než hlavičky jádra: ty ji vkládají uvnitř extern "C" (šablony C++ v glib) */
#include <glib.h>
#include <glib/gstdio.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/debugger/png_encode.h"
#include "emulator/debugger/vram_view/vram_draw.h"
#include "emulator/display.h"
#include "emulator/emulator.h"
#include "emulator/hw-generic/memory/memory.h"
#include "emulator/mzarch/mzarch.h"
#include "emulator/mzarch/mz800/gdg/mz800_gdg.h"
#include "emulator/mzarch/mz800/memory/mz800_memory.h"
}

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_doc.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_edit.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_files.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_view.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/** @brief Neproporcionální písmo (v aplikaci ho vrací myimgui.cpp). */
ImFont *myimgui_get_monospace_font(void)
{
    return ui_font_mono();
}

/** @brief Cíl posledního skoku do Memory Browseru. */
static int s_mb_kind, s_mb_sub, s_mb_offset;
/** @brief Schránka testu. */
static char s_clip[64];

/** @brief Stub: skok do Memory Browseru (v aplikaci membrowser_window.cpp) si jen zapamatuje cíl. */
void membrowser_window_show_at(int region_kind, int sub_id, uint32_t offset)
{
    s_mb_kind = region_kind;
    s_mb_sub = sub_id;
    s_mb_offset = (int)offset;
}

/** @brief Zápis do schránky testu. */
static void clip_set(ImGuiContext *, const char *text)
{
    snprintf(s_clip, sizeof(s_clip), "%s", text ? text : "");
}

static ImGuiContext *s_ctx;
/** @brief Blok kontextu, který se při rušení nevrátí (uikit si pamatuje ukazatel kontextu a číslo snímku). */
static void *s_ctx_keep;

static void *t_alloc(size_t size, void *)
{
    return malloc(size);
}

static void t_free(void *ptr, void *)
{
    if (ptr && ptr == s_ctx_keep) return;
    free(ptr);
}

static void frames(int n)
{
    while (n-- > 0) {
        ImGui::NewFrame();
        if (g_gui->showVramViewerWindow) vram_viewer_window_render(&g_gui->showVramViewerWindow);
        ImGui::EndFrame();
    }
}

static const st_VRAM_VIEWER_TEST *st(void)
{
    return vram_viewer_view_test_state();
}

/** @brief Klik do bodu; myš zůstane na místě. */
static void click(float x, float y)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    frames(1);
    io.AddMouseButtonEvent(0, true);
    frames(1);
    io.AddMouseButtonEvent(0, false);
    frames(2);
}

static void click_mark(const char *name)
{
    const ImVec4 r = ui_test_rect(name);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, name);
    click((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
}

static void mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    frames(1);
}

static void key(ImGuiKey k)
{
    ImGui::GetIO().AddKeyEvent(k, true);
    frames(1);
    ImGui::GetIO().AddKeyEvent(k, false);
    frames(1);
}

/** @brief Střed bodu obrazu na obrazovce (dlaždice 0). */
static ImVec2 image_point(int x, int y)
{
    const ImVec4 r = st()->tile_rect[0];
    const float z = st()->zoom;
    return ImVec2(r.x + ((float)x + 0.5f) * z, r.y + ((float)y + 0.5f) * z * (float)st()->layout.y_aspect);
}

void setUp(void)
{
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    ImGui::SetAllocatorFunctions(t_alloc, t_free, NULL);
    s_ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.DisplaySize = ImVec2(1920.0f, 1080.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Platform_SetClipboardTextFn = clip_set;
    s_clip[0] = 0;
    s_mb_kind = s_mb_sub = s_mb_offset = -1;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();

    vram_viewer_view_test_reset();
    mz800_memory_set_exvram(1);
    memset(g_memoryVRAM_I, 0, 0x2000);
    memset(g_memoryVRAM_II, 0, 0x2000);
    memset(g_memoryVRAM_III_WR, 0, 0x2000);
    memset(g_memoryVRAM_IV_WR, 0, 0x2000);
    g_gdg.regDMD = 0x00;
    g_gdg.regPAL0 = 0;
    g_gdg.regPAL1 = 1;
    g_gdg.regPAL2 = 2;
    g_gdg.regPAL3 = 15;
    g_gdg.regPALGRP = 0;
    g_gdg.regBOR = 0;
    /* obsluha zápisu na port jen ověří, že CPU existuje */
    if (!g_mzarch_main.cpu) g_mzarch_main.cpu = z80_create(NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    vram_viewer_window_test_write_result(VRAM_VIEWER_WRITE_OK);
    s_gui.showVramViewerWindow = true;
}

void tearDown(void)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    s_ctx_keep = s_ctx;
    ImGui::DestroyContext(s_ctx);
    s_ctx_keep = NULL;
    mz800_memory_set_exvram(1);
}

/** @brief Okno ukáže VRAM stroje v jeho režimu; bez změny se obraz neskládá znovu do textury. */
static void test_shows_machine_picture(void)
{
    g_memoryVRAM_I[41] = 0x01;  /* bod x 8, y 1: kód 1 -> PLT1 */
    g_memoryVRAM_II[41] = 0x03; /* body 8 a 9 */
    frames(3);
    TEST_ASSERT_EQUAL_INT(640, st()->layout.w);
    TEST_ASSERT_EQUAL_INT(200, st()->layout.h);
    TEST_ASSERT_EQUAL_INT(0, st()->notice);
    const uint8_t *img = vram_viewer_view_test_image();
    TEST_ASSERT_EQUAL_UINT8(15, img[640 + 16]);
    TEST_ASSERT_EQUAL_UINT8(2, img[640 + 18]);
    TEST_ASSERT_EQUAL_UINT8(0, img[640 + 20]);
    const unsigned renders = st()->renders;
    frames(3);
    TEST_ASSERT_EQUAL_UINT(renders, st()->renders);
    g_memoryVRAM_I[0] = 0xFF;
    frames(1);
    TEST_ASSERT_EQUAL_UINT(renders + 1, st()->renders);
}

/** @brief Vypnutí Follow machine podrží režim, i když ho stroj změní; zapnutí ho vrátí. */
static void test_follow_and_override(void)
{
    frames(3);
    click_mark("vv.follow");
    TEST_ASSERT_EQUAL_INT(0, vram_viewer_view_opts()->view.dmd);
    g_gdg.regDMD = 0x04;
    frames(2);
    TEST_ASSERT_EQUAL_INT(0, st()->layout.tile[0].dmd);
    click_mark("vv.follow");
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_DMD_MACHINE, vram_viewer_view_opts()->view.dmd);
    TEST_ASSERT_EQUAL_INT(4, st()->layout.tile[0].dmd);
    TEST_ASSERT_EQUAL_HEX8(0x04, g_gdg.regDMD);
}

/** @brief Freeze drží snímek; zavření okna zmrazení i přepsání zruší. */
static void test_freeze_and_close(void)
{
    frames(3);
    click_mark("vv.freeze");
    TEST_ASSERT_TRUE(vram_viewer_view_frozen());
    g_memoryVRAM_I[0] = 0x01;
    frames(2);
    TEST_ASSERT_EQUAL_UINT8(0, vram_viewer_view_test_image()[0]);
    vram_viewer_view_opts()->view.dmd = 6;
    vram_viewer_window_toggle();
    frames(2);
    vram_viewer_window_toggle();
    frames(2);
    TEST_ASSERT_FALSE(vram_viewer_view_frozen());
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_DMD_MACHINE, vram_viewer_view_opts()->view.dmd);
    TEST_ASSERT_EQUAL_UINT8(1, vram_viewer_view_test_image()[0]);
}

/** @brief Bod pod myší, výběr klikem a posun šipkami po bodech dat. */
static void test_pixel_hover_select_keys(void)
{
    frames(3);
    const ImVec2 p = image_point(21, 7);
    ImGui::GetIO().AddMousePosEvent(p.x, p.y);
    frames(2);
    TEST_ASSERT_TRUE(st()->have_pixel);
    TEST_ASSERT_EQUAL_INT(10, st()->pixel.x);
    TEST_ASSERT_EQUAL_INT(7, st()->pixel.y);
    TEST_ASSERT_EQUAL_HEX16(7 * 40 + 1, st()->pixel.byte[0].offset);
    TEST_ASSERT_EQUAL_HEX16(0x8000 + 7 * 40 + 1, st()->pixel.byte[0].cpu_addr);
    mouse_away();
    TEST_ASSERT_FALSE(st()->have_pixel);

    click(p.x, p.y);
    mouse_away();
    TEST_ASSERT_TRUE(st()->have_pixel);
    TEST_ASSERT_EQUAL_INT(10, st()->pixel.x);
    key(ImGuiKey_RightArrow);
    key(ImGuiKey_DownArrow);
    TEST_ASSERT_EQUAL_INT(11, st()->pixel.x);
    TEST_ASSERT_EQUAL_INT(8, st()->pixel.y);
    key(ImGuiKey_F);
    TEST_ASSERT_TRUE(vram_viewer_view_frozen());
}

/** @brief Pruhy: bez rozšíření VRAM, režim bez rámců, DMD 0Ch. */
static void test_notices(void)
{
    st_VRAM_VIEW_OPTS *o = &vram_viewer_view_opts()->view;
    mz800_memory_set_exvram(0);
    frames(2);
    TEST_ASSERT_EQUAL_INT(0, st()->notice);
    o->kind = VRAM_VIEW_PLANES;
    frames(1);
    TEST_ASSERT_EQUAL_INT(1, st()->notice);
    TEST_ASSERT_EQUAL_UINT8(15, vram_viewer_view_test_image()[(200 + VRAM_VIEW_GAP) * st()->layout.w]);
    mz800_memory_set_exvram(1);
    o->kind = VRAM_VIEW_FRAMES;
    o->dmd = 2;
    frames(1);
    TEST_ASSERT_EQUAL_INT(2, st()->notice);
    o->dmd = 0;
    frames(1);
    TEST_ASSERT_EQUAL_INT(0, st()->notice);
    TEST_ASSERT_EQUAL_INT(2, st()->layout.tiles);
    o->kind = VRAM_VIEW_SCREEN;
    o->dmd = 0x0C;
    frames(1);
    TEST_ASSERT_EQUAL_INT(3, st()->notice);
}

/** @brief Všechny pohledy s mřížkou bodů: obsah okna se vejde na šířku i při nejmenší velikosti a okno nemá posuvník. */
static void test_views_fit_window(void)
{
    vram_viewer_view_opts()->grid = VRAM_VIEWER_GRID_PIXELS;
    frames(2);
    ImGuiWindow *w = NULL;
    for (ImGuiWindow *i : GImGui->Windows)
        if (strstr(i->Name, "###vram_viewer") && !(i->Flags & ImGuiWindowFlags_ChildWindow)) w = i;
    TEST_ASSERT_NOT_NULL(w);
    for (int size = 0; size < 2; size++) {
        if (size) ImGui::SetWindowSize(w, ImVec2(820.0f, 520.0f));
        for (int kind = 0; kind < VRAM_VIEW_KIND_COUNT; kind++) {
            vram_viewer_view_opts()->view.kind = kind;
            frames(3);
            TEST_ASSERT_TRUE(st()->zoom > 0.0f);
            TEST_ASSERT_TRUE_MESSAGE(w->ContentSize.x <= w->WorkRect.GetWidth() + 1.0f, "the content is not wider than the window");
            TEST_ASSERT_TRUE_MESSAGE(w->ContentSize.y <= w->InnerRect.GetHeight() + 1.0f, "the content is not higher than the window");
        }
    }
}

/** @brief Najde podokno podle části jména. */
static ImGuiWindow *child(const char *part)
{
    for (ImGuiWindow *i : GImGui->Windows)
        if (i->WasActive && strstr(i->Name, part)) return i;
    TEST_FAIL_MESSAGE(part);
    return NULL;
}

/** @brief Fit ukáže celý obraz bez posuvníku; popisky neleží v datech a bod pod myší sedí v každé dlaždici. */
static void test_fit_shows_whole_picture(void)
{
    st_VRAM_VIEWER_OPTS *o = vram_viewer_view_opts();
    static const int c[][3] = {{VRAM_VIEW_FRAMES, 0, 0}, {VRAM_VIEW_FRAMES, 4, 0}, {VRAM_VIEW_SCREEN, 0, 1}, {VRAM_VIEW_PLANES, 0, 1}};
    frames(2);
    ImGuiWindow *w = child("VRAM Viewer###vram_viewer");
    for (const int *k : c) {
        o->view.kind = k[0];
        o->view.dmd = k[1];
        ImGui::SetWindowSize(w, k[2] ? ImVec2(820.0f, 520.0f) : ImVec2(1130.0f, 672.0f));
        frames(3);
        const ImGuiWindow *cv = child("##vv_canvas");
        TEST_ASSERT_FALSE(cv->ScrollbarX);
        TEST_ASSERT_FALSE(cv->ScrollbarY);
        for (int i = 0; i < st()->layout.tiles; i++) {
            const st_VRAM_VIEW_TILE *t = &st()->layout.tile[i];
            const ImVec4 r = st()->tile_rect[i];
            TEST_ASSERT_TRUE(cv->InnerRect.Contains(ImRect(r)));
            if (i) TEST_ASSERT_TRUE(r.y >= st()->tile_rect[0].w + 12.0f || r.y == st()->tile_rect[0].y);
            ImGui::GetIO().AddMousePosEvent(r.z - 0.25f, r.w - 0.25f);
            frames(2);
            TEST_ASSERT_TRUE(st()->have_pixel);
            TEST_ASSERT_EQUAL_INT(i, st()->pixel.tile);
            /* ImGui polohu myši zaokrouhlí na celý bod obrazovky, při 0,5x je to i předposlední bod */
            TEST_ASSERT_INT_WITHIN(1, t->w - 1, st()->pixel.x);
            TEST_ASSERT_INT_WITHIN(1, t->h - 1, st()->pixel.y);
            ImGui::GetIO().AddMousePosEvent(r.x + 1.0f, r.y - 4.0f);
            frames(2);
            TEST_ASSERT_FALSE(st()->have_pixel);
        }
    }
}

/** @brief Karta PIXEL má stejnou výšku s bodem i bez něj ve všech pohledech a v textu MZ-700. */
static void test_pixel_card_height(void)
{
    st_VRAM_VIEW_OPTS *o = &vram_viewer_view_opts()->view;
    for (int k = 0; k <= VRAM_VIEW_KIND_COUNT; k++) {
        o->kind = k % VRAM_VIEW_KIND_COUNT;
        o->dmd = k == VRAM_VIEW_KIND_COUNT ? 8 : 2;
        mouse_away();
        frames(3);
        const float y = child("##vv_card_machine")->Pos.y;
        TEST_ASSERT_FALSE(st()->have_pixel);
        const ImVec4 r = st()->tile_rect[0];
        ImGui::GetIO().AddMousePosEvent(r.x + 5.0f, r.y + 5.0f);
        frames(3);
        TEST_ASSERT_TRUE(st()->have_pixel);
        TEST_ASSERT_EQUAL_FLOAT(y, child("##vv_card_machine")->Pos.y);
    }
}

/** @brief Obraz jde za výběrem, který šipky posunou z výřezu. */
static void test_keys_scroll_to_selection(void)
{
    frames(3);
    vram_viewer_view_opts()->zoom = 4;
    frames(3);
    const ImVec2 p = image_point(4, 4);
    click(p.x, p.y);
    mouse_away();
    for (int i = 0; i < 120; i++) key(ImGuiKey_RightArrow);
    TEST_ASSERT_EQUAL_INT(122, st()->pixel.x);
    TEST_ASSERT_TRUE(st()->sel_visible);
    for (int i = 0; i < 100; i++) key(ImGuiKey_DownArrow);
    TEST_ASSERT_EQUAL_INT(104, st()->pixel.y);
    TEST_ASSERT_TRUE(st()->sel_visible);
}

/** @brief F zmrazí hned po otevření bez kliknutí do obrazu; Follow machine je v Planes a Raw zakázané. */
static void test_freeze_key_and_follow_disabled(void)
{
    frames(3);
    const float x = ui_test_rect("vv.follow").x;
    key(ImGuiKey_F);
    TEST_ASSERT_TRUE(vram_viewer_view_frozen());
    frames(2);
    TEST_ASSERT_EQUAL_FLOAT(x, ui_test_rect("vv.follow").x);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, child("##vv_canvas")->WindowBorderSize);
    key(ImGuiKey_F);
    TEST_ASSERT_FALSE(vram_viewer_view_frozen());
    vram_viewer_view_opts()->view.kind = VRAM_VIEW_PLANES;
    frames(2);
    click_mark("vv.follow");
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_DMD_MACHINE, vram_viewer_view_opts()->view.dmd);
}

/** @brief Registry PLT0 až PLT3, PALGRP a border stroje. */
static void check_regs(int p0, int p1, int p2, int p3, int grp, int bor)
{
    TEST_ASSERT_EQUAL_INT(p0, g_gdg.regPAL0);
    TEST_ASSERT_EQUAL_INT(p1, g_gdg.regPAL1);
    TEST_ASSERT_EQUAL_INT(p2, g_gdg.regPAL2);
    TEST_ASSERT_EQUAL_INT(p3, g_gdg.regPAL3);
    TEST_ASSERT_EQUAL_INT(grp, g_gdg.regPALGRP);
    TEST_ASSERT_EQUAL_INT(bor, g_gdg.regBOR);
}

/** @brief Výběr barvy: Esc nic nezmění a nezavře okno, volba přepne na Custom, stroj se změní až tlačítkem Write. */
static void test_palette_pick_and_write(void)
{
    st_VRAM_VIEW_OPTS *o = &vram_viewer_view_opts()->view;
    g_memoryVRAM_II[0] = 0x01; /* bod 0, 0: kód 2 */
    o->custom_plt[2] = 7;
    frames(3);
    click_mark("vv.plt2");
    TEST_ASSERT_TRUE(GImGui->OpenPopupStack.Size == 1);
    key(ImGuiKey_Escape);
    frames(2);
    TEST_ASSERT_TRUE(GImGui->OpenPopupStack.Size == 0);
    TEST_ASSERT_TRUE(s_gui.showVramViewerWindow);
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_PAL_MACHINE, o->palette);
    TEST_ASSERT_EQUAL_INT(7, o->custom_plt[2]);
    TEST_ASSERT_TRUE(vram_view_follows_machine(o));

    click_mark("vv.plt2");
    click_mark("vv.color10");
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_PAL_CUSTOM, o->palette);
    TEST_ASSERT_EQUAL_INT(1, o->custom_plt[1]);
    TEST_ASSERT_EQUAL_INT(10, o->custom_plt[2]);
    TEST_ASSERT_EQUAL_UINT8(10, vram_viewer_view_test_image()[0]);
    TEST_ASSERT_EQUAL_HEX(0x04, st()->pal_diff);
    check_regs(0, 1, 2, 15, 0, 0);

    click_mark("vv.border");
    click_mark("vv.color4");
    TEST_ASSERT_EQUAL_INT(4, vram_viewer_view_opts()->border);
    check_regs(0, 1, 2, 15, 0, 0);
    click_mark("vv.write");
    check_regs(0, 1, 10, 15, 0, 4);
    TEST_ASSERT_EQUAL_HEX(0, st()->pal_diff);
    TEST_ASSERT_EQUAL_INT(-1, vram_viewer_view_opts()->border);
    TEST_ASSERT_TRUE(st()->status_msg[0] != 0);
}

/** @brief Zmrazený pohled: Read i Write pracují se současným strojem, ne se zmrazeným snímkem. */
static void test_palette_frozen(void)
{
    st_VRAM_VIEW_OPTS *o = &vram_viewer_view_opts()->view;
    frames(3);
    click_mark("vv.read");
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_PAL_CUSTOM, o->palette);
    TEST_ASSERT_EQUAL_HEX(0, st()->pal_diff);
    click_mark("vv.freeze");
    g_gdg.regPAL1 = 6;
    frames(1);
    TEST_ASSERT_EQUAL_HEX(0x02, st()->pal_diff);
    click_mark("vv.write");
    check_regs(0, 1, 2, 15, 0, 0);
    g_gdg.regPAL3 = 9;
    frames(1);
    click_mark("vv.read");
    TEST_ASSERT_EQUAL_INT(9, o->custom_plt[3]);
}

/** @brief PALGRP v režimu se 16 barvami; odmítnutý zápis stroj nechá a řekne důvod. */
static void test_palette_group_and_refusal(void)
{
    st_VRAM_VIEWER_OPTS *o = vram_viewer_view_opts();
    g_gdg.regDMD = 2;
    frames(3);
    click_mark("vv.read");
    o->view.custom_palgrp = 2;
    o->border = 3;
    frames(1);
    TEST_ASSERT_EQUAL_HEX(VRAM_VIEW_DIFF_PALGRP, st()->pal_diff);
    vram_viewer_window_test_write_result(VRAM_VIEWER_WRITE_HISTORY_PAST);
    click_mark("vv.write");
    check_regs(0, 1, 2, 15, 0, 0);
    TEST_ASSERT_EQUAL_INT(3, o->border);
    TEST_ASSERT_NOT_NULL(strstr(st()->status_msg, "step-back history"));
    vram_viewer_window_test_write_result(VRAM_VIEWER_WRITE_OK);
    click_mark("vv.write");
    check_regs(0, 1, 2, 15, 2, 3);
}

/** @brief Pevné palety jdou zapsat, šedá ne; paleta stroje nemá co zapisovat. */
static void test_palette_fixed(void)
{
    st_VRAM_VIEW_OPTS *o = &vram_viewer_view_opts()->view;
    g_gdg.regPAL1 = 9;
    frames(3);
    click_mark("vv.write");
    check_regs(0, 9, 2, 15, 0, 0);
    o->palette = VRAM_VIEW_PAL_GRAY;
    frames(2);
    TEST_ASSERT_EQUAL_HEX(0, st()->pal_diff);
    click_mark("vv.plt1");
    TEST_ASSERT_EQUAL_INT(0, GImGui->OpenPopupStack.Size);
    click_mark("vv.write");
    check_regs(0, 9, 2, 15, 0, 0);
    o->palette = VRAM_VIEW_PAL_IDENTITY;
    frames(2);
    click_mark("vv.write");
    check_regs(0, 1, 2, 3, 0, 0);
    o->palette = VRAM_VIEW_PAL_BASIC;
    o->dmd = 4; /* dvě barvy: PLT2 a PLT3 režim nepoužívá */
    frames(2);
    click_mark("vv.write");
    check_regs(0, 15, 2, 3, 0, 0);
}

/** @brief Stroj v textu MZ-700: výška obrazu se nezmění, paleta se nezapíše, border ano. */
static void test_palette_text_mode(void)
{
    st_VRAM_VIEWER_OPTS *o = vram_viewer_view_opts();
    frames(3);
    const ImVec4 r = st()->tile_rect[0];
    TEST_ASSERT_EQUAL_FLOAT(1.0f, st()->zoom);
    g_gdg.regDMD = 8;
    frames(3);
    TEST_ASSERT_EQUAL_INT(1, st()->strip_rows);
    TEST_ASSERT_EQUAL_FLOAT(r.y, st()->tile_rect[0].y);
    TEST_ASSERT_EQUAL_FLOAT(r.w, st()->tile_rect[0].w);
    o->view.palette = VRAM_VIEW_PAL_BASIC;
    o->view.dmd = 1;
    o->border = 5;
    g_gdg.regPAL1 = 8;
    frames(2);
    TEST_ASSERT_EQUAL_HEX(0, st()->pal_diff);
    click_mark("vv.write");
    check_regs(0, 8, 2, 15, 0, 5);
    o->view.palette = VRAM_VIEW_PAL_MACHINE;
    frames(2);
    TEST_ASSERT_EQUAL_INT(4, st()->notice);
    click_mark("ui.notice_action");
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_PAL_IDENTITY, o->view.palette);
    TEST_ASSERT_EQUAL_INT(0, st()->notice);
}

/** @brief DMD 07h stroje upozorní na přepis sousední položky; jednobarevná paleta až po vteřině. */
static void test_palette_notices(void)
{
    st_VRAM_VIEW_OPTS *o = &vram_viewer_view_opts()->view;
    g_gdg.regDMD = 7;
    o->palette = VRAM_VIEW_PAL_CUSTOM;
    frames(3);
    TEST_ASSERT_EQUAL_INT(5, st()->notice);
    g_gdg.regDMD = 0;
    o->palette = VRAM_VIEW_PAL_MACHINE;
    g_gdg.regPAL1 = g_gdg.regPAL2 = g_gdg.regPAL3 = 0;
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    frames(30);
    TEST_ASSERT_EQUAL_INT(0, st()->notice);
    frames(40);
    TEST_ASSERT_EQUAL_INT(6, st()->notice);
}

/** @brief Pruh: v nejmenším okně dvě řady a nic přes okraj, v Planes a Raw chybí; pravý sloupec nemá posuvník. */
static void test_palette_strip_layout(void)
{
    st_VRAM_VIEW_OPTS *o = &vram_viewer_view_opts()->view;
    g_gdg.regDMD = 2;
    ImGuiWindow *w = NULL;
    for (int size = 0; size < 2; size++) {
        o->kind = VRAM_VIEW_SCREEN;
        frames(3);
        if (!w) w = child("VRAM Viewer###vram_viewer");
        if (size) ImGui::SetWindowSize(w, ImVec2(820.0f, 520.0f));
        frames(3);
        TEST_ASSERT_EQUAL_INT(size + 1, st()->strip_rows);
        const ImGuiWindow *s = child("##vv_strip");
        TEST_ASSERT_TRUE(s->ContentSize.x <= s->WorkRect.GetWidth() + 1.0f);
        TEST_ASSERT_TRUE(s->Rect().Contains(ImRect(ui_test_rect("vv.write"))));
        TEST_ASSERT_TRUE(ui_test_rect("vv.read").x > ui_test_rect("vv.border").z);
        if (size) TEST_ASSERT_FLOAT_WITHIN(1.0f, 8.0f, ui_test_rect("vv.border").y - ui_test_rect("vv.plt0").w);
        if (!size) TEST_ASSERT_FALSE(child("##vv_right")->ScrollbarY);
        o->kind = VRAM_VIEW_PLANES;
        frames(2);
        TEST_ASSERT_EQUAL_INT(0, st()->strip_rows);
        if (!size) TEST_ASSERT_EQUAL_FLOAT(1.0f, st()->zoom);
    }
}

/** @brief Stroj v DMD 07h: po zápisu mají správnou barvu všechny položky, které pohled používá. */
static void test_palette_write_mode7(void)
{
    st_VRAM_VIEW_OPTS *o = &vram_viewer_view_opts()->view;
    g_gdg.regDMD = 7;
    o->palette = VRAM_VIEW_PAL_CUSTOM;
    static const int c[4] = {3, 1, 5, 6};
    memcpy(o->custom_plt, c, sizeof(c));
    frames(3);
    click_mark("vv.write"); /* pohled 07h používá PLT0 a PLT3, sousední položky jdou s nimi */
    check_regs(3, 3, 6, 6, 0, 0);
    TEST_ASSERT_EQUAL_HEX(0, st()->pal_diff);
    o->dmd = 0; /* pohled se čtyřmi barvami */
    o->custom_plt[0] = 4;
    frames(2);
    click_mark("vv.write");
    check_regs(4, 1, 5, 6, 0, 0);
    TEST_ASSERT_EQUAL_HEX(0, st()->pal_diff);
}

/** @brief Vybraný border: Read ho nechá, Follow machine zruší; PALGRP z nabídky přepne na Custom. */
static void test_palette_border_and_group_menu(void)
{
    st_VRAM_VIEWER_OPTS *o = vram_viewer_view_opts();
    g_gdg.regDMD = 2;
    frames(3);
    o->border = 6;
    frames(1);
    click_mark("vv.read");
    TEST_ASSERT_EQUAL_INT(6, o->border);
    click_mark("vv.follow");
    TEST_ASSERT_TRUE(vram_view_follows_machine(&o->view));
    TEST_ASSERT_EQUAL_INT(-1, o->border);
    click_mark("vv.palgrp");
    frames(2);
    key(ImGuiKey_DownArrow);
    key(ImGuiKey_Enter);
    frames(2);
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_PAL_CUSTOM, o->view.palette);
    TEST_ASSERT_EQUAL_INT(1, o->view.custom_palgrp);
    TEST_ASSERT_EQUAL_HEX(VRAM_VIEW_DIFF_PALGRP, st()->pal_diff);
}

/** @brief Stroj přejde do textu MZ-700 s otevřeným výběrem barvy: výběr se zavře a vlastní paleta zůstane. */
static void test_palette_picker_closes_in_text(void)
{
    st_VRAM_VIEW_OPTS *o = &vram_viewer_view_opts()->view;
    o->palette = VRAM_VIEW_PAL_IDENTITY;
    frames(3);
    click_mark("vv.plt1");
    TEST_ASSERT_EQUAL_INT(1, GImGui->OpenPopupStack.Size);
    g_gdg.regDMD = 8;
    frames(2);
    TEST_ASSERT_EQUAL_INT(0, GImGui->OpenPopupStack.Size);
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_PAL_IDENTITY, o->palette);
}

/** @brief S upozorněním se obraz vejde celý bez posuvníku: Screen 1x, Frames i v nejmenším okně. */
static void test_fit_with_notice(void)
{
    st_VRAM_VIEW_OPTS *o = &vram_viewer_view_opts()->view;
    g_gdg.regDMD = 8;
    o->dmd = 0;
    for (int size = 0; size < 2; size++) {
        for (int kind = VRAM_VIEW_SCREEN; kind <= VRAM_VIEW_FRAMES; kind++) {
            o->kind = kind;
            frames(3);
            if (size) ImGui::SetWindowSize(child("VRAM Viewer###vram_viewer"), ImVec2(820.0f, 520.0f));
            frames(3);
            TEST_ASSERT_EQUAL_INT(4, st()->notice);
            if (!size && kind == VRAM_VIEW_SCREEN) TEST_ASSERT_EQUAL_FLOAT(1.0f, st()->zoom);
            const ImGuiWindow *cv = child("##vv_canvas");
            TEST_ASSERT_FALSE(cv->ScrollbarY);
            for (int i = 0; i < st()->layout.tiles; i++) TEST_ASSERT_TRUE(cv->InnerRect.Contains(ImRect(st()->tile_rect[i])));
        }
    }
}

/** @brief Jen klávesnicí: Tab na PLT1, Enter, šipka, Enter změní barvu. */
static void test_palette_keyboard(void)
{
    st_VRAM_VIEW_OPTS *o = &vram_viewer_view_opts()->view;
    frames(3);
    const ImVec4 r = ui_test_rect("vv.plt1");
    int i = 0;
    for (; i < 60; i++) {
        key(ImGuiKey_Tab);
        ImGuiWindow *nw = GImGui->NavWindow;
        if (!nw || !strstr(nw->Name, "##vv_strip")) continue;
        const ImRect rel = nw->NavRectRel[0];
        if (fabsf(nw->DC.CursorStartPos.x + rel.Min.x - r.x) < 2.0f && fabsf(nw->DC.CursorStartPos.y + rel.Min.y - r.y) < 4.0f) break;
    }
    TEST_ASSERT_TRUE_MESSAGE(i < 60, "Tab reaches PLT1");
    key(ImGuiKey_Enter);
    frames(2);
    TEST_ASSERT_EQUAL_INT(1, GImGui->OpenPopupStack.Size);
    key(ImGuiKey_RightArrow);
    key(ImGuiKey_Enter);
    frames(2);
    TEST_ASSERT_EQUAL_INT(0, GImGui->OpenPopupStack.Size);
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_PAL_CUSTOM, o->palette);
    TEST_ASSERT_EQUAL_INT(2, o->custom_plt[1]);
}

/** @brief Pravý klik do bodu; myš zůstane na místě. */
static void right_click(float x, float y)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);
    frames(1);
    io.AddMouseButtonEvent(1, true);
    frames(1);
    io.AddMouseButtonEvent(1, false);
    frames(2);
}

/** @brief Nabídka bodu: pravý klik vybere bod, položky otevřou Memory Browser a kopírují adresy. */
static void test_point_menu(void)
{
    frames(3);
    const ImVec2 p = image_point(21, 7);
    right_click(p.x, p.y);
    TEST_ASSERT_EQUAL_INT(1, GImGui->OpenPopupStack.Size);
    click_mark("vv.menu_show");
    TEST_ASSERT_EQUAL_INT(REGION_KIND_VRAM_PHYS_PLANE, s_mb_kind);
    TEST_ASSERT_EQUAL_INT(0, s_mb_sub);
    TEST_ASSERT_EQUAL_HEX16(7 * 40 + 1, s_mb_offset);
    TEST_ASSERT_EQUAL_INT(0, GImGui->OpenPopupStack.Size);

    right_click(p.x, p.y);
    click_mark("vv.menu_cpu");
    TEST_ASSERT_EQUAL_STRING("0x8119", s_clip);
    right_click(p.x, p.y);
    click_mark("vv.menu_offset");
    TEST_ASSERT_EQUAL_STRING("0x0119", s_clip);

    /* klávesa Menu na vybraném bodu; Esc zavře jen nabídku */
    click(p.x, p.y);
    key(ImGuiKey_Menu);
    frames(1);
    TEST_ASSERT_EQUAL_INT(1, GImGui->OpenPopupStack.Size);
    key(ImGuiKey_Escape);
    frames(1);
    TEST_ASSERT_EQUAL_INT(0, GImGui->OpenPopupStack.Size);
    TEST_ASSERT_TRUE(g_gui->showVramViewerWindow);
}

/** @brief PNG: rozměr s poměrem stran, barvy schématu Normal i při jiném schématu displeje, mezery průhledné. */
static void test_png(void)
{
    g_memoryVRAM_I[0] = 0x01; /* bod 0: kód 1 -> PLT1 = 1 */
    const en_DISPLAY_COLOR_SCHEMA keep = g_display.color_schema;
    display_set_colors(DISPLAY_GREEN);
    frames(3);
    click_mark("vv.save");
    click_mark("vv.save_png");
    size_t len = 0;
    const uint8_t *png = vv_files_test_pending(&len);
    display_set_colors(keep);
    TEST_ASSERT_NOT_NULL(png);
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    TEST_ASSERT_EQUAL_MEMORY(sig, png, 8);
    TEST_ASSERT_EQUAL_INT(640, png[18] << 8 | png[19]);
    TEST_ASSERT_EQUAL_INT(400, png[22] << 8 | png[23]);

    /* obsah: zdvojené řádky, barva ze schématu Normal, bod bez dat průhledný */
    static st_VRAM_VIEW_SNAP snap;
    memset(&snap, 0x55, sizeof(snap)); /* i tabulka barev displeje: nesmí se použít */
    snap.valid = true;
    snap.dmd = 0;
    snap.palette.palgrp = 0;
    snap.palette.plt[1] = 6;
    st_VRAM_VIEW_LAYOUT l;
    memset(&l, 0, sizeof(l));
    l.w = 2;
    l.h = 2;
    l.y_aspect = 2;
    const uint8_t img[4] = {6, VRAM_VIEW_NO_DATA, 0, 6};
    const uint32_t c6 = g_display_predef_colors[6], c0 = g_display_predef_colors[0];
    st_VRAM_VIEW_OPTS o = vram_viewer_view_opts()->view;
    uint8_t *px = vv_files_rgba(&snap, &o, &l, img);
    TEST_ASSERT_NOT_NULL(px);
#define PX(x, y) ((uint32_t)px[((y) * 2 + (x)) * 4] << 16 | (uint32_t)px[((y) * 2 + (x)) * 4 + 1] << 8 | px[((y) * 2 + (x)) * 4 + 2])
#define PA(x, y) px[((y) * 2 + (x)) * 4 + 3]
    for (int y = 0; y < 2; y++) {
        TEST_ASSERT_EQUAL_HEX32(c6, PX(0, y));
        TEST_ASSERT_EQUAL_HEX8(0xFF, PA(0, y));
        TEST_ASSERT_EQUAL_HEX8(0, PA(1, y));
        TEST_ASSERT_EQUAL_HEX32(c0, PX(0, y + 2));
        TEST_ASSERT_EQUAL_HEX8(0xFF, PA(0, y + 2));
        TEST_ASSERT_EQUAL_HEX32(c6, PX(1, y + 2));
    }
#undef PX
#undef PA
    g_free(px);
}

/** @brief Cesta dočasného souboru testu. */
static const char *tmp_path(void)
{
    static char *p;
    if (!p) p = g_build_filename(g_get_tmp_dir(), "mz_vram_viewer_test.bin", NULL);
    return p;
}

/** @brief Uložení všech rovin a načtení zpět: dotaz, zápis až po potvrzení, bajty shodné. */
static void test_planes_round_trip(void)
{
    uint8_t *const pl[4] = {g_memoryVRAM_I, g_memoryVRAM_II, g_memoryVRAM_III_WR, g_memoryVRAM_IV_WR};
    static uint8_t want[4][0x2000];
    for (int p = 0; p < 4; p++)
        for (int i = 0; i < 0x2000; i++) want[p][i] = pl[p][i] = (uint8_t)(i * 7 + (i >> 8) + p * 31);
    frames(3);
    click_mark("vv.save");
    click_mark("vv.planes_all");
    size_t len = 0;
    TEST_ASSERT_NOT_NULL(vv_files_test_pending(&len));
    TEST_ASSERT_EQUAL_UINT(32768, len);
    memset(pl[0], 0, 0x2000); /* změna stroje po volbě se do souboru nedostane */
    vv_files_test_save(tmp_path());
    TEST_ASSERT_NULL(vv_files_test_pending(&len));
    TEST_ASSERT_EQUAL_INT(0, vv_files_test_modal());

    for (int p = 0; p < 4; p++) memset(pl[p], 0, 0x2000);
    vv_files_test_load(tmp_path(), VV_PLANES_ALL);
    TEST_ASSERT_EQUAL_INT(1, vv_files_test_modal());
    frames(3);
    TEST_ASSERT_EQUAL_HEX8(0, pl[1][5]);
    key(ImGuiKey_Escape);
    frames(2);
    TEST_ASSERT_EQUAL_INT(0, vv_files_test_modal());
    TEST_ASSERT_TRUE(g_gui->showVramViewerWindow);
    TEST_ASSERT_EQUAL_HEX8(0, pl[1][5]);

    vv_files_test_load(tmp_path(), VV_PLANES_ALL);
    frames(3);
    frames(3);
    click_mark("ui.modal_ok");
    frames(2);
    for (int p = 0; p < 4; p++) TEST_ASSERT_EQUAL_MEMORY(want[p], pl[p], 0x2000);
}

/** @brief Jedna rovina jde jen do svého cíle; špatná velikost, chybějící rozšíření a odmítnutý zápis VRAM nezmění. */
static void test_plane_load_checks(void)
{
    static uint8_t data[4 * 0x2000 + 1];
    memset(data, 0xA5, sizeof(data));
    frames(3);
    TEST_ASSERT_TRUE(g_file_set_contents(tmp_path(), (const char *)data, 0x2000, NULL));
    vv_files_test_load(tmp_path(), 2);
    frames(3);
    frames(3);
    click_mark("ui.modal_ok");
    frames(2);
    TEST_ASSERT_EQUAL_HEX8(0xA5, g_memoryVRAM_III_WR[0x1FFF]);
    TEST_ASSERT_EQUAL_HEX8(0, g_memoryVRAM_I[0]);
    TEST_ASSERT_EQUAL_HEX8(0, g_memoryVRAM_II[0x1FFF]);
    TEST_ASSERT_EQUAL_HEX8(0, g_memoryVRAM_IV_WR[0]);

    /* odmítnutý zápis */
    static const struct { en_VRAM_VIEWER_WRITE res; const char *msg; } refused[] = {
        {VRAM_VIEWER_WRITE_HISTORY_PAST, "past of the step-back history"},
        {VRAM_VIEWER_WRITE_REPLAY_PAUSE, "While recording a replay"},
        {VRAM_VIEWER_WRITE_FAILED, "Writing to the machine failed"},
    };
    for (const auto &r : refused) {
        vram_viewer_window_test_write_result(r.res);
        vv_files_test_load(tmp_path(), 0);
        frames(3);
        frames(3);
        click_mark("ui.modal_ok");
        frames(2);
        TEST_ASSERT_EQUAL_HEX8(0, g_memoryVRAM_I[0]);
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(st()->status_msg, r.msg), r.msg);
    }
    vram_viewer_window_test_write_result(VRAM_VIEWER_WRITE_OK);

    static const size_t bad_all[] = {0, 0x2000, 0x4001, 0x6000, sizeof(data)};
    for (size_t n : bad_all) {
        TEST_ASSERT_TRUE(g_file_set_contents(tmp_path(), (const char *)data, (gssize)n, NULL));
        vv_files_test_load(tmp_path(), VV_PLANES_ALL);
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, vv_files_test_modal(), "size");
        frames(3);
        key(ImGuiKey_Enter);
        frames(2);
        TEST_ASSERT_EQUAL_INT(0, vv_files_test_modal());
    }
    vv_files_test_load(tmp_path(), 1);
    TEST_ASSERT_EQUAL_INT(2, vv_files_test_modal());
    frames(3);
    key(ImGuiKey_Enter);
    frames(2);

    /* bez rozšíření: 32768 bajtů ne, 16384 ano */
    mz800_memory_set_exvram(0);
    frames(3);
    TEST_ASSERT_TRUE(g_file_set_contents(tmp_path(), (const char *)data, 0x8000, NULL));
    vv_files_test_load(tmp_path(), VV_PLANES_ALL);
    TEST_ASSERT_EQUAL_INT(2, vv_files_test_modal());
    frames(3);
    key(ImGuiKey_Enter);
    frames(2);
    TEST_ASSERT_TRUE(g_file_set_contents(tmp_path(), (const char *)data, 0x4000, NULL));
    vv_files_test_load(tmp_path(), VV_PLANES_ALL);
    frames(3);
    frames(3);
    click_mark("ui.modal_ok");
    frames(2);
    TEST_ASSERT_EQUAL_HEX8(0xA5, g_memoryVRAM_I[0]);
    TEST_ASSERT_EQUAL_HEX8(0xA5, g_memoryVRAM_II[0x1FFF]);
    (void)g_remove(tmp_path());
    vv_files_test_load(tmp_path(), 0);
    TEST_ASSERT_EQUAL_INT(2, vv_files_test_modal());
    frames(3);
    key(ImGuiKey_Enter);
    frames(2);
    TEST_ASSERT_EQUAL_INT(0, vv_files_test_modal());
}

/** @brief Nabídka drží bod z okamžiku otevření, i když program mezitím změní režim a scroll. */
static void test_point_menu_keeps_pixel(void)
{
    frames(3);
    const ImVec2 p = image_point(21, 7);
    right_click(p.x, p.y);
    g_gdg.regDMD = 0x04; /* 640 x 200: tentýž bod leží jinde */
    frames(2);
    TEST_ASSERT_EQUAL_INT(1, GImGui->OpenPopupStack.Size);
    click_mark("vv.menu_offset");
    TEST_ASSERT_EQUAL_STRING("0x0119", s_clip);
}

/** @brief Nabídka v textu MZ-700 (dva bajty roviny I), v Planes a v Raw (bez adresy CPU). */
static void test_point_menu_views(void)
{
    g_gdg.regDMD = 0x08;
    frames(3);
    ImVec2 p = image_point(17, 9); /* buňka 1, 1 nebo 2, 1 podle šířky bodu */
    right_click(p.x, p.y);
    TEST_ASSERT_EQUAL_INT(2, st()->pixel.n);
    const int ch = st()->pixel.byte[0].offset;
    click_mark("vv.menu_show");
    TEST_ASSERT_EQUAL_INT(0, s_mb_sub);
    TEST_ASSERT_EQUAL_HEX16(ch, s_mb_offset);

    g_gdg.regDMD = 0x00;
    static const en_VRAM_VIEW_KIND kinds[] = {VRAM_VIEW_PLANES, VRAM_VIEW_RAW};
    for (en_VRAM_VIEW_KIND k : kinds) {
        vram_viewer_view_opts()->view.kind = k;
        frames(3);
        p = image_point(9, 1);
        right_click(p.x, p.y);
        TEST_ASSERT_EQUAL_INT(1, st()->pixel.n);
        TEST_ASSERT_EQUAL_INT(-1, st()->pixel.byte[0].cpu_addr);
        const int off = st()->pixel.byte[0].offset;
        char want[16];
        snprintf(want, sizeof(want), "0x%04X", (unsigned)off);
        click_mark("vv.menu_offset");
        TEST_ASSERT_EQUAL_STRING(want, s_clip);
    }
}

/** @brief Ze zmrazeného pohledu se uloží zmrazený obsah; načtení se řídí živým osazením VRAM. */
static void test_files_frozen(void)
{
    memset(g_memoryVRAM_I, 0x3C, 0x2000);
    frames(3);
    click_mark("vv.freeze");
    memset(g_memoryVRAM_I, 0, 0x2000);
    mz800_memory_set_exvram(0);
    frames(2);
    click_mark("vv.save");
    click_mark("vv.planes_all");
    size_t len = 0;
    const uint8_t *d = vv_files_test_pending(&len);
    TEST_ASSERT_NOT_NULL(d);
    TEST_ASSERT_EQUAL_UINT(32768, len);
    TEST_ASSERT_EACH_EQUAL_HEX8(0x3C, d, 0x2000);
    vv_files_test_save(tmp_path());
    vv_files_test_load(tmp_path(), VV_PLANES_ALL);
    TEST_ASSERT_EQUAL_INT(2, vv_files_test_modal());
    frames(3);
    key(ImGuiKey_Enter);
    frames(2);
    mz800_memory_set_exvram(1);
    vv_files_test_load(tmp_path(), VV_PLANES_ALL);
    frames(3);
    frames(3);
    click_mark("ui.modal_ok");
    frames(2);
    TEST_ASSERT_EQUAL_HEX8(0x3C, g_memoryVRAM_I[0x1FFF]);
    (void)g_remove(tmp_path());
}

/** @brief Zavření okna zahodí data čekající na uložení i otevřený dotaz; VRAM se nezmění. */
static void test_close_drops_files(void)
{
    static const uint8_t data[0x2000] = {0xA5};
    frames(3);
    click_mark("vv.save");
    click_mark("vv.planes_all");
    size_t len = 0;
    TEST_ASSERT_NOT_NULL(vv_files_test_pending(&len));
    TEST_ASSERT_TRUE(g_file_set_contents(tmp_path(), (const char *)data, sizeof(data), NULL));
    vv_files_test_load(tmp_path(), 0);
    (void)g_remove(tmp_path());
    frames(3);
    TEST_ASSERT_EQUAL_INT(1, vv_files_test_modal());
    vram_viewer_window_toggle();
    frames(2);
    TEST_ASSERT_NULL(vv_files_test_pending(&len));
    TEST_ASSERT_EQUAL_INT(0, vv_files_test_modal());
    vram_viewer_window_toggle();
    frames(3);
    key(ImGuiKey_Enter);
    frames(2);
    TEST_ASSERT_EQUAL_INT(0, vv_files_test_modal());
    TEST_ASSERT_EQUAL_HEX8(0, g_memoryVRAM_I[0]);
}

/** @brief Odpojení a nové zapojení rozšíření VRAM za běhu: okno roviny III a IV znovu najde. */
static void test_exvram_toggle(void)
{
    g_gdg.regDMD = 0x02;
    g_memoryVRAM_III_WR[0] = 0x01; /* bod 0: kód 4 */
    frames(3);
    TEST_ASSERT_EQUAL_UINT8(4, vram_viewer_view_test_image()[0]);
    mz800_memory_set_exvram(0);
    frames(2);
    dbgapi_regions_refresh(); /* cizí výčet bez rovin III a IV */
    frames(2);
    TEST_ASSERT_EQUAL_UINT8(12, vram_viewer_view_test_image()[0]); /* neosazené roviny = 0FFh */
    mz800_memory_set_exvram(1);
    frames(2);
    TEST_ASSERT_EQUAL_UINT8(4, vram_viewer_view_test_image()[0]);
}

/** @brief Volba nabídky Save s danou značkou. */
static void save_menu(const char *mark)
{
    click_mark("vv.save");
    click_mark(mark);
}

/** @brief Uložení do .mzvram, otevření v okně (stroj beze změny) a zápis celého obrázku do stroje. */
static void test_picture_round_trip(void)
{
    for (int i = 0; i < 0x2000; i++) {
        g_memoryVRAM_I[i] = (uint8_t)(i * 7);
        g_memoryVRAM_IV_WR[i] = (uint8_t)(i * 5 + 1);
    }
    g_gdg.regDMD = 2;
    g_gdg.regPAL1 = 9;
    g_gdg.regPALGRP = 3;
    g_gdg.regBOR = 6;
    frames(3);
    save_menu("vv.save_picture");
    vv_files_test_save(tmp_path());

    memset(g_memoryVRAM_I, 0, 0x2000);
    memset(g_memoryVRAM_IV_WR, 0, 0x2000);
    g_gdg.regDMD = 8;
    g_gdg.regPAL1 = 1;
    g_gdg.regPALGRP = 0;
    g_gdg.regBOR = 0;
    vram_viewer_view_opts()->view.kind = VRAM_VIEW_RAW;
    click_mark("vv.freeze");
    vv_files_test_load(tmp_path(), VV_LOAD_PICTURE);
    frames(3);
    TEST_ASSERT_TRUE(vv_doc_open());
    TEST_ASSERT_FALSE(vram_viewer_view_frozen());
    TEST_ASSERT_EQUAL_INT(0, st()->notice); /* kreslení: pruh by ubral místo */
    vram_viewer_view_opts()->view.kind = VRAM_VIEW_PLANES;
    frames(2);
    TEST_ASSERT_EQUAL_INT(7, st()->notice);
    vram_viewer_view_opts()->view.kind = VRAM_VIEW_SCREEN;
    frames(2);
    TEST_ASSERT_EQUAL_INT(2, st()->layout.tile[0].dmd);
    TEST_ASSERT_EQUAL_UINT8(0, g_memoryVRAM_I[1]);
    TEST_ASSERT_EQUAL_HEX8(8, g_gdg.regDMD);

    /* zavření okna obrázek nezahodí, F ho nezmrazí */
    key(ImGuiKey_F);
    TEST_ASSERT_FALSE(vram_viewer_view_frozen());
    vram_viewer_window_toggle();
    frames(2);
    vram_viewer_window_toggle();
    frames(3);
    TEST_ASSERT_TRUE(vv_doc_open());

    click_mark("vv.doc_write");
    TEST_ASSERT_EQUAL_INT(3, vv_files_test_modal());
    frames(12);
    frames(3);
    click_mark("ui.modal_ok"); /* hlavní volba je Write all */
    frames(3);
    TEST_ASSERT_EQUAL_INT(0, vv_files_test_modal());
    TEST_ASSERT_EQUAL_HEX8(2, g_gdg.regDMD);
    TEST_ASSERT_EQUAL_INT(9, g_gdg.regPAL1);
    TEST_ASSERT_EQUAL_INT(3, g_gdg.regPALGRP);
    TEST_ASSERT_EQUAL_INT(6, g_gdg.regBOR);
    for (int i = 0; i < 0x2000; i++) {
        TEST_ASSERT_EQUAL_HEX8((uint8_t)(i * 7), g_memoryVRAM_I[i]);
        TEST_ASSERT_EQUAL_HEX8((uint8_t)(i * 5 + 1), g_memoryVRAM_IV_WR[i]);
    }
    click_mark("vv.doc_live");
    frames(2);
    TEST_ASSERT_FALSE(vv_doc_open());
    TEST_ASSERT_EQUAL_INT(0, st()->notice);
}

/** @brief Obrázek nese to, co je vidět: posun HW scrollu je v rovinách. */
static void test_picture_bakes_scroll(void)
{
    static st_VRAM_VIEW_SNAP s;
    static st_VRAM_PIC pic;
    st_VRAM_VIEW_OPTS o;
    vram_view_opts_default(&o);
    memset(&s, 0, sizeof(s));
    s.valid = true;
    s.has_exvram = 0;
    for (int i = 0; i < 0x2000; i++) {
        s.plane[0][i] = (uint8_t)(i / 40);
        s.plane[2][i] = s.plane[3][i] = 0xFF;
    }
    s.scroll_sof = 8 * 40;
    s.scroll_sw = 200 * 40;
    s.scroll_sea = 200 * 40;
    s.scroll_enabled = 1;
    vv_files_picture(&s, &o, &pic);
    TEST_ASSERT_EQUAL_HEX8(0x03, pic.plane_mask);
    TEST_ASSERT_EQUAL_HEX8(8, pic.plane[0][0]);
    TEST_ASSERT_EQUAL_HEX8(0, pic.plane[0][192 * 40]);
    TEST_ASSERT_EQUAL_HEX8(204, pic.plane[0][0x1FFF]); /* bajty za obrazem zůstanou */
    o.scroll = VRAM_VIEW_SCROLL_OFF;
    vv_files_picture(&s, &o, &pic);
    TEST_ASSERT_EQUAL_HEX8(0, pic.plane[0][0]);
    o.dmd = 2; /* režim potřebuje roviny III a IV */
    vv_files_picture(&s, &o, &pic);
    TEST_ASSERT_EQUAL_HEX8(0x0F, pic.plane_mask);
}

/** @brief Zapíše do dočasného souboru PNG 320x200: vlevo barva @p a, vpravo @p b (IGRB). */
static void make_png(int a, int b)
{
    uint8_t *px = (uint8_t *)g_malloc(320 * 200 * 4);
    for (int i = 0; i < 320 * 200; i++) {
        const uint32_t c = g_display_predef_colors[(i % 320) < 160 ? a : b];
        px[i * 4] = (uint8_t)(c >> 16);
        px[i * 4 + 1] = (uint8_t)(c >> 8);
        px[i * 4 + 2] = (uint8_t)c;
        px[i * 4 + 3] = 255;
    }
    size_t len = 0;
    uint8_t *png = png_encode_rgba(px, 320, 200, &len);
    TEST_ASSERT_TRUE(g_file_set_contents(tmp_path(), (const char *)png, (gssize)len, NULL));
    g_free(png);
    g_free(px);
}

/** @brief PNG se převede do režimu stroje; jiný režim a pevná paleta ho převedou znovu ze zdroje. */
static void test_picture_png_import(void)
{
    make_png(10, 6);
    frames(2);
    vv_files_test_load(tmp_path(), VV_LOAD_PICTURE);
    frames(3);
    TEST_ASSERT_TRUE(vv_doc_open());
    TEST_ASSERT_TRUE(vv_doc_info()->png);
    TEST_ASSERT_TRUE(vv_doc_info()->exact);
    TEST_ASSERT_FALSE(vv_doc_info()->dirty);
    TEST_ASSERT_EQUAL_INT(0, st()->layout.tile[0].dmd);
    const uint8_t *img = vram_viewer_view_test_image();
    TEST_ASSERT_EQUAL_UINT8(10, img[0]);
    TEST_ASSERT_EQUAL_UINT8(6, img[639]);
    TEST_ASSERT_TRUE(ui_test_rect("vv.colors").z > 0.0f);

    vv_doc_set_mode(4);
    frames(2);
    TEST_ASSERT_EQUAL_UINT8(10, img[0]);
    TEST_ASSERT_EQUAL_UINT8(6, img[639]);
    vv_doc_set_mode(2);
    frames(2);
    TEST_ASSERT_EQUAL_UINT8(10, img[0]);

    /* pevná paleta: po změně barvy se bere nejbližší, zdroj se neztrácí */
    vv_doc_set_mode(0);
    vv_doc_set_best_palette(false);
    st_VRAM_SIM_PALETTE p = {{0, 1, 2, 15}, 0};
    vv_doc_set_palette(&p);
    frames(2);
    TEST_ASSERT_FALSE(vv_doc_info()->exact);
    TEST_ASSERT_EQUAL_UINT8(2, img[0]);
    vv_doc_set_best_palette(true);
    frames(2);
    TEST_ASSERT_TRUE(vv_doc_info()->exact);
    TEST_ASSERT_EQUAL_UINT8(10, img[0]);
}

/** @brief Fit: u šířky 320 i zvětšení 1,5x (bod má 3 body obrazovky), u šířky 640 jen celé. */
static void test_fit_half_steps(void)
{
    g_gdg.regDMD = 0;
    frames(2);
    ImGui::SetWindowSize(child("VRAM Viewer###vram_viewer"), ImVec2(1500.0f, 900.0f));
    frames(3);
    TEST_ASSERT_EQUAL_FLOAT(1.5f, st()->zoom);
    g_gdg.regDMD = 4;
    frames(3);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, st()->zoom);
}

/** @brief Pruh palety upravuje obrázek, ne vlastní paletu okna; do stroje z něj nejde zapsat. */
static void test_picture_palette_edit(void)
{
    make_png(10, 6);
    vv_files_test_load(tmp_path(), VV_LOAD_PICTURE);
    frames(3);
    const int custom = vram_viewer_view_opts()->view.custom_plt[0];
    const int plt0 = vv_doc_snap(NULL)->palette.plt[0];
    click_mark("vv.plt0");
    click_mark("vv.color9");
    TEST_ASSERT_NOT_EQUAL(9, plt0);
    TEST_ASSERT_EQUAL_INT(9, vv_doc_snap(NULL)->palette.plt[0]);
    TEST_ASSERT_EQUAL_INT(custom, vram_viewer_view_opts()->view.custom_plt[0]);
    TEST_ASSERT_TRUE(vv_doc_info()->dirty);
    click_mark("vv.border");
    click_mark("vv.color5");
    TEST_ASSERT_EQUAL_INT(5, vv_doc_snap(NULL)->border);
    TEST_ASSERT_NOT_EQUAL(9, g_gdg.regPAL0);
    TEST_ASSERT_NOT_EQUAL(5, g_gdg.regBOR);
    TEST_ASSERT_EACH_EQUAL_HEX8(0, g_memoryVRAM_I, 0x2000);
    g_gdg.regPAL0 = 3;
    frames(2);
    click_mark("vv.read");
    TEST_ASSERT_EQUAL_INT(3, vv_doc_snap(NULL)->palette.plt[0]);
}

/** @brief Barva vybraná v paletě Identity je jeden krok undo; uložení paletu pohledu do obrázku nepřenese. */
static void test_picture_view_palette(void)
{
    g_gdg.regDMD = 0;
    g_gdg.regPAL0 = 4;
    frames(2);
    click_mark("vv.edit_copy");
    frames(2);
    TEST_ASSERT_EQUAL_INT(4, vv_doc_snap(NULL)->palette.plt[0]);
    vram_viewer_view_opts()->view.palette = VRAM_VIEW_PAL_IDENTITY;
    frames(2);
    save_menu("vv.save_picture");
    vv_files_test_save(tmp_path());
    vv_files_test_load(tmp_path(), VV_LOAD_PICTURE);
    frames(3);
    TEST_ASSERT_EQUAL_INT(4, vv_doc_snap(NULL)->palette.plt[0]);
    vram_viewer_view_opts()->view.palette = VRAM_VIEW_PAL_IDENTITY;
    frames(2);
    click_mark("vv.plt1");
    click_mark("vv.color9");
    TEST_ASSERT_EQUAL_INT(VRAM_VIEW_PAL_MACHINE, vram_viewer_view_opts()->view.palette);
    TEST_ASSERT_EQUAL_INT(0, vv_doc_snap(NULL)->palette.plt[0]);
    TEST_ASSERT_EQUAL_INT(9, vv_doc_snap(NULL)->palette.plt[1]);
    click_mark("vv.ed_undo");
    TEST_ASSERT_EQUAL_INT(4, vv_doc_snap(NULL)->palette.plt[0]);
    TEST_ASSERT_NULL(vv_doc_undo_label(false));
}

/** @brief Neuložené změny: Back to Live i otevření dalšího obrázku se zeptá; uložení změny potvrdí. */
static void test_picture_leave_dirty(void)
{
    make_png(1, 2);
    vv_files_test_load(tmp_path(), VV_LOAD_PICTURE);
    vv_doc_set_border(9);
    frames(3);
    click_mark("vv.doc_live");
    TEST_ASSERT_EQUAL_INT(4, vv_files_test_modal());
    frames(12);
    key(ImGuiKey_Escape);
    frames(3);
    TEST_ASSERT_TRUE(vv_doc_open());
    click_mark("vv.load");
    click_mark("vv.open_picture");
    TEST_ASSERT_EQUAL_INT(4, vv_files_test_modal());
    frames(12);
    key(ImGuiKey_Escape);
    frames(3);
    save_menu("vv.save_picture");
    vv_files_test_save(tmp_path());
    TEST_ASSERT_FALSE(vv_doc_info()->dirty);
    frames(2);
    click_mark("vv.doc_live");
    TEST_ASSERT_FALSE(vv_doc_open());
    /* zahození po potvrzení */
    vv_files_test_load(tmp_path(), VV_LOAD_PICTURE);
    vv_doc_set_border(1);
    frames(3);
    click_mark("vv.doc_live");
    frames(12);
    frames(3);
    click_mark("ui.modal_ok");
    frames(3);
    TEST_ASSERT_FALSE(vv_doc_open());
}

/** @brief Vadný soubor nechá otevřený obrázek být; bez rozšíření VRAM nejde zapsat 4 roviny; odmítnutý zápis nic nezmění. */
static void test_picture_checks(void)
{
    make_png(1, 2);
    vv_files_test_load(tmp_path(), VV_LOAD_PICTURE);
    frames(2);
    TEST_ASSERT_TRUE(g_file_set_contents(tmp_path(), "{ \"format\" : 1 }", -1, NULL));
    vv_files_test_load(tmp_path(), VV_LOAD_PICTURE);
    TEST_ASSERT_EQUAL_INT(2, vv_files_test_modal());
    frames(12);
    key(ImGuiKey_Enter);
    frames(2);
    TEST_ASSERT_TRUE(g_file_set_contents(tmp_path(), "\x89PNG\r\n\x1a\n....IHDR\xff\xff\xff\xff\xff\xff\xff\xff", 24, NULL));
    vv_files_test_load(tmp_path(), VV_LOAD_PICTURE);
    TEST_ASSERT_EQUAL_INT(2, vv_files_test_modal());
    frames(12);
    key(ImGuiKey_Enter);
    frames(2);
    TEST_ASSERT_TRUE(vv_doc_open());

    vram_viewer_window_test_write_result(VRAM_VIEWER_WRITE_HISTORY_PAST);
    click_mark("vv.doc_write");
    frames(12);
    frames(3);
    click_mark("ui.modal_ok");
    frames(2);
    TEST_ASSERT_EACH_EQUAL_HEX8(0, g_memoryVRAM_I, 0x2000);
    TEST_ASSERT_TRUE(strstr(st()->status_msg, "past") != NULL);
    vram_viewer_window_test_write_result(VRAM_VIEWER_WRITE_OK);

    vv_doc_set_mode(2);
    mz800_memory_set_exvram(0);
    frames(2);
    click_mark("vv.doc_write");
    TEST_ASSERT_EQUAL_INT(0, vv_files_test_modal());
}

/** @brief Text ASM a hex z nabídky Save; v textu MZ-700 jsou položky zakázané. */
static void test_picture_text_export(void)
{
    g_memoryVRAM_I[0] = 0xA5;
    frames(3);
    size_t len = 0;
    save_menu("vv.save_asm");
    const uint8_t *d = vv_files_test_pending(&len);
    TEST_ASSERT_NOT_NULL(d);
    TEST_ASSERT_NOT_NULL(strstr((const char *)d, "picture_I:\n        DB 0A5h,"));
    TEST_ASSERT_EQUAL_size_t(strlen((const char *)d), len);
    save_menu("vv.save_hex");
    d = vv_files_test_pending(&len);
    TEST_ASSERT_NOT_NULL(strstr((const char *)d, "0000: A5 00"));
    vv_files_reset();
    g_gdg.regDMD = 8;
    frames(2);
    save_menu("vv.save_asm");
    TEST_ASSERT_NULL(vv_files_test_pending(&len));
}

/** @brief Střed bodu dat (x, y) obrázku na obrazovce. */
static ImVec2 dot(int x, int y)
{
    const ImVec4 r = st()->tile_rect[0];
    const int w = st()->layout.tile[0].w;
    return ImVec2(r.x + ((float)x + 0.5f) * (r.z - r.x) / (float)w, r.y + ((float)y + 0.5f) * (r.w - r.y) / 200.0f);
}

/** @brief Přesun myši na bod dat a jeden snímek. */
static void mouse_to(int x, int y)
{
    const ImVec2 p = dot(x, y);
    ImGui::GetIO().AddMousePosEvent(p.x, p.y);
    frames(2);
}

/** @brief Tah tlačítkem @p button mezi dvěma body; s @p release se tlačítko pustí. */
static void stroke(int button, int x0, int y0, int x1, int y1, bool release)
{
    mouse_to(x0, y0);
    ImGui::GetIO().AddMouseButtonEvent(button, true);
    frames(2);
    mouse_to(x1, y1);
    if (!release) return;
    ImGui::GetIO().AddMouseButtonEvent(button, false);
    frames(2);
}

/** @brief Klávesa s Ctrl. */
static void ctrl(ImGuiKey k)
{
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    key(k);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    frames(1);
}

/** @brief Kód bodu otevřeného obrázku. */
static int code_at(int x, int y)
{
    static st_VRAM_PIC pic;
    vv_doc_get(&pic);
    return vram_draw_code(&pic, x, y);
}

/** @brief Otevře kopii prázdné obrazovky v režimu @p dmd. */
static void open_copy(int dmd)
{
    g_gdg.regDMD = (uint8_t)dmd;
    frames(3);
    click_mark("vv.edit_copy");
    frames(3);
    TEST_ASSERT_TRUE(vv_doc_open());
    TEST_ASSERT_EQUAL_INT(dmd, vv_doc_dmd());
}

/** @brief Tužka levým a pravým tlačítkem, tah = jeden krok undo, stroj beze změny. */
static void test_draw_pencil_undo(void)
{
    static const int modes[3] = {0, 2, 6};
    for (int m = 0; m < 3; m++) {
        open_copy(modes[m]);
        TEST_ASSERT_FALSE(vv_doc_info()->dirty);
        stroke(0, 20, 30, 60, 30, true);
        for (int x = 20; x <= 60; x++) TEST_ASSERT_EQUAL_INT(1, code_at(x, 30));
        TEST_ASSERT_EQUAL_INT(0, code_at(19, 30));
        TEST_ASSERT_EQUAL_INT(0, code_at(61, 30));
        TEST_ASSERT_TRUE(vv_doc_info()->dirty);
        stroke(1, 40, 25, 40, 35, true); /* barva B je kód 0 */
        TEST_ASSERT_EQUAL_INT(0, code_at(40, 30));
        ctrl(ImGuiKey_Z);
        TEST_ASSERT_EQUAL_INT(1, code_at(40, 30));
        ctrl(ImGuiKey_Z);
        TEST_ASSERT_EQUAL_INT(0, code_at(20, 30));
        TEST_ASSERT_FALSE(vv_doc_info()->dirty);
        ctrl(ImGuiKey_Z);
        ctrl(ImGuiKey_Y);
        ctrl(ImGuiKey_Y);
        TEST_ASSERT_EQUAL_INT(1, code_at(20, 30));
        TEST_ASSERT_EQUAL_INT(0, code_at(40, 30));
        TEST_ASSERT_EACH_EQUAL_HEX8(0, g_memoryVRAM_I, 0x2000);
        vv_doc_close();
        frames(2);
    }
}

/** @brief EXOR: bod, přes který tah vede tam a zpět, se překlopí jednou; vypnutá rovina se nezmění. */
static void test_draw_exor_and_planes(void)
{
    open_copy(2);
    key(ImGuiKey_7);
    stroke(0, 10, 10, 30, 10, true);
    TEST_ASSERT_EQUAL_INT(7, code_at(15, 10));
    click_mark("vv.op");
    key(ImGuiKey_DownArrow);
    key(ImGuiKey_Enter);
    frames(2);
    mouse_to(10, 10);
    ImGui::GetIO().AddMouseButtonEvent(0, true);
    frames(2);
    mouse_to(30, 10);
    mouse_to(10, 10);
    ImGui::GetIO().AddMouseButtonEvent(0, false);
    frames(2);
    TEST_ASSERT_EQUAL_INT(0, code_at(15, 10));
    TEST_ASSERT_EQUAL_INT(0, code_at(10, 10));

    vram_viewer_view_opts()->view.plane_mask = 0x02;
    stroke(0, 10, 20, 30, 20, true);
    TEST_ASSERT_EQUAL_INT(2, code_at(15, 20));
    vram_viewer_view_opts()->view.plane_mask = 0;
    const char *before = vv_doc_undo_label(false);
    stroke(0, 10, 21, 30, 21, true);
    TEST_ASSERT_EQUAL_INT(0, code_at(15, 21));
    TEST_ASSERT_EQUAL_PTR(before, vv_doc_undo_label(false));
    TEST_ASSERT_TRUE(strstr(st()->status_msg, "planes") != NULL);
}

/** @brief Čára, obdélník a vyplněný obdélník; Esc tah zruší a okno zůstane. */
static void test_draw_shapes_and_cancel(void)
{
    open_copy(0);
    key(ImGuiKey_L);
    stroke(0, 10, 10, 20, 20, true);
    TEST_ASSERT_EQUAL_INT(1, code_at(15, 15));
    key(ImGuiKey_U);
    stroke(0, 40, 40, 60, 50, true);
    TEST_ASSERT_EQUAL_INT(1, code_at(40, 45));
    TEST_ASSERT_EQUAL_INT(1, code_at(60, 50));
    TEST_ASSERT_EQUAL_INT(0, code_at(50, 45));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    stroke(0, 80, 40, 90, 50, true);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    frames(1);
    TEST_ASSERT_EQUAL_INT(1, code_at(85, 45));

    stroke(0, 100, 100, 150, 150, false);
    TEST_ASSERT_EQUAL_INT(1, code_at(100, 120));
    ctrl(ImGuiKey_Z); /* během tahu nic */
    TEST_ASSERT_EQUAL_INT(1, code_at(85, 45));
    key(ImGuiKey_Escape);
    TEST_ASSERT_EQUAL_INT(0, code_at(100, 120));
    mouse_to(170, 170);
    ImGui::GetIO().AddMouseButtonEvent(0, false);
    frames(3);
    TEST_ASSERT_EQUAL_INT(0, code_at(100, 120));
    TEST_ASSERT_TRUE(ui_test_rect("vv.canvas").z > 0.0f);
    TEST_ASSERT_EQUAL_INT(1, code_at(85, 45));
}

/** @brief Výplň, kapátko, guma, prohození barev, barvy číslicí a políčkem. */
static void test_draw_fill_pick_colors(void)
{
    open_copy(2);
    key(ImGuiKey_U);
    stroke(0, 40, 40, 60, 50, true);
    click_mark("vv.code9");
    key(ImGuiKey_G);
    stroke(0, 50, 45, 50, 45, true);
    TEST_ASSERT_EQUAL_INT(9, code_at(41, 41));
    TEST_ASSERT_EQUAL_INT(1, code_at(40, 40));
    TEST_ASSERT_EQUAL_INT(0, code_at(39, 40));
    key(ImGuiKey_I);
    stroke(0, 40, 40, 40, 40, true);
    key(ImGuiKey_B);
    stroke(0, 5, 5, 5, 5, true);
    TEST_ASSERT_EQUAL_INT(1, code_at(5, 5));
    key(ImGuiKey_X);
    stroke(1, 6, 5, 6, 5, true);
    TEST_ASSERT_EQUAL_INT(1, code_at(6, 5));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    key(ImGuiKey_4);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    frames(1);
    stroke(1, 7, 5, 7, 5, true);
    TEST_ASSERT_EQUAL_INT(4, code_at(7, 5));
    key(ImGuiKey_E);
    stroke(0, 5, 5, 7, 5, true);
    TEST_ASSERT_EQUAL_INT(0, code_at(6, 5));
}

/** @brief Výběr, kopie, vložení a smazání výběru; Delete bez výběru nic nesmaže, tlačítko celý obrázek. */
static void test_draw_select_copy_paste(void)
{
    open_copy(0);
    stroke(0, 10, 10, 20, 20, true);
    key(ImGuiKey_Delete);
    TEST_ASSERT_EQUAL_INT(1, code_at(15, 15));
    key(ImGuiKey_M);
    stroke(0, 21, 21, 10, 10, true);
    ctrl(ImGuiKey_C);
    stroke(0, 100, 50, 110, 55, true);
    ctrl(ImGuiKey_V);
    TEST_ASSERT_EQUAL_INT(1, code_at(105, 55));
    TEST_ASSERT_EQUAL_INT(1, code_at(110, 60));
    TEST_ASSERT_EQUAL_INT(1, code_at(15, 15));
    key(ImGuiKey_Delete); /* vložené zůstalo vybrané */
    TEST_ASSERT_EQUAL_INT(0, code_at(105, 55));
    TEST_ASSERT_EQUAL_INT(1, code_at(15, 15));
    stroke(0, 200, 100, 200, 100, true); /* kliknutí výběr zruší */
    ctrl(ImGuiKey_V);
    TEST_ASSERT_EQUAL_INT(1, code_at(5, 5));
    stroke(0, 200, 100, 200, 100, true);
    click_mark("vv.ed_area");
    TEST_ASSERT_EQUAL_INT(1, code_at(319, 199));
    click_mark("vv.ed_clear");
    TEST_ASSERT_EQUAL_INT(0, code_at(15, 15));
    click_mark("vv.ed_undo");
    click_mark("vv.ed_undo");
    TEST_ASSERT_EQUAL_INT(1, code_at(15, 15));
    TEST_ASSERT_EQUAL_INT(0, code_at(319, 199));
    click_mark("vv.ed_redo");
    TEST_ASSERT_EQUAL_INT(1, code_at(319, 199));
}

/** @brief Jiná šířka režimu zruší výběr; Ctrl+Z vrátí i přepnutí na režim MZ-700, kde lišta kreslení není. */
static void test_draw_mode_change(void)
{
    open_copy(4);
    key(ImGuiKey_M);
    stroke(0, 400, 10, 500, 20, true);
    vv_edit_set_mode(0);
    frames(2);
    key(ImGuiKey_B);
    stroke(0, 319, 15, 319, 15, true);
    TEST_ASSERT_EQUAL_INT(1, code_at(319, 15));
    key(ImGuiKey_Delete); /* bez výběru nic */
    TEST_ASSERT_EQUAL_INT(1, code_at(319, 15));
    vv_edit_set_mode(8);
    frames(2);
    TEST_ASSERT_EQUAL_INT(8, vv_doc_dmd());
    ctrl(ImGuiKey_Z);
    TEST_ASSERT_EQUAL_INT(0, vv_doc_dmd());
}

/** @brief Po kreslení do obrázku z PNG se zdroj znovu nepřevádí; undo převod vrátí. */
static void test_draw_drops_png_source(void)
{
    make_png(10, 6);
    frames(2);
    vv_files_test_load(tmp_path(), VV_LOAD_PICTURE);
    frames(3);
    key(ImGuiKey_B);
    stroke(0, 10, 10, 100, 10, true);
    TEST_ASSERT_FALSE(vv_doc_info()->png);
    const int c = code_at(50, 10);
    vv_doc_set_mode(1);
    vv_doc_set_mode(0);
    TEST_ASSERT_EQUAL_INT(c, code_at(50, 10));
    for (int i = 0; i < 3; i++) TEST_ASSERT_TRUE(vv_doc_undo(false));
    TEST_ASSERT_TRUE(vv_doc_info()->png);
    TEST_ASSERT_FALSE(vv_doc_info()->dirty);
    vv_doc_set_mode(4);
    frames(2);
    TEST_ASSERT_TRUE(vv_doc_info()->exact);
    TEST_ASSERT_EQUAL_UINT8(10, vram_viewer_view_test_image()[0]);
}

/** @brief Nejvýš VV_DOC_UNDO_MAX kroků; změna po undo zahodí redo; paleta a border jsou také kroky. */
static void test_draw_undo_limits(void)
{
    open_copy(0);
    for (int i = 0; i < VV_DOC_UNDO_MAX + 20; i++) vv_doc_set_border(i & 1 ? 3 : 4);
    int n = 0;
    while (vv_doc_undo(false)) n++;
    TEST_ASSERT_EQUAL_INT(VV_DOC_UNDO_MAX, n);
    TEST_ASSERT_TRUE(vv_doc_info()->dirty); /* nejstarší stav se už ztratil */
    TEST_ASSERT_TRUE(vv_doc_undo(true));
    vv_doc_set_border(9);
    TEST_ASSERT_FALSE(vv_doc_undo(true));
    vv_doc_saved("x.mzvram");
    vv_doc_set_border(8);
    TEST_ASSERT_TRUE(vv_doc_info()->dirty);
    TEST_ASSERT_TRUE(vv_doc_undo(false));
    TEST_ASSERT_FALSE(vv_doc_info()->dirty);
}

/** @brief Okno zavřené uprostřed tahu: tah zůstane jako jeden krok a další kreslení funguje. */
static void test_draw_window_closed_in_stroke(void)
{
    open_copy(0);
    stroke(0, 10, 10, 30, 10, false);
    vram_viewer_window_toggle();
    frames(2);
    ImGui::GetIO().AddMouseButtonEvent(0, false);
    frames(2);
    vram_viewer_window_toggle();
    frames(3);
    TEST_ASSERT_TRUE(vv_doc_open());
    TEST_ASSERT_EQUAL_INT(1, code_at(20, 10));
    stroke(0, 10, 12, 30, 12, true);
    TEST_ASSERT_EQUAL_INT(1, code_at(20, 12));
    ctrl(ImGuiKey_Z);
    TEST_ASSERT_EQUAL_INT(0, code_at(20, 12));
    TEST_ASSERT_EQUAL_INT(1, code_at(20, 10));
    ctrl(ImGuiKey_Z);
    TEST_ASSERT_EQUAL_INT(0, code_at(20, 10));
}

/* ================================================================
 * Rastr
 * ================================================================ */

/** @brief Poloha paprsku je vidět jen při pauze, uvnitř obrazu a v pohledu Screen; tlačítko otevře okno Events. */
static void test_beam_and_events(void)
{
    const unsigned saved = (unsigned)g_gdg.total_elapsed.ticks, row = g_gdg.beam_row;
    g_gdg.beam_row = VIDEO_BEAM_CANVAS_FIRST_ROW + 100;
    g_gdg.total_elapsed.ticks = g_gdg.beam_row * VIDEO_SCREEN_WIDTH + VIDEO_BEAM_CANVAS_FIRST_COLUMN + 320;
    g_emulator.paused = 0;
    frames(3);
    TEST_ASSERT_EQUAL_FLOAT(-1.0f, st()->beam.x);
    g_emulator.paused = 1;
    frames(3);
    const ImVec4 r = st()->tile_rect[0];
    TEST_ASSERT_FLOAT_WITHIN(2.0f, (r.x + r.z) * 0.5f, st()->beam.x);
    TEST_ASSERT_FLOAT_WITHIN(3.0f, (r.y + r.w) * 0.5f, st()->beam.y);
    vram_viewer_view_opts()->view.kind = VRAM_VIEW_PLANES;
    frames(2);
    TEST_ASSERT_EQUAL_FLOAT(-1.0f, st()->beam.x);
    vram_viewer_view_opts()->view.kind = VRAM_VIEW_SCREEN;
    g_gdg.beam_row = 0;
    g_gdg.total_elapsed.ticks = 10;
    frames(2);
    TEST_ASSERT_EQUAL_FLOAT(-1.0f, st()->beam.x);
    g_gui->showEventViewerWindow = false;
    const ImVec4 b = ui_test_rect("vv.events");
    click((b.x + b.z) * 0.5f, (b.y + b.w) * 0.5f);
    TEST_ASSERT_TRUE(g_gui->showEventViewerWindow);
    g_gui->showEventViewerWindow = false;
    g_emulator.paused = 0;
    g_gdg.total_elapsed.ticks = saved;
    g_gdg.beam_row = row;
}

int main(void)
{
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_shows_machine_picture);
    RUN_TEST(test_follow_and_override);
    RUN_TEST(test_freeze_and_close);
    RUN_TEST(test_pixel_hover_select_keys);
    RUN_TEST(test_notices);
    RUN_TEST(test_views_fit_window);
    RUN_TEST(test_fit_shows_whole_picture);
    RUN_TEST(test_pixel_card_height);
    RUN_TEST(test_keys_scroll_to_selection);
    RUN_TEST(test_freeze_key_and_follow_disabled);
    RUN_TEST(test_palette_pick_and_write);
    RUN_TEST(test_palette_frozen);
    RUN_TEST(test_palette_group_and_refusal);
    RUN_TEST(test_palette_fixed);
    RUN_TEST(test_palette_text_mode);
    RUN_TEST(test_palette_notices);
    RUN_TEST(test_palette_strip_layout);
    RUN_TEST(test_palette_keyboard);
    RUN_TEST(test_palette_write_mode7);
    RUN_TEST(test_palette_border_and_group_menu);
    RUN_TEST(test_palette_picker_closes_in_text);
    RUN_TEST(test_fit_with_notice);
    RUN_TEST(test_point_menu);
    RUN_TEST(test_png);
    RUN_TEST(test_planes_round_trip);
    RUN_TEST(test_plane_load_checks);
    RUN_TEST(test_point_menu_keeps_pixel);
    RUN_TEST(test_point_menu_views);
    RUN_TEST(test_files_frozen);
    RUN_TEST(test_close_drops_files);
    RUN_TEST(test_exvram_toggle);
    RUN_TEST(test_picture_round_trip);
    RUN_TEST(test_picture_bakes_scroll);
    RUN_TEST(test_picture_png_import);
    RUN_TEST(test_picture_palette_edit);
    RUN_TEST(test_picture_leave_dirty);
    RUN_TEST(test_picture_checks);
    RUN_TEST(test_picture_text_export);
    RUN_TEST(test_draw_pencil_undo);
    RUN_TEST(test_draw_exor_and_planes);
    RUN_TEST(test_draw_shapes_and_cancel);
    RUN_TEST(test_draw_fill_pick_colors);
    RUN_TEST(test_draw_select_copy_paste);
    RUN_TEST(test_draw_drops_png_source);
    RUN_TEST(test_draw_undo_limits);
    RUN_TEST(test_draw_window_closed_in_stroke);
    RUN_TEST(test_draw_mode_change);
    RUN_TEST(test_picture_view_palette);
    RUN_TEST(test_beam_and_events);
    RUN_TEST(test_fit_half_steps);
    (void)g_remove(tmp_path());
    return UNITY_END();
}
