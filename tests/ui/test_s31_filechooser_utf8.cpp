/**
 * @file   test_s31_filechooser_utf8.cpp
 * @brief  Testy kroku S31: souborový dialog (ImGuiFileDialog) v adresáři s diakritikou v cestě.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení (jako
 * test_s28_filechooser.cpp). Dialog čte skutečný dočasný adresář
 * `mztest_s31_pásky-ř_N` se soubory `díl-č.mzf` (5 bajtů), `a.mzf`
 * a podadresářem `složka-ž` (v něm `uvnitř-ů.mzf`). Klik do seznamu
 * nahrazuje přímé volání IGFD::FileManager::SelectOrDeselectFileName(),
 * vstup do adresáře IGFD::FileManager::SelectDirectory() (totéž volá
 * dvojklik na řádek adresáře), tlačítko OK imgui_filechooser_finish().
 *
 * Každý test běží ve dvou locale CRT: jako emulátor po i18n_init()
 * (setlocale(LC_ALL, "") z libintl) a "C" (tak běží CRT s LC_ALL=C; bez
 * LANG a LC_* je CRT v kódové stránce ANSI, ne v UTF-8). Dialog dostává
 * i vrací cesty v UTF-8 (ImGui, obal baseui_filechooser):
 *  - seznam souborů a adresářů s diakritikou, velikost souboru
 *    (dirent: opendir() a readdir(), stat()),
 *  - vstup do podadresáře s diakritikou,
 *  - IsFileExist() a IsDirectoryExist() (potvrzení přepsání u ukládacích
 *    dialogů, existence adresáře),
 *  - obal dialogu vrátí vybranou celou cestu v UTF-8 a soubor jde otevřít.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <libintl.h>    /* setlocale = libintl_setlocale, stejně jako i18n_init() */
#include <locale.h>

#include <string>
#include <vector>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include "libs/igfd/ImGuiFileDialog.h"

extern "C" {
#include "mztest.h"
#include "unity.h"
}

#include "baseui/baseui_filechooser.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"

/** @brief UI globál, který jinak vytváří sdlapp_imgui_video.cpp. */
static MyImGui s_gui;
MyImGui *g_gui = &s_gui;

/** @brief Počet locale, ve kterých běží každý test. */
#define S31_LOCALES 2
/** @brief Locale testů: "" = jako emulátor po i18n_init(), "C" = CRT bez UTF-8. */
static const char *const s_locales[S31_LOCALES] = {"", "C"};

/** @brief Jméno souboru s diakritikou (5 bajtů obsahu). */
#define S31_FILE "díl-č.mzf"
/** @brief Jméno souboru bez diakritiky. */
#define S31_FILE_ASCII "a.mzf"
/** @brief Jméno podadresáře s diakritikou. */
#define S31_SUBDIR "složka-ž"
/** @brief Jméno souboru v podadresáři. */
#define S31_SUBFILE "uvnitř-ů.mzf"
/** @brief Klíč dialogu testů igfd. */
#define S31_KEY "S31Dlg"

/* ================================================================
 * Přístup k vnitřku dialogu
 * ================================================================ */

/**
 * @brief Přístup k chráněnému IGFD::FileDialog::m_FileDialogInternal (jen testy).
 *
 * Ukazatel na člen se bere v kontextu odvozené třídy, kde je chráněný člen
 * přístupný; použije se pak na libovolnou instanci IGFD::FileDialog.
 */
struct S31Peek : IGFD::FileDialog {
    /** @brief Ukazatel na člen m_FileDialogInternal. */
    static IGFD::FileDialogInternal IGFD::FileDialog::*member(void)
    {
        return &S31Peek::m_FileDialogInternal;
    }
};

/** @brief Vnitřní stav dialogu @p d. */
static IGFD::FileDialogInternal &s31_internal(IGFD::FileDialog *d)
{
    return d->*S31Peek::member();
}

/* ================================================================
 * Kontext ImGui, locale a dočasný adresář
 * ================================================================ */

/** @brief Testovací kontext ImGui. */
static ImGuiContext *s_ctx = NULL;
/** @brief Dočasný adresář s diakritikou (g_free). */
static char *s_dir = NULL;

/** @brief Vytvoří kontext ImGui bez okna a bez rendereru (písmo ImGui). */
static void s31_context_create(void)
{
    s_ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(1600.0f, 1000.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();
}

/** @brief Zruší kontext z s31_context_create(). */
static void s31_context_destroy(void)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ImGui::DestroyContext(s_ctx);
    s_ctx = NULL;
}

/**
 * @brief Nastaví locale testu a vypíše, co CRT nastavilo.
 * @param k Index do s_locales.
 */
static void s31_use_locale(int k)
{
    const char *loc = setlocale(LC_ALL, s_locales[k]);
    printf("locale '%s' -> %s\n", s_locales[k], loc ? loc : "(null)");
}

/** @brief Cesta v dočasném adresáři (g_free). @param a První část. @param b Druhá část nebo NULL. */
static char *s31_path(const char *a, const char *b)
{
    return g_build_filename(s_dir, a, b, NULL);
}

/** @brief Cesta se zpětnými lomítky a bez koncového oddělovače (porovnání cest dialogu a GLib). */
static std::string s31_norm(const std::string &p)
{
    std::string s = p;
    for (char &c : s) {
        if (c == '/') c = '\\';
    }
    while (s.size() > 3 && s.back() == '\\') s.pop_back();
    return s;
}

/** @brief Založí dočasný adresář s diakritikou a soubory. */
static void s31_dir_create(void)
{
    char *name = g_strdup_printf("mztest_s31_pásky-ř_%u", (unsigned)g_random_int());
    s_dir = g_build_filename(g_get_tmp_dir(), name, NULL);
    g_free(name);
    char *sub = s31_path(S31_SUBDIR, NULL);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir_with_parents(sub, 0755));
    g_free(sub);
    char *p = s31_path(S31_FILE, NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(p, "abcde", 5, NULL));
    g_free(p);
    p = s31_path(S31_FILE_ASCII, NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(p, "x", 1, NULL));
    g_free(p);
    p = s31_path(S31_SUBDIR, S31_SUBFILE);
    TEST_ASSERT_TRUE(g_file_set_contents(p, "y", 1, NULL));
    g_free(p);
}

/** @brief Smaže dočasný adresář. */
static void s31_dir_remove(void)
{
    if (!s_dir) return;
    char *p = s31_path(S31_SUBDIR, S31_SUBFILE);
    g_remove(p);
    g_free(p);
    p = s31_path(S31_SUBDIR, NULL);
    g_rmdir(p);
    g_free(p);
    p = s31_path(S31_FILE, NULL);
    g_remove(p);
    g_free(p);
    p = s31_path(S31_FILE_ASCII, NULL);
    g_remove(p);
    g_free(p);
    g_rmdir(s_dir);
    g_free(s_dir);
    s_dir = NULL;
}

/* ================================================================
 * Dialog
 * ================================================================ */

extern "C" void imgui_file_chooser_window(void);

/** @brief Vykreslí dialog @p d (sdílenou instanci jako aplikace, samostatnou přímo). */
static void s31_draw(IGFD::FileDialog *d)
{
    if (d == ImGuiFileDialog::Instance())
        imgui_file_chooser_window();
    else
        d->Display(S31_KEY);
}

/** @brief Jeden snímek s dialogem @p d. */
static void s31_frame(IGFD::FileDialog *d)
{
    ImGui::NewFrame();
    s31_draw(d);
    ImGui::EndFrame();
}

/** @brief Řádek seznamu (soubor nebo adresář) se jménem @p name; NULL = není. */
static std::shared_ptr<IGFD::FileInfos> s31_row(IGFD::FileDialog *d, const char *name)
{
    IGFD::FileManager &fm = s31_internal(d).fileManager;
    for (size_t i = 0; i < fm.GetFilteredListSize(); i++) {
        auto f = fm.GetFilteredFileAt(i);
        if (f && f->fileNameExt == name) return f;
    }
    return nullptr;
}

/** @brief Jména řádků seznamu oddělená čárkou (výpis při selhání). */
static std::string s31_listing(IGFD::FileDialog *d)
{
    IGFD::FileManager &fm = s31_internal(d).fileManager;
    std::string s;
    for (size_t i = 0; i < fm.GetFilteredListSize(); i++) {
        auto f = fm.GetFilteredFileAt(i);
        if (!f) continue;
        if (!s.empty()) s += ",";
        s += f->fileNameExt;
    }
    return s;
}

/** @brief Otevře samostatný dialog @p d nad dočasným adresářem a nakreslí tři snímky. */
static void s31_open(IGFD::FileDialog *d)
{
    IGFD::FileDialogConfig cfg;
    cfg.path = s_dir;
    cfg.countSelectionMax = 1;
    cfg.flags = ImGuiFileDialogFlags_DontShowHiddenFiles;
    d->OpenDialog(S31_KEY, "S31", ".mzf", cfg);
    for (int i = 0; i < 3; i++) s31_frame(d);
}

/*
 * Dialog otevře adresář s diakritikou: aktuální cesta, soubory a podadresář s diakritikou, velikost souboru.
 */
void test_s31_igfd_lists_utf8_dir(void)
{
    for (int k = 0; k < S31_LOCALES; k++) {
        s31_use_locale(k);
        IGFD::FileDialog d;
        s31_open(&d);
        const std::string cur = d.GetCurrentPath();
        printf("  current path '%s', listing [%s]\n", cur.c_str(), s31_listing(&d).c_str());
        TEST_ASSERT_EQUAL_STRING_MESSAGE(s31_norm(s_dir).c_str(), s31_norm(cur).c_str(), "the dialog opened the directory");
        auto f = s31_row(&d, S31_FILE);
        TEST_ASSERT_NOT_NULL_MESSAGE(f.get(), "the dialog lists " S31_FILE);
        TEST_ASSERT_TRUE_MESSAGE(f->fileType.isFile(), S31_FILE " is a file");
        TEST_ASSERT_EQUAL_UINT_MESSAGE(5, (unsigned)f->fileSize, "the size of " S31_FILE);
        TEST_ASSERT_NOT_NULL_MESSAGE(s31_row(&d, S31_FILE_ASCII).get(), "the dialog lists " S31_FILE_ASCII);
        auto sub = s31_row(&d, S31_SUBDIR);
        TEST_ASSERT_NOT_NULL_MESSAGE(sub.get(), "the dialog lists the directory " S31_SUBDIR);
        TEST_ASSERT_TRUE_MESSAGE(sub->fileType.isDir(), S31_SUBDIR " is a directory");
        d.Close();
    }
}

/*
 * Vstup do podadresáře s diakritikou (jako dvojklik na řádek adresáře): seznam jeho souborů.
 */
void test_s31_igfd_enter_utf8_subdir(void)
{
    for (int k = 0; k < S31_LOCALES; k++) {
        s31_use_locale(k);
        IGFD::FileDialog d;
        s31_open(&d);
        auto sub = s31_row(&d, S31_SUBDIR);
        TEST_ASSERT_NOT_NULL_MESSAGE(sub.get(), "the dialog lists the directory " S31_SUBDIR);
        IGFD::FileDialogInternal &in = s31_internal(&d);
        ImGui::NewFrame();
        s31_draw(&d);
        const bool entered = in.fileManager.SelectDirectory(sub);
        if (entered) in.fileManager.OpenCurrentPath(in);
        ImGui::EndFrame();
        s31_frame(&d);
        char *want = s31_path(S31_SUBDIR, NULL);
        printf("  entered %d, current path '%s', listing [%s]\n", (int)entered, d.GetCurrentPath().c_str(),
               s31_listing(&d).c_str());
        TEST_ASSERT_TRUE_MESSAGE(entered, "the directory " S31_SUBDIR " can be opened");
        TEST_ASSERT_EQUAL_STRING(s31_norm(want).c_str(), s31_norm(d.GetCurrentPath()).c_str());
        TEST_ASSERT_NOT_NULL_MESSAGE(s31_row(&d, S31_SUBFILE).get(), "the dialog lists " S31_SUBFILE);
        g_free(want);
        d.Close();
    }
}

/*
 * Souborový systém dialogu: IsFileExist() (potvrzení přepsání) a IsDirectoryExist() s cestou s diakritikou.
 */
void test_s31_igfd_exists_utf8(void)
{
    for (int k = 0; k < S31_LOCALES; k++) {
        s31_use_locale(k);
        IGFD::FileDialog d;
        s31_open(&d);
        IGFD::IFileSystem *fs = s31_internal(&d).fileManager.GetFileSystemInstance();
        TEST_ASSERT_NOT_NULL(fs);
        char *file = s31_path(S31_FILE, NULL);
        const bool file_ok = fs->IsFileExist(file);
        const bool dir_ok = fs->IsDirectoryExist(s_dir);
        printf("  IsFileExist %d, IsDirectoryExist %d\n", (int)file_ok, (int)dir_ok);
        TEST_ASSERT_TRUE_MESSAGE(file_ok, "IsFileExist(" S31_FILE ")");
        TEST_ASSERT_TRUE_MESSAGE(dir_ok, "IsDirectoryExist(directory with diacritics)");
        g_free(file);
        d.Close();
    }
}

/* ================================================================
 * Obal dialogu: baseui_filechooser_open_file()
 * ================================================================ */

/**
 * @brief Jeden snímek samostatného dialogu v okně 900 x 500.
 * @param d Dialog otevřený s klíčem S31_KEY.
 */
static void s31_frame_sized(IGFD::FileDialog *d)
{
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(900.0f, 500.0f));
    d->Display(S31_KEY);
    ImGui::EndFrame();
}

/*
 * Poslední řádek dlouhého výpisu jde doscrollovat a vybrat. Se stylem aplikace (uikit: ItemSpacing.y 2,
 * CellPadding.y 2) je řádek tabulky vyšší než GetTextLineHeightWithSpacing(); clipper s touto pevnou výškou
 * spočítal obsah kratší a konec výpisu zůstal pod hranou. Výpis se posune na konec jako tahem posuvníku
 * a klik těsně nad dolní hranou seznamu musí vybrat poslední soubor.
 */
void test_s31_igfd_last_row_reachable(void)
{
    enum { COUNT = 60 };
    GError *err = NULL;
    char *dir = g_dir_make_tmp("mztest_s31_rows_XXXXXX", &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(dir, err ? err->message : "g_dir_make_tmp");
    bool created = true;
    for (int i = 0; i < COUNT; i++) {
        char name[16];
        snprintf(name, sizeof(name), "f%02d.mzf", i);
        char *p = g_build_filename(dir, name, NULL);
        created = created && g_file_set_contents(p, "x", 1, NULL);
        g_free(p);
    }

    ImGuiStyle &style = ImGui::GetStyle();
    const ImGuiStyle style_saved = style;
    style.ItemSpacing.y = 2.0f;
    style.CellPadding.y = 2.0f;
    ImGuiIO &io = ImGui::GetIO();
    io.DeltaTime = 1.0f / 60.0f;

    IGFD::FileDialog d;
    IGFD::FileDialogConfig cfg;
    cfg.path = dir;
    cfg.countSelectionMax = 1;
    d.OpenDialog(S31_KEY, "S31", ".mzf", cfg);
    for (int i = 0; i < 5; i++) s31_frame_sized(&d);

    /* tabulka výpisu souborů: aktivní tabulka s nejdelším posunem */
    ImGuiContext &g = *GImGui;
    ImGuiTable *table = NULL;
    for (int i = 0; i < g.Tables.GetMapSize(); i++) {
        ImGuiTable *t = g.Tables.TryGetMapData(i);
        if (!t || !t->InnerWindow || t->LastFrameActive < g.FrameCount - 1) continue;
        if (!table || t->InnerWindow->ScrollMax.y > table->InnerWindow->ScrollMax.y) table = t;
    }
    const float scroll_max = table ? table->InnerWindow->ScrollMax.y : 0.0f;
    std::string got;
    if (table && scroll_max > 0.0f) {
        ImGuiWindow *list = table->InnerWindow;
        /* opakovaně: obsah se může ještě dopočítat */
        for (int i = 0; i < 30; i++) {
            ImGui::SetScrollY(list, list->ScrollMax.y);
            s31_frame_sized(&d);
        }
        const float x = table->WorkRect.Min.x + 40.0f;
        const float bottom = list->InnerClipRect.Max.y;
        for (float dy = 2.0f; dy < 40.0f && got.empty(); dy += 3.0f) {
            io.AddMousePosEvent(x, bottom - dy);
            s31_frame_sized(&d);
            io.AddMouseButtonEvent(0, true);
            s31_frame_sized(&d);
            io.AddMouseButtonEvent(0, false);
            s31_frame_sized(&d);
            for (const auto &sel : d.GetSelection()) got = sel.first;
            for (int i = 0; i < 40; i++) s31_frame_sized(&d); /* ať další klik není dvojklik */
        }
    }
    d.Close();
    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    s31_frame(&d);
    style = style_saved;

    for (int i = 0; i < COUNT; i++) {
        char name[16];
        snprintf(name, sizeof(name), "f%02d.mzf", i);
        char *p = g_build_filename(dir, name, NULL);
        g_remove(p);
        g_free(p);
    }
    g_rmdir(dir);
    g_free(dir);

    TEST_ASSERT_TRUE_MESSAGE(created, "files created");
    TEST_ASSERT_NOT_NULL_MESSAGE(table, "file list table");
    TEST_ASSERT_TRUE_MESSAGE(scroll_max > 0.0f, "the list needs scrolling");
    TEST_ASSERT_EQUAL_STRING("f59.mzf", got.c_str());
}

/** @brief Dialog předaný posledním callbackem obalu. */
static baseui_fchooser_t *s_cb_fch = NULL;
/** @brief Počet volání callbacku obalu. */
static int s_cb_count = 0;

/** @brief Callback obalu: zapamatuje dialog. */
static void s31_fch_cb(baseui_fchooser_t *fch)
{
    s_cb_fch = fch;
    s_cb_count++;
}

/*
 * Obal dialogu vrátí po výběru souboru s diakritikou jeho celou cestu v UTF-8 a soubor jde otevřít.
 */
void test_s31_fchooser_returns_utf8_path(void)
{
    for (int k = 0; k < S31_LOCALES; k++) {
        s31_use_locale(k);
        baseui_fchooser_t *fch = baseui_filechooser_open_file(BASEUI_FCHOOSER_CAT_CMT, "S31", ".mzf", s_dir, NULL, NULL,
                                                              s31_fch_cb, NULL);
        TEST_ASSERT_NOT_NULL(fch);
        IGFD::FileDialog *d = ImGuiFileDialog::Instance();
        TEST_ASSERT_TRUE_MESSAGE(d->IsOpened(), "the wrapper opened the file dialog");
        for (int i = 0; i < 3; i++) s31_frame(d);
        auto f = s31_row(d, S31_FILE);
        printf("  listing [%s]\n", s31_listing(d).c_str());
        if (!f) {
            ImGui::NewFrame();
            s31_draw(d);
            imgui_filechooser_finish(false);
            ImGui::EndFrame();
            s31_frame(d);
            if (s_cb_fch) baseui_filechooser_destroy(s_cb_fch);
            s_cb_fch = NULL;
            TEST_FAIL_MESSAGE("the dialog lists " S31_FILE);
        }
        ImGui::NewFrame();
        s31_draw(d);
        s31_internal(d).fileManager.SelectOrDeselectFileName(s31_internal(d), f);
        ImGui::EndFrame();
        s31_frame(d);
        s_cb_fch = NULL;
        s_cb_count = 0;
        ImGui::NewFrame();
        s31_draw(d);
        imgui_filechooser_finish(true);
        ImGui::EndFrame();
        s31_frame(d);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_cb_count, "the callback runs once");
        TEST_ASSERT_EQUAL_PTR(fch, s_cb_fch);
        TEST_ASSERT_EQUAL_INT(BASEUI_FCHOOSER_STATE_CLOSED_OK, s_cb_fch->state);
        char *want = s31_path(S31_FILE, NULL);
        const char *got = s_cb_fch->selected_filePathName ? s_cb_fch->selected_filePathName : "(null)";
        printf("  selected_filePathName '%s'\n", got);
        TEST_ASSERT_EQUAL_STRING(s31_norm(want).c_str(), s31_norm(got).c_str());
        FILE *fp = g_fopen(got, "rb");
        TEST_ASSERT_NOT_NULL_MESSAGE(fp, "the returned path opens (g_fopen)");
        char buf[8] = {0};
        TEST_ASSERT_EQUAL_UINT(5, (unsigned)fread(buf, 1, sizeof(buf), fp));
        fclose(fp);
        TEST_ASSERT_EQUAL_STRING("abcde", buf);
        g_free(want);
        baseui_filechooser_destroy(s_cb_fch);
        s_cb_fch = NULL;
    }
}

void setUp(void)
{
}

void tearDown(void)
{
}

int main(int argc, char *argv[])
{
    mztest_parse_args(argc, argv);
    mztest_init();
    s31_context_create();
    s31_dir_create();

    UNITY_BEGIN();
    RUN_TEST(test_s31_igfd_lists_utf8_dir);
    RUN_TEST(test_s31_igfd_enter_utf8_subdir);
    RUN_TEST(test_s31_igfd_exists_utf8);
    RUN_TEST(test_s31_igfd_last_row_reachable);
    RUN_TEST(test_s31_fchooser_returns_utf8_path);
    int result = UNITY_END();

    setlocale(LC_ALL, "C");
    s31_dir_remove();
    s31_context_destroy();
    mztest_teardown();
    return result;
}
