/**
 * @file memext_map_window.cpp
 * @brief Konfigurační okno pro mapování banků MemExt na adresní prostor Z80
 *
 * 16 address pointů po 4 KB (0x0000-0xFFFF).
 * PEHU: 8 řádků tabulky (sudé address pointy, číslo 8 KB banky
 *       0x00-0x3F = hodnota OUT E7h, ne 4 KB raw banka z g_memext.map[])
 * Luftner: 16 řádků tabulky (4 KB banky, bit 7 = FLASH)
 *
 * Okno skládá sdílené prvky (ui-imgui/uikit): informační pás s tlačítkem
 * Refresh, tabulka s řádkem na banku a patička Cancel, Apply, OK.
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "main.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "libs/imgui/imgui.h"
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/auto_layout.h"

// Lokalizace
#include "i18n.h"

extern "C"
{
#include "emulator/hw-generic/memory/memext.h"
}

/** @brief Výchozí šířka okna v logických px (delší překlad ji zvětší). */
#define MEMEXT_MAP_WIN_W 480.0f
/** @brief Odhad výšky okna v logických px pro první umístění (okno má velikost podle obsahu). */
#define MEMEXT_MAP_WIN_H 480.0f
/** @brief Počet sloupců tabulky mapování. */
#define MEMEXT_MAP_COLUMNS 4
/** @brief Podíl šířky sloupce adres vůči ostatním sloupcům tabulky. */
#define MEMEXT_MAP_ADDR_WEIGHT 1.5f
/** @brief Počet řádků informačního pásu u modelu Peroutka & Hucik. */
#define MEMEXT_MAP_INFO_ROWS_PEHU 3
/** @brief Počet řádků informačního pásu u modelu Luftner (navíc řádek FLASH). */
#define MEMEXT_MAP_INFO_ROWS_LUFTNER 4

/**
 * @brief Editované hodnoty mapování - hodnoty zápisu OUT E7h pro address
 *        pointy 0..15.
 *
 * LUFTNER: 4 KB raw banka (bit 7 = FLASH). PEHU: číslo 8 KB banky
 * (0x00-0x3F), sudý a lichý point páru drží stejnou hodnotu; při Apply se
 * použijí jen sudé pointy (memext_map_request_process()).
 */
static uint8_t s_bank_values[MEMEXT_RAW_MAP_SIZE];

/** @brief true = s_bank_values je načtené pro aktuální otevření okna. */
static bool s_initialized = false;

/**
 * @brief Načte s_bank_values z aktuální mapy MemExt.
 *
 * Převod přes memext_map_get_out_values(): u PEHU g_memext.map[] drží
 * 4 KB raw banky (2n, 2n+1), editace a OUT E7h ale pracují s číslem
 * 8 KB banky n. Dřívější přímé kopírování map[i] dávalo u PEHU dvojnásobná
 * čísla a Apply bez úprav mapu rozházelo (2,3,6,7,...,30,31 místo 0..15).
 */
static void load_map_state(void) {
    memext_map_get_out_values(s_bank_values);
}

/**
 * @brief Aplikuje upravené mapování (tlačítka Apply a OK).
 *
 * Zápis g_memext.map[] a memory_reconnect_ram() (RAM ukazatele, MZ-800
 * fast-path CPU) smí provést jen emu vlákno - souběžně s ním probíhají
 * přístupy CPU do paměti i OUT E7h. Proto okno jen předá kopii
 * s_bank_values přes memext_map_request(); memext_map_pwrite() pro
 * address pointy (LUFTNER 0..15, PEHU jen sudé) zavolá emu vlákno při
 * nejbližší emulační události (v pauze do ~20 ms). Funguje s debuggerem
 * i bez něj (nepoužívá frontu dbgapi).
 *
 * Asynchronní: Refresh hned po Apply může ještě ukázat původní hodnoty.
 */
static void apply_map(void) {
    memext_map_request(s_bank_values);
}

/**
 * @brief Šířka tlačítka Refresh (ikona, mezera, popisek, okraje).
 * @param label Přeložený popisek.
 * @return Šířka v pixelech.
 */
static float refresh_button_width(const char *label) {
    return 2.0f * ui_px(UI_BUTTON_PAD_X) + ui_px(UI_ICON_SIZE) + ui_px(UI_ROW_GAP) + ceilf(ImGui::CalcTextSize(label, NULL, true).x);
}

/**
 * @brief Tlačítko Refresh s ikonou otočení vlevo od popisku.
 * @param label Přeložený popisek.
 * @param width Šířka tlačítka v pixelech (refresh_button_width()).
 * @return true = tlačítko bylo stisknuto.
 * @pre Uvnitř okna; kurzor je na levém horním rohu tlačítka.
 */
static bool refresh_button(const char *label, float width) {
    const float h = ui_px(UI_CONTROL_H);
    const bool pressed = ui_button_ex("##refresh", UI_BUTTON_DEFAULT, ImVec2(width, h), 0);
    const ImVec2 p = ImGui::GetItemRectMin();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float icon = ui_px(UI_ICON_SIZE);
    const ImU32 col = ui_col(UI_COL_TEXT);
    float x = p.x + ui_px(UI_BUTTON_PAD_X);
    if (ui_draw_icon(dl, ImVec2(floorf(x), floorf(p.y + (h - icon) * 0.5f)), icon, ICON_LC_ROTATE_CW, col)) {
        x += icon + ui_px(UI_ROW_GAP);
    } else {
        /* bez písma ikon: popisek na střed */
        x = p.x + (width - ImGui::CalcTextSize(label, NULL, true).x) * 0.5f;
    }
    dl->AddText(ImVec2(floorf(x), floorf(p.y + (h - ImGui::GetFontSize()) * 0.5f)), col, label, strstr(label, "##"));
    return pressed;
}

/**
 * @brief Vykreslí okno MemExt Map Settings.
 *
 * Při otevření načte hodnoty mapování přes memext_map_get_out_values().
 * Refresh je načte znovu, Apply je předá emu vláknu (memext_map_request()),
 * OK (i Enter) udělá totéž a okno zavře; Cancel, Esc a křížek okno zavřou
 * beze změny. Tabulka má řádek na banku: 8 u modelu Peroutka & Hucik
 * (hodnota platí pro oba address pointy páru), 16 u modelu Luftner
 * (hustší řádky, aby se okno vešlo na obrazovku).
 *
 * @param p_open Příznak otevření okna; při zavření se nastaví na false. Nesmí být NULL.
 * @pre UI vlákno, uvnitř snímku ImGui.
 */
extern "C" void imgui_memext_map_window(bool *p_open) {
    if (!*p_open)
        return;

    if (!s_initialized) {
        load_map_state();
        s_initialized = true;
    }

    const bool is_pehu = MEMEXT_TEST_TYPE_PEHU;
    const bool is_luftner = MEMEXT_TEST_TYPE_LUFTNER;
    const unsigned int max_bank = is_pehu ? MEMEXT_PEHU_MASK : 0xFF;
    /* počet address pointů na řádek tabulky */
    const int step = is_pehu ? 2 : 1;

    ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse;

    const st_UI_WINDOW_SPEC win_spec = { _("MemExt Map Settings"), "MemExt Map Settings##MemExt Map Settings", MEMEXT_MAP_WIN_W, MEMEXT_MAP_WIN_H,
                                         MEMEXT_MAP_WIN_W, 0.0f, flags, UI_WINDOW_PLACE_PORTRAIT, UI_WINDOW_KIND_FORM };
    if (ui_window_begin(&win_spec, p_open)) {
        bool do_ok = false;
        bool do_apply = false;
        bool do_cancel = ui_window_escape_pressed();

        /* Informační pás; tlačítko Refresh vpravo, svisle na střed pásu */
        {
            const int info_rows = is_pehu ? MEMEXT_MAP_INFO_ROWS_PEHU : MEMEXT_MAP_INFO_ROWS_LUFTNER;
            ImGui::PushFont(NULL, UI_FONT_SMALL);
            const float band_h = (float)info_rows * ceilf(ImGui::GetFontSize()) + (float)(info_rows - 1) * ui_px(UI_INFO_ROW_GAP);
            ImGui::PopFont();
            const float btn_h = ui_px(UI_CONTROL_H);
            const float area_h = (band_h > btn_h) ? band_h : btn_h;

            const ImVec2 band_pos = ImGui::GetCursorScreenPos();
            const float avail = floorf(ImGui::GetContentRegionAvail().x);
            const char *refresh = _L("Refresh");
            const float btn_w = refresh_button_width(refresh);
            ImGui::SetCursorScreenPos(ImVec2(band_pos.x + avail - btn_w, band_pos.y + floorf((area_h - btn_h) * 0.5f)));
            if (refresh_button(refresh, btn_w)) {
                load_map_state();
            }

            ImGui::SetCursorScreenPos(ImVec2(band_pos.x, band_pos.y + floorf((area_h - band_h) * 0.5f)));
            ImGui::BeginGroup();
            char banks[64];
            ui_info_row(_("Type"), is_pehu ? "Peroutka & Hucik" : "Luftner", false);
            ui_info_row(_("Bank size"), is_pehu ? "0x2000" : "0x1000", true);
            snprintf(banks, sizeof(banks), _("banks 0x%02X - 0x%02X"), 0x00, is_pehu ? 0x3F : 0x7F);
            ui_info_row("RAM 512 kB", banks, true);
            if (!is_pehu) {
                snprintf(banks, sizeof(banks), _("banks 0x%02X - 0x%02X"), 0x80, 0xFF);
                ui_info_row("FLASH 512 kB", banks, true);
            }
            ImGui::EndGroup();
            /* pás zabírá celou výšku plochy i tehdy, když je tlačítko vyšší než řádky */
            ImGui::SetCursorScreenPos(band_pos);
            ImGui::Dummy(ImVec2(1.0f, area_h));
        }

        /* Tabulka mapování: řádek na banku */
        ui_gap(UI_GROUP_GAP);
        /* 16 řádků modelu Luftner má hustou tabulku, aby se okno vešlo na obrazovku 1920 x 1080 i při měřítku 1,5 */
        if (ui_table_begin_ex("map", MEMEXT_MAP_COLUMNS, is_pehu ? UI_TABLE_ROW_H : UI_TABLE_ROW_DENSE_H)) {
            ImGui::TableSetupColumn(_("Address (hex)"), ImGuiTableColumnFlags_WidthStretch, MEMEXT_MAP_ADDR_WEIGHT);
            ImGui::TableSetupColumn(_("Bank (hex)"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn(_("Bank (dec)"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn(_("Memory"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ui_table_headers();

            for (int i = 0; i < MEMEXT_RAW_MAP_SIZE; i += step) {
                ui_table_row();
                ImGui::PushID(i);

                /* Adresa (sloupec říká hex: bez předpony) */
                ImGui::TableSetColumnIndex(0);
                char addr[24];
                snprintf(addr, sizeof(addr), "%X000 - %XFFF", i, i + step - 1);
                ui_table_text(addr, true, false);

                /* Banka hex a desítkově: dvě pole nad jednou hodnotou */
                unsigned int v = s_bank_values[i];
                bool changed = false;
                ImGui::TableSetColumnIndex(1);
                if (ui_hex_field("hex", &v, 2)) changed = true;
                ImGui::TableSetColumnIndex(2);
                if (ui_dec_field("dec", &v, max_bank)) changed = true;
                if (changed) {
                    if (v > max_bank) v = max_bank;
                    s_bank_values[i] = (uint8_t)v;
                    /* PEHU: párování - nastavit i lichý */
                    if (is_pehu && (i + 1 < MEMEXT_RAW_MAP_SIZE)) {
                        s_bank_values[i + 1] = s_bank_values[i];
                    }
                }

                /* Typ paměti */
                ImGui::TableSetColumnIndex(3);
                ui_table_text((is_luftner && (s_bank_values[i] & 0x80)) ? "FLASH" : "RAM", false, true);

                ImGui::PopID();
            }
            ui_table_end();
        }

        const char *buttons[] = { _L("Cancel"), _L("Apply"), _L("OK") };
        ui_dialog_footer_begin(NULL, buttons, 3);
        if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) do_cancel = true;
        if (ui_dialog_footer_button(buttons[1], UI_BUTTON_DEFAULT)) do_apply = true;
        if (ui_dialog_footer_button(buttons[2], UI_BUTTON_PRIMARY)) do_ok = true;
        ui_dialog_footer_end();

        if (do_ok) {
            apply_map();
            s_initialized = false;
            *p_open = false;
        } else if (do_apply) {
            apply_map();
        } else if (do_cancel) {
            s_initialized = false;
            *p_open = false;
        }
    }
    ui_window_end();

    /* Zavření křížkem - zahodit dočasný stav */
    if (!*p_open) {
        s_initialized = false;
    }
}
