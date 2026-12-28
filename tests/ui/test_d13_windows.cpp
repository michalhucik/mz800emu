/**
 * @file   test_d13_windows.cpp
 * @brief  Testy oprav oken dávky 13 (krok 13-0) bez okna systému: About, DSK Tools a modály okna Virtual CMT.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení. Myš
 * a klávesy se vkládají do fronty událostí ImGui. Okna jsou skutečná
 * (about_window.cpp, dsk_create_window.cpp); chyby ImGui (nespárované
 * Begin / End, PushStyleVar / PopStyleVar) test zaznamenává místo assertu
 * (ui_test_imgui_errors.h).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include <glib.h>
#include <glib/gstdio.h>
#include <libintl.h>    /* setlocale = libintl_setlocale, stejně jako i18n_init() */
#include <locale.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
#include "build_revision/build_revision.h"
#include "hw-generic/cmt/cmt.h"
#include "hw-generic/cmt/cmt_tmz.h"
#include "libs/mztape/mztape.h"
#include "snapshot/snapshot_request.h"
#include "device_request.h"
#include "replay.h"
}

#include "baseui/baseui_filechooser.h"
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/cmt/ImGuiCmt.hpp"
#include "ui-imgui/cmt/cmt_view.h"
#include "ui-imgui/cmt/cmt_window.h"
#include "ui-imgui/cmt/cmt_check_window.h"
#include "ui-imgui/cmt/cmt_tokens.h"
#include "ui-imgui/cmt/imgui_cmt.h"
#include "ui-imgui/bootstrap/images.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/dsk/dsk_create_window.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui_test_imgui_errors.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/* okno About: imgui_ShowAboutWindow(), about_window_copyright() (about_window.h) */
#include "ui-imgui/about_window.h"
extern "C" {
#include "emulator/cfgmain.h"
}

/* ================================================================
 * Stuby
 * ================================================================ */

/** @brief Náhradní bitmapa fotky stroje (rozměry skutečné mz800-photo: 422 x 232 px, textura jen číslo). */
static ui_glimage_t s_fake_photo = {NULL, 1u, 422, 232};
/** @brief true = okno About dostane náhradní fotku; false = bitmapa chybí (stav V266). */
static bool s_use_photo = false;

/** @brief Bitmapy oken: bez s_use_photo žádné (okno About tak kreslí stav "chybějící fotka", V266). */
extern "C" ui_glimage_t *imgui_images_get_image_by_name(const char *name)
{
    (void)name;
    return s_use_photo ? &s_fake_photo : NULL;
}

/** @brief Původ zdrojů buildu (okno About): neznámý, řádek Source se nekreslí. */
extern "C" en_BUILD_REVISION_ORIGIN build_revision_get_repo_origin(void) { return BUILD_REVISION_ORIGIN_UNKNOWN; }
/** @brief Větev buildu (okno About). */
extern "C" const char *build_revision_get_branch(void) { return "test"; }
/** @brief Odpojená hlava (okno About). */
extern "C" int build_revision_is_detached(void) { return 0; }
/** @brief Neuložené změny (okno About). */
extern "C" int build_revision_is_dirty(void) { return 0; }

/* --- UI funkce jiných modulů, které zdroje okna kazety volají (test je nelinkuje) --- */

extern "C" void snapshot_ui_request_load_now(void) {}
extern "C" void snapshot_ui_request_quickload_now(void) {}
extern "C" void snapshot_ui_load_cancelled(void) {}
extern "C" void imgui_replay_open_play_dialog_now(void) {}
extern "C" void imgui_replay_start_play(const char *path) { (void)path; }
extern "C" void imgui_replay_stop_play(void) {}
extern "C" void snapshot_ui_submit(en_SNAPSHOT_REQ_KIND kind, const char *path, const char *description)
{
    (void)kind;
    (void)path;
    (void)description;
}
extern "C" bool imgui_unicard_device_request_result(const st_DEVICE_REQ_RESULT *res)
{
    (void)res;
    return false;
}
/** @brief Monospace písmo aplikace (okno kazety ho bere pro počítadlo); test má jen výchozí písmo. */
ImFont *myimgui_get_monospace_font(void) { return NULL; }

/* --- napodobené souborové dialogy (MZF Size Warning > Save As) --- */

/** @brief Kolikrát okno otevřelo ukládací dialog (typ SAVE: ImGuiFileDialogFlags_ConfirmOverwrite) a dialog bez dotazu (typ RW). */
static int s_fch_save_calls = 0, s_fch_rw_calls = 0;
/** @brief Poslední napodobený dialog (platí, dokud ho zpětné volání nezruší baseui_filechooser_destroy()). */
static baseui_fchooser_t s_fch;

/**
 * @brief Založí napodobený dialog daného typu.
 * @param type Typ dialogu. @param cb Zpětné volání. @param user_data Data volajícího.
 * @return Ukazatel na s_fch.
 */
static baseui_fchooser_t *dw_fch_new(baseui_fchooser_type_t type, BaseuiFchooserCb cb, gpointer user_data)
{
    memset(&s_fch, 0, sizeof(s_fch));
    s_fch.state = BASEUI_FCHOOSER_STATE_OPENED;
    s_fch.type = type;
    s_fch.cb = cb;
    s_fch.user_data = user_data;
    return &s_fch;
}

/** @brief Ukládací dialog (s dotazem na přepsání existujícího souboru). */
extern "C" baseui_fchooser_t *baseui_filechooser_save_file(baseui_fchooser_category_t category, const char *title, const char *filter,
                                                           const char *path, const char *fileName, const char *filePathName,
                                                           BaseuiFchooserCb cb, gpointer user_data)
{
    (void)category;
    (void)title;
    (void)filter;
    (void)path;
    (void)fileName;
    (void)filePathName;
    s_fch_save_calls++;
    return dw_fch_new(BASEUI_FCHOOSER_TYPE_SAVE_FILE, cb, user_data);
}

/** @brief Dialog pro čtení a zápis (existující soubor bez dotazu na přepsání). */
extern "C" baseui_fchooser_t *baseui_filechooser_open_rw_file(baseui_fchooser_category_t category, const char *title, const char *filter,
                                                              const char *path, const char *fileName, const char *filePathName,
                                                              BaseuiFchooserCb cb, gpointer user_data)
{
    (void)category;
    (void)title;
    (void)filter;
    (void)path;
    (void)fileName;
    (void)filePathName;
    s_fch_rw_calls++;
    return dw_fch_new(BASEUI_FCHOOSER_TYPE_RW_FILE, cb, user_data);
}

/** @brief Přípona souboru včetně tečky (jako baseui_filechooser.c: poslední tečka v cestě). */
extern "C" const char *baseui_filechooser_get_extension_ptr(const char *filepath)
{
    return filepath ? strrchr(filepath, '.') : NULL;
}

/** @brief Zruší napodobený dialog (vybranou cestu uvolní jako skutečný dialog). */
extern "C" void baseui_filechooser_destroy(baseui_fchooser_t *fch)
{
    if (!fch) return;
    g_free(fch->selected_filePathName);
    fch->selected_filePathName = NULL;
    fch->state = BASEUI_FCHOOSER_STATE_CREATED;
}

/**
 * @brief Uživatel v napodobeném dialogu potvrdil cestu: zavolá zpětné volání okna.
 * @param path Vybraná cesta (zkopíruje se, jako g_strdup ve skutečném dialogu).
 */
static void dw_fch_finish(const char *path)
{
    TEST_ASSERT_NOT_NULL_MESSAGE(s_fch.cb, "a file dialog must be open");
    s_fch.state = BASEUI_FCHOOSER_STATE_CLOSED_OK;
    s_fch.selected_filePathName = g_strdup(path);
    BaseuiFchooserCb cb = s_fch.cb;
    s_fch.cb = NULL;
    cb(&s_fch);
}

/** @brief Popup MZF Size Warning (cmt_fix_mzfsize.cpp). */
extern "C" void imgui_cmt_fix_mzfsize_popup_activate(const char *filename, int valid_size, int file_size);
/** @brief Kreslení popupu MZF Size Warning (cmt_fix_mzfsize.cpp). */
extern "C" void imgui_cmt_fix_mzfsize_popup(bool *p_open);

/* ================================================================
 * Kontext ImGui, snímky, myš a klávesy
 * ================================================================ */

/** @brief Záznam chyb ImGui aktuálního kontextu. */
static UiTestImguiErrors s_errors;

/**
 * @brief Založí kontext ImGui s písmy aplikace, navigací klávesnicí a záznamem chyb.
 * @return Nový kontext (aktuální).
 */
static ImGuiContext *dw_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.DisplaySize = ImVec2(1920.0f, 1040.0f);
    io.DeltaTime = 0.05f;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    uit_errors_capture(&s_errors);
    return ctx;
}

/**
 * @brief Zruší kontext z dw_context_create().
 * @param ctx Kontext.
 */
static void dw_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    /* okna systému z dw_viewports_enable() (náhradní, bez skutečných oken) */
    if (ImGui::GetIO().BackendFlags & ImGuiBackendFlags_PlatformHasViewports) {
        ImGui::DestroyPlatformWindows();
        ImGui::GetMainViewport()->PlatformHandle = NULL;
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/** @brief Co kreslí snímek testu (okna se kreslí v pořadí main_window.cpp). */
static bool s_draw_about = false;

static void dw_frames(int n);

/** @brief true = snímek kreslí zástupné okno Virtual CMT (stejné ID "###virtual_cmt") s editorem pulzů. */
static bool s_cmt_host = false;
/** @brief Poloha zástupného okna Virtual CMT (px obrazovky). */
static ImVec2 s_cmt_host_pos = ImVec2(200.0f, 0.0f);
/** @brief Velikost zástupného okna Virtual CMT (px). */
static ImVec2 s_cmt_host_size = ImVec2(500.0f, 120.0f);
/** @brief Scope editoru pulzů zástupného okna (ImGuiCmt::openPulsesEditor()). */
#define DW_PULSES_SCOPE "d13_host"
/** @brief Kolikrát editor pulzů vrátil potvrzení (OK). */
static int s_pulses_confirmed = 0;
/** @brief true = snímek kreslí dotazy automatu pásky (imgui_cmt_tape_dialogs(), main_window.cpp mimo okno kazety). */
static bool s_draw_tape_dialogs = false;
/** @brief true = snímek kreslí cizí modál "###d13_other_modal" na nejvyšší úrovni (modál hlavního okna, ne kazety). */
static bool s_draw_other_modal = false;

/** @brief true = snímek kreslí skutečné okno Virtual CMT (imgui_cmt_window_draw()) nad s_cmt_view. */
static bool s_cmt_real = false;
/** @brief Viditelnost skutečného okna Virtual CMT (křížek, Alt+C, Esc). */
static bool s_cmt_real_open = false;
/** @brief Kopie stavu pro skutečné okno Virtual CMT (testovací stav cmt_view_make_fixture()). */
static st_CMT_VIEW s_cmt_view;
/** @brief true = snímek kreslí okno Tape check (imgui_cmt_check_window(), main_window.cpp pod zámkem). */
static bool s_draw_check = false;

/** @brief Jeden snímek: okna, která test zapnul. */
static void dw_frame(void)
{
    ImGui::NewFrame();
    if (s_cmt_real) imgui_cmt_window_draw(&s_cmt_view, &s_cmt_real_open);
    if (s_draw_check) {
        device_state_lock();
        imgui_cmt_check_window();
        device_state_unlock();
    }
    if (s_cmt_host) {
        /* zástupce okna kazety: modály kazety se středí na okno s ID "###virtual_cmt" */
        ImGui::SetNextWindowPos(s_cmt_host_pos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(s_cmt_host_size, ImGuiCond_Always);
        ImGui::Begin("Virtual CMT###virtual_cmt", NULL, ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextUnformatted("host");
        int owner = 0;
        st_MZTAPE_PULSES_LENGTH res;
        if (ImGuiCmt::drawPulsesEditor(DW_PULSES_SCOPE, &owner, &res)) s_pulses_confirmed++;
        ImGui::End();
    }
    /* dotazy na neuložené změny a nahrávání kreslí main_window.cpp mimo okno kazety (pod zámkem stavu zařízení) */
    if (s_draw_tape_dialogs) {
        device_state_lock();
        imgui_cmt_tape_dialogs();
        device_state_unlock();
    }
    /* popup kontroly velikosti MZF kreslí main_window.cpp mimo okna */
    if (s_gui.showCmtFixMzfsizeWindow) imgui_cmt_fix_mzfsize_popup(&s_gui.showCmtFixMzfsizeWindow);
    if (s_gui.showDskCreateWindow) imgui_dsk_create_window(&s_gui.showDskCreateWindow);
    if (s_draw_about && s_gui.showAboutWindow) imgui_ShowAboutWindow(&s_gui.showAboutWindow);
    if (s_draw_other_modal) {
        /* modál jiného modulu volaný z hlavního okna (jako Custom value... nabídky CMT Options) */
        if (!ImGui::IsPopupOpen("###d13_other_modal")) ImGui::OpenPopup("###d13_other_modal");
        if (ImGui::BeginPopupModal("Other###d13_other_modal", NULL, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("other");
            ImGui::EndPopup();
        }
    }
    ImGui::EndFrame();
    /* s okny systému (dw_viewports_enable()) ImGui žádá obsluhu viewportů po každém snímku */
    if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) ImGui::UpdatePlatformWindows();
}

/**
 * @brief Klikne tlačítkem myši do bodu (čtyři snímky); myš pak odjede pryč.
 * @param p Bod v px obrazovky. @param button 0 = levé, 1 = pravé.
 */
static void dw_click_at(ImVec2 p, int button = 0)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    dw_frame();
    io.AddMouseButtonEvent(button, true);
    dw_frame();
    io.AddMouseButtonEvent(button, false);
    dw_frame();
    io.AddMousePosEvent(-100.0f, -100.0f);
    dw_frame();
}

/**
 * @brief Střed prvku se značkou ui_test_mark() (test selže, když značka chybí).
 * @param mark Jméno značky.
 * @return Střed v px obrazovky.
 */
static ImVec2 dw_mark_center(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    return ImVec2((r.x + r.z) * 0.5f, (r.y + r.w) * 0.5f);
}

/**
 * @brief Stiskne a pustí klávesu (dva snímky).
 * @param key Klávesa.
 */
static void dw_key(ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(key, true);
    dw_frame();
    io.AddKeyEvent(key, false);
    dw_frame();
}

/** @brief Počet otevřených popupů (nabídky, modály). */
static int dw_popups(void)
{
    return GImGui->OpenPopupStack.Size;
}

/* ================================================================
 * DSK Tools (V275)
 * ================================================================ */

/** @brief Výsledek napodobeného otevření URL v systému (Platform_OpenInShellFn). */
static bool s_shell_result = false;
/** @brief Kolikrát okno chtělo otevřít URL. */
static int s_shell_calls = 0;

/**
 * @brief Napodobené otevření URL v prohlížeči systému.
 * @param ctx Kontext (nepoužito). @param path URL.
 * @return s_shell_result.
 */
static bool dw_open_in_shell(ImGuiContext *ctx, const char *path)
{
    (void)ctx;
    (void)path;
    s_shell_calls++;
    return s_shell_result;
}

/**
 * @brief V275: Open URL v DSK Tools nechá okno otevřené a ukáže chybu, když se URL otevřít nepodaří.
 *
 * Dřív se okno zavřelo vždy, i když obsluha systému chyběla nebo vrátila
 * neúspěch, a uživatel se nedozvěděl, že se nic neotevřelo. Úspěšné
 * otevření okno zavře jako dřív.
 */
static void test_dsk_open_url_failure_keeps_window(void)
{
    ImGuiContext *ctx = dw_context_create();
    ImGui::GetPlatformIO().Platform_OpenInShellFn = dw_open_in_shell;

    /* selhání obsluhy systému */
    s_shell_result = false;
    s_shell_calls = 0;
    s_gui.showDskCreateWindow = true;
    dw_frames(3);
    dw_click_at(dw_mark_center("dsk.open_url"));
    TEST_ASSERT_EQUAL_INT(1, s_shell_calls);
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDskCreateWindow, "a failed Open URL must keep the window open");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dw_popups(), "a failed Open URL must say so in a message");
    /* zprávu zavře Enter, okno zůstane */
    dw_key(ImGuiKey_Enter);
    dw_frame();
    TEST_ASSERT_EQUAL_INT(0, dw_popups());
    TEST_ASSERT_TRUE(s_gui.showDskCreateWindow);

    /* obsluha systému chybí */
    ImGui::GetPlatformIO().Platform_OpenInShellFn = NULL;
    dw_click_at(dw_mark_center("dsk.open_url"));
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDskCreateWindow, "Open URL without a shell handler must keep the window open");
    TEST_ASSERT_EQUAL_INT(1, dw_popups());
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_EQUAL_INT(0, dw_popups());
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showDskCreateWindow, "Esc that closed the message must not close the window");

    /* úspěch: okno se zavře */
    ImGui::GetPlatformIO().Platform_OpenInShellFn = dw_open_in_shell;
    s_shell_result = true;
    dw_click_at(dw_mark_center("dsk.open_url"));
    TEST_ASSERT_EQUAL_INT(2, s_shell_calls);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showDskCreateWindow, "a successful Open URL closes the window");
    TEST_ASSERT_EQUAL_INT(0, dw_popups());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/** @brief Kolikrát rám okna vykonal globální zkratky emulátoru (náhradní funkce zkratek). */
static int s_shortcuts_runs = 0;

/** @brief Náhradní globální zkratky emulátoru: jen počítá volání (ui_window_set_global_shortcuts()). */
static void dw_count_shortcuts(void)
{
    s_shortcuts_runs++;
}

/**
 * @brief 13a (DESIGN 5.4, V274, V276): DSK Tools má rám uikit a patičku dialogu Copy URL, Open URL, Close.
 *
 * Dřív holé Begin (bez globálních zkratek, Esc vlastním testem) a tři stejně
 * široká tlačítka Copy URL, Open URL, OK. Teď: tlačítka zleva doprava Copy
 * URL, Open URL a hlavní Close úplně vpravo (Enter okno zavře jako dřív OK);
 * při fokusu okna běží globální zkratky; Esc okno zavře.
 */
static void test_dsk_frame_and_footer(void)
{
    ImGuiContext *ctx = dw_context_create();
    ui_window_set_global_shortcuts(dw_count_shortcuts);
    s_shortcuts_runs = 0;
    s_gui.showDskCreateWindow = true;
    dw_frames(4);
    ImGuiWindow *w = ImGui::FindWindowByName("DSK Tools - mzdisk###dsk_info_window");
    TEST_ASSERT_NOT_NULL_MESSAGE(w, "the DSK Tools window keeps the ID dsk_info_window");
    TEST_ASSERT_TRUE_MESSAGE(s_shortcuts_runs > 0, "the global shortcuts run while DSK Tools has the focus");

    const ImVec4 copy = ui_test_rect("dsk.copy_url"), open = ui_test_rect("dsk.open_url"), close = ui_test_rect("dsk.close");
    TEST_ASSERT_TRUE_MESSAGE(close.z > close.x, "DSK Tools has a Close button");
    char msg[200];
    snprintf(msg, sizeof(msg), "buttons Copy URL %.0f..%.0f, Open URL %.0f..%.0f, Close %.0f..%.0f", copy.x, copy.z, open.x, open.z,
             close.x, close.z);
    TEST_ASSERT_TRUE_MESSAGE(copy.z <= open.x && open.z <= close.x, msg);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, w->ContentRegionRect.Max.x, close.z, "Close is the rightmost button of the footer");
    /* obsah se vejde: okno bez posuvníku a obsah není širší než okno */
    TEST_ASSERT_FALSE_MESSAGE(w->ScrollbarY, "DSK Tools has no scrollbar");

    /* Enter = hlavní tlačítko Close */
    dw_key(ImGuiKey_Enter);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showDskCreateWindow, "Enter closes DSK Tools (Close is the main button)");
    /* Esc */
    s_gui.showDskCreateWindow = true;
    dw_frames(3);
    dw_key(ImGuiKey_Escape);
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showDskCreateWindow, "Esc closes DSK Tools");
    ui_window_set_global_shortcuts(NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/**
 * @brief Několik snímků po sobě.
 * @param n Počet snímků.
 */
static void dw_frames(int n)
{
    for (int i = 0; i < n; i++) dw_frame();
}

/* ================================================================
 * About (V266)
 * ================================================================ */

/**
 * @brief V266: okno About bez bitmapy fotky dokreslí zbytek okna a uzavře okno i styl.
 *
 * Dřív skončilo při chybějící bitmapě returnem bez ui_window_end()
 * a PopStyleVar(): ImGui hlásí nespárované Begin / End a styl a tlačítko
 * Close this window ani text pod fotkou se nekreslily.
 */
static void test_about_without_photo(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_draw_about = true;
    s_gui.showAboutWindow = true;
    dw_frames(4);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    const ImVec4 close = ui_test_rect("about.close");
    TEST_ASSERT_TRUE_MESSAGE(close.z > close.x && close.w > close.y, "the Close button below the missing photo must be drawn");
    TEST_ASSERT_TRUE(s_gui.showAboutWindow);
    dw_context_destroy(ctx);
}

/**
 * @brief V271: Esc, který zavírá kontextovou nabídku odkazu v okně About (Copy Link), okno nezavře; další Esc ano.
 *
 * Okno testovalo Esc vlastní podmínkou IsWindowFocused(RootAndChildWindows),
 * která zahrnuje i popupy otevřené z okna, takže Esc zavřel nabídku i okno
 * (inventura: hypotéza třídy V209). Rám uikit má pro to
 * ui_window_escape_pressed().
 */
static void test_about_esc_closes_link_menu_only(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_draw_about = true;
    s_gui.showAboutWindow = true;
    dw_frames(4);
    const ImVec2 link = dw_mark_center("about.link");
    dw_click_at(link, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dw_popups(), "a right click on the link opens its menu");
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_EQUAL_INT(0, dw_popups());
    TEST_ASSERT_TRUE_MESSAGE(s_gui.showAboutWindow, "Esc that closed the link menu must not close the About window");
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_FALSE_MESSAGE(s_gui.showAboutWindow, "Esc closes the About window");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/**
 * @brief 13a (rozhodnutí 5): druhý rok copyrightu okna About je rok sestavení, ne rok natvrdo.
 *
 * Dřív "© 2015 - 2025" natvrdo. Rok se bere z data sestavení
 * (cfgmain_get_build_date(), "RRRR-MM-DD"); nečitelné datum nebo rok 2015
 * dá jediný rok. Okno řádek kreslí (značka about.copyright).
 */
static void test_about_copyright_year(void)
{
    char buf[128];
    about_window_copyright("2031-01-05", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("\xc2\xa9 2015 - 2031 - Michal Hu\xc4\x8d\xc3\xadk - ORDOZ", buf);
    about_window_copyright("2015-06-01", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("\xc2\xa9 2015 - Michal Hu\xc4\x8d\xc3\xadk - ORDOZ", buf);
    about_window_copyright(NULL, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("\xc2\xa9 2015 - Michal Hu\xc4\x8d\xc3\xadk - ORDOZ", buf);
    about_window_copyright("x", buf, sizeof(buf));
    TEST_ASSERT_EQUAL_STRING("\xc2\xa9 2015 - Michal Hu\xc4\x8d\xc3\xadk - ORDOZ", buf);

    /* rok sestavení tohoto testu (cfgmain.c překládá __DATE__ stejně jako v aplikaci) */
    const char *date = cfgmain_get_build_date();
    char year[8];
    snprintf(year, sizeof(year), "%.4s", date);
    about_window_copyright(date, buf, sizeof(buf));
    char want[64];
    snprintf(want, sizeof(want), "2015 - %s - ", year);
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(buf, want), buf);

    ImGuiContext *ctx = dw_context_create();
    s_draw_about = true;
    s_gui.showAboutWindow = true;
    dw_frames(4);
    const ImVec4 r = ui_test_rect("about.copyright");
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, "the About window draws the copyright line");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/**
 * @brief 13a (rozhodnutí 5, V268): fotka v okně About roste s měřítkem UI, nejvýš na šířku textu.
 *
 * Dřív měla vždy 422 x 232 px bitmapy: při 1,75 byla proti textu malá. Teď
 * logická velikost bitmapy krát měřítko UI; při 1,0 zůstává 422 px (ostrá
 * 1 : 1), při 0,75 se zmenší, při 1,75 se zvětší, ale okno nerozšíří (nejvýš
 * šířka obsahu okna). Poměr stran zůstává.
 */
static void test_about_photo_scales(void)
{
    static const float scales[3] = {1.0f, 0.75f, 1.75f};
    float widths[3] = {0.0f, 0.0f, 0.0f};
    for (int si = 0; si < 3; si++) {
        ui_scale_set_monitor(scales[si]);
        ImGuiContext *ctx = dw_context_create();
        s_use_photo = true;
        s_draw_about = true;
        s_gui.showAboutWindow = true;
        dw_frames(6);
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        TEST_ASSERT_TRUE_MESSAGE(about_window_test_photo_rect(&x0, &y0, &x1, &y1), "the About window draws the photo");
        ImGuiWindow *w = ImGui::FindWindowByName("About MZ-800 Emulator###About MZ-800 Emulator##about_window");
        TEST_ASSERT_NOT_NULL(w);
        widths[si] = x1 - x0;
        char msg[200];
        snprintf(msg, sizeof(msg), "scale %.2f: photo %.1f x %.1f px, window content %.1f px wide", scales[si], x1 - x0, y1 - y0,
                 w->ContentSize.x);
        TEST_ASSERT_TRUE_MESSAGE(widths[si] <= w->ContentSize.x + 0.5f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(2.0f, (x1 - x0) * 232.0f / 422.0f, y1 - y0, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
        dw_context_destroy(ctx);
    }
    char msg[200];
    snprintf(msg, sizeof(msg), "photo widths at 1.0 / 0.75 / 1.75: %.1f / %.1f / %.1f px", widths[0], widths[1], widths[2]);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, 422.0f, widths[0], msg);
    TEST_ASSERT_TRUE_MESSAGE(widths[1] < 330.0f, msg);
    TEST_ASSERT_TRUE_MESSAGE(widths[2] > 422.0f * 1.5f, msg);
}

/**
 * @brief Snímky okna About, dokud se poprvé neukáže.
 * @param max_frames Nejvýš tolik snímků.
 * @param[out] size Velikost okna v prvním viditelném snímku (beze změny, když se neukázalo).
 * @return Pořadí prvního viditelného snímku od 0; -1 = okno se do max_frames neukázalo.
 * @pre Kontext z dw_context_create(), okno About zapnuté (s_draw_about, s_gui.showAboutWindow).
 */
static int dw_about_frames_until_visible(int max_frames, ImVec2 *size)
{
    for (int f = 0; f < max_frames; f++) {
        dw_frame();
        ImGuiWindow *w = ImGui::FindWindowByName("About MZ-800 Emulator###About MZ-800 Emulator##about_window");
        if (w && !w->Hidden) {
            *size = w->Size;
            return f;
        }
    }
    return -1;
}

/**
 * @brief Okno About se ukáže až v konečné velikosti: první viditelný snímek má velikost ustáleného okna.
 *
 * Šířka fotky se bere ze šířky textu minulého snímku. Dřív se okno ukázalo
 * po jediném měřicím snímku, ve kterém měla fotka ještě starou šířku
 * (při prvním otevření šířku bitmapy, po změně měřítka UI šířku z jiného
 * měřítka), a v dalším snímku se zvětšilo (ve skutečném běhu při UI 200 %
 * z výšky 1312 na 1522 px). V Linuxu s ovladačem NVIDIA pod XWaylandem
 * okno systému takovou změnu velikosti hned po zobrazení nepřevzalo do
 * kreslicí plochy: obsah byl posunutý nahoru a Close nereagoval, dokud se
 * okno nepřesunulo. Měřítka 1,0, 1,75 a 1,0 za sebou: každý kontext začíná
 * se šířkou textu z předchozího (statická proměnná okna kontext přežije).
 * V každém kontextu ještě zavření a znovuotevření: okno se ukáže nejpozději
 * ve druhém snímku a v téže velikosti.
 */
static void test_about_first_visible_frame_final_size(void)
{
    static const float scales[3] = {1.0f, 1.75f, 1.0f};
    for (int si = 0; si < 3; si++) {
        ui_scale_set_monitor(scales[si]);
        ImGuiContext *ctx = dw_context_create();
        /* plocha 4K: při 1,75 se okno vejde celé (na 1920 x 1040 by ho rám omezil výškou plochy a velikost by se neměnila) */
        ImGui::GetIO().DisplaySize = ImVec2(3840.0f, 2160.0f);
        s_use_photo = true;
        s_draw_about = true;
        s_gui.showAboutWindow = true;
        ImVec2 first(0.0f, 0.0f);
        const int first_frame = dw_about_frames_until_visible(6, &first);
        dw_frames(6);
        ImGuiWindow *w = ImGui::FindWindowByName("About MZ-800 Emulator###About MZ-800 Emulator##about_window");
        TEST_ASSERT_NOT_NULL(w);
        const ImVec2 stable = w->Size;
        char msg[240];
        snprintf(msg, sizeof(msg), "scale %.2f: first visible frame %d, %.1f x %.1f px; settled %.1f x %.1f px", scales[si],
                 first_frame, first.x, first.y, stable.x, stable.y);
        TEST_ASSERT_TRUE_MESSAGE(first_frame >= 0, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, stable.x, first.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, stable.y, first.y, msg);

        /* zavřít a znovu otevřít v témže kontextu */
        s_gui.showAboutWindow = false;
        dw_frames(2);
        s_gui.showAboutWindow = true;
        ImVec2 again(0.0f, 0.0f);
        const int again_frame = dw_about_frames_until_visible(4, &again);
        snprintf(msg, sizeof(msg), "scale %.2f: reopened window visible in frame %d, %.1f x %.1f px; settled %.1f x %.1f px",
                 scales[si], again_frame, again.x, again.y, stable.x, stable.y);
        TEST_ASSERT_TRUE_MESSAGE(again_frame >= 0 && again_frame <= 1, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, stable.x, again.x, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, stable.y, again.y, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
        dw_context_destroy(ctx);
    }
}

/* ================================================================
 * Modály okna Virtual CMT (V278, V279, V280)
 * ================================================================ */

/**
 * @brief Okno otevřeného popupu, jehož jméno obsahuje text.
 * @param part Část jména okna (např. "###cmt_custom_tape_pulses").
 * @return Okno; NULL = takový popup otevřený není.
 */
static ImGuiWindow *dw_popup_window(const char *part)
{
    for (const ImGuiPopupData &d : GImGui->OpenPopupStack)
        if (d.Window && strstr(d.Window->Name, part)) return d.Window;
    return NULL;
}

/**
 * @brief Ověří, že otevřený modál leží celý v pracovní ploše hlavního viewportu.
 * @param part Část jména okna modálu. @param what Popis pro zprávu.
 */
static void dw_assert_popup_inside(const char *part, const char *what)
{
    ImGuiWindow *w = dw_popup_window(part);
    char msg[200];
    snprintf(msg, sizeof(msg), "%s must be open", what);
    TEST_ASSERT_NOT_NULL_MESSAGE(w, msg);
    const ImGuiViewport *vp = ImGui::GetMainViewport();
    snprintf(msg, sizeof(msg), "%s at %.0f,%.0f size %.0f x %.0f must lie inside the work area %.0f x %.0f", what, w->Pos.x,
             w->Pos.y, w->Size.x, w->Size.y, vp->WorkSize.x, vp->WorkSize.y);
    TEST_ASSERT_TRUE_MESSAGE(w->Pos.x >= vp->WorkPos.x - 0.5f && w->Pos.y >= vp->WorkPos.y - 0.5f, msg);
    TEST_ASSERT_TRUE_MESSAGE(w->Pos.x + w->Size.x <= vp->WorkPos.x + vp->WorkSize.x + 0.5f, msg);
    TEST_ASSERT_TRUE_MESSAGE(w->Pos.y + w->Size.y <= vp->WorkPos.y + vp->WorkSize.y + 0.5f, msg);
}

/**
 * @brief Ověří, že otevřený modál má střed na středu zástupného okna kazety (do 1 px).
 * @param part Část jména okna modálu. @param what Popis pro zprávu.
 */
static void dw_assert_popup_centred_on_host(const char *part, const char *what)
{
    ImGuiWindow *w = dw_popup_window(part);
    TEST_ASSERT_NOT_NULL_MESSAGE(w, what);
    const ImVec2 c(w->Pos.x + w->Size.x * 0.5f, w->Pos.y + w->Size.y * 0.5f);
    const ImVec2 hc(s_cmt_host_pos.x + s_cmt_host_size.x * 0.5f, s_cmt_host_pos.y + s_cmt_host_size.y * 0.5f);
    char msg[200];
    snprintf(msg, sizeof(msg), "%s centre %.1f,%.1f must be the centre of the Virtual CMT window %.1f,%.1f", what, c.x, c.y,
             hc.x, hc.y);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, hc.x, c.x, msg);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, hc.y, c.y, msg);
}

/** @brief Délky pulzů pro otevření editoru (běžná rychlost MZ-800). */
static st_MZTAPE_PULSES_LENGTH dw_pulses(void)
{
    st_MZTAPE_PULSES_LENGTH p;
    memset(&p, 0, sizeof(p));
    (void)mztape_pulses_set_us(&p, 464.0, 494.0, 240.0, 264.0);
    return p;
}

/** @brief Dočasný soubor MZF testu (maže tearDown). */
static char *s_mzf_path = NULL;

static void dw_mzf_warning_open(int valid_size, int file_size);

/**
 * @brief Vytvoří dočasný soubor dané délky (bajty 0x5A) a zapamatuje si jeho cestu.
 * @param size Délka v bajtech.
 * @return Cesta (vlastní ji test, uvolní tearDown()).
 */
static const char *dw_make_file(int size)
{
    gchar *dir = g_dir_make_tmp("mzd13-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    s_mzf_path = g_build_filename(dir, "long.mzf", NULL);
    g_free(dir);
    FILE *f = fopen(s_mzf_path, "wb");
    TEST_ASSERT_NOT_NULL(f);
    for (int i = 0; i < size; i++) fputc(0x5A, f);
    fclose(f);
    return s_mzf_path;
}

/**
 * @brief Velikost souboru.
 * @param path Cesta. @return Velikost v bajtech; -1 = soubor neexistuje.
 */
static long dw_file_size(const char *path)
{
    GStatBuf st;
    if (g_stat(path, &st) != 0) return -1;
    return (long)st.st_size;
}

/**
 * @brief V278: modály okna kazety se středí na okno Virtual CMT, ale leží celé v pracovní ploše.
 *
 * Okno kazety u horního okraje obrazovky: dřív dostal modál vyšší než
 * dvojnásobek vzdálenosti středu okna od okraje polohu se záporným y
 * (titulek mimo obrazovku; prohlídka 1,75: MZF Size Warning y = -27).
 * Editor pulzů a MZF Size Warning mají totéž umístění jako Delete blocks,
 * Unsaved tape changes a Recording in progress (imgui_cmt_window_modal_next_pos()).
 * Okno uprostřed obrazovky: modál dál na středu okna kazety.
 */
static void test_cmt_modals_inside_work_area(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_cmt_host = true;
    s_cmt_host_pos = ImVec2(200.0f, 0.0f);
    s_cmt_host_size = ImVec2(500.0f, 120.0f);
    dw_frames(2);

    /* editor pulzů u horního okraje */
    st_MZTAPE_PULSES_LENGTH p = dw_pulses();
    ImGuiCmt::openPulsesEditor(DW_PULSES_SCOPE, 1, &p);
    dw_frames(5);
    ImGuiWindow *pw = dw_popup_window(IMGUI_CMT_PULSES_POPUP_ID);
    TEST_ASSERT_NOT_NULL_MESSAGE(pw, "Custom Tape Pulses must open");
    TEST_ASSERT_TRUE_MESSAGE(pw->Size.y > s_cmt_host_size.y, "the test needs a modal taller than the Virtual CMT window");
    dw_assert_popup_inside(IMGUI_CMT_PULSES_POPUP_ID, "Custom Tape Pulses at the top edge");
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_EQUAL_INT(0, dw_popups());

    /* MZF Size Warning u horního okraje (kreslí ho main_window.cpp mimo okno kazety) */
    g_cmt.mzfsize_autofix = 0;
    imgui_cmt_fix_mzfsize_popup_activate(dw_make_file(300), 200, 300);
    TEST_ASSERT_TRUE(s_gui.showCmtFixMzfsizeWindow);
    dw_frames(5);
    dw_assert_popup_inside("###cmt_mzf_size_warning", "MZF Size Warning at the top edge");
    s_gui.showCmtFixMzfsizeWindow = false;
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);

    /* okno uprostřed obrazovky: modál na středu okna kazety */
    ctx = dw_context_create();
    s_cmt_host_pos = ImVec2(600.0f, 300.0f);
    s_cmt_host_size = ImVec2(600.0f, 420.0f);
    dw_frames(2);
    ImGuiCmt::openPulsesEditor(DW_PULSES_SCOPE, 1, &p);
    dw_frames(5);
    dw_assert_popup_centred_on_host(IMGUI_CMT_PULSES_POPUP_ID, "Custom Tape Pulses");
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_EQUAL_INT(0, dw_popups());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/**
 * @brief V278: MZF Size Warning se zavřeným oknem kazety leží uprostřed pracovní plochy, i když byl minule mimo ni.
 *
 * Bez okna kazety dřív imgui_cmt_window_modal_next_pos() nic nenastavila
 * a polohu určilo ImGui (střed jen při prvním použití okna,
 * ImGuiCond_FirstUseEver; jinak minulá poloha nebo záznam v imgui.ini,
 * modál nemá NoSavedSettings): prohlídka 1,75 se zavřeným oknem kazety
 * měla y = -27, v tomto testu se modál po minulé poloze přes pravý okraj
 * otevřel jinde než uprostřed. Teď střed pracovní plochy hlavního
 * viewportu, celý uvnitř.
 */
static void test_mzf_warning_without_cmt_window(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_cmt_host = false;
    g_cmt.mzfsize_autofix = 0;
    dw_make_file(300);
    dw_mzf_warning_open(200, 300);
    dw_frames(12); /* poloha už patří uživateli (imgui_cmt_window_modal_next_pos() ji vnucuje 12 snímků) */
    /* minulá poloha přes pravý okraj (přetažení, starý záznam v imgui.ini); ImGui sám drží na ploše
     * jen kousek okna (ClampWindowPos()), proto test nejde přes horní okraj jako prohlídka */
    ImGui::SetWindowPos("###cmt_mzf_size_warning", ImVec2(1650.0f, 100.0f));
    dw_frames(2);
    ImGuiWindow *pw = dw_popup_window("###cmt_mzf_size_warning");
    TEST_ASSERT_TRUE(pw->Pos.x + pw->Size.x > ImGui::GetMainViewport()->WorkSize.x);
    dw_click_at(dw_mark_center("mzf.ignore"));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dw_popups(), "Ignore closes MZF Size Warning");
    /* další soubor: modál znovu */
    dw_mzf_warning_open(200, 300);
    dw_assert_popup_inside("###cmt_mzf_size_warning", "MZF Size Warning without the Virtual CMT window");
    /* poloha nezávisí na minulém otevření: střed pracovní plochy hlavního viewportu */
    pw = dw_popup_window("###cmt_mzf_size_warning");
    const ImGuiViewport *mv = ImGui::GetMainViewport();
    char msg[200];
    snprintf(msg, sizeof(msg), "MZF Size Warning at %.0f,%.0f size %.0f x %.0f must be centred in the work area %.0f x %.0f",
             pw->Pos.x, pw->Pos.y, pw->Size.x, pw->Size.y, mv->WorkSize.x, mv->WorkSize.y);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, mv->WorkPos.x + mv->WorkSize.x * 0.5f, pw->Pos.x + pw->Size.x * 0.5f, msg);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, mv->WorkPos.y + mv->WorkSize.y * 0.5f, pw->Pos.y + pw->Size.y * 0.5f, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/**
 * @brief V278: MZF Size Warning (zalamovaný text) má po ustálení střed na středu okna kazety, při 1,0 i 1,75.
 *
 * TextWrapped změří ImGui ve skrytém snímku otevření při nulové šířce
 * okna: první odhad velikosti je mnohem vyšší než výsledný a ustálí se
 * později. Modál středěný z prvních odhadů zůstal posunutý nahoru (prohlídka
 * 1,75: y = -27 i po omezení plochou y = 0 místo středu).
 */
static void test_mzf_warning_centred_after_wrap(void)
{
    static const float scales[2] = {1.0f, 1.75f};
    for (int si = 0; si < 2; si++) {
        ui_scale_set_monitor(scales[si]);
        ImGuiContext *ctx = dw_context_create();
        s_cmt_host = true;
        s_cmt_host_pos = ImVec2(500.0f, 250.0f);
        s_cmt_host_size = ImVec2(900.0f, 540.0f);
        dw_frames(2);
        g_cmt.mzfsize_autofix = 0;
        imgui_cmt_fix_mzfsize_popup_activate("C:/tour/sample.mzf", 4224, 4352);
        /* první viditelný snímek má ještě velikost z měření při nulové šířce (1,75: 480 x 1030 místo 459 x 685) */
        dw_frames(16);
        char what[64];
        snprintf(what, sizeof(what), "MZF Size Warning at scale %.2f", scales[si]);
        dw_assert_popup_inside("###cmt_mzf_size_warning", what);
        dw_assert_popup_centred_on_host("###cmt_mzf_size_warning", what);
        s_gui.showCmtFixMzfsizeWindow = false;
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
        dw_context_destroy(ctx);
    }
}

/**
 * @brief V280: Esc při psaní do pole editoru Custom Tape Pulses opustí jen pole, další Esc zavře editor.
 *
 * Dřív testoval editor Esc bez ohledu na aktivní pole, takže Esc, kterým
 * uživatel vracel rozepsanou hodnotu, zavřel celý modál (jako u ostatních
 * modálů kazety, např. Tape information, platí: aktivní pole na začátku
 * snímku = Esc patří jemu). Tab aktivuje první pole klávesnicí.
 */
static void test_cmt_pulses_esc_in_field(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_cmt_host = true;
    s_cmt_host_pos = ImVec2(600.0f, 300.0f);
    s_cmt_host_size = ImVec2(600.0f, 420.0f);
    dw_frames(2);
    st_MZTAPE_PULSES_LENGTH p = dw_pulses();
    ImGuiCmt::openPulsesEditor(DW_PULSES_SCOPE, 1, &p);
    dw_frames(4);
    TEST_ASSERT_NOT_NULL_MESSAGE(dw_popup_window(IMGUI_CMT_PULSES_POPUP_ID), "Custom Tape Pulses must open");

    /* Tab: první pole délky pulzu se aktivuje pro psaní */
    dw_key(ImGuiKey_Tab);
    dw_frame();
    TEST_ASSERT_TRUE_MESSAGE(GImGui->ActiveId != 0 && GImGui->InputTextState.ID == GImGui->ActiveId,
                             "Tab must start editing the first pulse length");
    /* Esc v poli: pole se opustí, editor zůstane */
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, (int)GImGui->ActiveId, "Esc must leave the field");
    TEST_ASSERT_NOT_NULL_MESSAGE(dw_popup_window(IMGUI_CMT_PULSES_POPUP_ID), "Esc in a field must not close Custom Tape Pulses");
    /* další Esc (bez pole) zavře editor jako Cancel */
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_NULL_MESSAGE(dw_popup_window(IMGUI_CMT_PULSES_POPUP_ID), "Esc outside a field closes Custom Tape Pulses");
    TEST_ASSERT_EQUAL_INT(0, s_pulses_confirmed);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/** @brief Další dočasný soubor testu ve stejném adresáři jako s_mzf_path (maže tearDown). */
static char *s_extra_path = NULL;

/**
 * @brief Vytvoří vedle s_mzf_path další soubor dané délky.
 * @param name Jméno souboru. @param size Délka v bajtech.
 * @return Cesta (uvolní tearDown()).
 */
static const char *dw_make_extra_file(const char *name, int size)
{
    TEST_ASSERT_NOT_NULL(s_mzf_path);
    gchar *dir = g_path_get_dirname(s_mzf_path);
    s_extra_path = g_build_filename(dir, name, NULL);
    g_free(dir);
    FILE *f = fopen(s_extra_path, "wb");
    TEST_ASSERT_NOT_NULL(f);
    for (int i = 0; i < size; i++) fputc(0x11, f);
    fclose(f);
    return s_extra_path;
}

/**
 * @brief Poslední zpráva řádku zpráv okna kazety (kopie stavu se naplní pod zámkem jako v okně).
 * @param v Kopie stavu testu (drží čítač zpráv mezi voláními).
 * @return Text zprávy.
 */
static std::string dw_cmt_message(st_CMT_VIEW *v)
{
    device_state_lock();
    cmt_view_fill(v);
    device_state_unlock();
    return v->message;
}

/**
 * @brief Otevře MZF Size Warning pro s_mzf_path (soubor delší než podle hlavičky) a nechá ho ustálit.
 * @param valid_size Délka podle hlavičky. @param file_size Skutečná délka.
 */
static void dw_mzf_warning_open(int valid_size, int file_size)
{
    g_cmt.mzfsize_autofix = 0;
    imgui_cmt_fix_mzfsize_popup_activate(s_mzf_path, valid_size, file_size);
    dw_frames(5);
    TEST_ASSERT_NOT_NULL_MESSAGE(dw_popup_window("###cmt_mzf_size_warning"), "MZF Size Warning must open");
}

/**
 * @brief V279: Save As v MZF Size Warning se ptá před přepsáním existujícího souboru a výsledek hlásí v okně kazety.
 *
 * Dřív otevíral dialog typu RW (baseui_filechooser_open_rw_file(), bez
 * ImGuiFileDialogFlags_ConfirmOverwrite), takže existující soubor přepsal
 * bez dotazu, a chyby zápisu šly jen na stderr. Teď ukládací dialog (typ
 * SAVE, dotaz na přepsání vnořený v dialogu, S6); po potvrzení se zkrácená
 * kopie zapíše, úspěch i chyba jdou do řádku zpráv okna kazety
 * (cmt_view_post(), při skrytém okně do okna zpráv).
 */
static void test_mzf_save_as_asks_before_overwrite(void)
{
    ImGuiContext *ctx = dw_context_create();
    cmt_view_test_force_window_shown(1);
    st_CMT_VIEW v;
    cmt_view_reset(&v);
    (void)dw_cmt_message(&v);
    dw_make_file(300);
    s_fch_save_calls = s_fch_rw_calls = 0;

    dw_mzf_warning_open(200, 300);
    dw_click_at(dw_mark_center("mzf.saveas"));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_fch_rw_calls, "Save As must not use the dialog that overwrites a file without asking");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_fch_save_calls, "Save As must use the save dialog (it asks before overwriting)");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dw_popups(), "MZF Size Warning closes when the save dialog opens");

    /* přepsání existujícího souboru (dotaz potvrdil uživatel v dialogu): kopie má délku podle hlavičky */
    const char *copy = dw_make_extra_file("copy.mzf", 50);
    dw_fch_finish(copy);
    TEST_ASSERT_EQUAL_INT(200, (int)dw_file_size(copy));
    TEST_ASSERT_EQUAL_INT_MESSAGE(300, (int)dw_file_size(s_mzf_path), "Save As must not change the original file");
    std::string m = dw_cmt_message(&v);
    TEST_ASSERT_FALSE(v.message_is_error);
    TEST_ASSERT_TRUE_MESSAGE(strstr(m.c_str(), "copy.mzf") != NULL, "a saved copy must be reported in the Virtual CMT message line");

    /* chyba zápisu (adresář neexistuje): chyba v řádku zpráv, ne jen na stderr */
    dw_mzf_warning_open(200, 300);
    dw_click_at(dw_mark_center("mzf.saveas"));
    gchar *dir = g_path_get_dirname(s_mzf_path);
    gchar *bad = g_build_filename(dir, "missing-dir", "x.mzf", NULL);
    dw_fch_finish(bad);
    g_free(bad);
    g_free(dir);
    m = dw_cmt_message(&v);
    TEST_ASSERT_TRUE_MESSAGE(v.message_is_error, "a failed Save As must be reported as an error in the Virtual CMT message line");
    TEST_ASSERT_TRUE_MESSAGE(strstr(m.c_str(), "x.mzf") != NULL, m.c_str());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    cmt_view_test_force_window_shown(-1);
    dw_context_destroy(ctx);
}

/**
 * @brief V279: Truncate v MZF Size Warning se nejdřív zeptá; chyba zkrácení zůstane v popupu.
 *
 * Dřív Truncate zkrátil původní soubor hned (nevratně) a chybu vypsal jen
 * na stderr. Teď otevře potvrzovací dotaz (ui_confirm_modal(), nevratné
 * tlačítko): Esc soubor nechá a MZF Size Warning zůstane, Enter soubor
 * zkrátí, popup zavře a ohlásí výsledek v okně kazety. Když zkrácení
 * selže (soubor zmizel), popup zůstane otevřený a ukáže chybu.
 */
static void test_mzf_truncate_asks_first(void)
{
    ImGuiContext *ctx = dw_context_create();
    cmt_view_test_force_window_shown(1);
    st_CMT_VIEW v;
    cmt_view_reset(&v);
    (void)dw_cmt_message(&v);
    dw_make_file(300);

    dw_mzf_warning_open(200, 300);
    dw_click_at(dw_mark_center("mzf.truncate"));
    TEST_ASSERT_EQUAL_INT_MESSAGE(300, (int)dw_file_size(s_mzf_path), "Truncate must ask before it changes the original file");
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, dw_popups(), "Truncate must open a question over MZF Size Warning");
    /* Esc: dotaz zavře, soubor zůstane, MZF Size Warning také */
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_EQUAL_INT(300, (int)dw_file_size(s_mzf_path));
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dw_popups(), "Esc closes only the question");
    TEST_ASSERT_NOT_NULL(dw_popup_window("###cmt_mzf_size_warning"));
    /* Truncate a potvrzení tlačítkem: soubor zkrácen, popup zavřený, výsledek v řádku zpráv */
    dw_click_at(dw_mark_center("mzf.truncate"));
    TEST_ASSERT_EQUAL_INT(2, dw_popups());
    dw_frames(3);
    dw_click_at(dw_mark_center("ui.modal_ok"));
    dw_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(200, (int)dw_file_size(s_mzf_path), "the confirmed Truncate cuts the file to the size in its header");
    TEST_ASSERT_EQUAL_INT(0, dw_popups());
    TEST_ASSERT_FALSE(s_gui.showCmtFixMzfsizeWindow);
    std::string m = dw_cmt_message(&v);
    TEST_ASSERT_FALSE(v.message_is_error);
    TEST_ASSERT_TRUE_MESSAGE(strstr(m.c_str(), "long.mzf") != NULL, "Truncate must report the result in the Virtual CMT message line");

    /* zkrácení selže (soubor mezitím zmizel): popup zůstane a ukáže chybu */
    g_remove(s_mzf_path);
    dw_mzf_warning_open(200, 300);
    TEST_ASSERT_TRUE_MESSAGE(ui_test_rect("mzf.error").z <= ui_test_rect("mzf.error").x, "no error before Truncate");
    dw_click_at(dw_mark_center("mzf.truncate"));
    dw_frames(3);
    dw_click_at(dw_mark_center("ui.modal_ok"));
    dw_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, dw_popups(), "a failed Truncate must keep MZF Size Warning open");
    TEST_ASSERT_TRUE(s_gui.showCmtFixMzfsizeWindow);
    const ImVec4 er = ui_test_rect("mzf.error");
    TEST_ASSERT_TRUE_MESSAGE(er.z > er.x && er.w > er.y, "a failed Truncate must show the error in MZF Size Warning");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/**
 * @brief S30: Truncate a Save As v MZF Size Warning se souborem s diakritikou v cestě.
 *
 * Locale jako emulátor (setlocale(LC_ALL, "") z libintl, i18n_init()).
 * Dřív baseui_tools_file_truncate() a baseui_tools_file_open() převáděly
 * cestu do kódové stránky ANSI, kdežto CRT čeká UTF-8: Truncate skončil
 * chybou v popupu a Save As kopii nezapsal.
 */
static void test_s30_mzf_utf8_path(void)
{
    const char *loc = setlocale(LC_ALL, "");
    printf("locale '' -> %s\n", loc ? loc : "(null)");
    ImGuiContext *ctx = dw_context_create();
    cmt_view_test_force_window_shown(1);
    st_CMT_VIEW v;
    cmt_view_reset(&v);
    (void)dw_cmt_message(&v);

    gchar *dir = g_dir_make_tmp("mzd13-pásky-ř-XXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    s_mzf_path = g_build_filename(dir, "díl-č.mzf", NULL);
    s_extra_path = g_build_filename(dir, "kopie-ž.mzf", NULL);
    g_free(dir);
    std::string data(300, '\x5A');
    TEST_ASSERT_TRUE(g_file_set_contents(s_mzf_path, data.data(), (gssize)data.size(), NULL));

    /* Save As: zkrácená kopie s diakritikou ve jméně, původní soubor beze změny */
    dw_mzf_warning_open(200, 300);
    dw_click_at(dw_mark_center("mzf.saveas"));
    dw_fch_finish(s_extra_path);
    std::string m = dw_cmt_message(&v);
    TEST_ASSERT_FALSE_MESSAGE(v.message_is_error, m.c_str());
    TEST_ASSERT_EQUAL_INT_MESSAGE(200, (int)dw_file_size(s_extra_path), "Save As wrote the truncated copy");
    TEST_ASSERT_EQUAL_INT(300, (int)dw_file_size(s_mzf_path));

    /* Truncate a potvrzení tlačítkem: původní soubor zkrácen na délku podle hlavičky */
    dw_mzf_warning_open(200, 300);
    dw_click_at(dw_mark_center("mzf.truncate"));
    dw_frames(3);
    dw_click_at(dw_mark_center("ui.modal_ok"));
    dw_frames(2);
    m = dw_cmt_message(&v);
    TEST_ASSERT_EQUAL_INT_MESSAGE(200, (int)dw_file_size(s_mzf_path), "Truncate cut the file with diacritics in its path");
    TEST_ASSERT_FALSE_MESSAGE(v.message_is_error, m.c_str());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dw_popups(), "MZF Size Warning closed after Truncate");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);

    setlocale(LC_ALL, "C");
    cmt_view_test_force_window_shown(-1);
    dw_context_destroy(ctx);
}

/**
 * @brief Tlačítka MZF Size Warning mají šířku podle textu (nic se neuřízne) při měřítku 1,0 a 1,75.
 *
 * Dřív měla pevně ui_px(57) a popisek Truncate se na snímku prohlídky 1,75
 * nevešel (V279). Každé tlačítko musí pojmout svůj popisek s vnitřním
 * okrajem rámečku; tlačítka se nepřekrývají a leží uvnitř popupu.
 */
static void test_mzf_buttons_fit_labels(void)
{
    static const float scales[2] = {1.0f, 1.75f};
    static const struct {
        const char *mark;  /**< značka tlačítka */
        const char *label; /**< anglický popisek */
    } buttons[3] = {{"mzf.ignore", "Ignore"}, {"mzf.truncate", "Truncate"}, {"mzf.saveas", "Save as..."}};
    for (int si = 0; si < 2; si++) {
        ui_scale_set_monitor(scales[si]);
        ImGuiContext *ctx = dw_context_create();
        /* šířky popisků písmem okna (snímek bez oken) */
        float need[3];
        ImGui::NewFrame();
        for (int b = 0; b < 3; b++) need[b] = ImGui::CalcTextSize(buttons[b].label).x + 2.0f * ImGui::GetStyle().FramePadding.x;
        ImGui::EndFrame();
        dw_make_file(300);
        dw_mzf_warning_open(200, 300);
        ImGuiWindow *pw = dw_popup_window("###cmt_mzf_size_warning");
        float prev_right = -1.0f;
        for (int b = 0; b < 3; b++) {
            const ImVec4 r = ui_test_rect(buttons[b].mark);
            char msg[200];
            snprintf(msg, sizeof(msg), "scale %.2f: button %s is %.1f px wide, its label needs %.1f px", scales[si], buttons[b].label,
                     r.z - r.x, need[b]);
            TEST_ASSERT_TRUE_MESSAGE(r.z - r.x >= need[b] - 0.5f, msg);
            snprintf(msg, sizeof(msg), "scale %.2f: button %s must lie inside MZF Size Warning and right of the previous one",
                     scales[si], buttons[b].label);
            TEST_ASSERT_TRUE_MESSAGE(r.x >= pw->Pos.x && r.z <= pw->Pos.x + pw->Size.x && r.x > prev_right, msg);
            prev_right = r.z;
        }
        s_gui.showCmtFixMzfsizeWindow = false;
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
        dw_context_destroy(ctx);
        /* další měřítko s novým souborem */
        gchar *dir = g_path_get_dirname(s_mzf_path);
        g_remove(s_mzf_path);
        g_rmdir(dir);
        g_free(dir);
        g_free(s_mzf_path);
        s_mzf_path = NULL;
    }
}

/* ================================================================
 * Patičky modálů kazety (krok 13b, DESIGN 5.4)
 * ================================================================ */

/**
 * @brief Je v obdélníku vrchol kresby s danou barvou (výplň tlačítka)?
 * @param r Obdélník (x0, y0, x1, y1) v px obrazovky. @param col Barva (s průhledností stylu, ui_col()).
 * @return true = některý seznam kreslení minulého snímku má uvnitř vrchol této barvy.
 */
static bool dw_rect_has_color(ImVec4 r, ImU32 col)
{
    for (ImGuiWindow *w : GImGui->Windows) {
        if (!w->WasActive || !w->DrawList) continue;
        for (const ImDrawVert &vx : w->DrawList->VtxBuffer)
            if (vx.col == col && vx.pos.x >= r.x - 0.5f && vx.pos.x <= r.z + 0.5f && vx.pos.y >= r.y - 0.5f && vx.pos.y <= r.w + 0.5f)
                return true;
    }
    return false;
}

/**
 * @brief 13b (rozhodnutí 3, V279): MZF Size Warning má patičku Ignore, nevratné Truncate červeně, hlavní Save as... vpravo.
 *
 * Dřív tři stejná tlačítka na střed, Truncate bez znaku nevratnosti, modál
 * bez Esc a Enteru. Teď: Ignore, Truncate (výplň UI_COL_RED_FILL), Save
 * as... úplně vpravo (výplň UI_COL_ACCENT_FILL); Esc = Ignore (soubor beze
 * změny), Enter = Save as... (ukládací dialog), Enter Truncate nespustí.
 */
static void test_mzf_footer_order_and_keys(void)
{
    ImGuiContext *ctx = dw_context_create();
    dw_make_file(300);
    s_fch_save_calls = s_fch_rw_calls = 0;
    dw_mzf_warning_open(200, 300);
    dw_frames(2);
    ImGuiWindow *pw = dw_popup_window("###cmt_mzf_size_warning");
    TEST_ASSERT_NOT_NULL(pw);
    const ImVec4 ig = ui_test_rect("mzf.ignore"), tr = ui_test_rect("mzf.truncate"), sa = ui_test_rect("mzf.saveas");
    char msg[200];
    snprintf(msg, sizeof(msg), "Ignore %.0f..%.0f, Truncate %.0f..%.0f, Save as %.0f..%.0f, content right %.0f", ig.x, ig.z, tr.x, tr.z,
             sa.x, sa.z, pw->ContentRegionRect.Max.x);
    TEST_ASSERT_TRUE_MESSAGE(ig.z <= tr.x && tr.z <= sa.x, msg);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, pw->ContentRegionRect.Max.x, sa.z, msg);
    TEST_ASSERT_TRUE_MESSAGE(dw_rect_has_color(tr, ui_col(UI_COL_RED_FILL)), "Truncate is drawn as an irreversible action (red)");
    TEST_ASSERT_TRUE_MESSAGE(dw_rect_has_color(sa, ui_col(UI_COL_ACCENT_FILL)), "Save as... is the main button (blue)");

    /* Esc = Ignore: popup zavřený, soubor beze změny, žádný dialog */
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, dw_popups(), "Esc closes MZF Size Warning as Ignore");
    TEST_ASSERT_FALSE(s_gui.showCmtFixMzfsizeWindow);
    TEST_ASSERT_EQUAL_INT(300, (int)dw_file_size(s_mzf_path));
    TEST_ASSERT_EQUAL_INT(0, s_fch_save_calls);

    /* Enter = Save as... (ukládací dialog), soubor beze změny */
    dw_mzf_warning_open(200, 300);
    dw_frames(2);
    dw_key(ImGuiKey_Enter);
    dw_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_fch_save_calls, "Enter in MZF Size Warning opens Save as...");
    TEST_ASSERT_EQUAL_INT(300, (int)dw_file_size(s_mzf_path));
    TEST_ASSERT_EQUAL_INT(0, dw_popups());
    dw_fch_finish(NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/**
 * @brief 13b (V280): editor Custom Tape Pulses má popisky vlevo od polí, patičku Cancel a OK vpravo a Enter = OK.
 *
 * Dřív OK vlevo a Cancel vpravo (obě 69 px), popisky vpravo od polí
 * InputDouble a Enter nepotvrzoval.
 */
static void test_pulses_footer_and_enter(void)
{
    ImGuiContext *ctx = dw_context_create();
    s_cmt_host = true;
    s_cmt_host_pos = ImVec2(600.0f, 300.0f);
    s_cmt_host_size = ImVec2(600.0f, 420.0f);
    dw_frames(2);
    st_MZTAPE_PULSES_LENGTH p = dw_pulses();
    ImGuiCmt::openPulsesEditor(DW_PULSES_SCOPE, 1, &p);
    dw_frames(5);
    ImGuiWindow *pw = dw_popup_window(IMGUI_CMT_PULSES_POPUP_ID);
    TEST_ASSERT_NOT_NULL_MESSAGE(pw, "Custom Tape Pulses must open");
    const ImVec4 cancel = ui_test_rect("pulses.cancel"), ok = ui_test_rect("pulses.ok"), f0 = ui_test_rect("pulses.field0");
    char msg[200];
    snprintf(msg, sizeof(msg), "Cancel %.0f..%.0f, OK %.0f..%.0f, field %.0f..%.0f, editor %.0f..%.0f", cancel.x, cancel.z, ok.x, ok.z,
             f0.x, f0.z, pw->Pos.x, pw->Pos.x + pw->Size.x);
    TEST_ASSERT_TRUE_MESSAGE(cancel.z > cancel.x && cancel.z <= ok.x, msg);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, pw->ContentRegionRect.Max.x, ok.z, msg);
    /* popisek vlevo: pole začíná za nejdelším popiskem */
    float label_w = 0.0f;
    static const char *const labels[4] = {"Long pulse high (bit 1)", "Long pulse low (bit 1)", "Short pulse high (bit 0)", "Short pulse low (bit 0)"};
    for (const char *l : labels) label_w = fmaxf(label_w, ImGui::CalcTextSize(l).x);
    TEST_ASSERT_TRUE_MESSAGE(f0.x >= pw->ContentRegionRect.Min.x + label_w, msg);
    /* Enter = OK */
    dw_key(ImGuiKey_Enter);
    dw_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_pulses_confirmed, "Enter confirms Custom Tape Pulses");
    TEST_ASSERT_NULL(dw_popup_window(IMGUI_CMT_PULSES_POPUP_ID));
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/**
 * @brief 13b (rozhodnutí 3): dotaz Unsaved tape changes má zleva Cancel, Discard changes a hlavní Save tape vpravo.
 */
static void test_unsaved_footer_order(void)
{
    ImGuiContext *ctx = dw_context_create();
    imgui_cmt_tape_test_reset();
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_new_tape());
    cmttmz_set_modified(1);
    s_draw_tape_dialogs = true;
    TEST_ASSERT_FALSE(imgui_cmt_quit_requested());
    dw_frames(4);
    ImGuiWindow *pw = dw_popup_window("###cmt_unsaved_changes");
    TEST_ASSERT_NOT_NULL_MESSAGE(pw, "Unsaved tape changes must open");
    const ImVec4 c = ui_test_rect("cmt.unsaved_cancel"), d = ui_test_rect("cmt.unsaved_discard"), s = ui_test_rect("cmt.unsaved_save");
    char msg[200];
    snprintf(msg, sizeof(msg), "Cancel %.0f..%.0f, Discard %.0f..%.0f, Save %.0f..%.0f", c.x, c.z, d.x, d.z, s.x, s.z);
    TEST_ASSERT_TRUE_MESSAGE(c.z > c.x && c.z <= d.x && d.z <= s.x, msg);
    TEST_ASSERT_TRUE_MESSAGE(dw_rect_has_color(s, ui_col(UI_COL_ACCENT_FILL)), "Save tape is the main button (blue)");
    /* Esc = Cancel */
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_NULL_MESSAGE(dw_popup_window("###cmt_unsaved_changes"), "Esc closes Unsaved tape changes");
    s_draw_tape_dialogs = false;
    cmttmz_set_modified(0);
    cmt_eject();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/**
 * @brief D14 (rozhodnutí 7): bez možnosti uložení má Unsaved tape changes důvod jako hlášku patičky nad tlačítky.
 *
 * Během záznamu vstupů se Save tape nenabízí; věta "The tape cannot be saved
 * while input recording is active." byla řádek textu dialogu, teď leží
 * v patičce nad řadou tlačítek Cancel a Discard changes.
 */
static void test_d14_unsaved_note_above_buttons(void)
{
    ImGuiContext *ctx = dw_context_create();
    imgui_cmt_tape_test_reset();
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_new_tape());
    cmttmz_set_modified(1);
    const int saved_mode = g_atomic_int_get(&g_replay_mode);
    g_atomic_int_set(&g_replay_mode, REPLAY_MODE_RECORDING);
    s_draw_tape_dialogs = true;
    TEST_ASSERT_FALSE(imgui_cmt_quit_requested());
    dw_frames(4);
    ImGuiWindow *pw = dw_popup_window("###cmt_unsaved_changes");
    const ImVec4 note = ui_dialog_footer_message_rect(0);
    const ImVec4 c = ui_test_rect("cmt.unsaved_cancel"), d = ui_test_rect("cmt.unsaved_discard");
    dw_key(ImGuiKey_Escape);
    dw_frame();
    s_draw_tape_dialogs = false;
    g_atomic_int_set(&g_replay_mode, saved_mode);
    cmttmz_set_modified(0);
    cmt_eject();
    TEST_ASSERT_NOT_NULL_MESSAGE(pw, "Unsaved tape changes must open");
    char msg[200];
    snprintf(msg, sizeof(msg), "note y %.0f..%.0f x %.0f..%.0f, Cancel y %.0f, Discard x %.0f..%.0f", note.y, note.w, note.x, note.z, c.y, d.x, d.z);
    TEST_ASSERT_TRUE_MESSAGE(note.z > note.x && note.w > note.y, msg);
    TEST_ASSERT_TRUE_MESSAGE(note.w <= c.y, msg);
    TEST_ASSERT_TRUE_MESSAGE(c.z <= d.x, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/* ================================================================
 * Virtual CMT a Tape check: tokeny, rám, zkratky, strop (krok 13c)
 * ================================================================ */

static void dw_viewports_enable(void);

/**
 * @brief 13c (rozhodnutí 1): barvy okna kazety jsou sdílené tokeny UI_COL_*.
 *
 * Dřív vlastní hodnoty SPEC v2 (#0F0F0F, #1A1A1E, #4296FA, ...). Patnáct
 * tokenů má protějšek mezi dřívějšími UI_COL_*, devět stavů přibylo do
 * ui_tokens.h.
 */
static void test_cmt_tokens_are_shared(void)
{
    static const struct {
        ImU32 cmt, ui;
        const char *name;
    } pairs[] = {
        {CMT_TOK_BG, UI_COL_PANEL, "BG"},
        {CMT_TOK_PANEL, UI_COL_CARD, "PANEL"},
        {CMT_TOK_BORDER, UI_COL_BORDER, "BORDER"},
        {CMT_TOK_TEXT, UI_COL_TEXT, "TEXT"},
        {CMT_TOK_TEXT_DIM, UI_COL_TEXT_SECONDARY, "TEXT_DIM"},
        {CMT_TOK_ACCENT, UI_COL_ACCENT, "ACCENT"},
        {CMT_TOK_PLAY, UI_COL_GREEN_TEXT, "PLAY"},
        {CMT_TOK_REC, UI_COL_RED_TEXT, "REC"},
        {CMT_TOK_WARN, UI_COL_AMBER, "WARN"},
        {CMT_TOK_ERROR, UI_COL_RED_TEXT, "ERROR"},
        {CMT_TOK_CONTROL, UI_COL_RAISED, "CONTROL"},
        {CMT_TOK_CONTROL_BORDER, UI_COL_BORDER_CONTROL, "CONTROL_BORDER"},
        {CMT_TOK_SEGMENT_ON, UI_COL_ACCENT_FILL, "SEGMENT_ON"},
        {CMT_TOK_ROW_SELECTED, UI_COL_SELECTED, "ROW_SELECTED"},
        {CMT_TOK_HIST_BAR, UI_COL_BORDER_CONTROL, "HIST_BAR"},
        {CMT_TOK_CONTROL_HOVER, UI_COL_CONTROL_HOVER, "CONTROL_HOVER"},
        {CMT_TOK_CONTROL_ACTIVE, UI_COL_CONTROL_ACTIVE, "CONTROL_ACTIVE"},
        {CMT_TOK_SEGMENT_ON_HOVER, UI_COL_ACCENT_FILL_HOVER, "SEGMENT_ON_HOVER"},
        {CMT_TOK_ICON_DISABLED, UI_COL_ICON_DISABLED, "ICON_DISABLED"},
        {CMT_TOK_REC_ACTIVE_BG, UI_COL_RED_BG, "REC_ACTIVE_BG"},
        {CMT_TOK_TEXT_DIM_SELECTED, UI_COL_TEXT_SECONDARY_SELECTED, "TEXT_DIM_SELECTED"},
        {CMT_TOK_ROW_ALT, UI_COL_ROW_ALT, "ROW_ALT"},
        {CMT_TOK_TABLE_HEADER, UI_COL_TABLE_HEADER, "TABLE_HEADER"},
        {CMT_TOK_ERROR_SELECTED, UI_COL_RED_TEXT_SELECTED, "ERROR_SELECTED"},
    };
    for (const auto &p : pairs) TEST_ASSERT_EQUAL_HEX32_MESSAGE(p.ui, p.cmt, p.name);
}

/**
 * @brief Otevře skutečné okno Virtual CMT (Compact, testovací stav) se zaostřením a zaregistrovanými zkratkami.
 * @param fixture Testovací stav kopie.
 */
static void dw_cmt_real_open(en_CMT_VIEW_FIXTURE fixture)
{
    imgui_cmt_window_test_reset();
    imgui_cmt_window_set_layout(CMT_WINDOW_LAYOUT_COMPACT);
    cmt_view_make_fixture(&s_cmt_view, fixture);
    s_cmt_real = true;
    s_cmt_real_open = true;
    dw_frames(4);
    ImGui::SetWindowFocus("###virtual_cmt");
    dw_frames(2);
}

/** @brief Kolikrát náhradní globální zkratky viděly Alt+C (globální zkratka okna kazety, global_shortcuts.cpp). */
static int s_global_alt_c = 0;
/** @brief Kolikrát náhradní globální zkratky viděly Alt+P (pauza emulace). */
static int s_global_alt_p = 0;

/**
 * @brief Náhradní globální zkratky: počítá volání a Alt+C / Alt+P a jako aplikace přepne viditelnost okna kazety Alt+C.
 */
static void dw_shortcuts_like_app(void)
{
    s_shortcuts_runs++;
    ImGuiIO &io = ImGui::GetIO();
    if (io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
        s_global_alt_c++;
        s_cmt_real_open = !s_cmt_real_open;
    }
    if (io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_P, false)) s_global_alt_p++;
}

/**
 * @brief Stiskne klávesu s modifikátorem (dva snímky).
 * @param mod Modifikátor (ImGuiMod_Alt, ImGuiMod_Ctrl, ...: io.KeyAlt a spol. čte ImGui z nich). @param key Klávesa.
 */
static void dw_key_mod(ImGuiKey mod, ImGuiKey key)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(mod, true);
    dw_frame();
    io.AddKeyEvent(key, true);
    dw_frame();
    io.AddKeyEvent(key, false);
    dw_frame();
    io.AddKeyEvent(mod, false);
    dw_frame();
}

/**
 * @brief 13c (rozhodnutí 2, V277, V286): okno Virtual CMT má rám uikit: globální zkratky při fokusu, Esc zavře.
 *
 * Dřív holé Begin: globální zkratky emulátoru (Alt+P a další) při fokusu
 * okna kazety neběžely a Esc okno záměrně nezavíral. Alt+C okno zavře
 * vlastní obsluhou a globální Alt+C (aplikace jím okno přepíná) ho v témže
 * snímku znovu neotevře (ui_window_key_consume()).
 */
static void test_cmt_window_frame_keys(void)
{
    ImGuiContext *ctx = dw_context_create();
    ui_window_set_global_shortcuts(dw_shortcuts_like_app);
    s_shortcuts_runs = s_global_alt_c = s_global_alt_p = 0;
    dw_cmt_real_open(CMT_VIEW_FIXTURE_PLAYING_COMPACT);
    TEST_ASSERT_TRUE(s_cmt_real_open);
    TEST_ASSERT_TRUE_MESSAGE(s_shortcuts_runs > 0, "the global shortcuts run while Virtual CMT has the focus");
    /* Alt+P: globální zkratka platí i v okně kazety */
    dw_key_mod(ImGuiMod_Alt, ImGuiKey_P);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_global_alt_p, "Alt+P (global) works in Virtual CMT");
    /* Alt+C: okno se zavře a globální Alt+C ho znovu neotevře */
    dw_key_mod(ImGuiMod_Alt, ImGuiKey_C);
    TEST_ASSERT_FALSE_MESSAGE(s_cmt_real_open, "Alt+C closes Virtual CMT and the global Alt+C does not reopen it");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_global_alt_c, "Alt+C of Virtual CMT has priority over the global one");
    /* Esc zavře okno */
    dw_cmt_real_open(CMT_VIEW_FIXTURE_PLAYING_COMPACT);
    TEST_ASSERT_TRUE(s_cmt_real_open);
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_FALSE_MESSAGE(s_cmt_real_open, "Esc closes Virtual CMT");
    s_cmt_real = false;
    dw_frames(2);
    ui_window_set_global_shortcuts(NULL);
    imgui_cmt_window_test_reset();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/**
 * @brief 13c (V287): strop velikosti okna kazety a jeho dialogů je pracovní plocha monitoru, ne okna emulátoru.
 *
 * Dřív cw_work_size() bral GetMainViewport()->WorkSize (okno emulátoru,
 * tady 1920 x 1040), i když okno kazety leželo na velkém monitoru (tady
 * 6000 x 2000, okno vytažené mimo hlavní okno).
 */
static void test_cmt_work_area_is_monitor(void)
{
    ImGuiContext *ctx = dw_context_create();
    dw_viewports_enable();
    s_cmt_host = true;
    s_cmt_host_pos = ImVec2(2600.0f, 100.0f);
    s_cmt_host_size = ImVec2(700.0f, 600.0f);
    dw_frames(3);
    const ImVec2 ws = imgui_cmt_window_work_size();
    char msg[160];
    snprintf(msg, sizeof(msg), "work area %.0f x %.0f (main viewport %.0f x %.0f)", ws.x, ws.y, ImGui::GetMainViewport()->WorkSize.x,
             ImGui::GetMainViewport()->WorkSize.y);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, 6000.0f, ws.x, msg);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, 2000.0f, ws.y, msg);
    s_cmt_host = false;
    dw_frames(2);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/**
 * @brief 13c (rozhodnutí 2, V288): okno Tape check má rám uikit: globální zkratky při fokusu, Esc zavře, titulek nejde sbalit.
 */
static void test_tape_check_frame_keys(void)
{
    ImGuiContext *ctx = dw_context_create();
    ui_window_set_global_shortcuts(dw_count_shortcuts);
    s_shortcuts_runs = 0;
    cmt_check_window_test_reset();
    cmt_check_window_open();
    s_draw_check = true;
    dw_frames(5);
    TEST_ASSERT_TRUE(cmt_check_window_is_open());
    ImGuiWindow *w = ImGui::FindWindowByName("###cmt_tape_check");
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_TRUE_MESSAGE((w->Flags & ImGuiWindowFlags_NoCollapse) != 0, "Tape check cannot be collapsed");
    TEST_ASSERT_TRUE_MESSAGE(s_shortcuts_runs > 0, "the global shortcuts run while Tape check has the focus");
    dw_key(ImGuiKey_Escape);
    dw_frame();
    TEST_ASSERT_FALSE_MESSAGE(cmt_check_window_is_open(), "Esc closes Tape check");
    s_draw_check = false;
    ui_window_set_global_shortcuts(NULL);
    cmt_check_window_test_reset();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/* ================================================================
 * Pořadí oken systému: modál kazety nad oknem Virtual CMT (S11 Z1)
 * ================================================================ */

/** @brief Náhradní okno systému: nic nevytváří, poloha a velikost zůstanou ve viewportu. @param vp Viewport. */
static void dw_vp_noop(ImGuiViewport *vp)
{
    (void)vp;
}
/** @brief Náhradní okno systému: poloha = poloha viewportu. @param vp Viewport. @return Poloha. */
static ImVec2 dw_vp_get_pos(ImGuiViewport *vp)
{
    return vp->Pos;
}
/** @brief Náhradní okno systému: velikost = velikost viewportu. @param vp Viewport. @return Velikost. */
static ImVec2 dw_vp_get_size(ImGuiViewport *vp)
{
    return vp->Size;
}
/** @brief Náhradní okno systému: nastavení polohy nebo velikosti nic nedělá (hodnotu drží viewport). @param vp Viewport. @param v Hodnota. */
static void dw_vp_set_vec(ImGuiViewport *vp, ImVec2 v)
{
    (void)vp;
    (void)v;
}
/** @brief Náhradní okno systému: titulek se zahodí (ImGui obsluhu volá bez kontroly NULL). @param vp Viewport. @param title Titulek. */
static void dw_vp_set_title(ImGuiViewport *vp, const char *title)
{
    (void)vp;
    (void)title;
}

/** @brief Nenulový ukazatel jako "okno systému" hlavního viewportu (ImGui obsah nečte). */
static int s_dw_main_platform_handle = 0;

/**
 * @brief Zapne v aktuálním kontextu okna systému (multi-viewport) jako v aplikaci (myimgui.cpp), s náhradní obsluhou.
 *
 * Bez skutečných oken; jeden monitor 6000 x 2000 px, hlavní viewport
 * 1920 x 1040 v rohu 0,0. Okno ImGui mimo hlavní viewport dostane vlastní
 * viewport (okno systému). Pořadí oken systému na ploše test nemodeluje:
 * backend SDL3 dělá z rodiče viewportu (ParentViewportId) rodiče okna
 * systému (imgui_impl_sdl3.cpp, SDL_SetWindowParent()), a podřízené okno
 * leží nad rodičem; okna bez vzájemného vztahu mají pořadí podle poslední
 * aktivace. Jako aplikace má kontext ConfigViewportsNoDefaultParent = true
 * (výchozí ImGui 1.92.6): okno bez rodiče v zásobníku nemá rodiče žádného.
 *
 * @pre Kontext z dw_context_create() před prvním snímkem.
 * @post dw_frame() volá UpdatePlatformWindows(); dw_context_destroy() okna systému zruší.
 */
static void dw_viewports_enable(void)
{
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    io.BackendFlags |= ImGuiBackendFlags_PlatformHasViewports | ImGuiBackendFlags_RendererHasViewports;
    ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
    pio.Platform_CreateWindow = dw_vp_noop;
    pio.Platform_DestroyWindow = dw_vp_noop;
    pio.Platform_ShowWindow = dw_vp_noop;
    pio.Platform_GetWindowPos = dw_vp_get_pos;
    pio.Platform_SetWindowPos = dw_vp_set_vec;
    pio.Platform_GetWindowSize = dw_vp_get_size;
    pio.Platform_SetWindowSize = dw_vp_set_vec;
    pio.Platform_SetWindowTitle = dw_vp_set_title;
    ImGuiPlatformMonitor mon;
    mon.MainPos = mon.WorkPos = ImVec2(0.0f, 0.0f);
    mon.MainSize = mon.WorkSize = ImVec2(6000.0f, 2000.0f);
    mon.DpiScale = 1.0f;
    pio.Monitors.resize(0);
    pio.Monitors.push_back(mon);
    ImGui::GetMainViewport()->PlatformHandle = (void *)&s_dw_main_platform_handle;
}

/**
 * @brief Leží okno nad oknem hostitele: ve stejném okně systému, nebo v okně systému, jehož rodičem je okno hostitele?
 * @param w Okno (modál). @param host Hostitel (okno Virtual CMT).
 * @return true = ano; false = jinak (např. sourozenec s rodičem hlavním oknem, které aktivace hostitele překryje).
 */
static bool dw_vp_over(const ImGuiWindow *w, const ImGuiWindow *host)
{
    if (!w || !host || !w->Viewport || !host->Viewport) return false;
    return w->Viewport == host->Viewport || w->Viewport->ParentViewportId == host->Viewport->ID;
}

/**
 * @brief Vypíše viewport okna a rodiče jeho viewportu.
 * @param what Popis. @param w Okno (NULL = jen popis).
 */
static void dw_vp_print(const char *what, const ImGuiWindow *w)
{
    if (!w || !w->Viewport) {
        printf("%s: no window\n", what);
        return;
    }
    printf("%s: vp %08X own %d parent %08X (main %08X)\n", what, w->Viewport->ID, w->ViewportOwned ? 1 : 0,
           w->Viewport->ParentViewportId, ImGui::GetMainViewport()->ID);
}

/**
 * @brief S11 Z1: modály kazety kreslené mimo okno Virtual CMT leží s okny systému nad ním; ostatní modály beze změny.
 *
 * Zkouška myší po 13-0 (`shots-d13-0-edge/00-02`): MZF Size Warning ležel
 * pod oknem Virtual CMT. Popup kreslí main_window.cpp mimo okno kazety,
 * takže ImGui dalo jeho oknu systému výchozího rodiče (imgui.cpp
 * WindowSyncOwnedViewport(), větev bez rodiče v zásobníku;
 * ConfigViewportsNoDefaultParent = true: žádného, ParentViewportId 0).
 * Okno kazety a modál byla dvě nezávislá okna systému a aktivace okna
 * kazety modál překryla. Totéž platí pro dotazy automatu pásky (Unsaved tape
 * changes, Recording in progress), které main_window.cpp kreslí také mimo
 * okno kazety. Modál, který okno kazety kreslí ve svém Begin / End (editor
 * pulzů), měl rodiče okno kazety už dřív.
 *
 * Se zavřeným oknem kazety a pro modál jiného modulu z hlavního okna
 * zůstává modál v hlavním okně (nebo s rodičem hlavním oknem).
 */
static void test_cmt_modals_over_cmt_window(void)
{
    ImGuiContext *ctx = dw_context_create();
    dw_viewports_enable();
    s_cmt_host = true;
    /* okno kazety vytažené mimo hlavní okno (vlastní okno systému) */
    s_cmt_host_pos = ImVec2(2600.0f, 100.0f);
    s_cmt_host_size = ImVec2(700.0f, 600.0f);
    dw_frames(3);
    ImGuiWindow *host = ImGui::FindWindowByName("###virtual_cmt");
    TEST_ASSERT_NOT_NULL(host);
    dw_vp_print("host", host);
    TEST_ASSERT_TRUE_MESSAGE(host->Viewport != ImGui::GetMainViewport(), "the Virtual CMT window has its own platform window");

    /* MZF Size Warning (main_window.cpp mimo okno kazety) */
    dw_make_file(300);
    dw_mzf_warning_open(200, 300);
    dw_frames(3);
    ImGuiWindow *mzf = dw_popup_window("###cmt_mzf_size_warning");
    dw_vp_print("mzf size warning", mzf);
    const bool mzf_over = dw_vp_over(mzf, host);
    s_gui.showCmtFixMzfsizeWindow = false;
    ImGui::ClosePopupToLevel(0, false);
    dw_frames(2);

    /* Unsaved tape changes (imgui_cmt_tape_dialogs(), main_window.cpp mimo okno kazety) */
    imgui_cmt_tape_test_reset();
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, cmt_new_tape());
    cmttmz_set_modified(1);
    s_draw_tape_dialogs = true;
    TEST_ASSERT_FALSE(imgui_cmt_quit_requested());
    dw_frames(4);
    const int shown = imgui_cmt_tape_test_dialog_shown();
    ImGuiWindow *unsaved = dw_popup_window("###cmt_unsaved_changes");
    dw_vp_print("unsaved tape changes", unsaved);
    const bool unsaved_over = dw_vp_over(unsaved, host);
    imgui_cmt_tape_test_choose(IMGUI_CMT_TEST_CHOICE_CANCEL);
    dw_frames(3);
    s_draw_tape_dialogs = false;
    cmttmz_set_modified(0);
    cmt_eject();

    /* editor pulzů (kreslí ho okno kazety ve svém Begin / End) */
    st_MZTAPE_PULSES_LENGTH p = dw_pulses();
    ImGuiCmt::openPulsesEditor(DW_PULSES_SCOPE, 1, &p);
    dw_frames(4);
    ImGuiWindow *pulses = dw_popup_window(IMGUI_CMT_PULSES_POPUP_ID);
    dw_vp_print("custom tape pulses", pulses);
    const bool pulses_over = dw_vp_over(pulses, host);
    dw_key(ImGuiKey_Escape);
    dw_frames(2);

    /* modál jiného modulu z hlavního okna: rodič hlavní okno (oprava ho nezasáhne) */
    s_draw_other_modal = true;
    dw_frames(3);
    ImGuiWindow *other = dw_popup_window("###d13_other_modal");
    dw_vp_print("other modal", other);
    const bool other_main = other && other->Viewport && other->WindowClass.ParentViewportId == (ImGuiID)-1
                            && (other->Viewport == ImGui::GetMainViewport()
                                || other->Viewport->ParentViewportId == ImGui::GetMainViewport()->ID);
    s_draw_other_modal = false;
    ImGui::ClosePopupToLevel(0, false);
    dw_frames(2);

    /* zavřené okno kazety: MZF Size Warning v hlavním okně, nebo s rodičem hlavním oknem */
    s_cmt_host = false;
    dw_frames(2);
    dw_mzf_warning_open(200, 300);
    dw_frames(3);
    ImGuiWindow *mzf2 = dw_popup_window("###cmt_mzf_size_warning");
    dw_vp_print("mzf size warning without the cmt window", mzf2);
    /* třída okna přetrvává mezi snímky: bez okna kazety musí být rodič zase výchozí (-1) */
    const bool mzf2_main = mzf2 && mzf2->Viewport && mzf2->WindowClass.ParentViewportId == (ImGuiID)-1
                           && (mzf2->Viewport == ImGui::GetMainViewport()
                               || mzf2->Viewport->ParentViewportId == ImGui::GetMainViewport()->ID);
    s_gui.showCmtFixMzfsizeWindow = false;
    ImGui::ClosePopupToLevel(0, false);
    dw_frames(2);

    TEST_ASSERT_NOT_NULL_MESSAGE(mzf, "MZF Size Warning must open");
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, shown, "the quit request with a modified tape opens Unsaved tape changes");
    TEST_ASSERT_NOT_NULL_MESSAGE(unsaved, "Unsaved tape changes must open");
    TEST_ASSERT_NOT_NULL_MESSAGE(pulses, "Custom Tape Pulses must open");
    TEST_ASSERT_TRUE_MESSAGE(mzf_over, "MZF Size Warning must lie over the Virtual CMT window (child of its platform window)");
    TEST_ASSERT_TRUE_MESSAGE(unsaved_over, "Unsaved tape changes must lie over the Virtual CMT window (child of its platform window)");
    TEST_ASSERT_TRUE_MESSAGE(pulses_over, "Custom Tape Pulses must lie over the Virtual CMT window");
    TEST_ASSERT_TRUE_MESSAGE(other_main, "a modal of another module keeps the main window as its parent");
    TEST_ASSERT_TRUE_MESSAGE(mzf2_main, "without the Virtual CMT window MZF Size Warning has the main window as its parent");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/* ================================================================
 * S17 bod 3: globální souborový dialog nad oknem nástroje
 * ================================================================ */

/** @brief Klíč globálního souborového dialogu (imgui_filechooser.cpp). */
#define DW_S17_KEY "ChooseFileDlgKey"
/** @brief Odkud snímek dw_s17_frame() otevře dialog: z okna nástroje, z hlavního okna, nebo mimo okna (odložená akce). */
typedef enum en_DW_S17_FROM { DW_S17_NONE = 0, DW_S17_FROM_HOST, DW_S17_FROM_MAIN, DW_S17_FROM_TOP } en_DW_S17_FROM;
/** @brief Požadavek na otevření dialogu v příštím snímku dw_s17_frame(). */
static en_DW_S17_FROM s_s17_open = DW_S17_NONE;
/** @brief true = dw_s17_frame() kreslí okno nástroje "###s17_host". */
static bool s_s17_host = false;
/** @brief Poloha okna nástroje (px obrazovky). */
static ImVec2 s_s17_host_pos = ImVec2(2600.0f, 100.0f);
/** @brief Velikost okna nástroje (px). */
static ImVec2 s_s17_host_size = ImVec2(400.0f, 300.0f);
/** @brief Okno, kterému příští snímek dá fokus: 1 = okno nástroje, 2 = hlavní okno, 0 = nic. */
static int s_s17_focus = 0;
/** @brief Titulek příštího otevřeného dialogu (jméno okna dialogu je "<titulek>##<klíč>"). */
static const char *s_s17_title = "Save tape as";
/** @brief Kolikrát dialog skončil. */
static int s_s17_done = 0;

/**
 * @brief Otevře globální souborový dialog jako imgui_filechooser_new(): záznam hostitele a OpenDialog().
 * @pre Uvnitř snímku (z kódu okna nebo mimo okna).
 */
static void dw_s17_open_dialog(void)
{
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.fileName = "s17.mzf";
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ConfirmOverwrite;
    ui_dialog_host_capture();
    ImGuiFileDialog::Instance()->OpenDialog(DW_S17_KEY, s_s17_title, ".mzf", config);
}

/**
 * @brief Snímek jako main_window.cpp: hlavní okno emulátoru, okno nástroje, kód mimo okna a globální souborový dialog.
 *
 * Hlavní okno má příznaky MAIN_WINDOW_FLAGS (nepřemístitelné). Dialog se
 * kreslí na nejvyšší úrovni přes ui_file_dialog_display_hosted().
 */
static void dw_s17_frame(void)
{
    ImGui::NewFrame();
    const ImGuiViewport *mv = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(mv->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(mv->Size, ImGuiCond_Always);
    if (s_s17_focus == 2) ImGui::SetNextWindowFocus();
    ImGui::Begin("##MainEmulatorWindow", NULL,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground
                     | ImGuiWindowFlags_NoBringToFrontOnFocus);
    if (s_s17_open == DW_S17_FROM_MAIN) {
        dw_s17_open_dialog();
        s_s17_open = DW_S17_NONE;
    }
    ImGui::End();
    if (s_s17_host) {
        ImGui::SetNextWindowPos(s_s17_host_pos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(s_s17_host_size, ImGuiCond_Always);
        if (s_s17_focus == 1) ImGui::SetNextWindowFocus();
        ImGui::Begin("Tool###s17_host", NULL, ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextUnformatted("host");
        if (s_s17_open == DW_S17_FROM_HOST) {
            dw_s17_open_dialog();
            s_s17_open = DW_S17_NONE;
        }
        ImGui::End();
    }
    s_s17_focus = 0;
    /* akce okna odložená za jeho End() (imgui_cmt_tape_run_deferred() v main_window.cpp) */
    if (s_s17_open == DW_S17_FROM_TOP) {
        dw_s17_open_dialog();
        s_s17_open = DW_S17_NONE;
    }
    if (ui_file_dialog_display_hosted(DW_S17_KEY)) {
        s_s17_done++;
        ImGuiFileDialog::Instance()->Close();
    }
    ImGui::EndFrame();
    if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) ImGui::UpdatePlatformWindows();
}

/** @brief Okno otevřeného globálního dialogu (jméno končí "##<klíč>"), nebo NULL. */
static ImGuiWindow *dw_s17_dialog(void)
{
    const char *suffix = "##" DW_S17_KEY;
    const size_t sl = strlen(suffix);
    for (ImGuiWindow *w : GImGui->Windows) {
        const size_t nl = strlen(w->Name);
        if (w->WasActive && nl >= sl && strcmp(w->Name + nl - sl, suffix) == 0) return w;
    }
    return NULL;
}

/**
 * @brief Otevře dialog daným způsobem a nechá ho ustálit.
 * @param from Odkud. @param focus Okno s fokusem před otevřením (1 = nástroj, 2 = hlavní okno).
 * @return Okno dialogu, nebo NULL.
 */
static ImGuiWindow *dw_s17_open_from(en_DW_S17_FROM from, int focus)
{
    s_s17_focus = focus;
    for (int i = 0; i < 3; i++) dw_s17_frame();
    s_s17_open = from;
    for (int i = 0; i < 5; i++) dw_s17_frame();
    return dw_s17_dialog();
}

/** @brief Zavře otevřený dialog (Close) a nechá doběhnout snímky. */
static void dw_s17_close(void)
{
    if (ImGuiFileDialog::Instance()->IsOpened()) ImGuiFileDialog::Instance()->Close();
    for (int i = 0; i < 3; i++) dw_s17_frame();
}

/**
 * @brief S17 bod 3: globální souborový dialog otevřený z okna nástroje leží nad ním; z hlavního okna jako dřív.
 *
 * Zkoušky myší 13-0 (K1) a S11: Save MZF file as a Save tape as se
 * otevíraly na středu hlavního okna emulátoru a jejich okno systému nemělo
 * s oknem Virtual CMT žádný vztah, takže ho okno kazety při překryvu
 * zakrylo. Dialog kreslí main_window.cpp na nejvyšší úrovni; akce okna
 * kazety se navíc provádějí až za jeho End() (imgui_cmt_tape_run_deferred()).
 */
static void test_s17_global_file_dialog_over_tool_window(void)
{
    ImGuiContext *ctx = dw_context_create();
    dw_viewports_enable();
    IGFD::FileDialog *fd = new IGFD::FileDialog();
    ImGuiFileDialog::Instance(fd, true);
    s_s17_host = true;
    s_s17_host_pos = ImVec2(2600.0f, 100.0f);
    s_s17_host_size = ImVec2(400.0f, 300.0f);
    s_s17_title = "Save tape as";
    for (int i = 0; i < 3; i++) dw_s17_frame();
    ImGuiWindow *host = ImGui::FindWindowByName("###s17_host");
    TEST_ASSERT_NOT_NULL(host);
    TEST_ASSERT_TRUE_MESSAGE(host->Viewport != ImGui::GetMainViewport(), "the tool window has its own platform window");
    const ImGuiID host_vp = host->Viewport->ID;

    /* 1. z kódu okna nástroje */
    ImGuiWindow *d1 = dw_s17_open_from(DW_S17_FROM_HOST, 1);
    TEST_ASSERT_NOT_NULL_MESSAGE(d1, "the dialog opens from the tool window");
    dw_vp_print("s17 from the tool window", d1);
    const bool d1_over = dw_vp_over(d1, host);
    const ImGuiID d1_class = d1->WindowClass.ParentViewportId;
    const float d1_dx = fabsf((d1->Pos.x + d1->Size.x * 0.5f) - (host->Pos.x + host->Size.x * 0.5f));
    const float d1_dy = fabsf((d1->Pos.y + d1->Size.y * 0.5f) - (host->Pos.y + host->Size.y * 0.5f));
    printf("s17 from the tool window: dialog %.0f,%.0f %.0fx%.0f, host %.0f,%.0f %.0fx%.0f\n", d1->Pos.x, d1->Pos.y, d1->Size.x, d1->Size.y, host->Pos.x,
           host->Pos.y, host->Size.x, host->Size.y);
    dw_s17_close();

    /* 2. akce odložená za End() okna (okno kazety), okno nástroje u pravého dolního rohu monitoru 6000 x 2000 */
    s_s17_host_pos = ImVec2(5580.0f, 1680.0f);
    ImGuiWindow *d2 = dw_s17_open_from(DW_S17_FROM_TOP, 1);
    TEST_ASSERT_NOT_NULL_MESSAGE(d2, "the dialog opens from a deferred action");
    dw_vp_print("s17 deferred action", d2);
    host = ImGui::FindWindowByName("###s17_host");
    const bool d2_over = dw_vp_over(d2, host);
    const bool d2_inside = d2->Pos.x >= 0.0f && d2->Pos.y >= 0.0f && d2->Pos.x + d2->Size.x <= 6000.0f && d2->Pos.y + d2->Size.y <= 2000.0f;
    const bool d2_near = d2->Pos.x + d2->Size.x >= 5990.0f && d2->Pos.y + d2->Size.y >= 1990.0f;
    printf("s17 deferred action: dialog %.0f,%.0f %.0fx%.0f, host %.0f,%.0f\n", d2->Pos.x, d2->Pos.y, d2->Size.x, d2->Size.y, host->Pos.x, host->Pos.y);

    /* 3. okno nástroje se za otevřeného dialogu zavře: rodič dialogu je zase výchozí */
    s_s17_host = false;
    for (int i = 0; i < 3; i++) dw_s17_frame();
    ImGuiWindow *d3 = dw_s17_dialog();
    TEST_ASSERT_NOT_NULL_MESSAGE(d3, "the dialog stays open after the tool window closed");
    dw_vp_print("s17 tool window closed", d3);
    const ImGuiID d3_class = d3->WindowClass.ParentViewportId;
    dw_s17_close();

    /* 4. z hlavního okna (okno nástroje otevřené, ale akce je v hlavním okně): bez hostitele */
    s_s17_host = true;
    s_s17_host_pos = ImVec2(2600.0f, 100.0f);
    s_s17_title = "Open snapshot";
    ImGuiWindow *d4 = dw_s17_open_from(DW_S17_FROM_MAIN, 1);
    TEST_ASSERT_NOT_NULL_MESSAGE(d4, "the dialog opens from the main window");
    dw_vp_print("s17 from the main window", d4);
    host = ImGui::FindWindowByName("###s17_host");
    const ImGuiID d4_class = d4->WindowClass.ParentViewportId;
    const ImGuiViewport *mv = ImGui::GetMainViewport();
    const ImVec2 d4_c(d4->Pos.x + d4->Size.x * 0.5f, d4->Pos.y + d4->Size.y * 0.5f);
    const bool d4_main = fabsf(d4_c.x - mv->GetCenter().x) < 2.0f && fabsf(d4_c.y - mv->GetCenter().y) < 2.0f;
    printf("s17 from the main window: dialog %.0f,%.0f %.0fx%.0f\n", d4->Pos.x, d4->Pos.y, d4->Size.x, d4->Size.y);
    dw_s17_close();

    /* 5. mimo okna s fokusem hlavního okna (zkratka, emulace): bez hostitele; záznam z bodu 1 a 2 nepřežil */
    s_s17_title = "Open disk";
    ImGuiWindow *d5 = dw_s17_open_from(DW_S17_FROM_TOP, 2);
    TEST_ASSERT_NOT_NULL_MESSAGE(d5, "the dialog opens outside the windows");
    dw_vp_print("s17 outside the windows, main window focused", d5);
    const ImGuiID d5_class = d5->WindowClass.ParentViewportId;
    dw_s17_close();

    s_s17_host = false;
    ImGuiFileDialog::Instance(nullptr, true);
    delete fd;
    TEST_ASSERT_TRUE_MESSAGE(d1_over, "the dialog opened from a tool window lies over it (same or child platform window)");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(host_vp, d1_class, "the platform window of the tool window is the parent of the dialog");
    TEST_ASSERT_TRUE_MESSAGE(d1_dx < 2.0f && d1_dy < 2.0f, "the dialog is centred on the tool window");
    TEST_ASSERT_TRUE_MESSAGE(d2_over, "the dialog opened by a deferred action lies over the focused tool window");
    TEST_ASSERT_TRUE_MESSAGE(d2_inside, "the dialog lies whole in the work area of the monitor");
    TEST_ASSERT_TRUE_MESSAGE(d2_near, "the dialog stays as close to the tool window as the monitor allows");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE((ImGuiID)-1, d3_class, "without the tool window the dialog has the default parent");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE((ImGuiID)-1, d4_class, "a dialog opened from the main window has the default parent");
    TEST_ASSERT_TRUE_MESSAGE(d4_main, "a dialog opened from the main window is centred on it");
    TEST_ASSERT_EQUAL_HEX32_MESSAGE((ImGuiID)-1, d5_class, "a dialog opened outside the windows with the main window focused has the default parent");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/* ================================================================
 * Značky ukládacího dialogu Save MZF file as (S11 Z2, jen MZTEST_D13_MARKS=1)
 * ================================================================ */

/** @brief Klíč a titulek dialogu jako imgui_filechooser.cpp (globální souborový dialog). */
#define DW_FD_KEY "ChooseFileDlgKey"
/** @brief Kolikrát Display() dialogu vrátil výsledek (dialog skončil) od posledního dw_fd_open(). */
static int s_fd_done = 0;
/** @brief Výsledek posledního ukončení dialogu: true = OK (IsOk()). */
static bool s_fd_ok = false;

/**
 * @brief Snímek s globálním souborovým dialogem jako imgui_file_chooser_window(): velikost 686 x 439 při prvním použití.
 *
 * Výsledek (OK nebo Cancel) zaznamená do s_fd_done a s_fd_ok a dialog zavře.
 */
static void dw_fd_frame(void)
{
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ui_px2(686, 439), ImGuiCond_FirstUseEver);
    if (ImGuiFileDialog::Instance()->Display(DW_FD_KEY)) {
        s_fd_ok = ImGuiFileDialog::Instance()->IsOk();
        s_fd_done++;
        ImGuiFileDialog::Instance()->Close();
    }
    ImGui::EndFrame();
}

/**
 * @brief Otevře ukládací dialog Save MZF file as s konfigurací imgui_filechooser_new() pro typ SAVE.
 * @param dir Adresář dialogu. @param name Předvyplněné jméno souboru (skutečné okno má "newfile.mzf").
 * @post Dialog se kreslí v dw_fd_frame() (3 snímky ustálení); s_fd_done = 0.
 */
static void dw_fd_open(const char *dir, const char *name)
{
    IGFD::FileDialogConfig config;
    config.path = dir;
    config.fileName = name;
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton
                   | ImGuiFileDialogFlags_CaseInsensitiveExtentionFiltering | ImGuiFileDialogFlags_ConfirmOverwrite;
    /* pravý panel informací o MZF (MZ_InfoPane) jen zástupně: šířka jako igfd_side_pane_default_w() */
    config.sidePane = [](const char *, IGFDUserDatas, bool *) { ImGui::Dummy(ImVec2(1.0f, 1.0f)); };
    config.sidePaneWidth = ui_px(200.0f);
    ImGuiFileDialog::Instance()->OpenDialog(DW_FD_KEY, "Save MZF file as", ".mzf, .m12, .mzt", config);
    s_fd_done = 0;
    s_fd_ok = false;
    for (int i = 0; i < 3; i++) dw_fd_frame();
}

/**
 * @brief Klik levým tlačítkem v dw_fd_frame() (čtyři snímky); myš pak odjede pryč.
 * @param p Bod v px obrazovky.
 */
static void dw_fd_click(ImVec2 p)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    dw_fd_frame();
    io.AddMouseButtonEvent(0, true);
    dw_fd_frame();
    io.AddMouseButtonEvent(0, false);
    dw_fd_frame();
    io.AddMousePosEvent(-100.0f, -100.0f);
    dw_fd_frame();
}

/**
 * @brief Je v bodě pole jména dialogu? Klikne a zjistí, zda je aktivní pole pro psaní.
 * @param p Bod v px obrazovky.
 * @return true = klik aktivoval pole (InputText "##FileName"; jiné pole dialog dole nemá).
 */
static bool dw_fd_field_at(ImVec2 p)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(p.x, p.y);
    dw_fd_frame();
    io.AddMouseButtonEvent(0, true);
    dw_fd_frame();
    io.AddMouseButtonEvent(0, false);
    dw_fd_frame();
    const ImGuiID act = ImGui::GetActiveID();
    const bool hit = act != 0 && ImGui::GetInputTextState(act) != NULL;
    /* pole opustit (Esc v poli jen pole opustí) */
    if (hit) {
        io.AddKeyEvent(ImGuiKey_Escape, true);
        dw_fd_frame();
        io.AddKeyEvent(ImGuiKey_Escape, false);
        dw_fd_frame();
    }
    return hit;
}

/** @brief Okno ImGui kreslené v minulém snímku, jehož jméno obsahuje text. @param part Text. @return Okno, nebo NULL. */
static ImGuiWindow *dw_window_containing(const char *part)
{
    for (ImGuiWindow *w : GImGui->Windows)
        if (w->WasActive && strstr(w->Name, part)) return w;
    return NULL;
}

/**
 * @brief Vypíše polohy prvků ukládacího dialogu Save MZF file as vůči hlavnímu viewportu (pro tools/smoke_d13_0.ps1).
 *
 * Jen s MZTEST_D13_MARKS=1. Skutečný dialog IGFD (konfigurace jako
 * imgui_filechooser_new(), pravý panel zástupný se stejnou šířkou) v hlavním
 * viewportu 1392 x 864 (meta.json prohlídky při 1,0), na jeho středu jako
 * v aplikaci (modál bez polohy). Pole File Name se hledá kliky (pole se
 * aktivuje); tlačítka OK, Confirm a Cancel dotazu na přepsání se
 * dopočtou z rozvržení IGFD (m_DrawValidationButtons(), dotaz v
 * m_DrawFooter()) a OVĚŘÍ klikem: OK s novým jménem dialog ukončí s OK,
 * Confirm u existujícího souboru také, Cancel dotaz zavře a dialog nechá.
 * Vypíše i, co udělá Esc v dotazu.
 */
static void test_d13_save_dialog_marks(void)
{
    const char *env = getenv("MZTEST_D13_MARKS");
    if (!env || strcmp(env, "1") != 0) return;
    ImGuiContext *ctx = dw_context_create();
    ImGui::GetIO().DisplaySize = ImVec2(1392.0f, 864.0f);
    IGFD::FileDialog *fd = new IGFD::FileDialog();
    ImGuiFileDialog::Instance(fd, true);
    gchar *dir = g_dir_make_tmp("d13marksXXXXXX", NULL);
    TEST_ASSERT_NOT_NULL(dir);
    gchar *existing = g_build_filename(dir, "d13-existing.mzf", NULL);
    FILE *f = fopen(existing, "wb");
    TEST_ASSERT_NOT_NULL(f);
    for (int i = 0; i < 77; i++) fputc(0x11, f);
    fclose(f);

    /* dialog a pole File Name (kliky zdola nahoru ve 40 % šířky, pak meze pole) */
    dw_fd_open(dir, "newfile.mzf");
    ImGuiWindow *dlg = ImGui::GetTopMostPopupModal();
    TEST_ASSERT_NOT_NULL_MESSAGE(dlg, "Save MZF file as must be the top modal");
    const ImVec2 d0 = dlg->Pos, ds = dlg->Size;
    printf("MARK fd.dialog      corner %d,%d size %d x %d in the main viewport %d x %d\n", (int)d0.x, (int)d0.y, (int)ds.x, (int)ds.y,
           (int)ImGui::GetIO().DisplaySize.x, (int)ImGui::GetIO().DisplaySize.y);
    const float fx = d0.x + ds.x * 0.4f;
    float fy = -1.0f;
    for (float y = d0.y + ds.y - 4.0f; y > d0.y + ds.y * 0.6f; y -= 2.0f)
        if (dw_fd_field_at(ImVec2(fx, y))) {
            fy = y;
            break;
        }
    TEST_ASSERT_TRUE_MESSAGE(fy > 0.0f, "the File Name field of Save MZF file as was not found");
    float top = fy, bot = fy, left = fx, right = fx;
    while (dw_fd_field_at(ImVec2(fx, top - 1.0f))) top -= 1.0f;
    while (dw_fd_field_at(ImVec2(fx, bot + 1.0f))) bot += 1.0f;
    const float fcy = floorf((top + bot) * 0.5f);
    while (dw_fd_field_at(ImVec2(left - 2.0f, fcy))) left -= 2.0f;
    while (dw_fd_field_at(ImVec2(right + 2.0f, fcy))) right += 2.0f;
    printf("MARK fd.name_field  center %d,%d rows %d..%d cols %d..%d (vs the dialog corner %d,%d)\n", (int)((left + right) * 0.5f), (int)fcy,
           (int)top, (int)bot, (int)left, (int)right, (int)((left + right) * 0.5f - d0.x), (int)(fcy - d0.y));

    /* OK: první tlačítko řádku pod polem (zarovnání vlevo, šířka max(OK, Cancel)) */
    const ImGuiStyle &st = ImGui::GetStyle();
    const float fh = ImGui::GetFrameHeight();
    const float btn_w = ImMax(ImGui::CalcTextSize("OK").x, ImGui::CalcTextSize("Cancel").x) + st.FramePadding.x * 2.0f;
    const float field_row_top = fcy - fh * 0.5f;
    const ImVec2 ok(floorf(dlg->DC.CursorStartPos.x + btn_w * 0.5f), floorf(field_row_top + fh + st.ItemSpacing.y + fh * 0.5f));
    ImGuiFileDialog::Instance()->Close();
    dw_fd_frame();
    dw_fd_open(dir, "d13-new.mzf");
    dw_fd_click(ok);
    const bool ok_hit = (s_fd_done == 1 && s_fd_ok);
    printf("MARK fd.ok          center %d,%d (vs the dialog corner %d,%d) %s\n", (int)ok.x, (int)ok.y, (int)(ok.x - d0.x), (int)(ok.y - d0.y),
           ok_hit ? "VERIFIED (click ends the dialog with OK)" : "NOT VERIFIED");

    /* dotaz na přepsání: OK u existujícího souboru */
    dw_fd_open(dir, "d13-existing.mzf");
    dw_fd_click(ok);
    ImGuiWindow *q = dw_window_containing("OverWriteDialog");
    TEST_ASSERT_NOT_NULL_MESSAGE(q, "OK on an existing file must ask before overwriting");
    const float cw = ImGui::CalcTextSize("Confirm").x + st.FramePadding.x * 2.0f;
    const float xw = ImGui::CalcTextSize("Cancel").x + st.FramePadding.x * 2.0f;
    const float by = floorf(q->DC.CursorStartPos.y + ImGui::GetFontSize() + st.ItemSpacing.y + fh * 0.5f);
    const ImVec2 confirm(floorf(q->DC.CursorStartPos.x + cw * 0.5f), by);
    const ImVec2 cancel(floorf(q->DC.CursorStartPos.x + cw + st.ItemSpacing.x + xw * 0.5f), by);
    printf("MARK fd.question    corner %d,%d size %d x %d\n", (int)q->Pos.x, (int)q->Pos.y, (int)q->Size.x, (int)q->Size.y);
    dw_fd_click(cancel);
    const bool cancel_hit = (s_fd_done == 0 && dw_window_containing("OverWriteDialog") == NULL && ImGuiFileDialog::Instance()->IsOpened());
    printf("MARK fd.q_cancel    center %d,%d %s\n", (int)cancel.x, (int)cancel.y,
           cancel_hit ? "VERIFIED (click closes the question, the dialog stays)" : "NOT VERIFIED");
    ImGuiFileDialog::Instance()->Close();
    dw_fd_frame();
    dw_fd_open(dir, "d13-existing.mzf");
    dw_fd_click(ok);
    dw_fd_click(confirm);
    const bool confirm_hit = (s_fd_done == 1 && s_fd_ok);
    printf("MARK fd.q_confirm   center %d,%d %s\n", (int)confirm.x, (int)confirm.y,
           confirm_hit ? "VERIFIED (click ends the dialog with OK)" : "NOT VERIFIED");

    /* Esc v dotazu: co zavře */
    dw_fd_open(dir, "d13-existing.mzf");
    dw_fd_click(ok);
    const bool q_open = dw_window_containing("OverWriteDialog") != NULL;
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Escape, true);
    dw_fd_frame();
    io.AddKeyEvent(ImGuiKey_Escape, false);
    dw_fd_frame();
    dw_fd_frame();
    printf("MARK fd.q_esc       question open before %d; after Esc: question %d, dialog open %d, result %s\n", q_open ? 1 : 0,
           dw_window_containing("OverWriteDialog") != NULL ? 1 : 0, ImGuiFileDialog::Instance()->IsOpened() ? 1 : 0,
           s_fd_done ? (s_fd_ok ? "OK" : "Cancel") : "none");
    if (ImGuiFileDialog::Instance()->IsOpened()) ImGuiFileDialog::Instance()->Close();
    dw_fd_frame();

    ImGuiFileDialog::Instance(nullptr, true);
    delete fd;
    g_remove(existing);
    g_rmdir(dir);
    g_free(existing);
    g_free(dir);
    dw_context_destroy(ctx);
}

/**
 * @brief Vypíše bod pole Long pulse high editoru Custom Tape Pulses vůči oknu Virtual CMT 550 x 273 (pro tools/smoke_d13_0.ps1).
 *
 * Jen s MZTEST_D13_MARKS=1. Zástupné okno kazety má velikost skutečného
 * okna v prohlídce (sizes.jsonl: 550 x 273 při 1,0) a leží daleko od
 * okrajů, takže editor je na jeho středu jako ve skutečném okně. Bod pole se
 * vezme ze značky pulses.field0 (levá část položky pole, od kroku 13b) a OVĚŘÍ
 * klikem: pole se aktivuje pro psaní.
 */
static void test_d13_pulses_marks(void)
{
    const char *env = getenv("MZTEST_D13_MARKS");
    if (!env || strcmp(env, "1") != 0) return;
    ImGuiContext *ctx = dw_context_create();
    s_cmt_host = true;
    s_cmt_host_pos = ImVec2(600.0f, 300.0f);
    s_cmt_host_size = ImVec2(550.0f, 273.0f);
    dw_frames(2);
    st_MZTAPE_PULSES_LENGTH p = dw_pulses();
    ImGuiCmt::openPulsesEditor(DW_PULSES_SCOPE, 1, &p);
    dw_frames(16);
    ImGuiWindow *pw = dw_popup_window(IMGUI_CMT_PULSES_POPUP_ID);
    TEST_ASSERT_NOT_NULL_MESSAGE(pw, "Custom Tape Pulses must open");
    /* vstupní část pole Long pulse high: levá část položky pole (vpravo jsou tlačítka - a +); od kroku 13b ze značky
     * pulses.field0 (formulář, popisky vlevo), dřív dopočteno z rozvržení */
    const ImVec4 fr = ui_test_rect("pulses.field0");
    const ImVec2 field(floorf(fr.x + ImGui::GetFontSize() * 2.0f), floorf((fr.y + fr.w) * 0.5f));
    dw_click_at(field);
    const ImGuiID act = ImGui::GetActiveID();
    const bool hit = act != 0 && ImGui::GetInputTextState(act) != NULL;
    printf("MARK pulses.field1  center %d,%d in window Virtual CMT %d x %d (editor %d,%d %d x %d) %s\n", (int)(field.x - s_cmt_host_pos.x),
           (int)(field.y - s_cmt_host_pos.y), (int)s_cmt_host_size.x, (int)s_cmt_host_size.y, (int)(pw->Pos.x - s_cmt_host_pos.x),
           (int)(pw->Pos.y - s_cmt_host_pos.y), (int)pw->Size.x, (int)pw->Size.y, hit ? "VERIFIED (click activates the field)" : "NOT VERIFIED");
    s_cmt_host = false;
    dw_context_destroy(ctx);
}

/**
 * @brief Vypíše středy prvků oken vůči jejich levému hornímu rohu při měřítku 1,0 (pro tools/smoke_d13_0.ps1 a smoke_d13.ps1).
 *
 * Jen s proměnnou prostředí MZTEST_D13_MARKS=1, jinak nic. MZF Size Warning
 * se otevírá se stejnými údaji jako položka prohlídky cmt-fix-mzfsize
 * (C:/tour/sample.mzf, 4224 / 4352 B). Okno About test kreslí s náhradní
 * fotkou ve velikosti skutečné bitmapy (422 x 232; od kroku 13a, dřív bez
 * fotky). Editor Custom Tape Pulses na středu zástupného okna kazety
 * 550 x 273 (rozměr okna z prohlídky při 1,0), polohy vůči oknu kazety.
 * Postupně vypisovaný úvod okna About v testu nepostoupí (čas), místo je
 * ale vyhrazené stejně jako ve skutečném okně.
 */
static void test_d13_marks_report(void)
{
    const char *env = getenv("MZTEST_D13_MARKS");
    if (!env || strcmp(env, "1") != 0) return;
    ImGuiContext *ctx = dw_context_create();
    /* krok 13a: About s náhradní fotkou ve skutečné velikosti (422 x 232), polohy prvků jako ve skutečném okně */
    s_use_photo = true;
    s_draw_about = true;
    s_gui.showAboutWindow = true;
    s_gui.showDskCreateWindow = true;
    imgui_cmt_fix_mzfsize_popup_activate("C:/tour/sample.mzf", 4224, 4352);
    dw_frames(6);
    static const struct {
        const char *win;  /**< část jména okna */
        const char *mark; /**< značka prvku */
    } marks[] = {{"##about_window", "about.link"}, {"##about_window", "about.copyright"}, {"##about_window", "about.close"},
                 {"###dsk_info_window", "dsk.copy_url"}, {"###dsk_info_window", "dsk.open_url"}, {"###dsk_info_window", "dsk.close"},
                 {"###cmt_mzf_size_warning", "mzf.ignore"}, {"###cmt_mzf_size_warning", "mzf.truncate"},
                 {"###cmt_mzf_size_warning", "mzf.saveas"}};
    for (const auto &m : marks) {
        ImGuiWindow *w = NULL;
        for (ImGuiWindow *cand : GImGui->Windows)
            if (cand->Active && strstr(cand->Name, m.win)) w = cand;
        const ImVec4 r = ui_test_rect(m.mark);
        if (!w) {
            printf("MARK %-14s window %s not drawn\n", m.mark, m.win);
            continue;
        }
        printf("MARK %-14s center %d,%d in window %d x %d\n", m.mark, (int)((r.x + r.z) * 0.5f - w->Pos.x),
               (int)((r.y + r.w) * 0.5f - w->Pos.y), (int)w->Size.x, (int)w->Size.y);
    }
    s_gui.showCmtFixMzfsizeWindow = false;
    s_gui.showAboutWindow = false;
    s_gui.showDskCreateWindow = false;
    dw_frames(2);

    /* krok 13b: editor pulzů na středu zástupného okna kazety 550 x 273 (rozměr okna z prohlídky 1,0) */
    s_cmt_host = true;
    s_cmt_host_pos = ImVec2(600.0f, 300.0f);
    s_cmt_host_size = ImVec2(550.0f, 273.0f);
    dw_frames(2);
    st_MZTAPE_PULSES_LENGTH p = dw_pulses();
    ImGuiCmt::openPulsesEditor(DW_PULSES_SCOPE, 1, &p);
    dw_frames(16);
    ImGuiWindow *pw = dw_popup_window(IMGUI_CMT_PULSES_POPUP_ID);
    static const char *const pmarks[] = {"pulses.field0", "pulses.cancel", "pulses.ok"};
    for (const char *mk : pmarks) {
        const ImVec4 r = ui_test_rect(mk);
        if (!pw) break;
        printf("MARK %-14s center %d,%d in window Virtual CMT %d x %d (editor %d,%d %d x %d)\n", mk,
               (int)((r.x + r.z) * 0.5f - s_cmt_host_pos.x), (int)((r.y + r.w) * 0.5f - s_cmt_host_pos.y), (int)s_cmt_host_size.x,
               (int)s_cmt_host_size.y, (int)(pw->Pos.x - s_cmt_host_pos.x), (int)(pw->Pos.y - s_cmt_host_pos.y), (int)pw->Size.x,
               (int)pw->Size.y);
    }
    s_cmt_host = false;
    s_use_photo = false;
    dw_context_destroy(ctx);
}

/**
 * @brief D14: skutečné okno Virtual CMT s písmy aplikace při 1,0: rozměry Compact a Full a značky prvků (pro tools/smoke_d14.ps1).
 *
 * Kontroluje, že stavový řádek a řádek transportu (šest tlačítek, Blocks,
 * Echo) leží uvnitř okna Compact a že přepínač Blocks je v Compact i Full
 * na stejném místě vůči levému hornímu rohu okna (zkoušky myší K5).
 * S MZTEST_D14_MARKS=1 navíc vypíše středy značek a rozměry okna.
 */
static void test_d14_cmt_marks_and_size(void)
{
    const char *env = getenv("MZTEST_D14_MARKS");
    const bool report = env && strcmp(env, "1") == 0;
    ImGuiContext *ctx = dw_context_create();
    dw_cmt_real_open(CMT_VIEW_FIXTURE_PLAYING_COMPACT);
    static const char *const marks[] = {"cmt.open", "cmt.eject", "cmt.rewind", "cmt.prev", "cmt.play", "cmt.stop", "cmt.next",
                                        "cmt.record", "cmt.blocks", "cmt.echo"};
    ImVec2 blocks_at[2];
    for (int lay = 0; lay < 2; lay++) {
        imgui_cmt_window_set_layout(lay ? CMT_WINDOW_LAYOUT_FULL : CMT_WINDOW_LAYOUT_COMPACT);
        dw_frames(4);
        ImGuiWindow *w = ImGui::FindWindowByName("###virtual_cmt");
        TEST_ASSERT_NOT_NULL(w);
        if (report) printf("SIZE Virtual CMT %s %d x %d\n", lay ? "Full" : "Compact", (int)w->Size.x, (int)w->Size.y);
        for (const char *mk : marks) {
            const ImVec4 r = ui_test_rect(mk);
            TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mk);
            TEST_ASSERT_TRUE_MESSAGE(r.x >= w->Pos.x && r.z <= w->Pos.x + w->Size.x && r.y >= w->Pos.y && r.w <= w->Pos.y + w->Size.y, mk);
            if (report)
                printf("MARK %-12s center %d,%d size %d x %d (%s)\n", mk, (int)((r.x + r.z) * 0.5f - w->Pos.x),
                       (int)((r.y + r.w) * 0.5f - w->Pos.y), (int)(r.z - r.x), (int)(r.w - r.y), lay ? "Full" : "Compact");
        }
        const ImVec4 b = ui_test_rect("cmt.blocks");
        blocks_at[lay] = ImVec2(b.x - w->Pos.x, b.y - w->Pos.y);
        /* stavový řádek: pravá část končí uvnitř okna, levá začíná u levého okraje obsahu */
        ImVec4 led, state, message;
        ui_statusline_state_rects(&led, &state, &message);
        const ImVec4 right = ui_statusline_right_rect();
        TEST_ASSERT_TRUE_MESSAGE(state.z > state.x && right.z > right.x, "the status line shows the state and the right part");
        TEST_ASSERT_TRUE(right.z <= w->Pos.x + w->Size.x && state.z < right.x);
        if (report)
            printf("STATUS state %d..%d message %d..%d right %d..%d y %d (%s)\n", (int)(state.x - w->Pos.x), (int)(state.z - w->Pos.x),
                   (int)(message.x - w->Pos.x), (int)(message.z - w->Pos.x), (int)(right.x - w->Pos.x), (int)(right.z - w->Pos.x),
                   (int)((state.y + state.w) * 0.5f - w->Pos.y), lay ? "Full" : "Compact");
    }
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, blocks_at[0].x, blocks_at[1].x, "Blocks keeps its place when the layout changes (K5)");
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(0.5f, blocks_at[0].y, blocks_at[1].y, "Blocks keeps its place when the layout changes (K5)");
    s_cmt_real = false;
    s_cmt_real_open = false;
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
    dw_context_destroy(ctx);
}

/* ================================================================
 * Rámec Unity
 * ================================================================ */

/** @brief Příprava před testem (rozhraní Unity). */
void setUp(void)
{
    memset(&s_gui, 0, sizeof(s_gui));
    s_draw_about = false;
    s_use_photo = false;
    s_cmt_host = false;
    s_pulses_confirmed = 0;
    s_draw_tape_dialogs = false;
    s_draw_other_modal = false;
    s_cmt_real = false;
    s_cmt_real_open = false;
    s_draw_check = false;
    ui_window_set_global_shortcuts(NULL);
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test, a dočasný soubor. */
void tearDown(void)
{
    if (ImGui::GetCurrentContext()) dw_context_destroy(ImGui::GetCurrentContext());
    cmt_view_test_force_window_shown(-1);
    if (s_extra_path) {
        g_remove(s_extra_path);
        g_free(s_extra_path);
        s_extra_path = NULL;
    }
    if (s_mzf_path) {
        gchar *dir = g_path_get_dirname(s_mzf_path);
        g_remove(s_mzf_path);
        g_rmdir(dir);
        g_free(dir);
        g_free(s_mzf_path);
        s_mzf_path = NULL;
    }
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_about_without_photo);
    RUN_TEST(test_about_esc_closes_link_menu_only);
    RUN_TEST(test_dsk_open_url_failure_keeps_window);
    RUN_TEST(test_about_copyright_year);
    RUN_TEST(test_about_photo_scales);
    RUN_TEST(test_about_first_visible_frame_final_size);
    RUN_TEST(test_dsk_frame_and_footer);
    RUN_TEST(test_cmt_modals_inside_work_area);
    RUN_TEST(test_mzf_warning_without_cmt_window);
    RUN_TEST(test_mzf_warning_centred_after_wrap);
    RUN_TEST(test_cmt_pulses_esc_in_field);
    RUN_TEST(test_mzf_save_as_asks_before_overwrite);
    RUN_TEST(test_mzf_truncate_asks_first);
    RUN_TEST(test_s30_mzf_utf8_path);
    RUN_TEST(test_mzf_buttons_fit_labels);
    RUN_TEST(test_mzf_footer_order_and_keys);
    RUN_TEST(test_pulses_footer_and_enter);
    RUN_TEST(test_unsaved_footer_order);
    RUN_TEST(test_d14_unsaved_note_above_buttons);
    RUN_TEST(test_cmt_tokens_are_shared);
    RUN_TEST(test_cmt_window_frame_keys);
    RUN_TEST(test_cmt_work_area_is_monitor);
    RUN_TEST(test_tape_check_frame_keys);
    RUN_TEST(test_cmt_modals_over_cmt_window);
    RUN_TEST(test_s17_global_file_dialog_over_tool_window);
    RUN_TEST(test_d13_marks_report);
    RUN_TEST(test_d14_cmt_marks_and_size);
    RUN_TEST(test_d13_save_dialog_marks);
    RUN_TEST(test_d13_pulses_marks);
    return UNITY_END();
}
