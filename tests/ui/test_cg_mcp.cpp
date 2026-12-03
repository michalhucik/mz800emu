/**
 * @file   test_cg_mcp.cpp
 * @brief  Testy vrstvy okna Character Generator pro nástroje MCP: nástroje stavu stroje
 *         (skutečné jádro MZ-800, snímky MZ-700 složené ručně).
 *
 * Ověřuje rozlišení zdroje (`auto`, zdroj, který stroj nemá), čtení znaků (data, příznak
 * Differs proti CG-ROM, použití na obrazovce a buňky znaku včetně posunu začátku řádku, ASCII),
 * surový region s levým bodem v bitu 7 a u konce paměti, arch (obraz shodný s exportem okna,
 * jedna sada, sady vedle sebe), mapu obrazovky (DMD 08h, 00h, 0Ch, výřez se zvětšením)
 * a vykonání bez kontextu ImGui. Nástroje okna: stav a všechny volby nastavení, chybný výběr
 * nenastaví nic, výběr přes hranici sad (pod sebou i vedle sebe) s jedním krokem undo, chybná
 * akce nezmění stav okna, otevření zavřeného okna jen při úspěchu, minulost historie, soubory
 * exportu a Save as ROM s `force`, souborový dialog okna (a dialog jiného okna) a zmrazení
 * (chybný `set` se zmrazením nezmění volby, zmrazení ani snímek okna); opakovaný výčet regionů
 * (volání MCP nespotřebuje pokus okna); modál Export jménem;
 * Save characters a Load characters (binární data s pořadím bitů, arch PNG tam a zpět, chyby
 * souboru a voleb, minulost historie, zmrazení).
 *
 * @par Licence:
 * GNU General Public License v3 (GPLv3)
 *
 * Copyright (C) 2026 Michal Hucik <hucik@ordoz.com>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "libs/igfd/ImGuiFileDialog.h"
#include "libs/imgui/imgui.h"

#include "mztest.h"
#include "unity.h"

#include "emulator/debugger/cg/cg_glyph.h"
#include "emulator/debugger/cg/cg_screen.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/hw-generic/memory/memext.h"
#include "emulator/mcp/mcp_cg.h"

#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/cg/cg_view_mcp.h"
#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "ui-imgui/debugger/cg/cg_window.h"

#include "cg_test_util.h"

void setUp(void)
{
    cw_test_setup();
}

void tearDown(void)
{
    cw_test_teardown();
}

/**
 * @brief Nové volání nástroje stavu (na haldě, jako v dispatch).
 * @param op  Operace.
 * @param src Zdroj (MCP_CG_SRC_AUTO nebo en_CG_SOURCE).
 * @return Volání; uvolní t_free().
 */
static st_MCP_CG_CALL *t_call(en_MCP_CG_OP op, int src)
{
    st_MCP_CG_CALL *c = g_new0(st_MCP_CG_CALL, 1);
    c->op = op;
    c->src.source = src;
    c->sheet.width = 32;
    c->sheet.scale = 1;
    c->sheet.ink = 7;
    c->screen.cols = 40;
    c->screen.rows = 25;
    c->screen.scale = 1;
    return c;
}

/** @brief Uvolní volání i obraz. */
static void t_free(st_MCP_CG_CALL *c)
{
    free(c->rgba);
    g_free(c);
}

/** @brief Vykoná volání nad snímkem @p snap; ověří, že okno se nemá otevírat ani zavírat. */
static void t_run(st_MCP_CG_CALL *c, const st_CG_SNAPSHOT *snap)
{
    int open_req = 7;
    cg_view_mcp_run(c, NULL, snap, true, &open_req);
    TEST_ASSERT_EQUAL_INT(-1, open_req);
}

/**
 * @brief Vykoná volání cestou háčku lepidla (čerstvý snímek se surovým zdrojem z `c->src`).
 * @return Čerstvý snímek, nad kterým volání proběhlo.
 */
static const st_CG_SNAPSHOT *t_mcp(st_MCP_CG_CALL *c)
{
    cg_window_test_mcp(c);
    return cg_window_test_mcp_snap();
}

/** @brief `auto` při DMD 08h = CG-RAM; zdroj karty PCG-700 na MZ-800 = SOURCE_ABSENT se seznamem. */
static void test_source_info(void)
{
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_SOURCE_INFO, MCP_CG_SRC_AUTO);
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_INT(CG_MACHINE_MZ800, c->info.machine);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGRAM, c->info.source);
    TEST_ASSERT_TRUE(c->info.writable);
    TEST_ASSERT_EQUAL_UINT(4096, c->info.bytes);
    TEST_ASSERT_EQUAL_UINT(2, c->info.sets);
    TEST_ASSERT_EQUAL_UINT(256, c->info.per_set);
    TEST_ASSERT_EQUAL_UINT(0, c->info.first_code);
    TEST_ASSERT_FALSE(c->info.bit7_left);
    TEST_ASSERT_TRUE(c->info.rom_comparable);
    TEST_ASSERT_EQUAL_INT((int)REGION_KIND_CGRAM_700, c->info.region_kind);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGRAM, c->info.screen_source);
    TEST_ASSERT_EQUAL_UINT8(8, c->info.dmd);
    TEST_ASSERT_FALSE(c->info.picture_mode);
    TEST_ASSERT_NULL(c->rgba);
    t_free(c);

    c = t_call(MCP_CG_OP_SOURCE_INFO, CG_SOURCE_PCG700_RAM);
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_SOURCE_ABSENT, c->result);
    TEST_ASSERT_EQUAL_STRING("pcg700_ram", c->detail);
    TEST_ASSERT_EQUAL_STRING("cgram, cgrom, region", c->detail2);
    t_free(c);

    c = t_call(MCP_CG_OP_SOURCE_INFO, CG_SOURCE_CGROM);
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGROM, c->info.source);
    TEST_ASSERT_FALSE(c->info.rom_comparable);
    t_free(c);
}

/**
 * @brief Čtení CG-RAM: data, Differs jen u změněného znaku, použití a buňky znaku, posun začátku
 *        řádku, ASCII.
 */
static void test_chars_read(void)
{
    static const uint8_t pat[8] = {0x18, 0x24, 0x42, 0x7E, 0x42, 0x42, 0x42, 0x00};
    cw_core_cgram_set(0x800u + 0x41u * 8u, pat, 8); /* znak 41h sady 2 se liší od CG-ROM */
    cw_core_text_set(40, 0x41, 0x71);
    cw_core_text_set(41, 0x41, 0x71);
    cw_core_text_set(497, 0x41, 0x71);
    cw_core_text_set(0, 0x05, 0xF1); /* sada 2 (bit 7 atributu) */

    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_CHARS_READ, CG_SOURCE_CGRAM);
    const st_CG_SNAPSHOT *sn = t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_MEMORY(sn->src[CG_SOURCE_CGRAM].data, c->read.data, 4096);
    TEST_ASSERT_EQUAL_MEMORY(pat, &c->read.data[(256 + 0x41) * 8], 8);
    TEST_ASSERT_TRUE(c->read.differs_known);
    unsigned n_diff = 0;
    for (unsigned i = 0; i < 512; i++)
        if (c->read.flags[i] & CG_F_DIFFERS) n_diff++;
    TEST_ASSERT_EQUAL_UINT(1, n_diff);
    TEST_ASSERT_TRUE(c->read.flags[321] & CG_F_DIFFERS);
    TEST_ASSERT_TRUE(c->read.use_known);
    TEST_ASSERT_EQUAL_UINT16(3, c->read.use[0x41]);
    TEST_ASSERT_TRUE(c->read.flags[0x41] & CG_F_USED);
    TEST_ASSERT_EQUAL_UINT16(1, c->read.use[256 + 5]);
    TEST_ASSERT_EQUAL_UINT16(0x41, c->read.cell_char[40]);
    TEST_ASSERT_EQUAL_UINT16(0x41, c->read.cell_char[497]);
    TEST_ASSERT_EQUAL_UINT16(256 + 5, c->read.cell_char[0]);
    TEST_ASSERT_EQUAL_INT16(0x41, c->read.ascii[1]); /* display kód 01h = 'A' (EU) */
    t_free(c);

    /* čítač adresy řádku 25 na řádku 0: buňka 24 řádku 0 leží na offsetu (1000 + 24) mod 1024 = 0 */
    cw_core_row_addr(0, 25);
    c = t_call(MCP_CG_OP_CHARS_READ, CG_SOURCE_CGRAM);
    t_mcp(c);
    TEST_ASSERT_EQUAL_UINT16(256 + 5, c->read.cell_char[24]);
    TEST_ASSERT_EQUAL_UINT16(0x41, c->read.cell_char[40]);
    t_free(c);
}

/**
 * @brief Surový region z požadavku MCP s levým bodem v bitu 7 a u konce paměti: pořadí bitů,
 *        příznaky neznámé, délka; volby surového zdroje okna se nepoužijí ani nezmění.
 */
static void test_chars_read_region(void)
{
    st_CG_VIEW_OPTS *o = cg_view_ui_opts();
    o->raw_kind = (int)REGION_KIND_RAM; /* volby okna: jiný region, jiný posun, jiné pořadí */
    o->raw_offset = 0x20;
    o->raw_bit7 = 0;
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_CHARS_READ, CG_SOURCE_RAW);
    c->src.region_kind = (int)REGION_KIND_LOGICAL;
    c->src.region_sub_id = 0;
    c->src.region_offset = 0x1000;
    c->src.region_bit7 = true;
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT((int)REGION_KIND_RAM, o->raw_kind);
    TEST_ASSERT_EQUAL_INT(0x20, o->raw_offset);
    TEST_ASSERT_EQUAL_INT((int)REGION_KIND_RAM, cg_window_test_fill()->src[CG_SOURCE_RAW].region_kind);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_INT((int)REGION_KIND_LOGICAL, c->info.region_kind);
    TEST_ASSERT_TRUE(c->info.bit7_left);
    TEST_ASSERT_EQUAL_UINT(1, c->info.sets);
    TEST_ASSERT_EQUAL_UINT(0x1000, c->info.region_offset);
    TEST_ASSERT_FALSE(c->read.differs_known);
    TEST_ASSERT_FALSE(c->read.use_known);
    TEST_ASSERT_EQUAL_UINT16(MCP_CG_NO_CHAR, c->read.cell_char[0]);
    TEST_ASSERT_TRUE(c->info.region_name[0] != 0);
    t_free(c);

    c = t_call(MCP_CG_OP_CHARS_READ, CG_SOURCE_RAW);
    c->src.region_kind = (int)REGION_KIND_LOGICAL;
    c->src.region_offset = 0xFFFF - 99; /* 100 bajtů do konce regionu: 12 celých znaků */
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_UINT(96, c->info.bytes);
    TEST_ASSERT_EQUAL_UINT(12, c->info.per_set);
    t_free(c);

    /* region, který sestava nemá: SOURCE_UNAVAILABLE (bez regionu) a nejvýš jeden výčet na volání */
    for (int i = 0; i < 3; i++) {
        const unsigned before = cg_window_test_lookups();
        c = t_call(MCP_CG_OP_CHARS_READ, CG_SOURCE_RAW);
        c->src.region_kind = (int)REGION_KIND_DEVICE;
        c->src.region_sub_id = 999;
        t_mcp(c);
        TEST_ASSERT_EQUAL_INT(MCP_CG_SOURCE_UNAVAILABLE, c->result);
        TEST_ASSERT_EQUAL_INT(MCP_CG_UNAVAIL_NO_REGION, c->detail_code);
        TEST_ASSERT_LESS_OR_EQUAL_UINT(before + 1u, cg_window_test_lookups());
        t_free(c);
    }
}

/** @brief Arch: obraz shodný se skládáním exportu okna; jedna sada; sady vedle sebe; mřížka. */
static void test_sheet(void)
{
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_SHEET, CG_SOURCE_CGRAM);
    const st_CG_SNAPSHOT *sn = t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_UINT(256, c->rgba_w);
    TEST_ASSERT_EQUAL_UINT(128, c->rgba_h);
    TEST_ASSERT_EQUAL_UINT(32, c->sheet_out.cols);
    TEST_ASSERT_EQUAL_UINT(16, c->sheet_out.rows);
    TEST_ASSERT_EQUAL_UINT(512, c->sheet_out.chars);
    /* totéž skládání, jaké dělá export okna (cv_export_encode()) */
    const st_CG_SOURCE_INFO *s = &sn->src[CG_SOURCE_CGRAM];
    const st_CG_FONT f = {s->data, 512, s->order};
    const st_CG_SHEET sh = {2, 256, 32, CG_SETS_STACKED};
    uint8_t ink[4], paper[4];
    cg_glyph_color_rgba(sn->color_rgb, 7, ink);
    cg_glyph_color_rgba(sn->color_rgb, 0, paper);
    static uint8_t ref[256 * 128 * 4];
    TEST_ASSERT_TRUE(cg_export_compose(&f, &sh, 0, 0, 32, 16, ink, paper, 1, false, ref, sizeof(ref)));
    TEST_ASSERT_EQUAL_MEMORY(ref, c->rgba, sizeof(ref));
    t_free(c);

    c = t_call(MCP_CG_OP_SHEET, CG_SOURCE_CGRAM);
    c->sheet.set = 2;
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_UINT(256, c->rgba_w);
    TEST_ASSERT_EQUAL_UINT(64, c->rgba_h);
    TEST_ASSERT_EQUAL_INT16(256, c->sheet_out.pos_char[0]);
    TEST_ASSERT_EQUAL_INT16(511, c->sheet_out.pos_char[255]);
    t_free(c);

    c = t_call(MCP_CG_OP_SHEET, CG_SOURCE_CGRAM);
    c->sheet.place = CG_SETS_SIDE;
    c->sheet.width = 16;
    c->sheet.scale = 2;
    c->sheet.grid = true;
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_UINT(32, c->sheet_out.cols);
    TEST_ASSERT_EQUAL_UINT(16, c->sheet_out.rows);
    TEST_ASSERT_EQUAL_INT16(256, c->sheet_out.pos_char[16]);
    TEST_ASSERT_EQUAL_UINT(32 * 16 + 31, c->rgba_w); /* mřížka: čára 1 bod mezi znaky */
    TEST_ASSERT_EQUAL_UINT(16 * 16 + 15, c->rgba_h);
    t_free(c);
}

/** @brief Mapa obrazovky: DMD 08h s výřezem, DMD 00h bez textu (OK, bez obrazu), DMD 0Ch. */
static void test_screen_map(void)
{
    cw_core_text_set(1, 0x01, 0x71);
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_SCREEN_MAP, MCP_CG_SRC_AUTO);
    c->screen.col = 0;
    c->screen.cols = 2;
    c->screen.rows = 1;
    c->screen.scale = 2;
    c->screen.want_image = true;
    const st_CG_SNAPSHOT *sn = t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_TRUE(c->screen_out.available);
    TEST_ASSERT_EQUAL_INT(MCP_CG_SCR_TEXT, c->screen_out.mode);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGRAM, c->screen_out.gen_source);
    TEST_ASSERT_EQUAL_HEX8(0x01, c->screen_out.chr[1]);
    TEST_ASSERT_EQUAL_HEX8(0x71, c->screen_out.attr[1]);
    TEST_ASSERT_EQUAL_UINT(32, c->rgba_w);
    TEST_ASSERT_EQUAL_UINT(16, c->rgba_h);
    TEST_ASSERT_NOT_NULL(c->rgba);
    /* obraz = mapa okna (cg_screen_compose() se zdrojem mapy okna) */
    st_CG_SCREEN_SRC src = {sn->scr.chr, sn->scr.attr, sn->src[CG_SOURCE_CGRAM].data, sn->scr.row_off, NULL};
    static uint8_t work[CG_SCREEN_W * CG_SCREEN_H], ref[32 * 16 * 4];
    unsigned w = 0, h = 0;
    TEST_ASSERT_TRUE(cg_screen_compose(&src, sn->color_rgb, 0, 0, 2, 1, 2, work, ref, sizeof(ref), &w, &h));
    TEST_ASSERT_EQUAL_MEMORY(ref, c->rgba, sizeof(ref));
    t_free(c);

    cw_core_dmd(0x00);
    c = t_call(MCP_CG_OP_SCREEN_MAP, MCP_CG_SRC_AUTO);
    c->screen.want_image = true;
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_FALSE(c->screen_out.available);
    TEST_ASSERT_TRUE(c->screen_out.data_read);
    TEST_ASSERT_EQUAL_INT(MCP_CG_SCR_MZ800_GRAPHICS, c->screen_out.mode);
    TEST_ASSERT_TRUE(c->info.picture_mode);
    TEST_ASSERT_NULL(c->rgba);
    t_free(c);

    cw_core_dmd(0x0C);
    c = t_call(MCP_CG_OP_SCREEN_MAP, MCP_CG_SRC_AUTO);
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_TRUE(c->screen_out.available);
    TEST_ASSERT_EQUAL_INT(MCP_CG_SCR_MZ800_DMD0C, c->screen_out.mode);
    TEST_ASSERT_NULL(c->rgba); /* obraz nechtěný */
    t_free(c);
}

/** @brief Snímek MZ-700 složený ručně: `auto` podle karty PCG-700, RAM karty s kódy od 80h, nepřipojená karta. */
static void test_mz700_sources(void)
{
    cw_snap_mz700();
    s_cw_snap.scr.gen_source = -1; /* bez platného generátoru: na MZ-700 CG-ROM */
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_SOURCE_INFO, MCP_CG_SRC_AUTO);
    t_run(c, &s_cw_snap);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGROM, c->info.source);
    TEST_ASSERT_EQUAL_INT(CG_MACHINE_MZ700, c->info.machine);
    t_free(c);

    c = t_call(MCP_CG_OP_SOURCE_INFO, CG_SOURCE_PCG700_RAM);
    t_run(c, &s_cw_snap);
    TEST_ASSERT_EQUAL_INT(MCP_CG_SOURCE_UNAVAILABLE, c->result);
    TEST_ASSERT_EQUAL_INT(MCP_CG_UNAVAIL_NO_PCG700, c->detail_code);
    TEST_ASSERT_EQUAL_STRING("pcg700_ram", c->detail);
    t_free(c);

    s_cw_snap.pcg700_connected = s_cw_snap.pcg700_display = true;
    st_CG_SOURCE_INFO *ram = &s_cw_snap.src[CG_SOURCE_PCG700_RAM];
    ram->available = true;
    ram->bytes = 2048;
    ram->sets = 2;
    ram->first_code = 0x80;
    st_CG_SOURCE_INFO *eff = &s_cw_snap.src[CG_SOURCE_PCG700_EFFECTIVE];
    eff->available = true;
    eff->bytes = 4096;
    eff->sets = 2;
    s_cw_snap.scr.gen_source = CG_SOURCE_PCG700_EFFECTIVE;
    c = t_call(MCP_CG_OP_SOURCE_INFO, MCP_CG_SRC_AUTO);
    t_run(c, &s_cw_snap);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_PCG700_EFFECTIVE, c->info.source);
    TEST_ASSERT_TRUE(c->info.pcg700_display);
    t_free(c);
    c = t_call(MCP_CG_OP_SOURCE_INFO, CG_SOURCE_PCG700_RAM);
    t_run(c, &s_cw_snap);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_UINT(0x80, c->info.first_code);
    TEST_ASSERT_EQUAL_UINT(128, c->info.per_set);
    TEST_ASSERT_EQUAL_UINT(2, c->info.sets);
    t_free(c);
    /* arch jedné sady neexistující sady zdroje s jednou sadou se odmítne */
    c = t_call(MCP_CG_OP_SHEET, CG_SOURCE_RAW);
    s_cw_snap.src[CG_SOURCE_RAW].available = true;
    s_cw_snap.src[CG_SOURCE_RAW].bytes = 64;
    s_cw_snap.src[CG_SOURCE_RAW].sets = 1;
    c->sheet.set = 2;
    t_run(c, &s_cw_snap);
    TEST_ASSERT_EQUAL_INT(MCP_CG_RANGE_OUT, c->result);
    TEST_ASSERT_NULL(c->rgba);
    t_free(c);
}

/**
 * @brief Vykoná nástroj okna nad snímkem okna (cg_window_test_fill()).
 * @param c    Volání.
 * @param open Okno je před voláním otevřené.
 * @return Požadavek vrstvy na okno (-1, 0, 1).
 */
static int t_win(st_MCP_CG_CALL *c, bool open)
{
    const st_CG_SNAPSHOT *snap = cg_window_test_fill();
    int req = 7;
    cg_view_mcp_run(c, snap, snap, open, &req);
    return req;
}

/** @brief Stav okna voláním WIN_GET (okno otevřené). */
static st_MCP_CG_WIN_STATE t_get(void)
{
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_GET, MCP_CG_SRC_AUTO);
    TEST_ASSERT_EQUAL_INT(-1, t_win(c, true));
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    const st_MCP_CG_WIN_STATE st = c->state;
    t_free(c);
    return st;
}

/** @brief Nastaví bit volby `set`. */
#define T_HAS(w, bit) ((w)->has |= (1ull << (unsigned)(bit)))

/** @brief Výběr obdélníkem pozic přes WIN_SET; vrátí výsledek. */
static int t_select_rect(unsigned col, unsigned row, unsigned cols, unsigned rows)
{
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_SELECT);
    c->set.sel_mode = MCP_CG_SEL_RECT;
    c->set.sel_col = col;
    c->set.sel_row = row;
    c->set.sel_cols = cols;
    c->set.sel_rows = rows;
    (void)t_win(c, true);
    const int r = c->result;
    t_free(c);
    return r;
}

/** @brief Akce okna s výběrem obdélníkem (cols 0 = bez výběru); vrátí volání (uvolní t_free()). */
static st_MCP_CG_CALL *t_action(int act, unsigned col, unsigned row, unsigned cols, unsigned rows, bool open)
{
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->act.act = act;
    c->act.scale = 1;
    if (cols) {
        T_HAS(&c->act.sel, MCP_CG_WS_SELECT);
        c->act.sel.sel_mode = MCP_CG_SEL_RECT;
        c->act.sel.sel_col = col;
        c->act.sel.sel_row = row;
        c->act.sel.sel_cols = cols;
        c->act.sel.sel_rows = rows;
    }
    (void)t_win(c, open);
    return c;
}

/** @brief WIN_GET výchozí stav; WIN_SET všech voleb a čtení zpět; chybný výběr nenastaví nic. */
static void test_win_get_set(void)
{
    cw_core_cgram_from_cgrom();
    st_MCP_CG_WIN_STATE st = t_get();
    TEST_ASSERT_TRUE(st.open);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGRAM, st.source);
    TEST_ASSERT_TRUE(st.source_available);
    TEST_ASSERT_TRUE(st.source_writable);
    TEST_ASSERT_EQUAL_UINT(32, st.cols);
    TEST_ASSERT_EQUAL_UINT(16, st.rows);
    TEST_ASSERT_EQUAL_STRING("", st.dialog);
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    st_MCP_CG_WIN_SET *w = &c->set;
    for (int b = 0; b < MCP_CG_WS_COUNT; b++)
        if (b != MCP_CG_WS_OPEN && b != MCP_CG_WS_FOCUS && b != MCP_CG_WS_FREEZE) T_HAS(w, b);
    w->source = CG_SOURCE_CGRAM;
    w->view = 2;
    w->sel_mode = MCP_CG_SEL_CODE;
    w->sel_set = 2;
    w->sel_code = 0x41;
    w->screen_col = 39;
    w->screen_row = 24;
    w->sheet_width = 16;
    w->sets_place = CG_SETS_SIDE;
    w->zoom = 3;
    w->canvas_zoom = 5;
    w->screen_zoom = 9;
    w->grid = false;
    w->canvas_grid = false;
    w->screen_grid = false;
    w->ink = 2;
    w->paper = 5;
    w->hl_differs = true;
    w->hl_changed = false;
    w->hl_used = true;
    w->hl_screen_sel = false;
    w->ascii_jp = true;
    w->region_kind = (int)REGION_KIND_RAM;
    w->region_sub_id = 0;
    w->region_offset = 0x100;
    w->region_bit7 = true;
    w->tool = 3;
    TEST_ASSERT_EQUAL_INT(-1, t_win(c, true));
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    st = c->state;
    t_free(c);
    TEST_ASSERT_EQUAL_INT(2, st.view);
    TEST_ASSERT_EQUAL_INT(16, st.sheet_width);
    TEST_ASSERT_EQUAL_INT(CG_SETS_SIDE, st.sets_place);
    TEST_ASSERT_EQUAL_UINT(32, st.cols);
    TEST_ASSERT_EQUAL_UINT(16, st.rows);
    TEST_ASSERT_EQUAL_INT(256 + 0x41, st.first_index);
    TEST_ASSERT_EQUAL_UINT(2, st.first_set);
    TEST_ASSERT_EQUAL_UINT(0x41, st.first_code);
    TEST_ASSERT_EQUAL_UINT(1, st.sel_chars);
    TEST_ASSERT_EQUAL_UINT(39, st.screen_col);
    TEST_ASSERT_EQUAL_UINT(24, st.screen_row);
    TEST_ASSERT_EQUAL_INT(3, st.zoom);
    TEST_ASSERT_EQUAL_INT(5, st.canvas_zoom);
    TEST_ASSERT_EQUAL_INT(9, st.screen_zoom);
    TEST_ASSERT_FALSE(st.grid || st.canvas_grid || st.screen_grid);
    TEST_ASSERT_EQUAL_INT(2, st.ink);
    TEST_ASSERT_EQUAL_INT(5, st.paper);
    TEST_ASSERT_TRUE(st.hl_differs && !st.hl_changed && st.hl_used && !st.hl_screen_sel && st.ascii_jp);
    TEST_ASSERT_EQUAL_INT((int)REGION_KIND_RAM, st.region_kind);
    TEST_ASSERT_TRUE(st.region_bit7);
    TEST_ASSERT_EQUAL_INT(3, st.tool);

    /* výběr mimo arch (šířka 64 ze stejného volání: arch 64 x 8): nenastaví se nic, ani šířka */
    c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_SHEET_WIDTH);
    T_HAS(&c->set, MCP_CG_WS_SETS_PLACE);
    T_HAS(&c->set, MCP_CG_WS_SELECT);
    c->set.sheet_width = 64;
    c->set.sets_place = CG_SETS_STACKED;
    c->set.sel_mode = MCP_CG_SEL_RECT;
    c->set.sel_col = 0;
    c->set.sel_row = 8;
    c->set.sel_cols = 1;
    c->set.sel_rows = 1;
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_SEL_OUT, c->result);
    TEST_ASSERT_EQUAL_UINT(64, c->detail_a);
    TEST_ASSERT_EQUAL_UINT(8, c->detail_b);
    t_free(c);
    const st_MCP_CG_WIN_STATE after = t_get();
    TEST_ASSERT_EQUAL_INT(16, after.sheet_width);
    TEST_ASSERT_EQUAL_INT(CG_SETS_SIDE, after.sets_place);
    /* kód, který zdroj nemá: RANGE_OUT se stavbou zdroje */
    c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_SELECT);
    c->set.sel_mode = MCP_CG_SEL_INDEX;
    c->set.sel_index = 512;
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_RANGE_OUT, c->result);
    TEST_ASSERT_EQUAL_UINT(2, c->info.sets);
    TEST_ASSERT_EQUAL_UINT(256, c->info.per_set);
    t_free(c);
    /* otevření a zavření jen požadavkem */
    c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_OPEN);
    c->set.open = true;
    TEST_ASSERT_EQUAL_INT(1, t_win(c, false));
    TEST_ASSERT_TRUE(c->state.open);
    t_free(c);
}

/** @brief Výběr přes hranici sad (sady pod sebou i vedle sebe): inverze všech znaků jedním krokem undo. */
static void test_win_select_across_sets(void)
{
    cw_core_cgram_from_cgrom();
    for (int place = 0; place < 2; place++) {
        st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
        T_HAS(&c->set, MCP_CG_WS_SHEET_WIDTH);
        T_HAS(&c->set, MCP_CG_WS_SETS_PLACE);
        c->set.sheet_width = 32;
        c->set.sets_place = place;
        (void)t_win(c, true);
        TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
        t_free(c);
        /* STACKED: řádky 7 a 8 = konec sady 1 a začátek sady 2; SIDE: sloupce 31 a 32 */
        const unsigned col = place ? 31u : 0u, row = place ? 0u : 7u;
        const unsigned undo0 = t_get().undo;
        c = t_action(MCP_CG_ACT_INVERT, col, row, 2, 2, true);
        TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_CG_OK, c->result, "invert across the sets");
        TEST_ASSERT_EQUAL_UINT(4, c->act_out.changed);
        TEST_ASSERT_EQUAL_UINT(4, c->state.sel_chars);
        TEST_ASSERT_EQUAL_UINT(undo0 + 1u, c->state.undo);
        TEST_ASSERT_FALSE(c->act_out.opened);
        t_free(c);
        c = t_action(MCP_CG_ACT_UNDO, 0, 0, 0, 0, true);
        TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
        TEST_ASSERT_EQUAL_UINT(4, c->act_out.changed);
        TEST_ASSERT_TRUE(c->act_out.label[0] != 0);
        TEST_ASSERT_EQUAL_UINT(1, c->state.redo);
        t_free(c);
    }
}

/** @brief Chybná akce nezmění okno (výběr, buňka mapy, zpráva); akce na zavřeném okně ho otevře jen při úspěchu. */
static void test_win_errors_keep_state(void)
{
    cw_core_cgram_from_cgrom();
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, t_select_rect(3, 3, 1, 1));
    gchar *dir = g_dir_make_tmp("cg_mcp_XXXXXX", NULL);
    gchar *path = g_build_filename(dir, "exists.png", NULL);
    TEST_ASSERT_TRUE(g_file_set_contents(path, "x", 1, NULL));
    struct {
        int act;
        unsigned cols, rows;
        int want;
    } cases[] = {
        {MCP_CG_ACT_ROTATE, 2, 1, MCP_CG_NOT_SQUARE},  {MCP_CG_ACT_FLIP_H, 9, 1, MCP_CG_SEL_TOO_LARGE},
        {MCP_CG_ACT_SWAP, 3, 1, MCP_CG_NEED_TWO},      {MCP_CG_ACT_EXPORT, 1, 1, MCP_CG_FILE_EXISTS},
        {MCP_CG_ACT_INVERT, 1, 1, MCP_CG_WRITE_FAILED}, {MCP_CG_ACT_REVERT_CGROM, 1, 1, MCP_CG_NEEDS_CGROM_SOURCE},
        {MCP_CG_ACT_INVERT, 1, 1, MCP_CG_REPLAY_PAUSE}, {MCP_CG_ACT_COPY_TO_CGRAM, 1, 1, MCP_CG_NEEDS_CGROM_SOURCE},
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        const st_MCP_CG_WIN_STATE before = t_get();
        cg_window_test_reset();
        if (cases[i].want == MCP_CG_WRITE_FAILED || cases[i].want == MCP_CG_REPLAY_PAUSE) cg_window_test_write_fail_from(1);
        if (cases[i].want == MCP_CG_REPLAY_PAUSE) cg_window_test_write_fail_reason(CG_WRITE_ERR_REPLAY_PAUSE);
        st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
        c->act.act = cases[i].act;
        c->act.scale = 1;
        c->act.scope = 1;
        g_strlcpy(c->act.path, path, sizeof(c->act.path));
        T_HAS(&c->act.sel, MCP_CG_WS_SELECT);
        c->act.sel.sel_mode = MCP_CG_SEL_RECT;
        c->act.sel.sel_col = 10;
        c->act.sel.sel_row = 1;
        c->act.sel.sel_cols = cases[i].cols;
        c->act.sel.sel_rows = cases[i].rows;
        TEST_ASSERT_EQUAL_INT(-1, t_win(c, false));
        TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].want, c->result, "action result");
        TEST_ASSERT_FALSE(c->act_out.opened);
        t_free(c);
        cg_window_test_reset();
        const st_MCP_CG_WIN_STATE after = t_get();
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&before, &after, sizeof(before), "the window state did not change");
    }
    /* zmrazení: editace odmítnuta s důvodem frozen */
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_FREEZE);
    c->set.freeze = true;
    (void)t_win(c, true);
    t_free(c);
    c = t_action(MCP_CG_ACT_INVERT, 0, 0, 0, 0, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_EDIT_BLOCKED, c->result);
    TEST_ASSERT_EQUAL_INT(3, c->detail_code);
    t_free(c);
    c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_FREEZE);
    c->set.freeze = false;
    (void)t_win(c, true);
    t_free(c);
    /* úspěch na zavřeném okně ho otevře */
    c = t_action(MCP_CG_ACT_INVERT, 0, 0, 1, 1, false);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_TRUE(c->act_out.opened && c->state.open);
    t_free(c);
    g_remove(path);
    g_rmdir(dir);
    g_free(path);
    g_free(dir);
}

/** @brief Minulost historie: zápis odmítnut, export projde; soubory exportu a Save as ROM; force; dialog okna blokuje. */
static void test_win_history_files_dialog(void)
{
    cw_core_cgram_from_cgrom();
    gchar *dir = g_dir_make_tmp("cg_mcp_XXXXXX", NULL);
    gchar *png = g_build_filename(dir, "sheet.png", NULL);
    gchar *rom = g_build_filename(dir, "cg.rom", NULL);
    /* `hist_in_past` nastaví úloha na vlákně UI; zápis lepidla v minulosti selže i bez něj */
    cg_window_test_hist_past(1);
    const unsigned undo0 = t_get().undo;
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->act.act = MCP_CG_ACT_FLIP_H;
    c->hist_in_past = true;
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_HISTORY_PAST, c->result);
    c->hist_in_past = false;
    c->act.act = MCP_CG_ACT_INVERT;
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_HISTORY_PAST, c->result);
    TEST_ASSERT_EQUAL_UINT(undo0, t_get().undo);
    t_free(c);
    c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->hist_in_past = true;
    c->act.act = MCP_CG_ACT_EXPORT;
    c->act.scale = 1;
    g_strlcpy(c->act.path, png, sizeof(c->act.path));
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_UINT(256, c->act_out.width);
    TEST_ASSERT_EQUAL_UINT(128, c->act_out.height);
    TEST_ASSERT_TRUE(g_file_test(png, G_FILE_TEST_EXISTS));
    /* přepis s force */
    c->act.force = true;
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    cg_window_test_hist_past(-1);
    c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->act.act = MCP_CG_ACT_SAVE_AS_ROM;
    g_strlcpy(c->act.path, rom, sizeof(c->act.path));
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_UINT64(4096, c->act_out.bytes);
    t_free(c);
    /* souborový dialog okna otevřený bez kreslení: get ho ukáže, akce odmítnuta; dialog jiného okna neblokuje */
    IGFD::FileDialogConfig cfg;
    cfg.path = dir;
    ImGuiFileDialog::Instance()->OpenDialog("CgExportFch", "Export", ".png", cfg);
    TEST_ASSERT_EQUAL_STRING("file_dialog", t_get().dialog);
    c = t_action(MCP_CG_ACT_INVERT, 0, 0, 1, 1, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_DIALOG_OPEN, c->result);
    TEST_ASSERT_EQUAL_STRING("file_dialog", c->detail);
    t_free(c);
    ImGuiFileDialog::Instance()->Close();
    ImGuiFileDialog::Instance()->OpenDialog("MemBrowserFch", "Other", ".bin", cfg);
    TEST_ASSERT_EQUAL_STRING("", t_get().dialog);
    ImGuiFileDialog::Instance()->Close();
    g_remove(png);
    g_remove(rom);
    g_rmdir(dir);
    g_free(png);
    g_free(rom);
    g_free(dir);
}

/** @brief Bajt s obráceným pořadím bitů (pořadí bitů souboru proti pořadí CG-RAM). */
static uint8_t t_rev8(uint8_t b)
{
    uint8_t r = 0;
    for (int i = 0; i < 8; i++)
        if (b & (1u << i)) r |= (uint8_t)(0x80u >> i);
    return r;
}

/** @brief Data CG-RAM ze stavu stroje (čtení cestou háčku); @p out má 4096 bajtů. */
static void t_cgram(uint8_t *out)
{
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_CHARS_READ, CG_SOURCE_CGRAM);
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    memcpy(out, c->read.data, 4096);
    t_free(c);
}

/** @brief Akce souborů sady znaků s cestou @p path; volby nastaví @p fill. Vrátí volání (uvolní t_free()). */
static st_MCP_CG_CALL *t_files(int act, const char *path, void (*fill)(st_MCP_CG_WIN_ACTION *a))
{
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->act.act = act;
    c->act.file_bit7 = -1;
    g_strlcpy(c->act.path, path, sizeof(c->act.path));
    if (fill) fill(&c->act);
    (void)t_win(c, true);
    return c;
}

/** @brief Volby: binární data od znaku 1:41h, 2 znaky, levý bod v bitu 7. */
static void t_fill_save_bin(st_MCP_CG_WIN_ACTION *a)
{
    a->has_first = true;
    a->first_set = 1;
    a->first_code = 0x41;
    a->count = 2;
    a->file_bit7 = 1;
}

/** @brief Volby: arch PNG. */
static void t_fill_png(st_MCP_CG_WIN_ACTION *a)
{
    a->file_format = MCP_CG_FILE_PNG;
}

/** @brief Volby: cíl 2:10h, levý bod v bitu 7. */
static void t_fill_load_bin(st_MCP_CG_WIN_ACTION *a)
{
    a->has_to = true;
    a->to_set = 2;
    a->to_code = 0x10;
    a->file_bit7 = 1;
}

/** @brief Volby: offset za koncem dat. */
static void t_fill_load_far(st_MCP_CG_WIN_ACTION *a)
{
    a->pos = 64;
    snprintf(a->bin_only, sizeof(a->bin_only), "offset");
}

/** @brief Volby: počet znaků u PNG (volba jen pro binární data). */
static void t_fill_load_png_count(st_MCP_CG_WIN_ACTION *a)
{
    a->count = 4;
    snprintf(a->bin_only, sizeof(a->bin_only), "count");
}

/** @brief Volby uložení: od 2:FFh dva znaky (za koncem zdroje). */
static void t_fill_save_over(st_MCP_CG_WIN_ACTION *a)
{
    a->has_first = true;
    a->first_set = 2;
    a->first_code = 0xFF;
    a->count = 2;
}

/**
 * @brief save_characters a load_characters: binární data s pořadím bitů, PNG tam a zpět, chyby
 *        souboru a voleb, minulost historie (load odmítnut, save projde) a zmrazení.
 */
static void test_win_save_load_chars(void)
{
    cw_core_cgram_from_cgrom();
    static const uint8_t pat[16] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x03, 0x0C, 0x30, 0xC0, 0x0F, 0xF0, 0x55, 0xAA};
    cw_core_cgram_set(0x41u * 8u, pat, 16);
    gchar *dir = g_dir_make_tmp("cg_mcp_XXXXXX", NULL);
    gchar *bin = g_build_filename(dir, "chars.bin", NULL);
    gchar *png = g_build_filename(dir, "chars.png", NULL);
    gchar *empty = g_build_filename(dir, "empty.bin", NULL);
    gchar *missing = g_build_filename(dir, "missing.bin", NULL);
    static uint8_t before[4096], after[4096];

    /* uložení binárních dat: 2 znaky, levý bod v bitu 7 = bajty CG-RAM s obráceným pořadím bitů */
    st_MCP_CG_CALL *c = t_files(MCP_CG_ACT_SAVE_CHARS, bin, t_fill_save_bin);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_CG_OK, c->result, "save binary");
    TEST_ASSERT_EQUAL_UINT64(16, c->act_out.bytes);
    TEST_ASSERT_EQUAL_UINT(2, c->act_out.chars);
    TEST_ASSERT_EQUAL_INT(MCP_CG_FILE_BINARY, c->act_out.file_format);
    TEST_ASSERT_TRUE(c->act_out.file_bit7);
    t_free(c);
    gchar *got = NULL;
    gsize glen = 0;
    TEST_ASSERT_TRUE(g_file_get_contents(bin, &got, &glen, NULL));
    TEST_ASSERT_EQUAL_UINT(16, glen);
    for (unsigned i = 0; i < 16; i++) TEST_ASSERT_EQUAL_HEX8(t_rev8(pat[i]), (uint8_t)got[i]);
    g_free(got);
    /* existující soubor bez force; rozsah za koncem zdroje; znak mimo zdroj */
    c = t_files(MCP_CG_ACT_SAVE_CHARS, bin, t_fill_save_bin);
    TEST_ASSERT_EQUAL_INT(MCP_CG_FILE_EXISTS, c->result);
    t_free(c);
    c = t_files(MCP_CG_ACT_SAVE_CHARS, png, t_fill_save_over);
    TEST_ASSERT_EQUAL_INT(MCP_CG_COUNT_OUT, c->result);
    TEST_ASSERT_EQUAL_UINT(1, c->detail_a);
    t_free(c);
    TEST_ASSERT_FALSE(g_file_test(png, G_FILE_TEST_EXISTS));

    /* arch PNG celého zdroje (stav před načtením) */
    t_cgram(before);
    c = t_files(MCP_CG_ACT_SAVE_CHARS, png, t_fill_png);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_CG_OK, c->result, "save png");
    TEST_ASSERT_EQUAL_UINT(512, c->act_out.chars);
    TEST_ASSERT_EQUAL_INT(MCP_CG_FILE_PNG, c->act_out.file_format);
    t_free(c);

    /* načtení binárních dat do 2:10h: jeden krok undo, data CG-RAM = vzor */
    const unsigned undo0 = t_get().undo;
    c = t_files(MCP_CG_ACT_LOAD_CHARS, bin, t_fill_load_bin);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_CG_OK, c->result, "load binary");
    TEST_ASSERT_EQUAL_UINT(2, c->act_out.chars);
    TEST_ASSERT_EQUAL_UINT(2, c->act_out.changed);
    TEST_ASSERT_EQUAL_UINT(undo0 + 1u, c->state.undo);
    t_free(c);
    t_cgram(after);
    TEST_ASSERT_EQUAL_MEMORY(pat, &after[(256 + 0x10) * 8], 16);
    /* znovu: data už sedí, nic se nezapíše */
    c = t_files(MCP_CG_ACT_LOAD_CHARS, bin, t_fill_load_bin);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_UINT(0, c->act_out.changed);
    TEST_ASSERT_EQUAL_UINT(undo0 + 1u, c->state.undo);
    t_free(c);

    /* PNG s volbou jen pro binární data; PNG zpět = stav při uložení */
    c = t_files(MCP_CG_ACT_LOAD_CHARS, png, t_fill_load_png_count);
    TEST_ASSERT_EQUAL_INT(MCP_CG_PNG_OPTION, c->result);
    TEST_ASSERT_EQUAL_STRING("count", c->detail);
    t_free(c);
    c = t_files(MCP_CG_ACT_LOAD_CHARS, png, NULL);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_CG_OK, c->result, "load png");
    TEST_ASSERT_EQUAL_UINT(512, c->act_out.chars);
    TEST_ASSERT_EQUAL_UINT(2, c->act_out.changed);
    TEST_ASSERT_EQUAL_INT(MCP_CG_FILE_PNG, c->act_out.file_format);
    t_free(c);
    t_cgram(after);
    TEST_ASSERT_EQUAL_MEMORY(before, after, 4096);

    /* chyby souboru: neexistuje, prázdný, pozice za koncem dat */
    c = t_files(MCP_CG_ACT_LOAD_CHARS, missing, NULL);
    TEST_ASSERT_EQUAL_INT(MCP_CG_FILE_READ, c->result);
    TEST_ASSERT_EQUAL_STRING(missing, c->detail);
    t_free(c);
    TEST_ASSERT_TRUE(g_file_set_contents(empty, "", 0, NULL));
    c = t_files(MCP_CG_ACT_LOAD_CHARS, empty, NULL);
    TEST_ASSERT_EQUAL_INT(MCP_CG_FILE_INVALID, c->result);
    TEST_ASSERT_EQUAL_STRING("the file is empty", c->detail);
    t_free(c);
    c = t_files(MCP_CG_ACT_LOAD_CHARS, bin, t_fill_load_far);
    TEST_ASSERT_EQUAL_INT(MCP_CG_FILE_INVALID, c->result);
    TEST_ASSERT_EQUAL_STRING("there is no whole character at this position", c->detail);
    t_free(c);

    /* minulost historie: načtení odmítnuto a paměť beze změny, uložení projde */
    const unsigned undo1 = t_get().undo;
    c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->act.act = MCP_CG_ACT_LOAD_CHARS;
    c->act.file_bit7 = -1;
    c->act.has_to = true;
    c->act.to_set = 2;
    c->act.to_code = 0x10;
    g_strlcpy(c->act.path, bin, sizeof(c->act.path));
    c->hist_in_past = true;
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_HISTORY_PAST, c->result);
    t_free(c);
    t_cgram(after);
    TEST_ASSERT_EQUAL_MEMORY(before, after, 4096);
    TEST_ASSERT_EQUAL_UINT(undo1, t_get().undo);
    c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->act.act = MCP_CG_ACT_SAVE_CHARS;
    c->act.file_bit7 = -1;
    c->act.force = true;
    g_strlcpy(c->act.path, bin, sizeof(c->act.path));
    c->hist_in_past = true;
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_UINT64(4096, c->act_out.bytes);
    /* bez file_bit_order platí volba okna: poslední úspěšné uložení a načtení měly bit 7 vlevo */
    TEST_ASSERT_TRUE(c->act_out.file_bit7);
    t_free(c);

    /* zmrazení: načtení odmítnuto s důvodem frozen */
    c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_FREEZE);
    c->set.freeze = true;
    (void)t_win(c, true);
    t_free(c);
    c = t_files(MCP_CG_ACT_LOAD_CHARS, png, NULL);
    TEST_ASSERT_EQUAL_INT(MCP_CG_EDIT_BLOCKED, c->result);
    TEST_ASSERT_EQUAL_INT(3, c->detail_code);
    t_free(c);
    c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_FREEZE);
    c->set.freeze = false;
    (void)t_win(c, true);
    t_free(c);

    g_remove(bin);
    g_remove(png);
    g_remove(empty);
    g_rmdir(dir);
    g_free(bin);
    g_free(png);
    g_free(empty);
    g_free(missing);
    g_free(dir);
}

/** @brief WIN_SET cestou lepidla okna (obnova snímku okna podle nových voleb); vrátí volání (uvolní t_free()). */
static st_MCP_CG_CALL *t_glue_set(void (*fill)(st_MCP_CG_WIN_SET *w))
{
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    fill(&c->set);
    cg_window_test_mcp(c);
    return c;
}

/** @brief Velikost regionu RAM pro testy změny zdroje (naplní ji test). */
static uint32_t s_ram_size;

/** @brief Volby: zdroj CG-RAM. */
static void t_set_cgram(st_MCP_CG_WIN_SET *w)
{
    T_HAS(w, MCP_CG_WS_SOURCE);
    w->source = CG_SOURCE_CGRAM;
}

/** @brief Volby: zdroj region RAM od offsetu 0. */
static void t_set_ram0(st_MCP_CG_WIN_SET *w)
{
    T_HAS(w, MCP_CG_WS_SOURCE);
    w->source = CG_SOURCE_RAW;
    T_HAS(w, MCP_CG_WS_REGION);
    w->region_kind = (int)REGION_KIND_RAM;
    w->region_sub_id = 0;
    T_HAS(w, MCP_CG_WS_REGION_OFFSET);
    w->region_offset = 0;
}

/** @brief Volby: zdroj region RAM se 100 znaky u konce paměti a výběr indexu 100 (mimo zdroj). */
static void t_set_ram_end_100(st_MCP_CG_WIN_SET *w)
{
    t_set_ram0(w);
    w->region_offset = s_ram_size - 800u;
    T_HAS(w, MCP_CG_WS_SELECT);
    w->sel_mode = MCP_CG_SEL_INDEX;
    w->sel_index = 100;
}

/** @brief Volby: jako t_set_ram_end_100(), výběr indexu 99 (poslední znak zdroje). */
static void t_set_ram_end_99(st_MCP_CG_WIN_SET *w)
{
    t_set_ram_end_100(w);
    w->sel_index = 99;
}

/** @brief Volby: zdroj region, který sestava nemá. */
static void t_set_no_region(st_MCP_CG_WIN_SET *w)
{
    T_HAS(w, MCP_CG_WS_SOURCE);
    w->source = CG_SOURCE_RAW;
    T_HAS(w, MCP_CG_WS_REGION);
    w->region_kind = (int)REGION_KIND_DEVICE;
    w->region_sub_id = 999;
}

/** @brief Volby: region RAM od offsetu 0 a výběr indexu 5. */
static void t_set_ram0_sel5(st_MCP_CG_WIN_SET *w)
{
    T_HAS(w, MCP_CG_WS_REGION);
    w->region_kind = (int)REGION_KIND_RAM;
    w->region_sub_id = 0;
    T_HAS(w, MCP_CG_WS_REGION_OFFSET);
    w->region_offset = 0;
    T_HAS(w, MCP_CG_WS_SELECT);
    w->sel_mode = MCP_CG_SEL_INDEX;
    w->sel_index = 5;
}

/** @brief Volby: zdroj karty PCG-700 (MZ-800 ho nemá). */
static void t_set_pcg700(st_MCP_CG_WIN_SET *w)
{
    T_HAS(w, MCP_CG_WS_SOURCE);
    w->source = CG_SOURCE_PCG700_RAM;
    T_HAS(w, MCP_CG_WS_VIEW);
    w->view = 2;
}

/** @brief Volby: zmrazení. */
static void t_set_freeze(st_MCP_CG_WIN_SET *w)
{
    T_HAS(w, MCP_CG_WS_FREEZE);
    w->freeze = true;
}

/** @brief Volby: zavřít okno. */
static void t_set_close(st_MCP_CG_WIN_SET *w)
{
    T_HAS(w, MCP_CG_WS_OPEN);
    w->open = false;
}

/**
 * @brief set se změnou zdroje a výběrem: výběr se kontroluje proti rozvržení nového zdroje
 *        (region u konce paměti; dříve nedostupný region); zdroj, který stroj nemá, = SOURCE_ABSENT.
 */
static void test_win_set_new_source(void)
{
    cw_core_cgram_from_cgrom();
    st_MCP_CG_CALL *c = t_glue_set(t_set_ram0);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    s_ram_size = cg_window_test_fill()->raw_region_size;
    TEST_ASSERT_GREATER_THAN_UINT32(4096u, s_ram_size);
    c = t_glue_set(t_set_cgram);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);

    /* nový region má 100 znaků: index 100 je mimo zdroj, nic se nenastaví */
    c = t_glue_set(t_set_ram_end_100);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_CG_RANGE_OUT, c->result, "the selection is checked against the new region");
    TEST_ASSERT_EQUAL_UINT(1, c->info.sets);
    TEST_ASSERT_EQUAL_UINT(100, c->info.per_set);
    t_free(c);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGRAM, t_get().source);
    c = t_glue_set(t_set_ram_end_99);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_RAW, c->state.source);
    TEST_ASSERT_TRUE(c->state.source_available);
    TEST_ASSERT_EQUAL_INT(99, c->state.first_index);
    t_free(c);

    /* obráceně: okno na regionu, který sestava nemá; nový region s výběrem projde */
    c = t_glue_set(t_set_no_region);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_FALSE(c->state.source_available);
    t_free(c);
    c = t_glue_set(t_set_ram0_sel5);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_CG_OK, c->result, "an unavailable old region does not decide the new selection");
    TEST_ASSERT_TRUE(c->state.source_available);
    TEST_ASSERT_EQUAL_INT(5, c->state.first_index);
    t_free(c);

    /* zdroj, který stroj nemá: jako čtecí nástroje, nic se nenastaví */
    const st_MCP_CG_WIN_STATE before = t_get();
    c = t_glue_set(t_set_pcg700);
    TEST_ASSERT_EQUAL_INT(MCP_CG_SOURCE_ABSENT, c->result);
    TEST_ASSERT_EQUAL_STRING("pcg700_ram", c->detail);
    TEST_ASSERT_EQUAL_STRING("cgram, cgrom, region", c->detail2);
    t_free(c);
    const st_MCP_CG_WIN_STATE after = t_get();
    TEST_ASSERT_EQUAL_MEMORY(&before, &after, sizeof(before));
    c = t_glue_set(t_set_cgram);
    t_free(c);
}

/**
 * @brief Zavření okna z MCP, zkratkou i nabídkou = zavření křížkem (zmrazení zrušeno); volání MCP
 *        nemění počitadlo plnění snímku okna; při Freeze nástroje stavu čtou nová data a snímek
 *        okna zůstane.
 */
static void test_win_close_and_freeze(void)
{
    cw_core_cgram_from_cgrom();
    g_gui->showCgEditorWindow = true;
    /* volání MCP (obnoví i snímek okna) není plnění při kreslení */
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_GET, MCP_CG_SRC_AUTO);
    const unsigned fills0 = cg_window_test_fills();
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(fills0, cg_window_test_fills(), "an MCP call is not a fill of the window");
    c = t_glue_set(t_set_freeze);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_TRUE(c->state.frozen);
    t_free(c);

    /* při Freeze: čtení stavu stroje vrací nová data, snímek okna se nemění */
    static uint8_t frozen_data[4096];
    memcpy(frozen_data, cg_window_test_fill()->src[CG_SOURCE_CGRAM].data, sizeof(frozen_data));
    static const uint8_t pat[8] = {0xFF, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0xFF};
    cw_core_cgram_set(0x05u * 8u, pat, 8);
    c = t_call(MCP_CG_OP_CHARS_READ, CG_SOURCE_CGRAM);
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(pat, &c->read.data[5 * 8], 8, "state tools read new data while frozen");
    t_free(c);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(frozen_data, cg_window_test_fill()->src[CG_SOURCE_CGRAM].data, sizeof(frozen_data),
                                     "the frozen window snapshot stays");

    /* zavření z MCP ruší zmrazení jako křížek; stav v odpovědi až po uvolnění */
    c = t_glue_set(t_set_close);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_FALSE(g_gui->showCgEditorWindow);
    TEST_ASSERT_FALSE(c->state.open);
    TEST_ASSERT_FALSE_MESSAGE(c->state.frozen, "closing from MCP ends the freeze");
    t_free(c);
    TEST_ASSERT_FALSE(t_get().frozen);

    /* zkratka a nabídka (cg_window_toggle()) */
    g_gui->showCgEditorWindow = true;
    c = t_glue_set(t_set_freeze);
    t_free(c);
    TEST_ASSERT_TRUE(t_get().frozen);
    cg_window_toggle();
    TEST_ASSERT_FALSE(g_gui->showCgEditorWindow);
    TEST_ASSERT_FALSE_MESSAGE(t_get().frozen, "closing by the shortcut ends the freeze");
    cg_window_toggle();
    TEST_ASSERT_TRUE(g_gui->showCgEditorWindow);
    cw_core_cgram_from_cgrom();
}

/** @brief Volby: uvolnit zmrazení a výběr indexu 9999 (mimo každý zdroj). */
static void t_set_unfreeze_bad_sel(st_MCP_CG_WIN_SET *w)
{
    T_HAS(w, MCP_CG_WS_FREEZE);
    w->freeze = false;
    T_HAS(w, MCP_CG_WS_SELECT);
    w->sel_mode = MCP_CG_SEL_INDEX;
    w->sel_index = 9999;
}

/** @brief Volby: jako t_set_ram_end_100() a zmrazení. */
static void t_set_ram_end_100_freeze(st_MCP_CG_WIN_SET *w)
{
    t_set_ram_end_100(w);
    T_HAS(w, MCP_CG_WS_FREEZE);
    w->freeze = true;
}

/** @brief Volby: jako t_set_ram_end_99() a zmrazení. */
static void t_set_ram_end_99_freeze(st_MCP_CG_WIN_SET *w)
{
    t_set_ram_end_99(w);
    T_HAS(w, MCP_CG_WS_FREEZE);
    w->freeze = true;
}

/** @brief Volby: uvolnit zmrazení. */
static void t_set_unfreeze(st_MCP_CG_WIN_SET *w)
{
    T_HAS(w, MCP_CG_WS_FREEZE);
    w->freeze = false;
}

/**
 * @brief set se zmrazením je všechno, nebo nic: chybné uvolnění zmrazení nechá okno zmrazené se
 *        starým snímkem; zmrazení spolu se změnou zdroje zmrazí až snímek nového zdroje a výběr
 *        se kontroluje proti němu.
 */
static void test_win_set_freeze_atomic(void)
{
    cw_core_cgram_from_cgrom();
    g_gui->showCgEditorWindow = true;
    st_MCP_CG_CALL *c = t_glue_set(t_set_ram0);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    s_ram_size = cg_window_test_fill()->raw_region_size;
    TEST_ASSERT_GREATER_THAN_UINT32(4096u, s_ram_size);
    c = t_glue_set(t_set_cgram);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);

    /* zmrazené okno, stroj se mezitím změní; chybné uvolnění snímek okna neobnoví */
    c = t_glue_set(t_set_freeze);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    static uint8_t frozen_data[4096];
    memcpy(frozen_data, cg_window_test_fill()->src[CG_SOURCE_CGRAM].data, sizeof(frozen_data));
    static const uint8_t pat[8] = {0x3C, 0x42, 0x81, 0x81, 0x81, 0x81, 0x42, 0x3C};
    cw_core_cgram_set(0x07u * 8u, pat, 8);
    const st_MCP_CG_WIN_STATE before = t_get();
    c = t_glue_set(t_set_unfreeze_bad_sel);
    TEST_ASSERT_EQUAL_INT(MCP_CG_RANGE_OUT, c->result);
    t_free(c);
    const st_MCP_CG_WIN_STATE after = t_get();
    TEST_ASSERT_TRUE_MESSAGE(after.frozen, "a failed set keeps the window frozen");
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&before, &after, sizeof(before), "the window state did not change");
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(frozen_data, cg_window_test_fill()->src[CG_SOURCE_CGRAM].data, sizeof(frozen_data),
                                     "a failed set keeps the frozen snapshot");
    c = t_glue_set(t_set_unfreeze);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_FALSE(c->state.frozen);
    t_free(c);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(pat, &cg_window_test_fill()->src[CG_SOURCE_CGRAM].data[7 * 8], 8,
                                     "the unfrozen window shows new data");

    /* zmrazení se změnou zdroje: výběr se kontroluje proti novému regionu (100 znaků) */
    c = t_glue_set(t_set_ram_end_100_freeze);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_CG_RANGE_OUT, c->result, "the selection is checked against the new region");
    TEST_ASSERT_EQUAL_UINT(100, c->info.per_set);
    t_free(c);
    const st_MCP_CG_WIN_STATE st = t_get();
    TEST_ASSERT_FALSE(st.frozen);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_CGRAM, st.source);
    c = t_glue_set(t_set_ram_end_99_freeze);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_TRUE(c->state.frozen);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_RAW, c->state.source);
    TEST_ASSERT_TRUE_MESSAGE(c->state.source_available, "the freeze holds the snapshot of the new region");
    TEST_ASSERT_EQUAL_INT(99, c->state.first_index);
    t_free(c);
    TEST_ASSERT_EQUAL_UINT32(800u, cg_window_test_fill()->src[CG_SOURCE_RAW].bytes);

    c = t_glue_set(t_set_unfreeze);
    t_free(c);
    c = t_glue_set(t_set_cgram);
    t_free(c);
    cw_core_cgram_from_cgrom();
}

/**
 * @brief Modál Export okna jménem: get ho ukáže v `dialog`, akce i set odmítne s DIALOG_OPEN
 *        a jménem a nic nenastaví; po Esc je okno volné.
 */
static void test_win_export_modal_dialog(void)
{
    cw_core_cgram_from_cgrom();
    cw_frames(3);
    TEST_ASSERT_EQUAL_STRING("", t_get().dialog);
    cw_click_mark("cg.export");
    TEST_ASSERT_EQUAL_STRING("export", t_get().dialog);
    cw_frames(2);
    TEST_ASSERT_TRUE(cg_view_ui_test_state()->export_open);
    const st_MCP_CG_WIN_STATE before = t_get();
    TEST_ASSERT_EQUAL_STRING("export", before.dialog);
    st_MCP_CG_CALL *c = t_action(MCP_CG_ACT_INVERT, 0, 0, 1, 1, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_DIALOG_OPEN, c->result);
    TEST_ASSERT_EQUAL_STRING("export", c->detail);
    t_free(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_DIALOG_OPEN, t_select_rect(5, 1, 1, 1));
    const st_MCP_CG_WIN_STATE after = t_get();
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&before, &after, sizeof(before), "a refused call changes nothing");
    cw_escape();
    TEST_ASSERT_FALSE(cg_view_ui_test_state()->export_open);
    TEST_ASSERT_EQUAL_STRING("", t_get().dialog);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, t_select_rect(5, 1, 1, 1));
}

/**
 * @brief Opakovaný výčet regionů po neúspěšném čtení: volání MCP nespotřebuje pokus snímku okna
 *        a výčet z cesty MCP, který změní generaci rozložení, vrátí pokus i oknu.
 */
static void test_win_retry_separate(void)
{
    g_memext.connection = MEMEXT_CONNECTION_NO;
    dbgapi_regions_refresh();
    st_MCP_CG_CALL *c = t_glue_set(t_set_cgram);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    (void)cg_window_test_fill();

    /* selhání čtení během volání MCP: opakovaný výčet jde na účet volání */
    cg_window_test_read_fail(1);
    unsigned lk = cg_window_test_lookups();
    c = t_call(MCP_CG_OP_WIN_GET, MCP_CG_SRC_AUTO);
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    TEST_ASSERT_EQUAL_UINT(lk + 1u, cg_window_test_lookups());

    /* okno má svůj pokus dál; po něm v téže generaci další výčet není */
    cg_window_test_read_fail(1);
    lk = cg_window_test_lookups();
    (void)cg_window_test_fill();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(lk + 1u, cg_window_test_lookups(), "an MCP call does not use up the retry of the window");
    cg_window_test_read_fail(1);
    lk = cg_window_test_lookups();
    (void)cg_window_test_fill();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(lk, cg_window_test_lookups(), "one retry per layout generation");
    cg_window_test_read_fail(0);

    /* karta se připojí; výčet z cesty MCP (region volání v posledním výčtu chybí) změní generaci */
    g_memext.connection = MEMEXT_CONNECTION_YES;
    g_memext.type = MEMEXT_TYPE_LUFTNER;
    c = t_call(MCP_CG_OP_CHARS_READ, CG_SOURCE_RAW);
    c->src.region_kind = (int)REGION_KIND_MEMEXT_RAM;
    c->src.region_sub_id = 0;
    lk = cg_window_test_lookups();
    t_mcp(c);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    TEST_ASSERT_EQUAL_UINT(lk + 1u, cg_window_test_lookups());

    /* nová generace: okno má zase pokus */
    cg_window_test_read_fail(1);
    lk = cg_window_test_lookups();
    (void)cg_window_test_fill();
    TEST_ASSERT_EQUAL_UINT_MESSAGE(lk + 1u, cg_window_test_lookups(), "a new layout generation gives the window its retry back");
    cg_window_test_read_fail(0);

    g_memext.connection = MEMEXT_CONNECTION_NO;
    dbgapi_regions_refresh();
}

/**
 * @brief Akce CG-ROM a zdroj okna: copy_to_cgram s rozsahem everything jde z libovolného zdroje,
 *        revert_cgrom bez známé původní CG-ROM vrátí NO_CGROM s podrobností o původní CG-ROM.
 */
static void test_win_rom_actions_source(void)
{
    cw_core_cgram_from_cgrom();
    st_MCP_CG_CALL *c = t_glue_set(t_set_cgram);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    static const uint8_t pat[8] = {0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81};
    cw_core_cgram_set(0x07u * 8u, pat, 8);
    cg_window_test_reset();
    c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->act.act = MCP_CG_ACT_COPY_TO_CGRAM;
    c->act.scope = MCP_CG_SCOPE_EVERYTHING;
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT_MESSAGE(MCP_CG_OK, c->result, "copy_to_cgram with scope everything works from the source cgram");
    TEST_ASSERT_EQUAL_UINT(1, c->act_out.changed);
    t_free(c);
    cg_window_test_reset();

    /* revert_cgrom: zdroj CG-ROM, původní CG-ROM neznámá */
    c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_SOURCE);
    c->set.source = CG_SOURCE_CGROM;
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    static st_CG_SNAPSHOT no_orig;
    no_orig = *cg_window_test_fill();
    no_orig.cgrom_orig_valid = false;
    c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->act.act = MCP_CG_ACT_REVERT_CGROM;
    c->act.scope = MCP_CG_SCOPE_EVERYTHING;
    int req = 7;
    cg_view_mcp_run(c, &no_orig, &no_orig, true, &req);
    TEST_ASSERT_EQUAL_INT(MCP_CG_NO_CGROM, c->result);
    TEST_ASSERT_EQUAL_INT(MCP_CG_NO_CGROM_ORIGINAL, c->detail_code);
    t_free(c);
    c = t_glue_set(t_set_cgram);
    t_free(c);
    cw_core_cgram_from_cgrom();
}

/**
 * @brief Akce okna nad jedním znakem vybraným indexem (výběr jde s akcí).
 * @param act   en_MCP_CG_ACT.
 * @param scope Rozsah (jen restore).
 * @param index Index znaku ve zdroji okna.
 * @param past  `hist_in_past` volání.
 * @return Volání (uvolní t_free()).
 */
static st_MCP_CG_CALL *t_act_idx(int act, int scope, unsigned index, bool past)
{
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->act.act = act;
    c->act.scope = scope;
    c->act.scale = 1;
    c->hist_in_past = past;
    T_HAS(&c->act.sel, MCP_CG_WS_SELECT);
    c->act.sel.sel_mode = MCP_CG_SEL_INDEX;
    c->act.sel.sel_index = index;
    (void)t_win(c, true);
    return c;
}

/** @brief Akce MCP dá v paměti a v undo totéž co klávesa okna nad týmž znakem (flip, rotace, inverze, mazání). */
static void test_win_action_equals_key(void)
{
    static const struct {
        ImGuiKey key;
        bool ctrl;
        int act;
    } k[] = {
        {ImGuiKey_H, false, MCP_CG_ACT_FLIP_H}, {ImGuiKey_V, false, MCP_CG_ACT_FLIP_V},     {ImGuiKey_R, false, MCP_CG_ACT_ROTATE},
        {ImGuiKey_I, true, MCP_CG_ACT_INVERT},  {ImGuiKey_Delete, false, MCP_CG_ACT_CLEAR},
    };
    static uint8_t orig[4096], by_key[4096], by_mcp[4096];
    for (unsigned i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        cw_core_cgram_from_cgrom();
        t_cgram(orig);
        cw_focus_sheet_at(5, 2); /* sady pod sebou, šířka 32: znak 45h sady 1 */
        const unsigned u0 = t_get().undo;
        cw_key_mod(k[i].key, k[i].ctrl, false);
        t_cgram(by_key);
        TEST_ASSERT_FALSE_MESSAGE(memcmp(orig, by_key, sizeof(orig)) == 0, "the key changed the character");
        const unsigned u1 = t_get().undo;
        TEST_ASSERT_EQUAL_UINT(u0 + 1u, u1);
        cw_core_cgram_from_cgrom();
        st_MCP_CG_CALL *c = t_act_idx(k[i].act, 0, 0x45, false);
        TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
        TEST_ASSERT_EQUAL_UINT(1, c->act_out.changed);
        t_free(c);
        t_cgram(by_mcp);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(by_key, by_mcp, sizeof(by_key), "MCP action equals the key");
        TEST_ASSERT_EQUAL_UINT(u1 + 1u, t_get().undo);
    }
    cw_core_cgram_from_cgrom();
}

/**
 * @brief V minulosti historie undo a restore_from_cgrom odmítnuty (paměť beze změny); otevřený
 *        dialog okna odmítne i `set`; undo změny jiného zdroje = UNDO_OTHER_SOURCE.
 */
static void test_win_past_dialog_other_source(void)
{
    cw_core_cgram_from_cgrom();
    st_MCP_CG_CALL *c = t_act_idx(MCP_CG_ACT_INVERT, 0, 0x41, false);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    static uint8_t before[4096], after[4096];
    t_cgram(before);
    const unsigned undo0 = t_get().undo;
    cg_window_test_hist_past(1);
    c = t_act_idx(MCP_CG_ACT_UNDO, 0, 0x41, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_HISTORY_PAST, c->result);
    t_free(c);
    c = t_act_idx(MCP_CG_ACT_RESTORE, MCP_CG_SCOPE_EVERYTHING, 0x41, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_HISTORY_PAST, c->result);
    t_free(c);
    cg_window_test_hist_past(-1);
    t_cgram(after);
    TEST_ASSERT_EQUAL_MEMORY(before, after, sizeof(before));
    TEST_ASSERT_EQUAL_UINT(undo0, t_get().undo);

    /* souborový dialog okna: set odmítnut a nic nenastaví */
    gchar *dir = g_dir_make_tmp("cg_mcp_XXXXXX", NULL);
    IGFD::FileDialogConfig cfg;
    cfg.path = dir;
    ImGuiFileDialog::Instance()->OpenDialog("CgExportFch", "Export", ".png", cfg);
    const st_MCP_CG_WIN_STATE st0 = t_get();
    c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_GRID);
    c->set.grid = !st0.grid;
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_DIALOG_OPEN, c->result);
    TEST_ASSERT_EQUAL_STRING("file_dialog", c->detail);
    t_free(c);
    TEST_ASSERT_EQUAL_INT(st0.grid, t_get().grid);
    ImGuiFileDialog::Instance()->Close();
    g_rmdir(dir);
    g_free(dir);

    /* poslední změna patří CG-RAM; okno ukazuje CG-ROM */
    c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_SOURCE);
    c->set.source = CG_SOURCE_CGROM;
    (void)t_win(c, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    c = t_act_idx(MCP_CG_ACT_UNDO, 0, 0, false);
    TEST_ASSERT_EQUAL_INT(MCP_CG_UNDO_OTHER_SOURCE, c->result);
    TEST_ASSERT_EQUAL_STRING("cgram", c->detail);
    t_free(c);
    c = t_glue_set(t_set_cgram);
    t_free(c);
    c = t_act_idx(MCP_CG_ACT_UNDO, 0, 0x41, false);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    cw_core_cgram_from_cgrom();
}

/** @brief Restore from CG-ROM přes MCP: čtyři rozsahy bez dotazu, každý jeden krok undo; nad shodnými znaky OK s `changed` 0. */
static void test_win_restore_scopes(void)
{
    cw_core_cgram_from_cgrom();
    static const uint8_t pat[8] = {0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00};
    static const unsigned mod[4] = {0x00, 0x01, 0x05, 0x103}; /* index znaku zdroje */
    for (unsigned i = 0; i < 4; i++) cw_core_cgram_set(mod[i] * 8u, pat, 8);
    static const struct {
        int scope;
        unsigned index;
    } r[4] = {{MCP_CG_SCOPE_CHARACTER, 0x00}, {MCP_CG_SCOPE_SELECTION, 0x01}, {MCP_CG_SCOPE_SET, 0x00}, {MCP_CG_SCOPE_EVERYTHING, 0x00}};
    for (unsigned i = 0; i < 4; i++) {
        const unsigned u = t_get().undo;
        st_MCP_CG_CALL *c = t_act_idx(MCP_CG_ACT_RESTORE, r[i].scope, r[i].index, false);
        TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
        TEST_ASSERT_EQUAL_UINT_MESSAGE(1, c->act_out.changed, "each scope restores one modified character");
        t_free(c);
        TEST_ASSERT_EQUAL_UINT(u + 1u, t_get().undo);
    }
    static uint8_t cgram[4096];
    t_cgram(cgram);
    st_MCP_CG_CALL *rd = t_call(MCP_CG_OP_CHARS_READ, CG_SOURCE_CGROM);
    t_mcp(rd);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, rd->result);
    for (unsigned i = 0; i < 4; i++) TEST_ASSERT_EQUAL_MEMORY(&rd->read.data[mod[i] * 8u], &cgram[mod[i] * 8u], 8);
    t_free(rd);
    const unsigned u = t_get().undo;
    st_MCP_CG_CALL *c = t_act_idx(MCP_CG_ACT_RESTORE, MCP_CG_SCOPE_EVERYTHING, 0, false);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_UINT(0, c->act_out.changed);
    t_free(c);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(u, t_get().undo, "nothing restored, no undo step");
}

/** @brief Zápis náhradou snímku MZ-700: zdroj, množina a data posledního zápisu. */
static int s_ovr_src = -1;
static st_CG_CHARSET s_ovr_set;
static uint8_t s_ovr_data[2048];

/** @brief Náhrada zápisu okna pro snímek MZ-700 (zapamatuje si zdroj, množinu a data). */
static bool t_ovr_write(en_CG_SOURCE src, const uint8_t *data, unsigned bytes, const st_CG_CHARSET *chars)
{
    s_ovr_src = (int)src;
    s_ovr_set = *chars;
    memcpy(s_ovr_data, data, bytes < sizeof(s_ovr_data) ? bytes : sizeof(s_ovr_data));
    return true;
}

/** @brief Snímek MZ-700: akce nad RAM karty PCG-700 zapisuje její znaky; restore_from_cgrom bere CG-ROM od offsetu 400h. */
static void test_win_pcg700_actions(void)
{
    cw_snap_mz700();
    s_cw_snap.pcg700_connected = s_cw_snap.pcg700_display = true;
    st_CG_SOURCE_INFO *ram = &s_cw_snap.src[CG_SOURCE_PCG700_RAM];
    ram->available = ram->writable = true;
    ram->bytes = 2048;
    for (unsigned i = 0; i < 2048u; i++) ram->data[i] = (uint8_t)(i & 0xFFu);
    for (unsigned i = 0; i < 8; i++) s_cw_snap.src[CG_SOURCE_CGROM].data[0x408 + i] = (uint8_t)(0xE0 + i);
    cg_window_test_write_override(t_ovr_write);
    int req = 7;
    st_MCP_CG_CALL *c = t_call(MCP_CG_OP_WIN_SET, MCP_CG_SRC_AUTO);
    T_HAS(&c->set, MCP_CG_WS_SOURCE);
    c->set.source = CG_SOURCE_PCG700_RAM;
    cg_view_mcp_run(c, &s_cw_snap, &s_cw_snap, true, &req);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    /* inverze znaku 0 karty (kód 80h) */
    c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->act.act = MCP_CG_ACT_INVERT;
    T_HAS(&c->act.sel, MCP_CG_WS_SELECT);
    c->act.sel.sel_mode = MCP_CG_SEL_INDEX;
    c->act.sel.sel_index = 0;
    cg_view_mcp_run(c, &s_cw_snap, &s_cw_snap, true, &req);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    TEST_ASSERT_EQUAL_INT(CG_SOURCE_PCG700_RAM, s_ovr_src);
    TEST_ASSERT_EQUAL_UINT(1, cg_charset_count(&s_ovr_set));
    TEST_ASSERT_TRUE(cg_charset_has(&s_ovr_set, 0));
    for (unsigned y = 0; y < 8; y++) TEST_ASSERT_EQUAL_HEX8((uint8_t)~ram->data[y], s_ovr_data[y]);
    /* restore znaku 1 karty (kód 81h): CG-ROM od 400h, tedy 408h */
    c = t_call(MCP_CG_OP_WIN_ACTION, MCP_CG_SRC_AUTO);
    c->act.act = MCP_CG_ACT_RESTORE;
    c->act.scope = MCP_CG_SCOPE_CHARACTER;
    T_HAS(&c->act.sel, MCP_CG_WS_SELECT);
    c->act.sel.sel_mode = MCP_CG_SEL_INDEX;
    c->act.sel.sel_index = 1;
    cg_view_mcp_run(c, &s_cw_snap, &s_cw_snap, true, &req);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    TEST_ASSERT_EQUAL_UINT(1, c->act_out.changed);
    t_free(c);
    TEST_ASSERT_TRUE(cg_charset_has(&s_ovr_set, 1));
    for (unsigned y = 0; y < 8; y++) TEST_ASSERT_EQUAL_HEX8(0xE0 + y, s_ovr_data[8 + y]);
    cg_window_test_write_override(NULL);
}

/** @brief Neplatný snímek = NO_DATA. */
static void test_window_ops_and_no_data(void)
{
    st_MCP_CG_CALL *c;
    static st_CG_SNAPSHOT bad;
    memset(&bad, 0, sizeof(bad));
    c = t_call(MCP_CG_OP_CHARS_READ, MCP_CG_SRC_AUTO);
    t_run(c, &bad);
    TEST_ASSERT_EQUAL_INT(MCP_CG_NO_DATA, c->result);
    t_free(c);
}

/** @brief Bez kontextu ImGui projdou všechny čtyři nástroje stavu cestou háčku lepidla bez pádu. */
static void test_no_imgui_context(void)
{
    ImGuiContext *ctx = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(NULL);
    static const en_MCP_CG_OP ops[] = {MCP_CG_OP_SOURCE_INFO, MCP_CG_OP_CHARS_READ, MCP_CG_OP_SHEET, MCP_CG_OP_SCREEN_MAP};
    for (unsigned i = 0; i < sizeof(ops) / sizeof(ops[0]); i++) {
        st_MCP_CG_CALL *c = t_call(ops[i], MCP_CG_SRC_AUTO);
        c->screen.want_image = true;
        t_mcp(c);
        TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
        t_free(c);
    }
    /* nástroje okna: get, set a jedna akce úprav */
    cw_core_cgram_from_cgrom();
    (void)t_get();
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, t_select_rect(1, 1, 1, 1));
    st_MCP_CG_CALL *c = t_action(MCP_CG_ACT_FLIP_V, 0, 0, 0, 0, true);
    TEST_ASSERT_EQUAL_INT(MCP_CG_OK, c->result);
    t_free(c);
    ImGui::SetCurrentContext(ctx);
}

int main(int argc, char **argv)
{
    mztest_parse_args(argc, argv);
    mztest_init();
    UNITY_BEGIN();
    RUN_TEST(test_source_info);
    RUN_TEST(test_chars_read);
    RUN_TEST(test_chars_read_region);
    RUN_TEST(test_sheet);
    RUN_TEST(test_screen_map);
    RUN_TEST(test_mz700_sources);
    RUN_TEST(test_window_ops_and_no_data);
    RUN_TEST(test_no_imgui_context);
    RUN_TEST(test_win_get_set);
    RUN_TEST(test_win_select_across_sets);
    RUN_TEST(test_win_errors_keep_state);
    RUN_TEST(test_win_history_files_dialog);
    RUN_TEST(test_win_save_load_chars);
    RUN_TEST(test_win_set_new_source);
    RUN_TEST(test_win_close_and_freeze);
    RUN_TEST(test_win_set_freeze_atomic);
    RUN_TEST(test_win_retry_separate);
    RUN_TEST(test_win_export_modal_dialog);
    RUN_TEST(test_win_rom_actions_source);
    RUN_TEST(test_win_action_equals_key);
    RUN_TEST(test_win_past_dialog_other_source);
    RUN_TEST(test_win_restore_scopes);
    RUN_TEST(test_win_pcg700_actions);
    int result = UNITY_END();
    mztest_teardown();
    return result;
}
