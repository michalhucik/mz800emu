/**
 * @file   ui_window.cpp
 * @brief  Rám okna nástroje: složení jména se stabilním ID, velikost, omezení a první umístění.
 *
 * Kontrakty jsou v ui_window.h.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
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

#include <math.h>
#include <string.h>

#include "libs/igfd/ImGuiFileDialog.h"
#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "ui-imgui/auto_layout.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_window.h"

extern "C" void ui_window_compose_name(char *buf, int buf_size, const char *title, const char *id)
{
    if (!buf || buf_size <= 0)
        return;
    if (!title)
        title = "";
    if (!id)
        id = "";

    /* titulek končí před prvním "##" (přípona ID z překladového klíče) */
    const char *cut = strstr(title, "##");
    int title_len = cut ? (int)(cut - title) : (int)strlen(title);
    const int id_len = (int)strlen(id);

    /* místo pro "###", ID a nulu má přednost před titulkem */
    int room = buf_size - 1 - 3 - id_len;
    if (room < 0)
        room = 0;
    if (title_len > room) {
        title_len = room;
        /* neuříznout uprostřed znaku UTF-8 (pokračovací bajty mají tvar 10xxxxxx) */
        while (title_len > 0 && ((unsigned char)title[title_len] & 0xC0) == 0x80)
            title_len--;
    }

    ImFormatString(buf, (size_t)buf_size, "%.*s###%s", title_len, title, id);
}

/**
 * @brief Velikost pracovní plochy monitoru, na kterém okno leží.
 *
 * @param name Jméno okna pro ImGui (stačí část od "###").
 * @return Pracovní plocha monitoru okna; u okna, které ještě neexistuje
 *         nebo nemá viewport, monitoru hlavního okna. Bez údajů o monitorech
 *         (testy, běh bez platformní vrstvy) vrací ImGui náhradní monitor
 *         o velikosti hlavního viewportu.
 * @pre Uvnitř snímku ImGui.
 */
static ImVec2 uw_work_area_size(const char *name)
{
    ImGuiViewport *vp = NULL;
    ImGuiWindow *w = name ? ImGui::FindWindowByName(name) : NULL;
    if (w && w->Viewport)
        vp = w->Viewport;
    if (!vp)
        vp = ImGui::GetMainViewport();

    const ImGuiPlatformMonitor *mon = ImGui::GetViewportPlatformMonitor(vp);
    ImVec2 size = mon ? mon->WorkSize : ImVec2(0.0f, 0.0f);
    if (size.x <= 0.0f || size.y <= 0.0f)
        size = ImGui::GetMainViewport()->WorkSize;
    return size;
}

ImVec2 ui_window_work_area(const char *name)
{
    return uw_work_area_size(name);
}

extern "C" bool ui_window_begin(const st_UI_WINDOW_SPEC *spec, bool *p_open)
{
    IM_ASSERT(spec && spec->title && spec->id && spec->id[0]);

    char name[UI_WINDOW_NAME_MAX];
    ui_window_compose_name(name, (int)sizeof(name), spec->title, spec->id);

    if (spec->self_sized) {
        /* velikost, omezení a umístění nastavil volající; rám jen otevře okno */
        const bool form_self = spec->kind == UI_WINDOW_KIND_FORM;
        if (form_self)
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
        const bool visible_self = ImGui::Begin(name, p_open, (ImGuiWindowFlags)spec->flags);
        if (form_self)
            ImGui::PopStyleVar();
        return visible_self;
    }

    const ImVec2 work = uw_work_area_size(name);

    /* výchozí velikost ve skutečných pixelech, nejvýš pracovní plocha; 0 = osa podle obsahu */
    ImVec2 size(spec->w > 0.0f ? ui_px(spec->w) : 0.0f, spec->h > 0.0f ? ui_px(spec->h) : 0.0f);
    if (work.x > 0.0f && size.x > work.x)
        size.x = work.x;
    if (work.y > 0.0f && size.y > work.y)
        size.y = work.y;

    /* první umístění; auto_layout nastaví i velikost, proto se výchozí velikost zapisuje až po něm */
    const ImVec2 hint(size.x > 0.0f ? size.x : ui_px(UI_WINDOW_PLACE_HINT_W),
                      size.y > 0.0f ? size.y : ui_px(UI_WINDOW_PLACE_HINT_H));
    switch (spec->place) {
    case UI_WINDOW_PLACE_PORTRAIT:
        auto_layout_first_use_portrait(name, hint.x, hint.y);
        break;
    case UI_WINDOW_PLACE_NEAR_MOUSE:
        auto_layout_first_use_near_mouse(name, hint.x, hint.y);
        break;
    case UI_WINDOW_PLACE_NONE:
        break;
    }
    ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver);

    /* minimum z popisu, strop = pracovní plocha */
    if (work.x > 0.0f && work.y > 0.0f) {
        ImVec2 min_size(spec->min_w > 0.0f ? ui_px(spec->min_w) : 0.0f, spec->min_h > 0.0f ? ui_px(spec->min_h) : 0.0f);
        if (min_size.x > work.x)
            min_size.x = work.x;
        if (min_size.y > work.y)
            min_size.y = work.y;
        ImGui::SetNextWindowSizeConstraints(min_size, work);
    }

    /* okraj obsahu okna formuláře; ImGui si ho při Begin() zapamatuje pro okno, styl se hned vrací */
    const bool form = spec->kind == UI_WINDOW_KIND_FORM;
    if (form)
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    const bool visible = ImGui::Begin(name, p_open, (ImGuiWindowFlags)spec->flags);
    if (form)
        ImGui::PopStyleVar();
    return visible;
}

extern "C" bool ui_window_growth_untouched(const st_UI_WINDOW_GROWTH *g, float size_now)
{
    return g->grown > 0.0f && fabsf(size_now - g->grown_size) < 1.0f;
}

extern "C" void ui_window_growth_note(st_UI_WINDOW_GROWTH *g, float size_before, float size_after)
{
    if (size_after < size_before + 0.5f)
        return;
    g->grown = (ui_window_growth_untouched(g, size_before) ? g->grown : 0.0f) + (size_after - size_before);
    g->grown_size = size_after;
}

extern "C" float ui_window_growth_take_back(st_UI_WINDOW_GROWTH *g, float size_now, float floor_size)
{
    if (!ui_window_growth_untouched(g, size_now)) {
        ui_window_growth_forget(g);
        return size_now;
    }
    float target = size_now - g->grown;
    if (target < floor_size)
        target = floor_size;
    if (target > size_now - 0.5f)
        return size_now;
    g->grown -= size_now - target;
    g->grown_size = target;
    if (g->grown < 0.5f)
        ui_window_growth_forget(g);
    return target;
}

extern "C" void ui_window_growth_forget(st_UI_WINDOW_GROWTH *g)
{
    g->grown = 0.0f;
    g->grown_size = 0.0f;
}

/**
 * @brief Číslo posledního snímku, na jehož konci některé okno nástroje mělo otevřený popup (nabídku, roletu, dotaz).
 *
 * Zapisuje ui_window_end(). Slouží ui_window_escape_pressed(): nabídku
 * nebo roletu zavírá klávesa Esc navigace ImGui hned na začátku snímku
 * (NavUpdateCancelRequest(), klávesu nezamyká) a fokus vrátí oknu pod
 * nabídkou, které by pak týž stisk vzalo za žádost o zavření.
 */
static int s_popup_open_frame = -1;
/** @brief Kontext ImGui, ke kterému patří s_popup_open_frame (testy střídají kontexty a čísla snímků začínají znovu). */
static ImGuiContext *s_popup_open_ctx = NULL;

extern "C" bool ui_popup_was_open_last_frame(void)
{
    return s_popup_open_ctx == GImGui && s_popup_open_frame == GImGui->FrameCount - 1;
}

/**
 * @brief Číslo posledního snímku, na jehož konci některé okno nástroje zaznamenalo viditelnost kurzoru navigace.
 *
 * Zapisuje ui_window_end() spolu s s_nav_cursor_visible. Slouží
 * ui_window_escape_pressed(): pozná, že kurzor navigace zapnul až stisk
 * Esc, který okno zavírá.
 */
static int s_nav_cursor_frame = -1;
/** @brief Viditelnost kurzoru navigace ImGui (ImGuiContext::NavCursorVisible) na konci snímku s_nav_cursor_frame. */
static bool s_nav_cursor_visible = false;
/** @brief Kontext ImGui, ke kterému patří s_nav_cursor_frame (testy střídají kontexty a čísla snímků začínají znovu). */
static ImGuiContext *s_nav_cursor_ctx = NULL;

extern "C" bool ui_window_escape_pressed(void)
{
    ImGuiContext &g = *GImGui;
    if (g.ActiveId != 0)
        return false;
    /* minulý snímek byl nad oknem popup a teď má okno fokus: tento Esc popup zavřel, okno nechat */
    if (ui_popup_was_open_last_frame())
        return false;
    if (g.IO.KeyCtrl || g.IO.KeyAlt || g.IO.KeyShift || g.IO.KeySuper)
        return false;
    /* bez hierarchie popupů: modál nebo roleta otevřené z okna mají fokus samy a Esc patří jim */
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy))
        return false;
    if (!ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        return false;
    /* týž stisk už na začátku snímku zpracovala navigace ImGui (NavUpdateCancelRequest()): s fokusem ve vnořeném
     * okně (tabulka s posuvníkem) z něj vystoupila, fokus dala vnořenému oknu jako celku a zapnula kurzor
     * navigace. Okno se teď zavírá; kurzor by zůstal zapnutý a po dalším otevření okna klávesou (kliknutí ho
     * vypne) by byl kolem celé tabulky rámeček fokusu (zkoušky myší D14-V9), stejně u prvku s fokusem v okně,
     * které fokus převezme. Kurzor, který před stiskem vidět nebyl, se proto zase vypne; ten, kterým uživatel
     * už navigoval, zůstane */
    if (s_nav_cursor_ctx == &g && s_nav_cursor_frame == g.FrameCount - 1 && !s_nav_cursor_visible && g.NavCursorVisible)
        ImGui::SetNavCursorVisible(false);
    return true;
}

/** @brief Zaregistrované globální zkratky emulátoru (ui_window_set_global_shortcuts()); NULL = žádné. */
static ui_global_shortcuts_fn s_shortcuts_fn = NULL;
/** @brief Číslo snímku, ve kterém naposledy proběhly globální zkratky (ui_window_global_shortcuts_run()). */
static int s_shortcuts_frame = -1;
/** @brief Kontext ImGui, ke kterému patří s_shortcuts_frame (testy střídají kontexty a čísla snímků začínají znovu). */
static ImGuiContext *s_shortcuts_ctx = NULL;

extern "C" void ui_window_set_global_shortcuts(ui_global_shortcuts_fn fn)
{
    s_shortcuts_fn = fn;
}

extern "C" bool ui_window_global_shortcuts_run(void)
{
    if (!s_shortcuts_fn)
        return false;
    if (s_shortcuts_ctx == GImGui && s_shortcuts_frame == GImGui->FrameCount)
        return false;
    s_shortcuts_ctx = GImGui;
    s_shortcuts_frame = GImGui->FrameCount;
    s_shortcuts_fn();
    return true;
}

extern "C" void ui_window_key_consume(int key)
{
    const ImGuiKey k = (ImGuiKey)key;
    if (!ImGui::IsNamedKey(k))
        return;
    ImGui::SetKeyOwner(k, ImGuiKeyOwner_Any, ImGuiInputFlags_LockThisFrame);
}

extern "C" void ui_viewports_sync_order(void)
{
#ifdef __APPLE__
    /* backend SDL3 na macOS rodiče okna systému nenastavuje: pořadí oken tam vztah rodiče nezaručuje */
    return;
#else
    ImGuiContext *ctx = ImGui::GetCurrentContext();
    if (!ctx)
        return;
    ImGuiContext &g = *ctx;
    if (!(g.IO.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) || !(g.IO.BackendFlags & ImGuiBackendFlags_HasParentViewport))
        return;
    /* každý průchod zvedne jeden viewport (nejníže ležící z těch, které jsou pod svým rodičem); zvednutý rodič
     * může nechat pod sebou vlastní potomky, proto se opakuje. Viewport se zvedá nejvýš tolikrát, kolik má
     * předků, strop průchodů je tedy počet viewportů na druhou. */
    const int max_passes = g.Viewports.Size * g.Viewports.Size;
    for (int pass = 0; pass < max_passes; pass++) {
        ImGuiViewportP *lowest = NULL;
        for (ImGuiViewportP *vp : g.Viewports) {
            if (vp->ParentViewportId == 0)
                continue;
            const ImGuiViewportP *parent = (const ImGuiViewportP *)ImGui::FindViewportByID(vp->ParentViewportId);
            if (!parent || parent == vp || vp->LastFocusedStampCount >= parent->LastFocusedStampCount)
                continue;
            if (!lowest || vp->LastFocusedStampCount < lowest->LastFocusedStampCount)
                lowest = vp;
        }
        if (!lowest)
            break;
        lowest->LastFocusedStampCount = ++g.ViewportFocusedStampCount;
    }
#endif
}

extern "C" void ui_viewports_activate_new(void)
{
    ImGuiContext *ctx = ImGui::GetCurrentContext();
    if (!ctx)
        return;
    ImGuiContext &g = *ctx;
    if (!(g.IO.ConfigFlags & ImGuiConfigFlags_ViewportsEnable))
        return;
    /* první snímky po startu ImGui fokus novým oknům systému nedává (UpdatePlatformWindows(), FrameCount < 3);
     * tah oknem a stisknuté tlačítko myši: aktivace jiného okna systému by tah přerušila */
    if (g.FrameCount < 3 || g.MovingWindow != NULL || ImGui::IsAnyMouseDown())
        return;
    const ImGuiWindow *nav_root = g.NavWindow ? g.NavWindow->RootWindow : NULL;
    if (!nav_root)
        return;
    const ImGuiWindowFlags skip = ImGuiWindowFlags_Popup | ImGuiWindowFlags_Modal | ImGuiWindowFlags_ChildMenu | ImGuiWindowFlags_Tooltip
                                  | ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_NoFocusOnAppearing;
    for (ImGuiViewportP *vp : g.Viewports) {
        if (vp->PlatformWindowCreated || !(vp->Flags & ImGuiViewportFlags_NoFocusOnAppearing))
            continue;
        const ImGuiWindow *w = vp->Window;
        if (!w || w != nav_root || (w->Flags & skip))
            continue;
        vp->Flags &= ~ImGuiViewportFlags_NoFocusOnAppearing;
    }
}

/**
 * @brief Smí právě kreslené okno nástroje vykonat globální zkratky emulátoru?
 *
 * Podmínky jsou popsané u ui_window_end(): fokus okna, žádný otevřený
 * popup, žádný aktivní prvek, neběžící přepínač oken ImGui.
 *
 * @return true = vykonat (ui_window_global_shortcuts_run()).
 * @pre Uvnitř okna, před ImGui::End().
 */
static bool uw_tool_shortcuts_allowed(void)
{
    const ImGuiContext &g = *GImGui;
    if (!s_shortcuts_fn)
        return false;
    /* nabídka, roleta, modál nebo dotaz nad kterýmkoli oknem: klávesy patří jim */
    if (g.OpenPopupStack.Size > 0)
        return false;
    /* textové pole, do kterého se píše (a tažení myší): Alt+písmeno nesmí nic spustit */
    if (g.ActiveId != 0)
        return false;
    if (g.NavWindowingTarget != NULL)
        return false;
    return ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy);
}

/**
 * @brief Zahodí náhradní výchozí fokus navigace okna, který by padl na prvek nástrojové lišty.
 *
 * Prvky lišty (ui_toolbar_begin()) mají ImGuiItemFlags_NoNavDefaultFocus.
 * ImGui při výchozím fokusu okna (NavInitWindow(): otevření s fokusem, klik
 * na titulek, návrat fokusu po zavření nabídky) takový prvek přesto vezme
 * jako náhradu, když v okně jiného kandidáta nenajde (imgui.cpp
 * NavProcessItem(), "record the first ResultId so they can be used as
 * a fallback"). Tlačítko lišty by pak mělo rámeček fokusu, hned by ukázalo
 * bublinu bez myši a Enter nebo mezerník by ho stiskly (okno Plotter po
 * otevření z nabídky klávesnicí: Clear paper; zkoušky myší K1; v okně
 * Debugger totéž řešil dbg_iconbar_drop_nav_fallback(), S10 Z1). Požadavek,
 * který na konci okna ještě čeká, skutečného kandidáta nenašel: náhrada se
 * zahodí a navigace zůstane bez položky. Požadavek z pohybu (Tab, šipka)
 * se nechá: tam je náhrada cílem pohybu, který uživatel chtěl.
 *
 * @pre Uvnitř okna, na konci jeho obsahu (před ImGui::End()).
 */
static void uw_drop_nav_fallback(void)
{
    ImGuiContext &g = *GImGui;
    const ImGuiWindow *window = g.CurrentWindow;
    if (!window || !g.NavInitRequest || g.NavInitRequestFromMove || g.NavInitResult.ID == 0 || g.NavLayer != ImGuiNavLayer_Main)
        return;
    if (g.NavWindow != window)
        return;
    g.NavInitResult.ID = 0;
}

extern "C" void ui_window_end(void)
{
    uw_drop_nav_fallback();
    if (uw_tool_shortcuts_allowed())
        (void)ui_window_global_shortcuts_run();
    if (GImGui->OpenPopupStack.Size > 0) {
        s_popup_open_frame = GImGui->FrameCount;
        s_popup_open_ctx = GImGui;
    }
    s_nav_cursor_frame = GImGui->FrameCount;
    s_nav_cursor_visible = GImGui->NavCursorVisible;
    s_nav_cursor_ctx = GImGui;
    ImGui::End();
}

/**
 * @brief Končí jméno okna ImGui příponou "##<klíč>" souborového dialogu?
 *
 * ImGuiFileDialog skládá jméno okna dialogu jako "<titulek>##<klíč>"
 * (ImGuiFileDialog.cpp Display()); dotaz na přepsání má jméno jiné
 * ("...##<titulek><klíč>OverWriteDialog").
 *
 * @param name Jméno okna (NULL = ne).
 * @param key  Klíč dialogu.
 * @return true = jméno patří oknu dialogu s tímto klíčem.
 */
static bool uw_name_is_file_dialog(const char *name, const char *key)
{
    if (!name)
        return false;
    const size_t nl = strlen(name);
    const size_t kl = strlen(key);
    if (nl < kl + 2)
        return false;
    return strcmp(name + nl - kl, key) == 0 && name[nl - kl - 1] == '#' && name[nl - kl - 2] == '#';
}

/**
 * @brief Velikost, ve které se souborový dialog s daným klíčem otevře.
 *
 * Okno dialogu z dřívějšího otevření v tomto běhu (naposledy kreslené),
 * jinak velikost uložená v souboru rozvržení, jinak výchozí velikost
 * UI_FILE_DIALOG_W x UI_FILE_DIALOG_H (ImGuiCond_FirstUseEver v
 * ui_file_dialog_display() a ui_file_dialog_display_hosted()). Jeden klíč
 * může mít víc oken (liší se titulkem); bere se naposledy kreslené, mezi
 * uloženými první nalezené `(odhad: přesné jméno okna dialogu funkce nezná)`.
 * Výsledek je nejméně UI_FILE_DIALOG_MIN_W x UI_FILE_DIALOG_MIN_H, je-li
 * @p with_min true (dialog s vnucenou nejmenší velikostí).
 *
 * @param key      Klíč dialogu.
 * @param with_min true = uplatnit nejmenší velikost dialogu.
 * @return Velikost v px.
 * @pre UI vlákno, aktuální kontext ImGui.
 */
static ImVec2 uw_file_dialog_size(const char *key, bool with_min)
{
    ImGuiContext &g = *GImGui;
    ImVec2 size = ui_px2(UI_FILE_DIALOG_W, UI_FILE_DIALOG_H);
    const ImGuiWindow *best = NULL;
    for (const ImGuiWindow *w : g.Windows)
        if (uw_name_is_file_dialog(w->Name, key) && (!best || w->LastFrameActive > best->LastFrameActive))
            best = w;
    if (best && best->SizeFull.x > 0.0f && best->SizeFull.y > 0.0f) {
        size = best->SizeFull;
    } else {
        for (ImGuiWindowSettings *s = g.SettingsWindows.begin(); s != NULL; s = g.SettingsWindows.next_chunk(s))
            if (uw_name_is_file_dialog(s->GetName(), key) && s->Size.x > 0 && s->Size.y > 0) {
                size = ImVec2((float)s->Size.x, (float)s->Size.y);
                break;
            }
    }
    if (with_min) {
        const ImVec2 mn = ui_px2(UI_FILE_DIALOG_MIN_W, UI_FILE_DIALOG_MIN_H);
        size.x = ImMax(size.x, mn.x);
        size.y = ImMax(size.y, mn.y);
    }
    return size;
}

/**
 * @brief Nastaví příštímu oknu (souborovému dialogu) polohu se středem v daném bodě, celé v pracovní ploše monitoru.
 *
 * Plocha je pracovní plocha monitoru, na kterém leží viewport @p vp
 * (s okny systému, ImGuiConfigFlags_ViewportsEnable), jinak pracovní
 * plocha viewportu @p vp; bez viewportu se poloha neomezuje. Dialog větší
 * než plocha začíná v jejím levém horním rohu (titulek zůstane dosažitelný).
 *
 * @param center Střed okna, ze kterého byl dialog otevřen (px obrazovky).
 * @param size   Velikost dialogu (uw_file_dialog_size()).
 * @param vp     Viewport okna, ze kterého byl dialog otevřen; NULL = bez omezení.
 * @param cond   Podmínka ImGui (ImGuiCond_Appearing, ImGuiCond_Always).
 * @pre UI vlákno, uvnitř snímku, před Begin okna dialogu.
 */
static void uw_file_dialog_place(ImVec2 center, ImVec2 size, const ImGuiViewport *vp, ImGuiCond cond)
{
    ImVec2 p(floorf(center.x - size.x * 0.5f), floorf(center.y - size.y * 0.5f));
    if (vp) {
        ImVec2 a = vp->WorkPos;
        ImVec2 b(vp->WorkPos.x + vp->WorkSize.x, vp->WorkPos.y + vp->WorkSize.y);
        const ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
        const ImGuiViewportP *vpp = (const ImGuiViewportP *)vp;
        if ((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) && vpp->PlatformMonitor >= 0 && vpp->PlatformMonitor < pio.Monitors.Size) {
            const ImGuiPlatformMonitor &mon = pio.Monitors[vpp->PlatformMonitor];
            a = mon.WorkPos;
            b = ImVec2(mon.WorkPos.x + mon.WorkSize.x, mon.WorkPos.y + mon.WorkSize.y);
        }
        p.x = ImMax(a.x, ImMin(p.x, b.x - size.x));
        p.y = ImMax(a.y, ImMin(p.y, b.y - size.y));
    }
    ImGui::SetNextWindowPos(p, cond);
}

extern "C" bool ui_file_dialog_display(const char *key)
{
    if (!key)
        return false;
    /* bez otevřeného dialogu Display() okno nezaloží a zadaná velikost by připadla dalšímu oknu snímku */
    if (!ImGuiFileDialog::Instance()->IsOpened(key))
        return false;
    ImGui::SetNextWindowSize(ui_px2(UI_FILE_DIALOG_W, UI_FILE_DIALOG_H), ImGuiCond_FirstUseEver);
    /* při každém otevření na střed okna, které dialog kreslí (bez toho střed viewportu
     * okna, tedy i hlavního okna, a jen poprvé: po přesunu okna zůstal na staré poloze),
     * celý v pracovní ploše monitoru tohoto okna (okno u okraje obrazovky: dialog by
     * jinak zčásti ležel mimo obrazovku); mimo okno (náhradní okno ImGui) střed hlavního okna */
    const ImGuiWindow *cur = ImGui::GetCurrentWindowRead();
    const ImGuiWindow *root = (cur && cur->RootWindow) ? cur->RootWindow : cur;
    const bool in_window = root && !root->IsFallbackWindow;
    const ImVec2 center = in_window ? root->Rect().GetCenter() : ImGui::GetMainViewport()->GetCenter();
    const ImGuiViewport *vp = (in_window && root->Viewport) ? root->Viewport : ImGui::GetMainViewport();
    uw_file_dialog_place(center, uw_file_dialog_size(key, true), vp, ImGuiCond_Appearing);
    /* Display() zadá omezení velikosti samo (SetNextWindowSizeConstraints) a předchozí by přepsalo */
    return ImGuiFileDialog::Instance()->Display(key, ImGuiWindowFlags_None, ui_px2(UI_FILE_DIALOG_MIN_W, UI_FILE_DIALOG_MIN_H));
}

/** @brief Viewport okna nástroje, ze kterého byl otevřen dialog kreslený mimo okna (ui_dialog_host_capture()); 0 = žádný. */
static ImGuiID s_dlg_host_vp = 0;
/** @brief Střed okna, ze kterého byl dialog otevřen (px obrazovky); platí s s_dlg_host_vp != 0. */
static ImVec2 s_dlg_host_center = ImVec2(0.0f, 0.0f);
/** @brief Ještě tolik snímků se dialogu vnucuje poloha nad oknem hostitele (otevření; první snímek modálu je skrytý). */
static int s_dlg_host_place = 0;
/** @brief Kontext ImGui, ke kterému patří s_dlg_host_vp (testy střídají kontexty). */
static ImGuiContext *s_dlg_host_ctx = NULL;

/** @brief Počet snímků po otevření, ve kterých ui_file_dialog_display_hosted() vnucuje polohu dialogu. */
#define UW_DLG_HOST_PLACE_FRAMES 2

extern "C" void ui_dialog_host_capture(void)
{
    s_dlg_host_vp = 0;
    s_dlg_host_place = 0;
    s_dlg_host_ctx = GImGui;
    ImGuiContext *ctx = GImGui;
    if (!ctx || !ctx->WithinFrameScope)
        return;
    const ImGuiWindow *cur = ctx->CurrentWindow;
    /* kód mimo okna (akce okna odložená za jeho End(), dotaz kreslený na nejvyšší úrovni, zkratka): okno
     * s fokusem, tedy okno nebo modál, ve kterém uživatel akci právě vyvolal */
    if (!cur || cur->IsFallbackWindow)
        cur = ctx->NavWindow;
    if (!cur)
        return;
    /* nabídka, roleta nebo vnořené okno patří oknu, ze kterého vyrostly */
    const ImGuiWindow *root = cur->RootWindowPopupTree ? cur->RootWindowPopupTree : cur;
    /* modál kreslený mimo okna (rodič je náhradní okno ImGui): hostitelem je modál sám */
    if (root->IsFallbackWindow)
        root = cur->RootWindow ? cur->RootWindow : cur;
    /* mimo okna, hlavní okno emulátoru a jeho lišta nabídek (nepřemístitelná okna): dialog zůstane u hlavního okna */
    if (root->IsFallbackWindow || (root->Flags & ImGuiWindowFlags_NoMove) || !root->Viewport)
        return;
    const ImGuiViewportP *vp = root->Viewport;
    ImGuiID vp_id = vp->ID;
    /* modál s vlastním oknem systému, který se otevřením dialogu obvykle zavírá (MZF Size Warning > Save As...):
     * rodičem dialogu je rodič jeho okna systému (okno nástroje, nad kterým modál ležel) */
    if ((root->Flags & ImGuiWindowFlags_Popup) && root->ViewportOwned && vp->ParentViewportId != 0 && ImGui::FindViewportByID(vp->ParentViewportId))
        vp_id = vp->ParentViewportId;
    s_dlg_host_vp = vp_id;
    s_dlg_host_center = root->Rect().GetCenter();
    s_dlg_host_place = UW_DLG_HOST_PLACE_FRAMES;
}

extern "C" bool ui_file_dialog_display_hosted(const char *key)
{
    if (!key)
        return false;
    ImGuiContext &g = *GImGui;
    if (!ImGuiFileDialog::Instance()->IsOpened(key)) {
        /* dialog skončil (nebo se neotevřel): hostitel platí jen pro dialog, pro který byl zaznamenán */
        if (s_dlg_host_ctx == &g) {
            s_dlg_host_vp = 0;
            s_dlg_host_place = 0;
        }
        return false;
    }
    ImGui::SetNextWindowSize(ui_px2(UI_FILE_DIALOG_W, UI_FILE_DIALOG_H), ImGuiCond_FirstUseEver);
    /* rodič okna systému se zadává každý snímek (třída okna v ImGui přetrvává): okno hostitele, a když zaniklo
     * nebo dialog hostitele nemá, výchozí rodič (-1) */
    const ImGuiViewport *host_vp = (s_dlg_host_ctx == &g && s_dlg_host_vp != 0) ? ImGui::FindViewportByID(s_dlg_host_vp) : NULL;
    ImGuiWindowClass wc;
    if (host_vp)
        wc.ParentViewportId = s_dlg_host_vp;
    ImGui::SetNextWindowClass(&wc);
    if (host_vp && s_dlg_host_place > 0) {
        uw_file_dialog_place(s_dlg_host_center, uw_file_dialog_size(key, false), host_vp, ImGuiCond_Always);
        s_dlg_host_place--;
    }
    return ImGuiFileDialog::Instance()->Display(key);
}
