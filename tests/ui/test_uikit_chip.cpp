/**
 * @file   test_uikit_chip.cpp
 * @brief  Testy sdílených prvků oken stavu čipu (src/ui-imgui/uikit/ui_chip).
 *
 * Bez okna SDL a bez rendereru: kontext ImGui jen počítá rozvržení
 * (uc_context_create()). Geometrie se čte z testovacích funkcí prvků
 * (ui_chip_test_*()) a z obdélníků položek ImGui. Čas zvýraznění změny se
 * vnucuje přes ui_change_test_set_time(), testy na nic nečekají. Písma se
 * berou z MZTEST_UI_RES_DIR; bez nich testy běží s vestavěným písmem.
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"

extern "C" {
#include "unity.h"
}

/** @brief Šířka testovacího okna v logických px. */
#define UC_WIN_W 640.0f

/** @brief Dvojice složek měřítka UI, ve kterých se geometrie ověřuje. */
static const struct {
    float monitor; /**< měřítko monitoru */
    int percent;   /**< ruční měřítko v procentech */
} k_scales[] = {{1.0f, 100}, {1.75f, 100}, {1.0f, 75}, {1.75f, 150}};

/** @brief Počet položek k_scales. */
#define UC_SCALE_COUNT ((int)(sizeof(k_scales) / sizeof(k_scales[0])))

static void uc_context_destroy(ImGuiContext *ctx);

/** @brief Příprava před testem (rozhraní Unity): měřítko UI 1,0 a čas zvýraznění z ImGui. */
void setUp(void)
{
    ui_scale_set_monitor(1.0f);
    ui_scale_set_user_percent(UI_SCALE_USER_DEFAULT);
    ui_change_test_set_time(-1.0);
}

/** @brief Úklid po testu (rozhraní Unity): zruší kontext ImGui, který po sobě nechal neúspěšný test. */
void tearDown(void)
{
    ui_change_test_set_time(-1.0);
    if (ImGui::GetCurrentContext()) uc_context_destroy(ImGui::GetCurrentContext());
}

/**
 * @brief Vytvoří kontext ImGui bez okna a bez rendereru s písmy aplikace.
 * @return Vytvořený kontext (je aktuální); ruší ho uc_context_destroy().
 */
static ImGuiContext *uc_context_create(void)
{
    ImGuiContext *ctx = ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = NULL;
    io.DisplaySize = ImVec2(4000.0f, 3000.0f);
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ui_fonts_load(io.Fonts, MZTEST_UI_RES_DIR);
    ui_scale_apply_to_imgui();
    return ctx;
}

/**
 * @brief Zruší kontext z uc_context_create().
 * @param ctx Kontext; textury atlasu se označí za zrušené (renderer neexistuje).
 */
static void uc_context_destroy(ImGuiContext *ctx)
{
    for (ImTextureData *tex : ImGui::GetPlatformIO().Textures) {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
    ui_fonts_load(NULL, NULL);
    ImGui::DestroyContext(ctx);
}

/**
 * @brief Nastaví měřítko UI a přenese ho do ImGui.
 * @param index Index do k_scales.
 * @pre Mimo snímek ImGui.
 */
static void uc_set_scale(int index)
{
    ui_scale_set_monitor(k_scales[index].monitor);
    ui_scale_set_user_percent(k_scales[index].percent);
    ui_scale_apply_to_imgui();
}

/**
 * @brief Jeden snímek s testovacím oknem šířky UC_WIN_W, jehož obsah kreslí @p draw.
 * @param draw Funkce bez parametrů volaná uvnitř okna.
 */
template <typename F> static void uc_frame(F draw)
{
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(20.0f, 20.0f));
    ImGui::SetNextWindowSize(ImVec2(ui_px(UC_WIN_W), ui_px(900.0f)));
    ImGui::Begin("Chip###uc_win", NULL, ImGuiWindowFlags_NoSavedSettings);
    draw();
    ImGui::End();
    ImGui::EndFrame();
}

/** @brief Převede čtveřici (x0, y0, x1, y1) na obdélník. */
static ImRect uc_rect4(const ImVec4 &v)
{
    return ImRect(v.x, v.y, v.z, v.w);
}

/** @brief Obdélník poslední položky ImGui. */
static ImRect uc_item_rect(void)
{
    return ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
}

/**
 * @brief Zvýraznění změny: první hodnota není změna, změna zvýrazní, po UI_CHANGE_HOLD_S zhasne, maska nese
 *        jen změněné bity.
 */
static void test_change_hold(void)
{
    st_UI_CHANGE c;
    memset(&c, 0, sizeof(c));

    ui_change_test_set_time(10.0);
    TEST_ASSERT_FALSE(ui_change_update(&c, 0x36));
    TEST_ASSERT_TRUE(c.seen);
    TEST_ASSERT_EQUAL_UINT64(0, ui_change_mask(&c, c.last, c.prev));

    /* stejná hodnota později: stále bez zvýraznění */
    ui_change_test_set_time(11.0);
    TEST_ASSERT_FALSE(ui_change_update(&c, 0x36));

    /* změna bitů 0 a 6 */
    ui_change_test_set_time(12.0);
    TEST_ASSERT_TRUE(ui_change_update(&c, 0x77));
    TEST_ASSERT_EQUAL_UINT64(0x41, ui_change_mask(&c, c.last, c.prev));

    /* těsně před koncem doby stále svítí, i když se hodnota už nemění */
    ui_change_test_set_time(12.0 + UI_CHANGE_HOLD_S - 0.01);
    TEST_ASSERT_TRUE(ui_change_update(&c, 0x77));
    TEST_ASSERT_EQUAL_UINT64(0x41, ui_change_mask(&c, c.last, c.prev));

    /* po uplynutí doby zhasne a maska je prázdná */
    ui_change_test_set_time(12.0 + UI_CHANGE_HOLD_S + 0.01);
    TEST_ASSERT_FALSE(ui_change_update(&c, 0x77));
    TEST_ASSERT_EQUAL_UINT64(0, ui_change_mask(&c, c.last, c.prev));

    /* další změna: maska jen z poslední změny */
    ui_change_test_set_time(20.0);
    TEST_ASSERT_TRUE(ui_change_update(&c, 0x76));
    TEST_ASSERT_EQUAL_UINT64(0x01, ui_change_mask(&c, c.last, c.prev));

    /* vynulovaná paměť začíná bez historie */
    memset(&c, 0, sizeof(c));
    TEST_ASSERT_FALSE(ui_change_update(&c, 0x01));

    /* bez paměti se nezvýrazňuje */
    TEST_ASSERT_FALSE(ui_change_update(NULL, 5));
    TEST_ASSERT_EQUAL_UINT64(0, ui_change_mask(NULL, 5, 4));
}

/**
 * @brief Zvýraznění jen po klidu: hodnota měněná častěji než jednou za UI_CHANGE_QUIET_S po prvním bliknutí
 *        zůstává bez zvýraznění; po klidu další změna zvýrazní znovu.
 */
static void test_change_quiet(void)
{
    st_UI_CHANGE c;
    memset(&c, 0, sizeof(c));

    ui_change_test_set_time(100.0);
    TEST_ASSERT_FALSE(ui_change_update(&c, 0));

    /* ojedinělá změna po klidu svítí právě UI_CHANGE_HOLD_S */
    ui_change_test_set_time(105.0);
    TEST_ASSERT_TRUE(ui_change_update(&c, 1));
    ui_change_test_set_time(105.0 + UI_CHANGE_HOLD_S - 0.01);
    TEST_ASSERT_TRUE(ui_change_update(&c, 1));
    ui_change_test_set_time(105.0 + UI_CHANGE_HOLD_S + 0.01);
    TEST_ASSERT_FALSE(ui_change_update(&c, 1));

    /* změny každých 20 ms po dobu 3 s: svítí nejvýš prvních UI_CHANGE_HOLD_S, pak trvale ne */
    const double t0 = 110.0;
    uint64_t v = 1;
    int lit_late = 0, lit_early = 0;
    for (int i = 0; i < 150; i++) {
        const double dt = 0.02 * i;
        ui_change_test_set_time(t0 + dt);
        const bool lit = ui_change_update(&c, ++v);
        if (dt >= UI_CHANGE_HOLD_S) {
            if (lit) lit_late++;
            if (ui_change_mask(&c, c.last, c.prev) != 0) lit_late++;
        } else if (lit) {
            lit_early++;
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(lit_early > 0, "the first change after quiet must light up");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, lit_late, "value changing every 20 ms must not stay highlighted");

    /* změna dřív než po UI_CHANGE_QUIET_S od poslední změny nezvýrazní */
    const double t_last = t0 + 0.02 * 149;
    const double t_q = t_last + UI_CHANGE_QUIET_S - 0.05;
    ui_change_test_set_time(t_q);
    TEST_ASSERT_FALSE(ui_change_update(&c, ++v));

    /* po UI_CHANGE_QUIET_S klidu další změna zvýrazní */
    ui_change_test_set_time(t_q + UI_CHANGE_QUIET_S + 0.01);
    TEST_ASSERT_FALSE(ui_change_update(&c, v));
    TEST_ASSERT_TRUE(ui_change_update(&c, v ^ 0x10));
    TEST_ASSERT_EQUAL_UINT64(0x10, ui_change_mask(&c, c.last, c.prev));
    v ^= 0x10;

    /* změna během zvýraznění ho neprodlouží */
    ui_change_test_set_time(t_q + UI_CHANGE_QUIET_S + 0.01 + UI_CHANGE_HOLD_S - 0.1);
    TEST_ASSERT_TRUE(ui_change_update(&c, ++v));
    ui_change_test_set_time(t_q + UI_CHANGE_QUIET_S + 0.01 + UI_CHANGE_HOLD_S + 0.01);
    TEST_ASSERT_FALSE(ui_change_update(&c, v));
}

/**
 * @brief Začátek pozorování je neklid: hodnota měněná každých 20 ms hned od prvního vzorku nezesvětlí vůbec.
 *
 * Před S39 se první změna po vynulování paměti brala jako změna po klidu
 * a hodnota po otevření okna 0,5 s svítila.
 */
static void test_change_busy_from_first_sample(void)
{
    st_UI_CHANGE c;
    memset(&c, 0, sizeof(c));
    const double t0 = 50.0;
    uint64_t v = 7;
    int lit = 0;
    for (int i = 0; i < 100; i++) {
        ui_change_test_set_time(t0 + 0.02 * i);
        if (ui_change_update(&c, v++)) lit++;
        if (ui_change_mask(&c, c.last, c.prev) != 0) lit++;
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, lit, "a value changing every 20 ms since the first sample must never light up");
}

/**
 * @brief Hodnota stabilní aspoň UI_CHANGE_QUIET_S od prvního vzorku a pak změněná zesvětlí na UI_CHANGE_HOLD_S.
 */
static void test_change_after_quiet_from_first_sample(void)
{
    st_UI_CHANGE c;
    memset(&c, 0, sizeof(c));
    ui_change_test_set_time(30.0);
    TEST_ASSERT_FALSE(ui_change_update(&c, 0x10));
    ui_change_test_set_time(30.0 + UI_CHANGE_QUIET_S * 0.5);
    TEST_ASSERT_FALSE(ui_change_update(&c, 0x10));
    const double t = 30.0 + UI_CHANGE_QUIET_S + 0.01;
    ui_change_test_set_time(t);
    TEST_ASSERT_TRUE_MESSAGE(ui_change_update(&c, 0x12), "a change after quiet since the first sample lights up");
    TEST_ASSERT_EQUAL_UINT64(0x02, ui_change_mask(&c, c.last, c.prev));
    ui_change_test_set_time(t + UI_CHANGE_HOLD_S - 0.01);
    TEST_ASSERT_TRUE(ui_change_update(&c, 0x12));
    ui_change_test_set_time(t + UI_CHANGE_HOLD_S + 0.01);
    TEST_ASSERT_FALSE(ui_change_update(&c, 0x12));
}

/**
 * @brief Změna dřív než UI_CHANGE_QUIET_S po prvním vzorku nezesvětlí (minulost před otevřením okna je neznámá).
 */
static void test_change_soon_after_first_sample(void)
{
    st_UI_CHANGE c;
    memset(&c, 0, sizeof(c));
    ui_change_test_set_time(40.0);
    TEST_ASSERT_FALSE(ui_change_update(&c, 1));
    ui_change_test_set_time(40.0 + UI_CHANGE_QUIET_S - 0.05);
    TEST_ASSERT_FALSE_MESSAGE(ui_change_update(&c, 2), "a change within the quiet time after the first sample must not light up");
    TEST_ASSERT_EQUAL_UINT64(0, ui_change_mask(&c, c.last, c.prev));
    /* klid se počítá od této změny: další změna až po UI_CHANGE_QUIET_S zesvětlí */
    ui_change_test_set_time(40.0 + UI_CHANGE_QUIET_S - 0.05 + UI_CHANGE_QUIET_S + 0.01);
    TEST_ASSERT_TRUE(ui_change_update(&c, 3));
}

/**
 * @brief Paměť, kterou okno několik snímků nevolalo (skrytá záložka), začíná po návratu pozorování znovu.
 *
 * Záložka okna čipu se při otevření okna jednou změří (paměti dostanou
 * první vzorek) a pak se nekreslí, dokud ji uživatel nevybere. Hodnota,
 * která se mezitím změnila, nesmí po přepnutí záložky zesvětlit; změna po
 * klidu od návratu ano.
 */
static void test_change_restarts_after_unseen_frames(void)
{
    ImGuiContext *ctx = uc_context_create();
    st_UI_CHANGE c;
    memset(&c, 0, sizeof(c));
    bool lit = false;
    double t = 60.0;
    ui_change_test_set_time(t);
    uc_frame([&]() { lit = ui_change_update(&c, 0x01); });
    TEST_ASSERT_FALSE(lit);
    /* záložka skrytá: 10 snímků bez volání */
    for (int i = 0; i < 10; i++) {
        t += 0.2;
        ui_change_test_set_time(t);
        uc_frame([&]() {});
    }
    /* návrat na záložku s jinou hodnotou */
    t += 0.02;
    ui_change_test_set_time(t);
    uc_frame([&]() { lit = ui_change_update(&c, 0x03); });
    TEST_ASSERT_FALSE_MESSAGE(lit, "a value seen again after unseen frames must not light up");
    /* souvislé kreslení: hodnota stabilní po návratu, pak změna po klidu zesvětlí */
    for (int i = 0; i < 40; i++) {
        t += 0.02;
        ui_change_test_set_time(t);
        uc_frame([&]() { lit = ui_change_update(&c, 0x03); });
        TEST_ASSERT_FALSE(lit);
    }
    t += 0.02;
    ui_change_test_set_time(t);
    uc_frame([&]() { lit = ui_change_update(&c, 0x07); });
    TEST_ASSERT_TRUE_MESSAGE(lit, "a change after quiet while the value is drawn every frame lights up");
    uc_context_destroy(ctx);
}

/** @brief Okno, které se minulý snímek nekreslilo, hlásí mezeru; souvislé kreslení ne. */
static void test_change_frame_gap(void)
{
    ImGuiContext *ctx = uc_context_create();
    int last = -100;
    bool gap[4] = {false, false, false, false};
    uc_frame([&]() { gap[0] = ui_change_frame_gap(&last); });
    uc_frame([&]() { gap[1] = ui_change_frame_gap(&last); });
    uc_frame([&]() {});
    uc_frame([&]() { gap[2] = ui_change_frame_gap(&last); });
    uc_frame([&]() { gap[3] = ui_change_frame_gap(&last); });
    TEST_ASSERT_TRUE(gap[0]);
    TEST_ASSERT_FALSE(gap[1]);
    TEST_ASSERT_TRUE(gap[2]);
    TEST_ASSERT_FALSE(gap[3]);
    uc_context_destroy(ctx);
}

/** @brief Osm buněk bitů je stejně širokých, bit 7 je vlevo a buňky mají stranu UI_BIT_CELL, ve čtyřech měřítkách. */
static void test_bit_cells_geometry(void)
{
    ImGuiContext *ctx = uc_context_create();
    for (int s = 0; s < UC_SCALE_COUNT; s++) {
        uc_set_scale(s);
        ImRect cell[8], item;
        auto draw = [&]() {
            ui_bit_cells(0xA5, 8, NULL, 0);
            item = uc_item_rect();
            for (int b = 0; b < 8; b++) cell[b] = uc_rect4(ui_chip_test_cell_rect(b));
        };
        uc_frame(draw);
        uc_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        const float side = floorf(ui_px(UI_BIT_CELL));
        for (int b = 0; b < 8; b++) {
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(side, cell[b].GetWidth(), msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(side, cell[b].GetHeight(), msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(cell[0].Min.y, cell[b].Min.y, msg);
            /* celé pixely */
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(floorf(cell[b].Min.x), cell[b].Min.x, msg);
        }
        /* bit 7 vlevo, stejná rozteč */
        const float pitch = cell[6].Min.x - cell[7].Min.x;
        TEST_ASSERT_TRUE_MESSAGE(pitch >= side, msg);
        for (int b = 6; b >= 0; b--) TEST_ASSERT_EQUAL_FLOAT_MESSAGE(pitch, cell[b].Min.x - cell[b + 1].Min.x, msg);
        /* položka obepíná celou řadu */
        TEST_ASSERT_TRUE_MESSAGE(item.Min.x <= cell[7].Min.x + 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(item.Max.x >= cell[0].Max.x - 0.5f, msg);
    }
    uc_context_destroy(ctx);
}

/** @brief Hex hodnoty a buňky všech řádků seznamu registrů mají stejné levé hrany; řádky jdou pod sebou. */
static void test_reg_list_columns(void)
{
    ImGuiContext *ctx = uc_context_create();
    for (int s = 0; s < UC_SCALE_COUNT; s++) {
        uc_set_scale(s);
        ImRect hex[4], cell7[4], cell0[4], name[4];
        bool opened = false;
        float right = 0.0f;
        auto draw = [&]() {
            static const struct {
                const char *name;
                unsigned value;
                const char *note;
            } rows[4] = {{"Control byte (last written)", 0x07, "Interrupt control word with a long note that does not fit"},
                         {"I/O select", 0xFF, "1 = input"},
                         {"Data output", 0x00, NULL},
                         {"Int", 0xEF, "0 = monitored"}};
            right = ImGui::GetCursorScreenPos().x + floorf(ImGui::GetContentRegionAvail().x);
            opened = ui_reg_list_begin("regs");
            if (!opened) return;
            for (int i = 0; i < 4; i++) {
                ui_reg_list_row(rows[i].name, rows[i].value, 8, rows[i].note, NULL);
                name[i] = uc_item_rect();
                hex[i] = uc_rect4(ui_chip_test_hex_rect());
                cell7[i] = uc_rect4(ui_chip_test_cell_rect(7));
                cell0[i] = uc_rect4(ui_chip_test_cell_rect(0));
            }
            ui_reg_list_end();
        };
        uc_frame(draw);
        uc_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(opened, msg);
        TEST_ASSERT_TRUE_MESSAGE(hex[0].GetWidth() > 0.0f, msg);
        for (int i = 1; i < 4; i++) {
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(hex[0].Min.x, hex[i].Min.x, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(cell7[0].Min.x, cell7[i].Min.x, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(cell0[0].Min.x, cell0[i].Min.x, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(name[0].Min.x, name[i].Min.x, msg);
            /* řádky jdou pod sebou */
            TEST_ASSERT_TRUE_MESSAGE(cell7[i].Min.y > cell7[i - 1].Max.y, msg);
        }
        /* pořadí sloupců: jméno, hex, buňky; nic nepřesahuje pravý okraj obsahu */
        TEST_ASSERT_TRUE_MESSAGE(name[0].Max.x <= hex[0].Min.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(hex[0].Max.x <= cell7[0].Min.x, msg);
        TEST_ASSERT_TRUE_MESSAGE(cell0[0].Max.x <= right + 0.5f, msg);
    }
    uc_context_destroy(ctx);
}

/** @brief Hodnoty ve sloupci porovnávací tabulky sdílejí levou hranu; sloupce jsou stejně široké a řádky navazují. */
static void test_cmp_table_columns(void)
{
    ImGuiContext *ctx = uc_context_create();
    for (int s = 0; s < UC_SCALE_COUNT; s++) {
        uc_set_scale(s);
        ImRect cell[4][3], name[4];
        bool opened = false;
        float right = 0.0f;
        auto draw = [&]() {
            static const char *cols[] = {"CTC0", "CTC1", "CTC2"};
            static const char *names[4] = {"OUT", "Mode", "Counter", "Scheduled event (ticks)"};
            right = ImGui::GetCursorScreenPos().x + floorf(ImGui::GetContentRegionAvail().x);
            opened = ui_cmp_table_begin("cmp", cols, 3);
            if (!opened) return;
            for (int r = 0; r < 4; r++) {
                if (r == 2) ui_cmp_divider();
                ui_cmp_row(names[r]);
                name[r] = uc_item_rect();
                for (int c = 0; c < 3; c++) {
                    if (r == 0) ui_cmp_cell_flag(c == 0, NULL);
                    else if (r == 1) ui_cmp_cell_text(c == 1 ? "Mode 1 Hardware retriggerable one-shot" : "Mode 3", false, NULL, 0);
                    else if (r == 2) ui_cmp_cell_hexdec(0x01A4u + (unsigned)c * 1000u, 4, NULL);
                    else ui_cmp_cell_text(c == 2 ? "inactive" : "7412", c == 2, NULL, 0);
                    cell[r][c] = uc_rect4(ui_chip_test_cmp_cell_rect());
                }
            }
            ui_cmp_table_end();
        };
        uc_frame(draw);
        uc_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(opened, msg);
        TEST_ASSERT_TRUE_MESSAGE(cell[0][0].GetWidth() > 0.0f, msg);
        for (int c = 0; c < 3; c++) {
            for (int r = 1; r < 4; r++) TEST_ASSERT_EQUAL_FLOAT_MESSAGE(cell[0][c].Min.x, cell[r][c].Min.x, msg);
        }
        /* stejná rozteč sloupců, sloupce jdou zleva doprava za sloupcem jmen */
        const float pitch = cell[0][1].Min.x - cell[0][0].Min.x;
        TEST_ASSERT_TRUE_MESSAGE(pitch > 0.0f, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, pitch, cell[0][2].Min.x - cell[0][1].Min.x, msg);
        for (int r = 0; r < 4; r++) {
            TEST_ASSERT_TRUE_MESSAGE(name[r].Max.x <= cell[r][0].Min.x, msg);
            /* text buňky nepřesahuje do dalšího sloupce ani za pravý okraj */
            TEST_ASSERT_TRUE_MESSAGE(cell[r][0].Max.x <= cell[r][1].Min.x, msg);
            TEST_ASSERT_TRUE_MESSAGE(cell[r][1].Max.x <= cell[r][2].Min.x, msg);
            TEST_ASSERT_TRUE_MESSAGE(cell[r][2].Max.x <= right + 0.5f, msg);
        }
        for (int r = 1; r < 4; r++) TEST_ASSERT_EQUAL_FLOAT_MESSAGE(name[0].Min.x, name[r].Min.x, msg);
        /* řádky mají výšku UI_CMP_ROW_H */
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, ui_px(UI_CMP_ROW_H), cell[1][0].Min.y - cell[0][0].Min.y, msg);
    }
    uc_context_destroy(ctx);
}

/**
 * @brief Buňky porovnávací tabulky dávky 7: registr (hex a osm malých buněk se společnými hranami), hex s textem
 *        a cesta zkrácená uprostřed; nic nepřesahuje do dalšího sloupce.
 */
static void test_cmp_cell_reg_hex_path(void)
{
    ImGuiContext *ctx = uc_context_create();
    for (int s = 0; s < UC_SCALE_COUNT; s++) {
        uc_set_scale(s);
        ImRect cells[2][2][8], hex[2][2], col[2], hex_cell[2], path_cell[2];
        bool opened = false;
        auto draw = [&]() {
            static const char *cols[] = {"Channel A", "Channel B"};
            opened = ui_cmp_table_begin("cmp7", cols, 2);
            if (!opened) return;
            for (int r = 0; r < 2; r++) {
                ui_cmp_row(r == 0 ? "WR0" : "RR2");
                for (int c = 0; c < 2; c++) {
                    ui_cmp_cell_reg(r == 0 ? 0xC1u : 0x05u, 8, NULL);
                    hex[r][c] = uc_rect4(ui_chip_test_hex_rect());
                    for (int b = 0; b < 8; b++) cells[r][c][b] = uc_rect4(ui_chip_test_cell_rect(b));
                    if (r == 0) col[c] = uc_item_rect();
                }
            }
            ui_cmp_row("Last command");
            for (int c = 0; c < 2; c++) {
                ui_cmp_cell_hex(0x20u, 2, c == 0 ? "SECTOR_READ" : "A very long command name that cannot fit into the column", false, NULL);
                hex_cell[c] = uc_rect4(ui_chip_test_cmp_cell_rect());
            }
            ui_cmp_row("File");
            for (int c = 0; c < 2; c++) {
                ui_cmp_cell_path(c == 0 ? "a.dsk" : "C:/a/very/long/directory/name/that/does/not/fit/into/one/column/of/the/table/cpm-system-disk.dsk", false);
                path_cell[c] = uc_rect4(ui_chip_test_cmp_cell_rect());
            }
            ui_cmp_table_end();
        };
        uc_frame(draw);
        uc_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(opened, msg);
        const float side = floorf(ui_px(UI_CMP_BIT_CELL));
        for (int r = 0; r < 2; r++) {
            for (int c = 0; c < 2; c++) {
                /* hex na levé hraně sloupce, buňky za ním, bit 7 vlevo, stejná strana */
                TEST_ASSERT_TRUE_MESSAGE(hex[r][c].GetWidth() > 0.0f, msg);
                TEST_ASSERT_EQUAL_FLOAT_MESSAGE(col[c].Min.x, hex[r][c].Min.x, msg);
                TEST_ASSERT_TRUE_MESSAGE(hex[r][c].Max.x <= cells[r][c][7].Min.x, msg);
                for (int b = 0; b < 8; b++) {
                    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(side, cells[r][c][b].GetWidth(), msg);
                    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(side, cells[r][c][b].GetHeight(), msg);
                    if (b > 0) TEST_ASSERT_TRUE_MESSAGE(cells[r][c][b].Max.x <= cells[r][c][b - 1].Min.x, msg);
                    /* řádky sdílejí hrany buněk */
                    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(cells[0][c][b].Min.x, cells[r][c][b].Min.x, msg);
                }
                TEST_ASSERT_TRUE_MESSAGE(cells[r][c][0].Max.x <= col[c].Max.x + 0.5f, msg);
            }
            TEST_ASSERT_TRUE_MESSAGE(cells[r][0][0].Max.x <= col[1].Min.x, msg);
        }
        for (int c = 0; c < 2; c++) {
            TEST_ASSERT_TRUE_MESSAGE(hex_cell[c].GetWidth() > 0.0f, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(col[c].Min.x, hex_cell[c].Min.x, msg);
            TEST_ASSERT_TRUE_MESSAGE(hex_cell[c].Max.x <= col[c].Max.x + 0.5f, msg);
            TEST_ASSERT_TRUE_MESSAGE(path_cell[c].GetWidth() > 0.0f, msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(col[c].Min.x, path_cell[c].Min.x, msg);
            TEST_ASSERT_TRUE_MESSAGE(path_cell[c].Max.x <= col[c].Max.x + 0.5f, msg);
        }
        /* dlouhá cesta se zkrátila uprostřed: začátek i konec zůstaly */
        const char *shown = ui_widgets_test_path_text();
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(shown, "..."), msg);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, strncmp(shown, "C:/", 3), msg);
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(shown, ".dsk"), msg);
    }
    uc_context_destroy(ctx);
}

/** @brief Dvojice pruhu údajů s hex hodnotou zabírá místo a další dvojice leží vpravo od ní. */
static void test_strip_hex(void)
{
    ImGuiContext *ctx = uc_context_create();
    for (int s = 0; s < UC_SCALE_COUNT; s++) {
        uc_set_scale(s);
        ImRect a, b;
        auto draw = [&]() {
            ui_strip_begin();
            ui_strip_hex("Sector count", 0x01u, 2, NULL);
            a = uc_item_rect();
            ui_strip_hex("Cylinder", 0x1234u, 4, NULL);
            b = uc_item_rect();
            ui_strip_end();
        };
        uc_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(a.GetWidth() > 0.0f, msg);
        TEST_ASSERT_TRUE_MESSAGE(b.GetWidth() > a.GetWidth() * 0.5f, msg);
        TEST_ASSERT_TRUE_MESSAGE(a.Max.x < b.Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(a.Min.y, b.Min.y, msg);
    }
    uc_context_destroy(ctx);
}

/**
 * @brief Bublina ui_tooltip() nad položkou nechá zásobník písem volajícího beze změny.
 *
 * Řádek tabulky "jméno hodnota" drží po dobu kreslení hodnoty vložené
 * písmo; bublina nad jménem řádku ho nesmí vyjmout ani nechat písmo navíc.
 * Kontrola chyb ImGui se v testu jen zapisuje (bez assertu), aby se chyba
 * projevila měřitelně: změnou hloubky zásobníku písem.
 */
static void test_tooltip_keeps_font_stack(void)
{
    ImGuiContext *ctx = uc_context_create();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigErrorRecoveryEnableAssert = false;
    io.ConfigErrorRecoveryEnableTooltip = false;
    ImGui::GetStyle().HoverStationaryDelay = 0.0f;
    ImGui::GetStyle().HoverDelayShort = 0.0f;
    ImGui::GetStyle().HoverDelayNormal = 0.0f;
    TEST_ASSERT_NOT_NULL_MESSAGE(ui_font_text(), "the test needs the application fonts");

    ImRect item;
    int depth_before = -1, depth_after = -1;
    bool hovered = false;
    ImFont *font_after = NULL;
    auto draw = [&]() {
        ImGui::PushFont(ui_font_mono(), UI_CHIP_FONT);
        ui_flag(true);
        item = uc_item_rect();
        depth_before = GImGui->FontStack.Size;
        hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
        ui_tooltip("Bytes remaining in R/W transfer (0 = idle)");
        depth_after = GImGui->FontStack.Size;
        font_after = ImGui::GetFont();
        ImGui::PopFont();
    };
    uc_frame(draw);
    /* ukazatel myši doprostřed položky a několik snímků, aby se bublina ukázala */
    for (int i = 0; i < 6; i++) {
        io.AddMousePosEvent((item.Min.x + item.Max.x) * 0.5f, (item.Min.y + item.Max.y) * 0.5f);
        uc_frame(draw);
    }
    TEST_ASSERT_TRUE_MESSAGE(hovered, "the item must be hovered so that the tooltip is shown");
    TEST_ASSERT_EQUAL_INT_MESSAGE(depth_before, depth_after, "ui_tooltip() must leave the font stack as it was");
    TEST_ASSERT_TRUE_MESSAGE(font_after == ui_font_mono(), "the caller's font must stay current after ui_tooltip()");
    uc_context_destroy(ctx);
}

/** @brief Hodnoty tabulky "jméno hodnota" sdílejí levou hranu a prvky hodnoty leží na ní. */
static void test_kv_table_value_edge(void)
{
    ImGuiContext *ctx = uc_context_create();
    for (int s = 0; s < UC_SCALE_COUNT; s++) {
        uc_set_scale(s);
        float vx[3] = {0.0f, 0.0f, 0.0f};
        ImRect item[3], name[3];
        bool opened = false;
        auto draw = [&]() {
            opened = ui_kv_table_begin("kv");
            if (!opened) return;
            ui_kv_row("Mode");
            name[0] = uc_item_rect();
            vx[0] = ui_chip_test_kv_value_x();
            ui_kv_text("Mode 3 - Control", false, NULL, 0);
            item[0] = uc_item_rect();
            ui_kv_row("Last condition result");
            name[1] = uc_item_rect();
            vx[1] = ui_chip_test_kv_value_x();
            ui_flag(true);
            item[1] = uc_item_rect();
            ui_kv_row("SSA");
            name[2] = uc_item_rect();
            vx[2] = ui_chip_test_kv_value_x();
            ui_hex_text(0x1F40, 4, false);
            item[2] = uc_item_rect();
            ui_kv_table_end();
        };
        uc_frame(draw);
        uc_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        TEST_ASSERT_TRUE_MESSAGE(opened, msg);
        TEST_ASSERT_TRUE_MESSAGE(vx[0] > name[1].Max.x, msg);
        for (int i = 0; i < 3; i++) {
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(vx[0], vx[i], msg);
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(vx[0], item[i].Min.x, msg);
            TEST_ASSERT_TRUE_MESSAGE(item[i].GetWidth() > 0.0f, msg);
        }
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, ui_px(UI_CMP_ROW_H), name[1].Min.y - name[0].Min.y, msg);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1.0f, ui_px(UI_CMP_ROW_H), name[2].Min.y - name[1].Min.y, msg);
    }
    uc_context_destroy(ctx);
}

/** @brief Pás registru: buňky stejně široké s bitem 7 vlevo, hex vlevo od buněk, dva pásy sdílejí hrany hex a buněk. */
static void test_reg_band_layout(void)
{
    ImGuiContext *ctx = uc_context_create();
    for (int s = 0; s < UC_SCALE_COUNT; s++) {
        uc_set_scale(s);
        ImRect hex[2], c7[2], c0[2], band[2];
        float right = 0.0f, left = 0.0f;
        auto draw = [&]() {
            static const st_UI_BITFIELD fields[] = {{7, 6, "SC"}, {5, 4, "RL"}, {3, 1, "MODE"}, {0, 0, "BCD"}};
            left = ImGui::GetCursorScreenPos().x;
            right = left + floorf(ImGui::GetContentRegionAvail().x);
            for (int i = 0; i < 2; i++) {
                const float y0 = ImGui::GetCursorScreenPos().y;
                ui_reg_band_begin(i ? "Port C" : "Control word", i ? "PC0-3 out, PC4-7 in" : "last written");
                ui_reg_band_value(0x36, 8, NULL);
                if (!i) ui_reg_band_fields(fields, 4);
                ui_reg_band_decode("SC", "Counter 0", false);
                ui_reg_band_decode("RL", "LSB + MSB", false);
                ui_reg_band_end();
                hex[i] = uc_rect4(ui_chip_test_hex_rect());
                c7[i] = uc_rect4(ui_chip_test_cell_rect(7));
                c0[i] = uc_rect4(ui_chip_test_cell_rect(0));
                band[i] = ImRect(left, y0, right, ImGui::GetCursorScreenPos().y);
            }
        };
        uc_frame(draw);
        uc_frame(draw);
        char msg[48];
        snprintf(msg, sizeof(msg), "scale %.3f", (double)ui_scale_get());
        const float side = floorf(ui_px(UI_BIT_CELL));
        for (int i = 0; i < 2; i++) {
            TEST_ASSERT_EQUAL_FLOAT_MESSAGE(side, c7[i].GetWidth(), msg);
            TEST_ASSERT_TRUE_MESSAGE(c7[i].Min.x < c0[i].Min.x, msg);
            TEST_ASSERT_TRUE_MESSAGE(hex[i].Max.x <= c7[i].Min.x, msg);
            TEST_ASSERT_TRUE_MESSAGE(hex[i].Min.x > left, msg);
            TEST_ASSERT_TRUE_MESSAGE(c0[i].Max.x < right, msg);
            /* buňky leží uvnitř pásu */
            TEST_ASSERT_TRUE_MESSAGE(c7[i].Min.y > band[i].Min.y, msg);
            TEST_ASSERT_TRUE_MESSAGE(c7[i].Max.y < band[i].Max.y, msg);
        }
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(hex[0].Min.x, hex[1].Min.x, msg);
        TEST_ASSERT_EQUAL_FLOAT_MESSAGE(c7[0].Min.x, c7[1].Min.x, msg);
        /* pás s poli bitů je vyšší než pás bez nich */
        TEST_ASSERT_TRUE_MESSAGE(band[0].GetHeight() > band[1].GetHeight(), msg);
    }
    uc_context_destroy(ctx);
}

/**
 * @brief Vstupní bod testu.
 * @return Počet neúspěšných testů (0 = vše prošlo).
 */
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_change_hold);
    RUN_TEST(test_change_quiet);
    RUN_TEST(test_change_busy_from_first_sample);
    RUN_TEST(test_change_after_quiet_from_first_sample);
    RUN_TEST(test_change_soon_after_first_sample);
    RUN_TEST(test_change_restarts_after_unseen_frames);
    RUN_TEST(test_change_frame_gap);
    RUN_TEST(test_bit_cells_geometry);
    RUN_TEST(test_reg_list_columns);
    RUN_TEST(test_cmp_table_columns);
    RUN_TEST(test_cmp_cell_reg_hex_path);
    RUN_TEST(test_strip_hex);
    RUN_TEST(test_tooltip_keeps_font_stack);
    RUN_TEST(test_kv_table_value_edge);
    RUN_TEST(test_reg_band_layout);
    return UNITY_END();
}
