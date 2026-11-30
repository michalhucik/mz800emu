/**
 * @file   test_pcg_window.cpp
 * @brief  Testy těla okna PCG Editor (prohlížeč znaků PCG MZ-1500) bez okna systému.
 *
 * Testy se překládají s MZARCH=800, proto se lepidlo MZ-1500 (pcg_window.cpp)
 * nepřikládá: test plní snímek stavu (st_PCG_SNAPSHOT) sám a volá tělo okna
 * (pcg_view_ui.cpp) přímo. Bez okna SDL a bez kontextu GL: textura archu se
 * nevytváří (MZTEST_HEADLESS), arch je jen vyhrazená plocha s obsluhou myši.
 * Polohy prvků se berou ze značek ui_test_mark(), stav těla z háčku
 * pcg_view_ui_test_state().
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
#include "emulator/debugger/dbgapi_regions.h"
}

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
#include "ui-imgui/debugger/pcg/pcg_view_ui.h"
#include "ui-imgui/main_window_focus.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"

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

/** @brief Poslední volání skoku do Memory Browseru: druh regionu (-1 = žádné), sub_id a offset. */
static int s_mb_kind = -1;
/** @brief sub_id posledního skoku do Memory Browseru. */
static int s_mb_sub = -1;
/** @brief Offset posledního skoku do Memory Browseru. */
static uint32_t s_mb_offset = 0;

/** @brief Stub: skok do Memory Browseru (v aplikaci membrowser_window.cpp) si jen zapamatuje cíl. */
void membrowser_window_show_at(int region_kind, int sub_id, uint32_t offset)
{
    s_mb_kind = region_kind;
    s_mb_sub = sub_id;
    s_mb_offset = offset;
}

/** @brief Schránka testu (výchozí obsluha ImGui by ve Windows sahala do systémové schránky). */
static char s_clipboard[8192];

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
 * Kontext ImGui a vstup
 * ================================================================ */

/** @brief Testovací kontext ImGui. */
static ImGuiContext *s_ctx = NULL;
/** @brief Stav okna (jako g_gui->showPcgEditorWindow v aplikaci). */
static bool s_open = true;
/** @brief Snímek stavu stroje, který test předává tělu. */
static st_PCG_SNAPSHOT s_snap;

/** @brief Tabulka barev standardního schématu (opis g_display_predef_colors). */
static const uint32_t k_std_table[16] = {
    0x000000, 0x4040ac, 0xd03400, 0xb40c8c, 0x406c00, 0x24ccff, 0xe8d430, 0xd0d0d0,
    0x848484, 0x008ce8, 0xff0000, 0xf054cc, 0x54ff54, 0x80ffff, 0xffff28, 0xffffff};

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 * @param w Šířka plochy displeje.
 * @param h Výška plochy displeje.
 * @return Vytvořený kontext (je aktuální).
 */
static ImGuiContext *pw_context_create(float w, float h)
{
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

/** @brief Zruší kontext z pw_context_create(). */
static void pw_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief Okno PCG Editor (ImGui), nebo NULL. */
static ImGuiWindow *pw_window(void)
{
    for (ImGuiWindow *w : GImGui->Windows)
        if (strstr(w->Name, "###pcg_editor") && !(w->Flags & ImGuiWindowFlags_ChildWindow)) return w;
    return NULL;
}

/** @brief Jeden snímek s oknem PCG Editor. */
static void pw_frame(void)
{
    ImGui::NewFrame();
    if (s_open) pcg_view_ui_render(&s_snap, &s_open);
    ImGui::EndFrame();
}

/** @brief Několik snímků. */
static void pw_frames(int n)
{
    for (int i = 0; i < n; i++) pw_frame();
}

/** @brief Snímek stavu po resetu: prázdné roviny a VRAM, paleta identita, vrstva PCG zapnutá. */
static void pw_snap_reset(void)
{
    memset(&s_snap, 0, sizeof(s_snap));
    for (int i = 0; i < 8; i++) s_snap.palette[i] = (uint8_t)i;
    memcpy(s_snap.color_rgb, k_std_table, sizeof(k_std_table));
    s_snap.dmd = 0x01;
    s_snap.valid = true;
}

void setUp(void)
{
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    s_ctx = pw_context_create(2400.0f, 1600.0f);
    s_open = true;
    pcg_view_ui_test_reset();
    s_mb_kind = -1;
    s_mb_sub = -1;
    s_mb_offset = 0;
    s_clipboard[0] = 0;
    pw_snap_reset();
}

void tearDown(void)
{
    pw_context_destroy(s_ctx);
    s_ctx = NULL;
}

/* ================================================================
 * Testy
 * ================================================================ */

/**
 * @brief Tělo s platným snímkem vykreslí okno ###pcg_editor a stavový řádek s počty podle snímku.
 *
 * Znak 5 má jeden nenulový bajt a jedna buňka obrazovky ho používá -> "Defined: 1", "Used: 1".
 */
static void test_window_and_counts(void)
{
    s_snap.plane[0][5 * 8 + 2] = 0x3C;
    s_snap.vram_hi[10] = 0x08;
    s_snap.vram_code[10] = 5;
    pw_frames(3);

    TEST_ASSERT_NOT_NULL_MESSAGE(pw_window(), "-- window ###pcg_editor exists");
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_NOT_NULL(strstr(t->status_left, "Defined: 1"));
    TEST_ASSERT_NOT_NULL(strstr(t->status_left, "Used: 1"));
    TEST_ASSERT_NOT_NULL(strstr(t->status_left, "Changed: 0"));
    TEST_ASSERT_EQUAL_STRING("Live", t->status_right);
}

/* ================================================================
 * Arch, výběr, zvýraznění, pruh upozornění
 * ================================================================ */

/** @brief Odsune myš mimo okno (jeden snímek). */
static void pw_mouse_away(void)
{
    ImGui::GetIO().AddMousePosEvent(-100.0f, -100.0f);
    pw_frame();
}

/** @brief Střed pozice (col, row) archu v souřadnicích obrazovky (podle značky "pcg.sheet"). */
static ImVec2 pw_cell_center(unsigned col, unsigned row)
{
    const ImVec4 r = ui_test_rect("pcg.sheet");
    const float cell = pcg_view_ui_test_state()->cell_px;
    return ImVec2(r.x + ((float)col + 0.5f) * cell, r.y + ((float)row + 0.5f) * cell);
}

/** @brief Klikne levým tlačítkem do bodu (čtyři snímky), pak odsune myš. */
static void pw_click_at(ImVec2 p)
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

/** @brief Tažení levým tlačítkem z bodu @p a do bodu @p b (přes střed), pak odsune myš. */
static void pw_drag(ImVec2 a, ImVec2 b)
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

/** @brief Klik na pozici (3, 1) při šířce 32 bez seskupení vybere znak 35. */
static void test_click_selects(void)
{
    pw_frames(3);
    pw_click_at(pw_cell_center(3, 1));
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(35, t->sel_first_code);
    TEST_ASSERT_EQUAL_INT(1, t->sel_count);
}

/** @brief Tažení z (0, 0) na (1, 1) vybere obdélník 4 znaků. */
static void test_drag_selects_rect(void)
{
    pw_frames(3);
    pw_drag(pw_cell_center(0, 0), pw_cell_center(1, 1));
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(4, t->sel_count);
    TEST_ASSERT_EQUAL_UINT(0, t->sel_col0);
    TEST_ASSERT_EQUAL_UINT(1, t->sel_col1);
    TEST_ASSERT_EQUAL_UINT(0, t->sel_row0);
    TEST_ASSERT_EQUAL_UINT(1, t->sel_row1);
}

/** @brief Při seskupení 2 x 2 po řádcích vybere klik na (1, 1) znak 3. */
static void test_click_2x2_rows(void)
{
    pcg_view_ui_opts()->layout_group = PCG_VIEW_GROUP_2X2_ROWS;
    pw_frames(3);
    pw_click_at(pw_cell_center(1, 1));
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_test_state()->sel_first_code);
}

/** @brief Zapnuté Used bez použitého znaku netlumí nic; s použitým znakem tlumí. */
static void test_used_dims_only_with_used(void)
{
    pcg_view_ui_opts()->hl_used = 1;
    pw_frames(3);
    TEST_ASSERT_FALSE(pcg_view_ui_test_state()->dim_active);
    s_snap.vram_hi[0] = 0x08;
    s_snap.vram_code[0] = 7;
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->dim_active);
    pcg_view_ui_opts()->hl_used = 0;
    pw_frames(2);
    TEST_ASSERT_FALSE(pcg_view_ui_test_state()->dim_active);
}

/** @brief Paleta jedné barvy s volbou Machine ukáže pruh s tlačítkem, klik přepne na Identity a pruh zmizí. */
static void test_single_color_notice(void)
{
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->notice);
    for (int i = 0; i < 8; i++) s_snap.palette[i] = 3;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_test_state()->notice);
    const ImVec4 r = ui_test_rect("ui.notice_action");
    TEST_ASSERT_TRUE(r.z > r.x);
    pw_click_at(ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f));
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_PAL_IDENTITY, pcg_view_ui_opts()->palette_mode);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->notice);
}

/** @brief Pořadí pruhů: neplatný snímek, vypnutá vrstva PCG. */
static void test_notice_order(void)
{
    s_snap.dmd = 0x00;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_test_state()->notice);
    s_snap.valid = false;
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->notice);
}

/* ================================================================
 * Lišta, pravý sloupec, klávesnice
 * ================================================================ */

/** @brief Stiskne a pustí klávesu s volitelnými modifikátory (dva snímky). */
static void pw_key_mod(ImGuiKey key, bool ctrl, bool shift)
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

/** @brief Klikne do archu na pozici (col, row): vybere ji a dá archu fokus. */
static void pw_focus_sheet_at(unsigned col, unsigned row)
{
    pw_frames(3);
    pw_click_at(pw_cell_center(col, row));
}

/** @brief Šipka vpravo posune výběr z 0 na 1. */
static void test_arrow_moves(void)
{
    pw_focus_sheet_at(0, 0);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->sel_first_code);
    pw_key_mod(ImGuiKey_RightArrow, false, false);
    pw_frame();
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->sel_first_code);
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->sel_count);
}

/** @brief Shift + šipka dolů rozšíří výběr na 1 x 2. */
static void test_shift_down_extends(void)
{
    pw_focus_sheet_at(0, 0);
    pw_key_mod(ImGuiKey_DownArrow, false, true);
    pw_frame();
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(2, t->sel_count);
    TEST_ASSERT_EQUAL_UINT(0, t->sel_col1);
    TEST_ASSERT_EQUAL_UINT(1, t->sel_row1);
}

/** @brief Ctrl+G, zápis "3FF" do pole Character a Enter vybere znak 1023 a odroluje k němu arch. */
static void test_char_field_jump(void)
{
    pcg_view_ui_opts()->zoom = 6; /* arch 1536 px na výšku: znak 1023 bez rolování vidět není */
    pw_focus_sheet_at(0, 0);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, pcg_view_ui_test_state()->scroll_y);
    pw_key_mod(ImGuiKey_G, true, false);
    pw_frames(2);
    pw_key_mod(ImGuiKey_A, true, false);
    ImGuiIO &io = ImGui::GetIO();
    io.AddInputCharacter('3');
    pw_frame();
    io.AddInputCharacter('F');
    pw_frame();
    io.AddInputCharacter('F');
    pw_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, pcg_view_ui_test_state()->sel_first_code, "-- typing alone does not jump");
    pw_key_mod(ImGuiKey_Enter, false, false);
    pw_frames(4);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(1023, t->sel_first_code);
    TEST_ASSERT_TRUE_MESSAGE(t->scroll_max_y > 0.0f, "-- sheet is taller than its card");
    TEST_ASSERT_TRUE_MESSAGE(t->scroll_y > t->scroll_max_y * 0.5f, "-- sheet scrolled to character 1023");
}

/** @brief Klávesa F přepne zmrazení ve stavovém řádku. */
static void test_f_toggles_freeze(void)
{
    pw_focus_sheet_at(0, 0);
    TEST_ASSERT_EQUAL_STRING("Live", pcg_view_ui_test_state()->status_right);
    pw_key_mod(ImGuiKey_F, false, false);
    pw_frame();
    TEST_ASSERT_EQUAL_STRING("Frozen", pcg_view_ui_test_state()->status_right);
    TEST_ASSERT_TRUE(pcg_view_ui_frozen());
    pw_key_mod(ImGuiKey_F, false, false);
    pw_frame();
    TEST_ASSERT_EQUAL_STRING("Live", pcg_view_ui_test_state()->status_right);
}

/** @brief Ctrl+C (Copy bytes) dá do schránky tři roviny vybraného znaku. */
static void test_copy_bytes(void)
{
    static const uint8_t b[8] = {0x00, 0x00, 0x18, 0x18, 0x00, 0x00, 0x00, 0x00};
    static const uint8_t r[8] = {0x3C, 0x7E, 0xFF, 0xFF, 0xFF, 0xFF, 0xDB, 0x91};
    static const uint8_t g[8] = {0x00, 0x00, 0x24, 0x24, 0x00, 0x00, 0x00, 0x00};
    memcpy(&s_snap.plane[0][0x4C * 8], b, 8);
    memcpy(&s_snap.plane[1][0x4C * 8], r, 8);
    memcpy(&s_snap.plane[2][0x4C * 8], g, 8);
    pw_focus_sheet_at(0x4C % 32, 0x4C / 32);
    TEST_ASSERT_EQUAL_INT(0x4C, pcg_view_ui_test_state()->sel_first_code);
    pw_key_mod(ImGuiKey_C, true, false);
    TEST_ASSERT_EQUAL_STRING("04C: B 00 00 18 18 00 00 00 00 | R 3C 7E FF FF FF FF DB 91 | G 00 00 24 24 00 00 00 00\n",
                             ImGui::GetClipboardText());
}

/** @brief Show in Memory Browser skočí na řádek vybraného znaku v rovině podle pohledu (Red = rovina 2, sub_id 1). */
static void test_show_in_memory_browser(void)
{
    pcg_view_ui_opts()->view = PCG_VIEW_RED;
    pw_focus_sheet_at(3, 1);
    const ImVec4 r = ui_test_rect("pcg.show_mb");
    TEST_ASSERT_TRUE(r.z > r.x);
    pw_click_at(ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f));
    TEST_ASSERT_EQUAL_INT(REGION_KIND_PCG_1500, s_mb_kind);
    TEST_ASSERT_EQUAL_INT(1, s_mb_sub);
    TEST_ASSERT_EQUAL_UINT32(35u * 8u, s_mb_offset);
}

/** @brief Při měřítku 1,0 a ploše 1920 x 1040 se okno vejde a nemá vlastní posuvník. */
static void test_window_fits_1920(void)
{
    pw_context_destroy(s_ctx);
    s_ctx = pw_context_create(1920.0f, 1040.0f);
    pw_frames(4);
    ImGuiWindow *w = pw_window();
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_TRUE(w->Size.x <= 1920.0f);
    TEST_ASSERT_TRUE(w->Size.y <= 1040.0f);
    TEST_ASSERT_FALSE(w->ScrollbarX);
    TEST_ASSERT_FALSE(w->ScrollbarY);
}

/** @brief Výsledek pravidla aplikace "dostává emulovaná klávesnice klávesy" z posledního snímku. */
static bool s_main_keyboard = false;

/** @brief Snímek s náhradou hlavního okna (pravidlo main_window_keyboard_focus()) a s oknem PCG Editor. */
static void pw_frame_with_main(void)
{
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("##MainEmulatorWindow", NULL, MAIN_WINDOW_FLAGS);
    s_main_keyboard = main_window_keyboard_focus(false);
    ImGui::End();
    if (s_open) pcg_view_ui_render(&s_snap, &s_open);
    ImGui::EndFrame();
}

/** @brief Při fokusu okna PCG Editor (klik do archu) emulovaná klávesnice klávesy nedostává. */
static void test_no_keys_to_machine(void)
{
    ImGuiIO &io = ImGui::GetIO();
    for (int i = 0; i < 3; i++) pw_frame_with_main();
    /* klik do obrazu (mimo okno nástroje) -> klávesy patří stroji */
    io.AddMousePosEvent(2300.0f, 1500.0f);
    pw_frame_with_main();
    io.AddMouseButtonEvent(0, true);
    pw_frame_with_main();
    io.AddMouseButtonEvent(0, false);
    pw_frame_with_main();
    pw_frame_with_main();
    TEST_ASSERT_TRUE_MESSAGE(s_main_keyboard, "-- picture focused: machine gets keys");
    /* klik do archu -> klávesy nepatří stroji */
    const ImVec2 p = pw_cell_center(2, 2);
    io.AddMousePosEvent(p.x, p.y);
    pw_frame_with_main();
    io.AddMouseButtonEvent(0, true);
    pw_frame_with_main();
    io.AddMouseButtonEvent(0, false);
    pw_frame_with_main();
    pw_frame_with_main();
    TEST_ASSERT_FALSE_MESSAGE(s_main_keyboard, "-- PCG Editor focused: machine gets no keys");
}

/* ================================================================
 * Export PNG
 * ================================================================ */

/** @brief Export PNG... otevře dialog, Esc ho zavře. */
static void test_export_dialog_opens(void)
{
    pw_frames(3);
    const ImVec4 r = ui_test_rect("pcg.export");
    TEST_ASSERT_TRUE(r.z > r.x);
    pw_click_at(ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f));
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_state()->export_open);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    pw_frame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    pw_frames(2);
    TEST_ASSERT_FALSE(pcg_view_ui_test_state()->export_open);
    TEST_ASSERT_TRUE_MESSAGE(s_open, "-- Esc closed only the dialog, not the window");
}

/** @brief Export celého archu 32 x 32, scale 2 dá PNG se signaturou a rozměrem 512 x 512 v IHDR. */
static void test_export_png_encodes(void)
{
    static const uint8_t k_sig[8] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    s_snap.plane[0][0] = 0x80;
    pw_frames(2);
    size_t len = 0;
    unsigned w = 0, h = 0;
    uint8_t *png = pcg_view_ui_test_export_png(&s_snap, false, 2, false, false, &len, &w, &h);
    TEST_ASSERT_NOT_NULL(png);
    TEST_ASSERT_TRUE(len > 33);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(k_sig, png, 8);
    TEST_ASSERT_EQUAL_UINT(512, w);
    TEST_ASSERT_EQUAL_UINT(512, h);
    /* IHDR: šířka a výška big-endian na offsetech 16 a 20 */
    TEST_ASSERT_EQUAL_UINT32(512u, ((uint32_t)png[16] << 24) | ((uint32_t)png[17] << 16) | ((uint32_t)png[18] << 8) | png[19]);
    TEST_ASSERT_EQUAL_UINT32(512u, ((uint32_t)png[20] << 24) | ((uint32_t)png[21] << 16) | ((uint32_t)png[22] << 8) | png[23]);
    g_free(png);

    /* výběr 2 x 2, scale 1 -> 16 x 16 */
    pw_drag(pw_cell_center(0, 0), pw_cell_center(1, 1));
    png = pcg_view_ui_test_export_png(&s_snap, true, 1, false, false, &len, &w, &h);
    TEST_ASSERT_NOT_NULL(png);
    TEST_ASSERT_EQUAL_UINT(16, w);
    TEST_ASSERT_EQUAL_UINT(16, h);
    g_free(png);
}

/* ================================================================
 * Skok z Memory Browseru (pcg_window_focus_char() -> tělo)
 * ================================================================ */

/** @brief pcg_view_ui_focus_char(0x123) vybere znak 0x123 a odroluje k němu arch. */
static void test_focus_char_selects_and_scrolls(void)
{
    /* šířka 16 a zoom 6: arch 3072 px na výšku, znak 0x123 je v řádku 18 (y od 864 px), pod viditelnou částí */
    pcg_view_ui_opts()->layout_width = 16;
    pcg_view_ui_opts()->zoom = 6;
    pw_frames(3);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, pcg_view_ui_test_state()->scroll_y);
    pcg_view_ui_focus_char(0x123);
    pw_frames(4);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0x123, t->sel_first_code);
    TEST_ASSERT_EQUAL_INT(1, t->sel_count);
    TEST_ASSERT_TRUE_MESSAGE(t->scroll_y > 0.0f, "-- sheet scrolled to character 0x123");
}

/* ================================================================
 * Zavření a otevření okna, fokus, pruhy upozornění, prázdný výběr
 * ================================================================ */

/**
 * @brief Okno zavřené zvenku (nabídka, zkratka: tělo se nekreslí) a znovu otevřené se změněnou rovinou
 *        neukáže Changed za dobu, kdy bylo zavřené.
 */
static void test_reopen_no_stale_changed(void)
{
    pw_frames(3);
    TEST_ASSERT_NOT_NULL(strstr(pcg_view_ui_test_state()->status_left, "Changed: 0"));
    /* zavřít zvenku: příznak shodí jiný kód, tělo se pak nekreslí */
    s_open = false;
    pw_frames(3);
    s_snap.plane[1][0x40 * 8 + 3] = 0x5A;
    s_open = true;
    pw_frames(2);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(pcg_view_ui_test_state()->status_left, "Changed: 0"),
                                 "-- a change made while the window was closed is not marked");
    /* změna při otevřeném okně se dál označí */
    s_snap.plane[1][0x41 * 8 + 3] = 0x5A;
    pw_frames(2);
    TEST_ASSERT_NOT_NULL(strstr(pcg_view_ui_test_state()->status_left, "Changed: 1"));
}

/** @brief Snímek s oknem PCG Editor a s jiným oknem nástroje ("Other"), které se kreslí po něm. */
static void pw_frame_with_other(void)
{
    ImGui::NewFrame();
    if (s_open) pcg_view_ui_render(&s_snap, &s_open);
    ImGui::SetNextWindowPos(ImVec2(1500.0f, 100.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(300.0f, 300.0f), ImGuiCond_Always);
    ImGui::Begin("Other###pw_other");
    ImGui::Text("other");
    ImGui::End();
    ImGui::EndFrame();
}

/** @brief Skok do okna (pcg_view_ui_focus_char) přenese okno PCG Editor do popředí a dá mu fokus. */
static void test_focus_char_focuses_window(void)
{
    ImGuiIO &io = ImGui::GetIO();
    for (int i = 0; i < 3; i++) pw_frame_with_other();
    /* klik do druhého okna: fokus má "Other" */
    io.AddMousePosEvent(1650.0f, 250.0f);
    pw_frame_with_other();
    io.AddMouseButtonEvent(0, true);
    pw_frame_with_other();
    io.AddMouseButtonEvent(0, false);
    pw_frame_with_other();
    io.AddMousePosEvent(-100.0f, -100.0f);
    pw_frame_with_other();
    TEST_ASSERT_NOT_NULL(GImGui->NavWindow);
    TEST_ASSERT_NOT_NULL(strstr(GImGui->NavWindow->RootWindow->Name, "###pw_other"));
    pcg_view_ui_focus_char(0x20);
    pw_frame_with_other();
    pw_frame_with_other();
    TEST_ASSERT_NOT_NULL(GImGui->NavWindow);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(GImGui->NavWindow->RootWindow->Name, "###pcg_editor"), "-- PCG Editor has the focus after the jump");
    TEST_ASSERT_EQUAL_INT(0x20, pcg_view_ui_test_state()->sel_first_code);
}

/** @brief Pruh "paleta jedné barvy" jen v pohledu Color (v pohledu na rovinu se paleta neuplatní). */
static void test_single_color_notice_only_in_color_view(void)
{
    for (int i = 0; i < 8; i++) s_snap.palette[i] = 3;
    pcg_view_ui_opts()->view = PCG_VIEW_BLUE;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->notice);
    pcg_view_ui_opts()->view = PCG_VIEW_COLOR;
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_test_state()->notice);
}

/** @brief Karta CHARACTER při výběru jen z prázdných míst: pole Character i Address ukazují "-". */
static void test_character_card_empty_selection(void)
{
    pcg_view_ui_opts()->layout_width = 40; /* šířka 40: posledních 16 pozic je prázdných */
    pw_frames(3);
    pw_click_at(pw_cell_center(39, 25));
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(-1, t->sel_first_code);
    TEST_ASSERT_EQUAL_STRING("-", t->char_field_text);
    TEST_ASSERT_EQUAL_STRING("-", t->char_address_text);
}

/* ================================================================
 * Úseky a vlastní pravidlo bloku v panelu Layout
 * ================================================================ */

/** @brief Klikne doprostřed prvku se značkou ui_test_mark() (značka musí existovat). */
static void pw_click_mark(const char *name)
{
    const ImVec4 r = ui_test_rect(name);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x, name);
    pw_click_at(ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f));
}

/** @brief Otevře vyskakovací panel Layout. */
static void pw_open_layout(void)
{
    pw_frames(2);
    pw_click_mark("pcg.layout");
    pw_frames(2);
}

/** @brief Stiskne a pustí Esc (zavře otevřenou roletu nebo panel). */
static void pw_escape(void)
{
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    pw_frame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    pw_frames(2);
}

/** @brief Výběr znaku 100h (šířka 32: pozice (0, 8)), panel Layout, Add section, Block druhého úseku = 2 x 2 columns. */
static void pw_two_sections_2x2c(void)
{
    pw_focus_sheet_at(0, 8);
    TEST_ASSERT_EQUAL_INT(0x100, pcg_view_ui_test_state()->sel_first_code);
    pw_open_layout();
    pw_click_mark("pcg.sec_add");
    pw_frames(2);
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(2, lay->nsections, "-- Add section from the selection");
    TEST_ASSERT_EQUAL_UINT(0x000, lay->sec[0].from);
    TEST_ASSERT_EQUAL_UINT(0x100, lay->sec[1].from);
    TEST_ASSERT_EQUAL_INT(0x101, pcg_view_ui_test_code_at(1, 8)); /* 1 x 1 převzaté z rozděleného úseku */
    pw_click_mark("pcg.sec_block1");
    pw_frames(2);
    pw_click_mark("pcg.blk_item2");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_2X2_COLS, lay->sec[1].group);
}

/** @brief Přidání úseku z výběru, změna Blocku, nepřijatý From, odebrání úseku. */
static void test_sections_add_change_remove(void)
{
    pw_two_sections_2x2c();
    /* 2 x 2 columns od 100h: 100h, 102h / 101h, 103h */
    TEST_ASSERT_EQUAL_INT(0x100, pcg_view_ui_test_code_at(0, 8));
    TEST_ASSERT_EQUAL_INT(0x102, pcg_view_ui_test_code_at(1, 8));
    TEST_ASSERT_EQUAL_INT(0x101, pcg_view_ui_test_code_at(0, 9));
    TEST_ASSERT_EQUAL_INT(0xFF, pcg_view_ui_test_code_at(31, 7)); /* první úsek beze změny */

    /* From menší než začátek předchozího úseku se nepřijme */
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    pw_click_mark("pcg.sec_from1");
    pw_key_mod(ImGuiKey_A, true, false);
    ImGui::GetIO().AddInputCharacter('0');
    pw_frame();
    pw_key_mod(ImGuiKey_Enter, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x100, lay->sec[1].from, "-- From 000 is not accepted");
    TEST_ASSERT_TRUE_MESSAGE(pcg_view_ui_test_layout_msg()[0] != 0, "-- the panel explains why");
    TEST_ASSERT_EQUAL_INT(0x102, pcg_view_ui_test_code_at(1, 8));

    /* odebrání druhého úseku vrátí jeden úsek 1 x 1 */
    pw_click_mark("pcg.sec_del1");
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT(1, lay->nsections);
    TEST_ASSERT_EQUAL_INT(0x101, pcg_view_ui_test_code_at(1, 8));
    pw_escape();
    TEST_ASSERT_TRUE_MESSAGE(s_open, "-- Esc closed only the panel");
}

/**
 * @brief From se převezme až po dokončení úpravy; mezilehlá hodnota při psaní se nepřijme.
 *
 * Tři úseky 000, 100h, 200h. Psaní "250" do From druhého úseku: po "2" a "25" (002h, 025h, obě
 * by pořadí splnila) zůstává 100h; po Enter je 250h mimo pořadí a nepřijme se. "180" se přijme.
 */
static void test_from_applied_after_edit(void)
{
    pw_two_sections_2x2c();
    pw_escape();
    pw_click_at(pw_cell_center(0, 16)); /* úsek 2 x 2 columns: blok 64 kódů na řadu, (0, 16) = 200h */
    TEST_ASSERT_EQUAL_INT(0x200, pcg_view_ui_test_state()->sel_first_code);
    pw_open_layout();
    pw_click_mark("pcg.sec_add");
    pw_frames(2);
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    TEST_ASSERT_EQUAL_UINT(3, lay->nsections);
    TEST_ASSERT_EQUAL_UINT(0x200, lay->sec[2].from);

    ImGuiIO &io = ImGui::GetIO();
    pw_click_mark("pcg.sec_from1");
    pw_key_mod(ImGuiKey_A, true, false);
    io.AddInputCharacter('2');
    pw_frame();
    io.AddInputCharacter('5');
    pw_frame();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x100, lay->sec[1].from, "-- typing alone changes nothing");
    io.AddInputCharacter('0');
    pw_frame();
    pw_key_mod(ImGuiKey_Enter, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x100, lay->sec[1].from, "-- 250h lies after the next section");
    TEST_ASSERT_TRUE(pcg_view_ui_test_layout_msg()[0] != 0);

    pw_click_mark("pcg.sec_from1");
    pw_key_mod(ImGuiKey_A, true, false);
    io.AddInputCharacter('1');
    pw_frame();
    io.AddInputCharacter('8');
    pw_frame();
    io.AddInputCharacter('0');
    pw_frame();
    pw_key_mod(ImGuiKey_Enter, false, false);
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT(0x180, lay->sec[1].from);
    TEST_ASSERT_EQUAL_STRING("", pcg_view_ui_test_layout_msg());
}

/** @brief Klik na pozici v druhém úseku vybere správný kód a karta CHARACTER ukáže Section 2 of 2. */
static void test_click_in_second_section(void)
{
    pw_two_sections_2x2c();
    pw_escape();
    TEST_ASSERT_TRUE(s_open);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, GImGui->OpenPopupStack.Size, "-- Esc closed the Layout panel");
    pw_click_at(pw_cell_center(1, 9));
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT(0x103, t->sel_first_code);
    TEST_ASSERT_EQUAL_STRING_LEN("2 of 2", t->char_section_text, 6);
    TEST_ASSERT_NOT_NULL(strstr(t->char_section_text, "2 x 2 columns"));
    pw_click_at(pw_cell_center(5, 2));
    TEST_ASSERT_EQUAL_INT(0x45, pcg_view_ui_test_state()->sel_first_code);
    TEST_ASSERT_EQUAL_STRING_LEN("1 of 2", pcg_view_ui_test_state()->char_section_text, 6);
}

/** @brief Reset vrátí jeden úsek 1 x 1; lichá šířka s blokem 2 x 2 je platná (dřív se seskupení vypnulo). */
static void test_reset_and_odd_width(void)
{
    pw_two_sections_2x2c();
    pw_click_mark("pcg.sec_reset");
    pw_frames(2);
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    TEST_ASSERT_EQUAL_UINT(1, lay->nsections);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_NONE, lay->sec[0].group);
    pw_escape();
    pcg_view_ui_opts()->layout_width = 33;
    pcg_view_ui_opts()->layout_group = PCG_VIEW_GROUP_2X2_ROWS;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_2X2_ROWS, pcg_view_ui_opts()->layout_group);
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_test_code_at(1, 1));
    TEST_ASSERT_EQUAL_INT(-1, pcg_view_ui_test_code_at(32, 0)); /* 16 bloků na řadu, sloupec 32 prázdný */
}

/**
 * @brief Uložení a načtení úseků přes funkce, které volají háčky INI lepidla (pcg_window.cpp do testu nepatří).
 *
 * Nový běh okna se napodobí resetem těla; pořadí jako při načtení INI: `layout_group` a
 * `layout_sections` se nastaví před prvním kreslením.
 */
static void test_sections_ini_roundtrip(void)
{
    pw_two_sections_2x2c();
    pw_escape();
    char text[PCG_VIEW_LAYOUT_TEXT_MAX];
    pcg_view_ui_layout_save_text(text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("000:1x1;100:2x2c", text);
    const int group = pcg_view_ui_opts()->layout_group;
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_NONE, group); /* předvolba prvního úseku */

    /* nový běh: volby z INI */
    pcg_view_ui_test_reset();
    pcg_view_ui_opts()->layout_group = group;
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text(text));
    pw_frames(3);
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    TEST_ASSERT_EQUAL_UINT(2, lay->nsections);
    TEST_ASSERT_EQUAL_UINT(0x100, lay->sec[1].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_2X2_COLS, lay->sec[1].group);
    TEST_ASSERT_EQUAL_INT(0x102, pcg_view_ui_test_code_at(1, 8));

    /* platné úseky mají přednost i před nesouhlasným layout_group (ruční úprava INI) */
    pcg_view_ui_test_reset();
    pcg_view_ui_opts()->layout_group = PCG_VIEW_GROUP_2X2_ROWS;
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:1x1;100:c2,2,16,1"));
    pw_frames(3);
    TEST_ASSERT_EQUAL_UINT(2, pcg_view_ui_test_layout()->nsections);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_NONE, pcg_view_ui_opts()->layout_group);
    TEST_ASSERT_EQUAL_INT(0x110, pcg_view_ui_test_code_at(1, 8)); /* blok 100h, 110h / 101h, 111h */
    pcg_view_ui_layout_save_text(text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("000:1x1;100:c2,2,16,1", text);
}

/** @brief Starý INI bez úseků (jen layout_group = 1, prvek layout_sections chybí) dá jeden úsek 2 x 2 rows. */
static void test_old_ini_layout_group(void)
{
    pcg_view_ui_opts()->layout_group = PCG_VIEW_GROUP_2X2_ROWS;
    TEST_ASSERT_FALSE(pcg_view_ui_layout_load_text("")); /* chybějící prvek: výchozí prázdný text */
    pw_frames(3);
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    TEST_ASSERT_EQUAL_UINT(1, lay->nsections);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_2X2_ROWS, lay->sec[0].group);
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_test_code_at(1, 1));
    char text[PCG_VIEW_LAYOUT_TEXT_MAX];
    pcg_view_ui_layout_save_text(text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("000:2x2r", text);

    /* chybný text také nic nezmění */
    TEST_ASSERT_FALSE(pcg_view_ui_layout_load_text("000:9x9"));
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_2X2_ROWS, pcg_view_ui_test_layout()->sec[0].group);
}

/** @brief Blok širší než arch a arch přes 512 řádků ohlásí chybu a arch drží poslední platné rozvržení. */
static void test_layout_errors_keep_last_valid(void)
{
    pcg_view_ui_opts()->layout_width = 4;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->layout_error);
    TEST_ASSERT_EQUAL_INT(5, pcg_view_ui_test_code_at(1, 1));
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:c8,1,1,1"));
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, pcg_view_ui_test_state()->layout_error, "-- block wider than the sheet");
    TEST_ASSERT_EQUAL_INT(5, pcg_view_ui_test_code_at(1, 1));

    pcg_view_ui_opts()->layout_width = 2;
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:c2,8,1,512"));
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, pcg_view_ui_test_state()->layout_error, "-- more than 512 rows");
    TEST_ASSERT_EQUAL_INT(5, pcg_view_ui_test_code_at(1, 1)); /* pořád šířka 4, 1 x 1 */

    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:c1,8,1,1"));
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->layout_error);
    TEST_ASSERT_EQUAL_INT(8, pcg_view_ui_test_code_at(1, 0)); /* šířka 2, sloupce po 8 kódech */
}

/* ================================================================
 * Úseky: INI bez otevřeného okna, šířka s úseky, úprava From, výběr po změně rozvržení
 * ================================================================ */

/**
 * @brief Starý INI (jen layout_group, bez layout_sections) nebo pokažený layout_sections uložený bez jediného kreslení okna
 *        zachová předvolbu; po dalším načtení je rozvržení stejné.
 */
static void test_old_ini_saved_without_drawing(void)
{
    char text[PCG_VIEW_LAYOUT_TEXT_MAX];
    pcg_view_ui_opts()->layout_group = PCG_VIEW_GROUP_2X2_ROWS;
    TEST_ASSERT_FALSE(pcg_view_ui_layout_load_text(""));
    pcg_view_ui_layout_save_text(text, sizeof(text)); /* okno se neotevřelo: žádné kreslení */
    TEST_ASSERT_EQUAL_STRING_MESSAGE("000:2x2r", text, "-- old layout_group kept when the window was not opened");

    pcg_view_ui_test_reset();
    pcg_view_ui_opts()->layout_group = PCG_VIEW_GROUP_2X2_ROWS;
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text(text));
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_2X2_ROWS, pcg_view_ui_test_layout()->sec[0].group);
    TEST_ASSERT_EQUAL_INT(3, pcg_view_ui_test_code_at(1, 1));

    /* pokažený layout_sections: platí layout_group, i když se okno neotevře */
    pcg_view_ui_test_reset();
    pcg_view_ui_opts()->layout_group = PCG_VIEW_GROUP_2X2_COLS;
    TEST_ASSERT_FALSE(pcg_view_ui_layout_load_text("000:9x9"));
    pcg_view_ui_layout_save_text(text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("000:2x2c", text);
}

/**
 * @brief Šířka a úseky se ukládají ze stejného rozvržení; náhradní rozvržení při startu má šířku z voleb.
 *
 * Šířka 8 a blok 8 x 1, pak šířka 4 (blok širší než arch, arch drží šířku 8): uloží se šířka 8
 * a 000:c8,1,1,1. Ručně nesouhlasný INI (šířka 4 s blokem 8 x 1) dá při startu arch 1 x 1 šířky 4.
 */
static void test_width_and_sections_saved_together(void)
{
    pcg_view_ui_opts()->layout_width = 8;
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:c8,1,1,1"));
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->layout_error);
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_code_at(1, 0));
    pcg_view_ui_opts()->layout_width = 4;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->layout_error);

    /* uložení: šířka i úseky z posledního platného rozvržení */
    st_PCG_VIEW_LAYOUT save;
    pcg_view_ui_layout_for_save(&save);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(8, save.width, "-- width of the last valid layout is saved");
    char text[PCG_VIEW_LAYOUT_TEXT_MAX];
    pcg_view_ui_layout_save_text(text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING("000:c8,1,1,1", text);
    /* platná úprava se uloží celá (šířka z lišty) */
    pcg_view_ui_opts()->layout_width = 16;
    pcg_view_ui_layout_for_save(&save);
    TEST_ASSERT_EQUAL_UINT(16, save.width);

    /* start s nesouhlasnou dvojicí: náhradní 1 x 1 se šířkou z voleb */
    pcg_view_ui_test_reset();
    pcg_view_ui_opts()->layout_width = 4;
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:c8,1,1,1"));
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT_MESSAGE(4, pcg_view_ui_test_code_at(0, 1), "-- fallback sheet has the width from the options");
    TEST_ASSERT_EQUAL_INT(-1, pcg_view_ui_test_code_at(4, 0));
    pcg_view_ui_layout_for_save(&save);
    TEST_ASSERT_EQUAL_UINT(4, save.width);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_NONE, save.sec[0].group);
}

/** @brief Esc v poli From úpravu zahodí: po napsání 180 a Esc zůstane From 100h. */
static void test_escape_discards_from(void)
{
    pw_two_sections_2x2c();
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    ImGuiIO &io = ImGui::GetIO();
    pw_click_mark("pcg.sec_from1");
    pw_key_mod(ImGuiKey_A, true, false);
    io.AddInputCharacter('1');
    pw_frame();
    io.AddInputCharacter('8');
    pw_frame();
    io.AddInputCharacter('0');
    pw_frame();
    pw_key_mod(ImGuiKey_Escape, false, false);
    pw_frames(3);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0x100, lay->sec[1].from, "-- Esc discards the edit");
}

/** @brief Po změně rozvržení zůstane vybraný znak vybraný; výběr prázdného místa zůstane na nejbližší platné pozici. */
static void test_selection_kept_on_layout_change(void)
{
    pcg_view_ui_opts()->layout_width = 40;
    pw_frames(3);
    pw_click_at(pw_cell_center(5, 2)); /* 2 * 40 + 5 = 55h */
    TEST_ASSERT_EQUAL_INT(0x55, pcg_view_ui_test_state()->sel_first_code);
    pcg_view_ui_opts()->layout_width = 32;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(0x55, pcg_view_ui_test_state()->sel_first_code);

    pcg_view_ui_opts()->layout_width = 40;
    pw_frames(3);
    pw_click_at(pw_cell_center(39, 25)); /* prázdné místo */
    TEST_ASSERT_EQUAL_INT(-1, pcg_view_ui_test_state()->sel_first_code);
    pcg_view_ui_opts()->layout_width = 32;
    pw_frames(3);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(31, t->sel_col0, "-- empty selection stays at the nearest valid position");
    TEST_ASSERT_EQUAL_UINT(25, t->sel_row0);
}

/* ================================================================
 * Návrh pravidla úseku z obrazovky
 * ================================================================ */

/** @brief Buňka obrazovky snímku (x, y) s povoleným PCG a 10bitovým kódem (bity 9 a 8 do PCGHI). */
static void pw_scr_set(unsigned x, unsigned y, unsigned code)
{
    const unsigned i = y * 40u + x;
    s_snap.vram_code[i] = (uint8_t)(code & 0xFFu);
    s_snap.vram_hi[i] = (uint8_t)(0x08u | ((code >> 2) & 0xC0u));
}

/** @brief Objekt 2 x 2 po řádcích (n, n+1 / n+2, n+3) s levým horním rohem (x, y). */
static void pw_scr_obj_rows(unsigned x, unsigned y, unsigned n)
{
    pw_scr_set(x, y, n);
    pw_scr_set(x + 1u, y, n + 1u);
    pw_scr_set(x, y + 1u, n + 2u);
    pw_scr_set(x + 1u, y + 1u, n + 3u);
}

/**
 * @brief Obrazovka s objekty 2 x 2 po řádcích (kódy 010h až 033h), úsek 000h, tlačítko návrhu -> úsek se rozdělí
 *        na 000h (1 x 1), 010h (předvolba 2 x 2 rows) a 034h (1 x 1); zpráva uvádí rozsah a počet dvojic
 *        (3 objekty: 6 vodorovných s krokem 1 a 6 svislých s krokem 2 = 12).
 */
static void test_suggest_2x2_rows(void)
{
    pw_scr_obj_rows(2, 2, 0x10);
    pw_scr_obj_rows(10, 5, 0x20);
    pw_scr_obj_rows(20, 10, 0x30);
    pw_open_layout();
    pw_click_mark("pcg.sec_suggest0");
    pw_frames(2);
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(3, lay->nsections, "-- the structure gets its own section");
    TEST_ASSERT_EQUAL_UINT(0x000, lay->sec[0].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_NONE, lay->sec[0].group);
    TEST_ASSERT_EQUAL_UINT(0x010, lay->sec[1].from);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_VIEW_GROUP_2X2_ROWS, lay->sec[1].group, "-- suggestion equal to a preset selects the preset");
    TEST_ASSERT_EQUAL_UINT(0x034, lay->sec[2].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_NONE, lay->sec[2].group);
    TEST_ASSERT_EQUAL_STRING("Suggested 2 x 2 rows for 0x010 - 0x033 from 12 cell pairs.", pcg_view_ui_test_suggest_msg());
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->suggest_result);
    TEST_ASSERT_EQUAL_INT(32, pcg_view_ui_opts()->layout_width);
    TEST_ASSERT_EQUAL_INT(0x13, pcg_view_ui_test_code_at(1, 2)); /* úsek 010h od řádku 1: blok 10h, 11h / 12h, 13h */

    /* změna Block hlášku návrhu smaže (popisovala by už neplatné pravidlo) */
    pw_click_mark("pcg.sec_block1");
    pw_frames(2);
    pw_click_mark("pcg.blk_item0");
    pw_frames(2);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_NONE, lay->sec[1].group);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", pcg_view_ui_test_suggest_msg(), "-- Block change clears the message");
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->suggest_result);

    /* Reset také */
    pw_click_mark("pcg.sec_suggest1");
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_suggest_msg()[0] != 0);
    pw_click_mark("pcg.sec_reset");
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT(1, lay->nsections);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", pcg_view_ui_test_suggest_msg(), "-- Reset clears the message");

    /* Add section a koš také */
    pw_click_mark("pcg.sec_suggest0");
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT(3, lay->nsections);
    pw_click_mark("pcg.sec_add");
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT(4, lay->nsections);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", pcg_view_ui_test_suggest_msg(), "-- Add section clears the message");
    pw_click_mark("pcg.sec_suggest0");
    pw_frames(2);
    TEST_ASSERT_TRUE(pcg_view_ui_test_suggest_msg()[0] != 0);
    pw_click_mark("pcg.sec_del3");
    pw_frames(2);
    TEST_ASSERT_EQUAL_UINT(3, lay->nsections);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", pcg_view_ui_test_suggest_msg(), "-- removing a section clears the message");
}

/** @brief Úsek, který začíná přesně kódem code_min a končí kódem code_max, se nerozdělí. */
static void test_suggest_exact_section_not_split(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) pw_scr_set(x, y, 0x085u + 27u * x + y);
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:1x1;085:1x1;3C8:1x1"));
    pw_open_layout();
    pw_click_mark("pcg.sec_suggest1");
    pw_frames(3);
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    TEST_ASSERT_EQUAL_UINT(3, lay->nsections);
    TEST_ASSERT_EQUAL_UINT(0x085, lay->sec[1].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_CUSTOM, lay->sec[1].group);
    TEST_ASSERT_EQUAL_UINT(31, lay->sec[1].gw);
    TEST_ASSERT_EQUAL_UINT(0x3C8, lay->sec[2].from);
}

/** @brief Při 16 úsecích se úsek nerozdělí: návrh platí pro celý úsek a hláška to řekne. */
static void test_suggest_full_sections_not_split(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) pw_scr_set(x, y, 0x085u + 27u * x + y);
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:1x1;040:1x1;080:1x1;0C0:1x1;100:1x1;140:1x1;180:1x1;1C0:1x1;"
                                                  "200:1x1;240:1x1;280:1x1;2C0:1x1;300:1x1;340:1x1;380:1x1;3C0:1x1"));
    pw_open_layout();
    pw_click_mark("pcg.sec_suggest2"); /* úsek 080h až 0BFh: sloupce 0 a 1 bitmapy a začátek sloupce 2 */
    pw_frames(3);
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(PCG_VIEW_MAX_SECTIONS, lay->nsections, "-- no split with 16 sections");
    TEST_ASSERT_EQUAL_UINT(0x080, lay->sec[2].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_CUSTOM, lay->sec[2].group);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(pcg_view_ui_test_suggest_msg(), "No room for more sections, rule applied to the whole section."),
                                 pcg_view_ui_test_suggest_msg());
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_test_state()->suggest_result);
}

/** @brief Prázdná obrazovka -> pravidlo úseku beze změny a zpráva o neúspěchu. */
static void test_suggest_empty_screen(void)
{
    pw_two_sections_2x2c();
    const st_PCG_VIEW_LAYOUT before = *pcg_view_ui_test_layout();
    pw_click_mark("pcg.sec_suggest1");
    pw_frames(2);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&before, pcg_view_ui_test_layout(), sizeof(before), "-- the rule is not changed");
    TEST_ASSERT_EQUAL_STRING("Nothing on the screen to learn from in this section.", pcg_view_ui_test_suggest_msg());
    TEST_ASSERT_EQUAL_INT(2, pcg_view_ui_test_state()->suggest_result);
    /* zpráva platí jen do zavření panelu */
    pw_escape();
    TEST_ASSERT_EQUAL_STRING("", pcg_view_ui_test_suggest_msg());
}

/**
 * @brief Bitmapa po sloupcích (31 x 25, krok 27, 1) dá úseku Custom 31 x 25; při šířce 32 se blok vejde
 *        a šířka zůstane, při šířce 16 se změní na 32 (nejmenší z 16, 32, 40, která blok pojme) a zpráva to uvede.
 *
 * Šířka se mění jen při gw > width (31 <= 32); změnu na 40 ověřuje test bitmapy po řádcích (40 x 25).
 */
static void test_suggest_wide_block_changes_width(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) pw_scr_set(x, y, 0x085u + 27u * x + y);
    pw_open_layout();
    pw_click_mark("pcg.sec_suggest0");
    pw_frames(3);
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    /* úsek 000h se rozdělí: 000h 1 x 1, 085h struktura, 3C8h (za code_max 3C7h) 1 x 1 */
    TEST_ASSERT_EQUAL_UINT(3, lay->nsections);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_NONE, lay->sec[0].group);
    TEST_ASSERT_EQUAL_UINT(0x085, lay->sec[1].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_CUSTOM, lay->sec[1].group);
    TEST_ASSERT_EQUAL_UINT(31, lay->sec[1].gw);
    TEST_ASSERT_EQUAL_UINT(25, lay->sec[1].gh);
    TEST_ASSERT_EQUAL_UINT(27, lay->sec[1].step_x);
    TEST_ASSERT_EQUAL_UINT(1, lay->sec[1].step_y);
    TEST_ASSERT_EQUAL_UINT(0x3C8, lay->sec[2].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_NONE, lay->sec[2].group);
    TEST_ASSERT_EQUAL_INT_MESSAGE(32, pcg_view_ui_opts()->layout_width, "-- block fits, width kept");
    TEST_ASSERT_EQUAL_STRING("Suggested 31 x 25 step 27, 1 for 0x085 - 0x3C7 from 1494 cell pairs.", pcg_view_ui_test_suggest_msg());
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->layout_error);
    /* úsek 000h až 084h (133 kódů) zabere 5 řádků, plocha začíná řádkem 5 tak, jak je na obrazovce */
    TEST_ASSERT_EQUAL_INT(0x085 + 27 * 3 + 2, pcg_view_ui_test_code_at(3, 5 + 2));

    /* šířka 16: blok 31 se nevejde -> 32 */
    pw_escape();
    pcg_view_ui_opts()->layout_width = 16;
    pcg_view_ui_layout_load_text("000:1x1");
    pw_open_layout();
    pw_click_mark("pcg.sec_suggest0");
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT_MESSAGE(32, pcg_view_ui_opts()->layout_width, "-- sheet width changed to fit the block");
    TEST_ASSERT_EQUAL_STRING("Suggested 31 x 25 step 27, 1 for 0x085 - 0x3C7 from 1494 cell pairs. Sheet width changed to 32.",
                             pcg_view_ui_test_suggest_msg());
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->layout_error);
}

/** @brief Bitmapa po řádcích přes celou obrazovku dá 40 x 25, krok 1, 40; při šířce 32 se šířka změní na 40. */
static void test_suggest_bitmap_rows_width_40(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 40; x++) pw_scr_set(x, y, y * 40u + x);
    pw_open_layout();
    pw_click_mark("pcg.sec_suggest0");
    pw_frames(3);
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    /* code_min = 000h = začátek úseku: před strukturou se nic nevkládá; za ní úsek 3E8h */
    TEST_ASSERT_EQUAL_UINT(2, lay->nsections);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_CUSTOM, lay->sec[0].group);
    TEST_ASSERT_EQUAL_UINT(40, lay->sec[0].gw);
    TEST_ASSERT_EQUAL_UINT(25, lay->sec[0].gh);
    TEST_ASSERT_EQUAL_UINT(0x3E8, lay->sec[1].from);
    TEST_ASSERT_EQUAL_INT(40, pcg_view_ui_opts()->layout_width);
    TEST_ASSERT_EQUAL_STRING("Suggested 40 x 25 step 1, 40 for 0x000 - 0x3E7 from 1935 cell pairs. Sheet width changed to 40.",
                             pcg_view_ui_test_suggest_msg());
    TEST_ASSERT_EQUAL_INT(0, pcg_view_ui_test_state()->layout_error);
    TEST_ASSERT_EQUAL_INT(2 * 40 + 7, pcg_view_ui_test_code_at(7, 2)); /* arch ukazuje obrazovku tak, jak je */
}

/** @brief Okno nejde sbalit trojúhelníkem v titulku (příznak NoCollapse jako ostatní okna). */
static void test_window_cannot_collapse(void)
{
    pw_frames(2);
    ImGuiWindow *w = pw_window();
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_TRUE_MESSAGE((w->Flags & ImGuiWindowFlags_NoCollapse) != 0, "-- window has NoCollapse");
}

/**
 * @brief Ctrl + kolečko v bodě @p p: snímek s Ctrl a kurzorem (arch si přivlastní kolečko), pak otočení kolečkem.
 * @param p     Bod obrazovky.
 * @param wheel Otočení (kladné = nahoru).
 * @param ctrl  Držet Ctrl.
 */
static void pw_wheel_at(ImVec2 p, float wheel, bool ctrl)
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

/** @brief Ctrl + kolečko nad archem mění zvětšení o 1 v mezích 1x až 8x; bod pod kurzorem zůstane pod kurzorem. */
static void test_ctrl_wheel_zooms_sheet(void)
{
    /* 4x -> 5x: arch je při 5x větší než karta v obou směrech, takže rolování kotvu udrží */
    pcg_view_ui_opts()->zoom = 4;
    pw_frames(3);
    const ImVec2 p = pw_cell_center(10, 10);
    pw_wheel_at(p, 1.0f, true);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    TEST_ASSERT_EQUAL_INT_MESSAGE(5, pcg_view_ui_opts()->zoom, "-- Ctrl + wheel up zooms in");
    TEST_ASSERT_EQUAL_INT(5, t->zoom);
    TEST_ASSERT_EQUAL_INT_MESSAGE(10 * 32 + 10, t->hover_code, "-- the character under the cursor stays under the cursor");
    TEST_ASSERT_TRUE_MESSAGE(t->scroll_y > 0.0f, "-- the sheet scrolled to keep the point");

    pw_wheel_at(p, -1.0f, true);
    TEST_ASSERT_EQUAL_INT_MESSAGE(4, pcg_view_ui_opts()->zoom, "-- Ctrl + wheel down zooms out");
    pcg_view_ui_opts()->zoom = 2;
    pw_frames(3);
    pw_wheel_at(pw_cell_center(5, 5), -1.0f, true);
    TEST_ASSERT_EQUAL_INT(1, pcg_view_ui_opts()->zoom);
    pw_wheel_at(pw_cell_center(5, 5), -1.0f, true);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, pcg_view_ui_opts()->zoom, "-- not below 1x");

    pcg_view_ui_opts()->zoom = PCG_VIEW_ZOOM_MAX - 1;
    pw_frames(3);
    pw_wheel_at(pw_cell_center(2, 2), 1.0f, true);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_ZOOM_MAX, pcg_view_ui_opts()->zoom);
    pw_wheel_at(pw_cell_center(2, 2), 1.0f, true);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_VIEW_ZOOM_MAX, pcg_view_ui_opts()->zoom, "-- not above the maximum");
}

/** @brief Ctrl + kolečko z volby Fit vychází ze skutečného zvětšení a dá pevnou hodnotu; bez Ctrl a mimo arch se zvětšení nemění. */
static void test_ctrl_wheel_from_fit_and_without_ctrl(void)
{
    pcg_view_ui_opts()->zoom = PCG_VIEW_ZOOM_FIT;
    pw_frames(3);
    const int fit = pcg_view_ui_test_state()->zoom;
    TEST_ASSERT_TRUE(fit >= 2);
    pw_wheel_at(pw_cell_center(1, 1), -1.0f, true);
    TEST_ASSERT_EQUAL_INT_MESSAGE(fit - 1, pcg_view_ui_opts()->zoom, "-- Fit becomes a fixed zoom one step smaller");

    /* bez Ctrl: zvětšení beze změny */
    pcg_view_ui_opts()->zoom = 2;
    pw_frames(3);
    pw_wheel_at(pw_cell_center(3, 3), 1.0f, false);
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, pcg_view_ui_opts()->zoom, "-- wheel without Ctrl does not zoom");

    /* Ctrl + kolečko nad lištou (mimo arch): beze změny */
    const ImVec4 r = ui_test_rect("pcg.layout");
    pw_wheel_at(ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f), 1.0f, true);
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, pcg_view_ui_opts()->zoom, "-- Ctrl + wheel outside the sheet does not zoom");
}

/**
 * @brief Výchozí zvětšení je Fit width; arch 32 x 32 znaků na ploše širší než vyšší má ve Fit width větší
 *        zvětšení než ve Fit (Fit omezuje i výška); Ctrl + kolečko z Fit width vychází ze skutečného zvětšení.
 */
static void test_fit_width_default_and_larger(void)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_VIEW_ZOOM_FIT_WIDTH, pcg_view_ui_opts()->zoom, "-- default zoom is Fit width");
    pw_frames(3);
    const int fw = pcg_view_ui_test_state()->zoom;
    pcg_view_ui_opts()->zoom = PCG_VIEW_ZOOM_FIT;
    pw_frames(3);
    const int fit = pcg_view_ui_test_state()->zoom;
    TEST_ASSERT_TRUE_MESSAGE(fw > fit, "-- Fit width gives a larger zoom than Fit");

    pcg_view_ui_opts()->zoom = PCG_VIEW_ZOOM_FIT_WIDTH;
    pw_frames(3);
    pw_wheel_at(pw_cell_center(1, 1), -1.0f, true);
    TEST_ASSERT_EQUAL_INT_MESSAGE(fw - 1, pcg_view_ui_opts()->zoom, "-- Ctrl + wheel from Fit width");
}

/**
 * @brief Ctrl + kolečko při skutečném zvětšení nad 8 (Fit width s úzkým archem): nahoru nic nezmění,
 *        dolů skočí na skutečné - 1 oříznuté na 8 (nikdy ne zvětšení dolů kolečkem nahoru).
 */
static void test_ctrl_wheel_above_max_zoom(void)
{
    pcg_view_ui_opts()->layout_width = 2;
    pcg_view_ui_opts()->zoom = PCG_VIEW_ZOOM_FIT_WIDTH;
    pw_frames(3);
    const int real = pcg_view_ui_test_state()->zoom;
    TEST_ASSERT_TRUE_MESSAGE(real > PCG_VIEW_ZOOM_MAX, "-- narrow sheet in Fit width zooms above 8x");
    pw_wheel_at(pw_cell_center(0, 1), 1.0f, true);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_VIEW_ZOOM_FIT_WIDTH, pcg_view_ui_opts()->zoom, "-- wheel up at zoom >= 8x changes nothing");
    TEST_ASSERT_EQUAL_INT(real, pcg_view_ui_test_state()->zoom);
    pw_wheel_at(pw_cell_center(0, 1), -1.0f, true);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_VIEW_ZOOM_MAX, pcg_view_ui_opts()->zoom, "-- wheel down: real - 1, clipped to 8x");
}

/**
 * @brief Ctrl + kolečko nad archem karta nikdy neroluje: ani když Ctrl a kolečko přijdou v témž snímku,
 *        ani na mezi 8x, ani vodorovným kolečkem.
 */
static void test_ctrl_wheel_does_not_scroll(void)
{
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigInputTrickleEventQueue = false; /* Ctrl a kolečko opravdu v témž snímku */
    pcg_view_ui_opts()->zoom = PCG_VIEW_ZOOM_MAX;
    pw_frames(3);
    const ImVec2 p = pw_cell_center(3, 3);
    pw_wheel_at(p, -3.0f, false); /* odrolovat doprostřed svisle */
    io.AddMousePosEvent(p.x, p.y);
    io.AddMouseWheelEvent(-3.0f, 0.0f); /* a vodorovně */
    pw_frames(3);
    const st_PCG_VIEW_UI_TEST *t = pcg_view_ui_test_state();
    const float sy = t->scroll_y, sx = t->scroll_x;
    TEST_ASSERT_TRUE(sy > 0.0f);
    TEST_ASSERT_TRUE(sx > 0.0f);

    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddMouseWheelEvent(0.0f, 1.0f);
    pw_frame();
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_ZOOM_MAX, pcg_view_ui_opts()->zoom);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, sy, t->scroll_y, "-- Ctrl + wheel in the first Ctrl frame at 8x does not scroll");

    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    pw_frames(2);
    io.AddMouseWheelEvent(1.0f, 0.0f);
    pw_frame();
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    pw_frames(3);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, sx, t->scroll_x, "-- Ctrl + horizontal wheel does not scroll");
    TEST_ASSERT_FLOAT_WITHIN(0.5f, sy, t->scroll_y);
}

/**
 * @brief Hodnoty prvku INI `zoom`: 0 Fit, 6 pevné 6x, 9 Fit width; 10 tělo odmítne a použije výchozí Fit width.
 *
 * Knihovna cfg zapisuje hodnotu prvku přímo do pcg_view_ui_opts()->zoom (cfgelement_set_handlers v lepidle),
 * test proto hodnotu nastaví stejně; hodnotu mimo rozsah opraví tělo při kreslení.
 */
static void test_zoom_option_values(void)
{
    static const int in[4] = {0, 6, PCG_VIEW_ZOOM_FIT_WIDTH, 10};
    static const int out[4] = {PCG_VIEW_ZOOM_FIT, 6, PCG_VIEW_ZOOM_FIT_WIDTH, PCG_VIEW_ZOOM_FIT_WIDTH};
    for (int i = 0; i < 4; i++) {
        pcg_view_ui_test_reset();
        pcg_view_ui_opts()->zoom = in[i];
        pw_frames(3);
        TEST_ASSERT_EQUAL_INT(out[i], pcg_view_ui_opts()->zoom);
    }
    pcg_view_ui_test_reset();
    pcg_view_ui_opts()->zoom = 6;
    pw_frames(3);
    TEST_ASSERT_EQUAL_INT(6, pcg_view_ui_test_state()->zoom);
}

/** @brief Bitmapa 085h až 3C7h: návrh jen s rozdělením před strukturou (úsek končí 3C7h) a jen za ní (úsek začíná 085h). */
static void test_suggest_split_before_or_after_only(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) pw_scr_set(x, y, 0x085u + 27u * x + y);
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:1x1;3C8:2x2c"));
    pw_open_layout();
    pw_click_mark("pcg.sec_suggest0");
    pw_frames(3);
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(3, lay->nsections, "-- split only before the structure");
    TEST_ASSERT_EQUAL_UINT(0x000, lay->sec[0].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_NONE, lay->sec[0].group);
    TEST_ASSERT_EQUAL_UINT(0x085, lay->sec[1].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_CUSTOM, lay->sec[1].group);
    TEST_ASSERT_EQUAL_UINT(0x3C8, lay->sec[2].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_2X2_COLS, lay->sec[2].group);

    pw_escape();
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:1x1;085:2x2r"));
    pw_open_layout();
    pw_click_mark("pcg.sec_suggest1");
    pw_frames(3);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(3, lay->nsections, "-- split only after the structure");
    TEST_ASSERT_EQUAL_UINT(0x085, lay->sec[1].from);
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_CUSTOM, lay->sec[1].group);
    TEST_ASSERT_EQUAL_UINT(0x3C8, lay->sec[2].from);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PCG_VIEW_GROUP_2X2_ROWS, lay->sec[2].group, "-- the part after keeps the previous rule");
}

/** @brief 15 úseků a návrh, který potřebuje dvě vložení: úsek se nerozdělí a hláška neuvádí rozsah struktury. */
static void test_suggest_fifteen_sections_needing_two(void)
{
    for (unsigned y = 0; y < 25; y++)
        for (unsigned x = 0; x < 31; x++) pw_scr_set(x, y, 0x085u + 27u * x + y);
    TEST_ASSERT_TRUE(pcg_view_ui_layout_load_text("000:1x1;3D0:1x1;3D1:1x1;3D2:1x1;3D3:1x1;3D4:1x1;3D5:1x1;3D6:1x1;"
                                                  "3D7:1x1;3D8:1x1;3D9:1x1;3DA:1x1;3DB:1x1;3DC:1x1;3DD:1x1"));
    const st_PCG_VIEW_LAYOUT *lay = pcg_view_ui_test_layout();
    TEST_ASSERT_EQUAL_UINT(15, lay->nsections);
    pw_open_layout();
    pw_click_mark("pcg.sec_suggest0");
    pw_frames(3);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(15, lay->nsections, "-- 15 + 2 > 16: no split");
    TEST_ASSERT_EQUAL_INT(PCG_VIEW_GROUP_CUSTOM, lay->sec[0].group);
    const char *msg = pcg_view_ui_test_suggest_msg();
    TEST_ASSERT_NULL_MESSAGE(strstr(msg, "0x085"), msg);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(msg, "No room for more sections, rule applied to the whole section."), msg);
    TEST_ASSERT_EQUAL_STRING("Suggested 31 x 25 step 27, 1 from 1494 cell pairs. No room for more sections, rule applied to the whole section.", msg);
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_window_and_counts);
    RUN_TEST(test_click_selects);
    RUN_TEST(test_drag_selects_rect);
    RUN_TEST(test_click_2x2_rows);
    RUN_TEST(test_used_dims_only_with_used);
    RUN_TEST(test_single_color_notice);
    RUN_TEST(test_notice_order);
    RUN_TEST(test_arrow_moves);
    RUN_TEST(test_shift_down_extends);
    RUN_TEST(test_char_field_jump);
    RUN_TEST(test_f_toggles_freeze);
    RUN_TEST(test_copy_bytes);
    RUN_TEST(test_show_in_memory_browser);
    RUN_TEST(test_window_fits_1920);
    RUN_TEST(test_no_keys_to_machine);
    RUN_TEST(test_export_dialog_opens);
    RUN_TEST(test_export_png_encodes);
    RUN_TEST(test_focus_char_selects_and_scrolls);
    RUN_TEST(test_reopen_no_stale_changed);
    RUN_TEST(test_focus_char_focuses_window);
    RUN_TEST(test_single_color_notice_only_in_color_view);
    RUN_TEST(test_character_card_empty_selection);
    RUN_TEST(test_sections_add_change_remove);
    RUN_TEST(test_from_applied_after_edit);
    RUN_TEST(test_click_in_second_section);
    RUN_TEST(test_reset_and_odd_width);
    RUN_TEST(test_sections_ini_roundtrip);
    RUN_TEST(test_old_ini_layout_group);
    RUN_TEST(test_layout_errors_keep_last_valid);
    RUN_TEST(test_old_ini_saved_without_drawing);
    RUN_TEST(test_width_and_sections_saved_together);
    RUN_TEST(test_escape_discards_from);
    RUN_TEST(test_selection_kept_on_layout_change);
    RUN_TEST(test_suggest_2x2_rows);
    RUN_TEST(test_suggest_empty_screen);
    RUN_TEST(test_suggest_wide_block_changes_width);
    RUN_TEST(test_suggest_bitmap_rows_width_40);
    RUN_TEST(test_suggest_exact_section_not_split);
    RUN_TEST(test_suggest_full_sections_not_split);
    RUN_TEST(test_window_cannot_collapse);
    RUN_TEST(test_ctrl_wheel_zooms_sheet);
    RUN_TEST(test_ctrl_wheel_from_fit_and_without_ctrl);
    RUN_TEST(test_fit_width_default_and_larger);
    RUN_TEST(test_ctrl_wheel_above_max_zoom);
    RUN_TEST(test_ctrl_wheel_does_not_scroll);
    RUN_TEST(test_zoom_option_values);
    RUN_TEST(test_suggest_split_before_or_after_only);
    RUN_TEST(test_suggest_fifteen_sections_needing_two);
    return UNITY_END();
}
