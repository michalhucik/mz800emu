/**
 * @file ppi_window.cpp
 * @brief Debugger: okno stavu obvodu Intel 8255 (PPI 8255 State).
 *
 * Živý pohled na stav PPI, obnovovaný každý snímek, na třech záložkách:
 *  - Ports: pásy "Control word" (poslední řídicí slovo; ukazuje jen platný
 *    výklad podle D7: Mode Set, nebo Bit Set/Reset), "Port A" (sloupec
 *    klávesnice, povolení JOY1 a JOY2) a "Port C" (výstupy PC0 až PC3,
 *    vstup PC4; PC5 až PC7 se počítají až při čtení portu);
 *  - Keyboard matrix: mřížka 10 x 8 kláves v pohledu Combined / Physical /
 *    Virtual;
 *  - Autotype: stav automatického psaní virtuální klávesnice.
 *
 * Hodnota, která se od minulého snímku změnila, je UI_CHANGE_HOLD_S
 * jantarová. Řádky nesou lidské popisky; název pole struktury je v bublině.
 *
 * Bez vedlejších účinků: čte pole `g_pio8255` a zrcadlo `last_cw_byte` bez
 * zámku (jen skaláry); PC4 přes `pio8255_pc4_get()`, která vedlejší účinky
 * nemá a vrací hodnotu, jakou čte program (s CMT hackem mimo nahrávání
 * podvržený bit, jinak stav decku; čte `g_cmt` a `g_cmthack` bez zámku, jen
 * pro zobrazení). NEVOLÁ `pio8255_read()`, `pio8255_pa5_get()` ani jiné
 * funkce s vedlejšími účinky (vzorek CMT, čtení joysticku). Zbytek textu
 * Autotype kopíruje `replay_autotype_peek_rest()` pod zámkem jeho životnosti.
 *
 * Bajt pásu "Port C" se skládá ze zrcadel `signal_pc00` až `signal_pc03`
 * a z `pio8255_pc4_get()`: pole `g_pio8255.signal_PC` jádro po initu
 * nezapisuje (zůstává 0), viz zprávu dávky 6.
 *
 * License: GPLv3.
 */

#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "main.h"
#include "libs/sdlapp/sdlapp.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"

#include "mzarch/mzarch_config.h"
#include "hw-generic/pio8255/pio8255.h"
#include "emulator/replay.h"

#include "ui-imgui/debugger/chip_window_helpers.h"
#include "ui-imgui/debugger/ppi_window.h"

#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern "C"
{
    void imgui_ppi_state_window(bool *p_open);
}

/** @brief Logická šířka okna PPI 8255 State. */
#define PPI_WINDOW_W 760.0f
/** @brief Počet sloupců matice klávesnice. */
#define PPI_MATRIX_COLS 10
/** @brief Počet bitů (řádků) matice klávesnice. */
#define PPI_MATRIX_ROWS 8

/**
 * @brief Pohled na matici klávesnice 10 x 8.
 *
 * Combined = AND fyzické a virtuální matice (to, co dostane CPU čtením
 * portu B při daném sloupci PA0-3). Physical = jen `keyboard_matrix[]`
 * (klávesnice hostitele). Virtual = jen `vkbd_matrix[]` (autotype, VKBD).
 */
enum en_ppi_matrix_view
{
    PPI_MATRIX_COMBINED = 0, /**< AND obou matic */
    PPI_MATRIX_PHYSICAL = 1, /**< jen fyzická klávesnice */
    PPI_MATRIX_VIRTUAL = 2,  /**< jen virtuální klávesnice */
};

/**
 * @brief Paměť zvýraznění změn okna.
 *
 * Nuluje se, když se okno minulý snímek nekreslilo (po otevření začíná bez historie).
 */
static struct
{
    st_UI_CHANGE cw;        /**< řídicí slovo */
    st_UI_CHANGE pa;        /**< port A */
    st_UI_CHANGE pc;        /**< port C */
    st_UI_CHANGE col;       /**< pozice v textu Autotype */
    st_UI_CHANGE ret;       /**< kód matice */
    st_UI_CHANGE keydown;   /**< fáze stisku */
    st_UI_CHANGE kd_ms;     /**< doba stisku v ms */
    st_UI_CHANGE kd_ticks;  /**< doba stisku v taktech */
    st_UI_CHANGE ku_ms;     /**< mezera mezi stisky v ms */
    st_UI_CHANGE ku_ticks;  /**< mezera mezi stisky v taktech */
    st_UI_CHANGE start;     /**< začátek fáze */
} s_chg;

/** @brief Číslo snímku, ve kterém se okno naposledy kreslilo. */
static int s_last_frame = -100;
/** @brief Zvolený pohled na matici klávesnice (en_ppi_matrix_view); drží se po dobu běhu programu. */
static int s_matrix_view = (int)PPI_MATRIX_COMBINED;

/**
 * @brief Zkopíruje popisek bez části od "##" (tvar z _L() nebo msgid s příponou ID).
 * @param[out] buf  Výstup, vždy ukončený nulou.
 * @param      size Velikost výstupu v bajtech (> 0).
 * @param      text Vstupní text.
 */
static void ppi_plain_label(char *buf, size_t size, const char *text)
{
    const char *end = strstr(text, "##");
    size_t n = end ? (size_t)(end - text) : strlen(text);
    if (n >= size) n = size - 1;
    memcpy(buf, text, n);
    buf[n] = '\0';
}

/**
 * @brief Pás posledního řídicího slova: jen výklad platný podle D7.
 *
 * D7 = 1: Mode Set (D6-D5 mód skupiny A, D4 směr PA, D3 směr PC4-7,
 * D2 mód skupiny B, D1 směr PB, D0 směr PC0-3). D7 = 0: Bit Set/Reset
 * (D3-D1 číslo bitu portu C, D0 nastavit nebo nulovat). Pás má vždy šest
 * řádků dekódování, aby se s D7 neměnila jeho výška.
 */
static void ppi_render_control_word(void)
{
    const uint8_t cw = g_pio8255.last_cw_byte;
    const bool is_mode_set = (cw & 0x80) != 0;
    char buf[160];

    static const st_UI_BITFIELD fields_mode[] = {{7, 7, "SET"}, {6, 5, "A MODE"}, {4, 4, "PA"}, {3, 3, "PCH"},
                                                 {2, 2, "B"},   {1, 1, "PB"},     {0, 0, "PCL"}};
    static const st_UI_BITFIELD fields_bsr[] = {{7, 7, "BSR"}, {3, 1, "PC BIT"}, {0, 0, "S/R"}};

    ui_reg_band_begin(_("Control word"), _("last written"));
    ui_reg_band_value(cw, 8, &s_chg.cw);
    if (is_mode_set)
    {
        const unsigned group_a_mode = (cw >> 5) & 0x03;
        const unsigned group_b_mode = (cw >> 2) & 0x01;
        ui_reg_band_fields(fields_mode, 7);
        snprintf(buf, sizeof(buf), _("Group A mode: %u (%s)"), group_a_mode,
                 group_a_mode == 0 ? _("Mode 0 basic") : group_a_mode == 1 ? _("Mode 1 strobed") : _("Mode 2 bidirectional"));
        ui_reg_band_decode("D6-D5", buf, false);
        snprintf(buf, sizeof(buf), _("Port A dir: %s"), ((cw >> 4) & 1) ? _("input") : _("output"));
        ui_reg_band_decode("D4", buf, false);
        snprintf(buf, sizeof(buf), _("Port C upper (PC4-7) dir: %s"), ((cw >> 3) & 1) ? _("input") : _("output"));
        ui_reg_band_decode("D3", buf, false);
        snprintf(buf, sizeof(buf), _("Group B mode: %u (%s)"), group_b_mode, group_b_mode ? _("Mode 1 strobed") : _("Mode 0 basic"));
        ui_reg_band_decode("D2", buf, false);
        snprintf(buf, sizeof(buf), _("Port B dir: %s"), ((cw >> 1) & 1) ? _("input") : _("output"));
        ui_reg_band_decode("D1", buf, false);
        snprintf(buf, sizeof(buf), _("Port C lower (PC0-3) dir: %s"), (cw & 1) ? _("input") : _("output"));
        ui_reg_band_decode("D0", buf, false);
    }
    else
    {
        const unsigned bsr_bit = (cw >> 1) & 0x07;
        ui_reg_band_fields(fields_bsr, 3);
        ui_reg_band_decode("D7", _("Bit set/reset command"), false);
        snprintf(buf, sizeof(buf), _("PC bit select: %u (PC%u)"), bsr_bit, bsr_bit);
        ui_reg_band_decode("D3-D1", buf, false);
        snprintf(buf, sizeof(buf), _("Action: %s"), (cw & 1) ? _("SET (1)") : _("RESET (0)"));
        ui_reg_band_decode("D0", buf, false);
        /* stejná výška pásu jako u Mode Set */
        for (int i = 0; i < 3; i++) ui_reg_band_decode(NULL, "", false);
    }
    ui_reg_band_end();
    chip_tooltip(_("Last byte written to Control port (debug mirror - 8255 CW sequencer is not HW readable)."), "last_cw_byte");
}

/**
 * @brief Pás portu A: sloupec klávesnice a povolení joysticků.
 */
static void ppi_render_port_a(void)
{
    const uint8_t pa = (uint8_t)g_pio8255.signal_PA;
    char buf[160];
    static const st_UI_BITFIELD fields[] = {{5, 5, "J2"}, {4, 4, "J1"}, {3, 0, "KBD COLUMN"}};

    ui_reg_band_begin(_("Port A"), _("output"));
    ui_reg_band_value(pa, 8, &s_chg.pa);
    ui_reg_band_fields(fields, 3);
    snprintf(buf, sizeof(buf), "%s: %u", _("keyboard column (PA0-3)"), g_pio8255.signal_PA_keybord_column);
    ui_reg_band_decode("D3-D0", buf, false);
#if HAVE_JOY
    snprintf(buf, sizeof(buf), "%s: %u", _("JOY1 enable (active LOW)"), g_pio8255.signal_PA_joy1_enabled);
    ui_reg_band_decode("D4", buf, false);
    snprintf(buf, sizeof(buf), "%s: %u", _("JOY2 enable (active LOW)"), g_pio8255.signal_PA_joy2_enabled);
    ui_reg_band_decode("D5", buf, false);
#else
    snprintf(buf, sizeof(buf), "%s - %s", _("JOY1 enable"), _("not present on this arch"));
    ui_reg_band_decode("D4", buf, true);
    snprintf(buf, sizeof(buf), "%s - %s", _("JOY2 enable"), _("not present on this arch"));
    ui_reg_band_decode("D5", buf, true);
#endif
    ui_reg_band_decode("D7-D6", _("reserved"), true);
    ui_reg_band_end();
    chip_tooltip(_("Output port A (sampled keyboard column + JOY enables)."),
                 "signal_PA, signal_PA_keybord_column, signal_PA_joy1_enabled, signal_PA_joy2_enabled");
}

/**
 * @brief Pás portu C: výstupy PC0 až PC3, vstup PC4, vstupy PC5 až PC7 bez hodnoty.
 *
 * PC4 se bere z pio8255_pc4_get() (hodnota, jakou čte program). PC5 až PC7
 * jádro počítá až při čtení portu, zrcadlo je nenese: jejich buňky jsou
 * zašedlé a řádky bez hodnoty.
 */
static void ppi_render_port_c(void)
{
    const unsigned pc4 = (unsigned)pio8255_pc4_get() & 1u;
    /* bajt z jednotlivých zrcadel bitů; g_pio8255.signal_PC jádro po initu nezapisuje */
    const unsigned pc = (g_pio8255.signal_pc00 & 1u) | ((g_pio8255.signal_pc01 & 1u) << 1) | ((g_pio8255.signal_pc02 & 1u) << 2) |
                        ((g_pio8255.signal_pc03 & 1u) << 3) | (pc4 << 4);
    char buf[160];

    ui_reg_band_begin(_("Port C"), _("PC0-3 out, PC4-7 in"));
    ui_reg_band_value_ex(pc, 8, &s_chg.pc, NULL, 0xE0u);
#if MZARCH != 700
    snprintf(buf, sizeof(buf), "%s: %u", _("CTC0 audio mask"), g_pio8255.signal_pc00);
    ui_reg_band_decode("PC0 out", buf, false);
#else
    snprintf(buf, sizeof(buf), "%s (MZ-700)", _("CTC0 audio mask not present"));
    ui_reg_band_decode("PC0 out", buf, true);
#endif
    snprintf(buf, sizeof(buf), "%s: %u", _("CMT data out"), g_pio8255.signal_pc01);
    ui_reg_band_decode("PC1 out", buf, false);
    snprintf(buf, sizeof(buf), "%s: %u", _("CTC2 INT mask"), g_pio8255.signal_pc02);
    ui_reg_band_decode("PC2 out", buf, false);
    snprintf(buf, sizeof(buf), "%s: %u", _("CMT motor control"), g_pio8255.signal_pc03);
    ui_reg_band_decode("PC3 out", buf, false);
    ui_reg_band_decode_column();
    snprintf(buf, sizeof(buf), "%s: %u", _("CMT motor state"), pc4);
    ui_reg_band_decode("PC4 in", buf, false);
    ui_reg_band_decode("PC5 in", _("CMT data in"), true);
    ui_reg_band_decode("PC6 in", _("Cursor blink"), true);
    ui_reg_band_decode("PC7 in", "VBLN", true);
    ui_reg_band_note(_("PC5-PC7 are computed when the port is read."));
    ui_reg_band_end();
    {
        char tip[1024];
        snprintf(tip, sizeof(tip), "%s\n\nPC0: %s\nPC2: %s\nPC3: %s\nPC6: %s",
                 _("Port C raw output state (D0-D3 OUT, D4-D7 IN; D5-D7 computed on read)."), _("CTC0 audio mask (0 = mute, 1 = pass)"),
                 _("CTC2 INT mask (0 = blocked, 1 = enabled)"), _("CMT motor control (rising edge toggles)"),
                 _("Cursor blink NE556@OUT - computed on read"));
        chip_tooltip(tip, "signal_pc00, signal_pc01, signal_pc02, signal_pc03, pio8255_pc4_get()");
    }
}

/**
 * @brief Mřížka matice klávesnice: sloupce 0 až 9 vodorovně, bity 0 až 7 svisle.
 *
 * Stisknutá klávesa (bit = 0, aktivní v nule) je vyplněná buňka se značkou
 * uprostřed, uvolněná jen obrys: stav se liší výplní, ne jen barvou.
 *
 * @param mode Zdroj dat: AND obou matic, jen fyzická, nebo jen virtuální klávesnice.
 * @post Poslední položkou ImGui je celá mřížka.
 */
static void ppi_render_keyboard_matrix(en_ppi_matrix_view mode)
{
    ImGuiWindow *window = ImGui::GetCurrentWindow();
    if (window->SkipItems) return;
    ImDrawList *dl = window->DrawList;

    const float side = floorf(ui_px(UI_BIT_CELL));
    const float gap = floorf(ui_px(UI_BIT_CELL_GAP));
    const float pitch = side + gap;
    const float bw = ui_border_px();
    const float r = ui_px(UI_BIT_CELL_RADIUS);

    ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
    const float fs = ImGui::GetFontSize();
    const float label_w = ceilf(ImGui::CalcTextSize("bit").x) + floorf(ui_px(UI_ROW_GAP));
    const float head_h = ceilf(fs) + floorf(ui_px(4.0f));
    const ImVec2 pos(floorf(window->DC.CursorPos.x), floorf(window->DC.CursorPos.y));
    const ImVec2 size(label_w + (float)PPI_MATRIX_COLS * pitch - gap, head_h + (float)PPI_MATRIX_ROWS * pitch - gap);
    const ImRect bb(pos, ImVec2(pos.x + size.x, pos.y + size.y));
    ImGui::ItemSize(size);
    if (ImGui::ItemAdd(bb, 0))
    {
        const ImU32 col_label = ui_col(UI_COL_TEXT_SECONDARY);
        dl->AddText(pos, col_label, "bit");
        for (int col = 0; col < PPI_MATRIX_COLS; ++col)
        {
            char hdr[8];
            snprintf(hdr, sizeof(hdr), "%d", col);
            const float tw = ImGui::CalcTextSize(hdr).x;
            dl->AddText(ImVec2(floorf(pos.x + label_w + (float)col * pitch + (side - tw) * 0.5f), pos.y), col_label, hdr);
        }
        for (int bit = 0; bit < PPI_MATRIX_ROWS; ++bit)
        {
            const float y = pos.y + head_h + (float)bit * pitch;
            char lbl[8];
            snprintf(lbl, sizeof(lbl), "b%d", bit);
            dl->AddText(ImVec2(pos.x, floorf(y + (side - fs) * 0.5f)), col_label, lbl);
            for (int col = 0; col < PPI_MATRIX_COLS; ++col)
            {
                uint8_t value;
                switch (mode)
                {
                    case PPI_MATRIX_PHYSICAL:
                        value = g_pio8255.keyboard_matrix[col];
                        break;
                    case PPI_MATRIX_VIRTUAL:
                        value = g_pio8255.vkbd_matrix[col];
                        break;
                    case PPI_MATRIX_COMBINED:
                    default:
                        value = g_pio8255.keyboard_matrix[col] & g_pio8255.vkbd_matrix[col];
                        break;
                }
                const bool pressed = (value & (1u << bit)) == 0;
                const ImVec2 mn(pos.x + label_w + (float)col * pitch, y);
                const ImVec2 mx(mn.x + side, mn.y + side);
                if (pressed)
                {
                    dl->AddRectFilled(mn, mx, ui_col(UI_COL_SELECTED), r);
                    const float in = floorf(side * 0.3f);
                    dl->AddRectFilled(ImVec2(mn.x + in, mn.y + in), ImVec2(mx.x - in, mx.y - in), ui_col(UI_COL_GREEN), ui_px(2.0f));
                }
                dl->AddRect(ImVec2(mn.x + bw * 0.5f, mn.y + bw * 0.5f), ImVec2(mx.x - bw * 0.5f, mx.y - bw * 0.5f),
                            ui_col(pressed ? UI_COL_BORDER_STRONG : UI_COL_BORDER), r, 0, bw);
            }
        }
    }
    ImGui::PopFont();
}

/**
 * @brief Tělo záložky Keyboard matrix: přepínač pohledu, mřížka a legenda.
 */
static void ppi_render_matrix_tab(void)
{
    char l0[64], l1[64], l2[64];
    ppi_plain_label(l0, sizeof(l0), _("Combined###PPI_PB_VIEW_C"));
    ppi_plain_label(l1, sizeof(l1), _("Physical###PPI_PB_VIEW_P"));
    ppi_plain_label(l2, sizeof(l2), _("Virtual###PPI_PB_VIEW_V"));
    const char *labels[3] = {l0, l1, l2};

    ui_layout_push();
    ImGui::AlignTextToFramePadding();
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
    ImGui::TextUnformatted(_("View"));
    ImGui::PopStyleColor();
    ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    ImGui::SetNextItemWidth(ui_segmented_fit_width(labels, 3));
    ui_segmented("ppi_matrix_view", labels, 3, &s_matrix_view);
    {
        char tip[512];
        snprintf(tip, sizeof(tip), "%s: %s\n%s: %s\n%s: %s", l0, _("AND of physical and virtual matrix (what CPU actually reads)."), l1,
                 _("Physical keyboard matrix only (host keyboard)."), l2, _("Virtual keyboard matrix only (VKBD / autotype)."));
        ui_tooltip(tip);
    }
    ui_layout_pop();

    ui_gap(UI_ROW_GAP);
    if (s_matrix_view < PPI_MATRIX_COMBINED || s_matrix_view > PPI_MATRIX_VIRTUAL) s_matrix_view = PPI_MATRIX_COMBINED;
    ppi_render_keyboard_matrix((en_ppi_matrix_view)s_matrix_view);
    ui_tooltip(_("0 = key pressed, 1 = released (active LOW). Rows = bit 0..7, columns = PA0-3 selected column."));

    ui_gap(UI_ROW_GAP);
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(_("Filled cell = key pressed (bit = 0, active LOW), empty cell = released (bit = 1)."));
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

/**
 * @brief Tělo záložky Autotype: stav automatického psaní virtuální klávesnice.
 *
 * Hodnoty v taktech jsou v jádře 64bitové a vypisují se celé.
 */
static void ppi_render_autotype_tab(void)
{
    /* zbytek textu vlastní emulační vlákno a nahrazuje ho; kopie pod zámkem jeho životnosti */
    static char s_autotype_rest[256];
    char buf[320];

    if (!ui_kv_table_begin("ppi_autotype")) return;

    ui_kv_row(_("Remaining text"));
    chip_tooltip(NULL, "vkbd_autotype");
    if (replay_autotype_peek_rest(s_autotype_rest, sizeof(s_autotype_rest)))
    {
        snprintf(buf, sizeof(buf), "\"%s\"", s_autotype_rest);
        ui_kv_text(buf, false, NULL, 0);
    }
    else
    {
        ui_kv_text(_("(none)"), true, NULL, 0);
    }

    ui_kv_row(_("Text position"));
    chip_tooltip(_("Current column index into vkbd_autotype string."), "vkbd_autotype_col");
    snprintf(buf, sizeof(buf), "%d", g_pio8255.vkbd_autotype_col);
    ui_kv_text(buf, false, &s_chg.col, (uint64_t)(int64_t)g_pio8255.vkbd_autotype_col);

    ui_kv_row(_("Matrix code"));
    chip_tooltip(_("Last decoded matrix byte (column<<4 | bit)."), "vkbd_autotype_ret");
    {
        const uint8_t ret = g_pio8255.vkbd_autotype_ret;
        const bool changed = ui_change_update(&s_chg.ret, ret);
        ui_hex_text(ret, 2, changed);
        for (int i = 7; i >= 0; --i) buf[7 - i] = (ret & (1u << i)) ? '1' : '0';
        buf[8] = '\0';
        ImGui::SameLine(0.0f, ui_px(UI_CMP_COL_GAP));
        ui_kv_text(buf, true, NULL, 0);
    }

    ui_kv_row(_("Shift required"));
    chip_tooltip(_("Shift modifier required for current char."), "vkbd_autotype_ret_shift");
    ui_flag(g_pio8255.vkbd_autotype_ret_shift);

    ui_kv_row(_("Key-down phase"));
    chip_tooltip(_("Currently in key-down phase (vs. key-up gap)."), "vkbd_autotype_keydown");
    snprintf(buf, sizeof(buf), "%d", g_pio8255.vkbd_autotype_keydown);
    ui_kv_text(buf, false, &s_chg.keydown, (uint64_t)(int64_t)g_pio8255.vkbd_autotype_keydown);

    ui_kv_row(_("Key-down time (ms)"));
    chip_tooltip(NULL, "vkbd_autotype_kd_ms");
    snprintf(buf, sizeof(buf), "%.3f", g_pio8255.vkbd_autotype_kd_ms);
    ui_kv_text(buf, false, &s_chg.kd_ms, (uint64_t)(g_pio8255.vkbd_autotype_kd_ms * 1000.0));

    ui_kv_row(_("Key-down time (ticks)"));
    chip_tooltip(_("Key-down duration in gdgclk ticks."), "vkbd_autotype_kd_ticks");
    snprintf(buf, sizeof(buf), "%" PRIu64, g_pio8255.vkbd_autotype_kd_ticks);
    ui_kv_text(buf, false, &s_chg.kd_ticks, g_pio8255.vkbd_autotype_kd_ticks);

    ui_kv_row(_("Key-up gap (ms)"));
    chip_tooltip(NULL, "vkbd_autotype_ku_ms");
    snprintf(buf, sizeof(buf), "%.3f", g_pio8255.vkbd_autotype_ku_ms);
    ui_kv_text(buf, false, &s_chg.ku_ms, (uint64_t)(g_pio8255.vkbd_autotype_ku_ms * 1000.0));

    ui_kv_row(_("Key-up gap (ticks)"));
    chip_tooltip(_("Key-up gap duration in gdgclk ticks."), "vkbd_autotype_ku_ticks");
    snprintf(buf, sizeof(buf), "%" PRIu64, g_pio8255.vkbd_autotype_ku_ticks);
    ui_kv_text(buf, false, &s_chg.ku_ticks, g_pio8255.vkbd_autotype_ku_ticks);

    ui_kv_row(_("Phase start (ticks)"));
    chip_tooltip(_("Tick stamp of current phase start."), "vkbd_autotype_start_ticks");
    snprintf(buf, sizeof(buf), "%" PRIu64, g_pio8255.vkbd_autotype_start_ticks);
    ui_kv_text(buf, false, &s_chg.start, g_pio8255.vkbd_autotype_start_ticks);

    ui_kv_table_end();
}

/**
 * @brief Okno PPI 8255 State se záložkami Ports, Keyboard matrix a Autotype.
 *
 * Okno má pevnou šířku PPI_WINDOW_W a výšku podle největší záložky (při
 * přepnutí záložky rozměr nemění). Stabilní ID "PPIState" drží polohu okna
 * nezávisle na překladu titulku.
 *
 * @param p_open Příznak otevření okna; křížek a Esc ho nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
void imgui_ppi_state_window(bool *p_open)
{
    const st_UI_WINDOW_SPEC win_spec = { _("PPI 8255 State###PPIState"), "PPIState", PPI_WINDOW_W, 0.0f, PPI_WINDOW_W, 0.0f,
                                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_AlwaysAutoResize, UI_WINDOW_PLACE_PORTRAIT,
                                         UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open))
    {
        const bool do_close = ui_window_escape_pressed();
        if (ui_change_frame_gap(&s_last_frame)) memset(&s_chg, 0, sizeof(s_chg));

        if (ui_tabs_begin("ppi_tabs"))
        {
            if (ui_tab(_L("Ports")))
            {
                ui_tabs_body_begin("ports");
                ppi_render_control_word();
                ppi_render_port_a();
                ppi_render_port_c();
                ui_tabs_body_end();
            }
            if (ui_tab(_L("Keyboard matrix")))
            {
                ui_tabs_body_begin("matrix");
                ppi_render_matrix_tab();
                ui_tabs_body_end();
            }
            if (ui_tab(_L("Autotype")))
            {
                ui_tabs_body_begin("autotype");
                ppi_render_autotype_tab();
                ui_tabs_body_end();
            }
            ui_tabs_end();
        }

        if (do_close) *p_open = false;
    }
    ui_window_end();
}
