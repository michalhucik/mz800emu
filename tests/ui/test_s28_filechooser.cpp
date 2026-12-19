/**
 * @file   test_s28_filechooser.cpp
 * @brief  Testy kroku S28: pořadí výběru souborů v ImGuiFileDialog a otevření více souborů obalem dialogu.
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení.
 * Dialog čte skutečný dočasný adresář se soubory a.mzf, b.mzf, c.mzf.
 * Kliknutí do seznamu souborů nahrazuje přímé volání
 * IGFD::FileManager::SelectOrDeselectFileName() (totéž volá klik na řádek)
 * se stisknutým Ctrl nebo Shift ve vstupu ImGui; Ctrl+A nahrazuje
 * IGFD::FileManager::SelectAllFileNames() (totéž volá klávesa).
 *
 * - igfd: GetSelectionOrdered() vrací výběr v pořadí klikání, odebrání
 *   a nové přidání souboru ho zařadí na konec, rozsah (Shift) a Ctrl+A
 *   v pořadí, jak dialog soubory zobrazuje; GetSelection() zůstává podle
 *   jména; pole File Name po odznačení nese jméno zbylého souboru (bez
 *   výběru je prázdné) a změna složky výběr smaže; cesty výběru mají jeden
 *   oddělovač, i když jím adresář už končí; dvojklik myší na složku do ní jen
 *   vstoupí a řádek pod kurzorem v novém výpisu neotevře;
 *   jména se znaky '%' a '##' se zobrazí celá a řádky s nimi jdou vybrat;
 *   Shift+klik bez začátku rozsahu v seznamu vybere jen kliknutý řádek;
 *   Ctrl+A v textovém poli výběr řádků nemění, jinde označí soubory bez složek;
 * - obal dialogu (baseui_filechooser): otevření jednoho souboru beze změny
 *   (countSelectionMax 1, selected_paths NULL), otevření více souborů
 *   (countSelectionMax 0, selected_paths v pořadí výběru, první položka
 *   i v selected_filePathName).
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

#include <set>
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

/* ================================================================
 * Přístup k vnitřku dialogu
 * ================================================================ */

/**
 * @brief Přístup k chráněnému IGFD::FileDialog::m_FileDialogInternal (jen testy).
 *
 * Ukazatel na člen se bere v kontextu odvozené třídy, kde je chráněný člen
 * přístupný; použije se pak na libovolnou instanci IGFD::FileDialog.
 */
struct S28Peek : IGFD::FileDialog {
    /** @brief Ukazatel na člen m_FileDialogInternal. */
    static IGFD::FileDialogInternal IGFD::FileDialog::*member(void)
    {
        return &S28Peek::m_FileDialogInternal;
    }
};

/** @brief Vnitřní stav dialogu @p d. */
static IGFD::FileDialogInternal &s28_internal(IGFD::FileDialog *d)
{
    return d->*S28Peek::member();
}

/* ================================================================
 * Kontext ImGui a dočasný adresář
 * ================================================================ */

/** @brief Testovací kontext ImGui. */
static ImGuiContext *s_ctx = NULL;
/** @brief Dočasný adresář se soubory a.mzf, b.mzf, c.mzf (g_free). */
static char *s_dir = NULL;

/** @brief Vytvoří kontext ImGui bez okna a bez rendereru (písmo ImGui). */
static void s28_context_create(void)
{
    s_ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(1600.0f, 1000.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();
}

/** @brief Zruší kontext z s28_context_create(). */
static void s28_context_destroy(void)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ImGui::DestroyContext(s_ctx);
    s_ctx = NULL;
}

/** @brief Celá cesta souboru @p name v dočasném adresáři (g_free). */
static char *s28_path(const char *name)
{
    return g_build_filename(s_dir, name, NULL);
}

/** @brief Založí dočasný adresář se třemi soubory. */
static void s28_dir_create(void)
{
    GError *err = NULL;
    s_dir = g_dir_make_tmp("mztest_s28_fch_XXXXXX", &err);
    TEST_ASSERT_NOT_NULL_MESSAGE(s_dir, err ? err->message : "g_dir_make_tmp");
    const char *names[] = {"a.mzf", "b.mzf", "c.mzf"};
    for (const char *n : names) {
        char *p = s28_path(n);
        TEST_ASSERT_TRUE(g_file_set_contents(p, "x", 1, NULL));
        g_free(p);
    }
}

/** @brief Smaže dočasný adresář. */
static void s28_dir_remove(void)
{
    if (!s_dir) return;
    const char *names[] = {"a.mzf", "b.mzf", "c.mzf"};
    for (const char *n : names) {
        char *p = s28_path(n);
        g_remove(p);
        g_free(p);
    }
    g_rmdir(s_dir);
    g_free(s_dir);
    s_dir = NULL;
}

/* ================================================================
 * Samostatná instance dialogu (igfd)
 * ================================================================ */

/** @brief Klíč dialogu testů igfd. */
#define S28_KEY "S28Dlg"

extern "C" void imgui_file_chooser_window(void);

/**
 * @brief Vykreslí dialog @p d v právě běžícím snímku.
 *
 * Sdílenou instanci aplikace (ImGuiFileDialog::Instance()) kreslí jako
 * aplikace imgui_file_chooser_window() (modál obalu), samostatnou instanci
 * testu přímo IGFD::FileDialog::Display().
 */
static void s28_draw(IGFD::FileDialog *d)
{
    if (!d) return;
    if (d == ImGuiFileDialog::Instance())
        imgui_file_chooser_window();
    else
        d->Display(S28_KEY);
}

/** @brief Jeden snímek s dialogem @p d (vykreslí ho, při prvním snímku načte adresář). */
static void s28_frame(IGFD::FileDialog *d)
{
    ImGui::NewFrame();
    s28_draw(d);
    ImGui::EndFrame();
}

/** @brief Řádky souborů (bez adresářů a "..") v pořadí, jak je dialog zobrazuje. */
static std::vector<std::shared_ptr<IGFD::FileInfos> > s28_files(IGFD::FileDialog *d)
{
    IGFD::FileManager &fm = s28_internal(d).fileManager;
    std::vector<std::shared_ptr<IGFD::FileInfos> > v;
    for (size_t i = 0; i < fm.GetFilteredListSize(); i++) {
        auto f = fm.GetFilteredFileAt(i);
        if (f && !f->fileType.isDir()) v.push_back(f);
    }
    return v;
}

/**
 * @brief Otevře dialog @p d nad dočasným adresářem s vícenásobným výběrem a nakreslí ho.
 * @param d Dialog. @param max_sel countSelectionMax (0 = bez omezení).
 */
static void s28_open(IGFD::FileDialog *d, int max_sel)
{
    IGFD::FileDialogConfig cfg;
    cfg.path = s_dir;
    cfg.countSelectionMax = max_sel;
    cfg.flags = ImGuiFileDialogFlags_DontShowHiddenFiles;
    d->OpenDialog(S28_KEY, "S28", ".mzf", cfg);
    for (int i = 0; i < 3; i++) s28_frame(d);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(3, (unsigned)s28_files(d).size(), "the dialog lists a.mzf, b.mzf, c.mzf");
}

/** @brief Řádek seznamu souborů se jménem @p name (test selže, není-li). */
static std::shared_ptr<IGFD::FileInfos> s28_row(IGFD::FileDialog *d, const char *name)
{
    IGFD::FileManager &fm = s28_internal(d).fileManager;
    for (size_t i = 0; i < fm.GetFilteredListSize(); i++) {
        auto f = fm.GetFilteredFileAt(i);
        if (f && f->fileNameExt == name) return f;
    }
    TEST_FAIL_MESSAGE(name);
    return nullptr;
}

/**
 * @brief Klik na řádek souboru @p name se zvolenými modifikátory (jako klik myší do seznamu).
 * @param d Dialog. @param name Jméno souboru. @param ctrl Ctrl stisknutý. @param shift Shift stisknutý.
 */
static void s28_click(IGFD::FileDialog *d, const char *name, bool ctrl, bool shift)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, ctrl);
    io.AddKeyEvent(ImGuiMod_Shift, shift);
    ImGui::NewFrame();
    s28_draw(d);
    s28_internal(d).fileManager.SelectOrDeselectFileName(s28_internal(d), s28_row(d, name));
    ImGui::EndFrame();
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    io.AddKeyEvent(ImGuiMod_Shift, false);
    s28_frame(d);
}

/** @brief Jména souborů (bez adresáře) z celých cest @p paths. */
static std::string s28_names(const std::vector<std::string> &paths)
{
    std::string s;
    for (const std::string &p : paths) {
        char *b = g_path_get_basename(p.c_str());
        if (!s.empty()) s += ",";
        s += b;
        g_free(b);
    }
    return s;
}

/** @brief Jména souborů v pořadí, jak je dialog zobrazuje. */
static std::string s28_display_order(IGFD::FileDialog *d)
{
    std::string s;
    for (const auto &f : s28_files(d)) {
        if (!s.empty()) s += ",";
        s += f->fileNameExt;
    }
    return s;
}

/** @brief Jména souborů z GetSelection() (mapa podle jména). */
static std::string s28_selection_by_name(IGFD::FileDialog *d)
{
    std::vector<std::string> v;
    for (const auto &it : d->GetSelection()) v.push_back(it.second);
    return s28_names(v);
}

/** @brief Celé cesty výběru odpovídají dočasnému adresáři. */
static void s28_assert_full_paths(IGFD::FileDialog *d)
{
    for (const std::string &p : d->GetSelectionOrdered()) {
        char *dir = g_path_get_dirname(p.c_str());
        TEST_ASSERT_EQUAL_STRING_MESSAGE(s_dir, dir, p.c_str());
        g_free(dir);
    }
}

/*
 * Ctrl+klik postupně na B, A, C: výběr v pořadí klikání, GetSelection() dál podle jména.
 */
void test_s28_igfd_click_order(void)
{
    IGFD::FileDialog d;
    s28_open(&d, 0);
    s28_click(&d, "b.mzf", false, false);
    s28_click(&d, "a.mzf", true, false);
    s28_click(&d, "c.mzf", true, false);
    std::string ordered = s28_names(d.GetSelectionOrdered());
    printf("click order: ordered '%s', by name '%s'\n", ordered.c_str(), s28_selection_by_name(&d).c_str());
    TEST_ASSERT_EQUAL_STRING("b.mzf,a.mzf,c.mzf", ordered.c_str());
    TEST_ASSERT_EQUAL_STRING("a.mzf,b.mzf,c.mzf", s28_selection_by_name(&d).c_str());
    s28_assert_full_paths(&d);
    /* klik bez modifikátoru začne výběr znovu */
    s28_click(&d, "c.mzf", false, false);
    TEST_ASSERT_EQUAL_STRING("c.mzf", s28_names(d.GetSelectionOrdered()).c_str());
    d.Close();
}

/*
 * B, Ctrl A, Ctrl C, Ctrl B (odebere), Ctrl B (přidá na konec) -> A, C, B.
 */
void test_s28_igfd_deselect_reselect(void)
{
    IGFD::FileDialog d;
    s28_open(&d, 0);
    s28_click(&d, "b.mzf", false, false);
    s28_click(&d, "a.mzf", true, false);
    s28_click(&d, "c.mzf", true, false);
    s28_click(&d, "b.mzf", true, false);
    std::string removed = s28_names(d.GetSelectionOrdered());
    s28_click(&d, "b.mzf", true, false);
    std::string ordered = s28_names(d.GetSelectionOrdered());
    printf("deselect/reselect: after removal '%s', after re-adding '%s'\n", removed.c_str(), ordered.c_str());
    TEST_ASSERT_EQUAL_STRING("a.mzf,c.mzf", removed.c_str());
    TEST_ASSERT_EQUAL_STRING("a.mzf,c.mzf,b.mzf", ordered.c_str());
    d.Close();
}

/*
 * Pole File Name po Ctrl+kliku na vybraný soubor: jméno zbylého (ne odebraného), bez výběru prázdné.
 */
void test_s28_igfd_deselect_name_field(void)
{
    IGFD::FileDialog d;
    s28_open(&d, 0);
    s28_click(&d, "a.mzf", false, false);
    s28_click(&d, "b.mzf", true, false);
    s28_click(&d, "b.mzf", true, false);
    TEST_ASSERT_EQUAL_STRING("a.mzf", s28_names(d.GetSelectionOrdered()).c_str());
    TEST_ASSERT_EQUAL_STRING("a.mzf", s28_internal(&d).fileManager.fileNameBuffer);
    s28_click(&d, "a.mzf", true, false);
    TEST_ASSERT_TRUE(d.GetSelectionOrdered().empty());
    TEST_ASSERT_EQUAL_STRING("", s28_internal(&d).fileManager.fileNameBuffer);
    d.Close();
}

/*
 * Změna složky smaže výběr: v nové složce je soubor stejného jména (a.mzf), ale vybraný není.
 */
void test_s28_igfd_folder_change_clears_selection(void)
{
    char *sub = s28_path("sub");
    char *sub_a = g_build_filename(sub, "a.mzf", NULL);
    TEST_ASSERT_EQUAL_INT(0, g_mkdir(sub, 0777));
    TEST_ASSERT_TRUE(g_file_set_contents(sub_a, "y", 1, NULL));

    IGFD::FileDialog d;
    s28_open(&d, 0);
    s28_click(&d, "b.mzf", false, false);
    s28_click(&d, "a.mzf", true, false);
    IGFD::FileManager &fm = s28_internal(&d).fileManager;
    ImGui::NewFrame();
    s28_draw(&d);
    fm.SetCurrentPath(sub);
    fm.OpenCurrentPath(s28_internal(&d));
    ImGui::EndFrame();
    s28_frame(&d);
    size_t files = s28_files(&d).size();
    std::string ordered = s28_names(d.GetSelectionOrdered());
    std::string by_name = s28_selection_by_name(&d);
    s28_click(&d, "a.mzf", true, false);
    std::vector<std::string> picked = d.GetSelectionOrdered();
    d.Close();
    g_remove(sub_a);
    g_rmdir(sub);

    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, (unsigned)files, "the dialog lists sub/a.mzf");
    TEST_ASSERT_EQUAL_STRING("", ordered.c_str());
    TEST_ASSERT_EQUAL_STRING("", by_name.c_str());
    TEST_ASSERT_EQUAL_UINT(1, (unsigned)picked.size());
    TEST_ASSERT_EQUAL_STRING(sub_a, picked[0].c_str());
    g_free(sub_a);
    g_free(sub);
}

/*
 * Adresář, který už končí oddělovačem (ve Windows po ".." nebo po kliku v cestě): cesta souboru i vybrané složky
 * má před jménem jeden oddělovač.
 */
void test_s28_igfd_no_doubled_separator(void)
{
    IGFD::FileDialog d;
    s28_open(&d, 0);
    s28_click(&d, "b.mzf", false, false);
    IGFD::FileManager &fm = s28_internal(&d).fileManager;
    const std::string sep = IGFD::Utils::GetPathSeparator();
    const std::string dir = d.GetCurrentPath();
    const std::string want = dir + sep + "b.mzf";
    TEST_ASSERT_FALSE_MESSAGE(dir.empty() || dir.back() == sep[0], "the directory has no separator at the end");
    for (int k = 0; k < 2; k++) {
        fm.SetCurrentPath(k ? dir + sep : dir);
        TEST_ASSERT_EQUAL_STRING(want.c_str(), d.GetFilePathName().c_str());
        std::vector<std::string> ordered = d.GetSelectionOrdered();
        TEST_ASSERT_EQUAL_UINT(1, (unsigned)ordered.size());
        TEST_ASSERT_EQUAL_STRING(want.c_str(), ordered[0].c_str());
        auto by_name = d.GetSelection();
        TEST_ASSERT_EQUAL_UINT(1, (unsigned)by_name.size());
        TEST_ASSERT_EQUAL_STRING(want.c_str(), by_name.begin()->second.c_str());
        fm.dLGDirectoryMode = true; /* výběr složky: vybraná položka za adresářem */
        const std::string picked = d.GetCurrentPath();
        fm.dLGDirectoryMode = false;
        TEST_ASSERT_EQUAL_STRING(want.c_str(), picked.c_str());
    }
    d.Close();
}

/** @brief Počet snímků mezi dvěma kliky, které nemají být dvojklik (výchozí doba dvojkliku 0,3 s). */
#define S28_CLICK_PAUSE 40

/**
 * @brief Snímek 1/60 s s dialogem @p d. @return true = dialog byl potvrzen (OK nebo dvojklik na soubor).
 */
static bool s28_mouse_frame(IGFD::FileDialog *d)
{
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    const bool ok = d->Display(S28_KEY) && d->IsOk();
    ImGui::EndFrame();
    return ok;
}

/** @brief Klik levým tlačítkem myši na @p pos. @return true = dialog byl klikem potvrzen. */
static bool s28_mouse_click(IGFD::FileDialog *d, ImVec2 pos)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddMousePosEvent(pos.x, pos.y);
    bool ok = s28_mouse_frame(d);
    io.AddMouseButtonEvent(0, true);
    ok = s28_mouse_frame(d) || ok;
    io.AddMouseButtonEvent(0, false);
    ok = s28_mouse_frame(d) || ok;
    return s28_mouse_frame(d) || ok;
}

/*
 * Dvojklik na složku (s klávesovou navigací ji otevře už první klik): druhý klik nesmí otevřít soubor ani složku,
 * které se v novém výpisu objeví pod kurzorem. Pozdější dvojklik na soubor dialog potvrdí.
 * Řádky se hledají klikáním po výšce seznamu, poloha prvního závisí na písmu.
 */
void test_s28_igfd_double_click_enters_dir_only(void)
{
    char *sub = s28_path("sub");
    TEST_ASSERT_EQUAL_INT(0, g_mkdir(sub, 0777));
    const char *names[] = {"d.mzf", "e.mzf", "f.mzf"};
    for (const char *n : names) {
        char *p = g_build_filename(sub, n, NULL);
        TEST_ASSERT_TRUE(g_file_set_contents(p, "x", 1, NULL));
        g_free(p);
    }
    ImGuiIO &io = ImGui::GetIO();
    const ImGuiConfigFlags flags = io.ConfigFlags;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    IGFD::FileDialog d;
    IGFD::FileDialogConfig cfg;
    cfg.path = s_dir;
    cfg.countSelectionMax = 1;
    d.OpenDialog(S28_KEY, "S28", ".mzf", cfg);
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(900.0f, 600.0f));
    d.Display(S28_KEY);
    ImGui::EndFrame();
    for (int i = 0; i < 4; i++) s28_mouse_frame(&d);

    ImGuiContext &g = *GImGui;
    const ImGuiTable *table = NULL;
    for (int i = 0; i < g.Tables.GetMapSize(); i++) {
        ImGuiTable *t = g.Tables.TryGetMapData(i);
        if (t && t->LastFrameActive >= g.FrameCount - 1) table = t;
    }
    bool entered = false, confirmed = false, opened = false, later = false;
    std::string after, dir;
    size_t selected = 0;
    if (table) {
        const float row = ImGui::GetTextLineHeightWithSpacing();
        const ImVec2 first(table->WorkRect.Min.x + 40.0f, table->WorkRect.Min.y + row * 0.5f);
        ImVec2 at = first;
        for (int r = 0; r < 6 && !entered; r++) {
            at.y = first.y + row * (float)r;
            s28_mouse_click(&d, at);
            dir = d.GetCurrentPath();
            entered = dir.size() > 4 && dir.compare(dir.size() - 4, 4, std::string(1, G_DIR_SEPARATOR) + "sub") == 0;
            for (int i = 0; !entered && i < S28_CLICK_PAUSE; i++) s28_mouse_frame(&d);
        }
        if (entered) {
            confirmed = s28_mouse_click(&d, at);
            after = d.GetCurrentPath();
            opened = d.IsOpened();
            selected = d.GetSelection().size();
        }
        cfg.path = sub;
        for (int r = 0; entered && r < 8 && !later; r++) {
            d.Close();
            d.OpenDialog(S28_KEY, "S28", ".mzf", cfg);
            for (int i = 0; i < S28_CLICK_PAUSE; i++) s28_mouse_frame(&d);
            const ImVec2 p(first.x, first.y + row * (float)r);
            s28_mouse_click(&d, p);
            if (d.GetCurrentPath() == dir) later = s28_mouse_click(&d, p);
        }
    }
    d.Close();
    io.ConfigFlags = flags;
    for (const char *n : names) {
        char *p = g_build_filename(sub, n, NULL);
        g_remove(p);
        g_free(p);
    }
    g_rmdir(sub);
    g_free(sub);

    TEST_ASSERT_NOT_NULL_MESSAGE(table, "the dialog draws the file table");
    TEST_ASSERT_TRUE_MESSAGE(entered, "one click enters the folder");
    TEST_ASSERT_FALSE_MESSAGE(confirmed, "the second click of a double click confirms nothing");
    TEST_ASSERT_TRUE_MESSAGE(opened, "the dialog stays open");
    TEST_ASSERT_EQUAL_STRING(dir.c_str(), after.c_str());
    TEST_ASSERT_EQUAL_UINT(0, (unsigned)selected);
    TEST_ASSERT_TRUE_MESSAGE(later, "a double click on a file confirms the dialog");
}

/*
 * Shift rozsah (klik na poslední zobrazený, Shift+klik na první) a Ctrl+A: v pořadí zobrazení.
 */
void test_s28_igfd_range_display_order(void)
{
    IGFD::FileDialog d;
    s28_open(&d, 0);
    const std::string shown = s28_display_order(&d);
    IGFD::FileManager &fm = s28_internal(&d).fileManager;
    const auto files = s28_files(&d);
    const std::string first = files.front()->fileNameExt;
    const std::string last = files.back()->fileNameExt;
    s28_click(&d, last.c_str(), false, false);
    s28_click(&d, first.c_str(), false, true);
    std::string range = s28_names(d.GetSelectionOrdered());
    /* Ctrl+A po výběru jednoho souboru (klik na prostřední) */
    s28_click(&d, files[1]->fileNameExt.c_str(), false, false);
    ImGui::NewFrame();
    fm.SelectAllFileNames();
    ImGui::EndFrame();
    std::string all = s28_names(d.GetSelectionOrdered());
    printf("display order '%s': shift range '%s', Ctrl+A '%s'\n", shown.c_str(), range.c_str(), all.c_str());
    TEST_ASSERT_EQUAL_STRING(shown.c_str(), range.c_str());
    TEST_ASSERT_EQUAL_STRING(shown.c_str(), all.c_str());
    d.Close();
}

/* ================================================================
 * Zvláštní znaky ve jménech, Shift po změně složky, Ctrl+A v poli
 * ================================================================ */

/** @brief Dočasná složka s danými soubory a podsložkami; destruktor ji smaže. */
struct S28TmpDir {
    char *path;                     /**< Cesta složky (g_free). */
    std::vector<std::string> files; /**< Soubory, jména proti složce s oddělovačem '/'. */
    std::vector<std::string> dirs;  /**< Podsložky, nadřazená před vnořenou. */

    /** @brief Založí složku. @param d Podsložky. @param f Soubory. Test selže, když něco nejde vytvořit. */
    S28TmpDir(const std::vector<std::string> &d, const std::vector<std::string> &f) : files(f), dirs(d)
    {
        path = g_dir_make_tmp("mztest_s28_nam_XXXXXX", NULL);
        TEST_ASSERT_NOT_NULL(path);
        for (const std::string &n : dirs) TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_mkdir(full(n).c_str(), 0777), n.c_str());
        for (const std::string &n : files)
            TEST_ASSERT_TRUE_MESSAGE(g_file_set_contents(full(n).c_str(), "x", 1, NULL), n.c_str());
    }

    /** @brief Smaže soubory, podsložky i složku. */
    ~S28TmpDir()
    {
        for (const std::string &n : files) g_remove(full(n).c_str());
        for (size_t i = dirs.size(); i > 0; i--) g_rmdir(full(dirs[i - 1]).c_str());
        g_rmdir(path);
        g_free(path);
    }

    S28TmpDir(const S28TmpDir &) = delete;
    S28TmpDir &operator=(const S28TmpDir &) = delete;

    /** @brief Celá cesta jména @p n. */
    std::string full(const std::string &n) const
    {
        char *p = g_build_filename(path, n.c_str(), NULL);
        std::string s = p;
        g_free(p);
        return s;
    }
};

/**
 * @brief Otevře dialog @p d nad složkou @p dir ve velikosti, do které se vejdou všechny řádky testu.
 * @param d Dialog. @param dir Složka. @param max_sel countSelectionMax (0 = bez omezení).
 */
static void s28_open_dir(IGFD::FileDialog *d, const std::string &dir, int max_sel)
{
    IGFD::FileDialogConfig cfg;
    cfg.path = dir;
    cfg.countSelectionMax = max_sel;
    cfg.flags = ImGuiFileDialogFlags_ReadOnlyFileNameField; /* jako emulátor u otevření souborů */
    d->OpenDialog(S28_KEY, "S28", ".mzf,.bin", cfg);
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(1400.0f, 800.0f));
    d->Display(S28_KEY);
    ImGui::EndFrame();
    for (int i = 0; i < 4; i++) s28_mouse_frame(d);
}

/** @brief Text, který dialog @p d vykreslí v jednom snímku (záznam textu ImGui). */
static std::string s28_shown_text(IGFD::FileDialog *d)
{
    ImGui::NewFrame();
    ImGui::LogToBuffer();
    d->Display(S28_KEY);
    std::string s = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
    ImGui::EndFrame();
    return s;
}

/** @brief Text @p text obsahuje @p what, jinak test selže. */
static void s28_assert_shown(const std::string &text, const char *what)
{
    if (text.find(what) != std::string::npos) return;
    printf("not shown: '%s', the dialog draws:\n%s\n", what, text.c_str());
    TEST_FAIL_MESSAGE(what);
}

/*
 * Jména s '%' a '##' se v seznamu, v cestě, v nabídce složek u oddělovače i v záložkách zobrazí celá.
 */
void test_s28_igfd_special_names_shown(void)
{
    const std::vector<std::string> dirs = {"top##1 %s", "top##1 %s/sub##2 100%"};
    const std::vector<std::string> files = {"top##1 %s/100%d.mzf", "top##1 %s/50%.mzf", "top##1 %s/a##b.mzf", "top##1 %s/c###d.mzf"};
    S28TmpDir t(dirs, files);
    IGFD::FileDialog d;
    s28_open_dir(&d, t.full(dirs[0]), 1);
    const char *group_name = "S28 places";
    d.AddPlacesGroup(group_name, 1, false, true);
    auto *group = d.GetPlacesGroupPtr(group_name);
    TEST_ASSERT_NOT_NULL(group);
    group->AddPlace("place##3 %d", t.path, false);
    d.SetPlacesPaneShown(true);
    d.SetPlacesPaneWidth(300.0f);
    s28_mouse_frame(&d);
    s28_mouse_frame(&d);
    const std::string text = s28_shown_text(&d);
    d.Close();
    for (const char *n : {"100%d.mzf", "50%.mzf", "a##b.mzf", "c###d.mzf", "sub##2 100%", "top##1 %s", "place##3 %d"})
        s28_assert_shown(text, n);
}

/*
 * Záložky se znaky '#' se uloží a načtou beze změny, seznam bez nich má stejný zápis jako dřív.
 */
void test_s28_igfd_places_round_trip(void)
{
    typedef std::vector<std::pair<std::string, std::string>> Places;
    const std::vector<Places> sets = {
        {{"Games", "C:\\Games"}, {"C# tools", "/home/x/C#1"}},
        {{"a##b", "/p/a##b"}, {"next", "/p/next"}},
        {{"a###b", "/p/a###b"}, {"#first", "#/p"}, {"last#", "/p/last#"}, {"##", "/p/####"}},
        {{"/p/no name", "/p/no name"}, {"next", "/p/next"}},
        {},
    };
    const char *g1 = "S28 g1", *g2 = "S28 g2";
    for (size_t i = 0; i < sets.size(); i++)
    {
        IGFD::FileDialog a, b;
        for (IGFD::FileDialog *d : {&a, &b})
        {
            d->AddPlacesGroup(g1, 1, true, true);
            d->AddPlacesGroup(g2, 2, true, true);
        }
        for (const auto &p : sets[i]) a.GetPlacesGroupPtr(g1)->AddPlace(p.first, p.second, true);
        if (i == 3) a.GetPlacesGroupPtr(g1)->places[0].name.clear(); /* smazané jméno v úpravě záložky */
        a.GetPlacesGroupPtr(g2)->AddPlace("other", "/other", true);
        const std::string text = a.SerializePlaces();
        printf("places %u: '%s'\n", (unsigned)i, text.c_str());
        if (i == 0) /* pořadí skupin není dané */
            TEST_ASSERT_TRUE(text.find("###S28 g1###Games##C:\\Games##C# tools##/home/x/C#1") != std::string::npos);
        b.DeserializePlaces(text);
        const auto &r = b.GetPlacesGroupPtr(g1)->places;
        TEST_ASSERT_EQUAL_UINT((unsigned)sets[i].size(), (unsigned)r.size());
        for (size_t k = 0; k < r.size(); k++)
        {
            TEST_ASSERT_EQUAL_STRING(sets[i][k].first.c_str(), r[k].name.c_str());
            TEST_ASSERT_EQUAL_STRING(sets[i][k].second.c_str(), r[k].path.c_str());
        }
        const auto &o = b.GetPlacesGroupPtr(g2)->places;
        TEST_ASSERT_EQUAL_UINT(1, (unsigned)o.size());
        TEST_ASSERT_EQUAL_STRING("/other", o[0].path.c_str());
    }

    /* neúplný text (ručně upravené INI): nic se nečte za koncem */
    IGFD::FileDialog d;
    d.AddPlacesGroup(g1, 1, true, true);
    for (const char *bad : {"###S28 g1###", "###S28 g1###only name", "###S28 g1###a##/a##b", "###unknown###a##/a###S28 g1"})
        d.DeserializePlaces(bad);
    TEST_ASSERT_EQUAL_UINT(1, (unsigned)d.GetPlacesGroupPtr(g1)->places.size());
}

/*
 * Nabídka složek po kliku na oddělovač v cestě ukáže celá jména.
 */
void test_s28_igfd_special_names_path_popup(void)
{
    S28TmpDir t({"top##1 %s"}, {});
    ImGuiIO &io = ImGui::GetIO();
    const ImVec2 display = io.DisplaySize;
    io.DisplaySize = ImVec2(4000.0f, 1000.0f); /* cesta k dočasné složce se musí vejít celá */
    IGFD::FileDialog d;
    IGFD::FileDialogConfig cfg;
    cfg.path = t.full("top##1 %s");
    d.OpenDialog(S28_KEY, "S28", ".mzf", cfg);
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(3900.0f, 800.0f));
    d.Display(S28_KEY);
    ImGui::EndFrame();
    for (int i = 0; i < 4; i++) s28_mouse_frame(&d);
    const std::string dir = d.GetCurrentPath();

    /* tlačítka cesty jsou v prvním řádku; zprava přijde nejdřív aktuální složka (klik ji znovu načte),
     * pak oddělovač před ní, který otevře nabídku složek vedle ní */
    const ImGuiWindow *dlg = ImGui::FindWindowByName("S28##" S28_KEY);
    TEST_ASSERT_NOT_NULL(dlg);
    const float y = dlg->InnerRect.Min.y + dlg->WindowPadding.y + ImGui::GetFrameHeight() * 0.5f;
    for (float x = 3800.0f; x > 200.0f && GImGui->OpenPopupStack.Size == 0; x -= 6.0f) s28_mouse_click(&d, ImVec2(x, y));
    const bool opened = GImGui->OpenPopupStack.Size == 1;
    const std::string same = d.GetCurrentPath();
    const std::string text = opened ? s28_shown_text(&d) : "";
    const size_t table_text = text.rfind("top##1 %s");
    const size_t path_text = text.find("top##1 %s");
    d.Close();
    ImGui::NewFrame();
    ImGui::ClosePopupToLevel(0, false);
    ImGui::EndFrame();
    io.DisplaySize = display;

    TEST_ASSERT_TRUE_MESSAGE(opened, "a click on a path separator opens the folder menu");
    TEST_ASSERT_EQUAL_STRING(dir.c_str(), same.c_str());
    TEST_ASSERT_TRUE_MESSAGE(path_text != std::string::npos, "the path shows the whole name");
    TEST_ASSERT_TRUE_MESSAGE(table_text != path_text, "the folder menu shows the whole name");
}

/*
 * Jméno z formátovacích značek printf: dřív šlo do vsnprintf() jako formát a četlo neexistující argumenty (pád).
 */
void test_s28_igfd_format_names_safe(void)
{
    S28TmpDir t({}, {"%s%s%s%s%s%s%s%s.mzf", "%n%n%n%n.mzf"});
    IGFD::FileDialog d;
    s28_open_dir(&d, t.path, 1);
    const std::string text = s28_shown_text(&d);
    d.Close();
    s28_assert_shown(text, "%s%s%s%s%s%s%s%s.mzf");
    s28_assert_shown(text, "%n%n%n%n.mzf");
}

/** @brief Tabulka souborů nakreslená v posledním snímku (NULL = žádná). */
static const ImGuiTable *s28_table(void)
{
    ImGuiContext &g = *GImGui;
    const ImGuiTable *table = NULL;
    for (int i = 0; i < g.Tables.GetMapSize(); i++) {
        ImGuiTable *t = g.Tables.TryGetMapData(i);
        if (t && t->LastFrameActive >= g.FrameCount - 1) table = t;
    }
    return table;
}

/*
 * Jména se stejnou částí za '###' mají různá ID: klik myší vybere každý z obou řádků.
 */
void test_s28_igfd_rows_with_hashes_clickable(void)
{
    S28TmpDir t({}, {"x###1.mzf", "y###1.mzf"});
    IGFD::FileDialog d;
    s28_open_dir(&d, t.path, 1);
    const ImGuiTable *table = s28_table();
    TEST_ASSERT_NOT_NULL_MESSAGE(table, "the dialog draws the file table");
    const float row = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 first(table->WorkRect.Min.x + 40.0f, table->WorkRect.Min.y + row * 0.5f);
    std::set<std::string> picked;
    /* první řádek je "..", klik na něj by složku opustil; klikat od posledního řádku nahoru */
    for (int r = 5; r >= 0 && picked.size() < 2; r--) {
        s28_mouse_click(&d, ImVec2(first.x, first.y + row * (float)r));
        for (int i = 0; i < S28_CLICK_PAUSE; i++) s28_mouse_frame(&d);
        for (const std::string &p : d.GetSelectionOrdered()) picked.insert(s28_names({p}));
    }
    d.Close();
    TEST_ASSERT_EQUAL_UINT(2, (unsigned)picked.size());
}

/** @brief Přejde v dialogu @p d do složky @p dir (jako klik na složku). */
static void s28_enter_dir(IGFD::FileDialog *d, const std::string &dir)
{
    IGFD::FileManager &fm = s28_internal(d).fileManager;
    ImGui::NewFrame();
    d->Display(S28_KEY);
    fm.SetCurrentPath(dir);
    fm.OpenCurrentPath(s28_internal(d));
    ImGui::EndFrame();
    s28_frame(d);
}

/*
 * Shift+klik bez platného začátku rozsahu (nová složka, jiný filtr, hledání) vybere jen kliknutý řádek;
 * další Shift+klik už rozsah od něj.
 */
void test_s28_igfd_shift_without_anchor(void)
{
    S28TmpDir t({"sub"}, {"a.mzf", "b.mzf", "c.mzf", "x.bin", "y.bin", "sub/a.mzf", "sub/d.mzf", "sub/e.mzf", "sub/f.mzf"});
    IGFD::FileDialog d;
    s28_open_dir(&d, t.path, 0);
    s28_click(&d, "b.mzf", false, false);
    s28_enter_dir(&d, t.full("sub"));
    const auto rows = s28_files(&d);
    TEST_ASSERT_EQUAL_UINT(4, (unsigned)rows.size());
    /* druhý řádek zobrazení: do konce seznamu zbývají dva */
    const std::string second = rows[1]->fileNameExt, third = rows[2]->fileNameExt;
    s28_click(&d, second.c_str(), false, true);
    const std::string one = s28_names(d.GetSelectionOrdered());
    s28_click(&d, third.c_str(), false, true);
    const std::string two = s28_names(d.GetSelectionOrdered());

    /* stejné jméno v nové složce není začátek rozsahu */
    s28_enter_dir(&d, t.path);
    s28_click(&d, "a.mzf", false, false);
    s28_enter_dir(&d, t.full("sub"));
    s28_click(&d, "e.mzf", false, true);
    const std::string same_name = s28_names(d.GetSelectionOrdered());

    /* jiný filtr přípon */
    s28_enter_dir(&d, t.path);
    s28_click(&d, "b.mzf", false, false);
    s28_internal(&d).filterManager.SetSelectedFilterWithExt(".bin");
    s28_enter_dir(&d, t.path);
    const auto bins = s28_files(&d);
    TEST_ASSERT_EQUAL_UINT(2, (unsigned)bins.size());
    s28_click(&d, bins[0]->fileNameExt.c_str(), false, true);
    const std::string filtered = s28_names(d.GetSelectionOrdered());
    const std::string bin0 = bins[0]->fileNameExt;

    /* začátek rozsahu schovalo hledání */
    s28_internal(&d).filterManager.SetSelectedFilterWithExt(".mzf");
    s28_enter_dir(&d, t.full("sub"));
    s28_click(&d, "a.mzf", false, false);
    s28_internal(&d).searchManager.searchTag = "e.mzf";
    s28_internal(&d).fileManager.ApplyFilteringOnFileList(s28_internal(&d));
    s28_click(&d, "e.mzf", false, true);
    const std::string searched = s28_names(d.GetSelectionOrdered());
    d.Close();

    TEST_ASSERT_EQUAL_STRING(second.c_str(), one.c_str());
    TEST_ASSERT_EQUAL_STRING((second + "," + third).c_str(), two.c_str());
    TEST_ASSERT_EQUAL_STRING("e.mzf", same_name.c_str());
    TEST_ASSERT_EQUAL_STRING(bin0.c_str(), filtered.c_str());
    TEST_ASSERT_EQUAL_STRING("e.mzf", searched.c_str());
}

/** @brief Stiskne a pustí Ctrl+A v dialogu @p d. */
static void s28_press_ctrl_a(IGFD::FileDialog *d)
{
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_A, true);
    for (int i = 0; i < 3; i++) s28_mouse_frame(d);
    io.AddKeyEvent(ImGuiKey_A, false);
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    for (int i = 0; i < 3; i++) s28_mouse_frame(d);
}

/*
 * Ctrl+A v poli jména (jen pro čtení) a v hledání patří textu, výběr řádků nezmění. Mimo pole označí
 * zobrazené soubory bez složek.
 */
void test_s28_igfd_ctrl_a(void)
{
    S28TmpDir t({"sub"}, {"a.mzf", "b.mzf", "c.mzf"});
    IGFD::FileDialog d;
    s28_open_dir(&d, t.path, 0);
    /* pole leží v podokně dialogu, jeho ID je z titulku */
    ImGuiWindow *dlg = ImGui::FindWindowByName("S28##" S28_KEY), *win = NULL;
    TEST_ASSERT_NOT_NULL(dlg);
    for (ImGuiWindow *w : GImGui->Windows)
        if (w->ParentWindow == dlg && w->WasActive && w->ChildId == dlg->GetID("S28##" S28_KEY)) win = w;
    TEST_ASSERT_NOT_NULL_MESSAGE(win, "the dialog has its content window");
    for (const char *field : {"##FileName", "##InputImGuiFileDialogSearchField"}) {
        s28_click(&d, "b.mzf", false, false);
        const ImGuiID id = win->GetID(field);
        ImGui::NewFrame();
        ImGui::FocusWindow(win);
        ImGui::ActivateItemByID(id);
        d.Display(S28_KEY);
        ImGui::EndFrame();
        for (int i = 0; i < 3; i++) s28_mouse_frame(&d);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(id, GImGui->ActiveId, field);
        s28_press_ctrl_a(&d);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("b.mzf", s28_names(d.GetSelectionOrdered()).c_str(), field);
        ImGui::NewFrame();
        ImGui::ClearActiveID();
        d.Display(S28_KEY);
        ImGui::EndFrame();
        s28_mouse_frame(&d);
    }
    TEST_ASSERT_EQUAL_HEX32(0, GImGui->ActiveId);
    s28_press_ctrl_a(&d);
    const std::string all = s28_names(d.GetSelectionOrdered());
    const std::string shown = s28_display_order(&d);
    d.Close();
    TEST_ASSERT_EQUAL_STRING(shown.c_str(), all.c_str());
}

/* ================================================================
 * Obal dialogu: baseui_filechooser_open_file() a _open_files()
 * ================================================================ */

/** @brief Dialog předaný posledním callbackem obalu (test ho uvolní). */
static baseui_fchooser_t *s_cb_fch = NULL;
/** @brief Počet volání callbacku obalu. */
static int s_cb_count = 0;

/** @brief Callback obalu: zapamatuje dialog. */
static void s28_fch_cb(baseui_fchooser_t *fch)
{
    s_cb_fch = fch;
    s_cb_count++;
}

/** @brief Jeden snímek se sdíleným dialogem aplikace (imgui_file_chooser_window()). */
static void s28_app_frame(void)
{
    s28_frame(ImGuiFileDialog::Instance());
}

/** @brief Sdílená instance dialogu aplikace (otevřená obalem); test selže, není-li otevřená. */
static IGFD::FileDialog *s28_app_dialog(void)
{
    IGFD::FileDialog *d = ImGuiFileDialog::Instance();
    TEST_ASSERT_TRUE_MESSAGE(d->IsOpened(), "the wrapper opened the file dialog");
    for (int i = 0; i < 3; i++) s28_app_frame();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(3, (unsigned)s28_files(d).size(), "the dialog lists a.mzf, b.mzf, c.mzf");
    return d;
}

/** @brief Ukončí dialog jako tlačítko OK (imgui_filechooser_finish()) a vrátí dialog z callbacku. */
static baseui_fchooser_t *s28_app_ok(void)
{
    s_cb_fch = NULL;
    s_cb_count = 0;
    ImGui::NewFrame();
    s28_draw(ImGuiFileDialog::Instance());
    imgui_filechooser_finish(true);
    ImGui::EndFrame();
    s28_app_frame();
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_cb_count, "the callback runs once");
    TEST_ASSERT_NOT_NULL(s_cb_fch);
    TEST_ASSERT_FALSE_MESSAGE(ImGuiFileDialog::Instance()->IsOpened(), "OK closes the dialog");
    return s_cb_fch;
}

/*
 * Dialog pro jeden soubor beze změny: countSelectionMax 1, selected_paths NULL, cesta v selected_filePathName.
 */
void test_s28_fchooser_single_unchanged(void)
{
    baseui_fchooser_t *fch = baseui_filechooser_open_file(BASEUI_FCHOOSER_CAT_CMT, "S28 single", ".mzf", s_dir, NULL, NULL,
                                                          s28_fch_cb, NULL);
    TEST_ASSERT_NOT_NULL(fch);
    IGFD::FileDialog *d = s28_app_dialog();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, (unsigned)s28_internal(d).fileManager.dLGcountSelectionMax, "one file only");
    s28_click(d, "b.mzf", false, false);
    s28_click(d, "a.mzf", true, false); /* Ctrl při mezi 1 výběr nerozšíří */
    baseui_fchooser_t *res = s28_app_ok();
    TEST_ASSERT_EQUAL_PTR(fch, res);
    TEST_ASSERT_EQUAL_INT(BASEUI_FCHOOSER_STATE_CLOSED_OK, res->state);
    TEST_ASSERT_NULL_MESSAGE(res->selected_paths, "a single-file dialog has no list of paths");
    char *b = s28_path("b.mzf");
    printf("single: selected_filePathName '%s'\n", res->selected_filePathName ? res->selected_filePathName : "(null)");
    TEST_ASSERT_EQUAL_STRING(b, res->selected_filePathName);
    g_free(b);
    baseui_filechooser_destroy(res);
}

/*
 * Dialog pro více souborů: countSelectionMax 0, po výběru B, A selected_paths = {B, A, NULL}, první i v selected_filePathName.
 */
void test_s28_fchooser_multi_paths(void)
{
    baseui_fchooser_t *fch = baseui_filechooser_open_files(BASEUI_FCHOOSER_CAT_CMT, "S28 multi", ".mzf", s_dir, s28_fch_cb, NULL);
    TEST_ASSERT_NOT_NULL(fch);
    TEST_ASSERT_EQUAL_INT(BASEUI_FCHOOSER_TYPE_OPEN_FILES, fch->type);
    IGFD::FileDialog *d = s28_app_dialog();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(0, (unsigned)s28_internal(d).fileManager.dLGcountSelectionMax, "any number of files");
    s28_click(d, "b.mzf", false, false);
    s28_click(d, "a.mzf", true, false);
    baseui_fchooser_t *res = s28_app_ok();
    TEST_ASSERT_EQUAL_PTR(fch, res);
    TEST_ASSERT_EQUAL_INT(BASEUI_FCHOOSER_STATE_CLOSED_OK, res->state);
    TEST_ASSERT_NOT_NULL_MESSAGE(res->selected_paths, "the list of paths is filled");
    char *a = s28_path("a.mzf");
    char *b = s28_path("b.mzf");
    printf("multi: selected_paths [%s, %s, %s]\n", res->selected_paths[0] ? res->selected_paths[0] : "(null)",
           res->selected_paths[0] && res->selected_paths[1] ? res->selected_paths[1] : "(null)",
           res->selected_paths[0] && res->selected_paths[1] && res->selected_paths[2] ? res->selected_paths[2] : "(null)");
    TEST_ASSERT_EQUAL_UINT(2, g_strv_length(res->selected_paths));
    TEST_ASSERT_EQUAL_STRING(b, res->selected_paths[0]);
    TEST_ASSERT_EQUAL_STRING(a, res->selected_paths[1]);
    TEST_ASSERT_EQUAL_STRING(b, res->selected_filePathName);
    g_free(a);
    g_free(b);
    baseui_filechooser_destroy(res);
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
    s28_context_create();
    s28_dir_create();

    UNITY_BEGIN();
    RUN_TEST(test_s28_igfd_click_order);
    RUN_TEST(test_s28_igfd_deselect_reselect);
    RUN_TEST(test_s28_igfd_deselect_name_field);
    RUN_TEST(test_s28_igfd_folder_change_clears_selection);
    RUN_TEST(test_s28_igfd_range_display_order);
    RUN_TEST(test_s28_igfd_no_doubled_separator);
    RUN_TEST(test_s28_igfd_double_click_enters_dir_only);
    RUN_TEST(test_s28_igfd_special_names_shown);
    RUN_TEST(test_s28_igfd_places_round_trip);
    RUN_TEST(test_s28_igfd_special_names_path_popup);
    RUN_TEST(test_s28_igfd_rows_with_hashes_clickable);
    RUN_TEST(test_s28_igfd_shift_without_anchor);
    RUN_TEST(test_s28_igfd_ctrl_a);
    RUN_TEST(test_s28_igfd_format_names_safe);
    RUN_TEST(test_s28_fchooser_single_unchanged);
    RUN_TEST(test_s28_fchooser_multi_paths);
    int result = UNITY_END();

    s28_dir_remove();
    s28_context_destroy();
    mztest_teardown();
    return result;
}
