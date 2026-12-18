/**
 * @file test_media_unsaved_dialog.cpp
 * @brief Dialog zásahu odmítnutého kvůli neuložitelným změnám média (media-unsaved M1, U2).
 *
 * Skutečné ImGui bez okna SDL a bez rendereru (jako testy uikit), skutečná
 * fronta zásahů (device_request.c) a skutečný dialog
 * (src/ui-imgui/devices/media_unsaved_dialog.cpp) vyzvednutý cestou
 * imgui_device_request_results() (src/ui-imgui/devices/device_request_ui.cpp).
 * Zásah je testovací funkce, která zapíše selhání uložení
 * (media_unsaved_note()) a odmítne se (device_request_refuse_unsaved()), dokud
 * neběží s výslovným zahozením.
 *
 * - odmítnutí otevře dialog s textem tlačítka podle zásahu (Eject, Replace,
 *   Disconnect, Change without saving);
 * - Cancel (i Esc a Enter s výchozím fokusem) zavře dialog a nic nezařadí;
 * - "... without saving" zařadí týž zásah znovu se seznamem `discard`
 *   (médium z dialogu); zásah pak běží v režimu media_unsaved_discarding()
 *   a projde;
 * - výchozí fokus navigace je na Cancel;
 * - novější odmítnutí nahradí nevyřízené;
 * - záznam odmítnutí nese generaci média; když se médium mezi dialogem
 *   a potvrzením vymění (nová generace), zásah se neprovede
 *   (DEVICE_REQ_REJECTED_MEDIA_CHANGED) a imgui_device_request_results()
 *   to ohlásí jednou zprávou s varováním.
 */

#include <stdio.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"

extern "C" {
#include "unity.h"
#include "device_request.h"
#include "media_unsaved.h"
}

#include "ui-imgui/devices/device_request_ui.h"
#include "ui-imgui/devices/media_unsaved_dialog.h"
#include "ui-imgui/message/message_window.h"

/* ================================================================
 * Stuby obsluh výsledků, které device_request_ui.cpp volá (test je nelinkuje)
 * ================================================================ */

extern "C" bool imgui_unicard_device_request_result(const st_DEVICE_REQ_RESULT *res) { (void)res; return false; }
extern "C" bool imgui_cmt_device_request_result(const st_DEVICE_REQ_RESULT *res) { (void)res; return false; }
extern "C" void imgui_cmt_device_request_capture(const st_DEVICE_REQ_RESULT *res) { (void)res; }
/** @brief Počet zpráv do okna zpráv (stub imgui_message_create()). */
static int s_messages = 0;
/** @brief Druh poslední zprávy (stub imgui_message_create()). */
static ui_message_type_t s_last_type;
/** @brief Text poslední zprávy (stub imgui_message_create()). */
static char s_last_text[512];
/**
 * @brief Stub okna zpráv: počítá zprávy a pamatuje si poslední (dialog nesmí přidat další okno).
 * @param type Druh zprávy.
 * @param message Text zprávy (zkopíruje se, oříznutý na velikost s_last_text).
 */
extern "C" void imgui_message_create(ui_message_type_t type, const char *message)
{
    s_messages++;
    s_last_type = type;
    snprintf(s_last_text, sizeof(s_last_text), "%s", message ? message : "");
}

/* ================================================================
 * Testovací zásah
 * ================================================================ */

/** @brief Počet provedení testovacího zásahu. */
static int s_calls = 0;
/** @brief Počet provedení se souhlasem přepsat soubor. */
static int s_overwrite_calls = 0;
/** @brief Hlásí zásah soubor změněný jiným programem? */
static bool s_changed = false;
/** @brief Počet provedení s výslovným zahozením. */
static int s_discard_calls = 0;

/**
 * @brief Testovací zásah: bez zahození se odmítne kvůli neuložitelným změnám (akce i[0]).
 * @param a Argumenty (i[0] = en_MEDIA_UNSAVED_ACTION).
 * @return 0 = provedeno (se zahozením), -1 = odmítnuto.
 */
static int test_request_fn(const st_DEVICE_REQ_ARGS *a)
{
    s_calls++;
    if (media_unsaved_allow_any(&a->discard)) {
        TEST_ASSERT_TRUE_MESSAGE(media_unsaved_discarding(), "the discard request runs in discard mode");
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(1u << 1, a->discard.mask[MEDIA_UNSAVED_KIND_FDD], "only FDD 1 may be discarded");
        s_discard_calls++;
        return 0;
    }
    TEST_ASSERT_FALSE(media_unsaved_discarding());
    if (media_unsaved_overwrite_allowed(MEDIA_UNSAVED_KIND_FDD, 1)) {
        TEST_ASSERT_FALSE_MESSAGE(media_unsaved_overwrite_allowed(MEDIA_UNSAVED_KIND_FDD, 0), "only FDD 1 may be overwritten");
        s_overwrite_calls++;
        return 0;
    }
    media_unsaved_note(MEDIA_UNSAVED_KIND_FDD, 1, "C:/images/disk.dsk", "can't write the file: %s", "Permission denied");
    if (s_changed) media_unsaved_note_file_changed();
    device_request_refuse_unsaved((en_MEDIA_UNSAVED_ACTION)a->i[0]);
    return -1;
}

/** @brief Zařadí testovací zásah s akcí @p action a provede ho (jako emu vlákno). */
static void submit_refused(en_MEDIA_UNSAVED_ACTION action)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = (int)action;
    TEST_ASSERT_NOT_EQUAL_UINT32(0, device_request_submit("test_media_unsaved", test_request_fn, &a));
    device_request_poll();
}

/* ================================================================
 * ImGui bez okna
 * ================================================================ */

/** @brief Kontext ImGui s písmy aplikace (jako testy uikit). */
static ImGuiContext *ctx_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(1600.0f, 1000.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    (void)ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/** @brief Zruší kontext ImGui (textury bez rendereru, písma). */
static void ctx_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief Jeden snímek jako main_window.cpp: výsledky zásahů, pak dialog. */
static void frame(void)
{
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    imgui_device_request_results();
    imgui_media_unsaved_dialog();
    ImGui::EndFrame();
}

/** @brief Je dialog otevřený? (okno popupu s ID nezávislým na překladu, mezi snímky) */
static bool dialog_open(void)
{
    ImGuiContext &g = *ImGui::GetCurrentContext();
    for (int n = 0; n < g.OpenPopupStack.Size; n++) {
        const ImGuiWindow *w = g.OpenPopupStack[n].Window;
        if (w && w->Name && strstr(w->Name, "###media_unsaved")) return true;
    }
    return false;
}

/** @brief Kontext pro test (vytvoří setUp, zruší tearDown). */
static ImGuiContext *s_ctx = NULL;

/** @brief Před testem: prázdná fronta, nový kontext ImGui. */
void setUp(void)
{
    device_request_clear();
    st_DEVICE_REQ_UNSAVED u;
    while (device_request_take_unsaved(&u)) { }
    s_calls = s_discard_calls = s_overwrite_calls = s_messages = 0;
    s_changed = false;
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    s_ctx = ctx_create();
}

/** @brief Po testu: dialog zavřený, kontext zrušený. */
void tearDown(void)
{
    if (imgui_media_unsaved_dialog_pending()) {
        imgui_media_unsaved_dialog_test_pick(false);
        frame();
    }
    if (s_ctx) ctx_destroy(s_ctx);
    s_ctx = NULL;
    device_request_clear();
}

/* ================================================================
 * Testy
 * ================================================================ */

/** @brief Odmítnutí otevře dialog s tlačítkem podle zásahu; Cancel nic nezařadí. */
void test_refusal_opens_dialog_cancel(void)
{
    submit_refused(MEDIA_UNSAVED_ACTION_EJECT);
    TEST_ASSERT_EQUAL_INT(1, s_calls);
    frame();
    frame();
    TEST_ASSERT_TRUE_MESSAGE(dialog_open(), "the dialog is open");
    TEST_ASSERT_NOT_NULL(strstr(imgui_media_unsaved_dialog_discard_label(), "Eject without saving"));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_messages, "no extra message window");
    imgui_media_unsaved_dialog_test_pick(false);
    frame();
    frame();
    TEST_ASSERT_FALSE(dialog_open());
    TEST_ASSERT_FALSE(imgui_media_unsaved_dialog_pending());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, device_request_pending(), "Cancel queues nothing");
}

/** @brief "... without saving" zařadí týž zásah s výslovným zahozením. */
void test_discard_resubmits(void)
{
    submit_refused(MEDIA_UNSAVED_ACTION_REPLACE);
    frame();
    frame();
    TEST_ASSERT_TRUE(dialog_open());
    TEST_ASSERT_NOT_NULL(strstr(imgui_media_unsaved_dialog_discard_label(), "Replace without saving"));
    imgui_media_unsaved_dialog_test_pick(true);
    frame();
    TEST_ASSERT_FALSE(imgui_media_unsaved_dialog_pending());
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, device_request_pending(), "the request is queued again");
    /* zásah je ve frontě s výslovným zahozením; provede ho poll */
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(2, s_calls);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_discard_calls, "the request ran with discard");
    TEST_ASSERT_FALSE_MESSAGE(media_unsaved_discarding(), "discard mode ends with the request");
    st_DEVICE_REQ_UNSAVED u;
    TEST_ASSERT_FALSE_MESSAGE(device_request_take_unsaved(&u), "no new refusal");
    frame();
    TEST_ASSERT_FALSE(dialog_open());
}

/** @brief Soubor změněný jiným programem: "Overwrite the file" zásah zopakuje se souhlasem, Enter zůstává Cancel. */
void test_overwrite_resubmits(void)
{
    s_changed = true;
    submit_refused(MEDIA_UNSAVED_ACTION_EJECT);
    frame();
    frame();
    frame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    frame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
    frame();
    TEST_ASSERT_FALSE(dialog_open());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, device_request_pending(), "Enter does not overwrite");

    submit_refused(MEDIA_UNSAVED_ACTION_EJECT);
    frame();
    frame();
    TEST_ASSERT_TRUE(dialog_open());
    imgui_media_unsaved_dialog_test_pick_overwrite();
    frame();
    TEST_ASSERT_EQUAL_INT(1, device_request_pending());
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(1, s_overwrite_calls);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_discard_calls, "nothing is discarded");
    TEST_ASSERT_FALSE(media_unsaved_overwrite_allowed(MEDIA_UNSAVED_KIND_FDD, 1));
}

/** @brief Jiná chyba uložení přepsání nenabízí. */
void test_no_overwrite_for_other_errors(void)
{
    submit_refused(MEDIA_UNSAVED_ACTION_EJECT);
    frame();
    frame();
    imgui_media_unsaved_dialog_test_pick_overwrite();
    frame();
    TEST_ASSERT_TRUE(dialog_open());
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
}

/** @brief Texty tlačítka pro odpojení a změnu nastavení. */
void test_labels_disconnect_change(void)
{
    submit_refused(MEDIA_UNSAVED_ACTION_DISCONNECT);
    frame();
    frame();
    TEST_ASSERT_NOT_NULL(strstr(imgui_media_unsaved_dialog_discard_label(), "Disconnect without saving"));
    imgui_media_unsaved_dialog_test_pick(false);
    frame();
    frame();
    submit_refused(MEDIA_UNSAVED_ACTION_CHANGE);
    frame();
    frame();
    TEST_ASSERT_NOT_NULL(strstr(imgui_media_unsaved_dialog_discard_label(), "Change without saving"));
}

/** @brief Esc zavře dialog jako Cancel (nic se nezařadí). */
void test_escape_cancels(void)
{
    submit_refused(MEDIA_UNSAVED_ACTION_EJECT);
    frame();
    frame();
    TEST_ASSERT_TRUE(dialog_open());
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    frame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    frame();
    TEST_ASSERT_FALSE(dialog_open());
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
}

/** @brief Enter s výchozím fokusem (Cancel) zahození nespustí. */
void test_enter_is_cancel(void)
{
    submit_refused(MEDIA_UNSAVED_ACTION_EJECT);
    frame();
    frame();
    frame();
    TEST_ASSERT_TRUE(dialog_open());
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    frame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, false);
    frame();
    TEST_ASSERT_FALSE(dialog_open());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, device_request_pending(), "Enter does not discard");
}

/** @brief Záznam odmítnutí nese médium, soubor a důvod z media_unsaved_note(). */
void test_refusal_record(void)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = MEDIA_UNSAVED_ACTION_EJECT;
    device_request_submit("test_media_unsaved", test_request_fn, &a);
    device_request_poll();
    st_DEVICE_REQ_RESULT res;
    while (device_request_take_result(&res)) { }
    st_DEVICE_REQ_UNSAVED u;
    TEST_ASSERT_TRUE(device_request_take_unsaved(&u));
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_ACTION_EJECT, u.action);
    TEST_ASSERT_TRUE(u.error.valid);
    TEST_ASSERT_EQUAL_INT(MEDIA_UNSAVED_KIND_FDD, u.error.kind);
    TEST_ASSERT_EQUAL_INT(1, u.error.index);
    TEST_ASSERT_EQUAL_STRING("C:/images/disk.dsk", u.error.path);
    TEST_ASSERT_EQUAL_STRING("can't write the file: Permission denied", u.error.reason);
    TEST_ASSERT_FALSE_MESSAGE(media_unsaved_allow_any(&u.args.discard), "the refused request had no discard");
    TEST_ASSERT_TRUE(u.fn == test_request_fn);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 1), u.generation,
                                     "the record carries the generation of the medium");
}

/**
 * @brief Médium vyměněné mezi dialogem a potvrzením: zásah se neprovede, GUI to ohlásí.
 *
 * Výměnu zastupuje media_unsaved_generation_bump() (jako vložení jiného
 * obrazu přes MCP). Očekávání: "Eject without saving" zásah zařadí, emu
 * vlákno ho neprovede (funkce zásahu neběží), výsledek nese
 * DEVICE_REQ_REJECTED_MEDIA_CHANGED a GUI ukáže jednu zprávu s varováním;
 * nový dialog se neotevře.
 */
void test_medium_changed_after_dialog(void)
{
    submit_refused(MEDIA_UNSAVED_ACTION_EJECT);
    frame();
    frame();
    TEST_ASSERT_TRUE(dialog_open());
    media_unsaved_generation_bump(MEDIA_UNSAVED_KIND_FDD, 1);
    imgui_media_unsaved_dialog_test_pick(true);
    frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, device_request_pending(), "the request is queued again");
    device_request_poll();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_calls, "the request function does not run");
    TEST_ASSERT_EQUAL_INT(0, s_discard_calls);
    TEST_ASSERT_FALSE_MESSAGE(media_unsaved_discarding(), "no discard mode is left behind");
    frame();
    frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_messages, "one message about the changed medium");
    TEST_ASSERT_EQUAL_INT(MESSAGE_TYPE_WARNING, s_last_type);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_last_text, "medium was changed"), "the message names the cause");
    TEST_ASSERT_FALSE_MESSAGE(dialog_open(), "no new dialog");
    TEST_ASSERT_FALSE(imgui_media_unsaved_dialog_pending());
}

/** @brief Zásah zařazený obvyklou cestou nemá zahození, ani když ho argumenty omylem nesou. */
void test_submit_clears_discard(void)
{
    st_DEVICE_REQ_ARGS a;
    device_request_args_set_str(&a, NULL);
    a.i[0] = MEDIA_UNSAVED_ACTION_EJECT;
    media_unsaved_allow_add(&a.discard, MEDIA_UNSAVED_KIND_FDD, 1, media_unsaved_generation(MEDIA_UNSAVED_KIND_FDD, 1));
    device_request_submit("test_media_unsaved", test_request_fn, &a);
    device_request_poll();
    TEST_ASSERT_EQUAL_INT(0, s_discard_calls);
}

/** @brief Vstup testu: spustí testy Unity. @return Počet selhaných testů. */
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_refusal_opens_dialog_cancel);
    RUN_TEST(test_discard_resubmits);
    RUN_TEST(test_overwrite_resubmits);
    RUN_TEST(test_no_overwrite_for_other_errors);
    RUN_TEST(test_labels_disconnect_change);
    RUN_TEST(test_escape_cancels);
    RUN_TEST(test_enter_is_cancel);
    RUN_TEST(test_refusal_record);
    RUN_TEST(test_submit_clears_discard);
    RUN_TEST(test_medium_changed_after_dialog);
    return UNITY_END();
}
