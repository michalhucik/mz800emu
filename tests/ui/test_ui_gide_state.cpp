/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file test_ui_gide_state.cpp
 * @brief Okno GIDE State: sběr hodnot (gide_view_fill()), kreslení a položka Debugger > Storage.
 *
 * Skutečné okno (gide_window.cpp) nad skutečnou kartou, v ImGui bez okna SDL a bez rendereru.
 * Stav karty test mění jen porty a funkcemi zařízení, jako program a uživatel. Nakreslený text
 * čte drawn_text() ze seznamu kreslení okna: prvky uikit píší rovnou do ImDrawList, takže ho
 * ImGui::LogToBuffer() nezachytí.
 *
 * Soubory i INI karty leží v dočasném adresáři testu.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <string>
#include <utility>
#include <vector>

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
#include "emulator/emulator.h"
#include "emulator/machine_hash.h"
#include "hw-generic/gide/gide.h"
#include "libs/cfgfile/cfgroot.h"
#include "snapshot/snapshot.h"
}

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/gide_window.h"
#include "ui-imgui/topmenu/topmenu.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui_test_imgui_errors.h"

/** @brief Délka nejmenšího obrazu disku (1008 sektorů). */
#define IMG_LEN 516096u
/** @brief Jméno okna pro ImGui::FindWindowByName() (jen stabilní ID). */
#define WIN_ID "###gide_state"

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
/** @brief Chyby ImGui od začátku testu; tearDown() vyžaduje nulu. */
static UiTestImguiErrors s_errors;

/* ================================================================
 * Stuby: části UI, které test nelinkuje
 * ================================================================ */

/** @brief Stub přepočtu stavu debuggeru (volá ho nabídka Debugger). */
extern "C" void dbg_ui_debugger_state_recompute(void) { }
/** @brief Stub okna Memory Heatmap (volá ho nabídka Debugger). */
extern "C" void mhmap_window_show_hide(void) { }
/** @brief Stub okna Character Generator (volá ho nabídka Debugger). */
extern "C" void cg_window_toggle(void) { }
/** @brief Přepnutí okna VRAM Viewer, které test nelinkuje. */
extern "C" void vram_viewer_window_toggle(void) { }

/* ================================================================
 * Pomocné funkce: karta a soubory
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
 * @brief Založí obraz disku; bajt na pozici `off` sektoru `lba` je `seed + lba + 3 * off`.
 * @param name Jméno v dočasném adresáři.
 * @param seed Odlišení obrazů.
 * @return Cesta.
 */
static std::string make_image(const char *name, uint8_t seed)
{
    const std::string path = in_dir(name);
    std::string d(IMG_LEN, 0);
    for (size_t i = 0; i < d.size(); i++) d[i] = (char)(uint8_t)(seed + i / 512 + 3 * (i % 512));
    TEST_ASSERT_TRUE(g_file_set_contents(path.c_str(), d.data(), (gssize)d.size(), NULL));
    return path;
}

/**
 * @brief IN z portu připojené karty (základna 80h) programem.
 * @param port Adresa portu (A15 až A0).
 */
static uint8_t in(uint16_t port)
{
    uint8_t v = 0;
    TEST_ASSERT_TRUE(GIDE_TEST_PORT(port));
    gide_port_read(port, &v);
    return v;
}

/**
 * @brief OUT na port připojené karty (základna 80h) programem.
 * @param port Adresa portu (A15 až A0).
 * @param v    Bajt.
 */
static void out(uint16_t port, uint8_t v)
{
    TEST_ASSERT_TRUE(GIDE_TEST_PORT(port));
    gide_port_write(port, v);
}

/**
 * @brief Nastaví adresu LBA a vyšle příkaz.
 * @param unit  Disk.
 * @param lba   Sektor (do 65535).
 * @param count Počet sektorů.
 * @param cmd   Příkaz ATA.
 */
static void command(int unit, uint16_t lba, uint8_t count, uint8_t cmd)
{
    out(0x8E, (uint8_t)(0xE0 | (unit << 4)));
    out(0x8A, count);
    out(0x8B, (uint8_t)lba);
    out(0x8C, (uint8_t)(lba >> 8));
    out(0x8D, 0);
    out(0x8F, cmd);
}

/** @brief Připojí kartu a vloží obraz A jako master, B jako slave. */
static void connect_ab(void)
{
    gide_set_connected(true);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str()));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, s_b.c_str()));
}

/** @brief Rozdělané čtení: master čte od LBA 5 tři sektory, program vzal 512 + 41 bajtů (příští je horní). */
static void reading(void)
{
    connect_ab();
    command(0, 5, 3, 0x20);
    for (int i = 0; i < 512 + 41; i++) in(0x88);
}

/** @brief Nastaví zastaveným hodinám 26-12-17 02:05:09 PM, čtvrtek, 12 h; STOP zůstane. */
static void set_clock_12h(void)
{
    static const uint8_t k_digit[GIDE_RTC_DIGITS] = { 9, 0, 5, 0, 2, 4, 7, 1, 2, 1, 6, 2, 4 };
    out(0x0F85, GIDE_RTC_F_STOP);
    for (unsigned i = 0; i < GIDE_RTC_DIGITS; i++) out((uint16_t)((i << 8) | 0x85), k_digit[i]);
}

/* ================================================================
 * Pomocné funkce: ImGui bez okna
 * ================================================================ */

/** @brief Jeden snímek: je-li okno otevřené, nakreslí ho jako hlavní okno emulátoru. */
static void frame(void)
{
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    if (s_gui.showGideStateWindow) imgui_gide_state_window(&s_gui.showGideStateWindow);
    ImGui::EndFrame();
}

/** @brief Barva každého bajtu textu, který naposledy vrátila drawn_text(). */
static std::vector<ImU32> s_color;

/**
 * @brief Text nakreslený v okně v posledním snímku, bez mezer, v pořadí kreslení.
 *
 * Každý znak je čtveřice vrcholů se souřadnicemi svého obrázku v atlasu písma; podle nich se
 * znak pozná. Mezera nic nekreslí, proto v textu chybí. Barvy znaků uloží do @ref s_color.
 * @return Text.
 */
static std::string drawn_text(void)
{
    const ImGuiWindow *w = ImGui::FindWindowByName(WIN_ID);
    TEST_ASSERT_NOT_NULL_MESSAGE(w, "the window was not drawn");
    std::map<std::pair<float, float>, const ImFontGlyph *> glyphs;
    ImFontAtlasBuilder *b = ImGui::GetIO().Fonts->Builder;
    for (int i = 0; i < b->BakedPool.Size; i++)
        for (const ImFontGlyph &g : b->BakedPool[i].Glyphs)
            if (g.Visible) glyphs[{ g.U0, g.V0 }] = &g;

    std::string text;
    s_color.clear();
    const ImVector<ImDrawVert> &v = w->DrawList->VtxBuffer;
    for (int i = 0; i + 3 < v.Size;) {
        const auto it = glyphs.find({ v[i].uv.x, v[i].uv.y });
        if (it == glyphs.end() || it->second->U1 != v[i + 2].uv.x || it->second->V1 != v[i + 2].uv.y) {
            i++;
            continue;
        }
        char utf8[8];
        text.append(utf8, (size_t)g_unichar_to_utf8(it->second->Codepoint, utf8));
        s_color.resize(text.size(), v[i].col);
        i += 4;
    }
    return text;
}

/**
 * @brief Nakreslí okno v několika snímcích a vrátí jeho text.
 * @return Text bez mezer (drawn_text()).
 */
static std::string draw(void)
{
    s_gui.showGideStateWindow = true;
    for (int i = 0; i < 4; i++) frame();
    TEST_ASSERT_TRUE(s_gui.showGideStateWindow);
    return drawn_text();
}

/**
 * @brief Ověří, že text okna obsahuje (nebo neobsahuje) řetězec; mezery se neporovnávají.
 * @param t    Text z draw().
 * @param what Hledaný řetězec, smí mít mezery.
 * @param want true = má být.
 */
static void check_has(const std::string &t, const char *what, bool want)
{
    std::string w;
    for (const char *c = what; *c; c++)
        if (*c != ' ') w += *c;
    const std::string msg = std::string(want ? "missing '" : "unexpected '") + w + "' in:\n" + t;
    TEST_ASSERT_TRUE_MESSAGE((t.find(w) != std::string::npos) == want, msg.c_str());
}

/** @brief Text okna má obsahovat @p what. */
#define HAS(t, what) check_has((t), (what), true)
/** @brief Text okna nemá obsahovat @p what. */
#define HAS_NOT(t, what) check_has((t), (what), false)

/* ================================================================
 * Příprava a úklid
 * ================================================================ */

/** @brief Prázdné INI, odpojená karta, dva obrazy a nový kontext ImGui. */
void setUp(void)
{
    s_ini = in_dir("gide.ini");
    s_a = make_image("a.img", 0x11);
    s_b = make_image("b.img", 0x92);
    s_saved_root = g_cfgmain;
    s_saved_cfg_dir = g_sdlapp->paths->cfg_dir;
    g_sdlapp->paths->cfg_dir = g_strdup(s_dir);
    g_remove(s_ini.c_str());
    gide_exit();
    s_tmp_root = cfgroot_new((char *)s_ini.c_str());
    g_cfgmain = s_tmp_root;
    gide_init();
    g_emulator.paused = true;

    s_gui = MyImGui();
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    s_ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(1920.0f, 1040.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    (void)ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    uit_errors_capture(&s_errors);
}

/** @brief Zruší kontext ImGui, vrátí původní konfiguraci a ověří, že ImGui nic nehlásilo. */
void tearDown(void)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(s_ctx);
    snapshot_init();
    gide_exit();
    g_cfgmain = s_saved_root;
    cfgroot_destroy(s_tmp_root);
    g_free(g_sdlapp->paths->cfg_dir);
    g_sdlapp->paths->cfg_dir = s_saved_cfg_dir;
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_errors.count, s_errors.first);
}

/* ================================================================
 * Sběr hodnot
 * ================================================================ */

/** @brief Odpojená karta: známá je jen základna a zvolený obraz, na sběrnici nic není. */
static void test_view_disconnected(void)
{
    st_GIDE_VIEW v;
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str()));
    TEST_ASSERT_EQUAL_INT(0, gide_set_base(0x30));
    gide_view_fill(&v);
    TEST_ASSERT_FALSE(v.connected);
    TEST_ASSERT_EQUAL_HEX(0x30, v.base);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_IMAGE_CARD_OFF, v.drive[0].image);
    TEST_ASSERT_EQUAL_STRING(s_a.c_str(), v.drive[0].path.c_str());
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_PROT_UNKNOWN, v.drive[0].protection);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_IMAGE_NONE, v.drive[1].image);
    TEST_ASSERT_EQUAL_STRING("", v.drive[1].path.c_str());
    for (int u = 0; u < GIDE_UNITS; u++) {
        TEST_ASSERT_FALSE(v.drive[u].present);
        TEST_ASSERT_EQUAL_HEX8(0, v.drive[u].status);
    }
}

/** @brief Po odpojení rozdělané karty v kopii nezbyde nic z jejího posledního stavu. */
static void test_view_disconnected_after_use(void)
{
    reading();
    gide_set_connected(false);
    st_GIDE_VIEW v;
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_UINT8(0, v.phase);
    TEST_ASSERT_EQUAL_HEX8(0, v.latch_hi);
    TEST_ASSERT_EQUAL_HEX8(0, v.drive[0].error);
    TEST_ASSERT_EQUAL_UINT32(0, v.drive[0].ata.total_sectors);
    TEST_ASSERT_FALSE(v.drive[0].ata.cmd_seen);
    for (unsigned r = 0; r < 16; r++) TEST_ASSERT_EQUAL_HEX8(0, v.rtc[r]);
}

/** @brief Uprostřed čtení: fáze, záchyty, poslední příkaz, LBA, slovo a zbývající sektory. */
static void test_view_running_read(void)
{
    st_GIDE_VIEW v;
    reading();
    out(0x86, GIDE_DEVCTL_NIEN); /* offset 6 fázi nemění */
    gide_view_fill(&v);
    TEST_ASSERT_TRUE(v.connected);
    TEST_ASSERT_EQUAL_UINT8(0, v.sel);
    TEST_ASSERT_EQUAL_HEX8(0x02, v.devctl);
    TEST_ASSERT_EQUAL_UINT8(1, v.phase);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE((uint8_t)(0x11 + 6 + 3 * 41), v.latch_hi, "the byte the program reads next");
    const st_GIDE_VIEW_DRIVE *d = &v.drive[0];
    TEST_ASSERT_TRUE(d->present);
    TEST_ASSERT_EQUAL_HEX8(0x58, d->status);
    TEST_ASSERT_TRUE(d->ata.cmd_seen);
    TEST_ASSERT_EQUAL_HEX8(0x20, d->ata.last_cmd);
    TEST_ASSERT_EQUAL_INT(GIDE_XFER_IN, d->ata.xfer);
    TEST_ASSERT_EQUAL_UINT32(6, d->ata.lba);
    TEST_ASSERT_EQUAL_UINT16(21, d->ata.word_pos);
    TEST_ASSERT_EQUAL_UINT16(2, d->ata.remaining);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x50, v.drive[1].status, "the other disk is idle");
    TEST_ASSERT_FALSE(v.drive[1].ata.cmd_seen);

    TEST_ASSERT_EQUAL_HEX8(v.latch_hi, in(0x88));
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_UINT8(0, v.phase);
}

/** @brief Zápis: první bajt je v dolním záchytu a čeká na horní. */
static void test_view_write_latch(void)
{
    st_GIDE_VIEW v;
    connect_ab();
    command(1, 9, 1, 0x30);
    out(0x88, 0xC3);
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_UINT8(1, v.sel);
    TEST_ASSERT_EQUAL_UINT8(1, v.phase);
    TEST_ASSERT_EQUAL_HEX8(0xC3, v.latch_lo);
    TEST_ASSERT_EQUAL_INT(GIDE_XFER_OUT, v.drive[1].ata.xfer);
    TEST_ASSERT_EQUAL_UINT16_MESSAGE(0, v.drive[1].ata.word_pos, "the word is not on the disk yet");
}

/** @brief Error a Status patří disku, který příkaz odmítl, i když je vybraný druhý. */
static void test_view_failed_command(void)
{
    st_GIDE_VIEW v;
    connect_ab();
    command(1, 60000, 1, 0x20);
    out(0x8E, 0xE0);
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_UINT8(0, v.sel);
    TEST_ASSERT_EQUAL_HEX8(0x51, v.drive[1].status);
    TEST_ASSERT_EQUAL_HEX8(GIDE_ERR_IDNF, v.drive[1].error);
    TEST_ASSERT_EQUAL_HEX8(0x50, v.drive[0].status);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0x01, v.drive[0].error, "the diagnostic code from power-on");
}

/** @brief Status a Error jsou hodnoty, které program přečte po výběru disku: SRST, chybějící disk, žádný disk. */
static void test_view_status_as_read(void)
{
    st_GIDE_VIEW v;
    gide_set_connected(true);
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_HEX8(0xFF, v.drive[0].status);
    TEST_ASSERT_EQUAL_HEX8(0xFF, v.drive[1].status);

    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str()));
    command(0, 5, 1, 0x00);
    for (int srst = 0; srst < 2; srst++) {
        out(0x86, srst ? GIDE_DEVCTL_SRST : 0);
        gide_view_fill(&v);
        TEST_ASSERT_TRUE(v.drive[0].present);
        TEST_ASSERT_FALSE(v.drive[1].present);
        for (int u = 0; u < GIDE_UNITS; u++) {
            out(0x8E, (uint8_t)(u << 4));
            TEST_ASSERT_EQUAL_HEX8(in(0x8F), v.drive[u].status);
            TEST_ASSERT_EQUAL_HEX8(in(0x89), v.drive[u].error);
        }
        TEST_ASSERT_EQUAL_HEX8(srst ? 0x80 : 0x51, v.drive[0].status);
    }
}

/** @brief Stavy obrazu: otevřený, odpojený, neotevřitelný, dočasný; cesta je ta, která platí. */
static void test_view_image_states(void)
{
    st_GIDE_VIEW v;
    connect_ab();
    gide_drive_close(0);
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_IMAGE_DETACHED, v.drive[0].image);
    TEST_ASSERT_EQUAL_STRING(s_a.c_str(), v.drive[0].path.c_str());
    TEST_ASSERT_FALSE(v.drive[0].present);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_PROT_UNKNOWN, v.drive[0].protection);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_IMAGE_OPEN, v.drive[1].image);
    TEST_ASSERT_TRUE(v.drive[1].present);

    g_remove(s_a.c_str());
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_OPEN, gide_drive_reopen(0));
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_IMAGE_FAILED, v.drive[0].image);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_ERR_OPEN, v.drive[0].open_result);

    const std::string t = make_image("temp.img", 0x33);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_open_temp(0, t.c_str(), true));
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_IMAGE_TEMP, v.drive[0].image);
    TEST_ASSERT_EQUAL_STRING(t.c_str(), v.drive[0].path.c_str());
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_PROT_TEMP, v.drive[0].protection);

    gide_drive_eject(1);
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_IMAGE_NONE, v.drive[1].image);
}

/** @brief Ochrana obrazu a její důvod: volba, soubor jen pro čtení, soubor už zapisuje druhý disk, přehrání záznamu. */
static void test_view_protection(void)
{
    st_GIDE_VIEW v;
    connect_ab();
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, true));
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_PROT_USER, v.drive[0].protection);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_PROT_NO, v.drive[1].protection);
    for (int u = 0; u < GIDE_UNITS; u++) gide_drive_set_replay_protect(u, true);
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_INT_MESSAGE(GIDE_VIEW_PROT_USER, v.drive[0].protection, "the user's choice stays");
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_PROT_REPLAY, v.drive[1].protection);
    gide_drive_set_replay_protect(1, false);

    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(0, false));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_b.c_str()));
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_PROT_IN_USE, v.drive[0].protection);

    const std::string ro = make_image("ro.img", 0x44);
    TEST_ASSERT_EQUAL_INT(0, g_chmod(ro.c_str(), 0444));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, ro.c_str()));
    gide_view_fill(&v);
    gide_drive_eject(0);
    g_chmod(ro.c_str(), 0666);
    TEST_ASSERT_EQUAL_INT(GIDE_VIEW_PROT_FILE, v.drive[0].protection);
}

/**
 * @brief Zdroj času, který se při každém dotazu posune o sekundu a dotazy počítá.
 * @param calls Počítadlo typu int.
 * @return Čas s počtem dotazů v sekundách.
 */
static int64_t ticking_now(void *calls)
{
    return 1700000000 + ++*(int *)calls;
}

/** @brief Hodiny ukazují, co by program teď přečetl, a kartě se přitom číslice neposunou. */
static void test_view_clock(void)
{
    st_GIDE_VIEW v;
    gide_set_connected(true);
    set_clock_12h();
    out(0x0E85, 0x09);
    gide_view_fill(&v);
    for (unsigned r = 0; r < 16; r++) TEST_ASSERT_EQUAL_HEX8(in((uint16_t)((r << 8) | 0x85)) & 0x0F, v.rtc[r]);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(9, v.rtc[0], "stopped clock");

    out(0x0F85, 0); /* STOP pryč, hodiny jdou */
    g_gide.card.rtc.last_now -= 600; /* od posledního přístupu programu uběhlo 10 minut */
    const st_GIDE_RTC before = g_gide.card.rtc;
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(1, v.rtc[3], "the elapsed time is visible");
    TEST_ASSERT_EQUAL_MEMORY(&before, &g_gide.card.rtc, sizeof(before));

    int calls = 0;
    gide_rtc_init(&g_gide.card.rtc, ticking_now, &calls);
    calls = 0;
    gide_view_fill(&v);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, calls, "all digits belong to one moment");
}

/**
 * @brief Vlákno testu: naplní kopii a ohlásí to.
 * @param done Příznak typu gint.
 */
static gpointer fill_thread(gpointer done)
{
    st_GIDE_VIEW v;
    gide_view_fill(&v);
    g_atomic_int_set((gint *)done, 1);
    return NULL;
}

/** @brief Kopie se bere pod zámkem stavu zařízení: čeká na něj, vrátí ho, jak byl, a drženému nevadí. */
static void test_view_takes_lock(void)
{
    connect_ab();
    gint done = 0;
    device_state_lock();
    GThread *t = g_thread_new("gide_view", fill_thread, &done);
    g_usleep(100000);
    const gint early = g_atomic_int_get(&done);
    device_state_unlock();
    g_thread_join(t);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, early, "the copy must wait for the lock");
    TEST_ASSERT_EQUAL_INT(1, done);

    st_GIDE_VIEW v;
    gide_view_fill(&v);
    TEST_ASSERT_FALSE(device_state_lock_held());
    device_state_lock();
    gide_view_fill(&v);
    const bool held = device_state_lock_held();
    device_state_unlock();
    TEST_ASSERT_TRUE(held);
}

/* ================================================================
 * Kreslení
 * ================================================================ */

/** @brief Odpojená karta: okno to říká, ukáže zvolený obraz a ostatní údaje jsou pomlčky. */
static void test_draw_disconnected(void)
{
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_a.c_str()));
    const std::string t = draw();
    HAS(t, "Connected 0");
    HAS(t, "Base address 0x80");
    HAS(t, "Selected drive -");
    HAS(t, "a.img");
    HAS(t, "State - not inserted");
    HAS(t, "Last command - -");
    HAS(t, "Time of day -");
    HAS(t, "Device Control - SRST - nIEN - - Master status - Master error - Slave status - Slave error");
    HAS_NOT(t, "BSY");
}

/** @brief Karta bez disků. */
static void test_draw_no_disks(void)
{
    gide_set_connected(true);
    const std::string t = draw();
    HAS(t, "Connected 1");
    HAS(t, "State not inserted not inserted");
    HAS(t, "Image file - -");
    HAS(t, "Total sectors - -");
    HAS(t, "0xFF");
}

/** @brief Rozdělané čtení: fáze, záchyty, příkaz, směr a poloha jsou v okně a u správného disku. */
static void test_draw_running_read(void)
{
    reading();
    const std::string t = draw();
    HAS(t, "Selected drive MASTER");
    HAS(t, "Next byte high");
    HAS(t, "Write latch 0x8F");
    HAS(t, "Read latch 0x92");
    HAS(t, "SRST 0");
    HAS(t, "nIEN 0");
    HAS(t, "State open open");
    HAS(t, "Read-only no no");
    HAS(t, "Geometry C/H/S 1 / 16 / 63 1 / 16 / 63");
    HAS(t, "Addressing LBA LBA");
    HAS(t, "Last command 0x20 READ SECTORS -");
    HAS(t, "Transfer read none");
    HAS(t, "Current LBA 0x0000006 6 -");
    HAS(t, "Position in sector 21 / 256 -");
    HAS(t, "Sectors remaining 2 -");
    TEST_ASSERT_EQUAL_HEX8(0x92, in(0x88));
    HAS(draw(), "Next byte low");
}

/** @brief Bity Error jsou zvýrazněné jen u disku, který má ve Status bit ERR; jinak jsou šedé. */
static void test_draw_error_valid(void)
{
    connect_ab();
    command(0, 2000, 1, 0x20); /* za koncem obrazu: IDNF */
    const std::string t = draw();
    const size_t master = t.find("0MCR"), slave = t.find("0MCR", master + 1);
    TEST_ASSERT_TRUE(master != std::string::npos && slave != std::string::npos);
    /* číslice bitu MCR je 0 u obou disků a oba pásy mají stejnou průhlednost, liší se jen platností */
    TEST_ASSERT_TRUE_MESSAGE(s_color[master] != s_color[slave], "the bits without ERR are grey");
    command(1, 2000, 1, 0x20);
    (void)draw();
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(s_color[master], s_color[slave], "both disks have ERR");
}

/** @brief IDENTIFY DEVICE a zápis: jména příkazů, směr a LBA jen tam, kde nějaká je. */
static void test_draw_identify_and_write(void)
{
    connect_ab();
    command(0, 0, 1, 0xEC);
    command(1, 9, 1, 0x30);
    const std::string t = draw();
    HAS(t, "Selected drive SLAVE");
    HAS(t, "Last command 0xEC IDENTIFY DEVICE 0x30 WRITE SECTORS");
    HAS(t, "Transfer read write");
    HAS(t, "Current LBA - 0x0000009 9");
}

/** @brief Jméno každého příkazu, který disk umí; neznámý má otazník. */
static void test_draw_command_names(void)
{
    static const struct { uint8_t cmd; const char *name; } k[] = {
        { 0x10, "0x10 RECALIBRATE" }, { 0x1F, "0x1F RECALIBRATE" }, { 0x21, "0x21 READ SECTORS" },
        { 0x31, "0x31 WRITE SECTORS" }, { 0x70, "0x70 SEEK" }, { 0x7F, "0x7F SEEK" },
        { 0x91, "0x91 INITIALIZE DEVICE PARAMETERS" }, { 0xE7, "0xE7 FLUSH CACHE" },
        { 0xEF, "0xEF SET FEATURES" }, { 0x00, "0x00 ?" }, { 0x80, "0x80 ?" },
        { 0x90, "0x90 EXECUTE DEVICE DIAGNOSTIC" },
    };
    connect_ab();
    for (size_t i = 0; i < G_N_ELEMENTS(k); i++) {
        command(0, 0, 1, k[i].cmd);
        HAS(draw(), k[i].name);
    }
}

/** @brief Registry: hodnoty, které program zapsal, u obou disků stejně, válec jako šestnáct bitů. */
static void test_draw_registers(void)
{
    connect_ab();
    command(1, 0x1234, 7, 0xE7);
    out(0x89, 0x5C);
    out(0x8D, 0xAB);
    out(0x8E, 0x0A);
    const std::string t = draw();
    HAS(t, "Features 0x5C 0x5C");
    HAS(t, "Sector count 0x07 7 0x07 7");
    HAS(t, "Sector number 0x34 52 0x34 52");
    HAS(t, "Cylinder 0xAB12 43794 0xAB12 43794");
    HAS(t, "Drive / head 0x0A 0x0A");
    HAS(t, "Addressing CHS CHS");
}

/** @brief Odpojený, neotevřitelný, dočasný a chráněný obraz: slova z menu a důvod ochrany. */
static void test_draw_image_states(void)
{
    connect_ab();
    gide_drive_close(0);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(1, true));
    std::string t = draw();
    HAS(t, "State image detached open");
    HAS(t, "Read-only - yes (user)");
    g_remove(s_a.c_str());
    gide_drive_reopen(0);
    HAS(draw(), "State cannot be opened open");
    const std::string tmp = make_image("temp.img", 0x33);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_open_temp(0, tmp.c_str(), true));
    t = draw();
    HAS(t, "State temporary open");
    HAS(t, "Read-only yes (set on insertion) yes (user)");
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_open_temp(0, make_image("temp2.img", 0x33).c_str(), false));
    HAS(draw(), "Read-only no yes (user)");
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_set_readonly(1, false));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, s_b.c_str()));
    HAS(draw(), "Read-only yes (file in use) no");
}

/** @brief Kapacita: pod 1 MB v KB, od 1 MB v celých MB. */
static void test_draw_capacity(void)
{
    const std::string small = in_dir("small.img"), big = in_dir("big.img");
    TEST_ASSERT_TRUE(g_file_set_contents(small.c_str(), std::string(2047 * 512, 0).data(), 2047 * 512, NULL));
    TEST_ASSERT_TRUE(g_file_set_contents(big.c_str(), std::string(2048 * 512, 0).data(), 2048 * 512, NULL));
    connect_ab();
    HAS(draw(), "Total sectors 1008 (504 KB) 1008 (504 KB)");
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, small.c_str()));
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(1, big.c_str()));
    HAS(draw(), "Total sectors 2047 (1023 KB) 2048 (1 MB)");
}

/** @brief Držený softwarový reset: příznak v pruhu a Status 80h obou disků. */
static void test_draw_srst(void)
{
    reading();
    out(0x86, GIDE_DEVCTL_SRST | GIDE_DEVCTL_NIEN);
    const std::string t = draw();
    HAS(t, "Device Control 0x06");
    HAS(t, "SRST 1");
    HAS(t, "nIEN 1");
    const size_t first = t.find("0x80", t.find("SRST1"));
    TEST_ASSERT_TRUE(first != std::string::npos);
    TEST_ASSERT_TRUE_MESSAGE(t.find("0x80", first + 4) != std::string::npos, "both disks show BSY");
    HAS(t, "Transfer none none");
}

/** @brief Hodiny: datum a čas z číslic karty v obou režimech, den, příznaky a perioda. */
static void test_draw_clock(void)
{
    gide_set_connected(true);
    set_clock_12h();
    out(0x0E85, 0x09); /* t1 t0 = 10, MASK */
    std::string t = draw();
    HAS(t, "Date 26-12-17");
    HAS(t, "Time of day 02:05:09 PM");
    HAS(t, "Day of week 4 (Thursday)");
    HAS(t, "Mode 12 h");
    HAS(t, "HOLD 0 STOP 1 RESET 0 TEST 0 MASK 1 ITRPT/STND 0");
    HAS(t, "Period 1 min");

    out(0x0D85, GIDE_RTC_D_HOLD);
    out(0x0585, 1); /* desítky hodin: 12 AM */
    out(0x0E85, 0x02);
    t = draw();
    HAS(t, "Time of day 12:05:09 AM");
    HAS(t, "HOLD 1 STOP 1 RESET 0 TEST 0 MASK 0 ITRPT/STND 1");
    HAS(t, "Period 1/64 s");

    out(0x0F85, GIDE_RTC_F_24H | GIDE_RTC_F_STOP | GIDE_RTC_F_TEST | GIDE_RTC_F_RESET);
    out(0x0085, 0x0B); /* neplatná číslice zůstane vidět */
    out(0x0C85, 7);
    t = draw();
    HAS(t, "Time of day 12:05:0B Day of week");
    HAS(t, "Mode 24 h");
    HAS(t, "RESET 1 TEST 1");
    HAS(t, "Day of week 7 Mode");
}

/** @brief Velmi dlouhá cesta okno nerozšíří ani nezvýší. */
static void test_draw_long_path(void)
{
    connect_ab();
    draw();
    const ImVec2 size = ImGui::FindWindowByName(WIN_ID)->Size;
    /* celá cesta 240 znaků: delší než buňka, i s příponou dočasného souboru pod 260 znaky Windows */
    const size_t dir = strlen(s_dir);
    TEST_ASSERT_TRUE_MESSAGE(dir < 140, "temporary directory too long for this test");
    std::string name(240 - dir - 5, 'x');
    name += ".img";
    const std::string p = make_image(name.c_str(), 0x55);
    TEST_ASSERT_EQUAL_INT(GIDE_IMG_OK, gide_drive_insert(0, p.c_str()));
    const std::string t = draw();
    HAS(t, "xxx.img");
    HAS_NOT(t, name.c_str());
    TEST_ASSERT_EQUAL_FLOAT(size.x, ImGui::FindWindowByName(WIN_ID)->Size.x);
    TEST_ASSERT_EQUAL_FLOAT(size.y, ImGui::FindWindowByName(WIN_ID)->Size.y);
}

/** @brief Okno se vejde na plochu 1920 x 1040 bez posuvníku. */
static void test_draw_fits(void)
{
    reading();
    draw();
    const ImGuiWindow *w = ImGui::FindWindowByName(WIN_ID);
    TEST_ASSERT_FALSE(w->ScrollbarX || w->ScrollbarY);
    TEST_ASSERT_TRUE(w->Size.y <= 1040.0f && w->Size.x <= 1000.0f);
}

/** @brief Kreslení nezmění v kartě ani bajt a otisk stroje zůstane. */
static void test_draw_changes_nothing(void)
{
    static st_MACHINE_HASH h0, h1;
    reading();
    g_gide.card.rtc.last_now -= 1000; /* poslední čtení hodin programem bylo dávno */
    machine_hash_compute(MACHINE_HASH_ALL_PARTS, MACHINE_HASH_FLAG_INCLUDE_MEDIA, &h0);
    const st_GIDE before = g_gide;
    draw();
    TEST_ASSERT_EQUAL_MEMORY(&before, &g_gide, sizeof(before));
    machine_hash_compute(MACHINE_HASH_ALL_PARTS, MACHINE_HASH_FLAG_INCLUDE_MEDIA, &h1);
    TEST_ASSERT_EQUAL_STRING(h0.total, h1.total);
    TEST_ASSERT_FALSE_MESSAGE(device_state_lock_held(), "the window keeps no lock");
}

/** @brief Po načtení snapshotu pokračuje přenos, poslední příkaz ale okno nezná. */
static void test_draw_after_snapshot(void)
{
    uint8_t *buf = NULL;
    size_t size = 0;
    reading();
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_save_to_buffer("window test", &buf, &size));
    TEST_ASSERT_EQUAL_INT(SNAPSHOT_OK, snapshot_load_from_buffer(buf, size));
    g_free(buf);
    const std::string t = draw();
    HAS(t, "Last command - -");
    HAS(t, "Transfer read none");
    HAS(t, "Current LBA 0x0000006 6 -");
}

/** @brief Esc v okně s fokusem okno zavře. */
static void test_escape_closes(void)
{
    draw();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    frame();
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    frame();
    TEST_ASSERT_FALSE(s_gui.showGideStateWindow);
}

/* ================================================================
 * Nabídka Debugger > Storage
 * ================================================================ */

/** @brief Jeden snímek s nabídkou Debugger. */
static void menu_frame(void)
{
    ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(500.0f, 120.0f));
    ImGui::Begin("host", NULL, ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoTitleBar);
    if (ImGui::BeginMenuBar()) {
        imgui_menu_debugger(DBG_MENU_CALLER_TOPMENU);
        ImGui::EndMenuBar();
    }
    ImGui::End();
    ImGui::EndFrame();
}

/**
 * @brief Najede v nabídce na prvek se značkou a počká, až se otevře podmenu.
 * @param mark Značka (ui_test_mark()).
 */
static void menu_hover(const char *mark)
{
    const ImVec4 r = ui_test_rect(mark);
    TEST_ASSERT_TRUE_MESSAGE(r.z > r.x && r.w > r.y, mark);
    ImGui::GetIO().AddMousePosEvent((r.x + r.z) / 2, (r.y + r.w) / 2);
    for (int i = 0; i < 4; i++) menu_frame();
}

/**
 * @brief Klikne v nabídce na prvek se značkou.
 * @param mark Značka (ui_test_mark()).
 */
static void menu_click(const char *mark)
{
    menu_hover(mark);
    ImGui::GetIO().AddMouseButtonEvent(0, true);
    menu_frame();
    ImGui::GetIO().AddMouseButtonEvent(0, false);
    for (int i = 0; i < 3; i++) menu_frame();
}

/** @brief Položka Debugger > Storage > GIDE State okno otevře a druhým stiskem zavře. */
static void test_debugger_menu(void)
{
    for (int i = 0; i < 2; i++) {
        for (int f = 0; f < 3; f++) menu_frame();
        menu_click("menu_dbg.menu");
        menu_hover("menu_dbg.storage");
        menu_click("menu_dbg.gide_state");
        TEST_ASSERT_EQUAL_INT(i == 0, s_gui.showGideStateWindow);
        TEST_ASSERT_FALSE(s_gui.showIde8StateWindow);
    }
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
    s_dir = mztest_tmpdir_make("ui_gide_state_XXXXXX");
    UNITY_BEGIN();
    RUN_TEST(test_view_disconnected);
    RUN_TEST(test_view_disconnected_after_use);
    RUN_TEST(test_view_running_read);
    RUN_TEST(test_view_write_latch);
    RUN_TEST(test_view_failed_command);
    RUN_TEST(test_view_status_as_read);
    RUN_TEST(test_view_image_states);
    RUN_TEST(test_view_protection);
    RUN_TEST(test_view_clock);
    RUN_TEST(test_view_takes_lock);
    RUN_TEST(test_draw_disconnected);
    RUN_TEST(test_draw_no_disks);
    RUN_TEST(test_draw_running_read);
    RUN_TEST(test_draw_error_valid);
    RUN_TEST(test_draw_identify_and_write);
    RUN_TEST(test_draw_command_names);
    RUN_TEST(test_draw_registers);
    RUN_TEST(test_draw_image_states);
    RUN_TEST(test_draw_capacity);
    RUN_TEST(test_draw_srst);
    RUN_TEST(test_draw_clock);
    RUN_TEST(test_draw_long_path);
    RUN_TEST(test_draw_fits);
    RUN_TEST(test_draw_changes_nothing);
    RUN_TEST(test_draw_after_snapshot);
    RUN_TEST(test_escape_closes);
    RUN_TEST(test_debugger_menu);
    int result = UNITY_END();
    mztest_tmpdir_finish(result);
    mztest_teardown();
    return result;
}
