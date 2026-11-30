/**
 * @file gdg_window_mz1500.cpp
 * @brief Debugger: okno stavu GDG - tělo pro MZ-1500 (stav PCG).
 *
 * MZ-1500 se od MZ-700 liší programovatelným generátorem znaků (PCG).
 * Rozvržení:
 *   - pás DMD: dva bity (PRIORITY, MODE), vpravo mód (MZ-700, nebo vrstva
 *     PCG) a pořadí vrstev BPF / BFP;
 *   - levý sloupec: PCG bank mapping (která banka PCG je vidět pro CPU
 *     v D000-EFFF podle pole SPEC z `g_memory.map`; vykreslovač čte vždy
 *     všechny tři banky) a PCG usage (počet znakových pozic se zapnutou
 *     vrstvou PCG);
 *   - pravý sloupec: Palette (osm položek palety z portu 0xF1, živý obsah;
 *     paleta působí na výslednou barvu celé plochy obrazu, text i PCG)
 *     a společný oddíl Raster.
 *
 * Data jdou výhradně přes `gdg_mirror_snapshot()` (bez vedlejších účinků,
 * bez zámku).
 *
 * Okno vědomě neukazuje: obsah atributové RAM po pozicích a data vzorů PCG
 * (patří oknu Memory Map) ani okraj (MZ-1500 nemá port okraje).
 *
 * Soubor se překládá jen pro MZARCH == 1500.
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

#if MZARCH == 1500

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
#include "emulator/mzarch/mz1500/gdg/mz1500_gdg_mirror.h"
#include "emulator/display.h"
}

/* ========================================================================
 * Konstanty a tabulky textů
 * ====================================================================== */

/**
 * @brief Jména mapování oblasti D000-EFFF podle pole SPEC.
 *
 * Index = `pcg_spec_id` 0..4: 0 = nic (VRAM nebo RAM), 1 = CGROM, 2 až 4 = banky PCG 1 až 3.
 * Označené N_(); překládají se při kreslení.
 */
static const char *const c_spec_id_names[5] = {
    N_("none (VRAM / RAM)"), /* 0 */
    N_("CGROM"),             /* 1 */
    N_("PCG bank 1"),        /* 2 */
    N_("PCG bank 2"),        /* 3 */
    N_("PCG bank 3"),        /* 4 */
};

/** @brief Strana políčka barvy palety PCG v logických px. */
#define GDG_SWATCH 21.0f
/** @brief Mezera mezi políčky palety v logických px. */
#define GDG_SWATCH_GAP 2.0f

/**
 * @brief Paměť zvýraznění změn okna (hodnoty rastru se nezvýrazňují).
 *
 * Nuluje se, když se okno minulý snímek nekreslilo (po otevření začíná bez historie).
 */
static struct
{
    st_UI_CHANGE dmd;        /**< registr DMD */
    st_UI_CHANGE view;       /**< co vidí CPU v D000-EFFF */
    st_UI_CHANGE spec;       /**< SPEC id */
    st_UI_CHANGE bank_size;  /**< velikost banky PCG */
    st_UI_CHANGE bank_count; /**< počet bank PCG */
    st_UI_CHANGE cells;      /**< počet pozic s vrstvou PCG */
    st_UI_CHANGE palette;    /**< paleta PCG */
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
 * @brief Poznámka malým písmem vedlejší barvou, zalomená na šířku sloupce.
 * @param text Přeložený text.
 */
static void note_text(const char *text)
{
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

/* ========================================================================
 * Části okna
 * ====================================================================== */

/**
 * @brief Pás registru DMD: bit 0 (mód MZ-1500 s vrstvou PCG, nebo MZ-700) a bit 1 (pořadí vrstev).
 *
 * BPF = pozadí, PCG, popředí; BFP = pozadí, popředí, PCG.
 *
 * @param snap  Kopie stavu GDG.
 */
static void render_dmd_band(const st_GDG_MIRROR_MZ1500 *snap)
{
    static const char *const caps[2] = {"PRIORITY", "MODE"};
    char buf[160];

    ui_reg_band_begin("DMD", _("display mode"));
    ui_reg_band_value_ex(snap->regDMD & 0x03u, 2, &s_chg.dmd, caps, 0);
    ui_reg_band_decode(_("Mode"), snap->dmd_mode1500 ? _("MZ-1500 PCG overlay active") : _("MZ-700 compat (no PCG overlay)"), false);
    snprintf(buf, sizeof(buf), "%s: %s", _("Layer priority"),
             snap->dmd_pmode_bfp ? _("BFP (background -> foreground -> PCG)") : _("BPF (background -> PCG -> foreground)"));
    ui_reg_band_decode(NULL, buf, false);
    ui_reg_band_end();
    chip_tooltip(NULL, "regDMD, dmd_mode1500, dmd_pmode_bfp");
}

/**
 * @brief Oddíl PCG bank mapping: co je vidět pro CPU v oblasti D000-EFFF.
 *
 * Mapování platí jen při horní oblasti přepnuté na ROM / SPEC.
 *
 * @param snap  Kopie stavu GDG.
 */
static void render_pcg_mapping_section(const st_GDG_MIRROR_MZ1500 *snap)
{
    char buf[64];
    const unsigned spec = snap->pcg_spec_id;
    const char *spec_name = (spec < 5u) ? _(c_spec_id_names[spec]) : "?";

    ui_chip_section(_("PCG bank mapping"));
    if (ui_kv_table_begin("gdg_pcgmap"))
    {
        ui_kv_row(_("CPU view of D000-EFFF"));
        chip_tooltip(NULL, "pcg_spec_active, pcg_spec_id");
        ui_kv_text(snap->pcg_spec_active ? spec_name : _("VRAM / RAM (SPEC inactive)"), false, &s_chg.view,
                   snap->pcg_spec_active ? spec + 1u : 0u);

        ui_kv_row(_("SPEC id"));
        chip_tooltip(NULL, "pcg_spec_id");
        snprintf(buf, sizeof(buf), "%u", spec);
        ui_kv_text(buf, false, &s_chg.spec, spec);

        ui_kv_row(_("PCG bank size"));
        chip_tooltip(NULL, "pcg_bank_size");
        ui_hex_text(snap->pcg_bank_size, 4, ui_change_update(&s_chg.bank_size, snap->pcg_bank_size));
        ImGui::SameLine(0.0f, ui_px(4.0f));
        ui_kv_text("B", true, NULL, 0);

        ui_kv_row(_("PCG bank count"));
        chip_tooltip(NULL, "pcg_bank_count");
        snprintf(buf, sizeof(buf), "%u", snap->pcg_bank_count);
        ui_kv_text(buf, false, &s_chg.bank_count, snap->pcg_bank_count);
        ui_kv_table_end();
    }
    note_text(_("Note: SPEC mapping affects only CPU access."));
    note_text(_("GDG always reads all 3 PCG banks for rendering."));
    ui_gap(UI_GROUP_GAP);
}

/**
 * @brief Oddíl PCG usage: počet znakových pozic se zapnutou vrstvou PCG.
 *
 * Počítá se bit 3 (povolení PCG) v oblasti PCGHI atributové VRAM.
 *
 * @param snap  Kopie stavu GDG.
 */
static void render_pcg_usage_section(const st_GDG_MIRROR_MZ1500 *snap)
{
    char buf[64];
    ui_chip_section(_("PCG usage"));
    if (ui_kv_table_begin("gdg_pcguse"))
    {
        ui_kv_row(_("Cells with PCG overlay"));
        chip_tooltip(NULL, "pcg_active_cells");
        snprintf(buf, sizeof(buf), "%u / %u", snap->pcg_active_cells, 1024u);
        ui_kv_text(buf, false, &s_chg.cells, snap->pcg_active_cells);
        ui_kv_table_end();
    }
    if (snap->pcg_active_cells == 0u)
    {
        note_text(_("No PCG overlay in VRAM - app uses CGROM characters only."));
    }
    else if (snap->dmd_mode1500 == 0u)
    {
        note_text(_("PCG enable bits set in VRAM but DMD mode = MZ-700"));
        note_text(_("(PCG overlay is inactive in this frame)."));
    }
}

/**
 * @brief Barva 0 až 7 (hodnota položky palety) -> hodnota IGRB obrazu.
 *
 * Stejný převod jako c_MZ700_COLORMAP v mz1500_framebuffer.c (barva 0 =
 * černá, 1 až 7 = jasné barvy IGRB 9 až 15); políčko palety tak má barvu,
 * jakou má bod na obrazovce. Při změně převodu ve vykreslovači změnit i zde.
 */
static const uint8_t k_mz1500_color_to_igrb[8] = {0, 9, 10, 11, 12, 13, 14, 15};

/**
 * @brief Oddíl Palette: osm položek palety z portu 0xF1 (živý obsah).
 *
 * Paleta působí na výslednou barvu každého bodu plochy obrazu (popředí
 * a pozadí textu i body PCG, i při vypnuté vrstvě PCG); změřeno na stroji
 * 2026-11-30. Index 0 vrstvy PCG je průhledný (pod ním je vidět text);
 * položka 0 palety přitom dál barví text s barvou 0. Políčko má barvu
 * výsledného bodu: hodnota položky (barva 0 až 7) se převede na IGRB jako
 * ve vykreslovači (k_mz1500_color_to_igrb). Klik na políčko otevře bublinu
 * s indexem, barvou, IGRB a RGB.
 *
 * @param snap  Kopie stavu GDG.
 */
static void render_pcg_palette_section(const st_GDG_MIRROR_MZ1500 *snap)
{
    const uint32_t *table = current_color_table();
    /* index naposledy kliknutého políčka pro vyskakovací okno */
    static int s_popup_index = -1;

    ui_chip_section(_("Palette"));

    const float side = floorf(ui_px(GDG_SWATCH));
    const float gap = floorf(ui_px(GDG_SWATCH_GAP));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ui_px(2.0f));
    for (int idx = 0; idx < 8; ++idx)
    {
        const unsigned color = (unsigned)(snap->mode1500_color[idx] & 0x07);
        const unsigned igrb = k_mz1500_color_to_igrb[color];
        char btn_id[32];
        snprintf(btn_id, sizeof(btn_id), "##pcg_pal_%d", idx);
        if (idx > 0) ImGui::SameLine();
        if (ImGui::ColorButton(btn_id, rgb24_to_imvec4(table[igrb]), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoAlpha, ImVec2(side, side)))
        {
            s_popup_index = idx;
            ImGui::OpenPopup("##pcg_palette_popup");
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        {
            char tip[128];
            snprintf(tip, sizeof(tip), _("Palette entry %d -> color %u (IGRB %u)"), idx, color, igrb);
            ui_tooltip(tip);
        }
    }
    ImGui::PopStyleVar(2);
    ui_gap(UI_ROW_GAP * 0.5f);

    if (ImGui::BeginPopup("##pcg_palette_popup"))
    {
        if (s_popup_index >= 0 && s_popup_index < 8)
        {
            const unsigned color = (unsigned)(snap->mode1500_color[s_popup_index] & 0x07);
            const unsigned igrb = k_mz1500_color_to_igrb[color];
            uint32_t rgb = table[igrb];
            ImGui::Text("%s: %d", _("Palette entry"), s_popup_index);
            ImGui::Text("%s: %u", _("Color"), color);
            ImGui::Text("IGRB = %u (0x%X)", igrb, igrb);
            ImGui::Text("RGB: 0x%06X", rgb & 0x00FFFFFFu);
            ImGui::Text("R=%u  G=%u  B=%u", (unsigned)((rgb >> 16) & 0xFFu), (unsigned)((rgb >> 8) & 0xFFu), (unsigned)((rgb) & 0xFFu));
            if (s_popup_index == 0)
            {
                ImGui::Spacing();
                ImGui::TextUnformatted(_("Color 0 = transparent in PCG overlay logic"));
            }
        }
        ImGui::EndPopup();
    }

    if (ui_kv_table_begin("gdg_pcgpal"))
    {
        char buf[96];
        uint64_t packed = 0;
        for (int i = 0; i < 8; ++i) packed |= (uint64_t)(snap->mode1500_color[i] & 0xFF) << (8 * i);
        ui_kv_row(_("Palette entries"));
        chip_tooltip(NULL, "mode1500_color[0..7]");
        snprintf(buf, sizeof(buf), "%d, %d, %d, %d, %d, %d, %d, %d", snap->mode1500_color[0], snap->mode1500_color[1], snap->mode1500_color[2],
                 snap->mode1500_color[3], snap->mode1500_color[4], snap->mode1500_color[5], snap->mode1500_color[6], snap->mode1500_color[7]);
        ui_kv_text(buf, false, &s_chg.palette, packed);
        ui_kv_table_end();
    }
}

/* ========================================================================
 * Vstupní bod
 * ====================================================================== */

/**
 * @brief Vykreslí tělo okna GDG State pro MZ-1500.
 *
 * Volá se z `gdg_window.cpp` uvnitř otevřeného okna. Bez vedlejších účinků:
 * čte jen kopii z `gdg_mirror_snapshot()`.
 *
 * Pás DMD přes celou šířku, pod ním dva sloupce: vlevo PCG bank mapping
 * a PCG usage, vpravo Palette a společný oddíl Raster.
 */
void gdg_window_render_mz1500(void)
{
    st_GDG_MIRROR_MZ1500 snap;
    gdg_mirror_snapshot(&snap);
    if (ui_change_frame_gap(&s_last_frame)) memset(&s_chg, 0, sizeof(s_chg));

    render_dmd_band(&snap);

    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(floorf(ui_px(UI_GROUP_GAP * 0.75f)), 0.0f));
    if (ImGui::BeginTable("##gdg_columns", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX))
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        render_pcg_mapping_section(&snap);
        render_pcg_usage_section(&snap);
        ImGui::TableSetColumnIndex(1);
        render_pcg_palette_section(&snap);
        ui_gap(UI_GROUP_GAP);
        gdg_window_render_raster(-1);
        ImGui::EndTable();
    }
    ImGui::PopStyleVar();
}

#endif /* MZARCH == 1500 */
