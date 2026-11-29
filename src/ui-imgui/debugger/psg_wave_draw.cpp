/**
 * @file psg_wave_draw.cpp
 * @brief Debugger: sdílená kresba schématu průběhu kanálu PSG SN76489 (PSG State, PSG Audio Scope).
 *
 * Kresba vznikla přesunem render_channel_waveform() z psg_window.cpp (PSG
 * State ji kreslí beze změny); okno PSG Audio Scope dřív kreslilo starou
 * kopii s barvami natvrdo a čárou přes popisky (V242). Popis kresby viz
 * psg_wave_draw.h.
 *
 * License: GPLv3.
 */

#include "ui-imgui/debugger/psg_wave_draw.h"

#if HAVE_PSG >= 1

#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "i18n.h"

extern "C"
{
#include "emulator/audio_analysis.h" /* AUDIO_LEVEL_HALF_FACTOR */
}

#include <math.h>

/**
 * @brief Nakreslí vodorovnou čáru a popisek vlevo nahoře tak, aby čára popisek nepřeškrtla.
 *
 * Když čára (s tloušťkou) leží pod popiskem, vede od levého do pravého
 * odsazení plochy; jinak začíná až za popiskem.
 *
 * @param dl       Seznam kreslení.
 * @param p0       Levý horní roh plochy.
 * @param p1       Pravý dolní roh plochy.
 * @param y        Svislá poloha čáry v px.
 * @param inset    Odsazení čáry a popisku od okraje plochy v px.
 * @param line_w   Tloušťka čáry v px.
 * @param col_line Barva čáry.
 * @param label    Přeložený popisek.
 * @param col_text Barva popisku.
 * @pre Uvnitř okna s písmem popisku nastaveným (PushFont()).
 */
static void psg_wave_line_with_label(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float y, float inset, float line_w, ImU32 col_line,
                                     const char *label, ImU32 col_text)
{
    const ImVec2 label_pos(p0.x + inset, p0.y + ui_px(2.0f));
    const float label_bottom = label_pos.y + ImGui::GetFontSize();
    float x0 = p0.x + inset;
    if (y - line_w * 0.5f < label_bottom)
        x0 = label_pos.x + ImGui::CalcTextSize(label).x + inset; /* nízká plocha: čára až za popiskem */
    if (x0 < p1.x - inset)
        dl->AddLine(ImVec2(x0, y), ImVec2(p1.x - inset, y), col_line, line_w);
    dl->AddText(label_pos, col_text, label);
}

void psg_wave_draw(ImDrawList *dl, ImVec2 p0, ImVec2 p1, const st_PSG_WAVE_STATE *st, unsigned seed, ImU32 wave_col)
{
    const ImU32 bg_col = ui_col(UI_COL_PANEL);
    const ImU32 border_col = ui_col(UI_COL_BORDER);
    const ImU32 silent_col = ui_col(UI_COL_MUTED);
    const float line_w = ui_px(1.5f);

    dl->AddRectFilled(p0, p1, bg_col, ui_px(2.0f));
    dl->AddRect(p0, p1, border_col, ui_px(2.0f), 0, ui_border_px());

    const float w = p1.x - p0.x;
    const float h = p1.y - p0.y;
    const float mid_y = floorf(p0.y + h * 0.5f);

    /* vodorovné čáry (ticho, stálá úroveň) končí kus od okraje plochy, aby nevypadaly jako její dělení */
    const float inset = floorf(ui_px(6.0f));

    ImGui::PushFont(NULL, UI_BIT_CAPTION_FONT);
    if (!st->has_data)
    {
        /* stav ještě není znám: jen popisek, žádná čára */
        dl->AddText(ImVec2(p0.x + inset, p0.y + ui_px(2.0f)), silent_col, _("no data"));
        ImGui::PopFont();
        return;
    }
    /* tichý kanál: jen čára a popisek */
    if (st->attn >= 15u)
    {
        psg_wave_line_with_label(dl, p0, p1, mid_y, inset, line_w, silent_col, _("silent"), silent_col);
        ImGui::PopFont();
        return;
    }

    /* lineární amplituda: útlum 0 = plný rozsah, útlum 14 = 1/15 rozsahu */
    const float amp_norm = (15.0f - (float)st->attn) / 15.0f;
    const float amp_px = (h * 0.42f) * amp_norm;

    if (st->type == PSG_CHTYPE_TONE)
    {
        if (st->divider == 1u)
        {
            /* stálá úroveň 0,49 výchylky kanálu (změřeno na HW), žádný tón */
            const float dc_y = mid_y + amp_px - 2.0f * amp_px * AUDIO_LEVEL_HALF_FACTOR;
            psg_wave_line_with_label(dl, p0, p1, dc_y, inset, line_w, wave_col, _("DC"), wave_col);
            ImGui::PopFont();
            return;
        }

        /* obdélník se střídou 50 %: na periodu čtyři úseky, celkem 4 * N + 1 bodů */
        const int periods = PSG_WAVE_TONE_PERIODS;
        ImVec2 pts[4 * PSG_WAVE_TONE_PERIODS + 1];
        const float period_w = (w - 2.0f * inset) / (float)periods;
        float x = p0.x + inset;
        const float y_hi = mid_y - amp_px;
        const float y_lo = mid_y + amp_px;
        int idx = 0;
        pts[idx++] = ImVec2(x, y_hi);
        for (int p = 0; p < periods; ++p)
        {
            const float x_half = x + period_w * 0.5f;
            const float x_end = x + period_w;
            pts[idx++] = ImVec2(x_half, y_hi);
            pts[idx++] = ImVec2(x_half, y_lo);
            pts[idx++] = ImVec2(x_end, y_lo);
            pts[idx++] = ImVec2(x_end, y_hi);
            x = x_end;
        }
        dl->AddPolyline(pts, idx, wave_col, 0, line_w);
    }
    else /* PSG_CHTYPE_NOISE */
    {
        /* pevný pseudonáhodný vzor: skutečný posuvný registr čipu by znamenal volat jádro (vedlejší účinek) */
        const float step = ui_px(2.0f);
        for (float dx = 0.0f; dx < w - 2.0f * inset; dx += step)
        {
            unsigned s = seed ^ (unsigned)(dx * 7.0f);
            s ^= s >> 13;
            s ^= s << 17;
            s ^= s >> 5;
            const float sign = (s & 1u) ? 1.0f : -1.0f;
            const float xs = p0.x + inset + dx;
            const float ys = mid_y + sign * amp_px;
            dl->AddLine(ImVec2(xs, mid_y), ImVec2(xs, ys), wave_col, 1.0f);
        }
    }
    ImGui::PopFont();
}

#endif /* HAVE_PSG >= 1 */
