/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file cg_view_mcp.cpp
 * @brief Vrstva těla okna Character Generator pro nástroje MCP (viz cg_view_mcp.h).
 *
 * Nástroje stavu počítají nad čerstvým snímkem stavu stroje (cg_window.cpp ho plní stejným
 * čtením jako pro kreslení okna). Pravidla jsou na jednom místě s oknem: rozvržení a obraz archu
 * cg_sheet_*() a cg_export_compose() (jako export okna), příznaky cg_glyph_scan() s protějšky
 * v CG-ROM na offsetu `s * 800h + (first_code + i) * 8` (jako okno), použití na obrazovce
 * cg_screen_usage() a převod glyf <-> index cg_screen_*() (jako pohled Screen), ASCII
 * cv_ascii_of() (jako karta znaku), obraz mapy cg_screen_compose(). Nástroje okna mění stav těla
 * a volají akce okna cv_act_*(), export cv_export_encode() a Save as ROM cv_rom_save_data(), tedy
 * tytéž funkce jako tlačítka okna. Tato vrstva ImGui nevolá.
 */

#include "mzarch/mzarch_config.h"

#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include <glib.h>

#include "cg_view_mcp.h"
#include "cg_view_internal.h"
#include "cg_window.h"
#include "emulator/debugger/cg/cg_file.h"
#include "emulator/debugger/cg/cg_query.h"
#include "libs/igfd/ImGuiFileDialog.h"

static_assert(MCP_CG_SRC_BYTES_MAX == CG_SRC_BYTES_MAX, "velikost dat zdroje MCP a okna se liší");
static_assert((int)CG_SOURCE_CGRAM == 0 && (int)CG_SOURCE_CGROM == 1 && (int)CG_SOURCE_PCG700_RAM == 2 &&
                  (int)CG_SOURCE_PCG700_EFFECTIVE == 3 && (int)CG_SOURCE_RAW == 4,
              "hodnoty zdroje MCP jsou en_CG_SOURCE okna");
static_assert((int)MCP_CG_SRC_REGION == (int)CG_SOURCE_RAW, "zdroj region MCP je CG_SOURCE_RAW okna");
static_assert((int)MCP_CG_MACHINE_MZ800 == (int)CG_MACHINE_MZ800 && (int)MCP_CG_MACHINE_MZ700 == (int)CG_MACHINE_MZ700 &&
                  (int)MCP_CG_MACHINE_MZ1500 == (int)CG_MACHINE_MZ1500,
              "stroje MCP jsou en_CG_MACHINE okna");
static_assert((int)MCP_CG_SCR_TEXT == (int)CG_SCR_TEXT && (int)MCP_CG_SCR_MZ800_GRAPHICS == (int)CG_SCR_MZ800_GRAPHICS &&
                  (int)MCP_CG_SCR_MZ800_DMD0C == (int)CG_SCR_MZ800_DMD0C,
              "režimy obrazovky MCP jsou en_CG_SCR_MODE okna");

/**
 * @brief Zdroj generátoru textu snímku; bez platného generátoru CG-RAM na MZ-800, jinak CG-ROM.
 * @param fresh Snímek.
 * @return en_CG_SOURCE.
 */
static int cvm_auto_source(const st_CG_SNAPSHOT *fresh)
{
    if (fresh->scr.gen_source >= 0) return fresh->scr.gen_source;
    return (fresh->machine == CG_MACHINE_MZ800) ? (int)CG_SOURCE_CGRAM : (int)CG_SOURCE_CGROM;
}

/**
 * @brief Má stroj zdroj @p id? Jinak nastaví @ref MCP_CG_SOURCE_ABSENT (jediná logika pro nástroje stavu i okna).
 *
 * @param call Volání (výsledek, `detail` = jméno zdroje nebo číslo neznámého, `detail2` = jména
 *             zdrojů s `present` oddělená ", ").
 * @param snap Snímek (příznaky `present` stroje).
 * @param id   en_CG_SOURCE.
 * @return true = zdroj chybí (chyba vyplněná); false = zdroj stroj má.
 */
static bool cvm_source_absent(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *snap, int id)
{
    const char *name = cg_query_source_to_str(id);
    if (name != NULL && snap->src[id].present) return false;
    call->result = MCP_CG_SOURCE_ABSENT;
    if (name != NULL) snprintf(call->detail, sizeof(call->detail), "%s", name);
    else snprintf(call->detail, sizeof(call->detail), "%d", id);
    size_t len = 0;
    call->detail2[0] = 0;
    for (int i = 0; i < CG_SOURCE_COUNT; i++) {
        if (!snap->src[i].present) continue;
        const int n = snprintf(call->detail2 + len, sizeof(call->detail2) - len, "%s%s", len ? ", " : "", cg_query_source_to_str(i));
        if (n > 0 && (size_t)n < sizeof(call->detail2) - len) len += (size_t)n;
    }
    return true;
}

/**
 * @brief Rozliší požadovaný zdroj a vyplní `call->info`.
 *
 * @param call  Volání.
 * @param fresh Snímek.
 * @return Zdroj snímku; NULL = chyba (`call->result` a podrobnosti vyplněné).
 */
static const st_CG_SOURCE_INFO *cvm_resolve(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *fresh)
{
    const int id = (call->src.source == MCP_CG_SRC_AUTO) ? cvm_auto_source(fresh) : call->src.source;
    if (cvm_source_absent(call, fresh, id)) return NULL;
    const char *name = cg_query_source_to_str(id);
    const st_CG_SOURCE_INFO *s = &fresh->src[id];
    if (!s->available || !fresh->valid) {
        call->result = MCP_CG_SOURCE_UNAVAILABLE;
        snprintf(call->detail, sizeof(call->detail), "%s", name);
        if (id == CG_SOURCE_PCG700_RAM || id == CG_SOURCE_PCG700_EFFECTIVE) {
            call->detail_code = fresh->pcg700_connected ? MCP_CG_UNAVAIL_NO_DATA : MCP_CG_UNAVAIL_NO_PCG700;
        } else if (id == CG_SOURCE_RAW && fresh->raw_name[0] == 0) {
            call->detail_code = MCP_CG_UNAVAIL_NO_REGION;
        } else {
            call->detail_code = MCP_CG_UNAVAIL_NO_DATA;
        }
        return NULL;
    }
    const unsigned chars = s->bytes / CG_CHAR_BYTES;
    st_MCP_CG_SRC_INFO *in = &call->info;
    in->machine = (int)fresh->machine;
    in->source = id;
    in->writable = s->writable;
    in->bytes = s->bytes;
    in->sets = (s->sets == 2u && chars >= 2u) ? 2u : 1u; /* jako cv_layout() */
    in->per_set = chars / in->sets;
    in->first_code = s->first_code;
    in->bit7_left = s->order == CG_BIT7_LEFT;
    in->rom_comparable = s->rom_comparable;
    in->region_kind = s->region_kind;
    in->region_sub_id = s->region_sub_id;
    in->region_offset = s->region_offset;
    in->bus_base = s->bus_base;
    snprintf(in->region_name, sizeof(in->region_name), "%s", (id == CG_SOURCE_RAW) ? fresh->raw_name : "");
    return s;
}

/**
 * @brief Údaje o stroji v `call->info` (vyplní se i pro mapu obrazovky, která zdroj nebere).
 * @param call  Volání.
 * @param fresh Snímek.
 */
static void cvm_machine_info(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *fresh)
{
    st_MCP_CG_SRC_INFO *in = &call->info;
    in->machine = (int)fresh->machine;
    in->screen_source = fresh->scr.gen_source;
    in->running = fresh->running;
    in->dmd = fresh->dmd;
    in->picture_mode = fresh->mz800_picture_mode;
    in->pcg700_connected = fresh->pcg700_connected;
    in->pcg700_display = fresh->pcg700_display;
}

/**
 * @brief Je použití znaků zdroje na obrazovce známé? Pravidlo pohledu Screen (cv_screen_usage()):
 *        text je k dispozici, není režim MZ-800 a zdroj není surový region.
 */
static bool cvm_use_known(const st_CG_SNAPSHOT *fresh, int source)
{
    const st_CG_SCREEN_SNAP *s = &fresh->scr;
    return fresh->valid && s->available && s->mode != CG_SCR_MZ800_GRAPHICS && source != CG_SOURCE_RAW;
}

/**
 * @brief ASCII display kódů podle tabulky volání (cv_ascii_of(), jako karta znaku okna).
 * @param jp  Tabulka JP.
 * @param[out] out 256 položek.
 */
static void cvm_ascii(bool jp, int16_t out[256])
{
    for (unsigned c = 0; c < 256u; c++) out[c] = (int16_t)cv_ascii_of(c, jp);
}

/** @brief Operace @ref MCP_CG_OP_CHARS_READ nad rozlišeným zdrojem. */
static void cvm_chars_read(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *fresh, const st_CG_SOURCE_INFO *s)
{
    st_MCP_CG_READ_OUT *r = &call->read;
    const st_MCP_CG_SRC_INFO *in = &call->info;
    const unsigned chars = in->bytes / CG_CHAR_BYTES;
    memcpy(r->data, s->data, in->bytes);

    /* Blank a Differs: totéž volání jako okno, předloha současná CG-ROM */
    const st_CG_SOURCE_INFO *rom = &fresh->src[CG_SOURCE_CGROM];
    r->differs_known = s->rom_comparable && rom->available;
    static uint16_t ref_of[CG_CHARS_MAX];
    if (r->differs_known) {
        for (unsigned c = 0; c < chars; c++) {
            const unsigned set = c / in->per_set, i = c % in->per_set;
            ref_of[c] = (uint16_t)(set * 0x800u + (in->first_code + i) * CG_CHAR_BYTES);
        }
    }
    const st_CG_FONT f = {s->data, chars, s->order};
    cg_glyph_scan(&f, r->differs_known ? rom->data : NULL, r->differs_known ? rom->bytes : 0u, r->differs_known ? ref_of : NULL, NULL, r->flags);

    /* použití na obrazovce: počty podle glyfu a index znaku zdroje v každé buňce */
    r->use_known = cvm_use_known(fresh, in->source);
    for (unsigned i = 0; i < CG_SCREEN_CELLS; i++) r->cell_char[i] = MCP_CG_NO_CHAR;
    if (r->use_known) {
        const st_CG_SCREEN_SRC src = {fresh->scr.chr, fresh->scr.attr, NULL, fresh->scr.row_off, NULL};
        static uint16_t use_g[CG_SCREEN_GLYPHS];
        cg_screen_usage(&src, use_g);
        for (unsigned c = 0; c < chars; c++) {
            const int g = cg_screen_index_to_glyph(c, in->sets, in->per_set, in->first_code);
            r->use[c] = (g < 0) ? 0u : use_g[g];
            if (r->use[c] > 0) r->flags[c] |= CG_F_USED;
        }
        for (unsigned row = 0; row < CG_SCREEN_ROWS; row++) {
            for (unsigned col = 0; col < CG_SCREEN_COLS; col++) {
                st_CG_SCREEN_CELL cell;
                if (!cg_screen_cell(&src, col, row, &cell)) continue;
                const int idx = cg_screen_glyph_to_index(cell.glyph, in->sets, in->per_set, in->first_code);
                if (idx >= 0) r->cell_char[cell.cell] = (uint16_t)idx;
            }
        }
    }
    cvm_ascii(call->ascii_jp, r->ascii);
}

/**
 * @brief Operace @ref MCP_CG_OP_SHEET nad rozlišeným zdrojem.
 *
 * Sada 0 = arch celého zdroje; sada 1 nebo 2 = jen ta sada jako zdroj s jednou sadou (pozice ale
 * nesou indexy znaků celého zdroje). Obraz skládá cg_export_compose() jako export okna; barvy
 * cg_glyph_color_rgba() z tabulky snímku jako cv_colors().
 */
static void cvm_sheet(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *fresh, const st_CG_SOURCE_INFO *s)
{
    const st_MCP_CG_SRC_INFO *in = &call->info;
    const st_MCP_CG_SHEET_REQ *q = &call->sheet;
    st_MCP_CG_SHEET_OUT *o = &call->sheet_out;
    if (q->set > in->sets) {
        call->result = MCP_CG_RANGE_OUT;
        return;
    }
    /* sada 1 nebo 2 = jen ta sada jako zdroj s jednou sadou; indexy pozic zůstávají indexy zdroje */
    const unsigned base = (q->set == 0) ? 0u : (q->set - 1u) * in->per_set;
    st_CG_FONT f = {s->data + base * CG_CHAR_BYTES, (q->set == 0) ? in->bytes / CG_CHAR_BYTES : in->per_set, s->order};
    st_CG_SHEET sh;
    sh.sets = (q->set == 0) ? in->sets : 1u;
    sh.per_set = in->per_set;
    sh.width = q->width;
    sh.place = (sh.sets == 2u) ? (en_CG_SETS_PLACE)q->place : CG_SETS_STACKED;
    if (!cg_sheet_valid(&sh)) {
        call->result = MCP_CG_NO_DATA;
        return;
    }
    o->cols = cg_sheet_cols(&sh);
    o->rows = cg_sheet_rows(&sh);
    o->chars = f.chars;
    for (unsigned r = 0; r < o->rows; r++) {
        for (unsigned c = 0; c < o->cols; c++) {
            const int ch = cg_sheet_char_at(&sh, c, r);
            o->pos_char[r * o->cols + c] = (int16_t)((ch < 0) ? -1 : (int)(base + (unsigned)ch));
        }
    }
    unsigned w = 0, h = 0;
    if (!cg_export_size(&sh, 0, 0, o->cols, o->rows, q->scale, q->grid, &w, &h)) {
        call->result = MCP_CG_NO_DATA;
        return;
    }
    const size_t n = (size_t)w * h * 4u;
    uint8_t *img = (uint8_t *)malloc(n);
    if (img == NULL) {
        call->result = MCP_CG_NO_MEMORY;
        return;
    }
    uint8_t ink[4], paper[4];
    cg_glyph_color_rgba(fresh->color_rgb, q->ink, ink);
    cg_glyph_color_rgba(fresh->color_rgb, q->paper, paper);
    if (!cg_export_compose(&f, &sh, 0, 0, o->cols, o->rows, ink, paper, q->scale, q->grid, img, n)) {
        free(img);
        call->result = MCP_CG_ENCODE_FAILED;
        return;
    }
    call->rgba = img;
    call->rgba_w = w;
    call->rgba_h = h;
}

/**
 * @brief Operace @ref MCP_CG_OP_SCREEN_MAP: kopie textu obrazovky, při `want_image` výřez mapy.
 *
 * Text je k dispozici, když se VRAM přečetla, generátor platí a stroj není v režimu MZ-800
 * (jako pohled Screen). Obraz skládá cg_screen_compose() se zdrojem mapy okna (cv_scr_src():
 * generátor, offsety řádků, paleta MZ-1500).
 */
static void cvm_screen(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *fresh)
{
    const st_CG_SCREEN_SNAP *s = &fresh->scr;
    st_MCP_CG_SCREEN_OUT *o = &call->screen_out;
    o->data_read = fresh->valid && s->available;
    o->mode = (int)s->mode;
    o->gen_source = s->gen_source;
    o->available = o->data_read && s->gen_source >= 0 && s->mode != CG_SCR_MZ800_GRAPHICS;
    o->rows_regular = s->rows_regular;
    o->pcg1500_layer = s->pcg1500_layer;
    o->device_rows = s->device_rows;
    o->palette_on = s->palette_on;
    memcpy(o->palette, s->palette, sizeof(o->palette));
    o->chr_bus = s->chr_bus;
    o->attr_bus = s->attr_bus;
    memcpy(o->row_off, s->row_off, sizeof(o->row_off));
    memcpy(o->chr, s->chr, sizeof(o->chr));
    memcpy(o->attr, s->attr, sizeof(o->attr));
    cvm_ascii(call->ascii_jp, o->ascii);
    if (!o->available || !call->screen.want_image) return;

    const st_MCP_CG_SCREEN_REQ *q = &call->screen;
    st_CG_SCREEN_SRC src;
    cv_scr_src(fresh, &src);
    const size_t n = (size_t)q->cols * 8u * q->scale * q->rows * 8u * q->scale * 4u;
    uint8_t *img = (uint8_t *)malloc(n ? n : 1u);
    static uint8_t work[CG_SCREEN_W * CG_SCREEN_H];
    if (img == NULL) {
        call->result = MCP_CG_NO_MEMORY;
        return;
    }
    unsigned w = 0, h = 0;
    if (!cg_screen_compose(&src, fresh->color_rgb, q->col, q->row, q->cols, q->rows, q->scale, work, img, n, &w, &h)) {
        free(img);
        call->result = MCP_CG_SCR_RECT_OUT;
        return;
    }
    call->rgba = img;
    call->rgba_w = w;
    call->rgba_h = h;
}

/* ================================================================
 * Nástroje okna (WIN_GET, WIN_SET, WIN_ACTION)
 * ================================================================ */

/**
 * @brief Uložený stav okna, který nástroj okna může změnit (obnova po chybě).
 *
 * Invarianty: obsahuje vše, co mění cvm_set_apply() a akce kromě dat stroje a zásobníku undo
 * (ty mění jen úspěšná akce).
 */
typedef struct st_CVM_SAVE {
    st_CG_VIEW_OPTS opts;  /**< volby okna */
    bool frozen;           /**< zmrazení */
    unsigned anc_c, anc_r; /**< kotva výběru */
    unsigned cur_c, cur_r; /**< kurzor výběru */
    bool scroll_req;       /**< požadavek odrolovat arch */
    bool focus_req;        /**< požadavek na popředí */
    char status_msg[sizeof(((st_CG_VIEW_UI *)0)->status_msg)]; /**< zpráva stavového řádku */
    en_UI_STATUS status_tone; /**< tón zprávy */
    int status_frames;     /**< zbývající snímky zprávy */
    unsigned scr_col, scr_row; /**< kurzor buňky mapy */
} st_CVM_SAVE;

/** @brief Uloží stav okna. @param sv Cíl; nesmí být NULL. */
static void cvm_save(st_CVM_SAVE *sv)
{
    const st_CG_VIEW_UI *v = cv_ui();
    sv->opts = v->opts;
    sv->frozen = v->frozen;
    sv->anc_c = v->anc_c;
    sv->anc_r = v->anc_r;
    sv->cur_c = v->cur_c;
    sv->cur_r = v->cur_r;
    sv->scroll_req = v->scroll_req;
    sv->focus_req = v->win_focus_req;
    memcpy(sv->status_msg, v->status_msg, sizeof(sv->status_msg));
    sv->status_tone = v->status_tone;
    sv->status_frames = v->status_frames;
    cv_screen_cursor(&sv->scr_col, &sv->scr_row);
}

/** @brief Vrátí stav okna uložený cvm_save(). @param sv Uložený stav; nesmí být NULL. */
static void cvm_restore(const st_CVM_SAVE *sv)
{
    st_CG_VIEW_UI *v = cv_ui();
    v->opts = sv->opts;
    v->frozen = sv->frozen;
    v->anc_c = sv->anc_c;
    v->anc_r = sv->anc_r;
    v->cur_c = sv->cur_c;
    v->cur_r = sv->cur_r;
    v->scroll_req = sv->scroll_req;
    v->win_focus_req = sv->focus_req;
    memcpy(v->status_msg, sv->status_msg, sizeof(sv->status_msg));
    v->status_tone = sv->status_tone;
    v->status_frames = sv->status_frames;
    cv_screen_set_cursor(sv->scr_col, sv->scr_row);
}

/**
 * @brief Jméno otevřeného dialogu okna (nebo požadavku na něj při příštím kreslení).
 *
 * Modály okna podle příznaků těla; souborové dialogy okna mají klíče "Cg...Fch" a stav instance
 * ImGuiFileDialog se čte bez kontextu ImGui. Dialog jiného okna se nehlásí.
 *
 * @return "" = žádný; jinak jméno (viz `st_MCP_CG_WIN_STATE::dialog`).
 */
static const char *cvm_dialog(void)
{
    const st_CG_VIEW_UI *v = cv_ui();
    if (v->export_req || v->export_open) return "export";
    if (v->error_open) return "export_error";
    if (cv_edit_restore_confirm_open()) return "restore_confirm";
    switch (cv_rom_confirm_kind()) {
        case 1:
            return "revert_cgrom_confirm";
        case 2:
            return "copy_to_cgram_confirm";
        case 3:
            return "use_as_user_rom_confirm";
        default:
            break;
    }
    static const char *const files[] = {"", "save_characters", "load_characters", "load_failed", "file_dialog"};
    const int fd = cv_files_dialog();
    if (fd > 0 && fd < 5) return files[fd];
    if (cv_rom_dialog_req()) return "file_dialog";
    const std::string key = ImGuiFileDialog::Instance()->GetOpenedKey();
    if (key.compare(0, 2, "Cg") == 0) return "file_dialog";
    return "";
}

/**
 * @brief Vyplní stav okna.
 * @param st   Výstup; nesmí být NULL.
 * @param live Snímek, ze kterého okno kreslí; smí být NULL (data neplatí).
 * @param open Okno je (po volání) otevřené.
 */
static void cvm_state(st_MCP_CG_WIN_STATE *st, const st_CG_SNAPSHOT *live, bool open)
{
    memset(st, 0, sizeof(*st));
    const st_CG_VIEW_UI *v = cv_ui();
    const st_CG_VIEW_OPTS *o = &v->opts;
    const st_CG_SOURCE_INFO *src = (live != NULL) ? &live->src[o->source] : NULL;
    st->open = open;
    st->machine = live ? (int)live->machine : 0;
    st->source = o->source;
    st->source_available = live && live->valid && src->available;
    st->edit_blocked = live ? cv_edit_blocked(live) : 1;
    st->source_writable = st->source_available && st->edit_blocked != CG_EDIT_BLOCKED_READ_ONLY;
    st->view = o->view;
    st->sheet_width = o->sheet_width;
    st->sets_place = o->sets_place;
    st->first_index = -1;
    st_CG_FONT f;
    st_CG_SHEET s;
    if (live != NULL && cv_layout(live, &f, &s)) {
        st->sets = s.sets;
        st->cols = cg_sheet_cols(&s);
        st->rows = cg_sheet_rows(&s);
        unsigned c0, r0, c1, r1;
        cv_sel_rect(&c0, &r0, &c1, &r1);
        st->sel_col = c0;
        st->sel_row = r0;
        st->sel_cols = c1 - c0 + 1u;
        st->sel_rows = r1 - r0 + 1u;
        for (unsigned r = r0; r <= r1; r++)
            for (unsigned c = c0; c <= c1; c++)
                if (cg_sheet_char_at(&s, c, r) >= 0) st->sel_chars++;
        const int first = cv_sel_first(&s);
        st->first_index = first;
        if (first >= 0) {
            st->first_set = (s.sets == 2u) ? (unsigned)first / s.per_set + 1u : 1u;
            st->first_code = (s.sets == 2u) ? src->first_code + (unsigned)first % s.per_set : src->first_code + (unsigned)first;
        }
    } else {
        st->sets = (src != NULL && src->sets) ? src->sets : 1u;
    }
    cv_screen_cursor(&st->screen_col, &st->screen_row);
    st->zoom = o->zoom;
    st->canvas_zoom = o->cnv_zoom;
    st->screen_zoom = o->scr_zoom;
    st->grid = o->grid != 0;
    st->canvas_grid = o->cnv_grid != 0;
    st->screen_grid = o->scr_grid != 0;
    st->ink = o->ink;
    st->paper = o->paper;
    st->hl_differs = o->hl_differs != 0;
    st->hl_changed = o->hl_changed != 0;
    st->hl_used = o->hl_used != 0;
    st->hl_screen_sel = o->scr_hl_sel != 0;
    st->ascii_jp = o->ascii_jp != 0;
    st->region_kind = o->raw_kind;
    st->region_sub_id = o->raw_sub_id;
    const st_CG_SOURCE_INFO *raw = (live != NULL) ? &live->src[CG_SOURCE_RAW] : NULL;
    st->region_offset = (raw != NULL && raw->available) ? raw->region_offset : (uint32_t)o->raw_offset;
    st->region_bit7 = o->raw_bit7 != 0;
    st->frozen = v->frozen;
    st->tool = o->cnv_tool;
    st->undo = cv_edit_undo_count(false);
    st->redo = cv_edit_undo_count(true);
    const char *ul = cv_edit_undo_label(false), *rl = cv_edit_undo_label(true);
    snprintf(st->undo_label, sizeof(st->undo_label), "%s", ul ? ul : "");
    snprintf(st->redo_label, sizeof(st->redo_label), "%s", rl ? rl : "");
    st->clipboard = cv_edit_clip_valid();
    snprintf(st->dialog, sizeof(st->dialog), "%s", cvm_dialog());
}

/** @brief Je bit volby nastavený? */
#define CVM_HAS(w, bit) (((w)->has >> (unsigned)(bit)) & 1u)

/** @brief Bity `set`, které mění obsah snímku okna (zdroj, region zdroje "region", zmrazení). */
#define CVM_SNAP_BITS                                                                                                                      \
    ((1ull << MCP_CG_WS_SOURCE) | (1ull << MCP_CG_WS_REGION) | (1ull << MCP_CG_WS_REGION_OFFSET) | (1ull << MCP_CG_WS_REGION_ORDER) | \
     (1ull << MCP_CG_WS_FREEZE))

/**
 * @brief Obnova snímku okna podle současných voleb a její vrácení (cg_view_mcp_set_refill());
 *        NULL = snímek se neobnovuje.
 */
static void (*s_cvm_refill)(bool undo) = NULL;

extern "C" void cg_view_mcp_set_refill(void (*fn)(bool undo))
{
    s_cvm_refill = fn;
}

/**
 * @brief Nastaví volby okna z volání (bez výběru, otevření a zmrazení; zmrazení řeší cvm_window()).
 * @param w Vstup; hodnoty v mezích (zajistí dispatch).
 */
static void cvm_set_opts(const st_MCP_CG_WIN_SET *w)
{
    st_CG_VIEW_UI *v = cv_ui();
    st_CG_VIEW_OPTS *o = &v->opts;
    if (CVM_HAS(w, MCP_CG_WS_SOURCE)) o->source = w->source;
    if (CVM_HAS(w, MCP_CG_WS_VIEW)) o->view = w->view;
    if (CVM_HAS(w, MCP_CG_WS_SHEET_WIDTH)) o->sheet_width = w->sheet_width;
    if (CVM_HAS(w, MCP_CG_WS_SETS_PLACE)) o->sets_place = w->sets_place;
    if (CVM_HAS(w, MCP_CG_WS_ZOOM)) o->zoom = w->zoom;
    if (CVM_HAS(w, MCP_CG_WS_CANVAS_ZOOM)) o->cnv_zoom = w->canvas_zoom;
    if (CVM_HAS(w, MCP_CG_WS_SCREEN_ZOOM)) o->scr_zoom = w->screen_zoom;
    if (CVM_HAS(w, MCP_CG_WS_GRID)) o->grid = w->grid ? 1 : 0;
    if (CVM_HAS(w, MCP_CG_WS_CANVAS_GRID)) o->cnv_grid = w->canvas_grid ? 1 : 0;
    if (CVM_HAS(w, MCP_CG_WS_SCREEN_GRID)) o->scr_grid = w->screen_grid ? 1 : 0;
    if (CVM_HAS(w, MCP_CG_WS_INK)) o->ink = w->ink;
    if (CVM_HAS(w, MCP_CG_WS_PAPER)) o->paper = w->paper;
    if (CVM_HAS(w, MCP_CG_WS_HL_DIFFERS)) o->hl_differs = w->hl_differs ? 1 : 0;
    if (CVM_HAS(w, MCP_CG_WS_HL_CHANGED)) o->hl_changed = w->hl_changed ? 1 : 0;
    if (CVM_HAS(w, MCP_CG_WS_HL_USED)) o->hl_used = w->hl_used ? 1 : 0;
    if (CVM_HAS(w, MCP_CG_WS_HL_SCREEN_SEL)) o->scr_hl_sel = w->hl_screen_sel ? 1 : 0;
    if (CVM_HAS(w, MCP_CG_WS_ASCII)) o->ascii_jp = w->ascii_jp ? 1 : 0;
    if (CVM_HAS(w, MCP_CG_WS_REGION)) {
        o->raw_kind = w->region_kind;
        o->raw_sub_id = w->region_sub_id;
    }
    if (CVM_HAS(w, MCP_CG_WS_REGION_OFFSET)) o->raw_offset = (int)w->region_offset;
    if (CVM_HAS(w, MCP_CG_WS_REGION_ORDER)) o->raw_bit7 = w->region_bit7 ? 1 : 0;
    if (CVM_HAS(w, MCP_CG_WS_TOOL)) o->cnv_tool = w->tool;
    if (CVM_HAS(w, MCP_CG_WS_SCREEN_CELL)) cv_screen_set_cursor(w->screen_col, w->screen_row);
}

/**
 * @brief Nastaví výběr archu z volání; kontrola proti archu podle voleb okna (po volání).
 *
 * @param call Volání (výsledek a podrobnosti chyby).
 * @param w    Vstup s bitem @ref MCP_CG_WS_SELECT.
 * @param live Snímek okna; smí být NULL.
 * @return true = výběr nastaven; false = chyba v `call->result` (výběr beze změny).
 */
static bool cvm_set_sel(st_MCP_CG_CALL *call, const st_MCP_CG_WIN_SET *w, const st_CG_SNAPSHOT *live)
{
    st_CG_VIEW_UI *v = cv_ui();
    st_CG_FONT f;
    st_CG_SHEET s;
    if (live == NULL || !cv_layout(live, &f, &s)) {
        call->result = MCP_CG_SOURCE_UNAVAILABLE;
        call->detail_code = (v->opts.source == (int)CG_SOURCE_PCG700_RAM || v->opts.source == (int)CG_SOURCE_PCG700_EFFECTIVE)
                                ? (int)MCP_CG_UNAVAIL_NO_PCG700
                                : (v->opts.source == (int)CG_SOURCE_RAW ? (int)MCP_CG_UNAVAIL_NO_REGION : (int)MCP_CG_UNAVAIL_NO_DATA);
        snprintf(call->detail, sizeof(call->detail), "%s", cg_query_source_to_str(v->opts.source));
        return false;
    }
    const unsigned cols = cg_sheet_cols(&s), rows = cg_sheet_rows(&s);
    if (w->sel_mode == (int)MCP_CG_SEL_RECT) {
        if (w->sel_cols < 1u || w->sel_rows < 1u || w->sel_col >= cols || w->sel_row >= rows || w->sel_cols > cols - w->sel_col ||
            w->sel_rows > rows - w->sel_row) {
            call->result = MCP_CG_SEL_OUT;
            call->detail_a = cols;
            call->detail_b = rows;
            return false;
        }
        v->anc_c = w->sel_col;
        v->anc_r = w->sel_row;
        v->cur_c = w->sel_col + w->sel_cols - 1u;
        v->cur_r = w->sel_row + w->sel_rows - 1u;
        v->scroll_req = true;
        return true;
    }
    const unsigned first_code = live->src[v->opts.source].first_code;
    int idx = -1;
    if (w->sel_mode == (int)MCP_CG_SEL_CODE) idx = cg_query_char_index(w->sel_set, w->sel_code, s.sets, s.per_set, first_code);
    else if (w->sel_index < s.sets * s.per_set) idx = (int)w->sel_index;
    if (idx < 0) {
        /* text RANGE_OUT bere stavbu zdroje z `info` */
        call->result = MCP_CG_RANGE_OUT;
        call->info.sets = s.sets;
        call->info.per_set = s.per_set;
        call->info.first_code = first_code;
        return false;
    }
    cv_select_char(&s, (unsigned)idx);
    return true;
}

/**
 * @brief Výsledek MCP neprovedeného zápisu do stroje podle důvodu posledního zápisu okna.
 * @return MCP_CG_HISTORY_PAST, MCP_CG_REPLAY_PAUSE, jinak MCP_CG_WRITE_FAILED.
 * @pre Volá se hned po neúspěšném zápisu okna (cg_window_write_error() platí pro něj).
 */
static en_MCP_CG_RESULT cvm_write_failed_result(void)
{
    switch (cg_window_write_error()) {
        case CG_WRITE_ERR_HISTORY_PAST:
            return MCP_CG_HISTORY_PAST;
        case CG_WRITE_ERR_REPLAY_PAUSE:
            return MCP_CG_REPLAY_PAUSE;
        default:
            return MCP_CG_WRITE_FAILED;
    }
}

/**
 * @brief Převede výsledek akce těla (en_CV_ACT_RES) na výsledek MCP.
 * @param call   Volání.
 * @param r      Výsledek akce.
 * @param live   Snímek okna.
 * @param target Zdroj, do kterého akce zapisuje (důvod blokace).
 * @param redo   Akce byla redo (výsledek "nic").
 */
static void cvm_act_result(st_MCP_CG_CALL *call, int r, const st_CG_SNAPSHOT *live, int target, bool redo)
{
    switch (r) {
        case CV_ACT_OK:
            call->result = MCP_CG_OK;
            break;
        case CV_ACT_BLOCKED: {
            const int why = cv_edit_blocked_for(live, target);
            call->result = MCP_CG_EDIT_BLOCKED;
            call->detail_code = why ? why : 1;
            break;
        }
        case CV_ACT_BUSY:
            call->result = MCP_CG_CANVAS_BUSY;
            break;
        case CV_ACT_TOO_LARGE:
            call->result = MCP_CG_SEL_TOO_LARGE;
            break;
        case CV_ACT_NO_CHARS:
            call->result = MCP_CG_SEL_NO_CHARS;
            break;
        case CV_ACT_NOT_SQUARE:
            call->result = MCP_CG_NOT_SQUARE;
            break;
        case CV_ACT_NEED_TWO:
            call->result = MCP_CG_NEED_TWO;
            break;
        case CV_ACT_NOTHING:
            call->result = redo ? MCP_CG_NOTHING_TO_REDO : MCP_CG_NOTHING_TO_UNDO;
            break;
        case CV_ACT_OTHER_SOURCE: {
            const char *n = cg_query_source_to_str(cv_edit_undo_tag(redo));
            call->result = MCP_CG_UNDO_OTHER_SOURCE;
            snprintf(call->detail, sizeof(call->detail), "%s", n ? n : "unknown");
            break;
        }
        case CV_ACT_NO_CGROM:
            call->result = MCP_CG_NO_CGROM;
            call->detail_code = 0;
            break;
        case CV_ACT_WRONG_SOURCE:
            call->result = MCP_CG_NEEDS_CGROM_SOURCE;
            break;
        case CV_ACT_WRITE_FAILED:
        default:
            call->result = cvm_write_failed_result();
            break;
    }
}

/**
 * @brief Zapíše soubor akce (`export`, `save_as_rom`, `save_characters`); existující cíl jen s `force`.
 * @param call Volání (cesta, `force`; výsledek a podrobnosti chyby).
 * @param data Obsah. @param len Délka. @param what Co se zapisuje (podrobnost chyby).
 * @return true = zapsáno (zpráva stavového řádku jako v okně).
 */
static bool cvm_write_file(st_MCP_CG_CALL *call, const void *data, size_t len, const char *what)
{
    const char *path = call->act.path;
    if (!call->act.force && g_file_test(path, G_FILE_TEST_EXISTS)) {
        call->result = MCP_CG_FILE_EXISTS;
        snprintf(call->detail, sizeof(call->detail), "%.*s", (int)sizeof(call->detail) - 1, path);
        return false;
    }
    int stage = 0, e = 0;
    if (!cv_write_file_raw(path, data, len, &stage, &e)) {
        static const char *const stages[] = {"cannot open the file", "writing failed", "closing failed"};
        call->result = MCP_CG_FILE_WRITE;
        snprintf(call->detail, sizeof(call->detail), "%.*s", (int)sizeof(call->detail) - 1, path);
        snprintf(call->detail2, sizeof(call->detail2), "%s", what);
        snprintf(call->detail3, sizeof(call->detail3), "%s: %s", stages[(stage >= 0 && stage < 3) ? stage : 0], g_strerror(e));
        return false;
    }
    call->act_out.bytes = (unsigned long long)len;
    cv_saved_message(path);
    return true;
}

static_assert((int)CG_XFORM_SHIFT_RIGHT - (int)CG_XFORM_SHIFT_LEFT == (int)MCP_CG_DIR_RIGHT &&
                  (int)CG_XFORM_SHIFT_UP - (int)CG_XFORM_SHIFT_LEFT == (int)MCP_CG_DIR_UP &&
                  (int)CG_XFORM_SHIFT_DOWN - (int)CG_XFORM_SHIFT_LEFT == (int)MCP_CG_DIR_DOWN,
              "shift transforms follow en_MCP_CG_DIR");
/* cv_act_restore() bere rozsah CV_RESTORE_*; akce MCP ho předává jako en_MCP_CG_SCOPE */
static_assert((int)MCP_CG_SCOPE_CHARACTER == CV_RESTORE_CHAR && (int)MCP_CG_SCOPE_SELECTION == CV_RESTORE_SELECTION &&
                  (int)MCP_CG_SCOPE_SET == CV_RESTORE_SET && (int)MCP_CG_SCOPE_EVERYTHING == CV_RESTORE_ALL,
              "cv_act_restore() takes the scope of en_MCP_CG_SCOPE");

/**
 * @brief Transformace posunu pro směr akce `shift`.
 * @param dir en_MCP_CG_DIR (dispatch zaručí rozsah).
 * @return en_CG_XFORM.
 */
static int cvm_shift_xform(int dir)
{
    return (int)CG_XFORM_SHIFT_LEFT + dir;
}

/** @brief Zapisuje akce do stroje? @param act en_MCP_CG_WIN_ACT. */
static bool cvm_act_writes(int act)
{
    return act != (int)MCP_CG_ACT_EXPORT && act != (int)MCP_CG_ACT_SAVE_AS_ROM && act != (int)MCP_CG_ACT_SAVE_CHARS;
}

/**
 * @brief Důvod chyby okna jako část textu MCP: první písmeno malé, bez tečky na konci.
 * @param dst Výstup. @param size Velikost. @param src Anglický text (msgid) okna.
 */
static void cvm_reason(char *dst, size_t size, const char *src)
{
    snprintf(dst, size, "%s", src);
    size_t n = strlen(dst);
    if (n > 0 && dst[n - 1] == '.') dst[--n] = '\0';
    if (n > 1 && dst[0] >= 'A' && dst[0] <= 'Z' && !(dst[1] >= 'A' && dst[1] <= 'Z')) dst[0] = (char)(dst[0] - 'A' + 'a');
}

/**
 * @brief Index znaku zadaného sadou a kódem v zobrazeném zdroji; mimo zdroj nastaví RANGE_OUT.
 * @param call Volání (výsledek a stavba zdroje do `info`).
 * @param s    Rozvržení zobrazeného zdroje.
 * @param live Snímek okna.
 * @param set  Sada. @param code Kód.
 * @return Index; -1 = mimo zdroj (`call->result` = RANGE_OUT).
 */
static int cvm_char_index(st_MCP_CG_CALL *call, const st_CG_SHEET *s, const st_CG_SNAPSHOT *live, unsigned set, unsigned code)
{
    const unsigned first_code = live->src[cv_ui()->opts.source].first_code;
    const int idx = cg_query_char_index(set, code, s->sets, s->per_set, first_code);
    if (idx < 0) {
        call->result = MCP_CG_RANGE_OUT;
        call->info.sets = s->sets;
        call->info.per_set = s->per_set;
        call->info.first_code = first_code;
    }
    return idx;
}

/**
 * @brief Akce `save_characters`: soubor ze zobrazeného zdroje jako tlačítko Save modálu Save Characters.
 *
 * Binární data: od prvního znaku (`first_*`, jinak první znak zdroje), `count` znaků (0 = do
 * konce zdroje), pořadí bitů z volání nebo volba okna `file_bit7`; po zápisu se pořadí uloží do
 * volby okna (jako modál). PNG: celý zdroj, pevný tvar archu.
 *
 * @param call Volání (výsledek, výstup). @param live Snímek okna. @param s Rozvržení; NULL = zdroj bez znaků.
 */
static void cvm_save_chars(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *live, const st_CG_SHEET *s)
{
    const st_MCP_CG_WIN_ACTION *a = &call->act;
    st_MCP_CG_WIN_ACT_OUT *out = &call->act_out;
    if (s == NULL) {
        call->result = MCP_CG_NOTHING_TO_EXPORT;
        return;
    }
    const unsigned chars = s->sets * s->per_set;
    const bool png = a->file_format == (int)MCP_CG_FILE_PNG;
    unsigned from = 0, count = chars;
    const bool bit7 = a->file_bit7 < 0 ? cv_ui()->opts.file_bit7 != 0 : a->file_bit7 != 0;
    if (!png) {
        if (a->has_first) {
            const int idx = cvm_char_index(call, s, live, a->first_set, a->first_code);
            if (idx < 0) return;
            from = (unsigned)idx;
        }
        count = a->count ? a->count : chars - from;
        if (count > chars - from) {
            call->result = MCP_CG_COUNT_OUT;
            call->detail_a = chars - from;
            return;
        }
    }
    size_t len = 0;
    uint8_t *data = cv_files_save_encode(live, png, from, count, bit7, &len);
    if (data == NULL) {
        call->result = MCP_CG_ENCODE_FAILED;
        call->detail_code = png ? 0 : 1;
        return;
    }
    const bool ok = cvm_write_file(call, data, len, png ? "PNG image" : "character data");
    g_free(data);
    if (!ok) return;
    out->chars = count;
    out->file_format = png ? MCP_CG_FILE_PNG : MCP_CG_FILE_BINARY;
    out->file_bit7 = bit7;
    if (!png) cv_ui()->opts.file_bit7 = bit7 ? 1 : 0;
}

/**
 * @brief Akce `load_characters`: soubor do zobrazeného zdroje jako tlačítko Load modálu Load Characters.
 *
 * Soubor se čte jako po souborovém dialogu okna (mez 4 MB); PNG se pozná podle signatury
 * a bere jen cíl. Načtení je jeden zápis do stroje a jeden krok undo (cv_files_load_run());
 * chyba obsahu nebo voleb = FILE_INVALID s důvodem okna. Modál Load Failed se neotevře.
 *
 * @param call Volání (výsledek, výstup). @param live Snímek okna. @param s Rozvržení; NULL = zdroj bez znaků.
 */
static void cvm_load_chars(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *live, const st_CG_SHEET *s)
{
    const st_MCP_CG_WIN_ACTION *a = &call->act;
    st_MCP_CG_WIN_ACT_OUT *out = &call->act_out;
    const int src = cv_ui()->opts.source;
    if (s == NULL) {
        cvm_act_result(call, CV_ACT_BLOCKED, live, src, false);
        return;
    }
    st_CV_LOAD lo;
    memset(&lo, 0, sizeof(lo));
    lo.mzf = a->mzf_body;
    lo.by_address = a->by_address;
    lo.pos = a->pos;
    lo.count = a->count;
    lo.map = a->by_code ? (int)CG_FILE_MAP_BY_CODE : (int)CG_FILE_MAP_LINEAR;
    lo.bit7 = a->file_bit7 < 0 ? cv_ui()->opts.file_bit7 != 0 : a->file_bit7 != 0;
    if (a->has_to) {
        const int idx = cvm_char_index(call, s, live, a->to_set, a->to_code);
        if (idx < 0) return;
        lo.to = (unsigned)idx;
    }
    uint8_t *data = NULL;
    size_t len = 0;
    int err_no = 0;
    const int rd = cv_files_read_path(a->path, &data, &len, &err_no);
    if (rd == 2) {
        call->result = MCP_CG_FILE_TOO_LARGE;
        snprintf(call->detail, sizeof(call->detail), "%.*s", (int)sizeof(call->detail) - 1, a->path);
        return;
    }
    if (rd != 0) {
        call->result = MCP_CG_FILE_READ;
        snprintf(call->detail, sizeof(call->detail), "%.*s", (int)sizeof(call->detail) - 1, a->path);
        snprintf(call->detail2, sizeof(call->detail2), "%s", err_no ? g_strerror(err_no) : "unknown error");
        return;
    }
    if (len == 0) {
        g_free(data);
        call->result = MCP_CG_FILE_INVALID;
        cvm_reason(call->detail, sizeof(call->detail), "The file is empty.");
        return;
    }
    const bool png = cv_files_is_png_data(data, len);
    if (png && a->bin_only[0]) {
        g_free(data);
        call->result = MCP_CG_PNG_OPTION;
        snprintf(call->detail, sizeof(call->detail), "%s", a->bin_only);
        return;
    }
    char reason[512];
    unsigned n = 0, changed = 0;
    const int rc = cv_files_load_run(live, data, len, png, &lo, false, &n, &changed, reason, sizeof(reason));
    g_free(data);
    if (rc == (int)CG_FILE_OK) {
        out->chars = n;
        out->changed = changed;
        out->file_format = png ? MCP_CG_FILE_PNG : MCP_CG_FILE_BINARY;
        out->file_bit7 = lo.bit7;
        return;
    }
    if (rc == CV_LOAD_BLOCKED) {
        cvm_act_result(call, CV_ACT_BLOCKED, live, src, false);
        return;
    }
    if (rc == CV_LOAD_WRITE_FAILED) {
        cvm_act_result(call, CV_ACT_WRITE_FAILED, live, src, false);
        return;
    }
    if (reason[0] == '\0') {
        /* zdroj bez znaků (snímek se mezitím nezměnil, rozvržení výše prošlo; obrana) */
        cvm_act_result(call, CV_ACT_BLOCKED, live, src, false);
        return;
    }
    call->result = MCP_CG_FILE_INVALID;
    cvm_reason(call->detail, sizeof(call->detail), reason);
}

/**
 * @brief Vykoná akci okna (výběr z volání už platí).
 * @param call Volání. @param live Snímek okna.
 */
static void cvm_action_do(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *live)
{
    st_MCP_CG_WIN_ACT_OUT *out = &call->act_out;
    const st_MCP_CG_WIN_ACTION *a = &call->act;
    st_CG_FONT f;
    st_CG_SHEET s;
    const bool lay = cv_layout(live, &f, &s);
    const int src = cv_ui()->opts.source;
    int r = CV_ACT_OK;
    switch (a->act) {
        case MCP_CG_ACT_FLIP_H:
        case MCP_CG_ACT_FLIP_V:
        case MCP_CG_ACT_ROTATE:
        case MCP_CG_ACT_SHIFT:
        case MCP_CG_ACT_INVERT:
        case MCP_CG_ACT_CLEAR:
        case MCP_CG_ACT_SWAP:
        case MCP_CG_ACT_RESTORE:
            if (!lay) {
                r = CV_ACT_BLOCKED;
                break;
            }
            if (a->act == MCP_CG_ACT_FLIP_H) r = cv_act_transform(live, &s, CG_XFORM_FLIP_H, &out->changed);
            else if (a->act == MCP_CG_ACT_FLIP_V) r = cv_act_transform(live, &s, CG_XFORM_FLIP_V, &out->changed);
            else if (a->act == MCP_CG_ACT_ROTATE) r = cv_act_transform(live, &s, CG_XFORM_ROTATE_CW, &out->changed);
            else if (a->act == MCP_CG_ACT_SHIFT) r = cv_act_transform(live, &s, cvm_shift_xform(a->dir), &out->changed);
            else if (a->act == MCP_CG_ACT_INVERT) r = cv_act_invert(live, &s, &out->changed);
            else if (a->act == MCP_CG_ACT_CLEAR) r = cv_act_clear(live, &s, &out->changed);
            else if (a->act == MCP_CG_ACT_SWAP) r = cv_act_swap(live, &s, &out->changed);
            else r = cv_act_restore(live, &s, a->scope, &out->changed);
            cvm_act_result(call, r, live, src, false);
            return;
        case MCP_CG_ACT_UNDO:
        case MCP_CG_ACT_REDO: {
            const bool redo = a->act == MCP_CG_ACT_REDO;
            const char *label = NULL;
            r = cv_act_undo(live, redo, &out->changed, &out->conflicts, &label);
            snprintf(out->label, sizeof(out->label), "%s", label ? label : "");
            cvm_act_result(call, r, live, src, redo);
            return;
        }
        case MCP_CG_ACT_REVERT_CGROM:
            r = cv_act_rom_revert(live, lay ? &s : NULL, a->scope == (int)MCP_CG_SCOPE_EVERYTHING, &out->changed);
            cvm_act_result(call, r, live, CG_SOURCE_CGROM, false);
            /* revert: CG-ROM je zobrazená, chybí jen původní (nainstalovaná) CG-ROM */
            if (call->result == MCP_CG_NO_CGROM) call->detail_code = MCP_CG_NO_CGROM_ORIGINAL;
            return;
        case MCP_CG_ACT_COPY_TO_CGRAM:
            r = cv_act_rom_copy(live, lay ? &s : NULL, a->scope == (int)MCP_CG_SCOPE_EVERYTHING, &out->changed);
            cvm_act_result(call, r, live, CG_SOURCE_CGRAM, false);
            return;
        case MCP_CG_ACT_EXPORT: {
            if (!lay) {
                call->result = MCP_CG_NOTHING_TO_EXPORT;
                return;
            }
            size_t len = 0;
            uint8_t *png = cv_export_encode(live, a->selection, a->scale, a->grid, &len);
            if (png == NULL || len < 24u) {
                g_free(png);
                call->result = MCP_CG_ENCODE_FAILED;
                call->detail_code = 0;
                return;
            }
            /* rozměr z hlavičky IHDR (big endian na offsetech 16 a 20) */
            out->width = (unsigned)png[16] << 24 | (unsigned)png[17] << 16 | (unsigned)png[18] << 8 | png[19];
            out->height = (unsigned)png[20] << 24 | (unsigned)png[21] << 16 | (unsigned)png[22] << 8 | png[23];
            (void)cvm_write_file(call, png, len, "PNG image");
            g_free(png);
            return;
        }
        case MCP_CG_ACT_SAVE_AS_ROM: {
            size_t len = 0;
            uint8_t *rom = cv_rom_save_data(live, &len);
            if (rom == NULL) {
                call->result = live->src[CG_SOURCE_CGROM].available ? MCP_CG_ENCODE_FAILED : MCP_CG_NO_CGROM;
                call->detail_code = 1;
                return;
            }
            (void)cvm_write_file(call, rom, len, "ROM image");
            g_free(rom);
            return;
        }
        case MCP_CG_ACT_SAVE_CHARS:
            cvm_save_chars(call, live, lay ? &s : NULL);
            return;
        case MCP_CG_ACT_LOAD_CHARS:
            cvm_load_chars(call, live, lay ? &s : NULL);
            return;
        default:
            call->result = MCP_CG_WRITE_FAILED;
            return;
    }
}

/**
 * @brief Nástroje okna: stav, nastavení a akce (kontrakt v cg_view_mcp.h).
 * @param call Volání. @param live Snímek okna (obnovuje ho s_cvm_refill v místě).
 * @param fresh Čerstvý snímek (zdroje, které stroj má); smí být NULL. @param window_open Okno je otevřené.
 * @param[out] open_req Požadavek na okno.
 */
static void cvm_window(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *live, const st_CG_SNAPSHOT *fresh, bool window_open, int *open_req)
{
    bool open = window_open;
    if (call->op == MCP_CG_OP_WIN_GET) {
        cvm_state(&call->state, live, open);
        return;
    }
    const char *dlg = cvm_dialog();
    if (dlg[0]) {
        call->result = MCP_CG_DIALOG_OPEN;
        snprintf(call->detail, sizeof(call->detail), "%s", dlg);
        return;
    }
    if (cv_canvas_busy()) {
        call->result = MCP_CG_CANVAS_BUSY;
        return;
    }
    st_CVM_SAVE sv;
    cvm_save(&sv);
    if (call->op == MCP_CG_OP_WIN_SET) {
        const st_MCP_CG_WIN_SET *w = &call->set;
        const st_CG_SNAPSHOT *machine = (fresh != NULL && fresh->valid) ? fresh : live;
        if (CVM_HAS(w, MCP_CG_WS_SOURCE) && machine != NULL && cvm_source_absent(call, machine, w->source)) return;
        cvm_set_opts(w);
        if (cv_ui()->opts.ink == cv_ui()->opts.paper) {
            cvm_restore(&sv);
            call->result = MCP_CG_SAME_COLORS;
            return;
        }
        /* uvolnění zmrazení platí před obnovou snímku (výběr se kontroluje proti datům, která okno
         * ukáže), zmrazení až po kontrole výběru (zmrazí se snímek podle nových voleb) */
        const bool freeze_set = CVM_HAS(w, MCP_CG_WS_FREEZE) != 0;
        if (freeze_set && !w->freeze) cv_ui()->frozen = false;
        /* snímek okna podle nových voleb zdroje: výběr i stav se počítají z rozvržení nového zdroje */
        const bool refill = (w->has & CVM_SNAP_BITS) != 0 && s_cvm_refill != NULL;
        if (refill) s_cvm_refill(false);
        if (CVM_HAS(w, MCP_CG_WS_SELECT) && !cvm_set_sel(call, w, live)) {
            /* chybné volání okno nezmění: volby, zmrazení i snímek zpět */
            cvm_restore(&sv);
            if (refill) s_cvm_refill(true);
            return;
        }
        if (freeze_set && w->freeze) cv_ui()->frozen = true;
        if (CVM_HAS(w, MCP_CG_WS_OPEN) && w->open != window_open) {
            *open_req = w->open ? 1 : 0;
            open = w->open;
        }
        if (CVM_HAS(w, MCP_CG_WS_FOCUS) && w->focus) cv_ui()->win_focus_req = true;
        cvm_state(&call->state, live, open);
        return;
    }
    /* WIN_ACTION */
    if (CVM_HAS(&call->act.sel, MCP_CG_WS_SELECT) && !cvm_set_sel(call, &call->act.sel, live)) {
        cvm_restore(&sv);
        return;
    }
    if (cvm_act_writes(call->act.act) && call->hist_in_past) {
        cvm_restore(&sv);
        call->result = MCP_CG_HISTORY_PAST;
        return;
    }
    if (live == NULL || !live->valid) {
        cvm_restore(&sv);
        call->result = MCP_CG_EDIT_BLOCKED;
        call->detail_code = 1;
        return;
    }
    cvm_action_do(call, live);
    if (call->result != MCP_CG_OK) {
        /* chybná akce okno nezmění: ani výběr z volání, ani zprávu stavového řádku */
        cvm_restore(&sv);
        return;
    }
    if (!window_open) {
        *open_req = 1;
        call->act_out.opened = true;
        open = true;
    }
    cvm_state(&call->state, live, open);
}

extern "C" void cg_view_mcp_run(st_MCP_CG_CALL *call, const st_CG_SNAPSHOT *live, const st_CG_SNAPSHOT *fresh, bool window_open, int *open_req)
{
    *open_req = -1;
    call->result = MCP_CG_OK;
    call->detail_code = 0;
    call->detail_a = call->detail_b = 0;
    call->detail[0] = call->detail2[0] = call->detail3[0] = 0;
    call->rgba = NULL;
    call->rgba_w = call->rgba_h = 0;
    memset(&call->info, 0, sizeof(call->info));
    call->info.region_kind = -1;
    call->info.bus_base = 0xFFFFFFFFu;
    call->info.screen_source = -1;

    switch (call->op) {
        case MCP_CG_OP_SOURCE_INFO:
        case MCP_CG_OP_CHARS_READ:
        case MCP_CG_OP_SHEET:
        case MCP_CG_OP_SCREEN_MAP:
            break;
        case MCP_CG_OP_WIN_GET:
        case MCP_CG_OP_WIN_SET:
        case MCP_CG_OP_WIN_ACTION:
            memset(&call->state, 0, sizeof(call->state));
            memset(&call->act_out, 0, sizeof(call->act_out));
            cvm_window(call, live, fresh, window_open, open_req);
            return;
        default:
            call->result = MCP_CG_NO_GUI;
            return;
    }
    if (fresh == NULL || !fresh->valid) {
        call->result = MCP_CG_NO_DATA;
        return;
    }
    cvm_machine_info(call, fresh);
    if (call->op == MCP_CG_OP_SCREEN_MAP) {
        cvm_screen(call, fresh);
        return;
    }
    const st_CG_SOURCE_INFO *s = cvm_resolve(call, fresh);
    if (s == NULL) return;
    if (call->op == MCP_CG_OP_CHARS_READ) cvm_chars_read(call, fresh, s);
    else if (call->op == MCP_CG_OP_SHEET) cvm_sheet(call, fresh, s);
    if (call->result != MCP_CG_OK && call->rgba != NULL) {
        free(call->rgba);
        call->rgba = NULL;
        call->rgba_w = call->rgba_h = 0;
    }
}

#endif /* defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS) */
