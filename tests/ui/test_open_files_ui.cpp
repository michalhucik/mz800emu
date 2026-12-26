/**
 * @file test_open_files_ui.cpp
 * @brief Otevření souborů v GUI (ui-imgui/open_files_ui.h): zásahy podle druhu, čekání na dialogy, zprávy.
 *
 * Skutečné ImGui bez okna a skutečná fronta zásahů (device_request.c); zásahy
 * se jen vyzvedávají, neprovádějí. Okno kazety, dialogy médií a okno zpráv
 * jsou náhrady níže.
 */

#include <string>
#include <vector>
#include <string.h>
#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/cmt/cmt_window.h"
#include "ui-imgui/cmt/imgui_cmt.h"
#include "ui-imgui/devices/media_exit_dialog.h"
#include "ui-imgui/devices/media_unsaved_dialog.h"
#include "ui-imgui/message/message_window.h"
#include "ui-imgui/open_files_ui.h"

extern "C" {
#include "unity.h"
#include "mztest_tmpdir.h"
#include "app/open_files.h"
#include "device_request.h"
#include "hw-generic/fdc/fdc.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/qdisk/qdisk_request.h"
}

/* ---- náhrady ---- */

static std::vector<std::string> s_dropped;     /**< puštěné soubory, které okno kazety nevyužilo */
static std::vector<std::string> s_system;      /**< soubory od systému bez okna (ikona programu, dvojklik) */
static std::vector<std::string> s_tape;        /**< soubory předané pásce */
static int s_tape_calls = 0;                   /**< počet předání pásce */
static bool s_tape_busy = false;               /**< automat pásky akci nepřijme */
static bool s_flow = false;                    /**< běží dotaz pásky */
static bool s_unsaved = false;                 /**< čeká dialog neuložených změn média */
static bool s_quitting = false;                /**< emulátor se ukončuje */
static en_IMGUI_CMT_TAPE_ACTION s_action = IMGUI_CMT_TAPE_ACTION_NONE; /**< poslední akce se souborem */
static std::string s_message;                  /**< poslední zpráva */

bool imgui_cmt_window_os_drop_take_unclaimed(std::vector<std::string> *files)
{
    files->clear();
    files->swap(s_dropped);
    return !files->empty();
}
bool imgui_cmt_window_os_drop_take_system(std::vector<std::string> *files)
{
    files->clear();
    files->swap(s_system);
    return !files->empty();
}
bool imgui_cmt_tape_open_paths(const char *const *paths, int count)
{
    s_tape_calls++;
    if (s_tape_busy) return false;
    for (int i = 0; i < count; i++) s_tape.push_back(paths[i]);
    return true;
}
bool imgui_cmt_tape_open_file_action(en_IMGUI_CMT_TAPE_ACTION action, const char *path)
{
    (void)path;
    s_action = action;
    return true;
}
bool imgui_cmt_tape_flow_active(void) { return s_flow; }
bool imgui_media_unsaved_dialog_pending(void) { return s_unsaved; }
bool imgui_media_exit_active(void) { return s_quitting; }
extern "C" void imgui_message_create(ui_message_type_t type, const char *message)
{
    TEST_ASSERT_EQUAL_INT(MESSAGE_TYPE_ERROR, type);
    s_message = message;
}

/* open_files_listen() test nevolá; náhrada jen brání přilinkování skutečné sdlapp vedle stubů */
extern "C" guint sdlapp_add_timer(SdlApp *app, guint interval_ms, SdlAppTimerCb cb, gpointer user_data)
{
    (void)app; (void)interval_ms; (void)cb; (void)user_data;
    return 0;
}

/* ---- pomocné ---- */

static const char *s_dir = NULL; /**< dočasný adresář s prázdnými soubory */

/** @brief Vytvoří prázdný soubor. @param name Jméno. @return Cesta. */
static std::string file(const char *name)
{
    char *p = g_build_filename(s_dir, name, NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(p, "", 0, NULL));
    std::string out = p;
    g_free(p);
    return out;
}

/** @brief Zařadí soubory. @param f Cesty. @param run true = jako z příkazové řádky. */
static void push(const std::vector<std::string> &f, bool run)
{
    std::vector<const char *> p;
    for (const std::string &s : f) p.push_back(s.c_str());
    open_files_push(p.data(), (int)p.size(), run);
}

/** @brief Jeden snímek. @param popup true = s otevřeným dialogem. */
static void frame(bool popup = false)
{
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    if (popup) {
        if (!ImGui::IsPopupOpen("dlg")) ImGui::OpenPopup("dlg");
        if (ImGui::BeginPopupModal("dlg")) ImGui::EndPopup();
    }
    imgui_open_files();
    ImGui::EndFrame();
}

/** @brief Vyzvedne čekající zásah a ověří jméno. @param name Jméno. @return Argumenty. */
static st_DEVICE_REQ_ARGS take(const char *name)
{
    st_DEVICE_REQ_ARGS a;
    const char *n = NULL;
    TEST_ASSERT_TRUE_MESSAGE(device_request_test_take_pending(&n, &a), name);
    TEST_ASSERT_EQUAL_STRING(name, n);
    return a;
}

/** @brief Nečeká žádný zásah? */
static bool nothing(void) { return !device_request_test_take_pending(NULL, NULL); }

void setUp(void)
{
    device_request_clear();
    open_files_exit();
    s_dropped.clear();
    s_system.clear();
    s_tape.clear();
    s_tape_calls = 0;
    s_tape_busy = s_flow = s_unsaved = s_quitting = false;
    s_action = IMGUI_CMT_TAPE_ACTION_NONE;
    s_message.clear();
    g_fdc[FDC0].connected = FDC_CONNECTED;
    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_IMAGE;
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(800.0f, 600.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
}
void tearDown(void)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ImGui::DestroyContext();
    device_request_clear();
}

/* ---- testy ---- */

/** @brief Dvě diskety: mechaniky 0 a 1, druhá až po provedení prvního zásahu. */
static void test_floppies_one_by_one(void)
{
    const std::string a = file("a.dsk"), b = file("b.dsk");
    push({a, b}, true);
    frame();
    frame();
    st_DEVICE_REQ_ARGS r = take("fdc_mount");
    TEST_ASSERT_EQUAL_INT(0, r.i[1]);
    TEST_ASSERT_EQUAL_STRING(a.c_str(), r.str);
    TEST_ASSERT_TRUE_MESSAGE(nothing(), "the second disk waits for the first request");
    frame();
    r = take("fdc_mount");
    TEST_ASSERT_EQUAL_INT(1, r.i[1]);
    TEST_ASSERT_EQUAL_STRING(b.c_str(), r.str);
    frame();
    TEST_ASSERT_TRUE(nothing());
    TEST_ASSERT_EQUAL_STRING("", s_message.c_str());
}

/** @brief Odpojený řadič, pátá disketa, neznámá přípona a chybějící soubor = zpráva se jménem souboru. */
static void test_errors(void)
{
    g_fdc[FDC0].connected = FDC_DISCONNECTED;
    push({file("a.dsk")}, true);
    frame();
    TEST_ASSERT_TRUE(nothing());
    TEST_ASSERT_NOT_NULL(strstr(s_message.c_str(), "not connected"));

    g_fdc[FDC0].connected = FDC_CONNECTED;
    const std::string d = file("a.dsk");
    push({d, d, d, d, d}, true);
    for (int i = 0; i < 4; i++) { frame(); take("fdc_mount"); }
    s_message.clear();
    frame();
    TEST_ASSERT_TRUE(nothing());
    TEST_ASSERT_NOT_NULL(strstr(s_message.c_str(), "4 floppy drives"));

    push({file("readme.txt")}, true);
    frame();
    TEST_ASSERT_NOT_NULL(strstr(s_message.c_str(), "readme.txt"));

    push({std::string(s_dir) + "/missing.dsk"}, true);
    frame();
    TEST_ASSERT_TRUE(nothing());
    TEST_ASSERT_NOT_NULL(strstr(s_message.c_str(), "File not found"));
}

/** @brief Quick Disk: virtuální mechanika se nejdřív přepne; odmítnuté přepnutí disk nevloží; Unicard se nebere. */
static void test_quick_disk(void)
{
    const std::string q = file("q.mzq");
    push({q}, true);
    frame();
    TEST_ASSERT_EQUAL_STRING(q.c_str(), take("qdisk_mount").str);

    g_qdisk.type = QDISK_TYPE_VIRTUAL;
    push({q}, true);
    frame();
    st_DEVICE_REQ_ARGS a;
    TEST_ASSERT_TRUE(device_request_test_take_pending(NULL, &a));
    TEST_ASSERT_EQUAL_INT(QDISK_REQ_MZ1F11, a.i[0]);
    g_qdisk.type = QDISK_TYPE_IMAGE; /* zásah proběhl */
    frame();
    take("qdisk_mount");

    g_qdisk.connected = QDISK_DISCONNECTED;
    push({q}, true);
    frame();
    TEST_ASSERT_TRUE(device_request_test_take_pending(NULL, NULL));
    for (int i = 0; i < 3; i++) frame();
    TEST_ASSERT_TRUE_MESSAGE(nothing(), "a refused switch is not repeated and nothing is inserted");
    TEST_ASSERT_FALSE(open_files_pending());

    g_qdisk.connected = QDISK_CONNECTED;
    g_qdisk.type = QDISK_TYPE_UNICARD;
    push({q}, true);
    frame();
    TEST_ASSERT_TRUE(nothing());
    TEST_ASSERT_NOT_NULL(strstr(s_message.c_str(), "Unicard"));
}

/** @brief MZF: z příkazové řádky se spustí, puštěný na okno je páska; snapshot a záznam jdou přes dotaz pásky. */
static void test_programs_and_tapes(void)
{
    const std::string m = file("p.mzf"), t = file("t.tmz");
    push({m}, true);
    frame();
    TEST_ASSERT_EQUAL_STRING(m.c_str(), take("run_mzf").str);

    s_dropped = {m};
    s_tape_busy = true;
    frame();
    TEST_ASSERT_TRUE(nothing());
    TEST_ASSERT_TRUE_MESSAGE(open_files_pending(), "a busy tape keeps the step");
    s_tape_busy = false;
    frame();
    TEST_ASSERT_EQUAL_INT(2, s_tape_calls);
    TEST_ASSERT_EQUAL_size_t(1, s_tape.size());
    TEST_ASSERT_FALSE(open_files_pending());

    /* soubor od systému bez okna (macOS: ikona programu, dvojklik) se chová jako z příkazové řádky */
    s_tape.clear();
    s_system = {m};
    frame();
    TEST_ASSERT_EQUAL_STRING_MESSAGE(m.c_str(), take("run_mzf").str, "a program opened from the system runs");
    TEST_ASSERT_TRUE(s_tape.empty());
    s_system = {t, m};
    frame();
    TEST_ASSERT_TRUE(nothing());
    TEST_ASSERT_EQUAL_size_t_MESSAGE(2, s_tape.size(), "a program with a tape file makes a tape");
    s_system = {file("a.dsk")};
    s_dropped = {t};
    s_tape.clear();
    frame();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(1, s_tape.size(), "a dropped file and a file from the system in one frame");
    frame();
    TEST_ASSERT_FALSE_MESSAGE(nothing(), "the disk from the system is inserted too");

    s_tape.clear();
    push({t, m}, true);
    frame();
    TEST_ASSERT_EQUAL_size_t(2, s_tape.size());

    push({file("s.mzs"), file("r.mzr")}, true);
    frame();
    TEST_ASSERT_EQUAL_INT(IMGUI_CMT_TAPE_ACTION_SNAPSHOT_LOAD_FILE, s_action);
    frame();
    TEST_ASSERT_EQUAL_INT(IMGUI_CMT_TAPE_ACTION_REPLAY_PLAY_FILE, s_action);
}

/** @brief Otevřený dialog, dotaz pásky, neuložené změny i ukončování krok pozdrží. */
static void test_waits(void)
{
    frame(true);
    push({file("a.dsk")}, true);
    frame(true);
    TEST_ASSERT_TRUE_MESSAGE(nothing(), "an open dialog holds the step");
    s_flow = true;
    for (int i = 0; i < 3; i++) frame(); /* dialog se přestal kreslit */
    TEST_ASSERT_TRUE_MESSAGE(nothing(), "a tape question holds the step");
    s_flow = false;
    s_unsaved = true;
    frame();
    TEST_ASSERT_TRUE_MESSAGE(nothing(), "the unsaved changes dialog holds the step");
    s_unsaved = false;
    s_quitting = true;
    frame();
    TEST_ASSERT_TRUE_MESSAGE(nothing(), "nothing opens while quitting");
}


int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    s_dir = mztest_tmpdir_make("open-files-XXXXXX");
    UNITY_BEGIN();
    RUN_TEST(test_floppies_one_by_one);
    RUN_TEST(test_errors);
    RUN_TEST(test_quick_disk);
    RUN_TEST(test_programs_and_tapes);
    RUN_TEST(test_waits);
    return mztest_tmpdir_finish(UNITY_END());
}
