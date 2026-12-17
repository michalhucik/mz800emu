/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_ui_gide_menu.cpp
 * @brief Menu HW & Devices > GIDE (experimental) a zásahy gide_request.h.
 *
 * Skutečné menu (menu_gide.cpp) nad skutečnou kartou a skutečnou frontou zásahů, v ImGui
 * bez okna SDL a bez rendereru. Test jezdí myší: submenu otevře najetím, položky stiskne
 * kliknutím na místo, kde je menu nakreslilo (ui_test_mark()); text menu čte
 * z ImGui::LogToBuffer(). Souborový dialog nahrazuje stub, který si zapamatuje callback
 * a test ho "potvrdí" zvolenou cestou.
 *
 * Soubory i INI karty leží v dočasném adresáři testu.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <string>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "main.h"
#include <glib.h>
#include <glib/gstdio.h>

extern "C" {
#include "mztest.h"
#include "mztest_tmpdir.h"
#include "unity.h"
#include "cfgmain.h"
#include "device_request.h"
#include "replay.h"
#include "replay_media.h"
#include "emulator/emulator.h"
#include "hw-generic/gdg/gdg.h"
#include "hw-generic/gide/gide.h"
#include "hw-generic/gide/gide_request.h"
#include "libs/cfgfile/cfgroot.h"
#include "snapshot/snapshot_config.h"
}

#include "baseui/baseui_filechooser.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/devices/device_request_ui.h"
#include "ui-imgui/devices/media_unsaved_dialog.h"
#include "ui-imgui/message/message_window.h"
#include "ui-imgui/topmenu/topmenu.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"

/** @brief Délka nejmenšího obrazu disku (1008 sektorů). */
#define IMG_LEN 516096u

/** @brief Stav UI, který jinak zakládá myimgui.cpp. */
static MyImGui s_gui;
/** @brief Globální ukazatel na stav UI. */
MyImGui *g_gui = &s_gui;

/** @brief Dočasný adresář testu (vlastní ho registr mztest_tmpdir). */
static const char *s_dir;
/** @brief Původní kořen konfigurace, vrací ho tearDown(). */
static struct st_CFGROOT *s_saved_root;
/** @brief Dočasný kořen konfigurace karty. */
static struct st_CFGROOT *s_tmp_root;
/** @brief Původní cfg_dir aplikace. */
static char *s_saved_cfg_dir;
/** @brief Cesta dočasného INI. */
static std::string s_ini;
/** @brief Cesty dvou obrazů disků. */
static std::string s_a, s_b;
/** @brief Kontext ImGui (zakládá setUp()). */
static ImGuiContext *s_ctx;

/* ================================================================
 * Stuby: hlášení uživateli, souborový dialog, obsluhy jiných zařízení
 * ================================================================ */

/** @brief Počet hlášení jádra (baseui_show_message_tr()). */
static int s_reports;
/** @brief Text posledního hlášení jádra. */
static std::string s_report;
/** @brief Počet zpráv okna zpráv (imgui_message_create()). */
static int s_messages;
/** @brief Text poslední zprávy okna zpráv. */
static std::string s_message;

/**
 * @brief Náhrada hlášení uživateli: zapamatuje si text.
 * @param is_error Chyba.
 * @param format   Formát printf.
 */
extern "C" void baseui_show_message_tr(bool is_error, const char *format, ...)
{
    (void)is_error;
    va_list ap;
    va_start(ap, format);
    char *t = g_strdup_vprintf(format, ap);
    va_end(ap);
    s_report = t;
    s_reports++;
    g_free(t);
}

/**
 * @brief Stub okna zpráv: počítá zprávy a zapamatuje si text.
 * @param type    Druh (nepoužitý).
 * @param message Text.
 */
extern "C" void imgui_message_create(ui_message_type_t type, const char *message)
{
    (void)type;
    s_message = message;
    s_messages++;
}

/** @brief Stub obsluhy Unicardu (test ji nelinkuje). */
extern "C" bool imgui_unicard_device_request_result(const st_DEVICE_REQ_RESULT *res) { (void)res; return false; }
/** @brief Stub obsluhy kazety (test ji nelinkuje). */
extern "C" bool imgui_cmt_device_request_result(const st_DEVICE_REQ_RESULT *res) { (void)res; return false; }
/** @brief Stub kopie dat úpravy pásky (test ji nelinkuje). */
extern "C" void imgui_cmt_device_request_capture(const st_DEVICE_REQ_RESULT *res) { (void)res; }

/** @brief Stub dialogu neuložených změn médií (karta GIDE žádné nemá). */
void imgui_media_unsaved_dialog_show(const st_DEVICE_REQ_UNSAVED *u) { (void)u; }

/** @brief Druh posledního otevřeného souborového dialogu: 0 = žádný, 1 = otevření, 2 = čtení i zápis. */
static int s_chooser;
/** @brief Callback posledního souborového dialogu. */
static BaseuiFchooserCb s_chooser_cb;
/** @brief Data callbacku. */
static gpointer s_chooser_data;

/** @brief Stub dialogu otevření souboru: zapamatuje si callback. */
extern "C" baseui_fchooser_t *baseui_filechooser_open_file(baseui_fchooser_category_t category, const char *title,
                                                           const char *filter, const char *path, const char *fileName,
                                                           const char *filePathName, BaseuiFchooserCb cb,
                                                           gpointer user_data)
{
    (void)category; (void)title; (void)filter; (void)path; (void)fileName; (void)filePathName;
    s_chooser = 1;
    s_chooser_cb = cb;
    s_chooser_data = user_data;
    return NULL;
}

/** @brief Stub dialogu souboru pro čtení i zápis: zapamatuje si callback. */
extern "C" baseui_fchooser_t *baseui_filechooser_open_rw_file(baseui_fchooser_category_t category, const char *title,
                                                              const char *filter, const char *path,
                                                              const char *fileName, const char *filePathName,
                                                              BaseuiFchooserCb cb, gpointer user_data)
{
    (void)category; (void)title; (void)filter; (void)path; (void)fileName; (void)filePathName;
    s_chooser = 2;
    s_chooser_cb = cb;
    s_chooser_data = user_data;
    return NULL;
}

/**
 * @brief Ověří druh otevřeného souborového dialogu a zavře ho.
 * @param kind Očekávaný druh (s_chooser).
 * @param path Zvolená cesta, NULL = zrušeno.
 */
static void choose(int kind, const char *path)
{
    TEST_ASSERT_EQUAL_INT_MESSAGE(kind, s_chooser, "file dialog kind");
    baseui_fchooser_t f;
    memset(&f, 0, sizeof(f));
    f.state = path ? BASEUI_FCHOOSER_STATE_CLOSED_OK : BASEUI_FCHOOSER_STATE_CLOSED_CANCEL;
    f.selected_filePathName = (char *)path;
    f.user_data = s_chooser_data;
    s_chooser = 0;
    s_chooser_cb(&f);
}

/* ================================================================
 * Pomocné funkce: soubory, konfigurace, fronta
 * ================================================================ */

/**
 * @brief Cesta souboru v dočasném adresáři.
 * @param name Jméno.
 */
static std::string in_dir(const char *name)
{
    char *p = g_build_filename(s_dir, name, NULL);
    std::string out = p;
    g_free(p);
    return out;
}

/**
 * @brief Založí soubor vyplněný jedním bajtem.
 * @param name Jméno v dočasném adresáři.
 * @param len  Délka.
 * @param fill Výplň.
 * @return Cesta.
 */
static std::string make_file(const char *name, size_t len, char fill)
{
    const std::string path = in_dir(name);
    const std::string data(len, fill);
    TEST_ASSERT_TRUE(g_file_set_contents(path.c_str(), data.c_str(), (gssize)len, NULL));
    return path;
}

/**
 * @brief Obsah souboru na disku hostitele.
 * @param path Cesta.
 */
static std::string file_text(const std::string &path)
{
    char *d = NULL;
    gsize n = 0;
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path.c_str(), &d, &n, NULL), path.c_str());
    std::string out(d, n);
    g_free(d);
    return out;
}

/** @brief Uloží dočasné INI a vrátí jeho text. */
static std::string ini_text(void)
{
    cfgroot_save(g_cfgmain);
    return file_text(s_ini);
}

/**
 * @brief Provede zařazený zásah jako emu vlákno a vrátí jeho výsledek.
 * @param seq Číslo z gide_request_*(); 0 = chyba testu.
 */
static st_DEVICE_REQ_RESULT done(uint32_t seq)
{
    st_DEVICE_REQ_RESULT r;
    TEST_ASSERT_NOT_EQUAL_UINT32_MESSAGE(0, seq, "the request was not queued");
    device_request_poll();
    TEST_ASSERT_TRUE(device_request_take_result(&r));
    TEST_ASSERT_EQUAL_UINT32(seq, r.seq);
    return r;
}

/* ================================================================
 * Pomocné funkce: ImGui bez okna
 * ================================================================ */

/** @brief Text otevřeného menu z posledního snímku, řádky oddělené '\n'. */
static std::string s_text;

/** @brief Jeden snímek: výsledky zásahů a dialog jako hlavní okno, pak menu v popupu. */
static void frame(void)
{
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    imgui_device_request_results();
    imgui_gide_replace_dialog();
    ImGui::SetNextWindowPos(ImVec2(10, 10));
    ImGui::Begin("host");
    if (ImGui::BeginPopup("Devices")) {
        ImGui::LogToBuffer();
        device_state_lock();
        imgui_menu_gide();
        device_state_unlock();
        s_text.clear();
        for (const char *c = GImGui->LogBuffer.c_str(); *c; c++)
            if (*c != '\r') s_text += *c;
        s_text += '\n';
        ImGui::LogFinish();
        ImGui::EndPopup();
    }
    ImGui::End();
    ImGui::EndFrame();
}

/**
 * @brief Najede myší na prvek se značkou a nechá proběhnout několik snímků.
 * @param mark Značka (ui_test_mark()).
 */
static void hover(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGui::GetIO().AddMousePosEvent((r.x + r.z) / 2, (r.y + r.w) / 2);
    for (int i = 0; i < 4; i++) frame();
}

/**
 * @brief Text bubliny, která se ukáže, když myš nad prvkem chvíli stojí.
 * @param mark Značka.
 * @return Text; prázdný = bublina se neukázala.
 */
static std::string tooltip(const char *mark)
{
    hover(mark);
    for (int i = 0; i < 90; i++) frame(); /* prodleva bubliny, 1,5 s času ImGui */
    const char *t = ui_widgets_test_tooltip_text();
    return t ? t : "";
}

/**
 * @brief Klikne na prvek se značkou.
 * @param mark Značka.
 */
static void click(const char *mark)
{
    hover(mark);
    ImGui::GetIO().AddMouseButtonEvent(0, true);
    frame();
    ImGui::GetIO().AddMouseButtonEvent(0, false);
    frame();
    frame();
}

/**
 * @brief Otevře menu GIDE (i když ho předchozí položka zavřela) a vrátí jeho text.
 * @param submenu Značka podmenu, které se má taky otevřít, nebo NULL.
 */
static std::string open_menu(const char *submenu)
{
    ImGui::GetIO().AddMousePosEvent(1500, 900);
    ImGui::NewFrame();
    ImGui::Begin("host");
    ImGui::OpenPopup("Devices");
    ImGui::End();
    ImGui::EndFrame();
    frame();
    frame();
    hover("gide.menu");
    if (submenu) hover(submenu);
    return s_text;
}

/**
 * @brief Otevře menu a stiskne položku.
 * @param submenu Podmenu, ve kterém položka je, nebo NULL.
 * @param item    Značka položky.
 */
static void press(const char *submenu, const char *item)
{
    open_menu(submenu);
    click(item);
}

/** @brief Provede čekající zásahy jako emu vlákno a nechá UI vyzvednout výsledky. */
static void emu_and_ui(void)
{
    device_request_poll();
    for (int i = 0; i < 3; i++) frame();
}

/**
 * @brief Ověří, že text obsahuje (nebo neobsahuje) řetězec.
 * @param t    Text.
 * @param what Hledaný řetězec.
 * @param want true = má být.
 */
static void check_has(const std::string &t, const char *what, bool want)
{
    const std::string msg = std::string(want ? "missing '" : "unexpected '") + what + "' in:\n" + t;
    TEST_ASSERT_TRUE_MESSAGE((t.find(what) != std::string::npos) == want, msg.c_str());
}

/** @brief Text má obsahovat @p what. */
#define HAS(t, what) check_has((t), (what), true)
/** @brief Text nemá obsahovat @p what. */
#define HAS_NOT(t, what) check_has((t), (what), false)

/** @brief Je otevřený dialog přepisu souboru? */
static bool dialog_open(void)
{
    for (int n = 0; n < GImGui->OpenPopupStack.Size; n++) {
        const ImGuiWindow *w = GImGui->OpenPopupStack[n].Window;
        if (w && strstr(w->Name, "###gide_replace")) return true;
    }
    return false;
}

/* ================================================================
 * Příprava a úklid
 * ================================================================ */

/** @brief Prázdné INI, odpojená karta, dva obrazy a nový kontext ImGui. */
void setUp(void)
{
    s_ini = in_dir("gide.ini");
    s_a = make_file("a.img", IMG_LEN, 0x11);
    s_b = make_file("b.img", IMG_LEN, 0x22);
    s_saved_root = g_cfgmain;
    s_saved_cfg_dir = g_sdlapp->paths->cfg_dir;
    g_sdlapp->paths->cfg_dir = g_strdup(s_dir);
    g_remove(s_ini.c_str());
    gide_exit();
    s_tmp_root = cfgroot_new((char *)s_ini.c_str());
    g_cfgmain = s_tmp_root;
    gide_init();
    g_emulator.paused = true;

    device_request_clear();
    s_reports = s_messages = s_chooser = 0;
    s_report.clear();
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    s_ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(1600.0f, 1000.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    (void)ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    frame();
}

/** @brief Ukončí záznam i přehrávání, zruší kontext ImGui a vrátí původní konfiguraci. */
void tearDown(void)
{
    if (replay_is_active()) {
        replay_request_stop();
        replay_on_paused();
    }
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(s_ctx);
    device_request_clear();
    gide_exit();
    g_cfgmain = s_saved_root;
    cfgroot_destroy(s_tmp_root);
    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = s_saved_cfg_dir;
}

/* ================================================================
 * Menu
 * ================================================================ */

/** @brief Connected: klik zařadí zásah, karta se připojí až na emu vlákně a druhý klik ji odpojí. */
static void test_connected(void)
{
    HAS(open_menu(NULL), "Connected");
    HAS(s_text, "GIDE (experimental)");
    TEST_ASSERT_EQUAL_STRING("Based on documentation; not verified on real hardware.", tooltip("gide.menu").c_str());
    click("gide.connected");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, g_gide.connected, "the menu itself changes nothing");
    TEST_ASSERT_EQUAL_INT(1, device_request_pending());
    emu_and_ui();
    TEST_ASSERT_EQUAL_UINT(1, g_gide.connected);
    TEST_ASSERT_TRUE(GIDE_TEST_PORT(0x8F));
    HAS(ini_text(), "connected = 1");
    press(NULL, "gide.connected");
    emu_and_ui();
    TEST_ASSERT_EQUAL_UINT(0, g_gide.connected);
    TEST_ASSERT_EQUAL_INT(0, s_reports + s_messages);
}

/** @brief Base Address nabízí právě povolené základny, výchozí je označená; klik ji změní. */
static void test_base_addresses(void)
{
    const std::string t = open_menu("gide.base");
    for (unsigned b = 0; b < 0x100; b++) {
        char text[8];
        g_snprintf(text, sizeof(text), "%02Xh", b);
        check_has(t, text, gide_base_is_allowed(b));
    }
    HAS(t, "80h (default)");
    HAS_NOT(t, "90h (default)");
    click("gide.base_b0");
    TEST_ASSERT_EQUAL_HEX(0x80, g_gide.base);
    emu_and_ui();
    TEST_ASSERT_EQUAL_HEX(0xB0, g_gide.base);
}

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
/** @brief GIDE State okno otevře, druhým stiskem zavře a kartě zásah neposílá. */
static void test_state_window(void)
{
    s_gui.showGideStateWindow = false;
    HAS(open_menu(NULL), "GIDE State (debugger)...");
    click("gide.state");
    TEST_ASSERT_TRUE(s_gui.showGideStateWindow);
    press(NULL, "gide.state");
    TEST_ASSERT_FALSE(s_gui.showGideStateWindow);
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
}
#endif

/** @brief Bez obrazu jsou Read-only a Eject zakázané, Select Image a New Image ne. */
static void test_empty_drive(void)
{
    const std::string t = open_menu(NULL);
    HAS(t, "Master: Not inserted");
    HAS(t, "Slave: Not inserted");
    HAS(t, "Eject");
    HAS_NOT(t, "Reconnect Image");
    click("gide.0.readonly");
    click("gide.0.eject");
    click("gide.1.readonly");
    click("gide.1.eject");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, device_request_pending(), "disabled items queue nothing");
    click("gide.1.select");
    choose(1, NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, device_request_pending(), "a cancelled file dialog queues nothing");
}

/** @brief Select Image, Read-only a Eject pracují s diskem, ke kterému patří. */
static void test_select_readonly_eject(void)
{
    gide_set_connected(true);
    press(NULL, "gide.1.select");
    choose(1, s_b.c_str());
    TEST_ASSERT_NULL(gide_drive_open_path(1));
    emu_and_ui();
    TEST_ASSERT_EQUAL_STRING(s_b.c_str(), gide_drive_open_path(1));
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    const std::string t = open_menu(NULL);
    HAS(t, "Master: Not inserted");
    HAS(t, "Slave: b.img");
    HAS_NOT(t, "b.img (");

    click("gide.1.readonly");
    emu_and_ui();
    TEST_ASSERT_TRUE(gide_drive_is_readonly(1));
    TEST_ASSERT_EQUAL_UINT(0, g_gide.drive[0].want_readonly);
    HAS_NOT(open_menu(NULL), "b.img ("); /* ochranu chtěl uživatel, ukazuje ji zaškrtnutí */
    click("gide.1.eject");
    emu_and_ui();
    TEST_ASSERT_NULL(gide_drive_open_path(1));
    TEST_ASSERT_EQUAL_STRING("", g_gide.drive[1].filepath);
    HAS(open_menu(NULL), "Slave: Not inserted");
    TEST_ASSERT_EQUAL_INT(0, s_reports + s_messages);
}

/** @brief Odpojený disk: řádek to řekne, místo Eject je Reconnect Image a disk vrátí. */
static void test_detached(void)
{
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str()));
    HAS(open_menu(NULL), "Eject");
    gide_drive_close(0);
    const std::string t = open_menu(NULL);
    HAS(t, "Master: a.img (detached)");
    HAS(t, "Reconnect Image");
    TEST_ASSERT_TRUE_MESSAGE(t.find("Reconnect Image") < t.find("Slave:"), "the item belongs to the master");
    TEST_ASSERT_TRUE_MESSAGE(t.find("Eject") > t.find("Slave:"), "Eject of the master is replaced");
    const std::string tip = tooltip("gide.0.row");
    HAS(tip, s_a.c_str());
    HAS(tip, "Detached after snapshot load to protect the image.");
    click("gide.0.reconnect");
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    emu_and_ui();
    TEST_ASSERT_EQUAL_STRING(s_a.c_str(), gide_drive_open_path(0));
    const std::string t2 = open_menu(NULL);
    HAS(t2, "Master: a.img");
    HAS_NOT(t2, "(detached)");
    HAS_NOT(t2, "Reconnect Image");
}

/** @brief Obraz odpojené karty není odpojený disk: řádek má jen jméno a disk jde vysunout. */
static void test_disconnected_card(void)
{
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str()));
    TEST_ASSERT_NULL(gide_drive_open_path(0));
    const std::string t = open_menu(NULL);
    HAS(t, "Master: a.img");
    HAS_NOT(t, "a.img (");
    HAS_NOT(t, "Reconnect Image");
    click("gide.0.eject");
    emu_and_ui();
    TEST_ASSERT_EQUAL_STRING("", g_gide.drive[0].filepath);
}

/** @brief Řádek řekne, proč je disk chráněný proti zápisu, když to uživatel nechtěl. */
static void test_readonly_reason(void)
{
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str()));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, s_a.c_str()));
    std::string t = open_menu(NULL);
    HAS_NOT(t, "Master: a.img (");
    HAS(t, "Slave: a.img (read-only: file in use)");

    TEST_ASSERT_EQUAL_INT(0, g_chmod(s_b.c_str(), 0444));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, s_b.c_str()));
    t = open_menu(NULL);
    g_chmod(s_b.c_str(), 0644);
    HAS(t, "Slave: b.img (read-only: file not writable)");
}

/** @brief Ochrana po přehrání záznamu: řádek a bublina ji vysvětlí, odškrtnutí Read-only ji zruší, i u dočasného obrazu. */
static void test_replay_protection(void)
{
    const std::string tmp = make_file("tmp_replay.img", IMG_LEN, 0x33);
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str()));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_open_temp(1, tmp.c_str(), false));
    for (int u = 0; u < GIDE_UNITS; u++) gide_drive_set_replay_protect(u, true);
    HAS(open_menu(NULL), "Master: a.img (read-only: after input replay)");
    HAS(tooltip("gide.0.row"), "Write-protected after input replay, until reset");
    open_menu(NULL);
    click("gide.0.readonly");
    emu_and_ui();
    TEST_ASSERT_FALSE(gide_drive_is_readonly(0));
    TEST_ASSERT_EQUAL_UINT(0, g_gide.drive[0].want_readonly);
    TEST_ASSERT_TRUE(gide_drive_is_readonly(1));
    HAS_NOT(open_menu(NULL), "a.img (");
    click("gide.1.readonly");
    emu_and_ui();
    TEST_ASSERT_FALSE(gide_drive_is_readonly(1));
    TEST_ASSERT_TRUE(g_gide.drive[1].temp);
}

/** @brief Dočasný obraz je označený a volba Read-only, která se ho netýká, je zakázaná. */
static void test_temporary_image(void)
{
    const std::string tmp = make_file("tmp.img", IMG_LEN, 0x33);
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_open_temp(0, tmp.c_str(), true));
    const std::string t = open_menu(NULL);
    HAS(t, "Master: tmp.img (temporary)");
    click("gide.0.readonly");
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
    click("gide.0.eject");
    emu_and_ui();
    TEST_ASSERT_NULL(gide_drive_open_path(0));
}

/** @brief Dlouhé jméno se zkrátí po celých znacích na 40, začátek i přípona zůstanou. */
static void test_long_name(void)
{
    std::string name = "start";
    for (int i = 0; i < 60; i++) name += "ř";
    const std::string p = make_file((name + "end.img").c_str(), IMG_LEN, 0);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, p.c_str()));
    const std::string t = open_menu(NULL);
    const size_t from = t.find("Master: ") + 8;
    const std::string row = t.substr(from, t.find('\n', from) - from);
    HAS(row, "startř");
    HAS(row, "ř...ř");
    HAS(row, "řend.img");
    TEST_ASSERT_TRUE(g_utf8_validate(row.c_str(), -1, NULL));
    TEST_ASSERT_EQUAL_INT(40, (int)g_utf8_strlen(row.c_str(), -1));
}

/** @brief Připojení karty s chybějícím obrazem: hlášení s důvodem, řádek není "detached", Reconnect Image disk vrátí. */
static void test_missing_image(void)
{
    const std::string gone = make_file("gone.img", IMG_LEN, 0x44);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, gone.c_str()));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, s_b.c_str()));
    TEST_ASSERT_EQUAL_INT(0, g_remove(gone.c_str()));
    press(NULL, "gide.connected");
    emu_and_ui();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, g_gide.connected, "the card is connected without the missing disk");
    TEST_ASSERT_EQUAL_INT(1, s_reports);
    HAS(s_report, "GIDE HDD0");
    HAS(s_report, "gone.img");
    HAS(s_report, "the file cannot be opened");
    std::string t = open_menu(NULL);
    HAS(t, "Master: gone.img (cannot be opened)");
    HAS_NOT(t, "(detached)");
    HAS(t, "Slave: b.img");
    HAS(tooltip("gide.0.row"), "the file cannot be opened");

    click("gide.0.reconnect"); /* Reconnect Image: soubor pořád chybí */
    emu_and_ui();
    TEST_ASSERT_EQUAL_INT(2, s_reports);
    make_file("gone.img", IMG_LEN, 0x44);
    press(NULL, "gide.0.reconnect");
    emu_and_ui();
    TEST_ASSERT_EQUAL_INT(2, s_reports);
    TEST_ASSERT_EQUAL_STRING(gone.c_str(), gide_drive_open_path(0));
    HAS_NOT(open_menu(NULL), "(cannot be opened)");
}

/** @brief Disk, jehož soubor zmizel natrvalo, jde vysunout i při připojené kartě; Reconnect Image zůstává před Eject. */
static void test_missing_image_eject(void)
{
    const std::string gone = make_file("gone.img", IMG_LEN, 0x44);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, gone.c_str()));
    TEST_ASSERT_EQUAL_INT(0, g_remove(gone.c_str()));
    gide_set_connected(true);
    const std::string t = open_menu(NULL);
    HAS(t, "Master: gone.img (cannot be opened)");
    const size_t slave = t.find("Slave:");
    const size_t reconnect = t.find("Reconnect Image");
    const size_t eject = t.find("Eject");
    TEST_ASSERT_TRUE_MESSAGE(reconnect < eject && eject < slave, "the master offers both items");
    click("gide.0.eject");
    emu_and_ui();
    TEST_ASSERT_EQUAL_STRING("", g_gide.drive[0].filepath);
    const std::string t2 = open_menu(NULL);
    HAS(t2, "Master: Not inserted");
    HAS_NOT(t2, "Reconnect Image");
    TEST_ASSERT_EQUAL_INT(0, s_reports + s_messages);
}

/** @brief Vadný obraz v Select Image: hlášení s důvodem a dosavadní disk zůstane. */
static void test_select_bad_image(void)
{
    const std::string bad = make_file("bad.img", 1000, 0);
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str()));
    press(NULL, "gide.0.select");
    choose(1, bad.c_str());
    emu_and_ui();
    TEST_ASSERT_EQUAL_INT(1, s_reports);
    HAS(s_report, "bad.img");
    HAS(s_report, gide_image_result_text(GIDE_IMG_ERR_SIZE));
    TEST_ASSERT_EQUAL_STRING(s_a.c_str(), gide_drive_open_path(0));
}

/* ================================================================
 * New Image
 * ================================================================ */

/** @brief New Image nad volnou cestou založí prázdný obraz zvolené velikosti a vloží ho, bez dotazu. */
static void test_new_image(void)
{
    const std::string p = in_dir("new.img");
    g_remove(p.c_str());
    gide_set_connected(true);
    press("gide.1.new", "gide.1.new_32");
    choose(2, p.c_str());
    TEST_ASSERT_FALSE(g_file_test(p.c_str(), G_FILE_TEST_EXISTS));
    emu_and_ui();
    TEST_ASSERT_FALSE(dialog_open());
    TEST_ASSERT_EQUAL_STRING(p.c_str(), gide_drive_open_path(1));
    const std::string data = file_text(p);
    TEST_ASSERT_EQUAL_UINT64(32u * 1024 * 1024, data.size());
    TEST_ASSERT_TRUE(data.find_first_not_of('\0') == std::string::npos);
    TEST_ASSERT_EQUAL_INT(0, s_reports + s_messages);
    gide_drive_eject(1);
    g_remove(p.c_str());
}

/** @brief New Image nad existujícím souborem se zeptá; Cancel, Enter i Escape ho nechají, Replace ho nahradí. */
static void test_new_image_replace(void)
{
    const std::string before = file_text(s_b);
    gide_set_connected(true);
    press("gide.0.new", "gide.0.new_8");
    choose(2, s_b.c_str());
    emu_and_ui();
    TEST_ASSERT_TRUE(dialog_open());
    click("gide.replace_cancel");
    TEST_ASSERT_FALSE(dialog_open());
    emu_and_ui();
    TEST_ASSERT_TRUE_MESSAGE(before == file_text(s_b), "Cancel keeps the file");

    /* Enter hned, Enter po kliknutí do textu dialogu, Escape */
    for (int i = 0; i < 3; i++) {
        const ImGuiKey key = (i == 2) ? ImGuiKey_Escape : ImGuiKey_Enter;
        press("gide.0.new", "gide.0.new_8");
        choose(2, s_b.c_str());
        emu_and_ui();
        TEST_ASSERT_TRUE(dialog_open());
        if (i == 1) click("gide.replace_text");
        TEST_ASSERT_TRUE(dialog_open());
        ImGui::GetIO().AddKeyEvent(key, true);
        frame();
        ImGui::GetIO().AddKeyEvent(key, false);
        emu_and_ui();
        TEST_ASSERT_FALSE(dialog_open());
        TEST_ASSERT_TRUE_MESSAGE(before == file_text(s_b), "Enter and Escape keep the file");
        TEST_ASSERT_NULL(gide_drive_open_path(0));
    }

    press("gide.0.new", "gide.0.new_8");
    choose(2, s_b.c_str());
    emu_and_ui();
    click("gide.replace_ok");
    emu_and_ui();
    TEST_ASSERT_FALSE(dialog_open());
    TEST_ASSERT_EQUAL_STRING(s_b.c_str(), gide_drive_open_path(0));
    TEST_ASSERT_EQUAL_UINT64(8u * 1024 * 1024, file_text(s_b).size());
    TEST_ASSERT_EQUAL_INT(0, s_reports + s_messages);
}

/**
 * @brief Druhý dotaz na přepis se zahodí, dokud první čeká na otevření i dokud je otevřený: dialog se
 *        uživateli nezmění pod rukou a Replace přepíše soubor, na který se zeptal.
 */
static void test_second_replace_ignored(void)
{
    const std::string other = make_file("other.img", IMG_LEN, 0x55);
    const std::string before = file_text(other);
    gide_set_connected(true);
    for (int open = 0; open < 2; open++) {
        TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str())); /* uvolní b.img */
        make_file("b.img", IMG_LEN, 0x22);
        press("gide.0.new", "gide.0.new_8");
        choose(2, s_b.c_str());
        press("gide.1.new", "gide.1.new_32");
        if (open) {
            emu_and_ui();
            TEST_ASSERT_TRUE(dialog_open());
        }
        choose(2, other.c_str());
        emu_and_ui();
        TEST_ASSERT_TRUE(dialog_open());
        click("gide.replace_ok");
        emu_and_ui();
        TEST_ASSERT_FALSE_MESSAGE(dialog_open(), "the second question is dropped");
        TEST_ASSERT_EQUAL_STRING(s_b.c_str(), gide_drive_open_path(0));
        TEST_ASSERT_EQUAL_UINT64(8u * 1024 * 1024, file_text(s_b).size());
        TEST_ASSERT_TRUE_MESSAGE(before == file_text(other), "the file of the second question is kept");
        TEST_ASSERT_NULL(gide_drive_open_path(1));
    }
    TEST_ASSERT_EQUAL_INT(0, s_reports + s_messages);
}

/** @brief Cesta, která se do zásahu nevejde, se ohlásí (Select Image i New Image) a nic se nezařadí. */
static void test_path_too_long(void)
{
    const std::string path = in_dir((std::string(DEVICE_REQUEST_STR_MAX, 'x') + ".img").c_str());
    for (int kind = 1; kind <= 2; kind++) {
        if (kind == 1) press(NULL, "gide.0.select");
        else press("gide.0.new", "gide.0.new_8");
        s_message.clear();
        choose(kind, path.c_str());
        TEST_ASSERT_EQUAL_INT(0, device_request_pending());
        TEST_ASSERT_EQUAL_INT(kind, s_messages);
        HAS(s_message, "The file path is too long:");
        HAS(s_message, path.c_str());
    }
    emu_and_ui();
    TEST_ASSERT_EQUAL_STRING("", g_gide.drive[0].filepath);
    TEST_ASSERT_EQUAL_INT(0, s_reports);
}

/**
 * @brief Zásah Create: bez přepisu soubor nezmění a důvod vrátí bez hlášení, jiná chyba
 *        se ohlásí; relativní cesta je vůči cfg_dir.
 */
static void test_create_request(void)
{
    const std::string before = file_text(s_b);
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str()));
    st_DEVICE_REQ_RESULT r = done(gide_request_create(0, s_b.c_str(), 8, 0));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_EXISTS, r.rc);
    TEST_ASSERT_EQUAL_INT(0, s_reports);
    TEST_ASSERT_TRUE(before == file_text(s_b));
    TEST_ASSERT_EQUAL_STRING(s_a.c_str(), gide_drive_open_path(0));

    r = done(gide_request_create(1, s_a.c_str(), 8, 1)); /* obraz vložený v masteru */
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_IN_USE, r.rc);
    TEST_ASSERT_EQUAL_INT(1, s_reports);
    HAS(s_report, gide_image_result_text(GIDE_IMG_ERR_IN_USE));
    TEST_ASSERT_EQUAL_UINT64(IMG_LEN, file_text(s_a).size());

    g_remove(in_dir("rel.img").c_str());
    r = done(gide_request_create(1, "rel.img", 8, 0));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, r.rc);
    TEST_ASSERT_EQUAL_STRING("rel.img", g_gide.drive[1].filepath);
    TEST_ASSERT_EQUAL_UINT64(8u * 1024 * 1024, file_text(in_dir("rel.img")).size());
}

/** @brief Doba založení největšího obrazu: vypíše ji, mez je hrubá, aby test neshodil pomalý disk. */
static void test_create_time(void)
{
    const std::string p = in_dir("big.img");
    g_remove(p.c_str());
    const gint64 t0 = g_get_monotonic_time();
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, done(gide_request_create(0, p.c_str(), 128, 0)).rc);
    const double ms = (double)(g_get_monotonic_time() - t0) / 1000.0;
    printf("128 MB image created in %.1f ms\n", ms);
    TEST_ASSERT_TRUE_MESSAGE(ms < 10000.0, "creating the image blocks the window for seconds");
    gide_drive_eject(0);
    g_remove(p.c_str());
}

/* ================================================================
 * Zásahy
 * ================================================================ */

/** @brief Neplatné argumenty se nezařadí. */
static void test_invalid_arguments(void)
{
    const std::string longp(5000, 'x');
    TEST_ASSERT_EQUAL_UINT32(0, gide_request_set_base(0xA0)); /* jen MZ-700 */
    TEST_ASSERT_EQUAL_UINT32(0, gide_request_set_base(0x81));
    for (int u = -1; u <= GIDE_UNITS; u += GIDE_UNITS + 1) {
        TEST_ASSERT_EQUAL_UINT32(0, gide_request_insert(u, s_a.c_str()));
        TEST_ASSERT_EQUAL_UINT32(0, gide_request_reopen(u));
        TEST_ASSERT_EQUAL_UINT32(0, gide_request_eject(u));
        TEST_ASSERT_EQUAL_UINT32(0, gide_request_set_readonly(u, 1));
        TEST_ASSERT_EQUAL_UINT32(0, gide_request_create(u, s_a.c_str(), 8, 1));
    }
    TEST_ASSERT_EQUAL_UINT32(0, gide_request_insert(0, ""));
    TEST_ASSERT_EQUAL_UINT32(0, gide_request_insert(0, NULL));
    TEST_ASSERT_EQUAL_UINT32(0, gide_request_insert(0, longp.c_str()));
    TEST_ASSERT_EQUAL_UINT32(0, gide_request_create(0, "", 8, 0));
    TEST_ASSERT_EQUAL_UINT32(0, gide_request_create(0, longp.c_str(), 8, 0));
    TEST_ASSERT_EQUAL_UINT32(0, gide_request_create(0, s_a.c_str(), 16, 1));
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
}

/** @brief Připojení a základna zvolené v menu se uloží do INI, i když stejný stav předtím nastavil snapshot. */
static void test_choice_beats_snapshot_pin(void)
{
    gide_set_connected_runtime(true, 0x30); /* jako načtení snapshotu (snap_gide.c) */
    snapshot_config_pin_ini_value("GIDE", "connected", 0);
    snapshot_config_pin_ini_value("GIDE", "base", 0x80);
    HAS(ini_text(), "connected = 0");
    HAS(ini_text(), "base = 0x80");
    done(gide_request_set_connected(1));
    done(gide_request_set_base(0x30));
    HAS(ini_text(), "connected = 1");
    HAS(ini_text(), "base = 0x30");
}

/**
 * @brief Všechny zásahy skončí DEVICE_REQ_REJECTED_REPLAY a karta, disky, soubory i INI zůstanou.
 *
 * Voláno při běžícím záznamu nebo přehrávání; karta je připojená, HDD0 je vložený.
 */
static void check_all_rejected(void)
{
    const std::string open0 = gide_drive_open_path(0);
    const std::string ini = ini_text(), b = file_text(s_b);
    const std::string fresh = in_dir("fresh.img");
    g_remove(fresh.c_str());
    const uint32_t seq[] = {
        gide_request_set_connected(0), gide_request_set_base(0x30), gide_request_insert(0, s_b.c_str()),
        gide_request_reopen(0), gide_request_eject(0), gide_request_set_readonly(0, 1),
        gide_request_create(0, fresh.c_str(), 8, 0), gide_request_create(0, s_b.c_str(), 8, 1),
    };
    device_request_poll();
    for (size_t i = 0; i < G_N_ELEMENTS(seq); i++) {
        st_DEVICE_REQ_RESULT r;
        TEST_ASSERT_NOT_EQUAL_UINT32(0, seq[i]);
        TEST_ASSERT_TRUE(device_request_take_result(&r));
        TEST_ASSERT_EQUAL_UINT32(seq[i], r.seq);
        TEST_ASSERT_EQUAL_INT_MESSAGE(DEVICE_REQ_REJECTED_REPLAY, r.status, r.name);
    }
    TEST_ASSERT_EQUAL_UINT(1, g_gide.connected);
    TEST_ASSERT_EQUAL_HEX(0x80, g_gide.base);
    TEST_ASSERT_EQUAL_STRING(open0.c_str(), gide_drive_open_path(0));
    TEST_ASSERT_TRUE(ini == ini_text());
    TEST_ASSERT_TRUE(b == file_text(s_b));
    TEST_ASSERT_FALSE(g_file_test(fresh.c_str(), G_FILE_TEST_EXISTS));
}

/** @brief Záznam i přehrávání vstupů zásahy odmítnou; klik v menu jen ohlásí důvod, po konci je disk odpojený. */
static void test_rejected_in_replay(void)
{
    const std::string mzr = in_dir("menu.mzr");
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str()));
    replay_request_record(mzr.c_str(), 0, NULL);
    replay_on_paused();
    TEST_ASSERT_EQUAL_INT(REPLAY_MODE_RECORDING, g_replay_mode);
    check_all_rejected();
    press("gide.0.new", "gide.0.new_8");
    choose(2, s_b.c_str());
    emu_and_ui();
    TEST_ASSERT_FALSE(dialog_open());
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_messages, "the user learns why nothing happened");
    for (int f = 0; f < 5; f++) {
        g_gdg.total_elapsed.screens++;
        replay_on_frame_boundary();
    }
    replay_request_stop();
    replay_on_paused();

    replay_request_play(mzr.c_str(), true);
    replay_on_paused();
    TEST_ASSERT_EQUAL_INT(REPLAY_MODE_PLAYING, g_replay_mode);
    TEST_ASSERT_TRUE(g_gide.drive[0].temp);
    check_all_rejected();
    replay_request_stop();
    replay_on_paused();
    HAS(open_menu(NULL), "Master: a.img (read-only: after input replay)");
    (void)replay_media_set_protect(false);
}


/**
 * @brief Spustí testy nad dočasným adresářem.
 * @param argc Počet argumentů.
 * @param argv Argumenty.
 * @return 0 = vše prošlo.
 */
int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_dir = mztest_tmpdir_make("ui_gide_menu_XXXXXX");
    UNITY_BEGIN();
    RUN_TEST(test_connected);
    RUN_TEST(test_base_addresses);
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    RUN_TEST(test_state_window);
#endif
    RUN_TEST(test_empty_drive);
    RUN_TEST(test_select_readonly_eject);
    RUN_TEST(test_detached);
    RUN_TEST(test_disconnected_card);
    RUN_TEST(test_readonly_reason);
    RUN_TEST(test_replay_protection);
    RUN_TEST(test_temporary_image);
    RUN_TEST(test_long_name);
    RUN_TEST(test_missing_image);
    RUN_TEST(test_missing_image_eject);
    RUN_TEST(test_select_bad_image);
    RUN_TEST(test_new_image);
    RUN_TEST(test_new_image_replace);
    RUN_TEST(test_second_replace_ignored);
    RUN_TEST(test_path_too_long);
    RUN_TEST(test_create_request);
    RUN_TEST(test_create_time);
    RUN_TEST(test_invalid_arguments);
    RUN_TEST(test_choice_beats_snapshot_pin);
    RUN_TEST(test_rejected_in_replay);
    int result = UNITY_END();
    mztest_tmpdir_finish(result);
    mztest_teardown();
    return result;
}
