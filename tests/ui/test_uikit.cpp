/**
 * @file   test_uikit.cpp
 * @brief  Testy sdíleného modulu UI (src/ui-imgui/uikit/): tokeny vzhledu, měřítko a jeho přenos do ImGui, rám okna.
 *
 * Bez okna SDL a bez rendereru: testy tokenů pracují jen s hodnotami maker,
 * testy měřítka se stavem modulu ui_scale a s kontextem ImGui, který nic
 * nekreslí (uk_context_create()); testy uložení ručního měřítka s dočasným
 * INI souborem v pracovním adresáři testu; testy písem se soubory
 * z MZTEST_UI_RES_DIR (adresář ui_resources/imgui zdrojového stromu).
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
#include <glib/gstdio.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "ui-imgui/overlay/overlay_style.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgroot.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_scale_cfg.h"
#include "ui-imgui/uikit/ui_shortcut.h"
#include "ui-imgui/uikit/ui_theme.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_window.h"


extern "C" {
#include "unity.h"
}

/** @brief Příprava před testem (rozhraní Unity): měřítko UI ve výchozím stavu (monitor 1,0, ruční 100 %). */
void setUp(void)
{
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
}

/** @brief Úklid po testu (rozhraní Unity). */
void tearDown(void)
{
}

/**
 * @brief Sdílené tokeny barev mají hodnoty overlay menu a OVL_COL_* jsou jejich aliasy.
 *
 * Hodnoty dvou tokenů se hlídají doslovně (akcent a plocha), všech 21 barev
 * pak shodou OVL_COL_X == UI_COL_X.
 */
static void test_tokens_match_overlay(void)
{
    TEST_ASSERT_EQUAL_HEX32(IM_COL32(0x00, 0x90, 0xFF, 0xFF), UI_COL_ACCENT);
    TEST_ASSERT_EQUAL_HEX32(IM_COL32(0x11, 0x11, 0x13, 0xFF), UI_COL_PANEL);

    TEST_ASSERT_EQUAL_HEX32(UI_COL_PANEL, OVL_COL_PANEL);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_CARD, OVL_COL_CARD);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_RAISED, OVL_COL_RAISED);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_SELECTED, OVL_COL_SELECTED);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_PRESSED, OVL_COL_PRESSED);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_BORDER, OVL_COL_BORDER);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_BORDER_STRONG, OVL_COL_BORDER_STRONG);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_MUTED_DIM, OVL_COL_MUTED_DIM);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_MUTED, OVL_COL_MUTED);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_BORDER_CONTROL, OVL_COL_BORDER_CONTROL);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_TEXT_DISABLED, OVL_COL_TEXT_DISABLED);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_TEXT_SECONDARY, OVL_COL_TEXT_SECONDARY);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_TEXT, OVL_COL_TEXT);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_ACCENT, OVL_COL_ACCENT);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_ACCENT_TEXT, OVL_COL_ACCENT_TEXT);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_GREEN, OVL_COL_GREEN);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_GREEN_TEXT, OVL_COL_GREEN_TEXT);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_AMBER, OVL_COL_AMBER);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_RED, OVL_COL_RED);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_RED_TEXT, OVL_COL_RED_TEXT);
    TEST_ASSERT_EQUAL_HEX32(UI_COL_KNOB, OVL_COL_KNOB);

    /* rozměrové tokeny v logických pixelech */
    TEST_ASSERT_EQUAL_FLOAT(8.0f, UI_GRID);
    TEST_ASSERT_EQUAL_FLOAT(16.0f, UI_WINDOW_PAD);
    TEST_ASSERT_EQUAL_FLOAT(8.0f, UI_ROW_GAP);
    TEST_ASSERT_EQUAL_FLOAT(16.0f, UI_GROUP_GAP);
    TEST_ASSERT_EQUAL_FLOAT(28.0f, UI_CONTROL_H);
    TEST_ASSERT_EQUAL_FLOAT(6.0f, UI_RADIUS_CONTROL);
    TEST_ASSERT_EQUAL_FLOAT(8.0f, UI_RADIUS_CARD);
    TEST_ASSERT_EQUAL_FLOAT(16.0f, UI_FONT_BASE);
}

/**
 * @brief Výpočet měřítka UI: součin složek, neplatné měřítko monitoru jako 1,0, oříznutí ručního měřítka.
 */
static void test_scale_compute(void)
{
    TEST_ASSERT_EQUAL_FLOAT(1.75f, ui_scale_compute(1.75f, 100));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_compute(1.0f, 100));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_compute(0.0f, 100));
    TEST_ASSERT_EQUAL_FLOAT(0.75f, ui_scale_compute(1.0f, 10));
    TEST_ASSERT_EQUAL_FLOAT(1.5f, ui_scale_compute(1.0f, 400));

    /* neplatné měřítko monitoru: záporné, mimo rozsah, NaN, nekonečno */
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_compute(-1.0f, 100));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_compute(0.25f, 100));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_compute(8.0f, 100));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_compute(NAN, 100));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_compute(INFINITY, 100));
    /* meze rozsahu jsou platné */
    TEST_ASSERT_EQUAL_FLOAT(0.5f, ui_scale_compute(UI_SCALE_MONITOR_MIN, 100));
    TEST_ASSERT_EQUAL_FLOAT(4.0f, ui_scale_compute(UI_SCALE_MONITOR_MAX, 100));
    /* obě složky zároveň */
    TEST_ASSERT_EQUAL_FLOAT(1.75f * 1.25f, ui_scale_compute(1.75f, 125));

    /* měřítko okna a hustota pixelů: Retina (2,0 / 2,0), Windows 150 % (1,5 / 1,0), Retina se zvětšeným textem */
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_monitor_from_window(2.0f, 2.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.5f, ui_scale_monitor_from_window(1.5f, 1.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.25f, ui_scale_monitor_from_window(2.5f, 2.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.5f, ui_scale_monitor_from_window(1.5f, 0.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.5f, ui_scale_monitor_from_window(1.5f, -1.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.5f, ui_scale_monitor_from_window(1.5f, NAN));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, ui_scale_monitor_from_window(0.0f, 2.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_compute(ui_scale_monitor_from_window(0.0f, 2.0f), 100));
}

/**
 * @brief Stav měřítka: výchozí hodnoty, nastavení obou složek a jejich úprava na platné hodnoty.
 */
static void test_scale_state(void)
{
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_get());
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_get_monitor());
    TEST_ASSERT_EQUAL_INT(UI_SCALE_USER_DEFAULT, ui_scale_get_user_percent());

    ui_scale_set_monitor(1.75f);
    TEST_ASSERT_EQUAL_FLOAT(1.75f, ui_scale_get_monitor());
    TEST_ASSERT_EQUAL_FLOAT(1.75f, ui_scale_get());

    ui_scale_set_user_percent(10);
    TEST_ASSERT_EQUAL_INT(UI_SCALE_USER_MIN, ui_scale_get_user_percent());
    ui_scale_set_user_percent(400);
    TEST_ASSERT_EQUAL_INT(UI_SCALE_USER_MAX, ui_scale_get_user_percent());
    TEST_ASSERT_EQUAL_FLOAT(1.75f * 1.5f, ui_scale_get());

    /* headless běh a běh bez okna: měřítko monitoru nejde zjistit (0) a vyjde 1,0 */
    ui_scale_set_monitor(0.0f);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_get_monitor());
    ui_scale_set_monitor(NAN);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_scale_get_monitor());
}

/**
 * @brief Převod logických pixelů: zaokrouhlení na celé pixely, nenulový vstup dá aspoň 1, nula zůstane nulou.
 */
static void test_scale_px(void)
{
    ui_scale_set_monitor(1.75f);
    TEST_ASSERT_EQUAL_FLOAT(1260.0f, ui_px(720.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_px(0.2f));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, ui_px(0.0f));
    /* zaokrouhlení: 3 * 1,75 = 5,25 -> 5; 5 * 1,75 = 8,75 -> 9; 2 * 1,75 = 3,5 -> 4 */
    TEST_ASSERT_EQUAL_FLOAT(5.0f, ui_px(3.0f));
    TEST_ASSERT_EQUAL_FLOAT(9.0f, ui_px(5.0f));
    TEST_ASSERT_EQUAL_FLOAT(4.0f, ui_px(2.0f));
    /* záporné rozměry (odsazení) zrcadlově */
    TEST_ASSERT_EQUAL_FLOAT(-1260.0f, ui_px(-720.0f));
    TEST_ASSERT_EQUAL_FLOAT(-1.0f, ui_px(-0.2f));

    const ImVec2 v = ui_px2(720.0f, 514.0f);
    TEST_ASSERT_EQUAL_FLOAT(1260.0f, v.x);
    TEST_ASSERT_EQUAL_FLOAT(900.0f, v.y); /* 514 * 1,75 = 899,5 -> 900 */

    ui_scale_set_monitor(1.0f);
    TEST_ASSERT_EQUAL_FLOAT(720.0f, ui_px(720.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ui_px(0.2f));
}

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s vestavěným písmem.
 *
 * Renderer se jen předstírá příznakem ImGuiBackendFlags_RendererHasTextures
 * (dynamická písma 1.92); snímky se nekreslí, jen se počítá rozvržení.
 *
 * @return Vytvořený kontext (je aktuální); ruší ho uk_context_destroy().
 */
static ImGuiContext *uk_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(1280.0f, 720.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefaultVector();
    return ctx;
}

/**
 * @brief Zruší kontext z uk_context_create().
 *
 * Textury atlasu, které by renderer měl vytvořit, označí za zrušené
 * (žádný renderer neexistuje a ImGui při rušení kontextu hlídá, že po
 * rendereru nic nezbylo). Náhradní okna systému z uk_viewports_enable()
 * zruší a hlavnímu viewportu vrátí prázdný ukazatel na okno systému
 * (ImGui při rušení kontextu hlídá i to).
 *
 * @param ctx Kontext z uk_context_create().
 */
static void uk_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    if (ImGui::GetIO().BackendFlags & ImGuiBackendFlags_PlatformHasViewports) {
        ImGui::DestroyPlatformWindows();
        ImGui::GetMainViewport()->PlatformHandle = NULL;
    }
    ImGui::DestroyContext(ctx);
}

/**
 * @brief Velikost písma ImGui se řídí měřítkem UI: 28 px při 1,75 a 16 px při 1,0.
 *
 * Hlídá i ruční měřítko, opakované volání (hodnoty se nenásobí), volání
 * uvnitř snímku (projeví se od dalšího snímku) a to, že velikost předaná
 * PushFont() je v logických pixelech.
 */
static void test_font_size_follows_scale(void)
{
    /* bez kontextu ImGui volání nic nedělá a nespadne (headless běh) */
    TEST_ASSERT_NULL(ImGui::GetCurrentContext());
    ui_scale_apply_to_imgui();

    ImGuiContext *ctx = uk_context_create();
    ImGuiStyle &style = ImGui::GetStyle();

    ui_scale_set_monitor(1.75f);
    ui_scale_apply_to_imgui();
    ImGui::NewFrame();
    TEST_ASSERT_EQUAL_FLOAT(28.0f, ImGui::GetFontSize());
    TEST_ASSERT_EQUAL_FLOAT(UI_FONT_BASE, style.FontSizeBase);
    /* PushFont() bere logické pixely: 8 -> 14 skutečných */
    ImGui::PushFont(NULL, 8.0f);
    TEST_ASSERT_EQUAL_FLOAT(14.0f, ImGui::GetFontSize());
    ImGui::PopFont();
    TEST_ASSERT_EQUAL_FLOAT(28.0f, ImGui::GetFontSize());
    ImGui::EndFrame();

    /* opakované volání měřítko nenásobí */
    ui_scale_apply_to_imgui();
    ui_scale_apply_to_imgui();
    ImGui::NewFrame();
    TEST_ASSERT_EQUAL_FLOAT(28.0f, ImGui::GetFontSize());
    TEST_ASSERT_EQUAL_FLOAT(1.75f, style.FontScaleDpi);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, style.FontScaleMain);
    ImGui::EndFrame();

    ui_scale_set_monitor(1.0f);
    ui_scale_apply_to_imgui();
    ImGui::NewFrame();
    TEST_ASSERT_EQUAL_FLOAT(16.0f, ImGui::GetFontSize());
    ImGui::EndFrame();

    /* ruční měřítko: 16 * 1,75 * 1,25 = 35 */
    ui_scale_set_monitor(1.75f);
    ui_scale_set_user_percent(125);
    ui_scale_apply_to_imgui();
    ImGui::NewFrame();
    TEST_ASSERT_EQUAL_FLOAT(35.0f, ImGui::GetFontSize());
    /* změna uvnitř snímku (i při jiném právě platném písmu) se projeví od dalšího snímku */
    ImGui::PushFont(NULL, 10.0f);
    ui_scale_set_user_percent(100);
    ui_scale_apply_to_imgui();
    ImGui::PopFont();
    ImGui::EndFrame();
    ImGui::NewFrame();
    TEST_ASSERT_EQUAL_FLOAT(28.0f, ImGui::GetFontSize());
    TEST_ASSERT_EQUAL_FLOAT(UI_FONT_BASE, style.FontSizeBase);
    ImGui::EndFrame();

    /* neplatné měřítko monitoru (okno chybí, dotaz selhal) dá 1,0 */
    ui_scale_set_monitor(0.0f);
    ui_scale_apply_to_imgui();
    ImGui::NewFrame();
    TEST_ASSERT_EQUAL_FLOAT(16.0f, ImGui::GetFontSize());
    ImGui::EndFrame();

    uk_context_destroy(ctx);
}

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s prázdným atlasem písem.
 *
 * Jako uk_context_create(), jen bez vestavěného písma: atlas plní test
 * (ui_fonts_load()).
 *
 * @return Vytvořený kontext (je aktuální); ruší ho uk_context_destroy().
 */
static ImGuiContext *uk_context_create_empty(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(1280.0f, 720.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    return ctx;
}

/**
 * @brief Glyf znaku v písmu při velikosti 16 px, bez náhradního glyfu.
 * @param font Písmo. @param c Kódový bod.
 * @return Glyf; NULL = písmo znak nemá v žádném zdroji.
 */
static const ImFontGlyph *uk_glyph(ImFont *font, unsigned int c)
{
    return font->GetFontBaked(16.0f)->FindGlyphNoFallback((ImWchar)c);
}

/**
 * @brief Jméno zdroje, ze kterého písmo bere glyf znaku.
 * @param font Písmo. @param c Kódový bod.
 * @return Jméno zdroje (jméno souboru písma); "" = písmo znak nemá.
 */
static const char *uk_glyph_source(ImFont *font, unsigned int c)
{
    const ImFontGlyph *glyph = uk_glyph(font, c);
    return glyph ? font->Sources[glyph->SourceIdx]->Name : "";
}

/**
 * @brief Počet zdrojů atlasu, jejichž jméno obsahuje daný text.
 * @param atlas Atlas písem. @param name Hledaná část jména zdroje.
 * @return Počet zdrojů.
 */
static int uk_source_count(ImFontAtlas *atlas, const char *name)
{
    int n = 0;
    for (int i = 0; i < atlas->Sources.Size; i++)
        if (strstr(atlas->Sources[i].Name, name)) n++;
    return n;
}

/**
 * @brief Skladba písem UI: základní písmo Inter pokrývá znaky dodávaných jazyků samo, neproporcionální je JetBrains Mono.
 *
 * Hlídá: znaky češtiny, slovenštiny, polštiny, němčiny, francouzštiny,
 * španělštiny, maďarské ő, ukrajinské ї є ґ a výpustku ze zdroje Inter
 * (ne ze zálohy); znaky, které Inter nemá, ze zálohy DroidSans; znaky Sharp
 * (mzglyphs) v základním i neproporcionálním písmu; stejnou šířku číslic
 * a písmen A až F v neproporcionálním písmu; že overlay menu a okna sdílejí
 * tytéž objekty písem a žádný soubor písma není v atlasu dvakrát; a že
 * velikost písma zůstává 16 px krát měřítko pro obě písma.
 */
static void test_glyph_coverage(void)
{
    ImGuiContext *ctx = uk_context_create_empty();
    ImGuiIO &io = ImGui::GetIO();
    const bool loaded = ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    if (!loaded) {
        uk_context_destroy(ctx);
        TEST_IGNORE_MESSAGE("UI font files are not available");
    }
    ImFont *base = io.Fonts->Fonts[0];
    ImFont *mono = ui_font_mono();
    TEST_ASSERT_NOT_NULL(mono);
    TEST_ASSERT_NOT_NULL(ui_font_bold());
    TEST_ASSERT_NOT_NULL(ui_font_icons());
    TEST_ASSERT_NOT_NULL(strstr(base->Sources[0]->Name, "Inter-Regular"));
    TEST_ASSERT_NOT_NULL(strstr(mono->Sources[0]->Name, "JetBrainsMono"));

    /* základní písmo: znaky dodávaných jazyků z prvního zdroje (Inter), ne ze zálohy */
    static const unsigned int text_chars[] = {
        0x011B, 0x0161, 0x010D, 0x0159, 0x017E, 0x00FD, 0x00E1, 0x00ED, 0x00E9, 0x00FA, 0x016F, 0x010F, 0x0165, 0x0148, 0x00F3, /* ě š č ř ž ý á í é ú ů ď ť ň ó */
        0x011A, 0x0160, 0x010C, 0x0158, 0x017D, 0x00DD, 0x00C1, 0x00CD, 0x00C9, 0x00DA, 0x016E, 0x010E, 0x0164, 0x0147, 0x00D3, /* verzálky */
        0x00DF, 0x0142, 0x00F1, 0x00E7, 0x0151, /* ß ł ñ ç ő */
        0x0457, 0x0454, 0x0491, /* ї є ґ */
        0x2026, /* výpustka */
        0x2318 /* znak Cmd v textech zkratek na macOS */};
    for (unsigned int c : text_chars) {
        char msg[32];
        snprintf(msg, sizeof(msg), "U+%04X", c);
        const ImFontGlyph *glyph = uk_glyph(base, c);
        TEST_ASSERT_NOT_NULL_MESSAGE(glyph, msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, (int)glyph->SourceIdx, msg);
    }
    /* znaky rozsahů latinky a cyrilice, které Inter nemá, dodá záloha DroidSans (je-li soubor k dispozici) */
    if (uk_source_count(io.Fonts, "DroidSans") > 0) {
        TEST_ASSERT_NOT_NULL(strstr(uk_glyph_source(base, 0x0149), "DroidSans"));
        TEST_ASSERT_NOT_NULL(strstr(uk_glyph_source(base, 0x047A), "DroidSans"));
    }
    /* znaky Sharp: v základním písmu i tam, kde má lucide.ttf ikonu (U+E14D) */
    if (uk_source_count(io.Fonts, "mzglyphs") > 0) {
        TEST_ASSERT_NOT_NULL(strstr(uk_glyph_source(base, 0xE100), "mzglyphs"));
        TEST_ASSERT_NOT_NULL(strstr(uk_glyph_source(base, 0xE14D), "mzglyphs"));
        TEST_ASSERT_NOT_NULL(strstr(uk_glyph_source(base, 0xE000), "mzglyphs"));
        TEST_ASSERT_NOT_NULL(strstr(uk_glyph_source(mono, 0xE100), "mzglyphs"));
        TEST_ASSERT_NOT_NULL(strstr(uk_glyph_source(mono, 0xE14D), "mzglyphs"));
        TEST_ASSERT_EQUAL_INT_MESSAGE(2, uk_source_count(io.Fonts, "mzglyphs"), "mzglyphs.ttf is merged into the base and the monospace font");
    }
    /* ikony výběru souborů v základním písmu, ikony Lucide jen ve svém písmu */
    TEST_ASSERT_NOT_NULL(uk_glyph(base, 0xF07B));
    TEST_ASSERT_NOT_NULL(strstr(uk_glyph_source(ui_font_icons(), 0xE14D), "lucide"));

    /* neproporcionální písmo: číslice a A až F z prvního zdroje a stejně široké */
    const float advance = uk_glyph(mono, '0') ? uk_glyph(mono, '0')->AdvanceX : 0.0f;
    TEST_ASSERT_TRUE(advance > 0.0f);
    for (const char *c = "0123456789ABCDEFabcdef xX$:.,-+"; *c; c++) {
        const ImFontGlyph *glyph = uk_glyph(mono, (unsigned char)*c);
        TEST_ASSERT_NOT_NULL(glyph);
        TEST_ASSERT_EQUAL_INT(0, (int)glyph->SourceIdx);
        TEST_ASSERT_EQUAL_FLOAT(advance, glyph->AdvanceX);
    }

    /* overlay menu a okna sdílejí tytéž objekty písem; žádný soubor písma není v atlasu dvakrát */
    TEST_ASSERT_TRUE(overlay_font_ui() == base);
    TEST_ASSERT_TRUE(overlay_font_mono() == mono);
    TEST_ASSERT_TRUE(overlay_font_ui_bold() == ui_font_bold());
    TEST_ASSERT_TRUE(overlay_font_icons() == ui_font_icons());
    TEST_ASSERT_EQUAL_INT(4, io.Fonts->Fonts.Size);
    TEST_ASSERT_EQUAL_INT(1, uk_source_count(io.Fonts, "Inter-Regular"));
    TEST_ASSERT_EQUAL_INT(1, uk_source_count(io.Fonts, "Inter-SemiBold"));
    TEST_ASSERT_EQUAL_INT(1, uk_source_count(io.Fonts, "JetBrainsMono"));
    TEST_ASSERT_EQUAL_INT(1, uk_source_count(io.Fonts, "lucide"));
    TEST_ASSERT_EQUAL_INT(0, uk_source_count(io.Fonts, "Cousine"));

    /* velikost písma (výška řádku) se výměnou písem nemění: 16 px krát měřítko, i pro neproporcionální písmo */
    ui_scale_set_monitor(1.75f);
    ui_scale_apply_to_imgui();
    ImGui::NewFrame();
    TEST_ASSERT_TRUE(ImGui::GetFont() == base);
    TEST_ASSERT_EQUAL_FLOAT(28.0f, ImGui::GetFontSize());
    ImGui::PushFont(mono, 0.0f);
    TEST_ASSERT_EQUAL_FLOAT(28.0f, ImGui::GetFontSize());
    /* šířka znaku je 0,6 em a nemusí být celé číslo: text o n znacích je široký n krát posun (CalcTextSize zaokrouhluje nahoru) */
    TEST_ASSERT_EQUAL_FLOAT(ceilf(uk_glyph(mono, '0') ? mono->GetFontBaked(28.0f)->FindGlyphNoFallback((ImWchar)'F')->AdvanceX * 4.0f : 0.0f), ImGui::CalcTextSize("FFFF").x);
    TEST_ASSERT_EQUAL_FLOAT(ImGui::CalcTextSize("0000").x, ImGui::CalcTextSize("FFFF").x);
    ImGui::PopFont();
    ImGui::EndFrame();

    uk_context_destroy(ctx);
}

/**
 * @brief Bez souborů písem inicializace nespadne: základem je vestavěné písmo a velikost písma odpovídá měřítku.
 *
 * Případ čistého sestavení bez adresáře ui_resources vedle binárky. Hlídá
 * i neexistující adresář zadaný jako NULL a volání bez atlasu.
 */
static void test_missing_fonts_fallback(void)
{
    TEST_ASSERT_FALSE(ui_fonts_load(NULL, MZTEST_UI_RES_DIR));

    const char *const dirs[] = {"no-such-ui-resources/imgui", NULL};
    for (const char *dir : dirs) {
        ImGuiContext *ctx = uk_context_create_empty();
        ImGuiIO &io = ImGui::GetIO();
        TEST_ASSERT_FALSE(ui_fonts_load(io.Fonts, dir));
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, io.Fonts->Fonts.Size, "only the built-in font");
        TEST_ASSERT_NULL(ui_font_mono());
        TEST_ASSERT_NULL(ui_font_bold());
        TEST_ASSERT_NULL(ui_font_icons());
        TEST_ASSERT_TRUE(overlay_font_ui() == io.Fonts->Fonts[0]);
        TEST_ASSERT_TRUE(overlay_font_mono() == io.Fonts->Fonts[0]);
        TEST_ASSERT_FALSE(overlay_style_has_icons());

        ui_scale_set_monitor(1.75f);
        ui_scale_apply_to_imgui();
        ImGui::NewFrame();
        TEST_ASSERT_EQUAL_FLOAT(28.0f, ImGui::GetFontSize());
        ImGui::Begin("fallback");
        ImGui::TextUnformatted("Text 0123");
        TEST_ASSERT_TRUE(ImGui::CalcTextSize("Text 0123").x > 0.0f);
        ImGui::End();
        ImGui::EndFrame();

        ui_scale_set_monitor(1.0f);
        ui_scale_apply_to_imgui();
        ImGui::NewFrame();
        TEST_ASSERT_EQUAL_FLOAT(16.0f, ImGui::GetFontSize());
        ImGui::EndFrame();
        uk_context_destroy(ctx);
    }
}

/** @brief Jméno dočasného INI souboru testů konfigurace (v pracovním adresáři testu). */
#define UK_TEST_INI "test_uikit_scale.ini"

/**
 * @brief Načte ruční měřítko UI z INI souboru s daným obsahem.
 *
 * Zapíše obsah do UK_TEST_INI, zaregistruje nad ním sekci [UI]
 * (ui_scale_cfg_register()), kořen zruší a soubor smaže. Před načtením
 * nastaví ruční měřítko na 125 %, aby šlo poznat, že ho načtení přepsalo.
 *
 * @param ini_text Obsah INI souboru; NULL = soubor neexistuje.
 * @return ui_scale_get_user_percent() po načtení.
 */
static int uk_load_user_percent(const char *ini_text)
{
    g_remove(UK_TEST_INI);
    if (ini_text) TEST_ASSERT_TRUE(g_file_set_contents(UK_TEST_INI, ini_text, -1, NULL));
    ui_scale_set_user_percent(125);
    st_CFGROOT *root = cfgroot_new(UK_TEST_INI);
    TEST_ASSERT_TRUE(ui_scale_cfg_register(root));
    cfgroot_destroy(root);
    g_remove(UK_TEST_INI);
    return ui_scale_get_user_percent();
}

/**
 * @brief Ruční měřítko z INI: hodnota mimo rozsah se ořízne, chybějící klíč dá výchozí hodnotu.
 *
 * Hodnoty 10 a 400 čte knihovna cfgfile hexadecimálně (16 a 1024); ořez na
 * meze tím vychází stejně. Hlídá i meze samotné, nulu, nečitelnou hodnotu, druhou registraci téže sekce a to, že načtení jen požádá
 * o přenesení do ImGui (ui_scale_apply_pending()).
 */
static void test_scale_cfg_load(void)
{
    TEST_ASSERT_FALSE(ui_scale_cfg_register(NULL));

    TEST_ASSERT_EQUAL_INT(75, uk_load_user_percent("[UI]\nui_scale_percent = 10\n"));
    TEST_ASSERT_EQUAL_INT(150, uk_load_user_percent("[UI]\nui_scale_percent = 400\n"));
    TEST_ASSERT_EQUAL_INT(UI_SCALE_USER_DEFAULT, uk_load_user_percent("[UI]\n"));
    TEST_ASSERT_EQUAL_INT(UI_SCALE_USER_DEFAULT, uk_load_user_percent("[DISPLAY]\nscanlines = 1\n"));
    TEST_ASSERT_EQUAL_INT(UI_SCALE_USER_DEFAULT, uk_load_user_percent(NULL));
    /* knihovna cfgfile čte celá čísla vždy hexadecimálně, s předponou 0x i bez ní */
    TEST_ASSERT_EQUAL_INT(110, uk_load_user_percent("[UI]\nui_scale_percent = 0x6e\n"));
    TEST_ASSERT_EQUAL_INT(125, uk_load_user_percent("[UI]\nui_scale_percent = 7D\n"));
    TEST_ASSERT_EQUAL_INT(75, uk_load_user_percent("[UI]\nui_scale_percent = 0x4b\n"));
    TEST_ASSERT_EQUAL_INT(150, uk_load_user_percent("[UI]\nui_scale_percent = 0x96\n"));
    TEST_ASSERT_EQUAL_INT(150, uk_load_user_percent("[UI]\nui_scale_percent = 0x7fffffff\n"));
    /* nula a nečitelná hodnota: výchozí */
    TEST_ASSERT_EQUAL_INT(UI_SCALE_USER_DEFAULT, uk_load_user_percent("[UI]\nui_scale_percent = 0\n"));
    TEST_ASSERT_EQUAL_INT(UI_SCALE_USER_DEFAULT, uk_load_user_percent("[UI]\nui_scale_percent = big\n"));

    /* načtení o přenesení do ImGui jen žádá; žádost se vyřídí právě jednou */
    TEST_ASSERT_TRUE(ui_scale_apply_pending());
    TEST_ASSERT_FALSE(ui_scale_apply_pending());

    /* sekce [UI] smí být v kořeni jen jednou */
    st_CFGROOT *root = cfgroot_new(UK_TEST_INI);
    TEST_ASSERT_TRUE(ui_scale_cfg_register(root));
    ui_scale_set_user_percent(90);
    TEST_ASSERT_FALSE(ui_scale_cfg_register(root));
    TEST_ASSERT_EQUAL_INT(90, ui_scale_get_user_percent());
    cfgroot_destroy(root);
    ui_scale_apply_pending();
}

/**
 * @brief Ruční měřítko se uloží do INI a znovu načte; žádost o přenesení změní velikost písma od dalšího snímku.
 */
static void test_scale_cfg_roundtrip(void)
{
    g_remove(UK_TEST_INI);
    st_CFGROOT *root = cfgroot_new(UK_TEST_INI);
    TEST_ASSERT_TRUE(ui_scale_cfg_register(root));
    st_CFGMODULE *cmod = cfgroot_get_module_by_name(root, (char *)UI_SCALE_CFG_MODULE);
    TEST_ASSERT_NOT_NULL(cmod);
    ui_scale_set_user_percent(150);
    FILE *fp = g_fopen(UK_TEST_INI, "w");
    TEST_ASSERT_NOT_NULL(fp);
    root->ini_fp = fp;
    cfgmodule_save(cmod);
    fclose(fp);
    root->ini_fp = NULL;
    cfgroot_destroy(root);

    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    ui_scale_apply_pending();
    root = cfgroot_new(UK_TEST_INI);
    TEST_ASSERT_TRUE(ui_scale_cfg_register(root));
    cfgroot_destroy(root);
    g_remove(UK_TEST_INI);
    TEST_ASSERT_EQUAL_INT(150, ui_scale_get_user_percent());

    TEST_ASSERT_TRUE(ui_scale_apply_pending());

    /* změna s žádostí (cesta položky menu): 16 * 1,0 * 1,5 = 24 až po vyřízení žádosti */
    ImGuiContext *ctx = uk_context_create();
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    ui_scale_apply_to_imgui();
    ImGui::NewFrame();
    TEST_ASSERT_EQUAL_FLOAT(16.0f, ImGui::GetFontSize());
    ui_scale_set_user_percent(150);
    ui_scale_request_apply();
    ImGui::EndFrame();
    ImGui::NewFrame();
    TEST_ASSERT_EQUAL_FLOAT(16.0f, ImGui::GetFontSize());
    ImGui::EndFrame();
    TEST_ASSERT_TRUE(ui_scale_apply_pending());
    ImGui::NewFrame();
    TEST_ASSERT_EQUAL_FLOAT(24.0f, ImGui::GetFontSize());
    ImGui::EndFrame();
    uk_context_destroy(ctx);
}

/**
 * @brief Vzhled oken plní všechny sloty barev stylu ImGui.
 *
 * Pole předvyplněné hodnotou, kterou vzhled nepoužívá (purpurová), nesmí
 * po ui_theme_fill_colors() tuto hodnotu obsahovat v žádném slotu;
 * ui_theme_apply() pak zapíše do stylu kontextu totéž.
 */
static void test_all_color_slots_set(void)
{
    const ImVec4 sentinel(1.0f, 0.0f, 1.0f, 1.0f);
    ImVec4 colors[ImGuiCol_COUNT];
    for (int i = 0; i < ImGuiCol_COUNT; i++) colors[i] = sentinel;
    ui_theme_fill_colors(colors);
    for (int i = 0; i < ImGuiCol_COUNT; i++) {
        const bool is_sentinel = colors[i].x == sentinel.x && colors[i].y == sentinel.y && colors[i].z == sentinel.z && colors[i].w == sentinel.w;
        TEST_ASSERT_FALSE_MESSAGE(is_sentinel, ImGui::GetStyleColorName(i));
    }

    /* bez kontextu ImGui volání nic nedělá a nespadne */
    TEST_ASSERT_NULL(ImGui::GetCurrentContext());
    ui_theme_apply(1.0f);

    ImGuiContext *ctx = uk_context_create();
    ImGuiStyle &style = ImGui::GetStyle();
    for (int i = 0; i < ImGuiCol_COUNT; i++) style.Colors[i] = sentinel;
    ui_theme_apply(1.0f);
    for (int i = 0; i < ImGuiCol_COUNT; i++) {
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(colors[i].x, style.Colors[i].x, ImGui::GetStyleColorName(i));
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(colors[i].y, style.Colors[i].y, ImGui::GetStyleColorName(i));
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(colors[i].z, style.Colors[i].z, ImGui::GetStyleColorName(i));
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(colors[i].w, style.Colors[i].w, ImGui::GetStyleColorName(i));
    }
    /* okno ve vlastním viewportu: neprůhledná plocha, bez zaoblení */
    TEST_ASSERT_EQUAL_FLOAT(1.0f, style.Colors[ImGuiCol_WindowBg].w);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, style.WindowRounding);
    uk_context_destroy(ctx);
}

/**
 * @brief Linearizuje složku sRGB (WCAG 2.2, definice relativní luminance).
 * @param c Složka 0 až 1.
 * @return Lineární hodnota složky.
 */
static double uk_srgb_linear(double c)
{
    return (c <= 0.04045) ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

/**
 * @brief Kontrastní poměr dvou barev podle WCAG 2.2 (stejný vzorec jako scripts/contrast.py báze gui-knowledge).
 *
 * Popředí s průhledností se nejdřív složí nad neprůhledné pozadí a složky
 * se zaokrouhlí na 8 bitů, jako ve skriptu.
 *
 * @param fg Popředí (alfa se uplatní).
 * @param bg Pozadí (bere se jako neprůhledné).
 * @return Poměr (L1 + 0,05) / (L2 + 0,05), L1 >= L2; 1 až 21.
 */
static double uk_contrast(const ImVec4 &fg, const ImVec4 &bg)
{
    double f[3], b[3];
    const float fc[3] = {fg.x, fg.y, fg.z}, bc[3] = {bg.x, bg.y, bg.z};
    for (int i = 0; i < 3; i++) {
        const double b8 = round(bc[i] * 255.0);
        const double f8 = round(round(fc[i] * 255.0) * fg.w + b8 * (1.0 - fg.w));
        f[i] = uk_srgb_linear(f8 / 255.0);
        b[i] = uk_srgb_linear(b8 / 255.0);
    }
    double l1 = 0.2126 * f[0] + 0.7152 * f[1] + 0.0722 * f[2];
    double l2 = 0.2126 * b[0] + 0.7152 * b[1] + 0.0722 * b[2];
    if (l1 < l2) {
        const double t = l1;
        l1 = l2;
        l2 = t;
    }
    return (l1 + 0.05) / (l2 + 0.05);
}

/**
 * @brief Kontrasty vzhledu oken: text 4,5:1, okraj ovládacího prvku a zakázaný text 3:1, stavy prvků rozeznatelné.
 *
 * Okraj pole se měří proti ploše okna i proti výplni pole (leží mezi nimi).
 * Změřené poměry test vypisuje.
 */
static void test_contrast(void)
{
    ImVec4 c[ImGuiCol_COUNT];
    ui_theme_fill_colors(c);

    /* vzorec: známá dvojice z contrast.py (EDEEF0 na 111113 = 16,25:1) */
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 16.25, uk_contrast(c[ImGuiCol_Text], c[ImGuiCol_WindowBg]));

    static const struct {
        const char *name;
        int fg, bg;
        double min;
    } k_pairs[] = {
        {"Text : WindowBg", ImGuiCol_Text, ImGuiCol_WindowBg, 4.5},
        {"Text : FrameBg", ImGuiCol_Text, ImGuiCol_FrameBg, 4.5},
        {"Text : Button", ImGuiCol_Text, ImGuiCol_Button, 4.5},
        {"Text : ButtonHovered", ImGuiCol_Text, ImGuiCol_ButtonHovered, 4.5},
        {"Text : ButtonActive", ImGuiCol_Text, ImGuiCol_ButtonActive, 4.5},
        {"Text : PopupBg", ImGuiCol_Text, ImGuiCol_PopupBg, 4.5},
        {"Text : TitleBg", ImGuiCol_Text, ImGuiCol_TitleBg, 4.5},
        {"Text : TitleBgActive", ImGuiCol_Text, ImGuiCol_TitleBgActive, 4.5},
        {"Text : Header", ImGuiCol_Text, ImGuiCol_Header, 4.5},
        {"Text : HeaderHovered", ImGuiCol_Text, ImGuiCol_HeaderHovered, 4.5},
        {"Text : HeaderActive", ImGuiCol_Text, ImGuiCol_HeaderActive, 4.5},
        {"Text : Tab", ImGuiCol_Text, ImGuiCol_Tab, 4.5},
        {"Text : TabSelected", ImGuiCol_Text, ImGuiCol_TabSelected, 4.5},
        {"Text : TabHovered", ImGuiCol_Text, ImGuiCol_TabHovered, 4.5},
        {"Text : TableHeaderBg", ImGuiCol_Text, ImGuiCol_TableHeaderBg, 4.5},
        {"TextLink : WindowBg", ImGuiCol_TextLink, ImGuiCol_WindowBg, 4.5},
        {"TextDisabled : WindowBg", ImGuiCol_TextDisabled, ImGuiCol_WindowBg, 3.0},
        {"TextDisabled : FrameBg", ImGuiCol_TextDisabled, ImGuiCol_FrameBg, 3.0},
        {"Border : WindowBg", ImGuiCol_Border, ImGuiCol_WindowBg, 3.0},
        {"Border : FrameBg", ImGuiCol_Border, ImGuiCol_FrameBg, 3.0},
        {"Border : PopupBg", ImGuiCol_Border, ImGuiCol_PopupBg, 3.0},
        {"CheckMark : FrameBg", ImGuiCol_CheckMark, ImGuiCol_FrameBg, 3.0},
        {"SliderGrab : FrameBg", ImGuiCol_SliderGrab, ImGuiCol_FrameBg, 3.0},
        {"ScrollbarGrab : ScrollbarBg", ImGuiCol_ScrollbarGrab, ImGuiCol_ScrollbarBg, 3.0},
        {"NavCursor : WindowBg", ImGuiCol_NavCursor, ImGuiCol_WindowBg, 3.0},
        {"PlotLines : FrameBg", ImGuiCol_PlotLines, ImGuiCol_FrameBg, 3.0},
        {"PlotHistogram : FrameBg", ImGuiCol_PlotHistogram, ImGuiCol_FrameBg, 3.0},
    };
    for (size_t i = 0; i < G_N_ELEMENTS(k_pairs); i++) {
        const double r = uk_contrast(c[k_pairs[i].fg], c[k_pairs[i].bg]);
        printf("contrast %-30s %5.2f:1 (min %.1f)\n", k_pairs[i].name, r, k_pairs[i].min);
        TEST_ASSERT_TRUE_MESSAGE(r >= k_pairs[i].min, k_pairs[i].name);
    }

    /* stavy téhož prvku se od sebe liší (klid, pod myší, stisknuto; výběr; zvolený tab) */
    static const struct {
        const char *name;
        int a, b;
    } k_states[] = {
        {"Button : ButtonHovered", ImGuiCol_Button, ImGuiCol_ButtonHovered},
        {"ButtonHovered : ButtonActive", ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive},
        {"Button : ButtonActive", ImGuiCol_Button, ImGuiCol_ButtonActive},
        {"FrameBg : FrameBgHovered", ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered},
        {"FrameBgHovered : FrameBgActive", ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive},
        {"Header : WindowBg", ImGuiCol_Header, ImGuiCol_WindowBg},
        {"Header : HeaderHovered", ImGuiCol_Header, ImGuiCol_HeaderHovered},
        {"Tab : TabSelected", ImGuiCol_Tab, ImGuiCol_TabSelected},
        {"Tab : TabHovered", ImGuiCol_Tab, ImGuiCol_TabHovered},
        {"TitleBg : TitleBgActive", ImGuiCol_TitleBg, ImGuiCol_TitleBgActive},
    };
    for (size_t i = 0; i < G_N_ELEMENTS(k_states); i++) {
        const ImVec4 &a = c[k_states[i].a], &b = c[k_states[i].b];
        const bool same = a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
        printf("contrast %-30s %5.2f:1 (states)\n", k_states[i].name, uk_contrast(a, b));
        TEST_ASSERT_FALSE_MESSAGE(same, k_states[i].name);
    }
}

/**
 * @brief Opakované naplnění stylu a změna měřítka rozměry nenásobí.
 *
 * ui_theme_apply(1,75) dvakrát po sobě a ui_theme_apply(1,0) následované
 * ui_theme_apply(1,75) dávají stejné odsazení okna a pole; rozměry jsou
 * logické hodnoty krát měřítko oříznuté na celé pixely, okraje nejméně 1 px.
 * Měřítko písma funkce nemění a ui_scale_apply_to_imgui() styl plní také.
 */
static void test_theme_idempotent(void)
{
    ImGuiContext *ctx = uk_context_create();
    ImGuiStyle &style = ImGui::GetStyle();

    ui_theme_apply(1.75f);
    const ImVec2 wp = style.WindowPadding, fp = style.FramePadding, is = style.ItemSpacing;
    TEST_ASSERT_EQUAL_FLOAT(floorf(UI_THEME_WINDOW_PAD * 1.75f), wp.x);
    TEST_ASSERT_EQUAL_FLOAT(floorf(UI_THEME_WINDOW_PAD * 1.75f), wp.y);
    TEST_ASSERT_EQUAL_FLOAT(floorf(UI_THEME_FRAME_PAD_X * 1.75f), fp.x);
    TEST_ASSERT_EQUAL_FLOAT(floorf(UI_THEME_FRAME_PAD_Y * 1.75f), fp.y);
    TEST_ASSERT_EQUAL_FLOAT(floorf(UI_RADIUS_CONTROL * 1.75f), style.FrameRounding);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, style.FrameBorderSize);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, style.WindowBorderSize);

    ui_theme_apply(1.75f);
    TEST_ASSERT_EQUAL_FLOAT(wp.x, style.WindowPadding.x);
    TEST_ASSERT_EQUAL_FLOAT(wp.y, style.WindowPadding.y);
    TEST_ASSERT_EQUAL_FLOAT(fp.x, style.FramePadding.x);
    TEST_ASSERT_EQUAL_FLOAT(fp.y, style.FramePadding.y);

    ui_theme_apply(1.0f);
    TEST_ASSERT_EQUAL_FLOAT(UI_THEME_WINDOW_PAD, style.WindowPadding.x);
    TEST_ASSERT_EQUAL_FLOAT(UI_THEME_FRAME_PAD_Y, style.FramePadding.y);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, style.FrameBorderSize);
    ui_theme_apply(1.75f);
    TEST_ASSERT_EQUAL_FLOAT(wp.x, style.WindowPadding.x);
    TEST_ASSERT_EQUAL_FLOAT(wp.y, style.WindowPadding.y);
    TEST_ASSERT_EQUAL_FLOAT(fp.x, style.FramePadding.x);
    TEST_ASSERT_EQUAL_FLOAT(fp.y, style.FramePadding.y);
    TEST_ASSERT_EQUAL_FLOAT(is.x, style.ItemSpacing.x);
    TEST_ASSERT_EQUAL_FLOAT(is.y, style.ItemSpacing.y);

    /* neplatné měřítko se bere jako 1,0; malé měřítko nechá okraj 1 px */
    ui_theme_apply(0.0f);
    TEST_ASSERT_EQUAL_FLOAT(UI_THEME_WINDOW_PAD, style.WindowPadding.x);
    ui_theme_apply(0.375f);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, style.FrameBorderSize);

    /* měřítko písma se nemění */
    style.FontSizeBase = 16.0f;
    style.FontScaleMain = 1.25f;
    style.FontScaleDpi = 1.75f;
    ui_theme_apply(1.0f);
    TEST_ASSERT_EQUAL_FLOAT(16.0f, style.FontSizeBase);
    TEST_ASSERT_EQUAL_FLOAT(1.25f, style.FontScaleMain);
    TEST_ASSERT_EQUAL_FLOAT(1.75f, style.FontScaleDpi);

    /* cesta přes měřítko UI: styl v měřítku monitoru x ruční měřítko, opakování nenásobí */
    ui_scale_set_monitor(1.75f);
    ui_scale_apply_to_imgui();
    ui_scale_apply_to_imgui();
    TEST_ASSERT_EQUAL_FLOAT(wp.x, style.WindowPadding.x);
    TEST_ASSERT_EQUAL_FLOAT(fp.y, style.FramePadding.y);
    ui_scale_set_user_percent(150);
    ui_scale_apply_to_imgui();
    TEST_ASSERT_EQUAL_FLOAT(floorf(UI_THEME_WINDOW_PAD * 1.75f * 1.5f), style.WindowPadding.x);
    uk_context_destroy(ctx);
}

/**
 * @brief Otevře a zavře okno rámem ui_window v jednom snímku a vrátí jeho stav.
 *
 * @param spec Popis okna.
 * @return Okno ImGui s ID z popisu (hledá se podle "###<id>"); NULL, pokud nevzniklo.
 * @pre Aktuální kontext z uk_context_create(), mimo snímek.
 */
static ImGuiWindow *uk_window_frame(const st_UI_WINDOW_SPEC *spec)
{
    char name[UI_WINDOW_NAME_MAX];
    ui_window_compose_name(name, (int)sizeof(name), "", spec->id);
    ImGui::NewFrame();
    ui_window_begin(spec, NULL);
    ui_window_end();
    ImGui::EndFrame();
    return ImGui::FindWindowByName(name);
}

/**
 * @brief ID okna nezávisí na titulku: stejné `id` s různým `title` dá stejné ImGuiID a jedno okno.
 *
 * Hlídá i složení jména: část titulku od "##" se zahodí, ID zůstane celé
 * i při zkrácení dlouhého titulku.
 */
static void test_window_id_stable(void)
{
    char name[UI_WINDOW_NAME_MAX];
    ui_window_compose_name(name, (int)sizeof(name), "Audio Mixer", "audio_mixer");
    TEST_ASSERT_EQUAL_STRING("Audio Mixer###audio_mixer", name);
    ui_window_compose_name(name, (int)sizeof(name), "Breakpointy##bpt_main", "bpt_main");
    TEST_ASSERT_EQUAL_STRING("Breakpointy###bpt_main", name);
    char small[16];
    ui_window_compose_name(small, (int)sizeof(small), "Směšovač zvuku", "mixer");
    /* 15 znaků: 7 bajtů titulku (znak "š" se nerozpůlí) + "###mixer" */
    TEST_ASSERT_EQUAL_STRING("Směšo###mixer", small);

    ImGuiContext *ctx = uk_context_create();
    st_UI_WINDOW_SPEC spec = { "Audio Mixer", "uk_id_stable", 200.0f, 100.0f, 0.0f, 0.0f, 0, UI_WINDOW_PLACE_NONE };
    ImGuiWindow *w1 = uk_window_frame(&spec);
    TEST_ASSERT_NOT_NULL(w1);
    const ImGuiID id1 = w1->ID;
    const int windows = ctx->Windows.Size;

    spec.title = "Směšovač zvuku##Audio Mixer";
    ImGuiWindow *w2 = uk_window_frame(&spec);
    TEST_ASSERT_NOT_NULL(w2);
    TEST_ASSERT_EQUAL_HEX32(id1, w2->ID);
    TEST_ASSERT_EQUAL_PTR(w1, w2);
    TEST_ASSERT_EQUAL_INT(windows, ctx->Windows.Size);
    TEST_ASSERT_EQUAL_HEX32(ImHashStr("###uk_id_stable"), id1);

    /* ID shodné s dřívějším anglickým jménem okna (tvar z _L()) dá stejné ImGuiID jako dřívější
     * okno, takže záznam v souboru rozvržení platí dál, a to i s přeloženým titulkem */
    st_UI_WINDOW_SPEC legacy = { "Směšovač zvuku", "Audio Mixer##Audio Mixer", 200.0f, 100.0f, 0.0f, 0.0f, 0, UI_WINDOW_PLACE_NONE };
    ImGuiWindow *w3 = uk_window_frame(&legacy);
    TEST_ASSERT_NOT_NULL(w3);
    TEST_ASSERT_EQUAL_HEX32(ImHashStr("Audio Mixer##Audio Mixer"), w3->ID);
    TEST_ASSERT_EQUAL_STRING("Směšovač zvuku###Audio Mixer##Audio Mixer", w3->Name);

    uk_context_destroy(ctx);
}

/**
 * @brief Výchozí velikost okna je v logických pixelech: 400 x 300 při měřítku 1,75 dá 700 x 525.
 *
 * Velikost se nastavuje jen při prvním použití: pozdější změna popisu
 * velikost existujícího okna nezmění. Minimum z popisu platí vždy.
 */
static void test_window_first_size(void)
{
    ImGuiContext *ctx = uk_context_create();
    ui_scale_set_monitor(1.75f);
    ui_scale_apply_to_imgui();

    st_UI_WINDOW_SPEC spec = { "First size", "uk_first_size", 400.0f, 300.0f, 0.0f, 0.0f, 0, UI_WINDOW_PLACE_PORTRAIT };
    ImGuiWindow *w = uk_window_frame(&spec);
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_EQUAL_FLOAT(700.0f, w->Size.x);
    TEST_ASSERT_EQUAL_FLOAT(525.0f, w->Size.y);

    /* existující okno si velikost drží (jako okno se záznamem v souboru rozvržení) */
    spec.w = 200.0f;
    spec.h = 100.0f;
    w = uk_window_frame(&spec);
    TEST_ASSERT_EQUAL_FLOAT(700.0f, w->Size.x);
    TEST_ASSERT_EQUAL_FLOAT(525.0f, w->Size.y);

    /* minimum 420 x 320 logických px = 735 x 560 */
    spec.min_w = 420.0f;
    spec.min_h = 320.0f;
    w = uk_window_frame(&spec);
    TEST_ASSERT_EQUAL_FLOAT(735.0f, w->Size.x);
    TEST_ASSERT_EQUAL_FLOAT(560.0f, w->Size.y);

    uk_context_destroy(ctx);
}

/**
 * @brief Okno formuláře má okraj obsahu ui_px(UI_WINDOW_PAD), okno nástroje okraj stylu; styl se po otevření vrací.
 */
static void test_window_form_padding(void)
{
    ImGuiContext *ctx = uk_context_create();
    ui_scale_set_monitor(1.75f);
    ui_scale_apply_to_imgui();
    const ImVec2 style_pad = ImGui::GetStyle().WindowPadding;

    const st_UI_WINDOW_SPEC tool = { "Tool", "uk_pad_tool", 300.0f, 200.0f, 0.0f, 0.0f, 0, UI_WINDOW_PLACE_NONE };
    const st_UI_WINDOW_SPEC form = { "Form", "uk_pad_form", 300.0f, 200.0f, 0.0f, 0.0f, 0, UI_WINDOW_PLACE_NONE, UI_WINDOW_KIND_FORM };
    ImGuiWindow *wt = uk_window_frame(&tool);
    ImGuiWindow *wf = uk_window_frame(&form);
    TEST_ASSERT_NOT_NULL(wt);
    TEST_ASSERT_NOT_NULL(wf);
    TEST_ASSERT_EQUAL_FLOAT(style_pad.x, wt->WindowPadding.x);
    TEST_ASSERT_EQUAL_FLOAT(ui_px(UI_WINDOW_PAD), wf->WindowPadding.x);
    TEST_ASSERT_EQUAL_FLOAT(ui_px(UI_WINDOW_PAD), wf->WindowPadding.y);
    TEST_ASSERT_TRUE(ui_px(UI_WINDOW_PAD) > style_pad.x);
    TEST_ASSERT_EQUAL_FLOAT(style_pad.x, ImGui::GetStyle().WindowPadding.x);
    TEST_ASSERT_EQUAL_FLOAT(style_pad.y, ImGui::GetStyle().WindowPadding.y);
    uk_context_destroy(ctx);
}

/**
 * @brief Esc zavírá okno jen při jeho fokusu a bez aktivního prvku.
 *
 * Hlídá: Esc ve fokusovaném okně vrátí true jednou (bez opakování); Esc
 * s modifikátorem ne; Esc při fokusu jiného okna ne; Esc při rozepsaném
 * textovém poli ne (pole si ho bere samo).
 */
static void test_window_escape(void)
{
    ImGuiContext *ctx = uk_context_create();
    ImGuiIO &io = ImGui::GetIO();
    const st_UI_WINDOW_SPEC spec = { "Esc", "uk_esc", 300.0f, 200.0f, 0.0f, 0.0f, 0, UI_WINDOW_PLACE_NONE };
    char buf[16] = "";
    int esc = 0;
    bool focus_other = false, focus_input = false;
    auto frame = [&]() {
        ImGui::NewFrame();
        ui_window_begin(&spec, NULL);
        if (ui_window_escape_pressed()) esc++;
        if (focus_input) ImGui::SetKeyboardFocusHere();
        ImGui::InputText("##t", buf, sizeof(buf));
        ui_window_end();
        ImGui::Begin("Other###uk_esc_other");
        if (focus_other) ImGui::SetWindowFocus();
        ImGui::End();
        if (!focus_other) ImGui::SetWindowFocus("###uk_esc");
        ImGui::EndFrame();
    };
    auto press = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frame();
        io.AddKeyEvent(key, false);
        frame();
    };
    frame();
    frame();
    press(ImGuiKey_Escape);
    TEST_ASSERT_EQUAL_INT(1, esc);
    /* držení klávesy se neopakuje */
    io.AddKeyEvent(ImGuiKey_Escape, true);
    for (int i = 0; i < 60; i++) frame();
    io.AddKeyEvent(ImGuiKey_Escape, false);
    frame();
    TEST_ASSERT_EQUAL_INT(2, esc);

    io.AddKeyEvent(ImGuiMod_Shift, true);
    press(ImGuiKey_Escape);
    io.AddKeyEvent(ImGuiMod_Shift, false);
    frame();
    TEST_ASSERT_EQUAL_INT(2, esc);

    focus_other = true;
    frame();
    frame();
    press(ImGuiKey_Escape);
    TEST_ASSERT_EQUAL_INT(2, esc);
    focus_other = false;
    frame();
    frame();

    /* rozepsané pole: Esc patří poli */
    focus_input = true;
    frame();
    focus_input = false;
    frame();
    frame();
    TEST_ASSERT_TRUE(ImGui::GetActiveID() != 0);
    press(ImGuiKey_Escape);
    TEST_ASSERT_EQUAL_INT(2, esc);
    /* pole už aktivní není: další Esc okno zavře */
    TEST_ASSERT_TRUE(ImGui::GetActiveID() == 0);
    press(ImGuiKey_Escape);
    TEST_ASSERT_EQUAL_INT(3, esc);
    uk_context_destroy(ctx);
}

/**
 * @brief Esc, který zavřel nabídku lišty okna, okno nezavře; další Esc už ano (okno Breakpoints, zkouška 8b).
 *
 * Nabídku zavírá navigace ImGui na začátku snímku a fokus vrací oknu ještě
 * v témže snímku, kdy je Esc stisknutý.
 */
static void test_window_escape_after_menu(void)
{
    ImGuiContext *ctx = uk_context_create();
    ImGuiIO &io = ImGui::GetIO();
    /* jako aplikace (myimgui.cpp): Esc zavírá nabídku navigací klávesnicí */
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const st_UI_WINDOW_SPEC spec = { "Menu Esc", "uk_menu_esc", 300.0f, 200.0f, 0.0f, 0.0f, ImGuiWindowFlags_MenuBar, UI_WINDOW_PLACE_NONE };
    int esc = 0;
    bool menu_open = false;
    ImVec2 menu_pos(0.0f, 0.0f);
    auto frame = [&]() {
        ImGui::NewFrame();
        ui_window_begin(&spec, NULL);
        if (ui_window_escape_pressed()) esc++;
        menu_open = false;
        if (ImGui::BeginMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                menu_open = true;
                ImGui::MenuItem("Item");
                ImGui::EndMenu();
            }
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            menu_pos = ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
            ImGui::EndMenuBar();
        }
        ui_window_end();
        ImGui::EndFrame();
    };
    auto press = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frame();
        io.AddKeyEvent(key, false);
        frame();
    };
    frame();
    frame();
    /* klik na File nabídku otevře */
    io.AddMousePosEvent(menu_pos.x, menu_pos.y);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMouseButtonEvent(0, false);
    frame();
    frame();
    TEST_ASSERT_TRUE_MESSAGE(menu_open, "a click on File must open the menu");
    io.AddMousePosEvent(-100.0f, -100.0f);
    frame();

    /* první Esc zavře jen nabídku */
    press(ImGuiKey_Escape);
    TEST_ASSERT_FALSE_MESSAGE(menu_open, "Esc must close the menu");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, esc, "Esc that closed the menu must not ask the window to close");
    /* další Esc patří oknu */
    press(ImGuiKey_Escape);
    TEST_ASSERT_EQUAL_INT(1, esc);
    uk_context_destroy(ctx);
}

/**
 * @brief Esc, který okno zavírá, nenechá zapnutý kurzor navigace ImGui (zkoušky myší D14-V9).
 *
 * S fokusem ve vnořeném okně (seznam s posuvníkem po kliknutí na řádek)
 * navigace ImGui při Esc z vnořeného okna vystoupí, fokus dá vnořenému oknu
 * jako celku a kurzor navigace zapne; týž stisk okno zavírá
 * (ui_window_escape_pressed()). Kurzor by zůstal zapnutý: po dalším
 * otevření okna klávesou byl kolem celého seznamu rámeček fokusu. Kurzor,
 * kterým uživatel už navigoval (šipka), po Esc zůstane.
 */
static void test_window_escape_hides_nav_cursor(void)
{
    ImGuiContext *ctx = uk_context_create();
    ImGuiIO &io = ImGui::GetIO();
    ImGuiContext &g = *ctx;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const st_UI_WINDOW_SPEC spec = { "Child Esc", "uk_child_esc", 300.0f, 200.0f, 0.0f, 0.0f, 0, UI_WINDOW_PLACE_NONE };
    int esc = 0;
    ImVec2 row_pos(0.0f, 0.0f);
    auto frame = [&]() {
        ImGui::NewFrame();
        ui_window_begin(&spec, NULL);
        if (ui_window_escape_pressed()) esc++;
        if (ImGui::BeginChild("##list", ImVec2(200.0f, 100.0f), ImGuiChildFlags_Borders)) {
            ImGui::Selectable("Row 1");
            ImGui::Selectable("Row 2");
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            row_pos = ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
            ImGui::Selectable("Row 3");
        }
        ImGui::EndChild();
        ui_window_end();
        ImGui::EndFrame();
    };
    auto press = [&](ImGuiKey key) {
        io.AddKeyEvent(key, true);
        frame();
        io.AddKeyEvent(key, false);
        frame();
    };
    auto click_row = [&]() {
        io.AddMousePosEvent(row_pos.x, row_pos.y);
        frame();
        io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        frame();
        frame();
    };
    frame();
    frame();
    click_row();
    TEST_ASSERT_NOT_NULL(g.NavWindow);
    TEST_ASSERT_TRUE_MESSAGE((g.NavWindow->Flags & ImGuiWindowFlags_ChildWindow) != 0, "a click on a row focuses the child window");
    TEST_ASSERT_FALSE(g.NavCursorVisible);
    press(ImGuiKey_Escape);
    TEST_ASSERT_EQUAL_INT(1, esc);
    TEST_ASSERT_FALSE_MESSAGE(g.NavCursorVisible, "Esc that closes the window must not leave the nav cursor visible");

    /* uživatel navigoval šipkou: kurzor je vidět před Esc a zůstane i po něm */
    click_row();
    press(ImGuiKey_DownArrow);
    TEST_ASSERT_TRUE_MESSAGE(g.NavCursorVisible, "an arrow key shows the nav cursor");
    press(ImGuiKey_Escape);
    TEST_ASSERT_EQUAL_INT(2, esc);
    TEST_ASSERT_TRUE_MESSAGE(g.NavCursorVisible, "the nav cursor the user already navigated with stays visible");
    uk_context_destroy(ctx);
}

/** @brief Náhradní okno systému: nic nevytváří, poloha a velikost zůstanou ve viewportu. @param vp Viewport. */
static void uk_vp_noop(ImGuiViewport *vp)
{
    (void)vp;
}
/** @brief Náhradní okno systému: poloha = poloha viewportu. @param vp Viewport. @return Poloha. */
static ImVec2 uk_vp_get_pos(ImGuiViewport *vp)
{
    return vp->Pos;
}
/** @brief Náhradní okno systému: velikost = velikost viewportu. @param vp Viewport. @return Velikost. */
static ImVec2 uk_vp_get_size(ImGuiViewport *vp)
{
    return vp->Size;
}
/** @brief Náhradní okno systému: nastavení polohy nebo velikosti nic nedělá. @param vp Viewport. @param v Hodnota. */
static void uk_vp_set_vec(ImGuiViewport *vp, ImVec2 v)
{
    (void)vp;
    (void)v;
}
/** @brief Náhradní okno systému: titulek se zahodí. @param vp Viewport. @param title Titulek. */
static void uk_vp_set_title(ImGuiViewport *vp, const char *title)
{
    (void)vp;
    (void)title;
}

/** @brief ID viewportu, jehož okno systému má v testu fokus systému (0 = žádné); čte uk_vp_get_focus(). */
static ImGuiID s_uk_vp_focused = 0;

/** @brief Náhradní okno systému: fokus systému má viewport s ID s_uk_vp_focused. @param vp Viewport. @return true = má fokus. */
static bool uk_vp_get_focus(ImGuiViewport *vp)
{
    return vp->ID == s_uk_vp_focused;
}

/** @brief Nenulový ukazatel jako "okno systému" hlavního viewportu (ImGui obsah nečte). */
static int s_uk_main_platform_handle = 0;

/**
 * @brief Zapne v aktuálním kontextu okna systému jako s backendem SDL3, který viewport pod myší nehlásí, s náhradní obsluhou.
 *
 * Bez skutečných oken: jeden monitor 6000 x 2000 px, hlavní viewport
 * 1280 x 720 v rohu 0,0. Příznaky backendu: ImGuiBackendFlags_HasParentViewport
 * ano, ImGuiBackendFlags_HasMouseHoveredViewport ne, viewport pod myší tedy
 * ImGui hledá samo podle razítek aktivace. Tak běžela aplikace na Windows
 * s ImGui do 1.92.6 (výpis běhu 2.0.7+); od 1.92.7 backend SDL3 příznak
 * s ovladači windows a x11 nastavuje a hledání podle razítek zbývá pro tah
 * s payloadem drag and drop, viewport s ImGuiViewportFlags_NoInputs
 * a ostatní ovladače. Které okno systému má fokus, určuje s_uk_vp_focused.
 *
 * @pre Kontext z uk_context_create() před prvním snímkem.
 * @post Snímek testu musí po ImGui::Render() volat ImGui::UpdatePlatformWindows().
 */
static void uk_viewports_enable(void)
{
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    io.BackendFlags |= ImGuiBackendFlags_PlatformHasViewports | ImGuiBackendFlags_RendererHasViewports | ImGuiBackendFlags_HasParentViewport;
    ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
    pio.Platform_CreateWindow = uk_vp_noop;
    pio.Platform_DestroyWindow = uk_vp_noop;
    pio.Platform_ShowWindow = uk_vp_noop;
    pio.Platform_GetWindowPos = uk_vp_get_pos;
    pio.Platform_SetWindowPos = uk_vp_set_vec;
    pio.Platform_GetWindowSize = uk_vp_get_size;
    pio.Platform_SetWindowSize = uk_vp_set_vec;
    pio.Platform_SetWindowTitle = uk_vp_set_title;
    pio.Platform_GetWindowFocus = uk_vp_get_focus;
    ImGuiPlatformMonitor mon;
    mon.MainPos = mon.WorkPos = ImVec2(0.0f, 0.0f);
    mon.MainSize = mon.WorkSize = ImVec2(6000.0f, 2000.0f);
    mon.DpiScale = 1.0f;
    pio.Monitors.resize(0);
    pio.Monitors.push_back(mon);
    ImGui::GetMainViewport()->PlatformHandle = (void *)&s_uk_main_platform_handle;
    s_uk_vp_focused = 0;
}

/**
 * @brief S16: modál ve vlastním okně systému reaguje na myš i poté, co systém aktivoval okno hostitele až po jeho vzniku.
 *
 * Stav z výpisu skutečného běhu (prohlídka, položka cmt-analyze): okno
 * nástroje má vlastní okno systému, modál otevřený z něj také (nevešel se,
 * ImGui mu dá viewport s NoFocusOnAppearing a rodičem viewport hostitele)
 * a systém aktivuje okno hostitele až potom. ImGui pak v ploše hostitele
 * pokládalo za viewport pod myší hostitele (novější razítko aktivace),
 * okno pod myší modál nebyl a tlačítko v něm nereagovalo: žádné
 * zvýraznění ani bublina, dokud uživatel na modál neklikl. Tlačítko
 * v části modálu, která z hostitele vyčnívá, reagovalo vždy (Convert to
 * profile). Snímek testu volá ui_viewports_sync_order() jako aplikace
 * (myimgui.cpp před ImGui::NewFrame()).
 *
 * Test nepokrývá skutečná okna systému: že systém drží podřízené okno nad
 * rodičem (SDL_SetWindowParent() v imgui_impl_sdl3.cpp), je předpoklad.
 */
static void test_viewports_child_above_focused_parent(void)
{
    ImGuiContext *ctx = uk_context_create();
    ImGuiIO &io = ImGui::GetIO();
    ImGuiContext &g = *ctx;
    uk_viewports_enable();
    s_uk_vp_focused = ImGui::GetMainViewport()->ID;
    bool open_modal = false, modal_drawn = false;
    bool hov_in = false, hov_out = false;
    ImVec2 in_pos(0.0f, 0.0f), out_pos(0.0f, 0.0f);
    auto frame = [&]() {
        ui_viewports_sync_order();
        ImGui::NewFrame();
        /* okno hostitele mimo hlavní viewport: vlastní okno systému 2000,100 až 2400,400 */
        ImGui::SetNextWindowPos(ImVec2(2000.0f, 100.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(400.0f, 300.0f), ImGuiCond_Always);
        ImGui::Begin("Host###uk_vp_host", NULL, ImGuiWindowFlags_NoSavedSettings);
        if (open_modal) {
            ImGui::OpenPopup("Modal###uk_vp_modal");
            open_modal = false;
        }
        /* modál zčásti přes pravou hranu hostitele (2100 až 2600): vlastní okno systému, rodič = hostitel */
        ImGui::SetNextWindowPos(ImVec2(2100.0f, 150.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(500.0f, 200.0f), ImGuiCond_Always);
        modal_drawn = false;
        if (ImGui::BeginPopupModal("Modal###uk_vp_modal", NULL, ImGuiWindowFlags_NoSavedSettings)) {
            modal_drawn = true;
            /* tlačítko v ploše hostitele (x 2120 až 2220) a tlačítko mimo ni (x 2450 až 2550) */
            ImGui::SetCursorScreenPos(ImVec2(2120.0f, 220.0f));
            ImGui::Button("In", ImVec2(100.0f, 30.0f));
            hov_in = ImGui::IsItemHovered();
            in_pos = ImVec2(2170.0f, 235.0f);
            ImGui::SetCursorScreenPos(ImVec2(2450.0f, 220.0f));
            ImGui::Button("Out", ImVec2(100.0f, 30.0f));
            hov_out = ImGui::IsItemHovered();
            out_pos = ImVec2(2500.0f, 235.0f);
            ImGui::EndPopup();
        }
        ImGui::End();
        ImGui::Render();
        ImGui::UpdatePlatformWindows();
    };
    /* nesplněná očekávání (oddělená středníkem); vyhodnotí se až po zrušení kontextu (test, který by skončil
     * dřív, by nechal kontext s okny systému aktuální i pro další testy) */
    char err[1024] = "";
    auto expect = [&](bool ok, const char *what) {
        if (!ok) {
            const size_t n = strlen(err);
            snprintf(err + n, sizeof(err) - n, "%s%s", n ? "; " : "", what);
        }
        return ok;
    };
    char msg[384];
    ImGuiWindow *host = NULL, *modal = NULL;
    do {
        for (int i = 0; i < 4; i++) frame();
        host = ImGui::FindWindowByName("###uk_vp_host");
        if (!expect(host != NULL, "no host window")) break;
        if (!expect(host->ViewportOwned, "the host window outside the main viewport has its own platform window")) break;
        open_modal = true;
        for (int i = 0; i < 4; i++) frame();
        modal = ImGui::FindWindowByName("###uk_vp_modal");
        if (!expect(modal != NULL && modal_drawn, "no modal window")) break;
        if (!expect(modal->ViewportOwned, "the modal that does not fit the host has its own platform window")) break;
        expect(modal->Viewport->ParentViewportId == host->Viewport->ID, "the parent of the modal platform window is the host");
        expect((modal->Viewport->Flags & ImGuiViewportFlags_NoFocusOnAppearing) != 0, "the modal platform window is shown without activation");

        /* systém aktivuje okno hostitele až po vzniku okna modálu */
        s_uk_vp_focused = host->Viewport->ID;
        for (int i = 0; i < 3; i++) frame();
        expect(g.PlatformLastFocusedViewportId == host->Viewport->ID, "ImGui saw the platform focus on the host");
        snprintf(msg, sizeof(msg), "focus stamps: host %d, modal %d", host->Viewport->LastFocusedStampCount, modal->Viewport->LastFocusedStampCount);
        expect(modal->Viewport->LastFocusedStampCount > host->Viewport->LastFocusedStampCount, msg);

        /* myš na tlačítko v ploše hostitele: okno pod myší je modál, tlačítko reaguje bez kliknutí */
        io.AddMousePosEvent(in_pos.x, in_pos.y);
        for (int i = 0; i < 3; i++) frame();
        snprintf(msg, sizeof(msg), "mouse viewport %08X (host %08X, modal %08X), hovered window '%s', button hovered %d",
                 g.MouseViewport ? g.MouseViewport->ID : 0, host->Viewport->ID, modal->Viewport->ID,
                 g.HoveredWindow ? g.HoveredWindow->Name : "-", hov_in ? 1 : 0);
        expect(g.MouseViewport == modal->Viewport && g.HoveredWindow == modal && hov_in, msg);
        expect(g.PlatformLastFocusedViewportId == host->Viewport->ID, "the modal got no platform focus (no click)");

        /* tlačítko v části, která z hostitele vyčnívá, reagovalo i dřív */
        io.AddMousePosEvent(out_pos.x, out_pos.y);
        for (int i = 0; i < 3; i++) frame();
        expect(hov_out && !hov_in, "the button outside the host area reacts to the mouse");
    } while (0);
    uk_context_destroy(ctx);
    TEST_ASSERT_EQUAL_STRING("", err);
}

/**
 * @brief S16: ui_viewports_sync_order() zvedne jen viewporty pod svým rodičem, zachová pořadí sourozenců a srovná i vnuky.
 *
 * Nad viewporty zařazenými přímo do seznamu kontextu (bez oken ImGui
 * a bez oken systému), po jednom prázdném snímku: A je rodič B a C, C je
 * rodič D, E rodiče nemá, F má rodiče, který neexistuje. Razítka nastaví
 * test tak, že A je aktivované poslední.
 */
static void test_viewports_sync_order_rules(void)
{
    ImGuiContext *ctx = uk_context_create();
    ImGuiContext &g = *ctx;
    uk_viewports_enable();
    ImGui::NewFrame();
    ImGui::EndFrame();
    /* viewport bez okna systému, zařazený do seznamu kontextu (kontext ho při zrušení uvolní) */
    auto add = [&](ImGuiID id) {
        ImGuiViewportP *vp = IM_NEW(ImGuiViewportP)();
        vp->ID = id;
        vp->Idx = g.Viewports.Size;
        vp->Pos = ImVec2(3000.0f, 100.0f);
        vp->Size = ImVec2(100.0f, 100.0f);
        g.Viewports.push_back(vp);
        return vp;
    };
    ImGuiViewportP *a = add(0xA0), *b = add(0xB0), *c = add(0xC0), *d = add(0xD0), *e = add(0xE0), *f = add(0xF0);
    b->ParentViewportId = c->ParentViewportId = a->ID;
    d->ParentViewportId = c->ID;
    e->ParentViewportId = 0;
    /* neexistující rodič: viewport se nechává */
    f->ParentViewportId = 0x12345;
    b->LastFocusedStampCount = 12;
    c->LastFocusedStampCount = 11;
    d->LastFocusedStampCount = 10;
    e->LastFocusedStampCount = 13;
    f->LastFocusedStampCount = 9;
    a->LastFocusedStampCount = 20;
    g.ViewportFocusedStampCount = 20;

    /* bez příznaku backendu se nic nemění */
    g.IO.BackendFlags &= ~ImGuiBackendFlags_HasParentViewport;
    ui_viewports_sync_order();
    const int off_b = b->LastFocusedStampCount, off_top = g.ViewportFocusedStampCount;
    g.IO.BackendFlags |= ImGuiBackendFlags_HasParentViewport;

    ui_viewports_sync_order();
    const int sa = a->LastFocusedStampCount, sb = b->LastFocusedStampCount, sc = c->LastFocusedStampCount;
    const int sd = d->LastFocusedStampCount, se = e->LastFocusedStampCount, sf = f->LastFocusedStampCount;
    const int top = g.ViewportFocusedStampCount;
    /* srovnaný stav: další volání nic nemění */
    ui_viewports_sync_order();
    const int top_again = g.ViewportFocusedStampCount;
    /* očekávání až po zrušení kontextu (test, který by skončil dřív, by nechal kontext aktuální i pro další testy) */
    uk_context_destroy(ctx);

    TEST_ASSERT_EQUAL_INT(12, off_b);
    TEST_ASSERT_EQUAL_INT(20, off_top);
    TEST_ASSERT_EQUAL_INT_MESSAGE(20, sa, "the parent keeps its stamp");
    TEST_ASSERT_EQUAL_INT_MESSAGE(13, se, "a viewport without a parent keeps its stamp");
    TEST_ASSERT_EQUAL_INT_MESSAGE(9, sf, "a viewport with a missing parent keeps its stamp");
    TEST_ASSERT_TRUE_MESSAGE(sc > sa, "child C above parent A");
    TEST_ASSERT_TRUE_MESSAGE(sb > sc, "siblings keep their order (B above C)");
    TEST_ASSERT_TRUE_MESSAGE(sd > sc, "grandchild D above its parent C");
    TEST_ASSERT_EQUAL_INT(top, ImMax(sb, sd));
    TEST_ASSERT_EQUAL_INT(top, top_again);
}

/** @brief Nejvyšší počet náhradních oken systému vedených v pořadí s_uk_os_z. */
#define UK_OS_MAX 16
/** @brief S18: pořadí náhradních oken systému shora dolů (ID viewportů); hlavní okno v něm je od začátku. */
static ImGuiID s_uk_os_z[UK_OS_MAX];
/** @brief Počet platných položek s_uk_os_z. */
static int s_uk_os_n = 0;
/** @brief S18: příznaky viewportu naposledy ukázaného okna systému v okamžiku ukázání (uk_os_show()). */
static ImGuiViewportFlags s_uk_os_last_show_flags = 0;

/** @brief Vyjme okno z pořadí s_uk_os_z. @param id ID viewportu. @return true = bylo v pořadí. */
static bool uk_os_remove(ImGuiID id)
{
    for (int i = 0; i < s_uk_os_n; i++) {
        if (s_uk_os_z[i] != id)
            continue;
        for (int k = i; k + 1 < s_uk_os_n; k++)
            s_uk_os_z[k] = s_uk_os_z[k + 1];
        s_uk_os_n--;
        return true;
    }
    return false;
}

/** @brief Dá okno na vrchol pořadí s_uk_os_z (přidá ho, když v něm není). @param id ID viewportu. */
static void uk_os_raise(ImGuiID id)
{
    uk_os_remove(id);
    if (s_uk_os_n >= UK_OS_MAX)
        return;
    for (int k = s_uk_os_n; k > 0; k--)
        s_uk_os_z[k] = s_uk_os_z[k - 1];
    s_uk_os_z[0] = id;
    s_uk_os_n++;
}

/** @brief Poloha okna v pořadí s_uk_os_z. @param id ID viewportu. @return Index od vrcholu (0 = nahoře), -1 = není. */
static int uk_os_index(ImGuiID id)
{
    for (int i = 0; i < s_uk_os_n; i++)
        if (s_uk_os_z[i] == id)
            return i;
    return -1;
}

/**
 * @brief Náhradní systém: ukázání okna jako backend SDL3 na Windows.
 *
 * Nové okno je nahoře; aktivní se stane jen bez
 * ImGuiViewportFlags_NoFocusOnAppearing (SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN).
 *
 * @param vp Viewport ukazovaného okna.
 */
static void uk_os_show(ImGuiViewport *vp)
{
    s_uk_os_last_show_flags = vp->Flags;
    uk_os_raise(vp->ID);
    if (!(vp->Flags & ImGuiViewportFlags_NoFocusOnAppearing))
        s_uk_vp_focused = vp->ID;
}

/**
 * @brief Náhradní systém: zánik okna jako na Windows.
 *
 * Zanikne-li aktivní okno, které má vlastníka (rodič viewportu, backend:
 * SDL_SetWindowParent()), systém aktivuje vlastníka a dá ho nahoru
 * (výpis skutečného běhu S18: "after destroy fg" = hlavní okno, hlavní okno
 * první v pořadí). Zánik neaktivního okna pořadí ostatních nemění.
 *
 * @param vp Viewport zanikajícího okna (ImGui volá i pro viewport bez okna systému: nic).
 */
static void uk_os_destroy(ImGuiViewport *vp)
{
    if (!uk_os_remove(vp->ID))
        return;
    if (s_uk_vp_focused != vp->ID)
        return;
    s_uk_vp_focused = 0;
    if (vp->ParentViewportId != 0 && uk_os_index(vp->ParentViewportId) >= 0) {
        s_uk_vp_focused = vp->ParentViewportId;
        uk_os_raise(vp->ParentViewportId);
    }
}

/**
 * @brief Zapne okna systému (uk_viewports_enable()) s náhradním systémem, který vede pořadí a aktivní okno.
 *
 * @pre Kontext z uk_context_create() před prvním snímkem.
 * @post Hlavní okno je v pořadí jediné a aktivní.
 */
static void uk_os_enable(void)
{
    uk_viewports_enable();
    ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
    pio.Platform_ShowWindow = uk_os_show;
    pio.Platform_DestroyWindow = uk_os_destroy;
    s_uk_os_n = 0;
    s_uk_os_last_show_flags = 0;
    uk_os_raise(ImGui::GetMainViewport()->ID);
    s_uk_vp_focused = ImGui::GetMainViewport()->ID;
}

/**
 * @brief S18: nové okno nástroje otevřené kliknutím v nabídce s vlastním oknem systému neskončí pod hlavním oknem.
 *
 * Stav z výpisu skutečného běhu (../dbg-s18-seed-UUURDDDDWAWE.log): hlavní
 * okno má nabídku, jejíž podnabídka se do něj nevejde a má vlastní okno
 * systému (vlastníkem je hlavní okno). Kliknutí na položku toto okno
 * aktivuje. Položka otevře okno nástroje, které nemá uloženou polohu ani
 * velikost, počátkem leží v hlavním okně a nevejde se do něj: viewport
 * dostane dodatečně s ImGuiViewportFlags_NoFocusOnAppearing a jeho okno
 * systému se ukáže bez aktivace. Nabídka zanikne, systém aktivuje a zvedne
 * jejího vlastníka a okno nástroje je pod hlavním oknem. Snímek testu
 * volá ui_viewports_activate_new() jako aplikace (myimgui.cpp před
 * ImGui::Render()).
 *
 * Dál ověřuje, co funkce nechává: okno s ImGuiWindowFlags_NoFocusOnAppearing
 * (hláška) se ukáže bez aktivace.
 *
 * Test nepokrývá skutečná okna systému: pravidla náhradního systému
 * (uk_os_show(), uk_os_destroy()) jsou opsaná z výpisu běhu na Windows,
 * a to, že kliknutí okno nabídky aktivuje, test jen nastaví.
 */
static void test_viewports_new_tool_window_stays_above_main(void)
{
    ImGuiContext *ctx = uk_context_create();
    ImGuiContext &g = *ctx;
    uk_os_enable();
    const ImGuiID main_id = ImGui::GetMainViewport()->ID;
    bool open_menu = false, close_menu = false, show_tool = false, show_toast = false, menu_drawn = false;
    auto frame = [&]() {
        ui_viewports_sync_order();
        ImGui::NewFrame();
        /* hlavní okno přes celý hlavní viewport (1280 x 720), vzadu */
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(1280.0f, 720.0f), ImGuiCond_Always);
        ImGui::Begin("Main###uk_os_main", NULL,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
        if (open_menu) {
            ImGui::OpenPopup("uk_os_menu");
            open_menu = false;
        }
        /* nabídka přes pravou hranu hlavního okna: vlastní okno systému, vlastník = hlavní okno */
        ImGui::SetNextWindowPos(ImVec2(1200.0f, 100.0f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(300.0f, 200.0f), ImGuiCond_Always);
        menu_drawn = false;
        if (ImGui::BeginPopup("uk_os_menu", ImGuiWindowFlags_NoSavedSettings)) {
            menu_drawn = true;
            ImGui::TextUnformatted("item");
            if (close_menu) {
                /* kliknutí na položku: nabídka se zavře a otevře se okno nástroje */
                ImGui::CloseCurrentPopup();
                close_menu = false;
                show_tool = true;
            }
            ImGui::EndPopup();
        }
        ImGui::End();
        if (show_tool) {
            /* okno nástroje bez uložené polohy: počátek v hlavním okně, nevejde se do něj */
            ImGui::SetNextWindowPos(ImVec2(800.0f, 300.0f), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(900.0f, 700.0f), ImGuiCond_FirstUseEver);
            ImGui::Begin("Tool###uk_os_tool", NULL, ImGuiWindowFlags_NoSavedSettings);
            ImGui::TextUnformatted("tool");
            ImGui::End();
        }
        if (show_toast) {
            ImGui::SetNextWindowPos(ImVec2(1000.0f, 10.0f), ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize(ImVec2(600.0f, 100.0f), ImGuiCond_FirstUseEver);
            ImGui::Begin("Toast###uk_os_toast", NULL, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
            ImGui::TextUnformatted("toast");
            ImGui::End();
        }
        ui_viewports_activate_new();
        ImGui::Render();
        ImGui::UpdatePlatformWindows();
    };
    char err[1024] = "";
    auto expect = [&](bool ok, const char *what) {
        if (!ok) {
            const size_t n = strlen(err);
            snprintf(err + n, sizeof(err) - n, "%s%s", n ? "; " : "", what);
        }
        return ok;
    };
    char msg[384];
    do {
        for (int i = 0; i < 4; i++) frame();
        open_menu = true;
        for (int i = 0; i < 4; i++) frame();
        ImGuiWindow *menu = g.OpenPopupStack.Size > 0 ? g.OpenPopupStack[0].Window : NULL;
        if (!expect(menu != NULL && menu_drawn, "no menu window")) break;
        if (!expect(menu->ViewportOwned, "the menu that does not fit the main window has its own platform window")) break;
        const ImGuiID menu_id = menu->Viewport->ID;
        expect(menu->Viewport->ParentViewportId == main_id, "the owner of the menu platform window is the main window");
        expect(s_uk_vp_focused == main_id, "the menu platform window is shown without activation");
        expect(uk_os_index(menu_id) == 0, "the menu platform window is on top");

        /* kliknutí na položku: systém aktivuje okno nabídky; položka nabídku zavře a otevře okno nástroje */
        s_uk_vp_focused = menu_id;
        for (int i = 0; i < 2; i++) frame();
        close_menu = true;
        for (int i = 0; i < 6; i++) frame();
        ImGuiWindow *tool = ImGui::FindWindowByName("###uk_os_tool");
        if (!expect(tool != NULL, "no tool window")) break;
        if (!expect(tool->ViewportOwned && tool->Viewport->PlatformWindowCreated, "the tool window that does not fit the main window has its own platform window")) break;
        expect(uk_os_index(menu_id) < 0, "the menu platform window is gone");
        snprintf(msg, sizeof(msg), "the new tool window lies above the main window (z-order index: tool %d, main %d; active %08X, tool %08X, main %08X; shown with flags 0x%X)",
                 uk_os_index(tool->Viewport->ID), uk_os_index(main_id), s_uk_vp_focused, tool->Viewport->ID, main_id, s_uk_os_last_show_flags);
        expect(uk_os_index(tool->Viewport->ID) >= 0 && uk_os_index(tool->Viewport->ID) < uk_os_index(main_id), msg);
        expect(s_uk_vp_focused == tool->Viewport->ID, "the new tool window is the active platform window");

        /* okno, které fokus při otevření nechce, se ukáže bez aktivace */
        show_toast = true;
        for (int i = 0; i < 4; i++) frame();
        ImGuiWindow *toast = ImGui::FindWindowByName("###uk_os_toast");
        if (!expect(toast != NULL && toast->ViewportOwned && toast->Viewport->PlatformWindowCreated, "no toast platform window")) break;
        expect(s_uk_vp_focused == tool->Viewport->ID, "a window with NoFocusOnAppearing does not take the platform focus");
    } while (0);
    uk_context_destroy(ctx);
    TEST_ASSERT_EQUAL_STRING("", err);
}

/**
 * @brief Okno není větší než pracovní plocha: výchozí 4000 x 4000 i minimum nad plochou se oříznou.
 *
 * Bez údajů o monitorech je pracovní plochou hlavní viewport (1280 x 720).
 */
static void test_window_clamped_to_work_area(void)
{
    ImGuiContext *ctx = uk_context_create();

    st_UI_WINDOW_SPEC spec = { "Clamped", "uk_clamped", 4000.0f, 4000.0f, 0.0f, 0.0f, 0, UI_WINDOW_PLACE_NONE };
    ImGuiWindow *w = uk_window_frame(&spec);
    /* pracovní plocha hlavního viewportu je známá až po prvním snímku */
    const ImVec2 work = ImGui::GetMainViewport()->WorkSize;
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_TRUE(work.x > 0.0f && work.y > 0.0f);
    TEST_ASSERT_TRUE(w->Size.x <= work.x);
    TEST_ASSERT_TRUE(w->Size.y <= work.y);
    TEST_ASSERT_EQUAL_FLOAT(work.x, w->Size.x);
    TEST_ASSERT_EQUAL_FLOAT(work.y, w->Size.y);

    /* minimum větší než plocha se sníží na plochu */
    st_UI_WINDOW_SPEC spec2 = { "Clamped min", "uk_clamped_min", 100.0f, 100.0f, 5000.0f, 5000.0f, 0, UI_WINDOW_PLACE_NONE };
    w = uk_window_frame(&spec2);
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_EQUAL_FLOAT(work.x, w->Size.x);
    TEST_ASSERT_EQUAL_FLOAT(work.y, w->Size.y);

    /* okno s automatickou velikostí a obsahem nad plochu strop dodrží také */
    ImGui::NewFrame();
    st_UI_WINDOW_SPEC spec3 = { "Clamped auto", "uk_clamped_auto", 0.0f, 0.0f, 0.0f, 0.0f,
                                ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_NONE };
    for (int i = 0; i < 3; i++) {
        if (i > 0)
            ImGui::NewFrame();
        ui_window_begin(&spec3, NULL);
        ImGui::Dummy(ImVec2(5000.0f, 5000.0f));
        ui_window_end();
        ImGui::EndFrame();
    }
    w = ImGui::FindWindowByName("###uk_clamped_auto");
    TEST_ASSERT_NOT_NULL(w);
    TEST_ASSERT_TRUE(w->Size.x <= work.x);
    TEST_ASSERT_TRUE(w->Size.y <= work.y);

    uk_context_destroy(ctx);
}

/**
 * @brief Text zkratek: na macOS znak Cmd místo "Ctrl" a "Strg", jinde beze změny.
 */
static void test_shortcut_text(void)
{
#define CMD UI_SHORTCUT_CMD
    static const struct { const char *in; const char *mac; } cases[] = {
        { "Ctrl+Shift+B", CMD "+Shift+B" },
        { "Alt+Ctrl+Enter", "Alt+" CMD "+Enter" },
        { "Move by one byte (Ctrl+Left / Ctrl+Right)", "Move by one byte (" CMD "+Left / " CMD "+Right)" },
        { "Rückgängig (Strg+Z)", "Rückgängig (" CMD "+Z)" },
        { "Ctrl + click on - or +", CMD " + click on - or +" },
        { "Hold Ctrl to move", "Hold Ctrl to move" },
        { "XCtrl+A, Alt+B", "XCtrl+A, Alt+B" },
        { "Ctrl", "Ctrl" },
        { "", "" },
    };
    ImGuiContext *ctx = uk_context_create();
    ImGuiIO &io = ImGui::GetIO();
    for (const auto &c : cases) {
        io.ConfigMacOSXBehaviors = true;
        TEST_ASSERT_EQUAL_STRING(c.mac, ui_shortcut_text(c.in).c_str());
        io.ConfigMacOSXBehaviors = false;
        TEST_ASSERT_EQUAL_STRING(c.in, ui_shortcut_text(c.in).c_str());
    }
    TEST_ASSERT_EQUAL_STRING("", ui_shortcut_text_mac(NULL).c_str());
    uk_context_destroy(ctx);
#undef CMD
}

/**
 * @brief Vstupní bod testu.
 * @return Počet neúspěšných testů (0 = vše prošlo).
 */
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_tokens_match_overlay);
    RUN_TEST(test_scale_compute);
    RUN_TEST(test_scale_state);
    RUN_TEST(test_scale_px);
    RUN_TEST(test_font_size_follows_scale);
    RUN_TEST(test_glyph_coverage);
    RUN_TEST(test_missing_fonts_fallback);
    RUN_TEST(test_scale_cfg_load);
    RUN_TEST(test_scale_cfg_roundtrip);
    RUN_TEST(test_all_color_slots_set);
    RUN_TEST(test_contrast);
    RUN_TEST(test_theme_idempotent);
    RUN_TEST(test_window_id_stable);
    RUN_TEST(test_window_first_size);
    RUN_TEST(test_window_form_padding);
    RUN_TEST(test_window_escape);
    RUN_TEST(test_window_escape_after_menu);
    RUN_TEST(test_window_escape_hides_nav_cursor);
    RUN_TEST(test_viewports_child_above_focused_parent);
    RUN_TEST(test_viewports_sync_order_rules);
    RUN_TEST(test_viewports_new_tool_window_stays_above_main);
    RUN_TEST(test_window_clamped_to_work_area);
    RUN_TEST(test_shortcut_text);
    return UNITY_END();
}
