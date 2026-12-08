/**
 * @file   pcg_view_mcp.cpp
 * @brief  Vrstva těla okna PCG Editor pro volání MCP: stav okna, volby a akce stejnými funkcemi jako okno.
 *
 * Volání (`mcp_pcg_window.h`) přichází z háčku dispatch přes lepidlo okna na vlákně UI mezi
 * snímky ImGui. Vrstva nevolá ImGui: stav čte přes funkce těla (pv_ui(), pv_doc_*(),
 * pv_edit_*(), pv_project_*()), mění ho týmiž funkcemi, které volají tlačítka a klávesy okna,
 * a chyby vrací volajícímu místo modálů. Zprávy stavového řádku funkce těla nastaví stejně
 * jako po kliknutí (vidí je uživatel okna).
 *
 * Celý obsah souboru je pod `#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)` jako tělo okna.
 *
 * @par Vlákna
 * Jen UI vlákno, mimo snímek ImGui. Zápis do stroje a breakpoint blokují vlákno UI do zpracování
 * příkazu vláknem emulace (lepidlo okna, s časovým limitem).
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

#include "mzarch/mzarch_config.h"

#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)

#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "libs/igfd/ImGuiFileDialog.h"

#include "emulator/mzarch/mz1500/gdg/mz1500_pcg_file.h"
#include "ui-imgui/debugger/pcg/pcg_view_internal.h"
#include "ui-imgui/debugger/pcg/pcg_view_mcp.h"

static_assert(MCP_PCG_WIN_NAME_MAX == PCG_SPRITE_NAME_MAX, "MCP sprite name size must match the sprite module");
static_assert(MCP_PCG_WIN_SPRITES_MAX == PCG_SPRITES_MAX, "MCP sprite count must match the sprite module");
static_assert(MCP_PCG_WIN_PATH_MAX == PV_PATH_MAX, "MCP path size must match the window body");
static_assert(MCP_PCG_WIN_CHARS == MZ1500_PCG_CHARS, "MCP character count must match the PCG module");
static_assert(PCG_CNV_TOOL_PENCIL == 0 && PCG_CNV_TOOL_ERASER == 1 && PCG_CNV_TOOL_FILL == 2 && PCG_CNV_TOOL_RECT == 3 && PCG_CNV_TOOL_LINE == 4 &&
                  PCG_CNV_TOOL_PICK == 5,
              "canvas tool order is part of the MCP interface");

/** @brief Bity voleb `set`, které nejsou otevření ani fokus okna (s nimi se kontroluje tah na plátně). */
#define PM_SET_NOT_WINDOW (~((1ull << MCP_PCG_WIN_SET_OPEN) | (1ull << MCP_PCG_WIN_SET_FOCUS)))

/* ================================================================
 * Stav okna
 * ================================================================ */

/**
 * @brief Dialog okna, který je otevřený nebo se při příštím kreslení otevře.
 * @return en_MCP_PCG_WIN_DIALOG.
 */
static int pm_dialog(void)
{
    const st_PCG_VIEW_UI *pv = pv_ui();
    if (pv->export_open || pv->export_req) return MCP_PCG_WIN_DIALOG_EXPORT_PNG;
    if (pv->error_open) return MCP_PCG_WIN_DIALOG_EXPORT_FAILED;
    int d = pv_sprites_dialog();
    if (d != MCP_PCG_WIN_DIALOG_NONE) return d;
    d = pv_files_dialog();
    if (d != MCP_PCG_WIN_DIALOG_NONE) return d;
    if (pv_edit_write_dialog_open()) return MCP_PCG_WIN_DIALOG_WRITE_TO_MACHINE;
    d = pv_project_dialog();
    if (d != MCP_PCG_WIN_DIALOG_NONE) return d;
    /* souborové dialogy okna mají klíče "Pcg...Fch"; stav instance se čte bez ImGui (i v testech UI) */
    const std::string key = ImGuiFileDialog::Instance()->GetOpenedKey();
    if (key.compare(0, 3, "Pcg") == 0) return MCP_PCG_WIN_DIALOG_FILE_DIALOG;
    return MCP_PCG_WIN_DIALOG_NONE;
}

/**
 * @brief Vyplní stav okna.
 * @param st   Výstup; nesmí být NULL.
 * @param snap Snímek, který okno ukazuje.
 * @param a    Aktuální sestavení archu.
 * @param open Okno je (po volání) otevřené.
 */
static void pm_fill_state(st_MCP_PCG_WIN_STATE *st, const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *a, bool open)
{
    const st_PCG_VIEW_UI *pv = pv_ui();
    const st_PCG_VIEW_OPTS *o = &pv->opts;
    memset(st, 0, sizeof(*st));
    st->open = open;
    st->tab = o->tab;
    st->chars_view = o->chars_view;
    st->mode = pv_project_mode() ? PCG_VIEW_MODE_PROJECT : PCG_VIEW_MODE_LIVE;
    snprintf(st->project_name, sizeof(st->project_name), "%s", pv_project_name());
    snprintf(st->project_path, sizeof(st->project_path), "%s", pv_project_path());
    st->project_has_screen = pv_project_has_screen();
    st->frozen = pv->frozen;
    st->doc_dirty = pv_doc_dirty();
    st->planes_dirty = pv_project_planes_dirty();
    st->edit_blocked = pv_edit_blocked(snap);
    st->dialog = pm_dialog();
    st->canvas_busy = pv_canvas_busy();

    st_PCG_VIEW_LAYOUT lay;
    pv_layout_current(&lay);
    st->sheet_width = lay.width;
    if (!mz1500_pcg_view_layout_to_text(&lay, st->sections, sizeof(st->sections))) st->sections[0] = 0;
    st->sheet_rows = mz1500_pcg_view_layout_rows(a);
    st->layout_error = pv_layout_error_code();

    unsigned c0, r0, c1, r1;
    pv_sel_rect(&c0, &r0, &c1, &r1);
    st->sel_col = c0;
    st->sel_row = r0;
    st->sel_cols = c1 - c0 + 1u;
    st->sel_rows = r1 - r0 + 1u;
    st->sel_count = pv_sel_codes(a, st->sel_codes);
    st->first_code = pv_sel_first_code(a);
    st->cursor_col = pv->cur_c;
    st->cursor_row = pv->cur_r;
    st->cursor_code = mz1500_pcg_view_layout_code_at(a, pv->cur_c, pv->cur_r);

    pv_screen_sel_get(&c0, &r0, &c1, &r1);
    st->scr_col = c0;
    st->scr_row = r0;
    st->scr_cols = c1 - c0 + 1u;
    st->scr_rows = r1 - r0 + 1u;
    unsigned cc, cr;
    pv_screen_sel_cursor(&cc, &cr);
    st->cursor_cell = cr * MZ1500_SCREEN_COLS + cc;

    st->zoom = o->zoom;
    st->screen_zoom = o->scr_zoom;
    st->sprites_zoom = o->spr_zoom;
    st->canvas_zoom = o->cnv_zoom;
    st->view = o->view;
    st->palette_mode = o->palette_mode;
    st->screen_layers = o->scr_layers;
    st->tool = o->cnv_tool;
    st->hl_used = o->hl_used != 0;
    st->hl_changed = o->hl_changed != 0;
    st->screen_grid = o->scr_grid != 0;
    st->screen_hl_pcg = o->scr_hl_pcg != 0;
    st->canvas_grid = o->cnv_grid != 0;
    st->color_a = o->cnv_color_a;
    st->color_b = o->cnv_color_b;
    st->invert_planes = o->inv_mask;

    st->nsprites = pv_doc_count();
    for (unsigned i = 0; i < st->nsprites && i < MCP_PCG_WIN_SPRITES_MAX; i++) {
        const st_PCG_SPRITE *s = pv_doc_get((int)i);
        snprintf(st->sprites[i].name, sizeof(st->sprites[i].name), "%s", s->name);
        st->sprites[i].w = (uint8_t)s->w;
        st->sprites[i].h = (uint8_t)s->h;
    }
    st->active_sprite = pv_doc_active();
    st->undo = pv_edit_undo_count(false);
    st->redo = pv_edit_undo_count(true);
}

/* ================================================================
 * Pomocníci
 * ================================================================ */

/**
 * @brief Index spritu podle jména.
 * @param name Jméno.
 * @return Index, -1 = sprite toho jména není.
 */
static int pm_sprite_find(const char *name)
{
    for (unsigned i = 0; i < pv_doc_count(); i++) {
        if (strcmp(pv_doc_get((int)i)->name, name) == 0) return (int)i;
    }
    return -1;
}

/**
 * @brief Sprite akce: podle `sprite`, jinak aktivní.
 * @param call Volání (chyba do `result` a `detail`).
 * @return Index, -1 = chyba (SPRITE_NOT_FOUND nebo NO_ACTIVE_SPRITE).
 */
static int pm_action_sprite(st_MCP_PCG_WIN_CALL *call)
{
    if (call->act.has_sprite) {
        const int i = pm_sprite_find(call->act.sprite);
        if (i < 0) {
            call->result = MCP_PCG_WIN_SPRITE_NOT_FOUND;
            snprintf(call->detail, sizeof(call->detail), "%s", call->act.sprite);
        }
        return i;
    }
    const int i = pv_doc_active();
    if (i < 0) call->result = MCP_PCG_WIN_NO_ACTIVE_SPRITE;
    return i;
}

/** @brief Vyplní sprite výstupu akce podle indexu. */
static void pm_out_sprite(st_MCP_PCG_WIN_CALL *call, int i)
{
    const st_PCG_SPRITE *s = pv_doc_get(i);
    if (!s) return;
    call->out.has_sprite = true;
    call->out.sprite_index = i;
    snprintf(call->out.sprite.name, sizeof(call->out.sprite.name), "%s", s->name);
    call->out.sprite.w = (uint8_t)s->w;
    call->out.sprite.h = (uint8_t)s->h;
}

/**
 * @brief Ověří výběr archu a mapy z voleb proti sestavení.
 * @param call Volání (chyba do `result`).
 * @param s    Volby s bity výběru.
 * @param a    Sestavení, ve kterém má výběr ležet.
 * @return true = výběr platí (nebo není zadaný).
 */
static bool pm_sel_check(st_MCP_PCG_WIN_CALL *call, const st_MCP_PCG_WIN_SET *s, const st_PCG_VIEW_ARRANGE *a)
{
    const unsigned rows = mz1500_pcg_view_layout_rows(a);
    unsigned c = 0, r = 0;
    if ((MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SELECT_CODE) && !mz1500_pcg_view_layout_pos_of(a, s->select_code, &c, &r)) ||
        (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SEL_RECT) &&
         (s->sel_cols < 1 || s->sel_rows < 1 || s->sel_col + s->sel_cols > a->width || s->sel_row + s->sel_rows > rows))) {
        call->result = MCP_PCG_WIN_SEL_OUT;
        call->detail_w = a->width;
        call->detail_h = rows;
        return false;
    }
    if ((MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SCR_CELL) && s->scr_cell >= MZ1500_PCG_SCREEN_CELLS) ||
        (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SCR_RECT) && (s->scr_cols < 1 || s->scr_rows < 1 || s->scr_col + s->scr_cols > MZ1500_SCREEN_COLS ||
                                                               s->scr_row + s->scr_rows > MZ1500_SCREEN_ROWS))) {
        call->result = MCP_PCG_WIN_SCR_SEL_OUT;
        return false;
    }
    return true;
}

/**
 * @brief Nastaví výběr archu a mapy z voleb (po pm_sel_check()).
 * @param s Volby s bity výběru.
 * @param a Aktuální sestavení archu.
 */
static void pm_sel_apply(const st_MCP_PCG_WIN_SET *s, const st_PCG_VIEW_ARRANGE *a)
{
    st_PCG_VIEW_UI *pv = pv_ui();
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SELECT_CODE)) pv_select_code(a, s->select_code);
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SEL_RECT)) {
        /* jako tažení myší z levého horního do pravého dolního rohu */
        pv->anc_c = s->sel_col;
        pv->anc_r = s->sel_row;
        pv->cur_c = s->sel_col + s->sel_cols - 1u;
        pv->cur_r = s->sel_row + s->sel_rows - 1u;
        pv->scroll_req = true;
    }
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SCR_CELL))
        pv_screen_sel_set(s->scr_cell % MZ1500_SCREEN_COLS, s->scr_cell / MZ1500_SCREEN_COLS, 1, 1);
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SCR_RECT)) pv_screen_sel_set(s->scr_col, s->scr_row, s->scr_cols, s->scr_rows);
}

/**
 * @brief Stav okna, který akce mění dřív, než se ukáže, zda uspěje (výběr z parametrů, zprávy).
 *
 * pm_sel_apply() nastaví výběr před vlastní akcí, protože akce s ním pracuje; funkce těla
 * při chybě nastaví zprávu stavového řádku jako po kliknutí. Chybná akce má okno nechat beze
 * změny, proto se tento stav před pm_sel_apply() uloží (pm_win_save()) a při chybě vrátí
 * (pm_win_restore()).
 */
typedef struct st_PM_WIN_SAVE {
    unsigned anc_c, anc_r;           /**< kotva výběru archu */
    unsigned cur_c, cur_r;           /**< kurzor výběru archu */
    bool scroll_req;                 /**< požadavek na odrolování archu ke kurzoru */
    st_PV_SCREEN_SEL scr;            /**< kotva a kurzor výběru buněk mapy */
    char status_msg[sizeof(((st_PCG_VIEW_UI *)0)->status_msg)]; /**< zpráva stavového řádku */
    int status_frames;               /**< kolik snímků ji ještě ukazovat */
    en_UI_STATUS status_tone;        /**< barva zprávy */
} st_PM_WIN_SAVE;

/** @brief Uloží stav okna, který akce mění před ověřením úspěchu. @param out Výstup; nesmí být NULL. */
static void pm_win_save(st_PM_WIN_SAVE *out)
{
    const st_PCG_VIEW_UI *pv = pv_ui();
    out->anc_c = pv->anc_c;
    out->anc_r = pv->anc_r;
    out->cur_c = pv->cur_c;
    out->cur_r = pv->cur_r;
    out->scroll_req = pv->scroll_req;
    pv_screen_sel_save(&out->scr);
    memcpy(out->status_msg, pv->status_msg, sizeof(out->status_msg));
    out->status_frames = pv->status_frames;
    out->status_tone = pv->status_tone;
}

/** @brief Vrátí stav okna uložený pm_win_save(). @param in Uložený stav; nesmí být NULL. */
static void pm_win_restore(const st_PM_WIN_SAVE *in)
{
    st_PCG_VIEW_UI *pv = pv_ui();
    pv->anc_c = in->anc_c;
    pv->anc_r = in->anc_r;
    pv->cur_c = in->cur_c;
    pv->cur_r = in->cur_r;
    pv->scroll_req = in->scroll_req;
    pv_screen_sel_restore(&in->scr);
    memcpy(pv->status_msg, in->status_msg, sizeof(pv->status_msg));
    pv->status_frames = in->status_frames;
    pv->status_tone = in->status_tone;
}

/** @brief Převede výsledek editace těla na výsledek MCP. */
static int pm_edit_res(en_PV_EDIT_RES r, bool redo)
{
    switch (r) {
        case PV_EDIT_OK: return MCP_PCG_WIN_OK;
        case PV_EDIT_BLOCKED: return MCP_PCG_WIN_EDIT_BLOCKED;
        case PV_EDIT_BUSY: return MCP_PCG_WIN_CANVAS_BUSY;
        case PV_EDIT_SEL_TOO_LARGE: return MCP_PCG_WIN_SEL_TOO_LARGE;
        case PV_EDIT_SEL_NO_CHARS: return MCP_PCG_WIN_SEL_NO_CHARS;
        case PV_EDIT_NOT_SQUARE: return MCP_PCG_WIN_NOT_SQUARE;
        case PV_EDIT_NEED_TWO: return MCP_PCG_WIN_NEED_TWO;
        case PV_EDIT_NO_STEP: return redo ? MCP_PCG_WIN_NOTHING_TO_REDO : MCP_PCG_WIN_NOTHING_TO_UNDO;
        case PV_EDIT_WRITE_FAILED: return MCP_PCG_WIN_WRITE_FAILED;
        default: return MCP_PCG_WIN_PALETTE_FAILED;
    }
}

/**
 * @brief Převede chybu souboru těla na výsledek MCP a podrobnosti volání.
 * @param call Volání (výsledek a podrobnosti; podle `act.act` se rozliší, co nešlo složit).
 * @param e Chyba těla. @param content_result Výsledek pro neplatný obsah (PV_IO_CONTENT).
 */
static void pm_io_err(st_MCP_PCG_WIN_CALL *call, const st_PV_IO_ERR *e, int content_result)
{
    switch (e->kind) {
        case PV_IO_READ:
            call->result = MCP_PCG_WIN_FILE_READ;
            snprintf(call->detail, sizeof(call->detail), "%.*s", (int)sizeof(call->detail) - 1, e->msg);
            break;
        case PV_IO_TOO_LARGE:
            call->result = MCP_PCG_WIN_FILE_TOO_LARGE;
            break;
        case PV_IO_WRITE:
            call->result = MCP_PCG_WIN_FILE_WRITE;
            call->detail_code = e->step ? e->step : PV_IO_STEP_WRITE;
            snprintf(call->detail, sizeof(call->detail), "%.*s", (int)sizeof(call->detail) - 1,
                     e->msg[0] ? e->msg : (e->err_no ? g_strerror(e->err_no) : "-"));
            break;
        case PV_IO_CONTENT:
            call->result = content_result;
            call->detail_code = e->code;
            call->detail_x = e->x;
            call->detail_y = e->y;
            call->detail_rgba = e->rgba;
            call->detail_a = e->idx_a;
            call->detail_b = e->idx_b;
            call->detail_w = e->w;
            call->detail_h = e->h;
            call->detail_len = e->len;
            call->detail_from = e->from;
            break;
        case PV_IO_PNG_UNREADABLE:
            call->result = MCP_PCG_WIN_PNG_UNREADABLE;
            snprintf(call->detail, sizeof(call->detail), "%.*s", (int)sizeof(call->detail) - 1, e->msg);
            break;
        case PV_IO_BLOCKED:
            call->result = pv_canvas_busy() ? MCP_PCG_WIN_CANVAS_BUSY : MCP_PCG_WIN_EDIT_BLOCKED;
            break;
        case PV_IO_MACHINE:
            call->result = MCP_PCG_WIN_WRITE_FAILED;
            break;
        case PV_IO_NOTHING:
            call->result = MCP_PCG_WIN_NOTHING_TO_EXPORT;
            break;
        default:
            /* PV_IO_ENCODE: data nešla složit; co se skládalo, určuje akce */
            call->result = (call->act.act == MCP_PCG_WIN_ACT_PROJECT_SAVE) ? MCP_PCG_WIN_PROJECT_ENCODE : MCP_PCG_WIN_PNG_FAILED;
            break;
    }
}

/**
 * @brief Smí se zapsat do cílového souboru? Existující soubor jen s `force`.
 * @return true = smí; jinak FILE_EXISTS v `call`.
 */
static bool pm_target_ok(st_MCP_PCG_WIN_CALL *call)
{
    if (!call->act.force && g_file_test(call->act.path, G_FILE_TEST_EXISTS)) {
        call->result = MCP_PCG_WIN_FILE_EXISTS;
        snprintf(call->detail, sizeof(call->detail), "%.*s", (int)sizeof(call->detail) - 1, call->act.path);
        return false;
    }
    return true;
}

/**
 * @brief Zapíše data do cílového souboru akce a vyplní výstup (cesta, délka, formát); úspěch ohlásí stavový řádek.
 * @param call Volání. @param data Data (vlastní volající). @param len Délka.
 */
static void pm_write_out(st_MCP_PCG_WIN_CALL *call, const void *data, size_t len)
{
    st_PV_IO_ERR e;
    if (pv_write_file_raw(call->act.path, data, len, &e) != 0) {
        pm_io_err(call, &e, MCP_PCG_WIN_FILE_WRITE);
        return;
    }
    pv_status_saved(call->act.path);
    snprintf(call->out.path, sizeof(call->out.path), "%s", call->act.path);
    call->out.bytes = len;
}

/** @brief Je jméno spritu platné a nepoužívá ho jiný sprite než @p self? */
static bool pm_name_free(const char *name, int self)
{
    if (!mz1500_pcg_sprite_name_valid(name)) return false;
    const int i = pm_sprite_find(name);
    return i < 0 || i == self;
}

/* ================================================================
 * SET
 * ================================================================ */

/**
 * @brief Volby `set`: nejdřív ověří všechno, pak aplikuje (všechno, nebo nic).
 * @param call Volání. @param a Aktuální sestavení (může se změnit). @param open_req Požadavek na okno.
 */
static void pm_set(st_MCP_PCG_WIN_CALL *call, const st_PCG_VIEW_ARRANGE **a, int *open_req)
{
    const st_MCP_PCG_WIN_SET *s = &call->set;
    st_PCG_VIEW_UI *pv = pv_ui();
    const bool lay_change = MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SHEET_WIDTH) || MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SECTIONS);

    /* 1. ověření */
    st_PCG_VIEW_LAYOUT nl;
    st_PCG_VIEW_ARRANGE *trial = NULL;
    const st_PCG_VIEW_ARRANGE *target = *a;
    if (lay_change) {
        nl = pv->lay; /* upravované rozvržení okna; šířka podle voleb */
        if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SECTIONS) && !mz1500_pcg_view_layout_from_text(&nl, s->sections)) {
            call->result = MCP_PCG_WIN_LAYOUT_INVALID;
            return;
        }
        nl.width = MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SHEET_WIDTH) ? s->sheet_width : (unsigned)pv->opts.layout_width;
        if (!mz1500_pcg_view_layout_valid(&nl)) {
            call->result = MCP_PCG_WIN_LAYOUT_INVALID;
            return;
        }
        trial = (st_PCG_VIEW_ARRANGE *)g_malloc(sizeof(*trial)); /* asi 130 KB: na haldě */
        if (!mz1500_pcg_view_arrange_build(&nl, trial)) {
            g_free(trial);
            call->result = MCP_PCG_WIN_LAYOUT_TOO_TALL;
            return;
        }
        target = trial;
    }
    const bool ok_sel = pm_sel_check(call, s, target);
    g_free(trial);
    if (!ok_sel) return;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_FREEZE) && pv_project_mode()) {
        call->result = MCP_PCG_WIN_FREEZE_IN_PROJECT;
        return;
    }
    int spr = -1;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_ACTIVE_SPRITE)) {
        spr = pm_sprite_find(s->active_sprite);
        if (spr < 0) {
            call->result = MCP_PCG_WIN_SPRITE_NOT_FOUND;
            snprintf(call->detail, sizeof(call->detail), "%s", s->active_sprite);
            return;
        }
    }

    /* 2. aplikace */
    if (lay_change) {
        pv_layout_apply(&nl);
        *a = pv_arr_sync();
    }
    pm_sel_apply(s, *a);
    st_PCG_VIEW_OPTS *o = &pv->opts;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_TAB)) o->tab = s->tab;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_CHARS_VIEW)) o->chars_view = s->chars_view;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_ZOOM)) o->zoom = s->zoom;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SCREEN_ZOOM)) o->scr_zoom = s->screen_zoom;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SPRITES_ZOOM)) o->spr_zoom = s->sprites_zoom;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_CANVAS_ZOOM)) o->cnv_zoom = s->canvas_zoom;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_VIEW)) o->view = s->view;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_PALETTE_MODE)) o->palette_mode = s->palette_mode;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_HL_USED)) o->hl_used = s->hl_used ? 1 : 0;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_HL_CHANGED)) o->hl_changed = s->hl_changed ? 1 : 0;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SCREEN_LAYERS)) o->scr_layers = s->screen_layers;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SCREEN_GRID)) o->scr_grid = s->screen_grid ? 1 : 0;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_SCREEN_HL_PCG)) o->scr_hl_pcg = s->screen_hl_pcg ? 1 : 0;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_CANVAS_GRID)) o->cnv_grid = s->canvas_grid ? 1 : 0;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_TOOL)) o->cnv_tool = s->tool;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_COLOR_A)) o->cnv_color_a = s->color_a;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_COLOR_B)) o->cnv_color_b = s->color_b;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_INVERT_PLANES)) o->inv_mask = s->invert_planes;
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_FREEZE)) pv->frozen = s->freeze;
    if (spr >= 0) pv_doc_set_active(spr);
    /* `focus` true se `open` false odmítá už dispatch (protichůdný vstup) */
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_FOCUS) && s->focus) {
        pv->win_focus_req = true;
        *open_req = 1;
    }
    if (MCP_PCG_WIN_HAS(s->has, MCP_PCG_WIN_SET_OPEN)) *open_req = s->open ? 1 : 0;
    call->result = MCP_PCG_WIN_OK;
}

/* ================================================================
 * ACTION
 * ================================================================ */

/** @brief Zapsala by akce v režimu Live do stroje (brána historie)? */
static bool pm_act_writes_machine(int act)
{
    switch (act) {
        case MCP_PCG_WIN_ACT_UNDO:
        case MCP_PCG_WIN_ACT_REDO:
        case MCP_PCG_WIN_ACT_FLIP_H:
        case MCP_PCG_WIN_ACT_FLIP_V:
        case MCP_PCG_WIN_ACT_ROTATE:
        case MCP_PCG_WIN_ACT_SHIFT:
        case MCP_PCG_WIN_ACT_INVERT:
        case MCP_PCG_WIN_ACT_CLEAR:
        case MCP_PCG_WIN_ACT_SWAP:
        case MCP_PCG_WIN_ACT_CHARSET_LOAD:
            return true;
        default:
            return false;
    }
}

/** @brief Potřebuje akce platný snímek, který okno ukazuje? */
static bool pm_act_needs_data(int act)
{
    switch (act) {
        case MCP_PCG_WIN_ACT_SPRITE_RENAME:
        case MCP_PCG_WIN_ACT_SPRITE_DELETE:
        case MCP_PCG_WIN_ACT_SPRITE_DUPLICATE:
        case MCP_PCG_WIN_ACT_SPRITE_FROM_SELECTION:
        case MCP_PCG_WIN_ACT_PROJECT_OPEN:
        case MCP_PCG_WIN_ACT_BACK_TO_LIVE:
        case MCP_PCG_WIN_ACT_BREAK_ON_WRITE:
            return false;
        default:
            return true;
    }
}

/** @brief Formát MCP na en_PCG_TEXT_FORMAT (jen textové formáty). */
static int pm_text_fmt(int f)
{
    return f == MCP_PCG_WIN_FMT_ASM_PLANE ? PCG_TEXT_ASM_BY_PLANE : f == MCP_PCG_WIN_FMT_HEX24 ? PCG_TEXT_HEX24 : PCG_TEXT_ASM_BY_CHAR;
}

/** @brief Akce export. */
static void pm_export(st_MCP_PCG_WIN_CALL *call, const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *a)
{
    const st_MCP_PCG_WIN_ACTION *x = &call->act;
    int sprite = -1;
    if (x->what == MCP_PCG_WIN_WHAT_SPRITE && (sprite = pm_action_sprite(call)) < 0) return;
    if (x->what == MCP_PCG_WIN_WHAT_SELECTION && x->format != MCP_PCG_WIN_FMT_PNG) {
        static uint16_t codes[MZ1500_PCG_CHARS];
        if (pv_sel_codes(a, codes) == 0) {
            call->result = MCP_PCG_WIN_NOTHING_TO_EXPORT;
            return;
        }
    }
    if (!pm_target_ok(call)) return;
    size_t len = 0;
    unsigned w = 0, h = 0;
    void *data = NULL;
    if (x->format == MCP_PCG_WIN_FMT_PNG) {
        if (x->what == MCP_PCG_WIN_WHAT_SPRITE)
            data = pv_txe_png(snap, pv_doc_get(sprite), x->scale, x->grid, x->transparent, &len, &w, &h);
        else
            data = pv_export_encode(snap, a, x->what == MCP_PCG_WIN_WHAT_SELECTION, x->scale, x->grid, x->transparent, &len, &w, &h);
        if (!data) {
            call->result = MCP_PCG_WIN_PNG_FAILED;
            return;
        }
    } else {
        const bool sel = x->what == MCP_PCG_WIN_WHAT_SELECTION;
        char label[MCP_PCG_WIN_LABEL_MAX];
        if (x->has_label) snprintf(label, sizeof(label), "%s", x->label);
        else pv_txe_default_label(sel, sprite, label, sizeof(label));
        data = pv_txe_compose(snap, a, sel, sprite, pm_text_fmt(x->format), label, x->include_map, &len);
        if (!data) {
            call->result = MCP_PCG_WIN_NOTHING_TO_EXPORT;
            return;
        }
    }
    call->result = MCP_PCG_WIN_OK;
    pm_write_out(call, data, len);
    g_free(data);
    call->out.format = x->format;
    call->out.width = w;
    call->out.height = h;
}

/** @brief Formát sady znaků MCP na en_PCG_FILE_FORMAT. */
static int pm_file_fmt(int f)
{
    return f == MCP_PCG_WIN_FMT_PNG ? PCG_FILE_PNG : f == MCP_PCG_WIN_FMT_BIN_CHARS ? PCG_FILE_BIN_CHARS : PCG_FILE_BIN_PLANES;
}

/**
 * @brief Vlastní akce po nastavení výběru z parametrů (funkce těla).
 *
 * Při chybě (`call->result` jiný než OK) vrací dřív; výběr a zprávu stavového řádku vrátí
 * volající pm_action_run().
 *
 * @param call Volání. @param live Snímek stroje. @param snap Snímek, který okno ukazuje.
 * @param a Sestavení archu (může se změnit). @param project Okno bylo před akcí v režimu Project.
 */
static void pm_action_exec(st_MCP_PCG_WIN_CALL *call, const st_PCG_SNAPSHOT *live, const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE **a,
                           bool project)
{
    st_MCP_PCG_WIN_ACTION *x = &call->act;
    const int act = x->act;
    const bool edit = pm_act_writes_machine(act) && act != MCP_PCG_WIN_ACT_CHARSET_LOAD;
    if (edit && !pv_edit_ready_for(snap)) {
        call->result = pv_edit_blocked(snap) ? MCP_PCG_WIN_EDIT_BLOCKED : MCP_PCG_WIN_CANVAS_BUSY;
        return;
    }

    call->result = MCP_PCG_WIN_OK;
    unsigned changed = 0;
    switch (act) {
        case MCP_PCG_WIN_ACT_GRAB_FROM_SCREEN:
        case MCP_PCG_WIN_ACT_SPRITE_FROM_SELECTION: {
            const int i = (act == MCP_PCG_WIN_ACT_GRAB_FROM_SCREEN) ? pv_screen_grab(snap) : pv_sel_new_sprite(*a);
            if (i < 0) {
                call->result = (i == PV_SPRITE_ERR_FULL) ? MCP_PCG_WIN_SPRITE_LIST_FULL : MCP_PCG_WIN_SPRITE_TOO_LARGE;
                return;
            }
            if (x->has_name) (void)pv_sprites_rename(i, x->name);
            pm_out_sprite(call, i);
            break;
        }
        case MCP_PCG_WIN_ACT_SPRITE_RENAME: {
            const int i = pm_action_sprite(call);
            if (i < 0) return;
            if (!pm_name_free(x->name, i) || !pv_sprites_rename(i, x->name)) {
                call->result = MCP_PCG_WIN_SPRITE_NAME;
                return;
            }
            pm_out_sprite(call, i);
            break;
        }
        case MCP_PCG_WIN_ACT_SPRITE_DELETE: {
            const int i = pm_action_sprite(call);
            if (i < 0) return;
            snprintf(call->out.deleted, sizeof(call->out.deleted), "%s", pv_doc_get(i)->name);
            pv_sprites_delete(i);
            break;
        }
        case MCP_PCG_WIN_ACT_SPRITE_DUPLICATE: {
            const int i = pm_action_sprite(call);
            if (i < 0) return;
            const int k = pv_sprites_duplicate(i);
            if (k < 0) {
                call->result = MCP_PCG_WIN_SPRITE_LIST_FULL;
                return;
            }
            pm_out_sprite(call, k);
            break;
        }
        case MCP_PCG_WIN_ACT_EXPORT:
            pm_export(call, snap, *a);
            break;
        case MCP_PCG_WIN_ACT_PROJECT_SAVE: {
            if (!pm_target_ok(call)) return;
            st_PV_IO_ERR e;
            size_t bytes = 0;
            if (pv_project_save_path(snap, x->path, false, &e, &bytes) != 0) {
                pm_io_err(call, &e, MCP_PCG_WIN_FILE_WRITE);
                return;
            }
            snprintf(call->out.path, sizeof(call->out.path), "%s", x->path);
            call->out.bytes = bytes;
            break;
        }
        case MCP_PCG_WIN_ACT_PROJECT_OPEN: {
            if (!x->force && pv_project_needs_confirm()) {
                call->result = MCP_PCG_WIN_UNSAVED;
                return;
            }
            st_PV_IO_ERR e;
            bool ignored = false;
            if (pv_project_open_path(x->path, false, &e, &ignored) != 0) {
                pm_io_err(call, &e, MCP_PCG_WIN_PROJECT_INVALID);
                return;
            }
            call->out.sprites = pv_doc_count();
            call->out.sheet_ignored = ignored;
            break;
        }
        case MCP_PCG_WIN_ACT_BACK_TO_LIVE:
            if (!project) break;
            if (!x->force && pv_project_planes_dirty()) {
                call->result = MCP_PCG_WIN_UNSAVED_PLANES;
                return;
            }
            pv_project_back_to_live();
            break;
        case MCP_PCG_WIN_ACT_WRITE_TO_MACHINE: {
            if (!live->valid) {
                call->result = MCP_PCG_WIN_NO_DATA;
                return;
            }
            unsigned written = 0;
            bool palw = false;
            const en_PV_EDIT_RES r = pv_edit_write_machine(live, snap, x->palette, &written, &palw);
            call->result = pm_edit_res(r, false);
            call->out.written = written;
            call->out.palette_written = palw;
            call->out.machine_written = r == PV_EDIT_OK || r == PV_EDIT_PAL_FAILED;
            return;
        }
        case MCP_PCG_WIN_ACT_CHARSET_LOAD: {
            if (!pv_edit_ready_for(snap)) {
                call->result = pv_edit_blocked(snap) ? MCP_PCG_WIN_EDIT_BLOCKED : MCP_PCG_WIN_CANVAS_BUSY;
                return;
            }
            uint8_t *data = NULL;
            size_t len = 0;
            st_PV_IO_ERR e;
            if (pv_files_read_path(x->path, &data, &len, &e) != 0) {
                pm_io_err(call, &e, MCP_PCG_WIN_CHARSET_INVALID);
                return;
            }
            static const uint8_t k_png_sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
            const bool is_png = len >= 8 && memcmp(data, k_png_sig, 8) == 0;
            const int fmt = x->has_format ? pm_file_fmt(x->format) : (is_png ? PCG_FILE_PNG : PCG_FILE_BIN_PLANES);
            const int pal = x->has_palette_mode ? x->palette_mode : pv_ui()->opts.palette_mode;
            unsigned chars = 0;
            const int rc = pv_files_load(snap, data, len, fmt, x->first, pal, false, &e, &chars, &changed);
            g_free(data);
            if (rc != PCG_FILE_OK || e.kind != PV_IO_NONE) {
                pm_io_err(call, &e, MCP_PCG_WIN_CHARSET_INVALID);
                return;
            }
            call->out.chars = chars;
            call->out.changed = changed;
            call->out.machine_written = !project && changed > 0;
            break;
        }
        case MCP_PCG_WIN_ACT_CHARSET_SAVE: {
            if (!pm_target_ok(call)) return;
            const int pal = x->has_palette_mode ? x->palette_mode : pv_ui()->opts.palette_mode;
            size_t len = 0;
            uint8_t *data = pv_files_encode(snap, pm_file_fmt(x->has_format ? x->format : MCP_PCG_WIN_FMT_BIN_PLANES), x->first, x->count, pal, &len);
            if (!data) {
                call->result = MCP_PCG_WIN_PNG_FAILED;
                return;
            }
            pm_write_out(call, data, len);
            g_free(data);
            call->out.format = x->has_format ? x->format : MCP_PCG_WIN_FMT_BIN_PLANES;
            break;
        }
        case MCP_PCG_WIN_ACT_UNDO:
        case MCP_PCG_WIN_ACT_REDO: {
            const bool redo = act == MCP_PCG_WIN_ACT_REDO;
            unsigned conflicts = 0;
            const en_PV_EDIT_RES r = pv_edit_undo(snap, redo, &conflicts);
            call->result = pm_edit_res(r, redo);
            call->out.conflicts = conflicts;
            call->out.machine_written = !project && (r == PV_EDIT_OK || r == PV_EDIT_PAL_FAILED);
            return;
        }
        case MCP_PCG_WIN_ACT_FLIP_H:
        case MCP_PCG_WIN_ACT_FLIP_V:
        case MCP_PCG_WIN_ACT_ROTATE:
        case MCP_PCG_WIN_ACT_SHIFT: {
            static const en_PCG_EDIT_XFORM k_shift[4] = {PCG_EDIT_SHIFT_LEFT, PCG_EDIT_SHIFT_RIGHT, PCG_EDIT_SHIFT_UP, PCG_EDIT_SHIFT_DOWN};
            const en_PCG_EDIT_XFORM op = act == MCP_PCG_WIN_ACT_FLIP_H ? PCG_EDIT_FLIP_H
                                         : act == MCP_PCG_WIN_ACT_FLIP_V ? PCG_EDIT_FLIP_V
                                         : act == MCP_PCG_WIN_ACT_ROTATE ? PCG_EDIT_ROTATE_CW
                                                                         : k_shift[x->direction & 3];
            call->result = pm_edit_res(pv_edit_transform(snap, *a, op, &changed), false);
            break;
        }
        case MCP_PCG_WIN_ACT_INVERT:
            call->result = pm_edit_res(pv_edit_invert(snap, *a, x->has_planes ? x->planes : (unsigned)pv_ui()->opts.inv_mask, &changed), false);
            break;
        case MCP_PCG_WIN_ACT_CLEAR:
            call->result = pm_edit_res(pv_edit_clear_selection(snap, *a, &changed), false);
            break;
        case MCP_PCG_WIN_ACT_SWAP:
            call->result = pm_edit_res(pv_edit_swap(snap, *a, &changed), false);
            break;
        case MCP_PCG_WIN_ACT_SUGGEST_SECTION: {
            const st_PCG_VIEW_LAYOUT *lay = &pv_ui()->lay;
            unsigned i = 0;
            if (x->has_section) {
                if (x->section >= lay->nsections) {
                    call->result = MCP_PCG_WIN_SECTION_OUT;
                    call->detail_a = lay->nsections - 1u;
                    return;
                }
                i = x->section;
            } else {
                /* úsek znaku pod kurzorem: kód ze sestavení archu, úsek z upravovaného rozvržení;
                 * obojí je totéž rozvržení jen tehdy, když upravované rozvržení platí (jinak arch
                 * drží poslední platné a index úseku by patřil jinému rozvržení) */
                const int lerr = pv_layout_error_code();
                if (lerr != 0) {
                    call->result = MCP_PCG_WIN_LAYOUT_BROKEN;
                    call->detail_code = lerr;
                    return;
                }
                const int code = mz1500_pcg_view_layout_code_at(*a, pv_ui()->cur_c, pv_ui()->cur_r);
                if (code < 0) {
                    call->result = MCP_PCG_WIN_NO_SECTION_CHAR;
                    return;
                }
                i = mz1500_pcg_view_layout_section_of(lay, (unsigned)code);
            }
            st_PV_SUGGEST_OUT so;
            if (pv_section_suggest(snap, i, &so)) {
                call->out.suggested = true;
                call->out.rule = lay->sec[so.section];
                call->out.gw = so.sg.gw;
                call->out.gh = so.sg.gh;
                call->out.step_x = so.sg.step_x;
                call->out.step_y = so.sg.step_y;
                call->out.samples_x = so.sg.samples_x;
                call->out.samples_y = so.sg.samples_y;
                call->out.code_min = so.sg.code_min;
                call->out.code_max = so.sg.code_max;
                call->out.section = so.section;
                call->out.no_room = so.no_room;
            }
            break;
        }
        case MCP_PCG_WIN_ACT_BREAK_ON_WRITE: {
            st_PCG_BP_SPEC spec;
            memset(&spec, 0, sizeof(spec));
            const bool ok = (x->code >= 0) ? mz1500_pcg_screen_bp_char((unsigned)x->code, &spec) : mz1500_pcg_screen_bp_cell((unsigned)x->cell, &spec);
            int id = -1;
            const en_PCG_BP_RESULT r = ok ? pv_bp_create(&spec, &id) : PCG_BP_RESULT_FAILED;
            if (r == PCG_BP_RESULT_FAILED) {
                call->result = MCP_PCG_WIN_BP_FAILED;
                return;
            }
            call->out.bp_id = id;
            call->out.bp_created = r == PCG_BP_RESULT_CREATED;
            break;
        }
        default:
            call->result = MCP_PCG_WIN_NO_DATA;
            return;
    }
    if (edit) {
        call->out.changed = changed;
        call->out.machine_written = call->result == MCP_PCG_WIN_OK && !project && changed > 0;
    }
}

/**
 * @brief Akce `action`: ověření, výběr z parametrů, vlastní akce; všechno, nebo nic.
 *
 * Ověření, která nepotřebují výběr, proběhnou před jeho nastavením. Výběr archu a mapy
 * z parametrů se nastaví před vlastní akcí (pracuje s ním); když akce skončí chybou, vrátí
 * se výběr, kotva, kurzor, požadavek na odrolování a zpráva stavového řádku do stavu před
 * voláním (pm_win_save(), pm_win_restore()). Výjimka je MCP_PCG_WIN_PALETTE_FAILED: znaky se
 * zapsaly, stav po akci zůstává.
 *
 * @param call Volání. @param live Snímek stroje. @param snap Snímek, který okno ukazuje.
 * @param a Sestavení archu (může se změnit).
 */
static void pm_action_run(st_MCP_PCG_WIN_CALL *call, const st_PCG_SNAPSHOT *live, const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE **a)
{
    st_MCP_PCG_WIN_ACTION *x = &call->act;
    const int act = x->act;
    const bool project = pv_project_mode();
    if (!pm_sel_check(call, &x->sel, *a)) return;
    if (pm_act_needs_data(act) && !snap->valid) {
        call->result = MCP_PCG_WIN_NO_DATA;
        return;
    }
    if (call->hist_in_past && ((!project && pm_act_writes_machine(act)) || act == MCP_PCG_WIN_ACT_WRITE_TO_MACHINE)) {
        call->result = MCP_PCG_WIN_HISTORY_PAST;
        return;
    }
    /* ověření, která výběr nepotřebují: nejdřív, aby chyba nic nezměnila */
    if (act == MCP_PCG_WIN_ACT_WRITE_TO_MACHINE && !project) {
        call->result = MCP_PCG_WIN_NOT_PROJECT;
        return;
    }
    if ((act == MCP_PCG_WIN_ACT_GRAB_FROM_SCREEN || act == MCP_PCG_WIN_ACT_SPRITE_FROM_SELECTION) && x->has_name && !pm_name_free(x->name, -1)) {
        call->result = MCP_PCG_WIN_SPRITE_NAME;
        return;
    }
    st_PM_WIN_SAVE saved;
    pm_win_save(&saved);
    pm_sel_apply(&x->sel, *a);
    pm_action_exec(call, live, snap, a, project);
    if (call->result != MCP_PCG_WIN_OK && call->result != MCP_PCG_WIN_PALETTE_FAILED) pm_win_restore(&saved);
}

/* ================================================================
 * Vstupní bod
 * ================================================================ */

extern "C" void pcg_view_mcp_run(st_MCP_PCG_WIN_CALL *call, const st_PCG_SNAPSHOT *live, bool window_open, int *open_req)
{
    *open_req = -1;
    call->result = MCP_PCG_WIN_OK;
    call->detail_code = 0;
    call->detail_x = call->detail_y = 0;
    call->detail_rgba = 0;
    call->detail_a = call->detail_b = call->detail_w = call->detail_h = 0;
    call->detail_len = 0;
    call->detail_from = 0;
    call->detail[0] = 0;
    memset(&call->out, 0, sizeof(call->out));
    call->out.bp_id = -1;
    call->state_valid = false;

    const st_PCG_VIEW_ARRANGE *a = pv_arr_sync();
    const st_PCG_SNAPSHOT *snap = pv_effective_snap(live);

    if (call->op == MCP_PCG_WIN_OP_SET || call->op == MCP_PCG_WIN_OP_ACTION) {
        const int dlg = pm_dialog();
        if (dlg != MCP_PCG_WIN_DIALOG_NONE) {
            call->result = MCP_PCG_WIN_DIALOG_OPEN;
            call->detail_code = dlg;
        } else if (pv_canvas_busy() && (call->op == MCP_PCG_WIN_OP_ACTION || (call->set.has & PM_SET_NOT_WINDOW) != 0)) {
            call->result = MCP_PCG_WIN_CANVAS_BUSY;
        } else if (call->op == MCP_PCG_WIN_OP_SET) {
            pm_set(call, &a, open_req);
        } else {
            pm_action_run(call, live, snap, &a);
            if (call->result == MCP_PCG_WIN_OK && !window_open) {
                *open_req = 1;
                call->out.opened = true;
            }
        }
        /* akce mohla změnit rozvržení (návrh pravidla), režim (projekt) nebo snímek */
        a = pv_arr_sync();
        snap = pv_effective_snap(live);
    }
    const bool open_after = (*open_req == 1) ? true : (*open_req == 0) ? false : window_open;
    pm_fill_state(&call->state, snap, a, open_after);
    call->state_valid = true;
}

#endif /* (MZARCH == 1500) || defined(MZTEST_HEADLESS) */
