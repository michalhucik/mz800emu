/**
 * @file   ui_chip.cpp
 * @brief  Sdílené prvky oken stavu čipu (viz ui_chip.h).
 *
 * Prvky kreslí přímo do seznamu kreslení okna a místo si vyhrazují přes
 * ImGui::ItemSize() / ImGui::ItemAdd(). Pás registru se celý vykreslí až
 * při uzavření (do té doby se jeho části jen ukládají), aby šla plocha
 * karty nakreslit pod obsah bez dělení seznamu kreslení na vrstvy; seznam
 * registrů si vrstvy dělí vlastním ImDrawListSplitter.
 *
 * Šířky sloupců jmen (pás, seznam registrů, porovnávací tabulka, tabulka
 * "jméno hodnota") se berou z nejširšího jména minulého snímku uloženého
 * v úložišti stavu okna, stejně jako u ui_info_row().
 *
 * @par Vlákna
 * Jen UI vlákno.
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
#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"

/* ================================================================
 * Pomocné funkce
 * ================================================================ */

/** @brief Největší délka kopírovaného textu pásu registru (jméno, štítek, řádek dekódování), včetně nuly. */
#define UC_TEXT_MAX 192
/** @brief Největší délka kopírovaného krátkého popisku (označení bitů, popisek pole), včetně nuly. */
#define UC_CAPTION_MAX 32

/**
 * @brief Po dobu života objektu kreslí písmem dané logické velikosti.
 *
 * @invariant Písmo vložené konstruktorem vyjme destruktor; objekt se nekopíruje.
 */
class UcFont {
public:
    /**
     * @param mono         true = neproporcionální písmo, false = základní písmo UI (chybí-li, zůstává současné).
     * @param size_logical Velikost v logických px; 0 = současná velikost.
     */
    UcFont(bool mono, float size_logical) { ImGui::PushFont(mono ? ui_font_mono() : ui_font_text(), size_logical); }
    ~UcFont() { ImGui::PopFont(); }
    UcFont(const UcFont &) = delete;
    UcFont &operator=(const UcFont &) = delete;
};

/**
 * @brief Vykreslí text současným písmem; při přetečení ho zkrátí výpustkou.
 * @param dl    Seznam kreslení.
 * @param pos   Levý horní roh textu.
 * @param max_w Největší šířka v pixelech.
 * @param text  Text.
 * @param col   Barva (už s průhledností stylu).
 * @return true = text se nevešel a byl zkrácen.
 */
static bool uc_render_text(ImDrawList *dl, ImVec2 pos, float max_w, const char *text, ImU32 col)
{
    if (!text || !*text) return false;
    if (max_w <= 0.0f) return true;
    const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
    pos = ImVec2(floorf(pos.x), floorf(pos.y));
    if (ts.x <= max_w + 0.5f) {
        dl->AddText(pos, col, text);
        return false;
    }
    /* RenderTextEllipsis() bere barvu ze stylu a násobí ji průhledností stylu: předat barvu bez ní */
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(col));
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 1.0f);
    ImGui::RenderTextEllipsis(dl, pos, ImVec2(pos.x + max_w, pos.y + ts.y), pos.x + max_w, text, NULL, &ts);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    return true;
}

/**
 * @brief Šířka textu současným písmem zaokrouhlená nahoru.
 * @param text Text; NULL = 0.
 */
static float uc_text_w(const char *text)
{
    if (!text || !*text) return 0.0f;
    return ceilf(ImGui::CalcTextSize(text, NULL, false).x);
}

/**
 * @brief Zkopíruje text do bufferu pevné velikosti; při nedostatku místa zkrátí na hranici znaku UTF-8.
 * @param[out] dst  Cíl, vždy ukončený nulou.
 * @param      size Velikost cíle v bajtech (> 0).
 * @param      src  Zdroj; NULL = prázdný.
 */
static void uc_copy(char *dst, size_t size, const char *src)
{
    dst[0] = '\0';
    if (!src) return;
    size_t n = strlen(src);
    if (n >= size) {
        n = size - 1;
        /* nezačínat uprostřed vícebajtového znaku */
        while (n > 0 && (((unsigned char)src[n]) & 0xC0) == 0x80) n--;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/**
 * @brief Sdílená šířka sloupce jmen: nejširší jméno minulého snímku, v tomto snímku nejméně dosud nejširší.
 *
 * @param window Okno, v jehož úložišti stavu se šířky drží.
 * @param key    Řetězec klíče (pod současným zásobníkem ID okna).
 * @param w      Šířka jména kresleného teď.
 * @return Šířka sloupce v pixelech.
 */
static float uc_shared_width(ImGuiWindow *window, const char *key, float w)
{
    ImGuiContext &g = *GImGui;
    ImGuiStorage *st = window->DC.StateStorage;
    char buf[64];
    snprintf(buf, sizeof(buf), "%s_frame", key);
    const ImGuiID key_frame = window->GetID(buf);
    snprintf(buf, sizeof(buf), "%s_last", key);
    const ImGuiID key_last = window->GetID(buf);
    snprintf(buf, sizeof(buf), "%s_cur", key);
    const ImGuiID key_cur = window->GetID(buf);
    if (st->GetInt(key_frame, -1) != g.FrameCount) {
        st->SetFloat(key_last, st->GetFloat(key_cur, 0.0f));
        st->SetFloat(key_cur, 0.0f);
        st->SetInt(key_frame, g.FrameCount);
    }
    float cur = st->GetFloat(key_cur, 0.0f);
    if (w > cur) {
        cur = w;
        st->SetFloat(key_cur, cur);
    }
    const float last = st->GetFloat(key_last, 0.0f);
    return (last > cur) ? last : cur;
}

/**
 * @brief Barva hodnoty podle stavu (ui_strip_text()).
 * @param tone Stav.
 * @return Token barvy textu.
 */
static ImU32 uc_tone_col(en_UI_STATUS tone)
{
    switch (tone) {
    case UI_STATUS_IDLE: return UI_COL_TEXT_SECONDARY;
    case UI_STATUS_OK: return UI_COL_GREEN_TEXT;
    case UI_STATUS_WARN: return UI_COL_AMBER;
    case UI_STATUS_ERROR: return UI_COL_RED_TEXT;
    case UI_STATUS_REC:
    default: return UI_COL_TEXT;
    }
}

/* ================================================================
 * Zvýraznění změny
 * ================================================================ */

/** @brief [test] Vnucený čas zvýraznění změny; záporný = čas ImGui. */
static double s_change_test_time = -1.0;

/**
 * @brief Současný čas pro zvýraznění změny.
 * @return Vnucený čas, je-li nastaven; jinak ImGui::GetTime(). Vždy kladný (0 je vyhrazená pro "nikdy").
 */
static double uc_now(void)
{
    double t = (s_change_test_time >= 0.0) ? s_change_test_time : ImGui::GetTime();
    if (t <= 0.0) t = 1e-9;
    return t;
}

/**
 * @brief Je paměť změny právě zvýrazněná?
 * @param c Paměť změny; NULL = ne.
 */
static bool uc_change_active(const st_UI_CHANGE *c)
{
    if (!c || !c->seen || c->lit_at <= 0.0) return false;
    const double dt = uc_now() - c->lit_at;
    return dt >= 0.0 && dt < UI_CHANGE_HOLD_S;
}

/**
 * @brief Číslo současného snímku ImGui pro poznání mezery v pozorování paměti změny.
 * @return ImGui::GetFrameCount(); 0 bez kontextu ImGui (pak se mezera nepozná).
 */
static int uc_frame_now(void)
{
    return ImGui::GetCurrentContext() ? ImGui::GetFrameCount() : 0;
}

bool ui_change_update(st_UI_CHANGE *c, uint64_t value)
{
    if (!c) return false;
    const int frame = uc_frame_now();
    /* paměť se minulý snímek nevolala (skrytá záložka): co se mezitím dělo, není známo */
    const bool unseen = c->seen && c->seen_frame != frame && c->seen_frame != frame - 1;
    c->seen_frame = frame;
    if (!c->seen || unseen) {
        /* začátek pozorování: neznámá minulost se bere jako neklid, klid se počítá od teď */
        c->seen = true;
        c->last = value;
        c->prev = value;
        c->quiet_from = uc_now();
        c->lit_at = 0.0;
        return false;
    }
    if (value != c->last) {
        const double now = uc_now();
        /* zvýraznění zakládá jen změna po klidu: hodnota měněná každý snímek by jinak svítila trvale */
        if (now - c->quiet_from >= UI_CHANGE_QUIET_S) c->lit_at = now;
        c->prev = c->last;
        c->last = value;
        c->quiet_from = now;
    }
    return uc_change_active(c);
}

uint64_t ui_change_mask(const st_UI_CHANGE *c, uint64_t value, uint64_t prev)
{
    return uc_change_active(c) ? (value ^ prev) : 0;
}

bool ui_change_frame_gap(int *last_frame)
{
    const int now = ImGui::GetFrameCount();
    const bool gap = (*last_frame != now - 1) && (*last_frame != now);
    *last_frame = now;
    return gap;
}

void ui_change_test_set_time(double time_s)
{
    s_change_test_time = time_s;
}

/* ================================================================
 * Buňky bitů
 * ================================================================ */

/** @brief [test] Obdélníky buněk naposledy kreslené řady, index = číslo bitu. */
static ImVec4 s_test_cells[8];
/** @brief [test] Obdélník naposledy kreslené hex hodnoty pásu nebo řádku seznamu. */
static ImVec4 s_test_hex(0.0f, 0.0f, 0.0f, 0.0f);

/**
 * @brief Nakreslí jednu buňku s textem uprostřed.
 * @param dl      Seznam kreslení.
 * @param min     Levý horní roh buňky.
 * @param side    Strana buňky v pixelech.
 * @param text    Text buňky (současné písmo).
 * @param on      true = buňka s výplní a hlavní barvou textu.
 * @param changed true = text a okraj jantarově.
 * @param dim     true = bez výplně, text barvou zakázaného prvku.
 */
static void uc_cell_draw(ImDrawList *dl, ImVec2 min, float side, const char *text, bool on, bool changed, bool dim)
{
    const ImVec2 max(min.x + side, min.y + side);
    const float r = ui_px(UI_BIT_CELL_RADIUS);
    const float bw = ui_border_px();
    ImU32 text_col = on ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY;
    ImU32 border_col = on ? UI_COL_BORDER_STRONG : UI_COL_BORDER;
    if (dim) {
        text_col = UI_COL_TEXT_DISABLED;
        border_col = UI_COL_BORDER;
    }
    else if (on) {
        dl->AddRectFilled(min, max, ui_col(UI_COL_SELECTED), r);
    }
    if (changed) {
        text_col = UI_COL_AMBER;
        border_col = UI_COL_AMBER;
    }
    dl->AddRect(ImVec2(min.x + bw * 0.5f, min.y + bw * 0.5f), ImVec2(max.x - bw * 0.5f, max.y - bw * 0.5f), ui_col(border_col), r, 0, bw);
    const ImVec2 ts = ImGui::CalcTextSize(text, NULL, false);
    dl->AddText(ImVec2(floorf(min.x + (side - ts.x) * 0.5f), floorf(min.y + (side - ts.y) * 0.5f)), ui_col(text_col), text);
}

/**
 * @brief Rozteč buněk bitů: strana buňky s mezerou, rozšířená podle nejširšího popisku nad buňkami.
 * @param bits     Počet bitů.
 * @param captions Popisky nad buňkami (@p bits položek); NULL = bez popisků.
 * @return Rozteč v pixelech (celé číslo).
 * @pre Uvnitř snímku ImGui.
 */
static float uc_cells_pitch(int bits, const char *const *captions)
{
    float pitch = floorf(ui_px(UI_BIT_CELL)) + floorf(ui_px(UI_BIT_CELL_GAP));
    if (captions) {
        UcFont f(false, UI_BIT_CAPTION_FONT);
        for (int i = 0; i < bits; i++) {
            const float w = uc_text_w(captions[i]) + floorf(ui_px(UI_BIT_CAPTION_SPACING));
            if (w > pitch) pitch = w;
        }
    }
    return pitch;
}

/**
 * @brief Výška pruhu popisků nad buňkami včetně mezery pod ním.
 * @return Výška v pixelech.
 */
static float uc_caption_strip_h(void)
{
    return ceilf(ui_px(UI_BIT_CAPTION_FONT)) + floorf(ui_px(UI_BIT_CAPTION_GAP));
}

/**
 * @brief Nakreslí řadu buněk bitů (nejvyšší bit vlevo) s volitelnými popisky nad nimi.
 *
 * @param dl           Seznam kreslení.
 * @param pos          Levý horní roh řady buněk (popisky se kreslí nad ním).
 * @param value        Hodnota.
 * @param bits         Počet bitů, 1 až 8.
 * @param pitch        Rozteč buněk (uc_cells_pitch()).
 * @param captions     Popisky nad buňkami; NULL = žádné.
 * @param numbers      true = nad buňkami čísla bitů (jen bez @p captions).
 * @param changed_mask Maska jantarových bitů.
 * @param dim_mask     Maska zašedlých bitů.
 * @post s_test_cells nese obdélníky buněk.
 */
static void uc_cells_draw(ImDrawList *dl, ImVec2 pos, unsigned value, int bits, float pitch, const char *const *captions, bool numbers,
                          uint64_t changed_mask, unsigned dim_mask)
{
    const float side = floorf(ui_px(UI_BIT_CELL));
    for (int i = 0; i < 8; i++) s_test_cells[i] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    const float x0 = floorf(pos.x), y0 = floorf(pos.y);
    /* buňka je vystředěná ve své rozteči, je-li rozteč rozšířená popisky */
    const float inset = floorf((pitch - floorf(ui_px(UI_BIT_CELL_GAP)) - side) * 0.5f);
    for (int i = 0; i < bits; i++) {
        const int bit = bits - 1 - i;
        const ImVec2 min(x0 + (float)i * pitch + inset, y0);
        const bool on = ((value >> bit) & 1u) != 0;
        {
            UcFont f(true, UI_CHIP_FONT);
            uc_cell_draw(dl, min, side, on ? "1" : "0", on, ((changed_mask >> bit) & 1u) != 0, ((dim_mask >> bit) & 1u) != 0);
        }
        s_test_cells[bit] = ImVec4(min.x, min.y, min.x + side, min.y + side);
        if (captions || numbers) {
            UcFont f(false, UI_BIT_CAPTION_FONT);
            char num[12];
            const char *cap = captions ? captions[i] : num;
            if (!captions) snprintf(num, sizeof(num), "%d", bit);
            if (cap && *cap) {
                const ImVec2 ts = ImGui::CalcTextSize(cap, NULL, false);
                dl->AddText(ImVec2(floorf(min.x + (side - ts.x) * 0.5f), floorf(y0 - uc_caption_strip_h())), ui_col(UI_COL_TEXT_SECONDARY), cap);
            }
        }
    }
}

/**
 * @brief Šířka řady buněk bitů.
 * @param bits  Počet bitů.
 * @param pitch Rozteč buněk.
 * @return Šířka v pixelech (bez mezery za poslední buňkou).
 */
static float uc_cells_width(int bits, float pitch)
{
    return (float)bits * pitch - floorf(ui_px(UI_BIT_CELL_GAP));
}

void ui_bit_cells(unsigned value, int bits, const char *const *captions, uint64_t changed_mask)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (bits < 1) bits = 1;
    if (bits > 8) bits = 8;
    const float side = floorf(ui_px(UI_BIT_CELL));
    const float pitch = uc_cells_pitch(bits, captions);
    const float cap_h = captions ? uc_caption_strip_h() : 0.0f;
    const float line_h = ImGui::GetFontSize();
    const ImVec2 pos = window->DC.CursorPos;
    /* buňky svisle vystředěné na řádek textu; popisky nad nimi řádek zvyšují */
    const float cells_y = floorf(pos.y + cap_h + (captions ? 0.0f : (line_h - side) * 0.5f));
    const float w = uc_cells_width(bits, pitch);
    const ImRect bb(ImVec2(pos.x, captions ? pos.y : cells_y), ImVec2(pos.x + w, cells_y + side));
    ImGui::ItemSize(ImVec2(w, captions ? cap_h + side : line_h));
    if (!ImGui::ItemAdd(bb, 0)) return;
    uc_cells_draw(window->DrawList, ImVec2(pos.x, cells_y), value, bits, pitch, captions, false, changed_mask, 0);
}

void ui_mask_cells(unsigned mask, int count, const char *const *labels, uint64_t changed_mask)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !labels) return;
    if (count < 1) count = 1;
    if (count > 8) count = 8;
    const float side = floorf(ui_px(UI_MASK_CELL));
    const float gap = floorf(ui_px(UI_BIT_CELL_GAP));
    const float line_h = ImGui::GetFontSize();
    const ImVec2 pos = window->DC.CursorPos;
    const float y = floorf(pos.y + (line_h - side) * 0.5f);
    const float w = (float)count * (side + gap) - gap;
    const ImRect bb(ImVec2(pos.x, y), ImVec2(pos.x + w, y + side));
    ImGui::ItemSize(ImVec2(w, line_h));
    if (!ImGui::ItemAdd(bb, 0)) return;
    UcFont f(true, UI_BIT_CAPTION_FONT);
    for (int i = 0; i < count; i++) {
        const bool on = ((mask >> i) & 1u) != 0;
        uc_cell_draw(window->DrawList, ImVec2(floorf(pos.x) + (float)i * (side + gap), y), side, labels[i] ? labels[i] : "", on,
                     ((changed_mask >> i) & 1u) != 0, false);
    }
}

/* ================================================================
 * Příznak a hex hodnota
 * ================================================================ */

/**
 * @brief Nakreslí kontrolku příznaku.
 * @param dl  Seznam kreslení.
 * @param min Levý horní roh čtverce kontrolky.
 * @param d   Průměr v pixelech.
 * @param on  true = plný zelený kruh, false = dutý kroužek vedlejší barvou.
 */
static void uc_flag_led(ImDrawList *dl, ImVec2 min, float d, bool on)
{
    const ImVec2 c(min.x + d * 0.5f, min.y + d * 0.5f);
    if (on) {
        dl->AddCircleFilled(c, d * 0.5f, ui_col(UI_COL_GREEN));
    }
    else {
        float t = floorf(ui_px(1.0f));
        if (t < 1.0f) t = 1.0f;
        dl->AddCircle(c, d * 0.5f - t * 0.5f, ui_col(UI_COL_TEXT_SECONDARY), 0, t);
    }
}

/**
 * @brief Šířka příznaku (kontrolka, mezera, číslice) současným neproporcionálním písmem.
 * @return Šířka v pixelech.
 * @pre Platí neproporcionální písmo, kterým se číslice nakreslí.
 */
static float uc_flag_width(void)
{
    return floorf(ui_px(UI_FLAG_LED)) + floorf(ui_px(6.0f)) + uc_text_w("0");
}

/**
 * @brief Nakreslí příznak na danou pozici (kontrolka svisle vystředěná na řádek písma).
 * @param dl      Seznam kreslení.
 * @param pos     Levý horní roh řádku textu.
 * @param on      Stav.
 * @param changed true = číslice jantarově.
 * @pre Platí neproporcionální písmo číslice.
 */
static void uc_flag_draw(ImDrawList *dl, ImVec2 pos, bool on, bool changed)
{
    const float d = floorf(ui_px(UI_FLAG_LED));
    const float fs = ImGui::GetFontSize();
    uc_flag_led(dl, ImVec2(floorf(pos.x), floorf(pos.y + (fs - d) * 0.5f)), d, on);
    const ImU32 col = changed ? UI_COL_AMBER : (on ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY);
    dl->AddText(ImVec2(floorf(pos.x) + d + floorf(ui_px(6.0f)), floorf(pos.y)), ui_col(col), on ? "1" : "0");
}

void ui_flag(bool on)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    UiMonoFontScope mono;
    const float fs = ImGui::GetFontSize();
    const ImVec2 pos = window->DC.CursorPos;
    const float w = uc_flag_width();
    const ImRect bb(pos, ImVec2(pos.x + w, pos.y + ceilf(fs)));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, 0)) return;
    uc_flag_draw(window->DrawList, pos, on, false);
}

/**
 * @brief Složí číslice hex hodnoty.
 * @param[out] buf    Výstup (aspoň 9 bajtů).
 * @param      size   Velikost výstupu.
 * @param      value  Hodnota.
 * @param      digits Počet číslic, ořízne se na 1 až 8.
 */
static void uc_hex_digits(char *buf, size_t size, unsigned value, int digits)
{
    if (digits < 1) digits = 1;
    if (digits > 8) digits = 8;
    snprintf(buf, size, "%0*X", digits, value);
}

/**
 * @brief Nakreslí hex hodnotu s předponou "0x" vedlejší barvou.
 * @param dl      Seznam kreslení.
 * @param pos     Levý horní roh textu.
 * @param value   Hodnota.
 * @param digits  Počet číslic.
 * @param changed true = číslice jantarově.
 * @param dimmed  true = číslice vedlejší barvou.
 * @return Šířka vykresleného textu v pixelech.
 * @pre Platí neproporcionální písmo, kterým se má kreslit.
 */
static float uc_hex_draw(ImDrawList *dl, ImVec2 pos, unsigned value, int digits, bool changed, bool dimmed)
{
    char buf[12];
    uc_hex_digits(buf, sizeof(buf), value, digits);
    const float pw = uc_text_w("0x");
    pos = ImVec2(floorf(pos.x), floorf(pos.y));
    dl->AddText(pos, ui_col(UI_COL_TEXT_SECONDARY), "0x");
    const ImU32 col = changed ? UI_COL_AMBER : (dimmed ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT);
    dl->AddText(ImVec2(pos.x + pw, pos.y), ui_col(col), buf);
    return pw + uc_text_w(buf);
}

/**
 * @brief Šířka hex hodnoty s předponou současným písmem.
 * @param digits Počet číslic.
 * @return Šířka v pixelech.
 */
static float uc_hex_width(int digits)
{
    char buf[12];
    uc_hex_digits(buf, sizeof(buf), 0u, digits);
    return uc_text_w("0x") + uc_text_w(buf);
}

void ui_hex_text(unsigned value, int digits, bool changed)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    UiMonoFontScope mono;
    const float fs = ImGui::GetFontSize();
    const ImVec2 pos = window->DC.CursorPos;
    const float w = uc_hex_width(digits);
    const ImRect bb(pos, ImVec2(pos.x + w, pos.y + ceilf(fs)));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, 0)) return;
    uc_hex_draw(window->DrawList, pos, value, digits, changed, false);
}

/* ================================================================
 * Pás registru
 * ================================================================ */

/**
 * @brief Jeden uložený řádek dekódování pásu registru.
 */
struct st_UC_BAND_LINE {
    char tag[UC_CAPTION_MAX]; /**< označení bitů; prázdné = bez označení */
    char text[UC_TEXT_MAX];   /**< text řádku */
    bool dimmed;              /**< text vedlejší barvou */
    int column;               /**< index sloupce dekódování od 0 */
};

/**
 * @brief Obsah právě skládaného pásu registru (mezi ui_reg_band_begin() a ui_reg_band_end()).
 *
 * Invarianty: `line_count <= UI_BAND_DECODE_MAX`, `field_count <= UI_BAND_FIELDS_MAX`,
 * `1 <= bits <= 8`, je-li `has_value`.
 */
struct st_UC_BAND {
    bool active;                                        /**< pás je otevřený */
    char name[UC_TEXT_MAX];                             /**< jméno registru */
    char tag[UC_TEXT_MAX];                              /**< štítek pod jménem */
    bool has_value;                                     /**< byla zadána hodnota */
    unsigned value;                                     /**< hodnota registru */
    int bits;                                           /**< počet bitů */
    bool hex_changed;                                   /**< hex hodnota jantarově */
    uint64_t changed_mask;                              /**< jantarové bity */
    unsigned dim_mask;                                  /**< zašedlé bity */
    bool has_captions;                                  /**< nad buňkami vlastní popisky místo čísel bitů */
    char captions[8][UC_CAPTION_MAX];                   /**< popisky nad buňkami, první patří nejvyššímu bitu */
    int field_count;                                    /**< počet polí bitů */
    st_UI_BITFIELD fields[UI_BAND_FIELDS_MAX];          /**< pole bitů (caption ukazuje do field_caps) */
    char field_caps[UI_BAND_FIELDS_MAX][UC_CAPTION_MAX]; /**< popisky polí */
    int line_count;                                     /**< počet řádků dekódování */
    st_UC_BAND_LINE lines[UI_BAND_DECODE_MAX];          /**< řádky dekódování */
    int column;                                         /**< sloupec, do kterého jdou další řádky */
    char note[UC_TEXT_MAX];                             /**< poznámka pod dekódováním */
};

/** @brief Právě skládaný pás registru. */
static st_UC_BAND s_band;

void ui_reg_band_begin(const char *name, const char *tag)
{
    IM_ASSERT(!s_band.active && "ui_reg_band_begin: bands do not nest");
    memset(&s_band, 0, sizeof(s_band));
    s_band.active = true;
    uc_copy(s_band.name, sizeof(s_band.name), name);
    uc_copy(s_band.tag, sizeof(s_band.tag), tag);
}

void ui_reg_band_value(unsigned value, int bits, st_UI_CHANGE *chg)
{
    ui_reg_band_value_ex(value, bits, chg, NULL, 0);
}

void ui_reg_band_value_ex(unsigned value, int bits, st_UI_CHANGE *chg, const char *const *captions, unsigned dim_mask)
{
    if (!s_band.active) return;
    if (bits < 1) bits = 1;
    if (bits > 8) bits = 8;
    s_band.has_value = true;
    s_band.value = value;
    s_band.bits = bits;
    s_band.dim_mask = dim_mask;
    s_band.hex_changed = ui_change_update(chg, value);
    s_band.changed_mask = chg ? ui_change_mask(chg, chg->last, chg->prev) : 0;
    s_band.has_captions = captions != NULL;
    for (int i = 0; captions && i < bits; i++) uc_copy(s_band.captions[i], sizeof(s_band.captions[i]), captions[i]);
}

void ui_reg_band_fields(const st_UI_BITFIELD *fields, int count)
{
    if (!s_band.active || !fields) return;
    if (count > UI_BAND_FIELDS_MAX) count = UI_BAND_FIELDS_MAX;
    s_band.field_count = (count > 0) ? count : 0;
    for (int i = 0; i < s_band.field_count; i++) {
        s_band.fields[i] = fields[i];
        uc_copy(s_band.field_caps[i], sizeof(s_band.field_caps[i]), fields[i].caption);
        s_band.fields[i].caption = s_band.field_caps[i];
    }
}

void ui_reg_band_decode(const char *tag, const char *text, bool dimmed)
{
    if (!s_band.active || s_band.line_count >= UI_BAND_DECODE_MAX) return;
    st_UC_BAND_LINE &l = s_band.lines[s_band.line_count++];
    uc_copy(l.tag, sizeof(l.tag), tag);
    uc_copy(l.text, sizeof(l.text), text);
    l.dimmed = dimmed;
    l.column = s_band.column;
}

void ui_reg_band_decode_column(void)
{
    if (!s_band.active) return;
    s_band.column++;
}

void ui_reg_band_note(const char *text)
{
    if (!s_band.active) return;
    uc_copy(s_band.note, sizeof(s_band.note), text);
}

/** @brief Výška svorky pole bitů s popiskem pod buňkami, v logických px. */
#define UC_FIELD_STRIP_H 18.0f
/** @brief Šířka, na kterou se láme štítek pod jménem registru (je-li jméno užší), v logických px. */
#define UC_BAND_TAG_WRAP 104.0f
/** @brief Největší počet sloupců dekódování pásu. */
#define UC_BAND_COLUMNS_MAX 4

void ui_reg_band_end(void)
{
    if (!s_band.active) return;
    s_band.active = false;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const st_UC_BAND &b = s_band;
    ImDrawList *dl = window->DrawList;

    const float pad_x = floorf(ui_px(UI_BAND_PAD_X));
    const float pad_y = floorf(ui_px(UI_BAND_PAD_Y));
    const float gap = floorf(ui_px(UI_BAND_GAP));
    const float side = floorf(ui_px(UI_BIT_CELL));
    const ImVec2 pos(floorf(window->DC.CursorPos.x), floorf(window->DC.CursorPos.y));
    const float right = pos.x + floorf(ImGui::GetContentRegionAvail().x);

    /* sloupec jmen: společný pro pásy okna */
    float name_w = 0.0f, name_h = 0.0f, tag_h = 0.0f;
    {
        ImGui::PushFont(ui_font_bold(), UI_CHIP_FONT);
        name_w = uc_text_w(b.name);
        name_h = ceilf(ImGui::GetFontSize());
        ImGui::PopFont();
    }
    /* dlouhý štítek se láme na šířku jména (nejméně UC_BAND_TAG_WRAP), aby sloupec jmen nerozšiřoval */
    float tag_wrap = 0.0f;
    if (b.tag[0]) {
        UcFont f(false, UI_BIT_CAPTION_FONT + 1.0f);
        tag_wrap = floorf(ui_px(UC_BAND_TAG_WRAP));
        if (name_w > tag_wrap) tag_wrap = name_w;
        const ImVec2 ts = ImGui::CalcTextSize(b.tag, NULL, false, tag_wrap);
        if (ceilf(ts.x) > name_w) name_w = ceilf(ts.x);
        tag_h = ceilf(ts.y) + floorf(ui_px(2.0f));
    }
    const float name_col = uc_shared_width(window, "##ui_band_name", name_w);

    /* levá část: jméno, hex, buňky */
    const char *caps[8];
    for (int i = 0; i < 8; i++) caps[i] = b.captions[i];
    const float pitch = b.has_value ? uc_cells_pitch(b.bits, b.has_captions ? caps : NULL) : 0.0f;
    const float cap_h = uc_caption_strip_h();
    const float field_h = (b.field_count > 0) ? floorf(ui_px(UC_FIELD_STRIP_H)) : 0.0f;
    const float left_h = pad_y + cap_h + side + field_h + pad_y;
    const int hex_digits = (b.bits + 3) / 4;
    float hex_w = 0.0f, hex_h = 0.0f;
    if (b.has_value) {
        UcFont f(true, UI_BAND_HEX_FONT);
        hex_w = uc_hex_width(hex_digits);
        hex_h = ImGui::GetFontSize();
    }
    const float hex_x = pos.x + pad_x + name_col + gap;
    const float cells_x = hex_x + hex_w + gap;
    const float cells_w = b.has_value ? uc_cells_width(b.bits, pitch) : 0.0f;
    float decode_x = b.has_value ? cells_x + cells_w + gap + floorf(ui_px(4.0f)) : pos.x + pad_x + name_col + gap;

    /* pravá část: sloupce dekódování */
    const float row_h = floorf(ui_px(UI_BAND_DECODE_ROW_H));
    int col_rows[UC_BAND_COLUMNS_MAX] = {0, 0, 0, 0};
    float col_tag_w[UC_BAND_COLUMNS_MAX] = {0.0f, 0.0f, 0.0f, 0.0f};
    float col_text_w[UC_BAND_COLUMNS_MAX] = {0.0f, 0.0f, 0.0f, 0.0f};
    int columns = 0, max_rows = 0;
    for (int i = 0; i < b.line_count; i++) {
        int c = b.lines[i].column;
        if (c >= UC_BAND_COLUMNS_MAX) c = UC_BAND_COLUMNS_MAX - 1;
        if (c + 1 > columns) columns = c + 1;
        col_rows[c]++;
        if (col_rows[c] > max_rows) max_rows = col_rows[c];
        if (b.lines[i].tag[0]) {
            UcFont f(true, UI_FONT_SMALL);
            const float w = uc_text_w(b.lines[i].tag);
            if (w > col_tag_w[c]) col_tag_w[c] = w;
        }
        {
            UcFont f(false, UI_FONT_SMALL);
            const float w = uc_text_w(b.lines[i].text);
            if (w > col_text_w[c]) col_text_w[c] = w;
        }
    }
    const float note_h = b.note[0] ? row_h + floorf(ui_px(2.0f)) : 0.0f;
    const float decode_h = pad_y + (float)max_rows * row_h + note_h + pad_y;
    float h = (left_h > decode_h) ? left_h : decode_h;
    const float min_h = floorf(ui_px(UI_STATUS_STRIP_H));
    if (h < min_h) h = min_h;

    const ImRect bb(pos, ImVec2(right, pos.y + h));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, 0)) {
        ui_gap(UI_ROW_GAP);
        return;
    }
    const float rounding = ui_px(UI_RADIUS_CARD);
    dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_CARD), rounding);
    dl->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER), rounding, 0, ui_border_px());

    /* buňky leží svisle tak, aby levá část byla v pásu vystředěná */
    const float left_top = floorf(pos.y + (h - left_h) * 0.5f);
    const float cells_y = left_top + pad_y + cap_h;
    if (b.has_value) {
        {
            UcFont f(true, UI_BAND_HEX_FONT);
            const float hy = floorf(cells_y + (side - hex_h) * 0.5f);
            uc_hex_draw(dl, ImVec2(hex_x, hy), b.value, hex_digits, b.hex_changed, false);
            s_test_hex = ImVec4(hex_x, hy, hex_x + hex_w, hy + hex_h);
        }
        uc_cells_draw(dl, ImVec2(cells_x, cells_y), b.value, b.bits, pitch, b.has_captions ? caps : NULL, !b.has_captions, b.changed_mask, b.dim_mask);
        /* svorky polí bitů s popisky */
        if (b.field_count > 0) {
            UcFont f(false, UI_BIT_CAPTION_FONT);
            const float bw = ui_border_px();
            const float by = cells_y + side + floorf(ui_px(4.0f));
            const float tick = floorf(ui_px(3.0f));
            const ImU32 line_col = ui_col(UI_COL_BORDER_STRONG);
            for (int i = 0; i < b.field_count; i++) {
                int hi = b.fields[i].hi, lo = b.fields[i].lo;
                if (hi > b.bits - 1) hi = b.bits - 1;
                if (lo < 0) lo = 0;
                if (hi < lo) continue;
                const float fx0 = s_test_cells[hi].x + floorf(ui_px(1.0f));
                const float fx1 = s_test_cells[lo].z - floorf(ui_px(1.0f));
                dl->AddRectFilled(ImVec2(fx0, by), ImVec2(fx1, by + bw), line_col);
                dl->AddRectFilled(ImVec2(fx0, by - tick), ImVec2(fx0 + bw, by + bw), line_col);
                dl->AddRectFilled(ImVec2(fx1 - bw, by - tick), ImVec2(fx1, by + bw), line_col);
                const char *cap = b.fields[i].caption;
                if (cap && *cap) {
                    const float cw = uc_text_w(cap);
                    dl->AddText(ImVec2(floorf((fx0 + fx1 - cw) * 0.5f), floorf(by + bw + ui_px(2.0f))), ui_col(UI_COL_TEXT_SECONDARY), cap);
                }
            }
        }
    }

    /* dekódování: sloupce vedle sebe, poslední se zkracuje k pravému okraji */
    const float decode_top = floorf(pos.y + (h - (decode_h - 2.0f * pad_y)) * 0.5f);
    const float tag_gap = floorf(ui_px(8.0f));
    float col_x[UC_BAND_COLUMNS_MAX];
    {
        float x = decode_x;
        for (int c = 0; c < columns; c++) {
            col_x[c] = x;
            x += col_tag_w[c] + (col_tag_w[c] > 0.0f ? tag_gap : 0.0f) + col_text_w[c] + gap;
        }
    }
    int row_in_col[UC_BAND_COLUMNS_MAX] = {0, 0, 0, 0};
    const float text_right = right - pad_x;
    for (int i = 0; i < b.line_count; i++) {
        int c = b.lines[i].column;
        if (c >= UC_BAND_COLUMNS_MAX) c = UC_BAND_COLUMNS_MAX - 1;
        const float y = decode_top + (float)row_in_col[c] * row_h;
        row_in_col[c]++;
        const float fs_off = floorf((row_h - ui_px(UI_FONT_SMALL)) * 0.5f);
        if (b.lines[i].tag[0]) {
            UcFont f(true, UI_FONT_SMALL);
            dl->AddText(ImVec2(floorf(col_x[c]), floorf(y + fs_off)), ui_col(UI_COL_TEXT_SECONDARY), b.lines[i].tag);
        }
        const float tx = col_x[c] + col_tag_w[c] + (col_tag_w[c] > 0.0f ? tag_gap : 0.0f);
        const float limit = (c + 1 < columns) ? col_x[c + 1] - floorf(ui_px(8.0f)) : text_right;
        UcFont f(false, UI_FONT_SMALL);
        const bool elided = uc_render_text(dl, ImVec2(tx, y + fs_off), limit - tx, b.lines[i].text, ui_col(b.lines[i].dimmed ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT));
        if (elided) {
            ImGui::ItemAdd(ImRect(ImVec2(tx, y), ImVec2(limit, y + row_h)), 0);
            UiTextFontScope tf;
            ImGui::PushFont(NULL, UI_FONT_BASE);
            ui_tooltip(b.lines[i].text);
            ImGui::PopFont();
        }
    }
    if (b.note[0]) {
        UcFont f(false, UI_FONT_SMALL);
        const float y = decode_top + (float)max_rows * row_h + floorf(ui_px(2.0f));
        const float fs_off = floorf((row_h - ui_px(UI_FONT_SMALL)) * 0.5f);
        const bool elided = uc_render_text(dl, ImVec2(decode_x, y + fs_off), text_right - decode_x, b.note, ui_col(UI_COL_TEXT_SECONDARY));
        if (elided) {
            ImGui::ItemAdd(ImRect(ImVec2(decode_x, y), ImVec2(text_right, y + row_h)), 0);
            ImGui::PushFont(NULL, UI_FONT_BASE);
            ui_tooltip(b.note);
            ImGui::PopFont();
        }
    }

    /* jméno a štítek, svisle vystředěné na buňky; položka jména je poslední (bublina volajícího) */
    {
        const float block_h = name_h + tag_h;
        const float ny = floorf(cells_y + (side - block_h) * 0.5f);
        const float nx = pos.x + pad_x;
        ImGui::PushFont(ui_font_bold(), UI_CHIP_FONT);
        dl->AddText(ImVec2(nx, ny), ui_col(UI_COL_TEXT), b.name);
        ImGui::PopFont();
        if (b.tag[0]) {
            UcFont f(false, UI_BIT_CAPTION_FONT + 1.0f);
            dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(nx, ny + name_h + floorf(ui_px(2.0f))), ui_col(UI_COL_TEXT_SECONDARY), b.tag,
                        NULL, tag_wrap);
        }
        ImGui::ItemAdd(ImRect(ImVec2(nx, ny), ImVec2(nx + name_col, ny + block_h)), 0);
    }
    /* mezera pod pásem; poslední položkou zůstává jméno */
    window->DC.CursorPos.y += floorf(ui_px(UI_ROW_GAP)) - ImGui::GetStyle().ItemSpacing.y;
    if (window->DC.CursorPos.y < bb.Max.y) window->DC.CursorPos.y = bb.Max.y;
}

/* ================================================================
 * Seznam registrů
 * ================================================================ */

/**
 * @brief Stav otevřeného seznamu registrů.
 *
 * Invarianty: `x0 < right`; `row` je počet dosud kreslených řádků.
 */
struct st_UC_REG_LIST {
    bool active;                /**< seznam je otevřený */
    float x0;                   /**< levá hrana karty */
    float right;                /**< pravá hrana karty */
    float y0;                   /**< horní hrana karty */
    int row;                    /**< počet dosud kreslených řádků */
    ImDrawListSplitter splitter; /**< vrstvy: 0 plocha karty, 1 obsah */
};

/** @brief Stav seznamu registrů. */
static st_UC_REG_LIST s_reg_list;

bool ui_reg_list_begin(const char *id)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    IM_ASSERT(!s_reg_list.active && "ui_reg_list_begin: register lists do not nest");
    if (window->SkipItems) return false;
    s_reg_list.active = true;
    s_reg_list.x0 = floorf(window->DC.CursorPos.x);
    s_reg_list.right = s_reg_list.x0 + floorf(ImGui::GetContentRegionAvail().x);
    s_reg_list.y0 = floorf(window->DC.CursorPos.y);
    s_reg_list.row = 0;
    ImGui::PushID(id ? id : "ui_reg_list");
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    s_reg_list.splitter.Split(window->DrawList, 2);
    s_reg_list.splitter.SetCurrentChannel(window->DrawList, 1);
    return true;
}

void ui_reg_list_row(const char *name, unsigned value, int bits, const char *note, st_UI_CHANGE *chg)
{
    if (!s_reg_list.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!name) name = "";
    if (bits < 1) bits = 1;
    if (bits > 8) bits = 8;
    st_UC_REG_LIST &t = s_reg_list;
    ImDrawList *dl = window->DrawList;

    const bool changed = ui_change_update(chg, value);
    const uint64_t mask = chg ? ui_change_mask(chg, chg->last, chg->prev) : 0;
    const bool disabled = (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;

    const float pad_x = floorf(ui_px(UI_BAND_PAD_X));
    const float gap = floorf(ui_px(UI_BAND_GAP));
    const float side = floorf(ui_px(UI_BIT_CELL));
    const bool first = t.row == 0;
    const float head_h = first ? uc_caption_strip_h() + floorf(ui_px(4.0f)) : 0.0f;
    const float row_h = floorf(ui_px(UI_REG_LIST_ROW_H));
    const float y = floorf(window->DC.CursorPos.y);
    const ImRect bb(ImVec2(t.x0, y), ImVec2(t.right, y + head_h + row_h));
    window->DC.CursorPos = bb.Min;
    ImGui::ItemSize(bb.GetSize());
    t.row++;
    if (!ImGui::ItemAdd(bb, 0)) return;

    /* dělicí linka nad řádkem (mimo první) */
    if (!first) dl->AddRectFilled(ImVec2(t.x0, y), ImVec2(t.right, y + ui_border_px()), ui_col(UI_COL_BORDER));

    const float cy = y + head_h; /* horní hrana vlastního řádku */
    float name_w = 0.0f;
    {
        UcFont f(false, UI_CHIP_FONT);
        name_w = uc_text_w(name);
    }
    const float name_col = uc_shared_width(window, "##ui_reg_list_name", name_w);
    const int digits = (bits + 3) / 4;
    float hex_w = 0.0f, hex_h = 0.0f;
    const float hex_x = t.x0 + pad_x + name_col + gap;
    {
        UcFont f(true, UI_REG_LIST_HEX_FONT);
        hex_w = uc_hex_width(2);
        hex_h = ImGui::GetFontSize();
        const float hy = floorf(cy + (row_h - hex_h) * 0.5f);
        uc_hex_draw(dl, ImVec2(hex_x, hy), value, digits, changed, disabled);
        s_test_hex = ImVec4(hex_x, hy, hex_x + uc_hex_width(digits), hy + hex_h);
    }
    const float pitch = uc_cells_pitch(bits, NULL);
    const float cells_x = hex_x + hex_w + gap;
    const float cells_y = floorf(cy + (row_h - side) * 0.5f);
    /* užší registr má buňky zarovnané k nejnižšímu bitu osmibitových */
    uc_cells_draw(dl, ImVec2(cells_x + (float)(8 - bits) * pitch, cells_y), value, bits, pitch, NULL, first, mask, disabled ? 0xFFu : 0u);

    const float note_x = cells_x + uc_cells_width(8, pitch) + gap;
    if (note && *note) {
        UcFont f(false, UI_FONT_SMALL);
        const float ny = floorf(cy + (row_h - ImGui::GetFontSize()) * 0.5f);
        const float limit = t.right - pad_x;
        const bool elided = uc_render_text(dl, ImVec2(note_x, ny), limit - note_x, note, ui_col(UI_COL_TEXT_SECONDARY));
        if (elided) {
            ImGui::ItemAdd(ImRect(ImVec2(note_x, cy), ImVec2(limit, cy + row_h)), 0);
            ImGui::PushFont(NULL, UI_FONT_BASE);
            ui_tooltip(note);
            ImGui::PopFont();
        }
    }
    {
        UcFont f(false, UI_CHIP_FONT);
        const float ny = floorf(cy + (row_h - ImGui::GetFontSize()) * 0.5f);
        const float nx = t.x0 + pad_x;
        dl->AddText(ImVec2(nx, ny), ui_col(UI_COL_TEXT), name);
        ImGui::ItemAdd(ImRect(ImVec2(nx, cy), ImVec2(nx + name_col, cy + row_h)), 0);
    }
}

void ui_reg_list_end(void)
{
    if (!s_reg_list.active) return;
    s_reg_list.active = false;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    st_UC_REG_LIST &t = s_reg_list;
    const ImRect bb(ImVec2(t.x0, t.y0), ImVec2(t.right, floorf(window->DC.CursorPos.y)));
    t.splitter.SetCurrentChannel(window->DrawList, 0);
    if (t.row > 0) {
        const float rounding = ui_px(UI_RADIUS_CARD);
        window->DrawList->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_CARD), rounding);
        window->DrawList->AddRect(bb.Min, bb.Max, ui_col(UI_COL_BORDER), rounding, 0, ui_border_px());
    }
    t.splitter.Merge(window->DrawList);
    ImGui::PopStyleVar();
    ImGui::PopID();
    ui_gap(UI_ROW_GAP);
}

/* ================================================================
 * Porovnávací tabulka
 * ================================================================ */

/**
 * @brief Stav otevřené porovnávací tabulky.
 *
 * Invarianty: `1 <= columns <= UI_CMP_COLUMNS_MAX`; `cell <= columns`;
 * `col_x` roste; hodnoty se během tabulky nemění (mimo `row_*`, `cell`, `strong`).
 */
struct st_UC_CMP {
    bool active;                     /**< tabulka je otevřená */
    float x0;                        /**< levá hrana tabulky */
    float right;                     /**< pravá hrana tabulky */
    float name_w;                    /**< šířka sloupce jmen */
    int columns;                     /**< počet sloupců hodnot */
    float col_x[UI_CMP_COLUMNS_MAX]; /**< levé hrany sloupců hodnot */
    float col_w;                     /**< šířka sloupce hodnot včetně mezery */
    float row_y;                     /**< horní hrana současného řádku */
    float row_h;                     /**< výška současného řádku */
    int row;                         /**< počet dosud začatých řádků */
    int cell;                        /**< index další buňky současného řádku */
    bool strong;                     /**< příští řádek začíná silnější linkou */
};

/** @brief Odsazení jmen řádků porovnávací tabulky od levé hrany (aby text neležel na hraně pruhu řádku), v logických px. */
#define UC_CMP_NAME_INDENT 4.0f

/** @brief Stav porovnávací tabulky. */
static st_UC_CMP s_cmp;
/** @brief [test] Obdélník textu naposledy kreslené buňky porovnávací tabulky. */
static ImVec4 s_test_cmp_cell(0.0f, 0.0f, 0.0f, 0.0f);

/**
 * @brief Převede text na verzálky a předponu hex čísla "0x" nechá malou ("PEZIK 0xE8", ne "0XE8").
 * @param[out] buf  Výstup, vždy ukončený nulou.
 * @param      size Velikost výstupu v bajtech (> 0).
 * @param      text Vstupní text; NULL = prázdný.
 */
static void uc_upper_keep_hex(char *buf, int size, const char *text)
{
    ui_text_upper(buf, size, text);
    for (char *p = buf; p[0] && p[1] && p[2]; p++) {
        const char d = p[2];
        const bool hex = (d >= '0' && d <= '9') || (d >= 'A' && d <= 'F');
        const bool starts = (p == buf) || !((p[-1] >= '0' && p[-1] <= '9') || (p[-1] >= 'A' && p[-1] <= 'Z'));
        if (p[0] == '0' && p[1] == 'X' && hex && starts) p[1] = 'x';
    }
}

bool ui_cmp_table_begin(const char *id, const char *const *columns, int column_count)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    IM_ASSERT(!s_cmp.active && "ui_cmp_table_begin: comparison tables do not nest");
    if (window->SkipItems || column_count < 1) return false;
    if (column_count > UI_CMP_COLUMNS_MAX) column_count = UI_CMP_COLUMNS_MAX;
    st_UC_CMP &t = s_cmp;
    t.active = true;
    t.x0 = floorf(window->DC.CursorPos.x);
    t.right = t.x0 + floorf(ImGui::GetContentRegionAvail().x);
    t.columns = column_count;
    t.row = 0;
    t.cell = 0;
    t.strong = false;
    ImGui::PushID(id ? id : "ui_cmp_table");
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));

    /* sloupec jmen: nejširší jméno minulého snímku, nejvýš daný podíl šířky */
    const float gap = floorf(ui_px(UI_CMP_COL_GAP));
    float name_w = uc_shared_width(window, "##ui_cmp_name", 0.0f);
    const float name_max = floorf((t.right - t.x0) * UI_CMP_NAME_MAX_FRAC);
    if (name_w > name_max) name_w = name_max;
    t.name_w = name_w;
    const float values_x = t.x0 + floorf(ui_px(UC_CMP_NAME_INDENT)) + name_w + gap;
    t.col_w = floorf((t.right - values_x) / (float)column_count);
    for (int c = 0; c < column_count; c++) t.col_x[c] = values_x + (float)c * t.col_w;

    /* záhlaví: verzálky malým písmem vedlejší barvou */
    const float h = floorf(ui_px(UI_CMP_ROW_H));
    const ImVec2 pos(t.x0, floorf(window->DC.CursorPos.y));
    const ImRect bb(pos, ImVec2(t.right, pos.y + h));
    window->DC.CursorPos = pos;
    ImGui::ItemSize(bb.GetSize());
    if (ImGui::ItemAdd(bb, 0)) {
        UcFont f(false, UI_FONT_SMALL);
        const float ty = floorf(pos.y + (h - ImGui::GetFontSize()) * 0.5f);
        for (int c = 0; c < column_count; c++) {
            char upper[UC_TEXT_MAX];
            uc_upper_keep_hex(upper, sizeof(upper), columns ? columns[c] : NULL);
            uc_render_text(window->DrawList, ImVec2(t.col_x[c], ty), t.col_w - gap, upper, ui_col(UI_COL_TEXT_SECONDARY));
        }
    }
    t.row_y = pos.y;
    t.row_h = h;
    return true;
}

void ui_cmp_row_ex(const char *name, float h_logical)
{
    if (!s_cmp.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!name) name = "";
    st_UC_CMP &t = s_cmp;
    const float h = floorf(ui_px(h_logical));
    const ImVec2 pos(t.x0, floorf(window->DC.CursorPos.y));
    const ImRect bb(pos, ImVec2(t.right, pos.y + h));
    window->DC.CursorPos = pos;
    ImGui::ItemSize(bb.GetSize());
    t.row_y = pos.y;
    t.row_h = h;
    t.cell = 0;
    const bool strong = t.strong;
    t.strong = false;
    const int row = t.row++;
    UcFont f(false, UI_CHIP_FONT);
    uc_shared_width(window, "##ui_cmp_name", uc_text_w(name));
    if (!ImGui::ItemAdd(bb, 0)) return;
    ImDrawList *dl = window->DrawList;
    /* jemné pruhování a linka nad řádkem */
    if (row & 1) dl->AddRectFilled(bb.Min, bb.Max, ui_col(UI_COL_CARD));
    dl->AddRectFilled(bb.Min, ImVec2(bb.Max.x, bb.Min.y + ui_border_px()), ui_col(strong ? UI_COL_BORDER_CONTROL : UI_COL_BORDER));
    const float ty = floorf(pos.y + (h - ImGui::GetFontSize()) * 0.5f);
    const float indent = floorf(ui_px(UC_CMP_NAME_INDENT));
    uc_render_text(dl, ImVec2(t.x0 + indent, ty), t.name_w, name, ui_col(UI_COL_TEXT_SECONDARY));
    ImGui::ItemAdd(ImRect(pos, ImVec2(t.x0 + indent + t.name_w, pos.y + h)), 0);
}

void ui_cmp_row(const char *name)
{
    ui_cmp_row_ex(name, UI_CMP_ROW_H);
}

/**
 * @brief Vezme další buňku současného řádku porovnávací tabulky.
 * @param[out] min Levý horní roh plochy buňky.
 * @param[out] max Pravý dolní roh plochy buňky (bez mezery mezi sloupci).
 * @return true = buňka existuje; false = řádek už má všechny buňky nebo tabulka není otevřená.
 */
static bool uc_cmp_next_cell(ImVec2 *min, ImVec2 *max)
{
    st_UC_CMP &t = s_cmp;
    if (!t.active || t.row == 0 || t.cell >= t.columns) return false;
    const int c = t.cell++;
    *min = ImVec2(t.col_x[c], t.row_y);
    *max = ImVec2(t.col_x[c] + t.col_w - floorf(ui_px(UI_CMP_COL_GAP)), t.row_y + t.row_h);
    return true;
}

void ui_cmp_cell_text(const char *text, bool dimmed, st_UI_CHANGE *chg, uint64_t value)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const bool changed = ui_change_update(chg, value);
    ImVec2 min, max;
    if (!uc_cmp_next_cell(&min, &max)) return;
    if (!text) text = "";
    UcFont f(true, UI_CHIP_FONT);
    const float ty = floorf(min.y + (max.y - min.y - ImGui::GetFontSize()) * 0.5f);
    const ImU32 col = changed ? UI_COL_AMBER : (dimmed ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT);
    const float w = uc_text_w(text);
    const float avail = max.x - min.x;
    s_test_cmp_cell = ImVec4(min.x, ty, min.x + ((w < avail) ? w : avail), ty + ImGui::GetFontSize());
    if (!ImGui::ItemAdd(ImRect(min, max), 0)) return;
    if (uc_render_text(window->DrawList, ImVec2(min.x, ty), avail, text, ui_col(col))) {
        ImGui::PushFont(ui_font_text(), UI_FONT_BASE);
        ui_tooltip(text);
        ImGui::PopFont();
    }
}

void ui_cmp_cell_hexdec(unsigned value, int digits, st_UI_CHANGE *chg)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const bool changed = ui_change_update(chg, value);
    ImVec2 min, max;
    if (!uc_cmp_next_cell(&min, &max)) return;
    UcFont f(true, UI_CHIP_FONT);
    const float ty = floorf(min.y + (max.y - min.y - ImGui::GetFontSize()) * 0.5f);
    char dec[16];
    snprintf(dec, sizeof(dec), "%u", value);
    const float hw = uc_hex_width(digits);
    const float sp = uc_text_w("00");
    s_test_cmp_cell = ImVec4(min.x, ty, min.x + hw + sp + uc_text_w(dec), ty + ImGui::GetFontSize());
    if (!ImGui::ItemAdd(ImRect(min, max), 0)) return;
    uc_hex_draw(window->DrawList, ImVec2(min.x, ty), value, digits, changed, false);
    window->DrawList->AddText(ImVec2(floorf(min.x + hw + sp), ty), ui_col(changed ? UI_COL_AMBER : UI_COL_TEXT), dec);
}

void ui_cmp_cell_flag(bool on, st_UI_CHANGE *chg)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const bool changed = ui_change_update(chg, on ? 1u : 0u);
    ImVec2 min, max;
    if (!uc_cmp_next_cell(&min, &max)) return;
    UcFont f(true, UI_CHIP_FONT);
    const float ty = floorf(min.y + (max.y - min.y - ImGui::GetFontSize()) * 0.5f);
    s_test_cmp_cell = ImVec4(min.x, ty, min.x + uc_flag_width(), ty + ImGui::GetFontSize());
    if (!ImGui::ItemAdd(ImRect(min, max), 0)) return;
    uc_flag_draw(window->DrawList, ImVec2(min.x, ty), on, changed);
}

void ui_cmp_cell_reg(unsigned value, int bits, st_UI_CHANGE *chg)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (bits < 1) bits = 1;
    if (bits > 8) bits = 8;
    const bool changed = ui_change_update(chg, value);
    const uint64_t mask = chg ? ui_change_mask(chg, chg->last, chg->prev) : 0;
    ImVec2 min, max;
    if (!uc_cmp_next_cell(&min, &max)) return;
    UcFont f(true, UI_CHIP_FONT);
    const float fs = ImGui::GetFontSize();
    const float ty = floorf(min.y + (max.y - min.y - fs) * 0.5f);
    const float side = floorf(ui_px(UI_CMP_BIT_CELL));
    const float pitch = side + floorf(ui_px(UI_BIT_CELL_GAP));
    /* buňky začínají za místem pro dvě hex číslice, aby řádky s užším registrem držely stejné hrany */
    const float cells_x = floorf(min.x + uc_hex_width(2) + uc_text_w("0"));
    const float cells_y = floorf(min.y + (max.y - min.y - side) * 0.5f);
    const int digits = (bits + 3) / 4;
    s_test_hex = ImVec4(min.x, ty, min.x + uc_hex_width(digits), ty + fs);
    s_test_cmp_cell = ImVec4(min.x, cells_y, cells_x + 8.0f * pitch - floorf(ui_px(UI_BIT_CELL_GAP)), cells_y + side);
    for (int i = 0; i < 8; i++) s_test_cells[i] = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    for (int i = 0; i < bits; i++) {
        const int bit = bits - 1 - i;
        const float x = cells_x + (float)(8 - bits + i) * pitch;
        s_test_cells[bit] = ImVec4(x, cells_y, x + side, cells_y + side);
    }
    if (!ImGui::ItemAdd(ImRect(min, max), 0)) return;
    ImDrawList *dl = window->DrawList;
    uc_hex_draw(dl, ImVec2(min.x, ty), value, digits, changed, false);
    for (int bit = 0; bit < bits; bit++) {
        const bool on = ((value >> bit) & 1u) != 0;
        uc_cell_draw(dl, ImVec2(s_test_cells[bit].x, s_test_cells[bit].y), side, on ? "1" : "0", on, ((mask >> bit) & 1u) != 0, false);
    }
}

void ui_cmp_cell_hex(unsigned value, int digits, const char *text, bool dimmed, st_UI_CHANGE *chg)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const bool changed = ui_change_update(chg, value);
    ImVec2 min, max;
    if (!uc_cmp_next_cell(&min, &max)) return;
    if (!text) text = "";
    UcFont f(true, UI_CHIP_FONT);
    const float ty = floorf(min.y + (max.y - min.y - ImGui::GetFontSize()) * 0.5f);
    const float hw = uc_hex_width(digits);
    const float tx = floorf(min.x + hw + uc_text_w("00"));
    float avail = max.x - tx;
    if (avail < 0.0f) avail = 0.0f;
    const float tw = uc_text_w(text);
    const float right = *text ? tx + ((tw < avail) ? tw : avail) : min.x + hw;
    s_test_cmp_cell = ImVec4(min.x, ty, right, ty + ImGui::GetFontSize());
    if (!ImGui::ItemAdd(ImRect(min, max), 0)) return;
    uc_hex_draw(window->DrawList, ImVec2(min.x, ty), value, digits, changed, dimmed);
    const ImU32 col = changed ? UI_COL_AMBER : (dimmed ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT);
    if (*text && uc_render_text(window->DrawList, ImVec2(tx, ty), avail, text, ui_col(col))) {
        ImGui::PushFont(ui_font_text(), UI_FONT_BASE);
        ui_tooltip(text);
        ImGui::PopFont();
    }
}

void ui_cmp_cell_path(const char *path, bool dimmed)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    ImVec2 min, max;
    if (!uc_cmp_next_cell(&min, &max)) return;
    if (!path) path = "";
    UcFont f(true, UI_CHIP_FONT);
    const float ty = floorf(min.y + (max.y - min.y - ImGui::GetFontSize()) * 0.5f);
    /* ui_path_text() je běžná položka okna: po ní se kurzor a stav řádku vracejí, řádek tabulky už místo vyhradil */
    const ImVec2 cursor = window->DC.CursorPos;
    const ImVec2 cursor_prev = window->DC.CursorPosPrevLine;
    const ImVec2 cursor_max = window->DC.CursorMaxPos;
    const ImVec2 curr_size = window->DC.CurrLineSize;
    const ImVec2 prev_size = window->DC.PrevLineSize;
    const float curr_base = window->DC.CurrLineTextBaseOffset;
    const float prev_base = window->DC.PrevLineTextBaseOffset;
    const bool same_line = window->DC.IsSameLine;
    window->DC.CursorPos = ImVec2(min.x, ty);
    ui_path_text_colored(path, max.x - min.x, dimmed ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT);
    const ImVec2 imin = ImGui::GetItemRectMin(), imax = ImGui::GetItemRectMax();
    s_test_cmp_cell = ImVec4(min.x, ty, imax.x > imin.x ? imax.x : min.x, ty + ImGui::GetFontSize());
    window->DC.CursorPos = cursor;
    window->DC.CursorPosPrevLine = cursor_prev;
    window->DC.CursorMaxPos = cursor_max;
    window->DC.CurrLineSize = curr_size;
    window->DC.PrevLineSize = prev_size;
    window->DC.CurrLineTextBaseOffset = curr_base;
    window->DC.PrevLineTextBaseOffset = prev_base;
    window->DC.IsSameLine = same_line;
}

bool ui_cmp_cell_custom(ImVec2 *min, ImVec2 *max)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return false;
    if (!uc_cmp_next_cell(min, max)) return false;
    s_test_cmp_cell = ImVec4(min->x, min->y, max->x, max->y);
    return ImGui::ItemAdd(ImRect(*min, *max), 0);
}

void ui_cmp_divider(void)
{
    if (!s_cmp.active) return;
    s_cmp.strong = true;
}

void ui_cmp_table_end(void)
{
    if (!s_cmp.active) return;
    s_cmp.active = false;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (!window->SkipItems && s_cmp.row > 0) {
        const float y = floorf(window->DC.CursorPos.y);
        window->DrawList->AddRectFilled(ImVec2(s_cmp.x0, y), ImVec2(s_cmp.right, y + ui_border_px()), ui_col(UI_COL_BORDER));
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    ui_gap(UI_ROW_GAP);
}

ImVec4 ui_chip_test_cmp_cell_rect(void)
{
    return s_test_cmp_cell;
}

/* ================================================================
 * Tabulka "jméno hodnota"
 * ================================================================ */

/**
 * @brief Stav otevřené tabulky "jméno hodnota".
 *
 * Invarianty: `x0 <= value_x <= right`; `font_pushed` je true právě tehdy,
 * když je otevřený řádek (písmo tabulky je na zásobníku).
 */
struct st_UC_KV {
    bool active;      /**< tabulka je otevřená */
    float x0;         /**< levá hrana tabulky */
    float right;      /**< pravá hrana tabulky */
    float value_x;    /**< levá hrana hodnot v současném řádku */
    float next_y;     /**< horní hrana příštího řádku */
    bool font_pushed; /**< řádek je otevřený a písmo tabulky je vložené */
};

/** @brief Stav tabulky "jméno hodnota". */
static st_UC_KV s_kv;

/**
 * @brief Uzavře otevřený řádek tabulky "jméno hodnota": vyjme písmo a vrátí kurzor pod řádek.
 * @param window Současné okno.
 */
static void uc_kv_close_row(ImGuiWindow *window)
{
    if (!s_kv.font_pushed) return;
    ImGui::PopFont();
    s_kv.font_pushed = false;
    window->DC.CursorPos = ImVec2(s_kv.x0, s_kv.next_y);
    window->DC.CurrLineSize = ImVec2(0.0f, 0.0f);
    window->DC.CurrLineTextBaseOffset = 0.0f;
    window->DC.IsSameLine = false;
    /* "předchozí řádek" je celý řádek tabulky, ne poslední prvek hodnoty: od něj měří mezeru ui_gap() */
    const float h = floorf(ui_px(UI_CMP_ROW_H));
    window->DC.CursorPosPrevLine = ImVec2(s_kv.right, s_kv.next_y - h);
    window->DC.PrevLineSize = ImVec2(0.0f, h);
    window->DC.PrevLineTextBaseOffset = 0.0f;
}

bool ui_kv_table_begin(const char *id)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    IM_ASSERT(!s_kv.active && "ui_kv_table_begin: key-value tables do not nest");
    if (window->SkipItems) return false;
    s_kv.active = true;
    s_kv.x0 = floorf(window->DC.CursorPos.x);
    s_kv.right = s_kv.x0 + floorf(ImGui::GetContentRegionAvail().x);
    s_kv.value_x = s_kv.x0;
    s_kv.next_y = floorf(window->DC.CursorPos.y);
    s_kv.font_pushed = false;
    ImGui::PushID(id ? id : "ui_kv_table");
    return true;
}

void ui_kv_row(const char *name)
{
    if (!s_kv.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!name) name = "";
    uc_kv_close_row(window);
    st_UC_KV &t = s_kv;
    const float h = floorf(ui_px(UI_CMP_ROW_H));
    const ImVec2 pos(t.x0, t.next_y);
    const ImRect bb(pos, ImVec2(t.right, pos.y + h));
    window->DC.CursorPos = pos;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    ImGui::ItemSize(bb.GetSize());
    ImGui::PopStyleVar();
    t.next_y = pos.y + h;

    ImGui::PushFont(ui_font_text(), UI_CHIP_FONT);
    const float fs = ImGui::GetFontSize();
    const float gap = floorf(ui_px(UI_CMP_COL_GAP));
    float name_col = uc_shared_width(window, "##ui_kv_name", uc_text_w(name));
    /* jména smějí zabrat nejvýš dvě třetiny šířky, aby hodnotě zbylo místo */
    const float name_max = floorf((t.right - t.x0) * 0.66f);
    if (name_col > name_max) name_col = name_max;
    t.value_x = floorf(t.x0 + name_col + gap);
    const float ty = floorf(pos.y + (h - fs) * 0.5f);
    uc_render_text(window->DrawList, ImVec2(t.x0, ty), name_col, name, ui_col(UI_COL_TEXT_SECONDARY));
    ImGui::ItemAdd(ImRect(pos, ImVec2(t.x0 + name_col, pos.y + h)), 0);
    ImGui::PopFont();

    /* hodnotu kreslí volající: kurzor na levou hranu hodnot, písmo tabulky neproporcionální */
    ImGui::PushFont(ui_font_mono(), UI_CHIP_FONT);
    t.font_pushed = true;
    window->DC.CursorPos = ImVec2(t.value_x, ty);
    window->DC.CurrLineSize = ImVec2(0.0f, 0.0f);
    window->DC.CurrLineTextBaseOffset = 0.0f;
    window->DC.IsSameLine = false;
}

void ui_kv_text(const char *text, bool dimmed, st_UI_CHANGE *chg, uint64_t value)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const bool changed = ui_change_update(chg, value);
    if (!text) text = "";
    const ImVec2 pos = window->DC.CursorPos;
    const float fs = ImGui::GetFontSize();
    float avail = (s_kv.active ? s_kv.right : pos.x + ImGui::GetContentRegionAvail().x) - pos.x;
    if (avail < ui_px(16.0f)) avail = ui_px(16.0f);
    float w = uc_text_w(text);
    if (w > avail) w = floorf(avail);
    const ImRect bb(pos, ImVec2(pos.x + w, pos.y + ceilf(fs)));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, 0)) return;
    const ImU32 col = changed ? UI_COL_AMBER : (dimmed ? UI_COL_TEXT_SECONDARY : UI_COL_TEXT);
    if (uc_render_text(window->DrawList, pos, avail, text, ui_col(col))) {
        ImGui::PushFont(ui_font_text(), UI_FONT_BASE);
        ui_tooltip(text);
        ImGui::PopFont();
    }
}

void ui_kv_table_end(void)
{
    if (!s_kv.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    uc_kv_close_row(window);
    s_kv.active = false;
    ImGui::PopID();
    ui_gap(UI_ROW_GAP);
}

float ui_chip_test_kv_value_x(void)
{
    return s_kv.value_x;
}

/* ================================================================
 * Pruh údajů
 * ================================================================ */

/**
 * @brief Stav otevřeného pruhu údajů.
 *
 * Invarianty: `x0 <= x`; `y0 <= y`.
 */
struct st_UC_STRIP {
    bool active; /**< pruh je otevřený */
    float x0;    /**< levá hrana pruhu */
    float right; /**< pravá hrana pruhu */
    float y0;    /**< horní hrana pruhu */
    float x;     /**< kam přijde další dvojice */
    float y;     /**< horní hrana současného řádku pruhu */
    float line_h; /**< výška řádku pruhu */
};

/** @brief Stav pruhu údajů. */
static st_UC_STRIP s_strip;

void ui_strip_begin(void)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    IM_ASSERT(!s_strip.active && "ui_strip_begin: strips do not nest");
    s_strip.active = true;
    s_strip.x0 = floorf(window->DC.CursorPos.x);
    s_strip.right = s_strip.x0 + floorf(ImGui::GetContentRegionAvail().x);
    s_strip.y0 = floorf(window->DC.CursorPos.y);
    s_strip.x = s_strip.x0;
    s_strip.y = s_strip.y0;
    s_strip.line_h = floorf(ui_px(20.0f));
}

/**
 * @brief Vyhradí v pruhu místo pro dvojici dané šířky; nevejde-li se, začne nový řádek pruhu.
 * @param w Šířka dvojice v pixelech.
 * @return Levý horní roh dvojice.
 */
static ImVec2 uc_strip_place(float w)
{
    st_UC_STRIP &t = s_strip;
    if (t.x > t.x0 && t.x + w > t.right + 0.5f) {
        t.x = t.x0;
        t.y += t.line_h;
    }
    const ImVec2 p(t.x, t.y);
    t.x += w + floorf(ui_px(UI_STRIP_GAP));
    return p;
}

void ui_strip_flag(const char *name, bool on, st_UI_CHANGE *chg)
{
    if (!s_strip.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!name) name = "";
    const bool changed = ui_change_update(chg, on ? 1u : 0u);
    float name_w = 0.0f, flag_w = 0.0f;
    {
        UcFont f(false, UI_FONT_SMALL);
        name_w = uc_text_w(name);
    }
    {
        UcFont f(true, UI_FONT_SMALL);
        flag_w = uc_flag_width();
    }
    const float inner = floorf(ui_px(8.0f));
    const float w = name_w + inner + flag_w;
    const ImVec2 p = uc_strip_place(w);
    const float fs_off = floorf((s_strip.line_h - ui_px(UI_FONT_SMALL)) * 0.5f);
    {
        UcFont f(false, UI_FONT_SMALL);
        window->DrawList->AddText(ImVec2(p.x, p.y + fs_off), ui_col(UI_COL_TEXT_SECONDARY), name);
    }
    {
        UcFont f(true, UI_FONT_SMALL);
        uc_flag_draw(window->DrawList, ImVec2(p.x + name_w + inner, p.y + fs_off), on, changed);
    }
    ImGui::ItemAdd(ImRect(p, ImVec2(p.x + w, p.y + s_strip.line_h)), 0);
}

void ui_strip_text(const char *name, const char *value, bool mono, en_UI_STATUS tone, st_UI_CHANGE *chg, uint64_t chg_value)
{
    if (!s_strip.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!name) name = "";
    if (!value) value = "";
    const bool changed = ui_change_update(chg, chg_value);
    float name_w = 0.0f, value_w = 0.0f;
    {
        UcFont f(false, UI_FONT_SMALL);
        name_w = uc_text_w(name);
    }
    {
        UcFont f(mono, UI_FONT_SMALL);
        value_w = uc_text_w(value);
    }
    const float inner = floorf(ui_px(8.0f));
    const float w = name_w + inner + value_w;
    const ImVec2 p = uc_strip_place(w);
    const float fs_off = floorf((s_strip.line_h - ui_px(UI_FONT_SMALL)) * 0.5f);
    {
        UcFont f(false, UI_FONT_SMALL);
        window->DrawList->AddText(ImVec2(p.x, p.y + fs_off), ui_col(UI_COL_TEXT_SECONDARY), name);
    }
    {
        UcFont f(mono, UI_FONT_SMALL);
        window->DrawList->AddText(ImVec2(p.x + name_w + inner, p.y + fs_off), ui_col(changed ? UI_COL_AMBER : uc_tone_col(tone)), value);
    }
    ImGui::ItemAdd(ImRect(p, ImVec2(p.x + w, p.y + s_strip.line_h)), 0);
}

void ui_strip_hex(const char *name, unsigned value, int digits, st_UI_CHANGE *chg)
{
    if (!s_strip.active) return;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    if (!name) name = "";
    const bool changed = ui_change_update(chg, value);
    float name_w = 0.0f, value_w = 0.0f;
    {
        UcFont f(false, UI_FONT_SMALL);
        name_w = uc_text_w(name);
    }
    {
        UcFont f(true, UI_FONT_SMALL);
        value_w = uc_hex_width(digits);
    }
    const float inner = floorf(ui_px(8.0f));
    const float w = name_w + inner + value_w;
    const ImVec2 p = uc_strip_place(w);
    const float fs_off = floorf((s_strip.line_h - ui_px(UI_FONT_SMALL)) * 0.5f);
    {
        UcFont f(false, UI_FONT_SMALL);
        window->DrawList->AddText(ImVec2(p.x, p.y + fs_off), ui_col(UI_COL_TEXT_SECONDARY), name);
    }
    {
        UcFont f(true, UI_FONT_SMALL);
        uc_hex_draw(window->DrawList, ImVec2(p.x + name_w + inner, p.y + fs_off), value, digits, changed, false);
    }
    ImGui::ItemAdd(ImRect(p, ImVec2(p.x + w, p.y + s_strip.line_h)), 0);
}

void ui_strip_end(void)
{
    if (!s_strip.active) return;
    s_strip.active = false;
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    const st_UC_STRIP &t = s_strip;
    /* vyhrazení místa nesmí změnit poslední položku (bublina poslední dvojice): jen posun kurzoru a mezí obsahu */
    const float bottom = t.y + t.line_h;
    window->DC.CursorPos = ImVec2(t.x0, bottom + floorf(ui_px(UI_ROW_GAP)));
    window->DC.CursorPosPrevLine = ImVec2(t.right, t.y);
    window->DC.CurrLineSize = ImVec2(0.0f, 0.0f);
    window->DC.PrevLineSize = ImVec2(0.0f, t.line_h);
    window->DC.IsSameLine = false;
    if (window->DC.CursorMaxPos.y < bottom) window->DC.CursorMaxPos.y = bottom;
    if (window->DC.CursorMaxPos.x < t.x0 + 1.0f) window->DC.CursorMaxPos.x = t.x0 + 1.0f;
}

/* ================================================================
 * Nadpis oddílu
 * ================================================================ */

void ui_chip_section(const char *caption)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    UcFont f(false, UI_FONT_SMALL);
    const float fs = ImGui::GetFontSize();
    const ImVec2 pos(floorf(window->DC.CursorPos.x), floorf(window->DC.CursorPos.y));
    const float right = pos.x + floorf(ImGui::GetContentRegionAvail().x);
    const float h = ceilf(fs) + floorf(ui_px(6.0f));
    float x = pos.x;
    if (caption && *caption) {
        char upper[UC_TEXT_MAX];
        ui_text_upper(upper, sizeof(upper), caption);
        float max_w = right - pos.x - floorf(ui_px(24.0f));
        if (max_w < 1.0f) max_w = 1.0f;
        uc_render_text(window->DrawList, pos, max_w, upper, ui_col(UI_COL_TEXT_SECONDARY));
        float tw = uc_text_w(upper);
        if (tw > max_w) tw = max_w;
        x = pos.x + tw + floorf(ui_px(UI_FORM_SECTION_LINE_GAP));
    }
    if (x < right) {
        const float ly = floorf(pos.y + fs * 0.5f);
        window->DrawList->AddRectFilled(ImVec2(x, ly), ImVec2(right, ly + ui_border_px()), ui_col(UI_COL_BORDER));
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    ImGui::ItemSize(ImVec2(right - pos.x, h));
    ImGui::PopStyleVar();
}

/* ================================================================
 * Testovací přístup
 * ================================================================ */

ImVec4 ui_chip_test_cell_rect(int bit)
{
    if (bit < 0 || bit > 7) return ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
    return s_test_cells[bit];
}

ImVec4 ui_chip_test_hex_rect(void)
{
    return s_test_hex;
}
