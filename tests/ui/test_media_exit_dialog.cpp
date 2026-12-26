/**
 * @file test_media_exit_dialog.cpp
 * @brief Ukončení GUI s neuloženými obrazy disket: tok a dialog "Disk images not saved" (rc-save E2c).
 *
 * Skutečné ImGui bez okna SDL a bez rendereru (jako test_media_unsaved_dialog.cpp),
 * skutečná fronta zásahů, skutečná příprava ukončení (media_exit.c) a skutečné
 * mechaniky FDD 0 a Quick Disku s obrazy v dočasném adresáři. Emu vlákno
 * zastupuje device_request_poll(), selhání uložení vložená chyba
 * (generic_driver_test_save_fault()), sdlapp_quit() stub (test počítá volání
 * přes imgui_media_exit_test_quit_count()). Ověřuje se:
 *
 * - bez neuložených změn (a před rozběhem emulace) se končí hned, nic se nezařadí;
 * - dvě neuložitelná média: zavření odloží konec, zařadí jednu přípravu;
 *   opakované zavření během čekání i při otevřeném dialogu nový požadavek
 *   nezaloží; dialog ukáže obě média;
 * - Cancel quit (tlačítko i Esc): konec se nezavolá, emulace se rozběhne,
 *   média zůstanou vložená se změnami; další zavření = nová příprava;
 * - Save as... obou médií (souborový dialog zastupuje test): soubory = paměť,
 *   kolize s originálem jiného média se ohlásí u položky; po vyřízení obou
 *   tlačítko "Quit" (ne "Quit anyway"); konec s konečným rozhodnutím, úklid
 *   pak nic nepřepíše (originály beze změny);
 * - Quit anyway: konec s konečným rozhodnutím, kód se nemění;
 * - Retry po vypnutí chyby: konec bez konečného rozhodnutí, originály uložené;
 * - běžící přehrávání záznamu se nejdřív zastaví (skutečný požadavek
 *   replay_request_stop(), emu vlákno zastupuje replay_on_paused()),
 *   příprava se zařadí až potom; čekání ukazuje modál s Cancel quit;
 * - zastavení přehrávání, které nedopadne ("nothing to stop", přehrávání
 *   dál běží): modál s důvodem, Retry požádá znovu, Cancel quit tok ukončí,
 *   další zavření funguje;
 * - Cancel quit v modálu čekání na Save as: konec se nezavolá, pozdní
 *   výsledek uložení se zahodí;
 * - pokračování dialogu kazety (imgui_media_exit_quit()) bez změn končí hned.
 */

#include <stdio.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"

#include "mztest.h"
extern "C" {
#include "emulator/emulator.h"
#include "device_request.h"
#include "replay.h"
#include "media_unsaved.h"
#include "media_exit.h"
#include "hw-generic/qdisk/qdisk.h"
#include "hw-generic/fdc/fdc.h"
#include "libs/dsk/dsk_tools.h"
#include "libs/generic_driver/generic_driver.h"
#include "libs/generic_driver/memory_driver.h"
#include "libs/sdlapp/sdlapp_paths.h"
}
#include "main.h"
#include "libs/sdlapp/sdlapp.h"

#include "ui-imgui/devices/media_exit_dialog.h"

/** @brief Délka obrazu Quick Disku v testu (64 KiB). */
#define QD_LEN (64u * 1024u)
/** @brief Offset změny v obrazech. */
#define OFF1 4096u

/** @brief Dočasný adresář testu. */
static char *s_root = NULL;
/** @brief Adresář buňky. */
static char *s_dir = NULL;
/** @brief Obraz diskety buňky. */
static char *s_fdd = NULL;
/** @brief Obraz Quick Disku buňky. */
static char *s_qd = NULL;
/** @brief Pořadí buňky. */
static unsigned s_cell = 0;
/** @brief Uložené `connected` řadiče FDC0. */
static unsigned s_saved_fdc_connected;
/** @brief Původní cfg_dir aplikace. */
static char *s_saved_cfg_dir = NULL;
/** @brief Kontext ImGui buňky. */
static ImGuiContext *s_ctx = NULL;

/* ================================================================
 * Soubory a mechaniky (jako tests/peripherals/test_media_exit.c)
 * ================================================================ */

/** @brief Zapíše malý DSK (2 stopy, 16 x 256 B, výplň FFh). */
static void write_test_dsk(const char *path)
{
    st_HANDLER h;
    memset(&h, 0, sizeof(h));
    TEST_ASSERT_NOT_NULL(generic_driver_open_memory(&h, &g_memory_driver_realloc, 1024));
    size_t desc_size = dsk_tools_compute_description_size(1);
    st_DSK_DESCRIPTION *desc = (st_DSK_DESCRIPTION *)g_malloc0(desc_size);
    desc->tracks = 2;
    desc->sides = 1;
    desc->count_rules = 1;
    dsk_tools_assign_description(desc, 0, 0, 16, DSK_SECTOR_SIZE_256, DSK_SEC_ORDER_NORMAL, NULL, 0xFF);
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, dsk_tools_create_image(&h, desc));
    g_free(desc);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const char *)h.spec.memspec.ptr, (gssize)h.spec.memspec.size, NULL));
    generic_driver_close(&h);
}

/** @brief Zapíše obraz Quick Disku (64 KiB, výplň 42h). */
static void write_test_qd(const char *path)
{
    guint8 *buf = (guint8 *)g_malloc(QD_LEN);
    memset(buf, 0x42, QD_LEN);
    TEST_ASSERT_TRUE(g_file_set_contents(path, (const gchar *)buf, QD_LEN, NULL));
    g_free(buf);
}

/** @brief Obsah souboru (g_free). */
static gchar *read_all(const char *path, gsize *len)
{
    gchar *data = NULL;
    TEST_ASSERT_TRUE_MESSAGE(g_file_get_contents(path, &data, len, NULL), path);
    return data;
}

/** @brief Ověří obsah souboru (délka i bajty). */
static void check_same(const char *path, const void *ref, gsize len, const char *what)
{
    gsize got = 0;
    gchar *data = read_all(path, &got);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(len, got, what);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(ref, data, len, what);
    g_free(data);
}

/** @brief Handler diskety FDD 0. */
static st_HANDLER *fdd_h(void) { return &g_fdc[FDC0].drive[0].handler; }
/** @brief Handler Quick Disku. */
static st_HANDLER *qd_h(void) { return &g_qdisk.handler; }

/** @brief Kopie obrazu v paměti (g_free). */
static guint8 *mem_copy(st_HANDLER *h, size_t *len)
{
    *len = h->spec.memspec.size;
    return (guint8 *)g_memdup2(h->spec.memspec.ptr, *len);
}

/** @brief Vloží obrazy do FDD 0 a Quick Disku (CACHED) a změní je v paměti. */
static void insert_both_dirty(void)
{
    write_test_dsk(s_fdd);
    write_test_qd(s_qd);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_mount_dskfile(&g_fdc[FDC0], 0, s_fdd);
    TEST_ASSERT_TRUE(g_fdc[FDC0].drive[0].mounted);
    QDISK_SET_CONNECTED();
    QDISK_SET_TYPE_IMAGE();
    qdisk_set_write_protected(0);
    qdisk_apply_storage_mode_switch("cached");
    (void)qdisk_mount_path(s_qd, 0);
    TEST_ASSERT_TRUE(g_qdisk.handler_valid);
    guint8 v = 0x6A;
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(fdd_h(), OFF1, &v, 1));
    TEST_ASSERT_EQUAL_INT(EXIT_SUCCESS, generic_driver_write(qd_h(), OFF1, &v, 1));
}

/** @brief Mechaniky prázdné, volby výchozí. */
static void media_reset(void)
{
    if (g_qdisk.connected) qdisk_umount();
    qdisk_umount_keep_cfg();
    qdisk_set_write_protected(0);
    qdisk_apply_storage_mode_switch("cached");
    fdc_umount(&g_fdc[FDC0], 0);
    fdc_cfg_set_readonly(&g_fdc[FDC0], 0, 0);
    fdc_cfg_set_storage_mode(&g_fdc[FDC0], 0, "cached");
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

/** @brief Jeden snímek jako main_window.cpp (krok toku a dialog). */
static void frame(void)
{
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    imgui_media_exit_dialog();
    ImGui::EndFrame();
}

/** @brief Emu vlákno provede čekající zásahy, pak dva snímky UI. */
static void poll_and_frames(void)
{
    device_request_poll();
    frame();
    frame();
}

/** @brief Je popup dialogu otevřený (ID nezávislé na překladu)? */
static bool dialog_popup_open(void)
{
    ImGuiContext &g = *ImGui::GetCurrentContext();
    for (int n = 0; n < g.OpenPopupStack.Size; n++) {
        const ImGuiWindow *w = g.OpenPopupStack[n].Window;
        if (w && w->Name && strstr(w->Name, "###media_exit") && !strstr(w->Name, "###media_exit_wait")) return true;
    }
    return false;
}

/**
 * @brief Zavření okna se dvěma neuložitelnými médii až po otevřený dialog.
 * @post Dialog ukazuje FDD 0 a Quick Disk; ve frontě nic nečeká.
 */
static void close_until_dialog(void)
{
    TEST_ASSERT_FALSE_MESSAGE(imgui_media_exit_quit_requested(), "the close is deferred");
    TEST_ASSERT_TRUE(imgui_media_exit_active());
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, device_request_pending(), "one preparation is queued");
    TEST_ASSERT_FALSE_MESSAGE(imgui_media_exit_quit_requested(), "a second close while waiting");
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, device_request_pending(), "a second close does not queue another request");
    poll_and_frames();
    TEST_ASSERT_TRUE_MESSAGE(imgui_media_exit_test_dialog_shown(), "the dialog is shown");
    TEST_ASSERT_TRUE(dialog_popup_open());
    TEST_ASSERT_EQUAL_INT(2, imgui_media_exit_test_item_count());
    TEST_ASSERT_FALSE(imgui_media_exit_quit_requested());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, device_request_pending(), "a close with the dialog open queues nothing");
    TEST_ASSERT_EQUAL_INT(0, imgui_media_exit_test_quit_count());
}

/* ================================================================
 * Kostra buňky
 * ================================================================ */

/** @brief Před buňkou: adresář, profil, prázdné mechaniky, nový kontext ImGui. */
void setUp(void)
{
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    media_exit_clear_final();
    device_request_clear();
    g_replay_mode = REPLAY_MODE_OFF;
    s_saved_fdc_connected = g_fdc[FDC0].connected;
    g_fdc[FDC0].connected = FDC_CONNECTED;
    media_reset();
    s_cell++;
    char name[32];
    snprintf(name, sizeof(name), "c%03u", s_cell);
    g_free(s_dir);
    s_dir = g_build_filename(s_root, name, NULL);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(s_dir, 0755));
    snprintf(name, sizeof(name), "p%03u", s_cell);
    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = g_build_filename(s_root, name, NULL);
    g_free(s_fdd);
    g_free(s_qd);
    s_fdd = g_build_filename(s_dir, "a.dsk", NULL);
    s_qd = g_build_filename(s_dir, "q.mzq", NULL);
    emulator_pause(false);
    g_emulator.pause_reason = EMU_PAUSE_REASON_NONE;
    imgui_media_exit_test_reset();
    imgui_media_exit_test_set_running(true);
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    s_ctx = ctx_create();
}

/** @brief Po buňce: tok zrušený, mechaniky prázdné, kontext zrušený. */
void tearDown(void)
{
    imgui_media_exit_test_reset();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    media_exit_clear_final();
    g_replay_mode = REPLAY_MODE_OFF;
    replay_on_paused(); /* zbylé požadavky přehrávání (zastavení) vyřídit */
    (void)media_exit_cancel();
    device_request_poll();
    st_MEDIA_EXIT_REPORT *r = g_new0(st_MEDIA_EXIT_REPORT, 1);
    (void)media_exit_take_report(r);
    g_free(r);
    st_MEDIA_EXIT_SAVE_AS sa;
    (void)media_exit_take_save_as(&sa);
    emulator_pause(false);
    media_reset();
    g_fdc[FDC0].connected = s_saved_fdc_connected;
    device_request_clear();
    if (s_ctx) ctx_destroy(s_ctx);
    s_ctx = NULL;
}

/* ================================================================
 * Testy
 * ================================================================ */

/** @brief Bez neuložených změn (a před rozběhem emulace) se končí hned; nic se nezařadí. */
void test_nothing_unsaved_quits_now(void)
{
    TEST_ASSERT_TRUE(imgui_media_exit_quit_requested());
    TEST_ASSERT_FALSE(imgui_media_exit_active());
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
    /* pokračování dialogu kazety: sdlapp_quit() hned */
    imgui_media_exit_quit();
    TEST_ASSERT_EQUAL_INT(1, imgui_media_exit_test_quit_count());
    imgui_media_exit_test_reset();
    /* před rozběhem emulace se na emu vlákno nečeká ani se změnami */
    insert_both_dirty();
    imgui_media_exit_test_set_running(false);
    TEST_ASSERT_TRUE(imgui_media_exit_quit_requested());
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
}

/**
 * @brief Dvě neuložitelná média, Cancel quit, další zavření (přejímka, řádek "Zavření okna ...").
 *
 * Po zrušení proces nekončí, emulace se rozběhne a média zůstanou vložená
 * se změnami; další zavření založí novou přípravu a dialog; Esc zruší také.
 */
void test_cancel_then_close_again(void)
{
    insert_both_dirty();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    close_until_dialog();
    TEST_ASSERT_TRUE_MESSAGE(g_emulator.paused, "the emulation stands while the dialog is open");
    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_CANCEL, 0);
    frame();
    TEST_ASSERT_FALSE(imgui_media_exit_active());
    poll_and_frames();
    TEST_ASSERT_FALSE(dialog_popup_open());
    TEST_ASSERT_FALSE_MESSAGE(g_emulator.paused, "cancel resumes the emulation");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, imgui_media_exit_test_quit_count(), "the application keeps running");
    TEST_ASSERT_TRUE(g_fdc[FDC0].drive[0].mounted);
    TEST_ASSERT_TRUE(g_qdisk.handler_valid);
    TEST_ASSERT_TRUE_MESSAGE(media_exit_has_unsaved(), "the changes stay in the media");
    TEST_ASSERT_FALSE(media_exit_is_final());

    /* další zavření: nová příprava, týž dialog; Esc = Cancel quit */
    close_until_dialog();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    frame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    frame();
    TEST_ASSERT_FALSE(imgui_media_exit_active());
    poll_and_frames();
    TEST_ASSERT_FALSE(g_emulator.paused);
    TEST_ASSERT_EQUAL_INT(0, imgui_media_exit_test_quit_count());
}

/**
 * @brief Soubory změněné jiným programem: "Overwrite the file" uloží jen vybrané médium, po obou aplikace skončí.
 */
void test_overwrite_changed_files(void)
{
    insert_both_dirty();
    size_t flen = 0, qlen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    guint8 *qimg = mem_copy(qd_h(), &qlen);
    /* jiný program přepíše oba soubory */
    gchar *foreign = (gchar *)g_malloc(QD_LEN);
    memset(foreign, 0x77, QD_LEN);
    TEST_ASSERT_TRUE(g_file_set_contents(s_fdd, foreign, 5000, NULL));
    TEST_ASSERT_TRUE(g_file_set_contents(s_qd, foreign, QD_LEN, NULL));
    close_until_dialog();
    check_same(s_fdd, foreign, 5000, "FDD file untouched");
    check_same(s_qd, foreign, QD_LEN, "QD file untouched");

    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_OVERWRITE, 0);
    frame();
    poll_and_frames();
    check_same(s_fdd, fimg, flen, "FDD overwritten");
    check_same(s_qd, foreign, QD_LEN, "QD file still untouched");
    TEST_ASSERT_TRUE(imgui_media_exit_test_dialog_shown());
    TEST_ASSERT_EQUAL_INT(1, imgui_media_exit_test_item_count());

    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_OVERWRITE, 0);
    frame();
    poll_and_frames();
    check_same(s_qd, qimg, qlen, "QD overwritten");
    TEST_ASSERT_EQUAL_INT(1, imgui_media_exit_test_quit_count());
    g_free(foreign);
    g_free(fimg);
    g_free(qimg);
}

/**
 * @brief Save as obou médií, kolize ohlášená u položky, "Quit"; úklid pak nic nepřepíše.
 */
void test_save_as_both_then_quit(void)
{
    insert_both_dirty();
    size_t flen = 0, qlen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    guint8 *qimg = mem_copy(qd_h(), &qlen);
    gsize folen = 0, qolen = 0;
    gchar *fo = read_all(s_fdd, &folen);
    gchar *qo = read_all(s_qd, &qolen);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    close_until_dialog();
    TEST_ASSERT_NOT_NULL(strstr(imgui_media_exit_test_quit_label(), "Quit anyway"));

    gchar *f2 = g_build_filename(s_dir, "a-saved.dsk", NULL);
    gchar *q2 = g_build_filename(s_dir, "q-saved.mzq", NULL);
    /* položka 0 = FDD 0 (pořadí výsledku), 1 = Quick Disk */
    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_SAVE_AS, 0);
    frame();
    TEST_ASSERT_FALSE_MESSAGE(imgui_media_exit_test_dialog_shown(), "the dialog gives way to the file chooser");
    imgui_media_exit_test_chooser_finish(f2);
    TEST_ASSERT_EQUAL_INT(1, device_request_pending());
    poll_and_frames();
    TEST_ASSERT_TRUE(imgui_media_exit_test_dialog_shown());
    TEST_ASSERT_EQUAL_STRING(f2, imgui_media_exit_test_saved_as(0));
    check_same(f2, fimg, flen, "FDD saved as");

    /* kolize: Quick Disk do souboru diskety */
    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_SAVE_AS, 1);
    frame();
    imgui_media_exit_test_chooser_finish(s_fdd);
    poll_and_frames();
    TEST_ASSERT_EQUAL_STRING("", imgui_media_exit_test_saved_as(1));
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(imgui_media_exit_test_item_error(1), "another inserted medium"),
                                 imgui_media_exit_test_item_error(1));
    /* zrušený souborový dialog nic nemění */
    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_SAVE_AS, 1);
    frame();
    imgui_media_exit_test_chooser_finish(NULL);
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
    frame();
    TEST_ASSERT_TRUE(imgui_media_exit_test_dialog_shown());

    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_SAVE_AS, 1);
    frame();
    imgui_media_exit_test_chooser_finish(q2);
    poll_and_frames();
    TEST_ASSERT_EQUAL_STRING(q2, imgui_media_exit_test_saved_as(1));
    TEST_ASSERT_EQUAL_STRING_MESSAGE("", imgui_media_exit_test_item_error(1), "the old error is gone");
    check_same(q2, qimg, qlen, "QD saved as");
    TEST_ASSERT_NULL_MESSAGE(strstr(imgui_media_exit_test_quit_label(), "anyway"), imgui_media_exit_test_quit_label());
    TEST_ASSERT_EQUAL_INT(0, imgui_media_exit_test_quit_count());

    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_QUIT, 0);
    frame();
    TEST_ASSERT_EQUAL_INT(1, imgui_media_exit_test_quit_count());
    TEST_ASSERT_TRUE(media_exit_is_final());
    TEST_ASSERT_FALSE_MESSAGE(imgui_media_exit_quit_requested(), "a close after quit does nothing new");
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());

    /* úklid: žádný druhý pokus (vložená chyba vypnutá - originál by se jinak přepsal) */
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    st_MEDIA_EXIT_REPORT *x = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT(0, media_exit_at_exit(x));
    TEST_ASSERT_EQUAL_INT(2, x->discarded);
    fdc_exit();
    qdisk_release();
    check_same(s_fdd, fo, folen, "FDD original not written again");
    check_same(s_qd, qo, qolen, "QD original not written again");
    check_same(f2, fimg, flen, "the saved FDD file stays");
    check_same(q2, qimg, qlen, "the saved QD file stays");
    g_free(x);
    g_free(f2);
    g_free(q2);
    g_free(fo);
    g_free(qo);
    g_free(fimg);
    g_free(qimg);
}

/** @brief Quit anyway: konec s konečným rozhodnutím pro obě média; úklid je neuloží a kód nemění. */
void test_quit_anyway(void)
{
    insert_both_dirty();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    close_until_dialog();
    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_QUIT, 0);
    frame();
    TEST_ASSERT_EQUAL_INT(1, imgui_media_exit_test_quit_count());
    TEST_ASSERT_TRUE(media_exit_is_final());
    st_MEDIA_EXIT_REPORT *x = g_new0(st_MEDIA_EXIT_REPORT, 1);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, media_exit_at_exit(x), "Quit anyway keeps exit code 0");
    TEST_ASSERT_EQUAL_INT(2, x->discarded);
    g_free(x);
}

/** @brief Retry po vypnutí chyby: vše uloženo, konec bez konečného rozhodnutí, originály = paměť. */
void test_retry_after_fix(void)
{
    insert_both_dirty();
    size_t flen = 0, qlen = 0;
    guint8 *fimg = mem_copy(fdd_h(), &flen);
    guint8 *qimg = mem_copy(qd_h(), &qlen);
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    close_until_dialog();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_NONE, 0);
    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_RETRY, 0);
    frame();
    TEST_ASSERT_EQUAL_INT(1, device_request_pending());
    poll_and_frames();
    TEST_ASSERT_EQUAL_INT(1, imgui_media_exit_test_quit_count());
    TEST_ASSERT_FALSE(media_exit_is_final());
    TEST_ASSERT_TRUE_MESSAGE(g_emulator.paused, "Retry keeps the pause until the end");
    check_same(s_fdd, fimg, flen, "FDD saved by Retry");
    check_same(s_qd, qimg, qlen, "QD saved by Retry");
    g_free(fimg);
    g_free(qimg);
}

/** @brief Retry s trvající chybou: nová příprava, dialog znovu, konec se nevolá. */
void test_retry_still_failing(void)
{
    insert_both_dirty();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    close_until_dialog();
    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_RETRY, 0);
    frame();
    TEST_ASSERT_FALSE(imgui_media_exit_test_dialog_shown());
    poll_and_frames();
    TEST_ASSERT_TRUE(imgui_media_exit_test_dialog_shown());
    TEST_ASSERT_EQUAL_INT(2, imgui_media_exit_test_item_count());
    TEST_ASSERT_EQUAL_INT(0, imgui_media_exit_test_quit_count());
}

/** @brief Přehrávání záznamu: nejdřív zastavit, příprava až po jeho konci; mezitím modál čekání. */
void test_replay_stopped_first(void)
{
    insert_both_dirty();
    g_replay_mode = REPLAY_MODE_PLAYING;
    TEST_ASSERT_FALSE(imgui_media_exit_quit_requested());
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, device_request_pending(), "no preparation while the playback runs");
    frame();
    TEST_ASSERT_TRUE_MESSAGE(imgui_media_exit_test_waiting(), "the wait modal is shown while stopping");
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
    TEST_ASSERT_FALSE(imgui_media_exit_quit_requested());
    g_replay_mode = REPLAY_MODE_OFF; /* přehrávání skončilo, hostitelská média zpět */
    frame();
    TEST_ASSERT_EQUAL_INT(1, device_request_pending());
    poll_and_frames();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, imgui_media_exit_test_quit_count(), "saved, quit");
}

/** @brief Zastavení přehrávání nedopadne: modál s důvodem, Retry, Cancel quit; tok neuvázne. */
void test_replay_stop_fails(void)
{
    insert_both_dirty();
    g_replay_mode = REPLAY_MODE_PLAYING; /* modul replay nic nepřehrává: "nothing to stop" */
    TEST_ASSERT_FALSE(imgui_media_exit_quit_requested());
    frame();
    TEST_ASSERT_TRUE(imgui_media_exit_test_waiting());
    TEST_ASSERT_EQUAL_STRING("", imgui_media_exit_test_replay_error());
    replay_on_paused(); /* emu vlákno vyřídí zastavení */
    frame();
    TEST_ASSERT_NOT_NULL_MESSAGE(strstr(imgui_media_exit_test_replay_error(), "nothing to stop"),
                                 imgui_media_exit_test_replay_error());
    TEST_ASSERT_TRUE_MESSAGE(imgui_media_exit_test_waiting(), "the error is shown in the modal");
    TEST_ASSERT_FALSE(imgui_media_exit_test_dialog_shown());
    TEST_ASSERT_EQUAL_INT(0, device_request_pending());
    frame();
    TEST_ASSERT_TRUE_MESSAGE(imgui_media_exit_active(), "the flow waits for the user, no new request");

    /* Retry: nový požadavek zastavení, chyba se zapomene, pak znovu chyba */
    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_RETRY, 0);
    frame();
    TEST_ASSERT_EQUAL_STRING("", imgui_media_exit_test_replay_error());
    replay_on_paused();
    frame();
    frame();
    TEST_ASSERT_NOT_NULL(strstr(imgui_media_exit_test_replay_error(), "nothing to stop"));

    /* Cancel quit: tok skončí, nic se neukončí */
    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_CANCEL, 0);
    frame();
    TEST_ASSERT_FALSE(imgui_media_exit_active());
    TEST_ASSERT_EQUAL_INT(0, imgui_media_exit_test_quit_count());
    device_request_poll();

    /* další zavření po skončení přehrávání: obvyklý tok, uloží a skončí */
    g_replay_mode = REPLAY_MODE_OFF;
    TEST_ASSERT_FALSE(imgui_media_exit_quit_requested());
    poll_and_frames();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, imgui_media_exit_test_quit_count(), "saved, quit");
}

/** @brief Cancel quit v modálu čekání na Save as: konec se nezavolá, pozdní výsledek se zahodí. */
void test_cancel_while_saving_as(void)
{
    insert_both_dirty();
    generic_driver_test_save_fault(GENERIC_DRIVER_SAVE_PHASE_ORIG_OPEN, -1);
    close_until_dialog();
    gchar *f2 = g_build_filename(s_dir, "a-late.dsk", NULL);
    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_SAVE_AS, 0);
    frame();
    imgui_media_exit_test_chooser_finish(f2);
    TEST_ASSERT_EQUAL_INT(1, device_request_pending());
    frame();
    TEST_ASSERT_TRUE_MESSAGE(imgui_media_exit_test_waiting(), "the wait modal is shown while saving");
    imgui_media_exit_test_pick(MEDIA_EXIT_TEST_PICK_CANCEL, 0);
    frame();
    TEST_ASSERT_FALSE(imgui_media_exit_active());
    TEST_ASSERT_FALSE(imgui_media_exit_test_waiting());
    device_request_poll(); /* Save as doběhne, pak zrušení */
    frame();
    frame();
    TEST_ASSERT_FALSE_MESSAGE(imgui_media_exit_active(), "the late result does not reopen the dialog");
    TEST_ASSERT_EQUAL_INT(0, imgui_media_exit_test_quit_count());
    TEST_ASSERT_FALSE_MESSAGE(g_emulator.paused, "the pause from the request is undone");
    g_free(f2);
}

/**
 * @brief Vstup testu (mztest).
 * @param argc Počet argumentů.
 * @param argv Argumenty.
 * @return Počet selhaných testů Unity.
 */
int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s_root = g_dir_make_tmp("mztest-mexitdlg-XXXXXX", NULL);
    if (!s_root) return 1;
    s_saved_cfg_dir = g_strdup(g_sdlapp->paths->cfg_dir);

    UNITY_BEGIN();
    RUN_TEST(test_nothing_unsaved_quits_now);
    RUN_TEST(test_cancel_then_close_again);
    RUN_TEST(test_overwrite_changed_files);
    RUN_TEST(test_save_as_both_then_quit);
    RUN_TEST(test_quit_anyway);
    RUN_TEST(test_retry_after_fix);
    RUN_TEST(test_retry_still_failing);
    RUN_TEST(test_replay_stopped_first);
    RUN_TEST(test_replay_stop_fails);
    RUN_TEST(test_cancel_while_saving_as);
    int result = UNITY_END();

    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = s_saved_cfg_dir;
    s_saved_cfg_dir = NULL;
    /* úklid dočasného adresáře (kopie, uložené soubory) */
    gchar *cmd_dir = s_root;
    GDir *top = g_dir_open(cmd_dir, 0, NULL);
    if (top) {
        const gchar *n;
        while ((n = g_dir_read_name(top)) != NULL) {
            gchar *sub = g_build_filename(cmd_dir, n, NULL);
            GDir *dd = g_dir_open(sub, 0, NULL);
            if (dd) {
                const gchar *m;
                while ((m = g_dir_read_name(dd)) != NULL) {
                    gchar *f = g_build_filename(sub, m, NULL);
                    GDir *d3 = g_dir_open(f, 0, NULL);
                    if (d3) {
                        const gchar *k;
                        while ((k = g_dir_read_name(d3)) != NULL) {
                            gchar *ff = g_build_filename(f, k, NULL);
                            g_remove(ff);
                            g_free(ff);
                        }
                        g_dir_close(d3);
                        g_rmdir(f);
                    } else {
                        g_remove(f);
                    }
                    g_free(f);
                }
                g_dir_close(dd);
                g_rmdir(sub);
            } else {
                g_remove(sub);
            }
            g_free(sub);
        }
        g_dir_close(top);
    }
    g_rmdir(s_root);
    g_free(s_root);
    g_free(s_dir);
    g_free(s_fdd);
    g_free(s_qd);
    mztest_teardown();
    return result;
}
