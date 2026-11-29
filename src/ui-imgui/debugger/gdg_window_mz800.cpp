/**
 * @file gdg_window_mz800.cpp
 * @brief Debugger: okno stavu GDG - tělo pro MZ-800.
 *
 * Rozvržení:
 *   - pás DMD: čtyři bity s popisky MZ700, SCRW640, HICOLOR a VBANK, vpravo
 *     jméno videomódu a věty o CG-RAM podle stavu;
 *   - levý sloupec: RF / WF (stav řadiče VRAM `g_vramctrl`: masky rovin,
 *     režim zápisu, VBANK, příznak čekajícího zápisu) a HW scroll
 *     (`g_hwscroll`: povolení a čtyři hodnoty);
 *   - pravý sloupec: Palette (16 barev IGRB v řadě, označené ty, které jsou
 *     právě v registrech PAL0 až PAL3; hodnoty PAL0-3, PALGRP a okraj)
 *     a společný oddíl Raster (bit CKSW pro jeho řádek "CKSW" se bere
 *     ze zrcadla registrů, pole `cksw`).
 *
 * Registry PAL0 až PAL3 nesou přímo barvu IGRB (0 až 15), kterou vykreslovač
 * dosadí za kód palety 0 až 3 (`mz800_framebuffer.c`: `IGRB_output =
 * g_gdg.regPALn`). PALGRP volí, pro kterou čtveřici kódů 16barevného módu
 * se PAL0 až PAL3 použijí; na to, které barvy v registrech jsou, vliv nemá.
 * Označená políčka jsou tedy barvy s indexem rovným `regPALn & 0x0F`.
 *
 * Barvy políček jsou z tabulky právě zvoleného barevného schématu
 * (Normal / Grayscale / Green), tedy tak, jak je uživatel vidí na obraze.
 *
 * Data jdou výhradně přes `gdg_mirror_snapshot()` (bez vedlejších účinků,
 * bez zámku). Jména videomódů odpovídají větvím `switch (g_gdg.regDMD & 0x07)`
 * ve vykreslovači `mz800_framebuffer.c`; veřejná funkce jádra pro ně není.
 *
 * Soubor se překládá jen pro MZARCH == 800.
 *
 * License: GPLv3.
 */

#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "mzarch/mzarch_config.h"

#if MZARCH == 800

#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "libs/imgui/imgui.h"

#include "i18n.h"

#include "ui-imgui/debugger/chip_window_helpers.h"
#include "ui-imgui/debugger/gdg_window.h"

#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

extern "C"
{
#include "emulator/mzarch/mz800/gdg/mz800_gdg_mirror.h"
#include "emulator/display.h"
}

/* ========================================================================
 * Konstanty a tabulky textů
 * ====================================================================== */

/**
 * @brief Jména osmi grafických módů MZ-800.
 *
 * Index = `regDMD & 0x07` (bity SCRW640, HICOLOR a VBANK). Označené N_();
 * překládají se při kreslení.
 */
static const char *const c_dmd_video_mode_names[8] = {
    N_("320x200 4-color VBANK A"), /* 0x00 */
    N_("320x200 4-color VBANK B"), /* 0x01 */
    N_("320x200 16-color"),        /* 0x02 */
    N_("320x200 16-color undoc"),  /* 0x03 */
    N_("640x200 2-color VBANK A"), /* 0x04 */
    N_("640x200 2-color VBANK B"), /* 0x05 */
    N_("640x200 4-color"),         /* 0x06 */
    N_("640x200 4-color undoc"),   /* 0x07 */
};

/**
 * @brief Jména režimů zápisu WF (výčet WFR_MODE z `mz800_vramctrl.h`).
 *
 * SINGLE = 0, EXOR = 1, OR = 2, RESET = 3, REPLACE = 4, 5 není definováno, PSET = 6.
 */
static const char *const c_wf_mode_names[7] = {
    N_("SINGLE"),  /* 0 */
    N_("EXOR"),    /* 1 */
    N_("OR"),      /* 2 */
    N_("RESET"),   /* 3 */
    N_("REPLACE"), /* 4 */
    N_("???"),     /* 5 - nedefinováno */
    N_("PSET"),    /* 6 */
};

/** @brief Popisky buněk masek rovin VRAM (bit 0 = rovina I). */
static const char *const c_plane_labels[4] = {"I", "II", "III", "IV"};

/** @brief Strana políčka barvy palety v logických px. */
#define GDG_SWATCH 18.0f
/** @brief Mezera mezi políčky palety v logických px. */
#define GDG_SWATCH_GAP 2.0f

/**
 * @brief Paměť zvýraznění změn okna (hodnoty rastru se nezvýrazňují).
 *
 * Nuluje se, když se okno minulý snímek nekreslilo (po otevření začíná bez historie).
 */
static struct
{
    st_UI_CHANGE dmd;       /**< registr DMD */
    st_UI_CHANGE wf_plane;  /**< roviny WF */
    st_UI_CHANGE wf_mode;   /**< režim WF */
    st_UI_CHANGE rf_plane;  /**< roviny RF */
    st_UI_CHANGE rf_search; /**< hledání RF */
    st_UI_CHANGE vbank;     /**< VBANK pro WF a RF */
    st_UI_CHANGE wrff;      /**< čekající zápis */
    st_UI_CHANGE hs_enabled; /**< HW scroll povolen */
    st_UI_CHANGE hs_ssa;    /**< SSA */
    st_UI_CHANGE hs_sea;    /**< SEA */
    st_UI_CHANGE hs_sw;     /**< SW */
    st_UI_CHANGE hs_sof;    /**< SOF */
    st_UI_CHANGE pal;       /**< PAL0 až PAL3 */
    st_UI_CHANGE palgrp;    /**< PALGRP */
    st_UI_CHANGE bor;       /**< okraj */
} s_chg;

/** @brief Číslo snímku, ve kterém se okno naposledy kreslilo. */
static int s_last_frame = -100;

/* ========================================================================
 * Pomocné funkce
 * ====================================================================== */

/**
 * @brief Převede barvu 0x00RRGGBB (jako v `g_display_predef_colors[]`) na ImVec4 s plnou neprůhledností.
 * @param rgb24  Barva 0xRRGGBB.
 * @return Složky v rozsahu 0 až 1.
 */
static ImVec4 rgb24_to_imvec4(uint32_t rgb24)
{
    float r = (float)((rgb24 >> 16) & 0xFFu) / 255.0f;
    float g = (float)((rgb24 >> 8)  & 0xFFu) / 255.0f;
    float b = (float)((rgb24)       & 0xFFu) / 255.0f;
    return ImVec4(r, g, b, 1.0f);
}

/**
 * @brief Tabulka IGRB -> RGB podle právě zvoleného barevného schématu.
 * @return Ukazatel na 16 barev 0xRRGGBB (statická tabulka jádra).
 */
static const uint32_t *current_color_table(void)
{
    switch (g_display.color_schema)
    {
        case DISPLAY_GRAYSCALE:
            return g_display_predef_grays;
        case DISPLAY_GREEN:
            return g_display_predef_greens;
        case DISPLAY_NORMAL:
        default:
            return g_display_predef_colors;
    }
}

/**
 * @brief Řádek tabulky s maskou rovin jako čtyřmi buňkami I až IV.
 * @param name     Přeložené jméno.
 * @param internal Název pole kopie stavu (do bubliny).
 * @param mask     Maska rovin (bity 0 až 3).
 * @param chg      Paměť změny.
 */
static void kv_plane_mask(const char *name, const char *internal, uint8_t mask, st_UI_CHANGE *chg)
{
    ui_kv_row(name);
    chip_tooltip(NULL, internal);
    ui_change_update(chg, mask);
    ui_mask_cells(mask, 4, c_plane_labels, ui_change_mask(chg, chg->last, chg->prev));
}

/**
 * @brief Řádek tabulky s hex hodnotou o čtyřech číslicích.
 * @param name     Přeložené jméno.
 * @param tip      Text bubliny (zkratka registru).
 * @param internal Název pole kopie stavu (do bubliny).
 * @param value    Hodnota.
 * @param chg      Paměť změny.
 */
static void kv_hex16(const char *name, const char *tip, const char *internal, unsigned value, st_UI_CHANGE *chg)
{
    ui_kv_row(name);
    chip_tooltip(tip, internal);
    ui_hex_text(value & 0xFFFFu, 4, ui_change_update(chg, value));
}

/* ========================================================================
 * Části okna
 * ====================================================================== */

/**
 * @brief Pás registru DMD se jménem videomódu a větami o CG-RAM.
 *
 * V módu MZ-700 se bity 2 až 0 jako grafický mód nevykládají (platí textový
 * mód 40x25). Pás má vždy čtyři řádky textu, aby se jeho výška se stavem neměnila.
 *
 * @param snap  Kopie stavu GDG.
 */
static void render_dmd_band(const st_GDG_MIRROR_MZ800 *snap)
{
    static const char *const caps[4] = {"MZ700", "SCRW640", "HICOLOR", "VBANK"};
    const unsigned dmd = snap->regDMD & 0x0Fu;

    ui_reg_band_begin("DMD", _("display mode"));
    ui_reg_band_value_ex(dmd, 4, &s_chg.dmd, caps, 0);
    ui_reg_band_decode(_("Mode"), snap->dmd_mz700 ? _("MZ-700 compat (text 40x25)") : _(c_dmd_video_mode_names[dmd & 0x07u]), false);
    if (snap->dmd_mz700)
    {
        ui_reg_band_decode("CG-RAM", _("MZ-700 compat mode active."), true);
        ui_reg_band_decode(NULL, _("CG-RAM = first 4 KB of VRAM plane I."), true);
        ui_reg_band_decode(NULL, _("See Memory Map window for active mapping."), true);
    }
    else
    {
        ui_reg_band_decode("CG-RAM", _("Not active - MZ-800 graphics mode."), true);
        ui_reg_band_decode(NULL, _("CG-RAM is only meaningful in MZ-700 compat mode."), true);
        ui_reg_band_decode(NULL, "", true);
    }
    ui_reg_band_end();
    chip_tooltip(NULL, "regDMD, dmd_mz700, dmd_scrw640, dmd_hicolor, dmd_vbank");
}

/**
 * @brief Oddíl RF / WF: registry řadiče VRAM.
 * @param snap  Kopie stavu GDG.
 */
static void render_vramctrl_section(const st_GDG_MIRROR_MZ800 *snap)
{
    char buf[64];
    ui_chip_section(_("RF / WF"));
    if (!ui_kv_table_begin("gdg_rfwf")) return;

    kv_plane_mask(_("WF plane"), "vc_wf_plane", snap->vc_wf_plane, &s_chg.wf_plane);

    const unsigned mode_idx = snap->vc_wf_mode;
    ui_kv_row(_("WF mode"));
    chip_tooltip(NULL, "vc_wf_mode");
    snprintf(buf, sizeof(buf), "%s (%u)", (mode_idx < 7u) ? _(c_wf_mode_names[mode_idx]) : "?", mode_idx);
    ui_kv_text(buf, false, &s_chg.wf_mode, mode_idx);

    kv_plane_mask(_("RF plane"), "vc_rf_plane", snap->vc_rf_plane, &s_chg.rf_plane);
    kv_plane_mask(_("RF search"), "vc_rf_search", snap->vc_rf_search, &s_chg.rf_search);

    ui_kv_row(_("VBANK (WF/RF)"));
    chip_tooltip(NULL, "vc_wfrf_vbank");
    ui_kv_text(snap->vc_wfrf_vbank ? _("B") : _("A"), false, &s_chg.vbank, snap->vc_wfrf_vbank);

    ui_kv_row(_("Write pending (WAIT)"));
    chip_tooltip(_("WRITE FF: the last CPU write is not in the DRAM yet (the next access waits)."), "vc_vram_wrff_set");
    ui_kv_text(snap->vc_vram_wrff_set ? _("set") : _("clear"), !snap->vc_vram_wrff_set, &s_chg.wrff, snap->vc_vram_wrff_set);

    ui_kv_table_end();
}

/**
 * @brief Oddíl HW scroll.
 *
 * Hodnoty jsou z kopie stavu už přepočtené na bajty roviny (ne surové bajty zapsané na port).
 *
 * @param snap  Kopie stavu GDG.
 */
static void render_hwscroll_section(const st_GDG_MIRROR_MZ800 *snap)
{
    ui_chip_section(_("HW scroll"));
    if (!ui_kv_table_begin("gdg_hwscroll")) return;

    ui_kv_row(_("Enabled"));
    chip_tooltip(NULL, "hs_enabled");
    ui_kv_text(snap->hs_enabled ? _("yes") : _("no"), !snap->hs_enabled, &s_chg.hs_enabled, snap->hs_enabled);

    kv_hex16(_("Scroll start"), "SSA", "hs_ssa", snap->hs_ssa, &s_chg.hs_ssa);
    kv_hex16(_("Scroll end"), "SEA", "hs_sea", snap->hs_sea, &s_chg.hs_sea);
    kv_hex16(_("Scroll width"), "SW", "hs_sw", snap->hs_sw, &s_chg.hs_sw);
    kv_hex16(_("Scroll offset"), "SOF", "hs_sof", snap->hs_sof, &s_chg.hs_sof);

    ui_kv_table_end();
}

/**
 * @brief Oddíl Palette: 16 barev IGRB v řadě, hodnoty PAL0-3, PALGRP a okraj.
 *
 * Políčka, jejichž index je právě v některém z registrů PAL0 až PAL3, mají
 * rámeček a pod sebou číslo registru (víc čísel, je-li táž barva ve více
 * registrech). Klik na políčko otevře bublinu s indexem a RGB.
 *
 * Změna okraje během snímku (BCOL) se neukazuje: kopie stavu nese jen
 * současnou hodnotu registru.
 *
 * @param snap  Kopie stavu GDG.
 */
static void render_palette_section(const st_GDG_MIRROR_MZ800 *snap)
{
    const uint32_t *table = current_color_table();
    /* index naposledy kliknutého políčka pro vyskakovací okno */
    static int s_popup_index = -1;
    const unsigned pal[4] = {snap->regPAL0 & 0x0Fu, snap->regPAL1 & 0x0Fu, snap->regPAL2 & 0x0Fu, snap->regPAL3 & 0x0Fu};

    ui_chip_section(_("Palette"));

    const float gap = floorf(ui_px(GDG_SWATCH_GAP));
    float side = floorf(ui_px(GDG_SWATCH));
    {
        /* šestnáct políček se musí vejít do sloupce: při malém měřítku se zaokrouhlením políčko o pixel zmenší */
        const float fit = floorf((floorf(ImGui::GetContentRegionAvail().x) + gap) / 16.0f) - gap;
        if (fit < side && fit >= 4.0f) side = fit;
    }
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ui_px(2.0f));
    for (int idx = 0; idx < 16; ++idx)
    {
        char btn_id[32];
        snprintf(btn_id, sizeof(btn_id), "##pal_%d", idx);
        if (idx > 0) ImGui::SameLine();
        if (ImGui::ColorButton(btn_id, rgb24_to_imvec4(table[idx]), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoAlpha, ImVec2(side, side)))
        {
            s_popup_index = idx;
            ImGui::OpenPopup("##palette_popup");
        }
        /* čísla registrů PAL, které tuto barvu právě nesou */
        char slots[8];
        int n = 0;
        for (int p = 0; p < 4; ++p)
            if ((int)pal[p] == idx) slots[n++] = (char)('0' + p);
        slots[n] = '\0';
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        {
            char tip[64];
            if (n > 0) snprintf(tip, sizeof(tip), "IGRB %u (0x%X)\nPAL %s", (unsigned)idx, (unsigned)idx, slots);
            else snprintf(tip, sizeof(tip), "IGRB %u (0x%X)", (unsigned)idx, (unsigned)idx);
            ui_tooltip(tip);
        }
        if (n > 0)
        {
            const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            const float bw = floorf(ui_px(2.0f));
            dl->AddRect(ImVec2(mn.x - 1.0f, mn.y - 1.0f), ImVec2(mx.x + 1.0f, mx.y + 1.0f), ui_col(UI_COL_TEXT), ui_px(2.0f), 0, bw);
            ImGui::PushFont(ui_font_mono(), UI_BIT_CAPTION_FONT);
            const float tw = ImGui::CalcTextSize(slots).x;
            dl->AddText(ImVec2(floorf((mn.x + mx.x - tw) * 0.5f), floorf(mx.y + ui_px(3.0f))), ui_col(UI_COL_TEXT), slots);
            ImGui::PopFont();
        }
    }
    ImGui::PopStyleVar(2);
    /* místo pro čísla registrů pod políčky */
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + side));
    ImGui::Dummy(ImVec2(16.0f * (side + gap) - gap, ceilf(ui_px(UI_BIT_CAPTION_FONT)) + floorf(ui_px(6.0f))));

    if (ImGui::BeginPopup("##palette_popup"))
    {
        if (s_popup_index >= 0 && s_popup_index < 16)
        {
            uint32_t rgb = table[s_popup_index];
            ImGui::Text("%s: %d (0x%X)", _("Index"), s_popup_index, (unsigned)s_popup_index);
            ImGui::Text("RGB: 0x%06X", rgb & 0x00FFFFFFu);
            ImGui::Text("R=%u  G=%u  B=%u", (unsigned)((rgb >> 16) & 0xFFu), (unsigned)((rgb >> 8) & 0xFFu), (unsigned)((rgb) & 0xFFu));
        }
        ImGui::EndPopup();
    }

    if (!ui_kv_table_begin("gdg_palette")) return;
    char buf[64];

    ui_kv_row("PAL0-3");
    chip_tooltip(_("IGRB colors used for palette codes 0 to 3."), "regPAL0, regPAL1, regPAL2, regPAL3");
    snprintf(buf, sizeof(buf), "%u, %u, %u, %u", (unsigned)snap->regPAL0, (unsigned)snap->regPAL1, (unsigned)snap->regPAL2, (unsigned)snap->regPAL3);
    ui_kv_text(buf, false, &s_chg.pal, (uint64_t)pal[0] | ((uint64_t)pal[1] << 4) | ((uint64_t)pal[2] << 8) | ((uint64_t)pal[3] << 12));

    ui_kv_row("PALGRP");
    chip_tooltip(_("Palette group: which four codes of the 16-color mode go through PAL0-3."), "regPALGRP");
    snprintf(buf, sizeof(buf), "%u", (unsigned)snap->regPALGRP);
    ui_kv_text(buf, false, &s_chg.palgrp, snap->regPALGRP);

    const unsigned bor = snap->regBOR & 0x0Fu;
    ui_kv_row(_("Border"));
    chip_tooltip("BOR", "regBOR");
    snprintf(buf, sizeof(buf), "%u", bor);
    ui_kv_text(buf, false, &s_chg.bor, bor);
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    ui_hex_text(bor, 1, false);
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ui_px(2.0f));
    ImGui::ColorButton("##border_preview", rgb24_to_imvec4(table[bor]), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoAlpha,
                       ImVec2(floorf(ui_px(24.0f)), floorf(ui_px(14.0f))));
    ImGui::PopStyleVar();

    ui_kv_table_end();
}

/* ========================================================================
 * Vstupní bod
 * ====================================================================== */

/**
 * @brief Vykreslí tělo okna GDG State pro MZ-800.
 *
 * Volá se z `gdg_window.cpp` uvnitř otevřeného okna. Bez vedlejších účinků:
 * čte jen kopii z `gdg_mirror_snapshot()`.
 *
 * Pás DMD přes celou šířku, pod ním dva sloupce: vlevo RF / WF a HW scroll,
 * vpravo Palette (s okrajem) a společný oddíl Raster.
 */
void gdg_window_render_mz800(void)
{
    st_GDG_MIRROR_MZ800 snap;
    gdg_mirror_snapshot(&snap);
    if (ui_change_frame_gap(&s_last_frame)) memset(&s_chg, 0, sizeof(s_chg));

    render_dmd_band(&snap);

    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(floorf(ui_px(UI_GROUP_GAP * 0.75f)), 0.0f));
    if (ImGui::BeginTable("##gdg_columns", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX))
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        render_vramctrl_section(&snap);
        ui_gap(UI_GROUP_GAP);
        render_hwscroll_section(&snap);
        ImGui::TableSetColumnIndex(1);
        render_palette_section(&snap);
        ui_gap(UI_GROUP_GAP);
        gdg_window_render_raster(snap.cksw != 0 ? 1 : 0);
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
}

#endif /* MZARCH == 800 */
