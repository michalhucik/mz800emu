/**
 * @file   cg_view_edit.cpp
 * @brief  Tělo okna Character Generator: editor znaků (cíl zápisu, pracovní kopie, zápis do stroje, undo, Restore from CG-ROM).
 *
 * Editovat jde zobrazený zdroj CG-RAM (MZ-800), RAM karty PCG-700 (MZ-700) nebo CG-ROM (všechny
 * stroje), když má data, jde zapisovat a pohled není zmrazený (cv_edit_blocked()). Restore from
 * CG-ROM jde jen u zdrojů s protějškem v CG-ROM (u zdroje CG-ROM ne; návrat dává nabídka CG-ROM). Každá úprava pracuje nad pracovní
 * kopií dat zdroje ze snímku (`s_work`; stav před úpravou v `s_before`), změněné znaky zapíše
 * do stroje jedním příkazem fronty (cg_window_write()) a teprve po úspěšném zápisu uloží jeden
 * krok undo (cg_undo.c). Selže-li zápis, nevznikne krok undo a stavový řádek ohlásí chybu.
 *
 * Undo a redo jsou dvoufázové: bajty kroku se zapíšou do pracovní kopie, ta do stroje a teprve
 * po úspěchu se posune zásobník. Krok jde vrátit jen nad zdrojem, do kterého se zapsal (značka
 * kroku = zdroj). Když znak kroku mezitím změnil program, krok se provede i tak a stavový řádek
 * varuje.
 *
 * Znaky zapsané oknem se jako Changed neoznačí (cv_prev_note_written()): značka Changed patří
 * změnám programu.
 *
 * Pohled Canvas (cv_canvas()) ukazuje výběr archu (nejvýš 8 x 8 znaků) jako jednu plochu velkých
 * bodů. Tah tužkou nebo gumou mění pracovní kopii a do stroje se zapisuje jednou za snímek UI
 * (cv_edit_flush(), po ui_window_end()); puštění tlačítka tah ukončí jedním krokem undo.
 * Obdélník a čára se tažením jen ukazují a zapíšou se při puštění; výplň hned. Tah, kterému se
 * plátno přestalo kreslit (jiný pohled, zavření okna), se dokončí; stav tažení se nuluje dřív, než
 * se tah ukončí (jinak by se ukončení zacyklilo). Selže-li zápis uprostřed tahu, krok undo nese
 * jen skutečně zapsané body a další pohyb s drženým tlačítkem nekreslí.
 *
 * Celý obsah souboru je pod `#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)`.
 *
 * @par Vlákna
 * Jen UI vlákno. Zápis do stroje blokuje vlákno UI do vyřízení příkazu vláknem emulace.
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

#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"
#include "emulator/debugger/cg/cg_undo.h"
#include "ui-imgui/debugger/cg/cg_view_internal.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"
#include "ui-imgui/uikit/ui_shortcut.h"

/** @brief Data zdroje před úpravou (začátek tahu, jednorázová operace). */
static uint8_t s_before[CG_SRC_BYTES_MAX];
/** @brief Pracovní kopie dat zdroje: úpravy mění ji, do stroje jdou změněné znaky. */
static uint8_t s_work[CG_SRC_BYTES_MAX];
/**
 * @brief Data tahu tak, jak se skutečně zapsala do stroje: na začátku tahu kopie dat zdroje, po každém
 *        úspěšném zápisu se do nich přenesou zapsané znaky z `s_work`. Z nich bere krok undo tahu stav
 *        "po", takže při selhání zápisu uprostřed tahu nenese body, které se nezapsaly.
 */
static uint8_t s_written[CG_SRC_BYTES_MAX];
/** @brief Body náhledu tvaru (obdélník, čára) nad nulovými daty; kreslí se přes plátno. */
static uint8_t s_preview[CG_SRC_BYTES_MAX];
/** @brief Schránka okna (jedna, neukládá se); nese obraz znaků (levý bod v bitu 0), takže jde i mezi zdroji. */
static st_CG_CLIP s_clip;

/**
 * @brief Stav editoru (jediná instance).
 *
 * Invarianty: zásobník je inicializovaný od prvního použití (`init`); `restore_confirm` je true,
 * dokud je otevřené potvrzení rozsahu `restore_scope`. Při `stroke == false` jsou pole tahu bez
 * významu; jinak `pending_set` je podmnožina `stroke_set`, `written_set` obsahuje znaky tahu, které
 * se už zapsaly do cíle `stroke_src`, a jejich zapsané bajty drží `s_written`.
 */
typedef struct st_CV_EDIT {
    bool init;                  /**< zásobník je inicializovaný */
    st_CG_UNDO undo;            /**< zásobník undo (přežije zavření okna, neukládá se) */
    bool restore_confirm;       /**< potvrzení Restore from CG-ROM je otevřené */
    int restore_scope;          /**< rozsah čekající na potvrzení (CV_RESTORE_SET nebo CV_RESTORE_ALL) */
    bool stroke;                /**< probíhá tah (tužka, guma) */
    int stroke_src;             /**< cíl tahu (en_CG_SOURCE): zbytek tahu se zapíše sem, i když se zdroj změní */
    unsigned stroke_bytes;      /**< velikost dat cíle tahu v bajtech */
    const char *stroke_label;   /**< popis kroku tahu (N_()) */
    st_CG_CHARSET stroke_set;   /**< znaky změněné tahem */
    st_CG_CHARSET pending_set;  /**< znaky změněné od posledního zápisu do cíle */
    st_CG_CHARSET written_set;  /**< znaky tahu, které se zapsaly do cíle */
} st_CV_EDIT;

/** @brief Stav editoru. */
static st_CV_EDIT s_ed;

/** @brief Stav myši plátna: nic se neděje. */
#define CV_DRAG_NONE 0
/** @brief Stav myši plátna: tah tužkou nebo gumou. */
#define CV_DRAG_STROKE 1
/** @brief Stav myši plátna: tažení obdélníku nebo čáry (náhled). */
#define CV_DRAG_SHAPE 2
/** @brief Stav myši plátna: tažení skončilo (Esc, selhání zápisu), čeká se na puštění tlačítek. */
#define CV_DRAG_WAIT 3

/**
 * @brief Stav plátna (jediná instance).
 *
 * Invarianty: `cv` platí jen při `has_cv` (plátno z posledního kreslení); `drag_cv` je plátno, nad
 * kterým začalo tažení (platí při `drag` STROKE nebo SHAPE); `hover_x`, `hover_y` jsou -1, když myš
 * není nad bodem plátna; `frame` je ImGui::GetFrameCount() posledního kreslení plátna.
 */
typedef struct st_CV_CANVAS {
    st_CG_CANVAS cv;      /**< plátno z posledního kreslení */
    bool has_cv;          /**< plátno existuje (výběr nejvýš 8 x 8 s aspoň jedním znakem) */
    int px;               /**< px obrazovky na bod v posledním kreslení */
    int hover_x, hover_y; /**< bod pod myší, -1 = mimo */
    int drag;             /**< CV_DRAG_* */
    int button;           /**< tlačítko tažení: 0 levé, 1 pravé */
    int tool;             /**< nástroj tažení (en_CG_CNV_TOOL) */
    bool on;              /**< hodnota bodů tažení: true bod, false pozadí */
    int ax, ay;           /**< kotva tvaru (bod stisku) */
    int lx, ly;           /**< minulý bod tahu, u tvaru protější roh */
    st_CG_CANVAS drag_cv; /**< plátno, nad kterým tažení začalo */
    int frame;            /**< snímek ImGui posledního kreslení plátna */
    bool focus_req;       /**< plocha plátna má při příštím kreslení převzít fokus klávesnice */
} st_CV_CANVAS;

/** @brief Stav plátna. */
static st_CV_CANVAS s_cnv;

static void cv_stroke_end(void);

/** @brief Inicializuje zásobník při prvním použití. */
static void cv_edit_init_once(void)
{
    if (s_ed.init) return;
    s_ed.init = true;
    cg_undo_init(&s_ed.undo, CG_UNDO_DEFAULT_LIMIT);
}

void cv_edit_reset(void)
{
    cv_edit_init_once();
    cg_undo_free(&s_ed.undo);
    s_ed.restore_confirm = false;
    s_ed.restore_scope = CV_RESTORE_CHAR;
    s_ed.stroke = false;
    s_ed.stroke_label = NULL;
    cg_charset_clear(&s_ed.stroke_set);
    cg_charset_clear(&s_ed.pending_set);
    cg_charset_clear(&s_ed.written_set);
    memset(&s_cnv, 0, sizeof(s_cnv));
    s_cnv.hover_x = s_cnv.hover_y = -1;
    s_clip.valid = false;
}

bool cv_canvas_busy(void)
{
    return s_cnv.drag == CV_DRAG_STROKE || s_cnv.drag == CV_DRAG_SHAPE;
}

unsigned cv_edit_undo_count(bool redo)
{
    cv_edit_init_once();
    return cg_undo_count(&s_ed.undo, redo);
}

bool cv_edit_restore_confirm_open(void)
{
    return s_ed.restore_confirm;
}

const char *cv_edit_undo_label(bool redo)
{
    cv_edit_init_once();
    return cg_undo_can(&s_ed.undo, redo) ? cg_undo_label(&s_ed.undo, redo) : NULL;
}

int cv_edit_undo_tag(bool redo)
{
    cv_edit_init_once();
    return cg_undo_can(&s_ed.undo, redo) ? cg_undo_tag(&s_ed.undo, redo) : -1;
}

bool cv_edit_clip_valid(void)
{
    return s_clip.valid;
}

int cv_edit_blocked_for(const st_CG_SNAPSHOT *snap, int source)
{
    if (source < 0 || source >= CG_SOURCE_COUNT) return CG_EDIT_BLOCKED_NO_DATA;
    const st_CG_SOURCE_INFO *src = &snap->src[source];
    if (!snap->valid || !src->available || src->bytes < CG_CHAR_BYTES) return CG_EDIT_BLOCKED_NO_DATA;
    /* zapisovat umí lepidlo jen CG-RAM, RAM karty PCG-700 a CG-ROM; efektivní generátor
     * a surový region zůstávají jen ke čtení */
    if ((source != CG_SOURCE_CGRAM && source != CG_SOURCE_PCG700_RAM && source != CG_SOURCE_CGROM) || !src->writable)
        return CG_EDIT_BLOCKED_READ_ONLY;
    if (cv_ui()->frozen) return CG_EDIT_BLOCKED_FROZEN;
    return CG_EDIT_OK;
}

int cv_edit_blocked(const st_CG_SNAPSHOT *snap)
{
    return cv_edit_blocked_for(snap, cv_ui()->opts.source);
}

const char *cv_edit_blocked_text(int reason)
{
    switch (reason) {
        case CG_EDIT_BLOCKED_NO_DATA:
            return _("Character data is not available.");
        case CG_EDIT_BLOCKED_READ_ONLY:
            return _("This source is read-only.");
        case CG_EDIT_BLOCKED_FROZEN:
            return _("Unfreeze the view to edit.");
        default:
            return "";
    }
}

/**
 * @brief Jde teď začít úpravu (editace povolená, neprobíhá tah ani tažení)?
 * @param snap Snímek.
 * @return true = jde.
 */
static bool cv_edit_ready(const st_CG_SNAPSHOT *snap)
{
    return cv_edit_blocked(snap) == CG_EDIT_OK && !s_ed.stroke && !cv_canvas_busy();
}

/**
 * @brief Důvod, proč teď nejde začít úpravu (cv_edit_ready() jako výsledek akce).
 * @param snap Snímek.
 * @return @ref CV_ACT_OK, @ref CV_ACT_BLOCKED nebo @ref CV_ACT_BUSY.
 */
static int cv_edit_ready_res(const st_CG_SNAPSHOT *snap)
{
    if (cv_edit_blocked(snap) != CG_EDIT_OK) return CV_ACT_BLOCKED;
    if (s_ed.stroke || cv_canvas_busy()) return CV_ACT_BUSY;
    return CV_ACT_OK;
}

/**
 * @brief Výsledek zápisu jednorázové operace a počet změněných znaků.
 * @param written Zápis cv_edit_commit*() uspěl.
 * @param ch      Změněné znaky.
 * @param[out] changed Počet změněných znaků (při neúspěchu 0); smí být NULL.
 * @return @ref CV_ACT_OK nebo @ref CV_ACT_WRITE_FAILED.
 */
static int cv_act_done(bool written, const st_CG_CHARSET *ch, unsigned *changed)
{
    if (changed) *changed = written ? cg_charset_count(ch) : 0u;
    return written ? CV_ACT_OK : CV_ACT_WRITE_FAILED;
}

/**
 * @brief Začne jednorázovou operaci nad zdrojem @p source: before = work = data zdroje ze snímku.
 *
 * Kopie se dělá předem, protože po zápisu do stroje se data snímku mění až v dalším snímku UI.
 *
 * @param snap   Snímek s editovatelným zdrojem.
 * @param source Cílový zdroj (en_CG_SOURCE); obvykle zobrazený, u Copy to CG-RAM i jiný.
 * @param[out] d Sada nad pracovní kopií (znaky a pořadí bitů zdroje).
 */
static void cv_edit_op_begin_src(const st_CG_SNAPSHOT *snap, int source, st_CG_DATA *d)
{
    const st_CG_SOURCE_INFO *src = &snap->src[source];
    memcpy(s_before, src->data, src->bytes);
    memcpy(s_work, src->data, src->bytes);
    d->data = s_work;
    d->chars = src->bytes / CG_CHAR_BYTES;
    d->order = src->order;
}

/**
 * @brief Začne jednorázovou operaci nad zobrazeným zdrojem (cv_edit_op_begin_src()).
 * @param snap Snímek s editovatelným zdrojem.
 * @param[out] d Sada nad pracovní kopií.
 */
static void cv_edit_op_begin(const st_CG_SNAPSHOT *snap, st_CG_DATA *d)
{
    cv_edit_op_begin_src(snap, cv_ui()->opts.source, d);
}

/**
 * @brief Ohlásí neúspěšný zápis do stroje ve stavovém řádku podle důvodu z lepidla (cg_window_write_error()).
 *
 * V minulosti historie kroku zpět řekne, co udělat (Go to end nebo Resume live here), při
 * odmítnutí záznamem vstupů v pauze mezi hranicemi snímků také (spustit emulaci a znovu
 * pozastavit; tlačítko pauzy staví na konci snímku); obojí tónem varování. Jinak obecná chyba.
 */
void cv_edit_write_failed(void)
{
    switch (cg_window_write_error()) {
        case CG_WRITE_ERR_HISTORY_PAST:
            cv_status_message(_("The machine is in the past of the step-back history; use Go to end or Resume live here first."), UI_STATUS_WARN);
            return;
        case CG_WRITE_ERR_REPLAY_PAUSE:
            cv_status_message(_("While recording a replay, edits are refused in a pause between frame boundaries; run the emulation and pause it again."),
                              UI_STATUS_WARN);
            return;
        default:
            break;
    }
    cv_status_message(_("Writing to the machine failed."), UI_STATUS_ERROR);
}

/**
 * @brief Zapíše změněné znaky pracovní kopie do zdroje @p source a uloží jeden krok undo se značkou zdroje.
 * @param snap    Snímek (zdroj a jeho velikost).
 * @param source  Cílový zdroj (en_CG_SOURCE), týž jako při cv_edit_op_begin_src().
 * @param changed Změněné znaky; prázdná množina = nic (true).
 * @param label   Popis kroku undo (N_(), překládá se až při zobrazení).
 * @return true = zapsáno (nebo nebylo co); false = zápis selhal, krok undo nevznikl, stroj beze změny.
 */
static bool cv_edit_commit_src(const st_CG_SNAPSHOT *snap, int source, const st_CG_CHARSET *changed, const char *label)
{
    if (cg_charset_count(changed) == 0) return true;
    const st_CG_SOURCE_INFO *src = &snap->src[source];
    if (!cg_window_write((en_CG_SOURCE)source, s_work, src->bytes, changed)) {
        cv_edit_write_failed();
        return false;
    }
    cv_prev_note_written(source, s_work, src->bytes, changed);
    cv_edit_init_once();
    (void)cg_undo_push(&s_ed.undo, label, (unsigned)source, s_before, s_work, src->bytes / CG_CHAR_BYTES, changed);
    return true;
}

/**
 * @brief Zapíše změněné znaky pracovní kopie do zobrazeného zdroje a uloží jeden krok undo (cv_edit_commit_src()).
 * @param snap    Snímek.
 * @param changed Změněné znaky.
 * @param label   Popis kroku undo (N_()).
 * @return Jako cv_edit_commit_src().
 */
static bool cv_edit_commit(const st_CG_SNAPSHOT *snap, const st_CG_CHARSET *changed, const char *label)
{
    return cv_edit_commit_src(snap, cv_ui()->opts.source, changed, label);
}

/**
 * @brief Znaky výběru (po řádcích pozic, bez prázdných míst a znaků mimo zdroj).
 * @param s     Rozvržení.
 * @param chars Počet znaků zdroje.
 * @param[out] out Indexy; místo pro @ref CG_CHARS_MAX položek.
 * @return Počet znaků.
 */
static unsigned cv_sel_chars(const st_CG_SHEET *s, unsigned chars, uint16_t out[CG_CHARS_MAX])
{
    unsigned c0, r0, c1, r1, n = 0;
    cv_sel_rect(&c0, &r0, &c1, &r1);
    for (unsigned r = r0; r <= r1; r++) {
        for (unsigned c = c0; c <= c1; c++) {
            const int ch = cg_sheet_char_at(s, c, r);
            if (ch >= 0 && (unsigned)ch < chars && n < CG_CHARS_MAX) out[n++] = (uint16_t)ch;
        }
    }
    return n;
}

unsigned cv_edit_sel_list(const st_CG_SHEET *s, unsigned chars, uint16_t out[CG_CHARS_MAX])
{
    return cv_sel_chars(s, chars, out);
}

int cv_edit_op_start_to(const st_CG_SNAPSHOT *snap, int source, st_CG_DATA *d)
{
    /* rozpracovaný tah se dokončí vlastním krokem undo dřív, než se přepíše stav před úpravou */
    if (cv_canvas_busy() || s_ed.stroke) cv_edit_end_drag();
    const int reason = cv_edit_blocked_for(snap, source);
    if (reason != CG_EDIT_OK) return reason;
    cv_edit_op_begin_src(snap, source, d);
    return CG_EDIT_OK;
}

bool cv_edit_op_finish_to(const st_CG_SNAPSHOT *snap, int source, const st_CG_CHARSET *changed, const char *label)
{
    return cv_edit_commit_src(snap, source, changed, label);
}

int cv_edit_op_start(const st_CG_SNAPSHOT *snap, st_CG_DATA *d)
{
    return cv_edit_op_start_to(snap, cv_ui()->opts.source, d);
}

bool cv_edit_op_finish(const st_CG_SNAPSHOT *snap, const st_CG_CHARSET *changed, const char *label)
{
    return cv_edit_commit(snap, changed, label);
}

/**
 * @brief Ohlásí ve stavovém řádku, proč editace nejde (tón varování).
 * @param reason Důvod z cv_edit_blocked().
 */
static void cv_edit_report_blocked(int reason)
{
    if (reason != CG_EDIT_OK) cv_status_message(cv_edit_blocked_text(reason), UI_STATUS_WARN);
}

int cv_act_clear(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, unsigned *changed)
{
    if (changed) *changed = 0;
    const int ready = cv_edit_ready_res(snap);
    if (ready != CV_ACT_OK) return ready;
    static uint16_t list[CG_CHARS_MAX];
    st_CG_DATA d;
    cv_edit_op_begin(snap, &d);
    const unsigned n = cv_sel_chars(s, d.chars, list);
    if (n == 0) return CV_ACT_NO_CHARS;
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    cg_edit_clear(&d, list, n, &ch);
    return cv_act_done(cv_edit_commit(snap, &ch, N_("Clear")), &ch, changed);
}

/**
 * @brief Vymaže znaky výběru (jeden krok undo; cv_act_clear()).
 * @param snap Snímek.
 * @param s    Rozvržení.
 */
static void cv_edit_clear_selection(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    (void)cv_act_clear(snap, s, NULL);
}

int cv_act_undo(const st_CG_SNAPSHOT *snap, bool redo, unsigned *changed, unsigned *conflicts_out, const char **label)
{
    if (changed) *changed = 0;
    if (conflicts_out) *conflicts_out = 0;
    if (label) *label = NULL;
    cv_edit_init_once();
    const int ready = cv_edit_ready_res(snap);
    if (ready != CV_ACT_OK) return ready;
    st_CG_UNDO *u = &s_ed.undo;
    if (!cg_undo_can(u, redo)) return CV_ACT_NOTHING;
    const int source = cv_ui()->opts.source;
    if (cg_undo_tag(u, redo) != source) {
        cv_status_message(_("The last change belongs to another source."), UI_STATUS_WARN);
        return CV_ACT_OTHER_SOURCE;
    }
    const char *step_label = cg_undo_label(u, redo);
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    const unsigned chars = src->bytes / CG_CHAR_BYTES;
    memcpy(s_work, src->data, src->bytes);
    const unsigned conflicts = cg_undo_conflicts(u, redo, s_work, chars);
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    if (!cg_undo_apply(u, redo, s_work, chars, &ch)) return CV_ACT_NOTHING;
    if (!cg_window_write((en_CG_SOURCE)source, s_work, src->bytes, &ch)) {
        /* příkaz fronty při chybě nezapíše nic: stroj i zásobník zůstávají, jak byly */
        cv_edit_write_failed();
        return CV_ACT_WRITE_FAILED;
    }
    cv_prev_note_written(source, s_work, src->bytes, &ch);
    cg_undo_step(u, redo);
    if (changed) *changed = cg_charset_count(&ch);
    if (conflicts_out) *conflicts_out = conflicts;
    if (label) *label = step_label;
    if (conflicts > 0) {
        char m[192];
        snprintf(m, sizeof(m),
                 ngettext("%u character had been changed by the machine since; restored anyway.",
                          "%u characters had been changed by the machine since; restored anyway.", conflicts),
                 conflicts);
        cv_status_message(m, UI_STATUS_WARN);
    }
    return CV_ACT_OK;
}

/**
 * @brief Vrátí nebo zopakuje krok undo nad zobrazeným zdrojem (cv_act_undo()).
 *
 * Krok cizího zdroje se neprovede. Zásobník se posune až po úspěšném zápisu do stroje; když
 * znaky kroku mezitím změnil program, krok se provede a stavový řádek varuje.
 *
 * @param snap Snímek.
 * @param redo false = vrátit, true = zopakovat.
 */
static void cv_edit_undo(const st_CG_SNAPSHOT *snap, bool redo)
{
    (void)cv_act_undo(snap, redo, NULL, NULL, NULL);
}

/**
 * @brief Jde krok undo (redo) provést nad zobrazeným zdrojem?
 * @param snap Snímek.
 * @param redo false = vrátit, true = zopakovat.
 * @return true = krok je, patří zobrazenému zdroji a editace je povolená.
 */
static bool cv_edit_undo_possible(const st_CG_SNAPSHOT *snap, bool redo)
{
    cv_edit_init_once();
    return cv_edit_ready(snap) && cg_undo_can(&s_ed.undo, redo) && cg_undo_tag(&s_ed.undo, redo) == cv_ui()->opts.source;
}

/* ================================================================
 * Restore from CG-ROM
 * ================================================================ */

/**
 * @brief Jde obnovit znaky z CG-ROM (editace povolená, zdroj má protějšky a CG-ROM je ve snímku)?
 * @param snap Snímek.
 * @return true = jde.
 */
static bool cv_edit_restore_possible(const st_CG_SNAPSHOT *snap)
{
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    const st_CG_SOURCE_INFO *rom = &snap->src[CG_SOURCE_CGROM];
    return cv_edit_ready(snap) && src->rom_comparable && rom->available;
}

int cv_act_restore(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, int scope, unsigned *changed)
{
    if (changed) *changed = 0;
    const int ready = cv_edit_ready_res(snap);
    if (ready != CV_ACT_OK) return ready;
    if (!cv_edit_restore_possible(snap)) return CV_ACT_NO_CGROM;
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    const st_CG_SOURCE_INFO *rom = &snap->src[CG_SOURCE_CGROM];
    static uint16_t list[CG_CHARS_MAX];
    static uint16_t ref_of[CG_CHARS_MAX];
    st_CG_DATA d;
    cv_edit_op_begin(snap, &d);
    const int first = cv_sel_first(s);
    unsigned n = 0;
    if (scope == CV_RESTORE_SELECTION) {
        n = cv_sel_chars(s, d.chars, list);
    } else if (scope == CV_RESTORE_ALL) {
        for (unsigned c = 0; c < d.chars; c++) list[n++] = (uint16_t)c;
    } else if (first >= 0 && (unsigned)first < d.chars) {
        if (scope == CV_RESTORE_SET) {
            const unsigned per_set = s->per_set ? s->per_set : d.chars;
            const unsigned set0 = ((unsigned)first / per_set) * per_set;
            for (unsigned c = set0; c < set0 + per_set && c < d.chars; c++) list[n++] = (uint16_t)c;
        } else {
            list[n++] = (uint16_t)first;
        }
    }
    if (n == 0) {
        /* výběr jen z prázdných míst archu: obnovovat není co (ne "already match") */
        cv_status_message(_("The selection has no characters."), UI_STATUS_WARN);
        return CV_ACT_NO_CHARS;
    }
    /* protějšek znaku v CG-ROM: s * 800h + (first_code + i) * 8 */
    for (unsigned c = 0; c < d.chars; c++) ref_of[c] = (uint16_t)cv_rom_offset(src, s, c);
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    if (cg_edit_copy_from(&d, list, n, rom->data, rom->bytes, rom->order, ref_of, &ch) == 0) {
        cv_status_message(_("The characters already match the CG-ROM."), UI_STATUS_OK);
        return CV_ACT_OK;
    }
    return cv_act_done(cv_edit_commit(snap, &ch, N_("Restore from CG-ROM")), &ch, changed);
}

/**
 * @brief Obnoví znaky rozsahu z CG-ROM (jeden krok undo; cv_act_restore()); znaky shodné s CG-ROM i výběr bez znaků jen ohlásí.
 * @param snap  Snímek.
 * @param s     Rozvržení zobrazeného zdroje.
 * @param scope Rozsah CV_RESTORE_*.
 */
static void cv_edit_restore(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, int scope)
{
    (void)cv_act_restore(snap, s, scope, NULL);
}

void cv_edit_restore_button(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    const bool possible = s != NULL && cv_edit_restore_possible(snap);
    const int reason = cv_edit_blocked(snap);
    const char *tip = reason != CG_EDIT_OK                     ? cv_edit_blocked_text(reason)
                      : possible                               ? _("Copy the patterns of the characters back from the CG-ROM")
                      : cv_ui()->opts.source == CG_SOURCE_CGROM ? _("This is the CG-ROM; use CG-ROM > Revert.")
                                                               : _("This source has no CG-ROM counterpart.");
    if (ui_toolbar_button(_L("Restore from CG-ROM##cg_restore"), ICON_LC_ROTATE_CCW, possible, tip)) ImGui::OpenPopup("##cg_restore_menu");
    ui_test_mark("cg.restore");
    if (ImGui::BeginPopup("##cg_restore_menu")) {
        static const char *const k_marks[4] = {"cg.restore_char", "cg.restore_sel", "cg.restore_set", "cg.restore_all"};
        const char *items[4] = {_L("Character##cg_rs_char"), _L("Selection##cg_rs_sel"), _L("This set##cg_rs_set"), _L("Everything##cg_rs_all")};
        for (int i = 0; i < 4; i++) {
            if (ImGui::Selectable(items[i]) && s && possible) {
                if (i == CV_RESTORE_SET || i == CV_RESTORE_ALL) {
                    /* hromadné rozsahy se ptají; menší jdou vrátit jedním krokem undo */
                    s_ed.restore_scope = i;
                    s_ed.restore_confirm = true;
                } else {
                    cv_edit_restore(snap, s, i);
                }
            }
            ui_test_mark(k_marks[i]);
        }
        ImGui::EndPopup();
    }
}

void cv_edit_dialogs(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    const int r = ui_confirm_modal("cg_restore_confirm", &s_ed.restore_confirm, _("Restore from CG-ROM"),
                                   _("Replace the characters with the CG-ROM patterns?"), _L("Restore##cg_restore_ok"), true);
    if (r == 1 && s) cv_edit_restore(snap, s, s_ed.restore_scope);
}

/* ================================================================
 * Lišta: Undo, Redo
 * ================================================================ */

void cv_edit_undo_group(const st_CG_SNAPSHOT *snap)
{
    cv_edit_init_once();
    const float gap = ui_px(UI_ROW_GAP);
    const int reason = cv_edit_blocked(snap);
    char tip[192];
    for (int i = 0; i < 2; i++) {
        const bool redo = i == 1;
        const char *label = cg_undo_label(&s_ed.undo, redo);
        const bool foreign = label && cg_undo_tag(&s_ed.undo, redo) != cv_ui()->opts.source;
        if (reason != CG_EDIT_OK) snprintf(tip, sizeof(tip), "%s", cv_edit_blocked_text(reason));
        else if (foreign) snprintf(tip, sizeof(tip), "%s", _("The last change belongs to another source."));
        else if (label) snprintf(tip, sizeof(tip), redo ? _("Redo: %s (Ctrl+Y)") : _("Undo: %s (Ctrl+Z)"), _(label));
        else snprintf(tip, sizeof(tip), "%s", redo ? _("Redo (Ctrl+Y)") : _("Undo (Ctrl+Z)"));
        if (i > 0) ImGui::SameLine(0.0f, gap);
        if (ui_toolbar_icon_button(redo ? "##cg_redo" : "##cg_undo", redo ? ICON_LC_REDO_2 : ICON_LC_UNDO_2, redo ? _("Redo") : _("Undo"),
                                   cv_edit_undo_possible(snap, redo), tip))
            cv_edit_undo(snap, redo);
        ui_test_mark(redo ? "cg.redo" : "cg.undo");
    }
}

/* ================================================================
 * Transformace, inverze, prohození, schránka okna
 * ================================================================ */

/**
 * @brief Plátno z výběru archu pro geometrickou úpravu.
 * @param s       Rozvržení.
 * @param[out] cv Plátno (platí jen při @ref CV_ACT_OK).
 * @param report  Při neúspěchu ohlásit důvod ve stavovém řádku.
 * @return @ref CV_ACT_OK; @ref CV_ACT_TOO_LARGE = výběr je větší než 8 x 8 znaků;
 *         @ref CV_ACT_NO_CHARS = výběr nemá žádný znak.
 */
static int cv_sel_canvas_res(const st_CG_SHEET *s, st_CG_CANVAS *cv, bool report)
{
    unsigned c0, r0, c1, r1;
    cv_sel_rect(&c0, &r0, &c1, &r1);
    const unsigned w = c1 - c0 + 1u, h = r1 - r0 + 1u;
    if (w > CG_EDIT_CANVAS_MAX || h > CG_EDIT_CANVAS_MAX) {
        if (report) cv_status_message(_("Select at most 8 x 8 characters to edit them."), UI_STATUS_WARN);
        return CV_ACT_TOO_LARGE;
    }
    if (!cg_canvas_from_sheet(cv, s, c0, r0, w, h) || cg_canvas_chars(cv) == 0) {
        if (report) cv_status_message(_("The selection has no characters."), UI_STATUS_WARN);
        return CV_ACT_NO_CHARS;
    }
    return CV_ACT_OK;
}

/**
 * @brief Plátno z výběru archu pro geometrickou úpravu (cv_sel_canvas_res()).
 * @param s       Rozvržení.
 * @param[out] cv Plátno (platí jen při true).
 * @param report  Při false ohlásit důvod ve stavovém řádku.
 * @return false = výběr je větší než 8 x 8 znaků nebo nemá žádný znak.
 */
static bool cv_sel_canvas(const st_CG_SHEET *s, st_CG_CANVAS *cv, bool report)
{
    return cv_sel_canvas_res(s, cv, report) == CV_ACT_OK;
}

int cv_act_transform(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, int op_in, unsigned *changed)
{
    if (changed) *changed = 0;
    const en_CG_XFORM op = (en_CG_XFORM)op_in;
    const int ready = cv_edit_ready_res(snap);
    if (ready != CV_ACT_OK) return ready;
    st_CG_CANVAS cv;
    const int sel = cv_sel_canvas_res(s, &cv, true);
    if (sel != CV_ACT_OK) return sel;
    if (op == CG_XFORM_ROTATE_CW && cv.w != cv.h) {
        cv_status_message(_("Rotation needs a square selection."), UI_STATUS_WARN);
        return CV_ACT_NOT_SQUARE;
    }
    const char *label;
    switch (op) {
        case CG_XFORM_FLIP_H: label = N_("Flip horizontally"); break;
        case CG_XFORM_FLIP_V: label = N_("Flip vertically"); break;
        case CG_XFORM_ROTATE_CW: label = N_("Rotate"); break;
        default: label = N_("Shift dots"); break;
    }
    st_CG_DATA d;
    cv_edit_op_begin(snap, &d);
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    /* neplatné plátno nebo úprava (po kontrolách výše nenastane): nic se nezměnilo */
    if (!cg_edit_transform(&d, &cv, op, &ch)) return CV_ACT_OK;
    return cv_act_done(cv_edit_commit(snap, &ch, label), &ch, changed);
}

/**
 * @brief Geometrická úprava výběru (nejvýš 8 x 8 znaků) jako jedné plochy; jeden krok undo (cv_act_transform()).
 * @param snap Snímek.
 * @param s    Rozvržení.
 * @param op   Úprava.
 */
static void cv_edit_transform(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, en_CG_XFORM op)
{
    (void)cv_act_transform(snap, s, (int)op, NULL);
}

int cv_act_invert(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, unsigned *changed)
{
    if (changed) *changed = 0;
    const int ready = cv_edit_ready_res(snap);
    if (ready != CV_ACT_OK) return ready;
    static uint16_t list[CG_CHARS_MAX];
    st_CG_DATA d;
    cv_edit_op_begin(snap, &d);
    const unsigned n = cv_sel_chars(s, d.chars, list);
    if (n == 0) return CV_ACT_NO_CHARS;
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    cg_edit_invert(&d, list, n, &ch);
    return cv_act_done(cv_edit_commit(snap, &ch, N_("Invert")), &ch, changed);
}

/**
 * @brief Inverze znaků výběru (libovolně velký výběr); jeden krok undo (cv_act_invert()).
 * @param snap Snímek.
 * @param s    Rozvržení.
 */
static void cv_edit_invert(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    (void)cv_act_invert(snap, s, NULL);
}

int cv_act_swap(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, unsigned *changed)
{
    if (changed) *changed = 0;
    const int ready = cv_edit_ready_res(snap);
    if (ready != CV_ACT_OK) return ready;
    static uint16_t list[CG_CHARS_MAX];
    st_CG_DATA d;
    cv_edit_op_begin(snap, &d);
    if (cv_sel_chars(s, d.chars, list) != 2) {
        cv_status_message(_("Select exactly two characters to swap them."), UI_STATUS_WARN);
        return CV_ACT_NEED_TWO;
    }
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    if (!cg_edit_swap(&d, list[0], list[1], &ch)) return CV_ACT_OK;
    return cv_act_done(cv_edit_commit(snap, &ch, N_("Swap")), &ch, changed);
}

/**
 * @brief Prohodí dva znaky výběru (výběr musí mít právě dva znaky); jeden krok undo (cv_act_swap()).
 * @param snap Snímek.
 * @param s    Rozvržení.
 */
static void cv_edit_swap(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    (void)cv_act_swap(snap, s, NULL);
}

void cv_edit_copy(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    if (!snap->valid || !src->available || src->bytes < CG_CHAR_BYTES) return;
    const st_CG_FONT f = {src->data, src->bytes / CG_CHAR_BYTES, src->order};
    unsigned c0, r0, c1, r1;
    cv_sel_rect(&c0, &r0, &c1, &r1);
    const unsigned w = c1 - c0 + 1u, h = r1 - r0 + 1u;
    if (!cg_clip_copy(&s_clip, &f, s, c0, r0, w, h)) {
        /* text podle skutečného důvodu: příliš velký obdélník, jinak výběr mimo arch nebo neplatné rozvržení */
        char m[320];
        if ((size_t)w * h > CG_EDIT_CLIP_MAX)
            snprintf(m, sizeof(m), _("The selection is too large to copy the characters (at most %u positions)."), (unsigned)CG_EDIT_CLIP_MAX);
        else
            snprintf(m, sizeof(m), "%s", _("The selection cannot be copied."));
        cv_status_message(m, UI_STATUS_WARN);
    }
}

/**
 * @brief Vloží schránku okna od levého horního rohu výběru (jeden krok undo) a vybere vložený obdélník.
 *
 * Prázdná schránka a tvar přes okraj archu jen ohlásí stavový řádek (nic se nezmění). Pozice
 * schránky bez znaku a cílová prázdná místa archu se přeskočí. Schránka nese obraz, takže se do
 * zdroje s jiným pořadím bitů vloží se stejným vzhledem.
 *
 * @param snap Snímek.
 * @param s    Rozvržení.
 */
static void cv_edit_paste(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    if (!cv_edit_ready(snap)) return;
    if (!s_clip.valid) {
        cv_status_message(ui_shortcut_text(_("Nothing to paste: copy characters first (Ctrl+C).")).c_str(), UI_STATUS_WARN);
        return;
    }
    unsigned c0, r0, c1, r1;
    cv_sel_rect(&c0, &r0, &c1, &r1);
    st_CG_DATA d;
    cv_edit_op_begin(snap, &d);
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    if (!cg_clip_paste(&s_clip, &d, s, c0, r0, &ch)) {
        cv_status_message(_("The copied characters do not fit into the sheet from here."), UI_STATUS_WARN);
        return;
    }
    if (!cv_edit_commit(snap, &ch, N_("Paste"))) return;
    st_CG_VIEW_UI *v = cv_ui();
    v->anc_c = c0;
    v->anc_r = r0;
    v->cur_c = c0 + s_clip.w - 1u;
    v->cur_r = r0 + s_clip.h - 1u;
    v->scroll_req = true;
}

/** @brief Tlačítka geometrických úprav v pořadí en_CG_XFORM. */
static const struct st_CV_XFORM_DEF {
    const char *id;   /**< ID tlačítka */
    const char *icon; /**< ikona */
    const char *fb;   /**< text místo ikony (N_()) */
    const char *tip;  /**< bublina (N_()) */
    const char *mark; /**< značka testu */
} k_xforms[7] = {
    {"##cg_flip_h", ICON_LC_FLIP_HORIZONTAL, N_("Flip horizontally"), N_("Flip horizontally (H)"), "cg.flip_h"},
    {"##cg_flip_v", ICON_LC_FLIP_VERTICAL, N_("Flip vertically"), N_("Flip vertically (V)"), "cg.flip_v"},
    {"##cg_rotate", ICON_LC_ROTATE_CW, N_("Rotate"), N_("Rotate clockwise (R); the selection must be square"), "cg.rotate"},
    {"##cg_shift_l", ICON_LC_ARROW_LEFT, N_("Shift left"), N_("Shift the dots left; the dot that falls out comes back on the other side (Ctrl+Left)"),
     "cg.shift_left"},
    {"##cg_shift_r", ICON_LC_ARROW_RIGHT, N_("Shift right"),
     N_("Shift the dots right; the dot that falls out comes back on the other side (Ctrl+Right)"), "cg.shift_right"},
    {"##cg_shift_u", ICON_LC_ARROW_UP, N_("Shift up"), N_("Shift the dots up; the dot that falls out comes back on the other side (Ctrl+Up)"),
     "cg.shift_up"},
    {"##cg_shift_d", ICON_LC_ARROW_DOWN, N_("Shift down"), N_("Shift the dots down; the dot that falls out comes back on the other side (Ctrl+Down)"),
     "cg.shift_down"},
};

void cv_edit_transform_group(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    const float gap = ui_px(UI_ROW_GAP);
    const int reason = cv_edit_blocked(snap);
    const bool ready = s != NULL && cv_edit_ready(snap);
    static uint16_t list[CG_CHARS_MAX];
    const unsigned nsel = ready ? cv_sel_chars(s, cv_source(snap)->bytes / CG_CHAR_BYTES, list) : 0u;
    st_CG_CANVAS cv;
    const bool geo = ready && cv_sel_canvas(s, &cv, false);
    const char *why = reason != CG_EDIT_OK ? cv_edit_blocked_text(reason) : NULL;
    for (int i = 0; i < 7; i++) {
        if (i > 0) ImGui::SameLine(0.0f, gap);
        bool en = geo;
        const char *tip = why ? why : _(k_xforms[i].tip);
        if (i == CG_XFORM_ROTATE_CW && geo && cv.w != cv.h) {
            en = false;
            tip = _("Rotation needs a square selection.");
        } else if (!why && ready && !geo) {
            tip = _("Select at most 8 x 8 characters to edit them.");
        }
        if (ui_toolbar_icon_button(k_xforms[i].id, k_xforms[i].icon, _(k_xforms[i].fb), en, tip)) cv_edit_transform(snap, s, (en_CG_XFORM)i);
        ui_test_mark(k_xforms[i].mark);
    }
    ImGui::SameLine(0.0f, gap);
    if (ui_toolbar_icon_button("##cg_invert", ICON_LC_CONTRAST, _("Invert"), ready && nsel > 0, why ? why : _("Invert the selected characters (Ctrl+I)")))
        cv_edit_invert(snap, s);
    ui_test_mark("cg.invert");
    ImGui::SameLine(0.0f, gap);
    if (ui_toolbar_icon_button("##cg_clear", ICON_LC_TRASH_2, _("Clear"), ready && nsel > 0, why ? why : _("Clear the selected characters (Delete)")))
        cv_edit_clear_selection(snap, s);
    ui_test_mark("cg.clear");
    ImGui::SameLine(0.0f, gap);
    const char *swap_tip = why ? why : nsel == 2 ? _("Swap the two selected characters") : _("Select exactly two characters to swap them.");
    if (ui_toolbar_icon_button("##cg_swap", ICON_LC_ARROW_LEFT_RIGHT, _("Swap"), ready && nsel == 2, swap_tip)) cv_edit_swap(snap, s);
    ui_test_mark("cg.swap");
}

void cv_edit_clip_group(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    const float gap = ui_px(UI_ROW_GAP);
    const int reason = cv_edit_blocked(snap);
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    const bool can_copy = s != NULL && snap->valid && src->available && cv_sel_first(s) >= 0;
    if (ui_toolbar_icon_button("##cg_copy", ICON_LC_COPY, _("Copy"), can_copy,
                               _("Copy the selected characters; their bytes also go to the clipboard as text (Ctrl+C)"))) {
        cv_copy_bytes(snap, s);
        cv_edit_copy(snap, s);
    }
    ui_test_mark("cg.copy");
    ImGui::SameLine(0.0f, gap);
    const char *tip = reason != CG_EDIT_OK ? cv_edit_blocked_text(reason)
                      : s_clip.valid       ? _("Paste the copied characters at the top left corner of the selection (Ctrl+V)")
                                           : _("Nothing to paste: copy characters first (Ctrl+C).");
    if (ui_toolbar_icon_button("##cg_paste", ICON_LC_CLIPBOARD_PASTE, _("Paste"), s != NULL && cv_edit_ready(snap) && s_clip.valid, tip))
        cv_edit_paste(snap, s);
    ui_test_mark("cg.paste");
}

/* ================================================================
 * Tah (tužka, guma)
 * ================================================================ */

/**
 * @brief Začne tah: before = work = written = data zobrazeného zdroje, množiny tahu prázdné.
 * @param snap  Snímek s editovatelným zdrojem.
 * @param label Popis kroku undo (N_()).
 */
static void cv_stroke_begin(const st_CG_SNAPSHOT *snap, const char *label)
{
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    memcpy(s_before, src->data, src->bytes);
    memcpy(s_work, src->data, src->bytes);
    memcpy(s_written, src->data, src->bytes);
    s_ed.stroke = true;
    s_ed.stroke_src = cv_ui()->opts.source;
    s_ed.stroke_bytes = src->bytes;
    s_ed.stroke_label = label;
    cg_charset_clear(&s_ed.stroke_set);
    cg_charset_clear(&s_ed.pending_set);
    cg_charset_clear(&s_ed.written_set);
}

/**
 * @brief Úsek tahu: čára z minulého bodu do nového nad pracovní kopií (bez mezer); změněné znaky do množin tahu.
 * @param snap Snímek (pořadí bitů zdroje).
 * @param cv   Plátno tahu.
 * @param x0   Sloupec minulého bodu.
 * @param y0   Řádek minulého bodu.
 * @param x1   Sloupec nového bodu.
 * @param y1   Řádek nového bodu.
 * @param on   Hodnota bodů.
 */
static void cv_stroke_line(const st_CG_SNAPSHOT *snap, const st_CG_CANVAS *cv, int x0, int y0, int x1, int y1, bool on)
{
    st_CG_DATA d = {s_work, s_ed.stroke_bytes / CG_CHAR_BYTES, cv_source(snap)->order};
    st_CG_CHARSET ch;
    cg_charset_clear(&ch);
    cg_edit_line(&d, cv, x0, y0, x1, y1, on, &ch);
    cg_charset_union(&s_ed.stroke_set, &ch);
    cg_charset_union(&s_ed.pending_set, &ch);
}

/**
 * @brief Zapíše znaky tahu změněné od posledního zápisu do cíle tahu.
 *
 * Po úspěchu se zapsané znaky přenesou z `s_work` do `s_written`. Při selhání tah skončí: krok
 * undo nese jen to, co se skutečně zapsalo (stav po = `s_written`; příkaz fronty při chybě
 * nezapíše nic), stavový řádek hlásí chybu a tažení čeká na puštění tlačítka.
 */
static void cv_stroke_flush(void)
{
    if (!s_ed.stroke || cg_charset_count(&s_ed.pending_set) == 0) return;
    if (!cg_window_write((en_CG_SOURCE)s_ed.stroke_src, s_work, s_ed.stroke_bytes, &s_ed.pending_set)) {
        cv_edit_write_failed();
        cg_charset_clear(&s_ed.pending_set);
        cv_edit_init_once();
        (void)cg_undo_push(&s_ed.undo, s_ed.stroke_label, (unsigned)s_ed.stroke_src, s_before, s_written, s_ed.stroke_bytes / CG_CHAR_BYTES,
                           &s_ed.written_set);
        s_ed.stroke = false;
        /* další pohyb s drženým tlačítkem nekreslí; nové tažení až po puštění */
        if (s_cnv.drag == CV_DRAG_STROKE) s_cnv.drag = CV_DRAG_WAIT;
        return;
    }
    cv_prev_note_written(s_ed.stroke_src, s_work, s_ed.stroke_bytes, &s_ed.pending_set);
    for (unsigned c = 0; c < CG_CHARS_MAX; c++) {
        if (!cg_charset_has(&s_ed.pending_set, c) || (c + 1u) * CG_CHAR_BYTES > s_ed.stroke_bytes) continue;
        memcpy(&s_written[c * CG_CHAR_BYTES], &s_work[c * CG_CHAR_BYTES], CG_CHAR_BYTES);
    }
    cg_charset_union(&s_ed.written_set, &s_ed.pending_set);
    cg_charset_clear(&s_ed.pending_set);
}

/** @brief Konec tahu: zbytek do cíle tahu a jeden krok undo se znaky, které se zapsaly (stav po z `s_written`). */
static void cv_stroke_end(void)
{
    if (!s_ed.stroke) return;
    cv_stroke_flush();
    if (!s_ed.stroke) return; /* zápis selhal: flush tah ukončil a krok vložil */
    cv_edit_init_once();
    (void)cg_undo_push(&s_ed.undo, s_ed.stroke_label, (unsigned)s_ed.stroke_src, s_before, s_written, s_ed.stroke_bytes / CG_CHAR_BYTES,
                       &s_ed.written_set);
    s_ed.stroke = false;
}

void cv_edit_flush(void)
{
    if (s_cnv.drag != CV_DRAG_NONE && s_cnv.frame != ImGui::GetFrameCount()) {
        /* plátno se v tomto snímku nekreslilo (jiný pohled, jiný zdroj bez znaků, Freeze, zavřené
         * okno): tažení skončí, rozpracovaný tah se dokončí, náhled tvaru se zahodí. Stav tažení se
         * nuluje před cv_stroke_end(), aby ukončení tahu tažení znovu nevyhodnocovalo. */
        const bool stroke = s_cnv.drag == CV_DRAG_STROKE;
        s_cnv.drag = CV_DRAG_NONE;
        if (stroke) cv_stroke_end();
        return;
    }
    cv_stroke_flush();
}

void cv_edit_end_drag(void)
{
    const bool stroke = s_cnv.drag == CV_DRAG_STROKE;
    s_cnv.drag = CV_DRAG_NONE;
    if (stroke || s_ed.stroke) cv_stroke_end();
}

/* ================================================================
 * Plátno (pohled Canvas)
 * ================================================================ */

/** @brief Logické px na bod pro volby `cnv_zoom` 1 až 7 (položka 0 = Fit se počítá). */
static const float k_cnv_px[CG_CNV_ZOOM_MAX + 1] = {0.0f, 4.0f, 8.0f, 12.0f, 16.0f, 24.0f, 32.0f, 48.0f};
/** @brief Největší počet px na bod při zvětšení Fit. */
#define CG_CNV_FIT_MAX 64
/** @brief Mřížka bodů se kreslí od tolika px na bod. */
#define CG_CNV_GRID_MIN_PX 6
/** @brief Alfa bodů náhledu obdélníku a čáry (60 %). */
#define CG_CNV_PREVIEW_ALPHA 0x99
/** @brief Nejmenší strana znaku na plátně (logické px), od které se do rohu znaku píše jeho kód. */
#define CG_CNV_LABEL_MIN_PX 48.0f

/** @brief Popis nástroje plátna (tlačítko lišty). */
typedef struct st_CV_TOOL_DEF {
    const char *id;   /**< ID tlačítka */
    const char *icon; /**< ikona */
    const char *fb;   /**< text místo ikony bez písma ikon (N_()) */
    const char *tip;  /**< bublina (N_()) */
    const char *mark; /**< značka testu */
    ImGuiKey key;     /**< klávesa nástroje */
} st_CV_TOOL_DEF;

/** @brief Nástroje v pořadí en_CG_CNV_TOOL. */
static const st_CV_TOOL_DEF k_tools[CG_TOOL_COUNT] = {
    {"##cg_tool_pencil", ICON_LC_PENCIL, N_("Draw"), N_("Pencil (B); the right button draws the background"), "cg.tool_pencil", ImGuiKey_B},
    {"##cg_tool_eraser", ICON_LC_ERASER, N_("Erase"), N_("Eraser (E)"), "cg.tool_eraser", ImGuiKey_E},
    {"##cg_tool_line", ICON_LC_SLASH, N_("Draw line"), N_("Line (L)"), "cg.tool_line", ImGuiKey_L},
    {"##cg_tool_rect", ICON_LC_SQUARE, N_("Draw rectangle"), N_("Rectangle (U); hold Shift when releasing for a filled one"), "cg.tool_rect",
     ImGuiKey_U},
    {"##cg_tool_fill", ICON_LC_PAINT_BUCKET, N_("Fill"), N_("Fill (G); the right button fills with the background"), "cg.tool_fill", ImGuiKey_G},
};

bool cv_view_switch(void)
{
    st_CG_VIEW_UI *v = cv_ui();
    const char *labels[3] = {_("Sheet"), _("Canvas"), _("Screen")};
    const float fit = ui_segmented_fit_width(labels, 3);
    ImGui::SetNextItemWidth(fit > ui_px(240.0f) ? fit : ui_px(240.0f));
    const bool changed = ui_segmented("##cg_view", labels, 3, &v->opts.view);
    ui_test_mark("cg.view");
    ui_tooltip(_("Show all characters, edit the selected characters on a canvas, or show the text of the screen"));
    return changed;
}

void cv_canvas_tools_group(const st_CG_SNAPSHOT *snap)
{
    st_CG_VIEW_UI *v = cv_ui();
    const int reason = cv_edit_blocked(snap);
    const float gap = ui_px(UI_ROW_GAP);
    ImGui::BeginDisabled(reason != CG_EDIT_OK || !s_cnv.has_cv);
    for (int i = 0; i < CG_TOOL_COUNT; i++) {
        if (i > 0) ImGui::SameLine(0.0f, gap);
        bool on = v->opts.cnv_tool == i;
        if (ui_toolbar_icon_toggle(k_tools[i].id, k_tools[i].icon, _(k_tools[i].fb), &on,
                                   reason != CG_EDIT_OK ? cv_edit_blocked_text(reason) : _(k_tools[i].tip)))
            v->opts.cnv_tool = i;
        ui_test_mark(k_tools[i].mark);
    }
    ImGui::EndDisabled();
}

/**
 * @brief Myš na plátně: začátek, průběh a konec tahu nebo tvaru, výplň.
 * @param snap    Snímek.
 * @param cv      Plátno tohoto snímku.
 * @param mx      Sloupec bodu pod myší (smí být mimo plochu).
 * @param my      Řádek bodu pod myší (smí být mimo plochu).
 * @param hovered Myš je nad plochou plátna.
 */
static void cv_canvas_mouse(const st_CG_SNAPSHOT *snap, const st_CG_CANVAS *cv, int mx, int my, bool hovered)
{
    st_CG_VIEW_UI *v = cv_ui();
    if (s_cnv.drag == CV_DRAG_WAIT) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) s_cnv.drag = CV_DRAG_NONE;
        return;
    }
    if (s_cnv.drag == CV_DRAG_STROKE) {
        if (ImGui::IsMouseDown(s_cnv.button)) {
            if (mx != s_cnv.lx || my != s_cnv.ly) {
                cv_stroke_line(snap, &s_cnv.drag_cv, s_cnv.lx, s_cnv.ly, mx, my, s_cnv.on);
                s_cnv.lx = mx;
                s_cnv.ly = my;
            }
        } else {
            s_cnv.drag = CV_DRAG_NONE;
            cv_stroke_end();
        }
        return;
    }
    if (s_cnv.drag == CV_DRAG_SHAPE) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            /* Esc náhled zruší (okno se nezavře); nové tažení až po puštění tlačítka */
            s_cnv.drag = CV_DRAG_WAIT;
            return;
        }
        if (ImGui::IsMouseDown(s_cnv.button)) {
            s_cnv.lx = mx;
            s_cnv.ly = my;
            return;
        }
        s_cnv.drag = CV_DRAG_NONE;
        if (!cv_edit_ready(snap)) return;
        st_CG_DATA d;
        cv_edit_op_begin(snap, &d);
        st_CG_CHARSET ch;
        cg_charset_clear(&ch);
        if (s_cnv.tool == CG_TOOL_RECT) {
            cg_edit_rect(&d, &s_cnv.drag_cv, s_cnv.ax, s_cnv.ay, s_cnv.lx, s_cnv.ly, s_cnv.on, ImGui::GetIO().KeyShift, &ch);
            (void)cv_edit_commit(snap, &ch, N_("Draw rectangle"));
        } else {
            cg_edit_line(&d, &s_cnv.drag_cv, s_cnv.ax, s_cnv.ay, s_cnv.lx, s_cnv.ly, s_cnv.on, &ch);
            (void)cv_edit_commit(snap, &ch, N_("Draw line"));
        }
        return;
    }

    /* začátek: stisk levého nebo pravého tlačítka nad bodem plátna (ne v prázdném místě) */
    if (!hovered || !cv_edit_ready(snap)) return;
    const int button = ImGui::IsMouseClicked(ImGuiMouseButton_Left) ? 0 : ImGui::IsMouseClicked(ImGuiMouseButton_Right) ? 1 : -1;
    if (button < 0) return;
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    const st_CG_FONT f = {src->data, src->bytes / CG_CHAR_BYTES, src->order};
    if (cg_edit_get(&f, cv, mx, my) < 0) return;
    const int tool = v->opts.cnv_tool;
    /* guma maže oběma tlačítky; ostatní nástroje levým bod, pravým pozadí */
    const bool on = tool != CG_TOOL_ERASER && button == 0;
    switch (tool) {
        case CG_TOOL_FILL: {
            st_CG_DATA d;
            cv_edit_op_begin(snap, &d);
            st_CG_CHARSET ch;
            cg_charset_clear(&ch);
            (void)cg_edit_fill(&d, cv, mx, my, on, &ch);
            (void)cv_edit_commit(snap, &ch, N_("Fill"));
            break;
        }
        case CG_TOOL_PENCIL:
        case CG_TOOL_ERASER:
            cv_stroke_begin(snap, tool == CG_TOOL_ERASER ? N_("Erase") : N_("Draw"));
            s_cnv.drag_cv = *cv;
            cv_stroke_line(snap, cv, mx, my, mx, my, on);
            s_cnv.lx = mx;
            s_cnv.ly = my;
            s_cnv.button = button;
            s_cnv.on = on;
            s_cnv.drag = CV_DRAG_STROKE;
            break;
        default: /* čára, obdélník */
            s_cnv.drag_cv = *cv;
            s_cnv.ax = s_cnv.lx = mx;
            s_cnv.ay = s_cnv.ly = my;
            s_cnv.button = button;
            s_cnv.tool = tool;
            s_cnv.on = on;
            s_cnv.drag = CV_DRAG_SHAPE;
            break;
    }
}

/**
 * @brief Nakreslí plátno: body, náhled tvaru, mřížku, hranice a kódy znaků, obrys bodu pod myší.
 * @param dl   Seznam kreslení.
 * @param snap Snímek (barvy, zdroj).
 * @param f    Sada, ze které se kreslí (během tahu pracovní kopie).
 * @param s    Rozvržení zobrazeného zdroje (kódy znaků).
 * @param cv   Plátno.
 * @param o    Levý horní roh plochy.
 * @param px   px na bod.
 */
static void cv_canvas_draw(ImDrawList *dl, const st_CG_SNAPSHOT *snap, const st_CG_FONT *f, const st_CG_SHEET *s, const st_CG_CANVAS *cv, ImVec2 o,
                           int px)
{
    const st_CG_VIEW_UI *v = cv_ui();
    uint8_t ink[4], paper[4];
    cv_colors(snap, ink, paper);
    const ImU32 ic = IM_COL32(ink[0], ink[1], ink[2], 0xFF);
    const ImU32 pc = IM_COL32(paper[0], paper[1], paper[2], 0xFF);
    const float fp = (float)px;
    const float cell = fp * 8.0f;
    const int W = (int)cv->w * 8, H = (int)cv->h * 8;

    for (unsigned cy = 0; cy < cv->h; cy++) {
        for (unsigned cx = 0; cx < cv->w; cx++) {
            const ImVec2 a(o.x + (float)cx * cell, o.y + (float)cy * cell);
            const int ch = cv->ch[cy][cx];
            if (ch < 0 || (unsigned)ch >= f->chars) {
                dl->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), ui_col(UI_COL_CARD));
                continue;
            }
            dl->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), pc);
            for (unsigned y = 0; y < 8; y++) {
                for (unsigned x = 0; x < 8; x++) {
                    if (!cg_glyph_dot(f, (unsigned)ch, x, y)) continue;
                    const ImVec2 d(a.x + (float)x * fp, a.y + (float)y * fp);
                    dl->AddRectFilled(d, ImVec2(d.x + fp, d.y + fp), ic);
                }
            }
        }
    }

    /* náhled obdélníku nebo čáry: body barvou akcentu s alfou 60 % (data se nemění) */
    if (s_cnv.drag == CV_DRAG_SHAPE) {
        memset(s_preview, 0, sizeof(s_preview));
        st_CG_DATA pd = {s_preview, f->chars, f->order};
        if (s_cnv.tool == CG_TOOL_RECT)
            cg_edit_rect(&pd, &s_cnv.drag_cv, s_cnv.ax, s_cnv.ay, s_cnv.lx, s_cnv.ly, true, ImGui::GetIO().KeyShift, NULL);
        else
            cg_edit_line(&pd, &s_cnv.drag_cv, s_cnv.ax, s_cnv.ay, s_cnv.lx, s_cnv.ly, true, NULL);
        const st_CG_FONT pf = {s_preview, f->chars, f->order};
        const ImU32 col = (ui_col(UI_COL_ACCENT) & ~IM_COL32_A_MASK) | ((ImU32)CG_CNV_PREVIEW_ALPHA << IM_COL32_A_SHIFT);
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                if (cg_edit_get(&pf, &s_cnv.drag_cv, x, y) != 1) continue;
                const ImVec2 d(o.x + (float)x * fp, o.y + (float)y * fp);
                dl->AddRectFilled(d, ImVec2(d.x + fp, d.y + fp), col);
            }
        }
    }

    const ImVec2 e(o.x + (float)W * fp, o.y + (float)H * fp);
    /* mřížka bodů od 6 px na bod */
    if (v->opts.cnv_grid && px >= CG_CNV_GRID_MIN_PX) {
        const ImU32 g = ui_col(UI_COL_BORDER);
        for (int x = 1; x < W; x++) {
            if (x % 8 == 0) continue;
            dl->AddLine(ImVec2(o.x + (float)x * fp, o.y), ImVec2(o.x + (float)x * fp, e.y), g);
        }
        for (int y = 1; y < H; y++) {
            if (y % 8 == 0) continue;
            dl->AddLine(ImVec2(o.x, o.y + (float)y * fp), ImVec2(e.x, o.y + (float)y * fp), g);
        }
    }
    /* hranice znaků vždy */
    const ImU32 strong = ui_col(UI_COL_BORDER_STRONG);
    for (unsigned cx = 1; cx < cv->w; cx++) dl->AddLine(ImVec2(o.x + (float)cx * cell, o.y), ImVec2(o.x + (float)cx * cell, e.y), strong);
    for (unsigned cy = 1; cy < cv->h; cy++) dl->AddLine(ImVec2(o.x, o.y + (float)cy * cell), ImVec2(e.x, o.y + (float)cy * cell), strong);
    dl->AddRect(o, e, strong);

    /* kód znaku v levém horním rohu, když je znak aspoň 48 px */
    if (cell >= ui_px(CG_CNV_LABEL_MIN_PX)) {
        const st_CG_SOURCE_INFO *src = cv_source(snap);
        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
        for (unsigned cy = 0; cy < cv->h; cy++) {
            for (unsigned cx = 0; cx < cv->w; cx++) {
                if (cv->ch[cy][cx] < 0) continue;
                char t[16];
                cv_code_text(src, s, (unsigned)cv->ch[cy][cx], t, sizeof(t));
                dl->AddText(ImVec2(o.x + (float)cx * cell + ui_px(3.0f), o.y + (float)cy * cell + ui_px(2.0f)), ui_col(UI_COL_TEXT_SECONDARY), t);
            }
        }
        ImGui::PopFont();
    }

    /* obrys bodu pod myší */
    if (s_cnv.hover_x >= 0 && cg_edit_get(f, cv, s_cnv.hover_x, s_cnv.hover_y) >= 0) {
        const ImVec2 d(o.x + (float)s_cnv.hover_x * fp, o.y + (float)s_cnv.hover_y * fp);
        dl->AddRect(d, ImVec2(d.x + fp, d.y + fp), ui_col(UI_COL_ACCENT), 0.0f, 2.0f);
    }
}

/**
 * @brief Zpráva místo plátna (výběr větší než 8 x 8, výběr bez znaků).
 * @param text Přeložený text.
 */
static void cv_canvas_message(const char *text)
{
    const float pad = ui_px(CG_SHEET_PAD);
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + pad, ImGui::GetCursorPosY() + pad));
    ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
}

void cv_canvas(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, ImVec2 size)
{
    st_CG_VIEW_UI *v = cv_ui();
    /* plátno se objevilo (přepnutí pohledu) v okně s fokusem: plocha plátna převezme fokus klávesnice;
     * jinak by ho mohl držet přepínač pohledu nebo zmizelý arch a šipky by dostal jiný prvek */
    if (s_cnv.frame != ImGui::GetFrameCount() - 1 && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) s_cnv.focus_req = true;
    s_cnv.frame = ImGui::GetFrameCount();
    s_cnv.has_cv = false;
    s_cnv.hover_x = s_cnv.hover_y = -1;

    const st_CG_SOURCE_INFO *src = cv_source(snap);
    unsigned c0, r0, c1, r1;
    cv_sel_rect(&c0, &r0, &c1, &r1);
    const unsigned w = c1 - c0 + 1, h = r1 - r0 + 1;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0x00, 0x00, 0x00, 0xFF));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    const bool visible = ImGui::BeginChild("##cg_canvas", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PopStyleColor(2);
    if (visible) {
        if (w > CG_EDIT_CANVAS_MAX || h > CG_EDIT_CANVAS_MAX) {
            cv_canvas_message(_("Select at most 8 x 8 characters to edit them."));
        } else if (!cg_canvas_from_sheet(&s_cnv.cv, s, c0, r0, w, h) || cg_canvas_chars(&s_cnv.cv) == 0) {
            cv_canvas_message(_("The selection has no characters."));
        } else {
            s_cnv.has_cv = true;
            const st_CG_CANVAS *cv = &s_cnv.cv;
            const int W = (int)cv->w * 8, H = (int)cv->h * 8;
            const float pad = ui_px(CG_SHEET_PAD);
            const ImVec2 inner = ImGui::GetContentRegionAvail();
            int px;
            if (v->opts.cnv_zoom == 0) {
                /* Fit: největší celý počet px na bod, při kterém se plátno vejde */
                const float fx = (inner.x - 2.0f * pad) / (float)W, fy = (inner.y - 2.0f * pad) / (float)H;
                px = (int)floorf(fx < fy ? fx : fy);
                if (px > CG_CNV_FIT_MAX) px = CG_CNV_FIT_MAX;
            } else {
                px = (int)floorf(ui_px(k_cnv_px[v->opts.cnv_zoom]));
            }
            if (px < 1) px = 1;
            s_cnv.px = px;

            const ImVec2 base = ImGui::GetCursorScreenPos();
            const ImVec2 o(floorf(base.x + pad), floorf(base.y + pad));
            ImGui::SetCursorScreenPos(o);
            ImGui::InvisibleButton("##cg_canvas_hit", ImVec2((float)(W * px), (float)(H * px)),
                                   ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
            ui_test_mark("cg.canvas");
            const ImGuiID hit_id = ImGui::GetItemID();
            if (s_cnv.focus_req) {
                ImGui::SetFocusID(hit_id, ImGui::GetCurrentWindow());
                s_cnv.focus_req = false;
            }
            if (ImGui::GetFocusID() == hit_id) {
                /* šipky si plocha při fokusu přivlastní (jako arch): navigace ImGui jimi fokus nepřesouvá */
                static const ImGuiKey k_own[4] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
                for (ImGuiKey k : k_own) ImGui::SetKeyOwner(k, hit_id);
            }
            const bool hovered = ImGui::IsItemHovered();
            const ImVec2 m = ImGui::GetIO().MousePos;
            /* neplatná poloha myši (-FLT_MAX: myš mimo okna aplikace) by dala obří souřadnice a tah by
             * kreslil čáru k nim (Bresenham v cg_edit_line() přes miliardy kroků): bod se nepočítá,
             * tah i tvar zůstanou na minulém bodě */
            const bool mouse_ok = ImGui::IsMousePosValid(&m);
            int mx = s_cnv.lx, my = s_cnv.ly;
            if (mouse_ok) {
                mx = (int)floorf((m.x - o.x) / (float)px);
                my = (int)floorf((m.y - o.y) / (float)px);
            }
            if (hovered && mouse_ok && mx >= 0 && my >= 0 && mx < W && my < H) {
                s_cnv.hover_x = mx;
                s_cnv.hover_y = my;
            }
            cv_canvas_mouse(snap, cv, mx, my, hovered && mouse_ok);

            /* Ctrl + kolečko nad plátnem: volba zvětšení o 1 (kolečko si plátno přivlastní) */
            ImGuiIO &io = ImGui::GetIO();
            if (hovered && io.KeyCtrl) {
                ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, hit_id);
                if (io.MouseWheel > 0.0f && v->opts.cnv_zoom < CG_CNV_ZOOM_MAX) v->opts.cnv_zoom++;
                if (io.MouseWheel < 0.0f && v->opts.cnv_zoom > 0) v->opts.cnv_zoom--;
            }

            /* během tahu se kreslí pracovní kopie (bez zpoždění o snímek) */
            const bool from_work = s_ed.stroke && s_ed.stroke_src == v->opts.source;
            const st_CG_FONT f = {from_work ? s_work : src->data, src->bytes / CG_CHAR_BYTES, src->order};
            cv_canvas_draw(ImGui::GetWindowDrawList(), snap, &f, s, cv, o, px);
            ImGui::SetCursorScreenPos(ImVec2(o.x + (float)(W * px), o.y + (float)(H * px)));
            ImGui::Dummy(ImVec2(pad, pad));
        }
    }
    ImGui::EndChild();

    /* zmrazení: jantarový rámeček kolem plátna jako u archu */
    if (v->frozen) {
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_AMBER), 0.0f, 2.0f);
    }
#ifdef MZTEST_HEADLESS
    st_CG_VIEW_UI_TEST *t = cv_test();
    t->cnv_w = s_cnv.has_cv ? (int)s_cnv.cv.w : 0;
    t->cnv_h = s_cnv.has_cv ? (int)s_cnv.cv.h : 0;
    t->cnv_px = s_cnv.has_cv ? s_cnv.px : 0;
#endif
}

void cv_canvas_status_mid(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s, char *buf, size_t size)
{
    if (size == 0) return;
    buf[0] = 0;
    if (!s_cnv.has_cv || s_cnv.hover_x < 0) return;
    const int ch = s_cnv.cv.ch[s_cnv.hover_y / 8][s_cnv.hover_x / 8];
    if (ch < 0) return;
    char code[16];
    cv_code_text(cv_source(snap), s, (unsigned)ch, code, sizeof(code));
    snprintf(buf, size, _("x %d  y %d  %s"), s_cnv.hover_x, s_cnv.hover_y, code);
}

void cv_canvas_test_state(void)
{
#ifdef MZTEST_HEADLESS
    st_CG_VIEW_UI_TEST *t = cv_test();
    t->view = cv_ui()->opts.view;
    t->cnv_tool = cv_ui()->opts.cnv_tool;
    t->cnv_hover_x = s_cnv.hover_x;
    t->cnv_hover_y = s_cnv.hover_y;
    t->cnv_busy = cv_canvas_busy() || s_ed.stroke;
    if (cv_ui()->opts.view != CG_VIEW_CANVAS || s_cnv.frame != ImGui::GetFrameCount()) {
        t->cnv_w = t->cnv_h = t->cnv_px = 0;
        t->cnv_hover_x = t->cnv_hover_y = -1;
    }
#endif
}

/**
 * @brief Klávesy pohledu Canvas: šipky (se Shift rozšíření výběru), F (Freeze) a písmena nástrojů B, E, L, U, G.
 *
 * Šipky bez Ctrl posunou kurzor výběru archu (se Shift kotva zůstane); při zakázané editaci platí
 * jen ony a F (zmrazení jde zrušit i při zákazu, který samo způsobilo). Písmeno nástroje při
 * zakázané editaci nástroj nezmění, jen stavový řádek ohlásí důvod (jako ostatní klávesy
 * editace). Vyřízená klávesa se zamkne (u šipek všechny čtyři), takže ji globální zkratky ani
 * navigace ImGui už nevidí.
 *
 * @param s      Rozvržení zobrazeného zdroje.
 * @param reason Důvod zákazu editace z cv_edit_blocked() (@ref CG_EDIT_OK = povoleno).
 */
static void cv_canvas_keys(const st_CG_SHEET *s, int reason)
{
    st_CG_VIEW_UI *v = cv_ui();
    const ImGuiIO &io = ImGui::GetIO();
    if (io.KeyCtrl) return; /* Ctrl + šipky posouvají obsah plátna, Ctrl + písmena jsou jiné zkratky */
    static const ImGuiKey k_arrows[4] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
    int dc = 0, dr = 0;
    bool arrow = false;
    for (int i = 0; i < 4; i++) {
        if (!ImGui::IsKeyPressed(k_arrows[i], true)) continue;
        if (i < 2) dc = (i == 0) ? -1 : 1;
        else dr = (i == 2) ? -1 : 1;
        arrow = true;
    }
    if (arrow) {
        for (ImGuiKey k : k_arrows) ui_window_key_consume(k);
        const int cols = (int)cg_sheet_cols(s), rows = (int)cg_sheet_rows(s);
        int c = (int)v->cur_c + dc, r = (int)v->cur_r + dr;
        if (c < 0) c = 0;
        if (c > cols - 1) c = cols - 1;
        if (r < 0) r = 0;
        if (r > rows - 1) r = rows - 1;
        v->cur_c = (unsigned)c;
        v->cur_r = (unsigned)r;
        if (!io.KeyShift) {
            v->anc_c = v->cur_c;
            v->anc_r = v->cur_r;
        }
        v->scroll_req = true;
        return;
    }
    if (io.KeyShift) return;
    if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        /* Freeze jako v pohledu Sheet */
        ui_window_key_consume(ImGuiKey_F);
        v->frozen = !v->frozen;
        return;
    }
    for (int i = 0; i < CG_TOOL_COUNT; i++) {
        if (ImGui::IsKeyPressed(k_tools[i].key, false)) {
            ui_window_key_consume(k_tools[i].key);
            if (reason != CG_EDIT_OK) cv_edit_report_blocked(reason);
            else v->opts.cnv_tool = i;
            return;
        }
    }
}

/* ================================================================
 * Klávesy
 * ================================================================ */

void cv_edit_keys(const st_CG_SNAPSHOT *snap, const st_CG_SHEET *s)
{
    if (s_ed.stroke || cv_canvas_busy()) return;
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
    if (ImGui::IsAnyItemActive() || ui_popup_was_open_last_frame()) return;
    const ImGuiIO &io = ImGui::GetIO();
    if (io.KeyAlt) return;
    const int reason = cv_edit_blocked(snap);
    if (s && cv_ui()->opts.view == CG_VIEW_CANVAS) cv_canvas_keys(s, reason);

    if (cv_ui()->opts.view == CG_VIEW_SCREEN && cv_text_on()) {
        const bool z = io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false);
        const bool y = io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Y, false);
        if (z || y) {
            ui_window_key_consume(z ? ImGuiKey_Z : ImGuiKey_Y);
            cv_text_undo(snap, y || io.KeyShift);
        }
        return;
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
        ui_window_key_consume(ImGuiKey_Z);
        if (reason != CG_EDIT_OK) cv_edit_report_blocked(reason);
        else cv_edit_undo(snap, io.KeyShift); /* Ctrl+Shift+Z = redo */
        return;
    }
    if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
        ui_window_key_consume(ImGuiKey_Y);
        if (reason != CG_EDIT_OK) cv_edit_report_blocked(reason);
        else cv_edit_undo(snap, true);
        return;
    }
    /* pohled Screen: jen undo a redo (výběr archu není vidět, úprava by byla nechtěná) */
    if (!s || cv_ui()->opts.view == CG_VIEW_SCREEN) return;
    const bool canvas = cv_ui()->opts.view == CG_VIEW_CANVAS;
    /* Ctrl+C v pohledu Canvas (v pohledu Sheet ji vyřizuje arch při fokusu): text bajtů do schránky
     * systému a znaky do schránky okna; jde i při zákazu editace */
    if (canvas && io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
        ui_window_key_consume(ImGuiKey_C);
        cv_copy_bytes(snap, s);
        cv_edit_copy(snap, s);
        return;
    }
    if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
        ui_window_key_consume(ImGuiKey_V);
        if (reason != CG_EDIT_OK) cv_edit_report_blocked(reason);
        else cv_edit_paste(snap, s);
        return;
    }
    if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_I, false)) {
        ui_window_key_consume(ImGuiKey_I);
        if (reason != CG_EDIT_OK) cv_edit_report_blocked(reason);
        else cv_edit_invert(snap, s);
        return;
    }
    if (canvas && io.KeyCtrl && !io.KeyShift) {
        /* Ctrl + šipky: posun obsahu plátna o bod s rotací */
        static const ImGuiKey k_arrows[4] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
        static const en_CG_XFORM k_shift[4] = {CG_XFORM_SHIFT_LEFT, CG_XFORM_SHIFT_RIGHT, CG_XFORM_SHIFT_UP, CG_XFORM_SHIFT_DOWN};
        for (int i = 0; i < 4; i++) {
            if (!ImGui::IsKeyPressed(k_arrows[i], true)) continue;
            for (ImGuiKey k : k_arrows) ui_window_key_consume(k);
            if (reason != CG_EDIT_OK) cv_edit_report_blocked(reason);
            else cv_edit_transform(snap, s, k_shift[i]);
            return;
        }
    }
    if (io.KeyCtrl || io.KeyShift) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
        ui_window_key_consume(ImGuiKey_Delete);
        if (reason != CG_EDIT_OK) cv_edit_report_blocked(reason);
        else cv_edit_clear_selection(snap, s);
        return;
    }
    static const ImGuiKey k_xkeys[3] = {ImGuiKey_H, ImGuiKey_V, ImGuiKey_R};
    static const en_CG_XFORM k_xops[3] = {CG_XFORM_FLIP_H, CG_XFORM_FLIP_V, CG_XFORM_ROTATE_CW};
    for (int i = 0; i < 3; i++) {
        if (!ImGui::IsKeyPressed(k_xkeys[i], false)) continue;
        ui_window_key_consume(k_xkeys[i]);
        if (reason != CG_EDIT_OK) cv_edit_report_blocked(reason);
        else cv_edit_transform(snap, s, k_xops[i]);
        return;
    }
}

#endif /* defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS) */
