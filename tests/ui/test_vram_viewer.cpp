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
#include "emulator/display.h"
#include "emulator/hw-generic/memory/memory.h"
#include "emulator/mzarch/mzarch.h"
#include "emulator/mzarch/mz800/gdg/mz800_gdg.h"
#include "emulator/mzarch/mz800/memory/mz800_memory.h"
}

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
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
    key(ImGuiKey_Enter);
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
    key(ImGuiKey_Enter);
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
        key(ImGuiKey_Enter);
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
    key(ImGuiKey_Enter);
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
    key(ImGuiKey_Enter);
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
    return UNITY_END();
}
