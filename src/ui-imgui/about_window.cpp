/**
 * @file   about_window.cpp
 * @brief  Okno About: verze a build, fotka stroje, postupně vypisovaný úvod, odkaz, poděkování, licence.
 *
 * Okno se otevírá rámem uikit (ui_window_begin() / ui_window_end(), druh
 * UI_WINDOW_KIND_FORM: okraj UI_WINDOW_PAD), velikost z obsahu
 * (AlwaysAutoResize). Vše je vystředěné. Velikosti písma jdou přes
 * ImGui::PushFont(NULL, velikost) z tokenů (UI_FONT_SMALL, nadpis
 * ABOUT_TITLE_FONT); měřítko UI přidává ImGui. Fotka stroje má logickou
 * velikost bitmapy krát měřítko UI, nejvýš šířku nejširšího textu okna
 * (ABOUT_PHOTO_*). Šířka textu je z minulého snímku, proto okno zůstane
 * skryté, dokud se jeho velikost neustálí (about_hold_until_sized()).
 *
 * Skryté tlačítko (popisek a parametry záměrně zakódované) se ukáže po
 * 4 minutách s otevřeným oknem, jen když INI existuje, nebo při současném
 * držení tří kláves; spustí tutéž binárku jako samostatný proces s volbou
 * --spdfd a okno zavře. Záměr autora, chování se nemění.
 *
 * @par Vlákna
 * Jen UI vlákno, uvnitř snímku ImGui.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2015-2026 Michal Hucik <hucik@ordoz.com>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_process.h>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#include <limits.h>
#endif

// Lokalizace
#include "i18n.h"

#include "ui-imgui/bootstrap/images.h"
#include "emulator/cfgmain.h"
#include "build_revision/build_revision.h"
#include "emulator/mzarch/mzarch_platform.h"

#include "about_window.h"

/** @brief Velikost písma nadpisu okna v logických px (1,75 násobek UI_FONT_BASE, jako dřívější SetWindowFontScale(1.75)). */
#define ABOUT_TITLE_FONT (UI_FONT_BASE * 1.75f)

/**
 * @brief Šířka nejširšího textu okna v minulém snímku (px; 0 = okno se ještě nekreslilo).
 *
 * Fotka se kreslí před většinou textů, proto se šířka bere z minulého
 * snímku. Okno se ukáže, až když se šířka mezi dvěma snímky nezmění
 * (about_hold_until_sized()).
 */
static float s_text_max_w_last = 0.0f;
/** @brief Šířka nejširšího textu v právě kresleném snímku (px). */
static float s_text_max_w = 0.0f;

/** @brief Nejvýš tolik snímků za sebou čeká okno skryté na ustálení velikosti (pojistka, obvykle stačí jeden). */
#define ABOUT_SIZE_WAIT_MAX 4
/** @brief ID okna About v ImGui (0 = okno ještě nevzniklo); k nalezení okna před Begin(). */
static ImGuiID s_about_window_id = 0;
/** @brief Kolik snímků za sebou už okno čekalo skryté na ustálení velikosti. */
static int s_size_wait_frames = 0;
/** @brief Obdélník fotky v posledním snímku (px obrazovky); platí jen při s_photo_drawn. */
static ImVec4 s_photo_rect;
/** @brief Fotka se v posledním snímku kreslila. */
static bool s_photo_drawn = false;

/**
 * @brief Zapamatuje šířku textu pro strop velikosti fotky.
 * @param w Šířka textu v px.
 */
static void about_note_text_width(float w)
{
    if (w > s_text_max_w) s_text_max_w = w;
}

/**
 * @brief Nastaví vodorovnou polohu kurzoru tak, aby prvek dané šířky ležel na středu okna.
 *
 * Nejvýš do levého okraje obsahu: prvek širší než obsah okna začne na okraji,
 * okno s automatickou velikostí se rozšíří a v dalším snímku je prvek na
 * středu uvnitř obsahu (bez meze by se středil přes okraj okna a okno by se
 * nerozšířilo).
 *
 * @param item_w Šířka prvku v px.
 * @pre Uvnitř okna About.
 */
static void about_center_cursor(float item_w)
{
    const float window_width = ImGui::GetWindowSize().x;
    float x = (window_width - item_w) * 0.5f;
    const float pad = ImGui::GetCurrentWindowRead()->WindowPadding.x;
    if (x < pad) x = pad;
    ImGui::SetCursorPosX(x);
}

/**
 * @brief Text vystředěný v okně.
 * @param text Text (UTF-8); nesmí být NULL.
 * @pre Uvnitř okna About.
 */
static void CenteredText(const char *text)
{
    float text_width = ImGui::CalcTextSize(text).x;
    about_note_text_width(text_width);
    about_center_cursor(text_width);
    ImGui::Text("%s", text);
}

/**
 * @brief Text dané barvy vystředěný v okně (místo vyhrazené pro ještě nevypsaný řádek úvodu).
 * @param txtColor Barva textu. @param text Text (UTF-8); nesmí být NULL.
 * @pre Uvnitř okna About.
 */
static void CenteredColorText(ImVec4 txtColor, const char *text)
{
    float text_width = ImGui::CalcTextSize(text).x;
    about_note_text_width(text_width);
    about_center_cursor(text_width);
    ImGui::TextColored(txtColor, "%s", text);
}

/**
 * @brief Počet znaků UTF-8 v řetězci.
 * @param s Řetězec ukončený nulou; nesmí být NULL.
 * @return Počet znaků (ne bajtů).
 */
static int utf8_strlen(const char *s)
{
    int count = 0;
    while (*s)
    {
        /* Přeskočíme continuation bajty (10xxxxxx) */
        if ((*s & 0xC0) != 0x80)
            count++;
        s++;
    }
    return count;
}

/**
 * @brief Bajtový offset za n-tým znakem UTF-8.
 * @param s Řetězec ukončený nulou; nesmí být NULL.
 * @param char_count Počet znaků od začátku (>= 1).
 * @return Offset v bajtech za posledním bajtem n-tého znaku (nejvýš délka řetězce).
 */
static int utf8_byte_offset(const char *s, int char_count)
{
    const char *p = s;
    int count = 0;
    while (*p && count < char_count)
    {
        if ((*p & 0xC0) != 0x80)
            count++;
        if (count < char_count)
            p++;
        else
            break;
    }
    /* Přeskočíme zbývající continuation bajty aktuálního znaku */
    if (*p)
    {
        p++;
        while (*p && (*p & 0xC0) == 0x80)
            p++;
    }
    return (int)(p - s);
}

/**
 * @brief Vystředěný řádek, ze kterého je vidět jen prvních @p char_len znaků (zbytek barvou pozadí).
 *
 * Řádek zabírá místo celého textu, takže se okno při vypisování nemění.
 *
 * @param text Text (UTF-8); NULL nebo char_len <= 0 = nic.
 * @param char_len Počet viditelných znaků.
 * @pre Uvnitř okna About.
 */
static void CenteredTextLen(const char *text, int char_len)
{
    if (!text || char_len <= 0)
        return;

    float text_width = ImGui::CalcTextSize(text).x;
    about_note_text_width(text_width);

    about_center_cursor(text_width);

    /* Převod počtu UTF-8 znaků na bajtový offset */
    int byte_offset = utf8_byte_offset(text, char_len);

    std::string partialText = std::string(text, byte_offset);
    ImGui::Text("%s", partialText.c_str());
    /* Zbývající znaky vykreslíme barvou pozadí */
    ImVec4 bgColor = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    ImGui::SameLine(0, 0);
    ImGui::TextColored(bgColor, "%s", text + byte_offset);
}

/**
 * @brief Fotka stroje vystředěná v okně, ve velikosti podle měřítka UI.
 *
 * Logická velikost je velikost bitmapy v px; skutečná šířka je ui_px()
 * z ní, nejvýš šířka nejširšího textu okna z minulého snímku, ale nikdy
 * se kvůli stropu nezmenší pod velikost bitmapy (při měřítku 1,0 fotka
 * ostrá 1 : 1, při menším měřítku se zmenší s ním). Výška drží poměr stran.
 *
 * @param img Bitmapa; nesmí být NULL, šířka a výška kladné.
 * @pre Uvnitř okna About.
 * @post s_photo_rect a s_photo_drawn popisují nakreslenou fotku.
 */
static void CenteredImage(ui_glimage_t *img)
{
    const float bmp_w = (float)img->width;
    const float bmp_h = (float)img->height;
    float w = floorf(ui_px(bmp_w));
    /* strop: šířka textu, ale ne pod velikost bitmapy */
    const float cap = (s_text_max_w_last > bmp_w) ? floorf(s_text_max_w_last) : bmp_w;
    if (w > cap) w = cap;
    if (w < 1.0f) w = 1.0f;
    const float h = floorf(w * bmp_h / bmp_w);
    about_center_cursor(w);
    ImGui::Image(img->texture, ImVec2(w, h));
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    s_photo_rect = ImVec4(a.x, a.y, b.x, b.y);
    s_photo_drawn = true;
}

/**
 * @brief Tlačítko ImGui zarovnané na střed okna (skryté tlačítko, vzhled se nemění).
 *
 * @param label Text tlačítka.
 * @return true, pokud bylo tlačítko kliknuto.
 * @pre Uvnitř okna About.
 */
static bool CenteredButton(const char *label)
{
    float button_width = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2;

    about_center_cursor(button_width);
    return ImGui::Button(label);
}

/**
 * @brief Tlačítko uikit (ui_button(), výška UI_CONTROL_H) zarovnané na střed okna.
 * @param label Popisek (tvar z _L()). @param kind Druh tlačítka.
 * @return true = tlačítko bylo stisknuto.
 * @pre Uvnitř okna About.
 */
static bool CenteredUiButton(const char *label, en_UI_BUTTON kind)
{
    about_center_cursor(ui_button_icon_fit_width(label, NULL));
    return ui_button(label, kind);
}

/**
 * @brief Odkaz (ImGui::TextLinkOpenURL()) zarovnaný na střed okna.
 *
 * ImGui k odkazu přidává bublinu "Open '...'" a kontextovou nabídku Copy Link.
 *
 * @param label Text odkazu. @param url Adresa, kterou otevře klik.
 * @pre Uvnitř okna About.
 */
static void CenteredTextLinkOpenURL(const char *label, const char *url)
{
    float text_width = ImGui::CalcTextSize(label).x;
    about_note_text_width(text_width);

    about_center_cursor(text_width);
    ImGui::TextLinkOpenURL(label, url);
    ui_test_mark("about.link");
}

/** @brief Prodleva mezi dvěma znaky postupně vypisovaného úvodu (ms). */
#define EPIC_TEXT_SPEED_MS 100
/** @brief Po kolika krocích vypisování se ukáže skryté tlačítko (4 minuty). */
#define SHOW_BUTTON_TIMEOUT ((4 * 60 * 1000) / EPIC_TEXT_SPEED_MS) // 4 minuty

/**
 * @brief Detekuje absolutní cestu k aktuálně běžící binárce.
 *
 * Cesta je potřeba pro spuštění další instance téhož exe v alternativním
 * launch módu (musí běžet v samostatném procesu kvůli vlastnímu SDL/ImGui
 * kontextu).
 *
 * @return Newly-allocated UTF-8 string s absolutní cestou, nebo @c NULL
 *         při selhání detekce. Volající uvolní přes @c g_free().
 */
static char *get_current_executable_path(void)
{
#ifdef _WIN32
    /* Windows: GetModuleFileNameW vrací UTF-16, převedeme na UTF-8 přes glib. */
    wchar_t wbuf[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, wbuf, MAX_PATH);
    if (len == 0 || len == MAX_PATH)
    {
        return NULL;
    };
    return g_utf16_to_utf8((const gunichar2 *)wbuf, -1, NULL, NULL, NULL);
#else
    /* Linux: /proc/self/exe je symlink na běžící binárku. */
    char buf[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len <= 0)
    {
        return NULL;
    };
    buf[len] = '\0';
    return g_strdup(buf);
#endif
}

/**
 * @brief Spustí modul @c spdfd jako samostatný proces.
 *
 * Volá @c SDL_CreateProcess s cestou k aktuálně běžícímu exe a parametrem.
 * Subproces žije paralelně s hlavním procesem a po jeho
 * skončení hlavní proces pokračuje bez přerušení.
 *
 * SDL_Process handle je okamžitě uvolněn - subproces nepřebíráme (nečekáme
 * na jeho exit, neřešíme jeho stdout/stderr).
 */
static void launch_spdfd_subprocess(void)
{
    char *exe_path = get_current_executable_path();
    if (!exe_path)
    {
        SDLAPP_ERROR("Cannot detect own executable path for spdfd subprocess");
        return;
    };

    /* Handshake tabulka pro --spdfd. Pořadí je významné - subproces ji
     * dekóduje a porovná s argumenty. Klíč a tabulka jsou duplikované
     * v spdfd_main.cpp; obě strany musí zůstat synchronizované. */
    static constexpr uint32_t K = 0xC0FEu;
    static constexpr uint32_t TABLE[3] = { 0xC3DEu, 0xC522u, 0xC242u };

    char p1[16], p2[16], p3[16];
    std::snprintf(p1, sizeof(p1), "%u", TABLE[0] ^ K);
    std::snprintf(p2, sizeof(p2), "%u", TABLE[1] ^ K);
    std::snprintf(p3, sizeof(p3), "%u", TABLE[2] ^ K);

    const char *args[] = { exe_path, "--spdfd", p1, p2, p3, NULL };
    SDL_Process *proc = SDL_CreateProcess(args, false);
    if (!proc)
    {
        SDLAPP_ERROR("SDL_CreateProcess failed: %s", SDL_GetError());
    }
    else
    {
        /* Handle už nepotřebujeme - subproces žije nezávisle. */
        SDL_DestroyProcess(proc);
    };

    g_free(exe_path);
}

/**
 * @brief Vrátí dekódovaný label, který nepotřebuje další komentář.
 *
 * @return Pointer na NUL-terminovaný UTF-8 řetězec. Buffer žije po celý
 *         běh programu.
 */
static const char *spdfd_get_button_label(void)
{
    static constexpr uint8_t LABEL_KEY = 0x5Au;
    static constexpr uint8_t LABEL_ENC[] = {
        0x08, 0x2F, 0x34, 0x7A, 0x1F, 0x3B, 0x29, 0x2E, 0x3F, 0x28, 0x7A,
        0x1F, 0x3D, 0x3D, 0x7A, 0x1D, 0x3B, 0x37, 0x3F, 0x7A, 0x60, 0x73,
    };
    static char label[sizeof(LABEL_ENC) + 1] = { 0 };
    if (label[0] == '\0')
    {
        for (size_t i = 0; i < sizeof(LABEL_ENC); ++i)
        {
            label[i] = static_cast<char>(LABEL_ENC[i] ^ LABEL_KEY);
        };
        label[sizeof(LABEL_ENC)] = '\0';
    };
    return label;
}

/** @brief Počet už vypsaných znaků právě vypisovaného řádku úvodu. */
static int g_epic_char_count = 0;
/** @brief Index právě vypisovaného řádku úvodu (předchozí jsou celé). */
static int g_epic_line_index = 0;
/** @brief Zbývající kroky do ukázání skrytého tlačítka (jen s existujícím INI). */
static int g_show_button_counter = SHOW_BUTTON_TIMEOUT;
/** @brief Skryté tlačítko ukázané kombinací kláves (do zavření okna). */
static bool g_show_button_bypass = false;

/**
 * @brief Postupně vypisovaný úvod (po znaku každých EPIC_TEXT_SPEED_MS) a skryté tlačítko.
 *
 * Nevypsané řádky se kreslí barvou pozadí (místo je vyhrazené, okno se
 * při vypisování nemění).
 *
 * @param p_open Viditelnost okna (skryté tlačítko okno zavře); smí být NULL.
 * @pre Uvnitř okna About.
 */
static void printEpicText(bool *p_open)
{
    static auto start_time = std::chrono::steady_clock::now();

    const char *epic_txt[] = {
        {"\n"},
        {_("Come closer, my friend.")},
        {_("Sit down and listen to a tale from ancient times.")},
        {_("From a time when data were real zeros and ones,")},
        {_("and computers were still real computers...")},
        {"\n"},
        {_("A tale of a computer that was born in the land of the rising sun!")},
        {NULL}};

    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - start_time).count();

    if (elapsed > EPIC_TEXT_SPEED_MS)
    {
        start_time = now;
        g_epic_char_count++;

        if (epic_txt[g_epic_line_index] && g_epic_char_count > utf8_strlen(epic_txt[g_epic_line_index]))
        {
            g_epic_char_count = 0;
            g_epic_line_index++;
        }
        else
        {
            if (g_show_button_counter > 0)
            {
                g_show_button_counter--;
            };
        };
    }

    for (int i = 0; i < g_epic_line_index; i++)
    {
        CenteredText(epic_txt[i]);
    }

    if (epic_txt[g_epic_line_index] != NULL)
    {
        CenteredTextLen(epic_txt[g_epic_line_index], g_epic_char_count);
    }

    if (epic_txt[g_epic_line_index] != NULL)
    {
        int next_line = (g_epic_char_count == 0) ? g_epic_line_index : g_epic_line_index + 1;
        ImVec4 bgColor = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
        // ImVec4 bgColor = ImVec4(1.0f, 0.0f, 0.0f, 1.0f);
        for (int i = next_line; epic_txt[i] != NULL; i++)
        {
            CenteredColorText(bgColor, epic_txt[i]);
        };
    };

    {
        static constexpr uint8_t S[3] = { 0x0D, 0x1B, 0x07 };
        int ok = 0;
        for (size_t i = 0; i < sizeof(S); ++i)
        {
            int o = (S[i] ^ (0x40 + (int)i)) - 'A';
            if (ImGui::IsKeyDown((ImGuiKey)(ImGuiKey_A + o))) ok++;
        }
        if (ok == (int)sizeof(S)) g_show_button_bypass = true;
    }

    if (g_show_button_bypass || g_show_button_counter <= 0)
    {
        ImGui::Text("\n");
        if (CenteredButton(spdfd_get_button_label()))
        {
            g_show_button_counter = SHOW_BUTTON_TIMEOUT;
            g_show_button_bypass = false;
            launch_spdfd_subprocess();
            if (p_open) *p_open = false;
        };
        ImGui::Text("\n");
    };
}

extern "C" void about_window_copyright(const char *build_date, char *buf, size_t size)
{
    if (!buf || size == 0) return;
    int year = 0;
    if (build_date)
    {
        int digits = 0;
        for (const char *p = build_date; *p >= '0' && *p <= '9' && digits < 4; p++, digits++) year = year * 10 + (*p - '0');
        if (digits != 4) year = 0;
    };
    /* jména se nepřekládají; "©" a "č", "í" jako UTF-8 */
    if (year > ABOUT_COPYRIGHT_FIRST_YEAR)
        snprintf(buf, size, "\xc2\xa9 %d - %d - Michal Hu\xc4\x8d\xc3\xadk - ORDOZ", ABOUT_COPYRIGHT_FIRST_YEAR, year);
    else
        snprintf(buf, size, "\xc2\xa9 %d - Michal Hu\xc4\x8d\xc3\xadk - ORDOZ", ABOUT_COPYRIGHT_FIRST_YEAR);
}

extern "C" bool about_window_test_photo_rect(float *x0, float *y0, float *x1, float *y1)
{
    if (!s_photo_drawn) return false;
    if (x0) *x0 = s_photo_rect.x;
    if (y0) *y0 = s_photo_rect.y;
    if (x1) *x1 = s_photo_rect.z;
    if (y1) *y1 = s_photo_rect.w;
    return true;
}

/**
 * @brief Před Begin(): okno About, které se znovu otevírá, zůstane první snímek skryté a jen se změří.
 *
 * Nové okno ImGui před prvním zobrazením jeden snímek skryje a změří, běžné
 * okno při znovuotevření ne. Šířka textu z minulého otevření, ze které se
 * bere šířka fotky, už ale nemusí platit (jiný jazyk nebo měřítko UI);
 * okno by se pak ukázalo v jedné velikosti a hned v dalším snímku změnilo.
 * Měřicí snímek zařídí stejně jako ImGui u nového okna, o prodloužení
 * rozhodne about_hold_until_sized().
 *
 * @pre UI vlákno, uvnitř snímku ImGui, před ui_window_begin() okna About.
 * @post Znovu otevírané okno má HiddenFramesCannotSkipItems = 2 (ImGui ji
 *       v Begin() nejdřív sníží, okno je tedy skryté právě tento snímek).
 */
static void about_hide_reopening_window(void)
{
    if (s_about_window_id == 0)
    {
        return;
    };
    ImGuiWindow *window = ImGui::FindWindowByID(s_about_window_id);
    if (window != NULL && !window->WasActive)
    {
        window->HiddenFramesCannotSkipItems = 2;
        s_size_wait_frames = 0;
    };
}

/**
 * @brief Na konci snímku: skryté okno About zůstane skryté i v dalším snímku, pokud se mu v něm změní šířka fotky.
 *
 * Fotka bere šířku textu z minulého snímku (s_text_max_w_last). Liší-li
 * se od šířky změřené v tomto snímku, bude okno v dalším snímku jinak
 * velké (při prvním otevření má fotka v měřicím snímku jen šířku bitmapy,
 * při UI 200 % tak okno naroste o 210 px). Okno, které je teď skryté
 * (měřicí snímek), proto počká skryté ještě jeden snímek a okno systému
 * vznikne rovnou ve výsledné velikosti.
 *
 * Proč na tom záleží: v Linuxu s ovladačem NVIDIA (GLX pod XWaylandem,
 * 580.196.07) kreslicí plocha okna nepřevezme změnu velikosti, která přijde
 * v prvních snímcích po jeho zobrazení. Obsah se pak kreslí posunutý nahoru,
 * dole zůstane černý pruh a tlačítka nereagují tam, kde jsou vidět, dokud
 * se okno nepřesune. Změřeno samostatnou sondou SDL3 + OpenGL bez ImGui
 * (změna velikosti v 1. a 2. snímku po zobrazení chybná, od 3. snímku
 * v pořádku); příčina uvnitř ovladače `[neověřeno]`.
 *
 * Pojistka: nejvýš ABOUT_SIZE_WAIT_MAX snímků za sebou, pak se okno ukáže
 * i s neustálenou velikostí.
 *
 * @pre Uvnitř okna About (aktuální okno ImGui), před přepisem s_text_max_w_last.
 * @post Okno je v dalším snímku skryté, právě když je skryté teď, šířka
 *       fotky se mění a pojistka ještě nedošla.
 */
static void about_hold_until_sized(void)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    s_about_window_id = window->ID;
    if (!window->Hidden)
    {
        s_size_wait_frames = 0;
        return;
    };
    const bool width_changes = floorf(s_text_max_w) != floorf(s_text_max_w_last);
    if (width_changes && s_size_wait_frames < ABOUT_SIZE_WAIT_MAX)
    {
        /* ImGui hodnotu v příštím Begin() sníží dřív, než ji použije: 2 = skrytý ještě jeden snímek */
        window->HiddenFramesCannotSkipItems = 2;
        s_size_wait_frames++;
    };
}

void imgui_ShowAboutWindow(bool *p_open)
{
    ImGuiWindowFlags flags =
        ImGuiWindowFlags_AlwaysAutoResize | // Okno se automaticky přizpůsobí obsahu
        ImGuiWindowFlags_NoResize |         // Zakáže změnu velikosti
        ImGuiWindowFlags_NoScrollbar |      // Zakáže scrollbar
        ImGuiWindowFlags_NoCollapse |       // Zakáže možnost sbalení okna
        ImGuiWindowFlags_NoDocking;         // Zakáže možnost dockování

    /* ID okna = dřívější anglické jméno okna (titulek + "##about_window"),
     * aby záznam v souboru rozvržení z anglické instalace platil dál. */
    const char *window_title_text;
    const char *window_id;
    switch (g_mzarch_platform_numeric)
    {
    case 700:
        window_title_text = _("About MZ-700 Emulator");
        window_id = "About MZ-700 Emulator##about_window";
        break;
    case 1500:
        window_title_text = _("About MZ-1500 Emulator");
        window_id = "About MZ-1500 Emulator##about_window";
        break;
    default:
        window_title_text = _("About MZ-800 Emulator");
        window_id = "About MZ-800 Emulator##about_window";
        break;
    };


    /* Multi-viewport ImGui aktivní (ImGuiConfigFlags_ViewportsEnable):
     * About okno bylo vykreslováno jako separátní OS-level SDL window,
     * který OS dával do Z-orderu pod main / pod terminál (běžné na
     * Windows). ImGuiWindowClass.ViewportFlagsOverrideSet s TopMost
     * vynutí, že SDL platform window pro About bude vždy nahoře v OS
     * Z-orderu (= SDL_WINDOW_ALWAYS_ON_TOP). */
    {
        ImGuiWindowClass wc;
        wc.ViewportFlagsOverrideSet = ImGuiViewportFlags_TopMost;
        ImGui::SetNextWindowClass(&wc);
    }

    s_photo_drawn = false;
    s_text_max_w = 0.0f;

    const st_UI_WINDOW_SPEC win_spec = { window_title_text, window_id, 0.0f, 0.0f, 0.0f, 0.0f, flags, UI_WINDOW_PLACE_NONE,
                                         UI_WINDOW_KIND_FORM };
    about_hide_reopening_window();
    if (!ui_window_begin(&win_spec, p_open))
    {
        ui_window_end();
        g_epic_line_index = 0;
        g_epic_char_count = 0;
        return;
    };

    if (ImGui::IsWindowAppearing())
    {
        g_show_button_bypass = false;
    };

    /* Při prvním zobrazení okna (Appearing) ho přesuneme do popředí.
     * Bez toho by se okno otevřené z menu mohlo objevit pod jiným
     * oknem a uživatel by ho přehlédl. */
    if (ImGui::IsWindowAppearing())
        ImGui::SetWindowFocus();

    const char *head_title;
    switch (g_mzarch_platform_numeric)
    {
    case 700:
        head_title = _("Sharp MZ-700 - Emulator");
        break;
    case 1500:
        head_title = _("Sharp MZ-1500 - Emulator");
        break;
    default:
        head_title = _("Sharp MZ-800 - Emulator");
        break;
    };

    ImGui::PushFont(NULL, ABOUT_TITLE_FONT);
    CenteredText(head_title);
    ImGui::PopFont();

    ImGui::PushFont(NULL, UI_FONT_SMALL);

    /* celý řádek jedním formátem, aby šel slovosled přeložit (V270) */
    char version[512];
    snprintf(version, sizeof(version), _("Version: %s %s, Rev.: %d, Build: %s (%s)"), CFGMAIN_EMULATOR_VERSION_NUM_STRING,
             CFGMAIN_EMULATOR_VERSION_TAG, build_revision_get_int(), cfgmain_get_build_datetime(), SDL_GetPlatform());
    CenteredText(version);

    /* Verze knihovny SDL za běhu a ovladače videa a zvuku (v tomto pořadí), pro hlášení chyb:
     * v Linuxu podle ovladače videa (x11 / wayland) jdou nebo nejdou okna nástrojů mimo hlavní
     * okno a podle ovladače zvuku se lišilo tempo emulace. Názvy ovladačů jsou jména SDL, nepřekládají se. */
    const int sdl_version = SDL_GetVersion();
    const char *video_driver = SDL_GetCurrentVideoDriver();
    const char *audio_driver = SDL_GetCurrentAudioDriver();
    char sdl_line[128];
    snprintf(sdl_line, sizeof(sdl_line), "SDL %d.%d.%d (%s, %s)", SDL_VERSIONNUM_MAJOR(sdl_version),
             SDL_VERSIONNUM_MINOR(sdl_version), SDL_VERSIONNUM_MICRO(sdl_version), video_driver ? video_driver : "-",
             audio_driver ? audio_driver : "-");
    CenteredText(sdl_line);

    /* Build ze zdrojů repozitáře NAS1 (vývojové buildy): doplnit větev
     * a commit, aby šlo build jednoznačně dohledat. Oficiální (GitHub)
     * a ostatní buildy řádek nemají. Příznak neuložených změn se
     * připojí ke zkrácenému hashi jako "-dirty" (konvence git describe). */
    if (build_revision_get_repo_origin() == BUILD_REVISION_ORIGIN_NAS1)
    {
        const char *branch = build_revision_is_detached() ? _("detached") : build_revision_get_branch();
        GString *commit = g_string_new(build_revision_get_commit_short());
        if (build_revision_is_dirty() == 1)
        {
            g_string_append(commit, "-dirty");
        };
        GString *source = g_string_new(NULL);
        g_string_printf(source, _("Source: NAS1 repository, branch %s, commit %s"), branch, commit->str);
        CenteredText(source->str);
        g_string_free(source, TRUE);
        g_string_free(commit, TRUE);
    };

    ImGui::PopFont();

    ui_gap(UI_GROUP_GAP);

    const char *photo_name;
    switch (g_mzarch_platform_numeric)
    {
    case 700:
        photo_name = "mz700-photo";
        break;
    case 1500:
        photo_name = "mz1500-photo";
        break;
    default:
        photo_name = "mz800-photo";
        break;
    };

    /* bez bitmapy fotky (chybějící soubor zdrojů) se okno dokreslí bez ní: dřív
     * skončilo returnem bez ui_window_end() a PopStyleVar() (V266) a hláška
     * se opakovala každý snímek; teď jen při objevení okna */
    ui_glimage_t *img = imgui_images_get_image_by_name(photo_name);
    if (img && img->width > 0 && img->height > 0)
    {
        CenteredImage(img);
    }
    else if (ImGui::IsWindowAppearing())
    {
        SDLAPP_ERROR("Failed to get image");
    };

    printEpicText(p_open);

    ui_divider();

    CenteredTextLinkOpenURL("www.ordoz.com/mz800emu", "https://www.ordoz.com/mz800emu");
    char copyright[128];
    about_window_copyright(cfgmain_get_build_date(), copyright, sizeof(copyright));
    CenteredText(copyright);
    ui_test_mark("about.copyright");
    char email[128];
    snprintf(email, sizeof(email), _("Email: %s"), "hucik@ordoz.com");
    CenteredText(email);

    ui_gap(UI_GROUP_GAP);
    CenteredText(_("Special thanks to"));
    CenteredText("Zden\xc4\x9bk \xc3\x81" "dler, Roman Dolej\xc5\xa1\xc3\xad, Petr Odehnal, Martin Veverka");
    CenteredText(_("and the many other \"Sharp's Men\" who explored and"));
    CenteredText(_("documented the hidden secrets of the Sharp MZ-800 computer."));

    ui_divider();
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    CenteredText(_("This program comes with absolutely no warranty."));
    CenteredText(_("See the GNU General Public License, version 3 or later for details."));
    ImGui::PopFont();

    ui_gap(UI_GROUP_GAP);
    if (p_open && CenteredUiButton(_L("Close"), UI_BUTTON_DEFAULT))
    {
        *p_open = false;
    };
    ui_test_mark("about.close");

    /* Esc rámu uikit: ne ten, který zavírá kontextovou nabídku odkazu (Copy Link), a bez opakování (V271) */
    if (ui_window_escape_pressed())
    {
        *p_open = false;
    };

    about_hold_until_sized();
    s_text_max_w_last = s_text_max_w;
    ui_window_end();

    if (!*p_open)
    {
        g_epic_line_index = 0;
        g_epic_char_count = 0;
        g_show_button_counter = SHOW_BUTTON_TIMEOUT;
    };
}
