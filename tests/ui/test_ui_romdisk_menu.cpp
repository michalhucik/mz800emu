/*
 * test_ui_romdisk_menu.cpp - menu HW & Devices > ROM Disk: rozbor obrazu (plán R2)
 *
 * Vykreslí rozbalené menu ROM Disk ve skutečném ImGui (skryté okno SDL)
 * a zachytí text menu (ImGui::LogToBuffer()):
 * - stav Connected s MZF: oddíl IPL Boot ukáže, že IPL obraz zavede,
 *   jméno MZF, adresy a výplň;
 * - obraz bez převodu s bajtem 0 jiným než 0A5h: proč ho IPL nezavede
 *   a hodnoty hlavičky;
 * - MZF typu 02h: upozornění, že ho IPL spustí jako strojový kód;
 * - stav Disconnected: oddíl IPL Boot chybí;
 * - plán R3: s připojeným řadičem FDC0 (bez karty Unicard) IPL zkusí
 *   disketu dřív: menu to řekne, poradí, jak řadič obejít, a ukáže rozbor
 *   obrazu bez řadiče. Na `25058904e` menu s řadičem hlásilo, že IPL obraz
 *   zavede (test_menu_fdc_first selže).
 * Na `55f27e9cd` se test nepřeloží (romdisk_diagnose() neexistuje) a menu
 * oddíl IPL Boot nemá.
 *
 * Bez SDL/GL (CI bez displeje) test vrátí 77 (ctest ho ukáže jako přeskočený).
 *
 * Licence: GPLv3
 */

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>
#include <string>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/imgui/backends/imgui_impl_sdl3.h"
#include "libs/imgui/backends/imgui_impl_opengl3.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
#include "hw-generic/romdisk/romdisk.h"
#include "hw-generic/fdc/fdc.h"
}
#include "i18n.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"

extern "C" void imgui_menu_romdisk(void);


/* Volby souborového dialogu (imgui_filechooser.cpp test nelinkuje; dialog se v testu neotvírá). */
void imgui_filechooser_prepare_config(baseui_fchooser_category_t category, IGFD::FileDialogConfig &config)
{
    (void)category;
    (void)config;
}


/** @brief Skryté okno SDL s kontextem OpenGL pro ImGui. */
static SDL_Window *s_win = NULL;
/** @brief Kontext OpenGL. */
static SDL_GLContext s_gl = NULL;
/** @brief Kontext ImGui. */
static ImGuiContext *s_ctx = NULL;
/** @brief SDL a OpenGL jsou k dispozici. */
static bool s_ui_ok = false;
/** @brief Dočasný adresář se soubory obrazů. */
static char *s_dir = NULL;


/**
 * @brief Založí skryté okno SDL, kontext OpenGL a ImGui.
 * @return true = UI připravené; false = bez displeje (testy se přeskočí).
 */
static bool ui_setup(void)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) return false;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    s_win = SDL_CreateWindow("mz800emu-test", 800, 600, SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL);
    if (!s_win) return false;
    s_gl = SDL_GL_CreateContext(s_win);
    if (!s_gl) return false;
    SDL_GL_MakeCurrent(s_win, s_gl);
    s_ctx = ImGui::CreateContext();
    ImGui::GetIO().IniFilename = NULL;
    if (!ImGui_ImplSDL3_InitForOpenGL(s_win, s_gl)) return false;
    if (!ImGui_ImplOpenGL3_Init("#version 130")) return false;
    return true;
}


/** @brief Zruší ImGui, kontext OpenGL a okno. */
static void ui_teardown(void)
{
    if (s_ctx)
    {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext(s_ctx);
        s_ctx = NULL;
    }
    if (s_gl) SDL_GL_DestroyContext(s_gl);
    if (s_win) SDL_DestroyWindow(s_win);
    SDL_Quit();
}


/**
 * @brief Vykreslí rozbalené menu ROM Disk v několika snímcích a vrátí jeho text z posledního snímku.
 * @return Text menu (ImGui::LogToBuffer()).
 */
static std::string render_menu_text(void)
{
    std::string text;
    for (int i = 0; i < 4; i++)
    {
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        ImGui::Begin("host");
        if (i == 0) ImGui::OpenPopup("DevicesPopup");
        if (ImGui::BeginPopup("DevicesPopup"))
        {
            if (i == 1) ImGui::OpenPopup(_L("ROM Disk###romdisk_menu"));
            if (i == 3) ImGui::LogToBuffer();
            imgui_menu_romdisk();
            if (i == 3)
            {
                text = GImGui->LogBuffer.c_str();
                ImGui::LogFinish();
            }
            ImGui::EndPopup();
        }
        ImGui::End();
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    }
    return text;
}


/**
 * @brief Zapíše soubor do dočasného adresáře.
 * @param name Jméno.
 * @param data Obsah.
 * @param len Délka.
 * @return Cesta (g_free).
 */
static char *write_file(const char *name, const uint8_t *data, size_t len)
{
    char *path = g_build_filename(s_dir, name, NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *)data, (gssize)len, NULL));
    return path;
}


/**
 * @brief Zapíše MZF s 16 bajty dat.
 * @param name Jméno souboru.
 * @param ftype Typ MZF.
 * @return Cesta (g_free).
 */
static char *write_mzf(const char *name, uint8_t ftype)
{
    uint8_t m[128 + 16];
    memset(m, 0, sizeof(m));
    m[0] = ftype;
    memcpy(&m[1], "MENU TEST\r", 10);
    m[0x12] = 16;
    m[0x14] = 0x00;
    m[0x15] = 0x20;
    m[0x16] = 0x03;
    m[0x17] = 0x20;
    return write_file(name, m, sizeof(m));
}


void setUp(void)
{
    s_dir = g_dir_make_tmp("mztest-romdisk-menu-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(s_dir);
    romdisk_set_state(ROMDISK_STATE_DISCONNECTED);
    romdisk_set_file(NULL);
    romdisk_set_base(ROMDISK_BASE_F8);
    romdisk_set_mzf_loader(0);
    /* rozbor bez řadiče FDC; test_menu_fdc_first ho připojí (plán R3) */
    g_fdc[FDC0].connected = FDC_DISCONNECTED;
}


void tearDown(void)
{
    romdisk_set_state(ROMDISK_STATE_DISCONNECTED);
    romdisk_set_file(NULL);
    GDir *d = g_dir_open(s_dir, 0, NULL);
    if (d)
    {
        const char *n;
        while ((n = g_dir_read_name(d)))
        {
            char *p = g_build_filename(s_dir, n, NULL);
            g_remove(p);
            g_free(p);
        }
        g_dir_close(d);
    }
    g_rmdir(s_dir);
    g_free(s_dir);
    s_dir = NULL;
}


/* Connected s MZF: IPL obraz zavede, menu ukáže jméno, adresy a výplň. */
static void test_menu_mzf_boots(void)
{
    if (!s_ui_ok) TEST_IGNORE_MESSAGE("SDL/GL not available");
    char *p = write_mzf("menu.mzf", 0x01);
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_file(p));
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_state(ROMDISK_STATE_CONNECTED));
    std::string t = render_menu_text();
    TEST_ASSERT_TRUE_MESSAGE(t.find("IPL Boot") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("The IPL loads and starts this image after a reset.") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("MZF \"MENU TEST\", type 01h, load 2000h, start 2003h") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("16 bytes and 149 padding bytes (00h), ROM disk length 00A5h") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("is not 01h") == std::string::npos, t.c_str());
    g_free(p);
}


/* Plán R4: volba Boot MZF as from tape v menu; s ní rozbor ukáže zavaděč a jeho adresu. */
static void test_menu_mzf_loader(void)
{
    if (!s_ui_ok) TEST_IGNORE_MESSAGE("SDL/GL not available");
    char *p = write_mzf("menu.mzf", 0x01);
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_file(p));
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_state(ROMDISK_STATE_CONNECTED));
    std::string t = render_menu_text();
    TEST_ASSERT_TRUE_MESSAGE(t.find("Boot MZF as from tape (adds a loader)") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("emulator's loader") == std::string::npos, t.c_str());
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_mzf_loader(1));
    t = render_menu_text();
    TEST_ASSERT_TRUE_MESSAGE(t.find("The IPL loads and starts this image after a reset.") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("MZF \"MENU TEST\", type 01h, load 2000h, start 2003h, 16 bytes") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("Loaded through the emulator's loader at 1200h") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("padding bytes") == std::string::npos, t.c_str());
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_mzf_loader(0));
    g_free(p);
}


/* Obraz bez převodu s bajtem 0 = 12h: menu řekne proč ho IPL nezavede a ukáže hlavičku. */
static void test_menu_raw_byte0(void)
{
    if (!s_ui_ok) TEST_IGNORE_MESSAGE("SDL/GL not available");
    const uint8_t img[9] = { 0x12, 0x00, 0x00, 0x30, 0x00, 0x30, 0x00, 0x00, 0x00 };
    char *p = write_file("raw.rom", img, sizeof(img));
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_file(p));
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_state(ROMDISK_STATE_CONNECTED));
    std::string t = render_menu_text();
    TEST_ASSERT_TRUE_MESSAGE(t.find("Byte 0 is 12h, not 0A5h") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("Image header: length 0012h, load 3000h, start 3000h") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("MZF \"") == std::string::npos, t.c_str());
    g_free(p);
}


/* MZF typu 02h: upozornění na spuštění jako strojový kód; Disconnected: oddíl IPL Boot chybí. */
static void test_menu_mzf_type_and_disconnected(void)
{
    if (!s_ui_ok) TEST_IGNORE_MESSAGE("SDL/GL not available");
    char *p = write_mzf("basic.mzf", 0x02);
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_file(p));
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_state(ROMDISK_STATE_CONNECTED));
    std::string t = render_menu_text();
    TEST_ASSERT_TRUE_MESSAGE(t.find("File type 02h is not 01h (machine code)") != std::string::npos, t.c_str());
    romdisk_set_state(ROMDISK_STATE_DISCONNECTED);
    t = render_menu_text();
    TEST_ASSERT_TRUE_MESSAGE(t.find("ROM Disk Options") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("IPL Boot") == std::string::npos, t.c_str());
    g_free(p);
}


/* Plán R3: připojený FDC0 bez karty = IPL zkusí disketu dřív; menu poradí a ukáže rozbor obrazu bez řadiče. */
static void test_menu_fdc_first(void)
{
    if (!s_ui_ok) TEST_IGNORE_MESSAGE("SDL/GL not available");
    char *p = write_mzf("menu.mzf", 0x01);
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_file(p));
    TEST_ASSERT_EQUAL_INT(0, romdisk_set_state(ROMDISK_STATE_CONNECTED));
    g_fdc[FDC0].connected = FDC_CONNECTED;
    std::string t = render_menu_text();
    g_fdc[FDC0].connected = FDC_DISCONNECTED;
    TEST_ASSERT_TRUE_MESSAGE(t.find("The IPL finds the floppy controller before the ROM disk: it tries to boot the "
                                    "disk in drive A, or without a disk shows Make ready FD and its menu.")
                                 != std::string::npos,
                             t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("FD Controller > Not Connected") != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("Without the floppy controller: The IPL loads and starts this image after a reset.")
                                 != std::string::npos, t.c_str());
    TEST_ASSERT_TRUE_MESSAGE(t.find("MZF \"MENU TEST\"") != std::string::npos, t.c_str());
    g_free(p);
}


int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_ui_ok = ui_setup();
    UNITY_BEGIN();
    RUN_TEST(test_menu_mzf_boots);
    RUN_TEST(test_menu_raw_byte0);
    RUN_TEST(test_menu_mzf_type_and_disconnected);
    RUN_TEST(test_menu_fdc_first);
    RUN_TEST(test_menu_mzf_loader);
    int result = UNITY_END();
    ui_teardown();
    mztest_teardown();
    if (!s_ui_ok && result == 0) return 77;
    return result;
}
