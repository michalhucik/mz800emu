/**
 * @file   pcg_view_edit.cpp
 * @brief  Editace znaků v okně PCG Editor: pracovní kopie rovin, zápis do cíle, undo a redo, klávesy editace.
 *
 * Cíl zápisu podle režimu okna: v režimu Live stroj (lepidlo pcg_window_write_chars(), jeden
 * příkaz fronty debuggeru na dávku znaků, obraz emulátoru se překreslí), v režimu Project roviny
 * snímku projektu (pv_project_set_chars()). Operace pracují nad pracovní kopií rovin
 * (`s_work`, kopie rovin snímku, který okno ukazuje) a množinou skutečně změněných znaků;
 * zapisují se jen ty.
 *
 * Undo a redo mají dva zásobníky (st_PCG_UNDO, mez paměti PCG_UNDO_DEFAULT_LIMIT): režim Live
 * a režim Project. Zásobník Live přežije zavření okna; zásobník Project se maže při Open project
 * a Back to Live. Zásobník se posune až po úspěšném zápisu znaků do cíle (dvoufázové
 * mz1500_pcg_undo_apply() + mz1500_pcg_undo_step()).
 *
 * Tah tužkou (nástroje plátna) se zapisuje jednou za snímek UI (pv_edit_flush() na konci
 * kreslení okna), ne při každém pohybu myši.
 *
 * Transformace výběru: geometrické (zrcadla, otočení, posun o bod s rotací) jen nad výběrem do
 * 8 x 8 znaků jako jednou plochou, po znacích (vymazání, inverze rovin, kopie) nad libovolným
 * výběrem; prohození dvou znaků. Schránka okna (kopie a vložení znaků) je jedna pro oba režimy
 * a neukládá se. Každá úprava je jeden krok undo.
 *
 * Celý obsah souboru je pod `#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)` jako tělo
 * okna (pcg_view_ui.cpp).
 *
 * @par Vlákna
 * Jen UI vlákno. Zápis do stroje blokuje vlákno UI do zpracování příkazu vláknem emulace
 * (v pauze hned, za běhu do konce snímku).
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

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"
#include "ui-imgui/debugger/pcg/pcg_view_internal.h"
#include "ui-imgui/debugger/pcg/pcg_window.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_shortcut.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief Roviny před operací (začátek tahu, jednorázová operace); 24 KB, proto statické. */
static uint8_t s_before[3][MZ1500_PCG_PLANE_SIZE];
/** @brief Pracovní kopie rovin: operace editace mění tyto roviny, do cíle jdou změněné znaky. */
static uint8_t s_work[3][MZ1500_PCG_PLANE_SIZE];
/**
 * @brief Roviny tahu tak, jak se skutečně zapsaly do cíle: na začátku tahu kopie rovin snímku, po každém
 *        úspěšném zápisu se do nich přenesou zapsané znaky z `s_work`. Z nich bere krok undo tahu stav
 *        "po", takže při selhání zápisu uprostřed tahu nenese body, které se nezapsaly. 24 KB, proto statické.
 */
static uint8_t s_written[3][MZ1500_PCG_PLANE_SIZE];

/**
 * @brief Stav editoru (jediná instance).
 *
 * Invarianty: zásobníky jsou inicializované od prvního použití (`init`); při `stroke == false`
 * jsou množiny tahu bez významu; `pending_set` je podmnožina `stroke_set`, `written_set`
 * obsahuje znaky tahu, které se už zapsaly do cíle, a jejich zapsané bajty drží `s_written`.
 */
typedef struct st_PV_EDIT {
    bool init;                    /**< zásobníky jsou inicializované */
    st_PCG_UNDO undo_live;        /**< zásobník režimu Live (přežije zavření okna) */
    st_PCG_UNDO undo_project;     /**< zásobník režimu Project (maže se při Open project a Back to Live) */
    bool stroke;                  /**< probíhá tah (tužka, guma) */
    bool stroke_project;          /**< tah začal v režimu Project */
    const char *stroke_label;     /**< popis kroku tahu (N_()) */
    st_PCG_EDIT_SET stroke_set;   /**< znaky změněné tahem */
    st_PCG_EDIT_SET pending_set;  /**< znaky změněné od posledního zápisu do cíle */
    st_PCG_EDIT_SET written_set;  /**< znaky tahu, které se zapsaly do cíle */
    bool write_req;               /**< otevřít modál Write to Machine při příštím kreslení */
    bool write_open;              /**< modál Write to Machine je otevřený */
    bool write_pal;               /**< zaškrtávací pole Also write the palette */
    unsigned inv_menu_mask;       /**< roviny zaškrtnuté v otevřené nabídce inverze (bit 0 modrá, 1 červená, 2 zelená) */
} st_PV_EDIT;

/** @brief Stav editoru. */
static st_PV_EDIT s_ed;

/** @brief Schránka okna (jedna pro režim Live i Project, neukládá se); 26 KB, proto statická. */
static st_PCG_EDIT_CLIP s_clip;

/** @brief Stav myši plátna: nic se neděje. */
#define PV_DRAG_NONE 0
/** @brief Stav myši plátna: tah tužkou nebo gumou. */
#define PV_DRAG_STROKE 1
/** @brief Stav myši plátna: tažení obdélníku nebo čáry (náhled). */
#define PV_DRAG_SHAPE 2
/** @brief Stav myši plátna: tažení zrušené Esc, čeká se na puštění tlačítka. */
#define PV_DRAG_WAIT 3

/**
 * @brief Stav plátna (jediná instance).
 *
 * Invarianty: `cv` platí jen při `has_cv` (plátno z posledního kreslení); `drag_cv` je plátno,
 * nad kterým začalo tažení (platí při `drag` STROKE nebo SHAPE); `hover_x`, `hover_y` jsou -1,
 * když myš není nad plochou plátna.
 */
typedef struct st_PV_CANVAS {
    st_PCG_EDIT_CANVAS cv;      /**< plátno z posledního kreslení */
    bool has_cv;                /**< plátno existuje (výběr nejvýš 8 x 8 s aspoň jedním znakem) */
    int px;                     /**< px na bod v posledním kreslení */
    int hover_x, hover_y;       /**< bod pod myší, -1 = mimo plochu */
    int drag;                   /**< PV_DRAG_* */
    int button;                 /**< tlačítko tažení: 0 levé, 1 pravé */
    int tool;                   /**< nástroj tažení (en_PCG_CNV_TOOL) */
    unsigned index;             /**< index barvy tažení */
    int ax, ay;                 /**< kotva tvaru (bod stisku) */
    int lx, ly;                 /**< minulý bod tahu, u tvaru protější roh */
    st_PCG_EDIT_CANVAS drag_cv; /**< plátno, nad kterým tažení začalo */
    float group_w[6];           /**< šířky skupin řady 2 z minulého snímku (0 = neznámá) */
    int frame;                  /**< ImGui::GetFrameCount() posledního kreslení plátna */
    bool focus_req;             /**< plocha plátna má při příštím kreslení převzít fokus klávesnice */
} st_PV_CANVAS;

/** @brief Stav plátna. */
static st_PV_CANVAS s_cnv;

static void pv_canvas_keys(const st_PCG_VIEW_ARRANGE *l, bool blocked);
static void pv_stroke_end(void);

/** @brief Inicializuje zásobníky při prvním použití. */
static void pv_edit_init_once(void)
{
    if (s_ed.init) return;
    s_ed.init = true;
    mz1500_pcg_undo_init(&s_ed.undo_live, PCG_UNDO_DEFAULT_LIMIT);
    mz1500_pcg_undo_init(&s_ed.undo_project, PCG_UNDO_DEFAULT_LIMIT);
}

/** @brief Zásobník aktivního režimu (Project v režimu Project, jinak Live). */
static st_PCG_UNDO *pv_edit_stack(void)
{
    pv_edit_init_once();
    return pv_project_mode() ? &s_ed.undo_project : &s_ed.undo_live;
}

void pv_edit_reset(void)
{
    pv_edit_init_once();
    mz1500_pcg_undo_free(&s_ed.undo_live);
    mz1500_pcg_undo_free(&s_ed.undo_project);
    s_ed.stroke = false;
    s_ed.stroke_project = false;
    s_ed.stroke_label = NULL;
    mz1500_pcg_edit_set_clear(&s_ed.stroke_set);
    mz1500_pcg_edit_set_clear(&s_ed.pending_set);
    mz1500_pcg_edit_set_clear(&s_ed.written_set);
    s_ed.write_req = false;
    s_ed.write_open = false;
    s_ed.write_pal = false;
    s_ed.inv_menu_mask = 0;
    s_clip.valid = false;
    memset(&s_cnv, 0, sizeof(s_cnv));
    s_cnv.hover_x = s_cnv.hover_y = -1;
}

void pv_edit_project_undo_clear(void)
{
    pv_edit_init_once();
    mz1500_pcg_undo_free(&s_ed.undo_project);
}

unsigned pv_edit_undo_count(bool redo)
{
    return mz1500_pcg_undo_count(pv_edit_stack(), redo);
}

bool pv_edit_blocked(const st_PCG_SNAPSHOT *snap)
{
    return !snap->valid || (!pv_project_mode() && pv_ui()->frozen);
}

/**
 * @brief Zapíše znaky z rovin do cíle aktivního režimu.
 * @param plane Roviny se zdrojovými bajty.
 * @param chars Znaky k zápisu.
 * @return true = zapsáno (Project vždy, Live podle výsledku příkazu fronty).
 */
static bool pv_edit_write_target(const uint8_t plane[3][MZ1500_PCG_PLANE_SIZE], const st_PCG_EDIT_SET *chars)
{
    if (pv_project_mode()) {
        pv_project_set_chars(plane, chars);
        return true;
    }
    return pcg_window_write_chars(plane, chars);
}

/** @brief Ohlásí neúspěšný zápis do stroje ve stavovém řádku. */
static void pv_edit_write_failed(void)
{
    pv_status_message(_("Writing to the machine failed."), UI_STATUS_ERROR);
}

bool pv_edit_commit(const uint8_t before[3][MZ1500_PCG_PLANE_SIZE], const uint8_t after[3][MZ1500_PCG_PLANE_SIZE],
                    const st_PCG_EDIT_SET *changed, const char *label)
{
    if (mz1500_pcg_edit_set_count(changed) == 0) return true;
    if (!pv_edit_write_target(after, changed)) {
        pv_edit_write_failed();
        return false;
    }
    (void)mz1500_pcg_undo_push(pv_edit_stack(), label, before, after, changed, NULL, NULL);
    return true;
}

en_PV_EDIT_RES pv_edit_undo(const st_PCG_SNAPSHOT *snap, bool redo, unsigned *conflicts_out)
{
    if (conflicts_out) *conflicts_out = 0;
    if (pv_edit_blocked(snap)) return PV_EDIT_BLOCKED;
    if (s_ed.stroke) return PV_EDIT_BUSY;
    st_PCG_UNDO *u = pv_edit_stack();
    if (!mz1500_pcg_undo_can(u, redo)) return PV_EDIT_NO_STEP;
    const bool project = pv_project_mode();

    memcpy(s_work, snap->plane, sizeof(s_work));
    /* Live: kolik znaků kroku mezitím přepsal program (krok se provede i tak) */
    const unsigned conflicts = project ? 0u : mz1500_pcg_undo_conflicts(u, redo, s_work);
    if (conflicts_out) *conflicts_out = conflicts;
    st_PCG_EDIT_SET ch;
    mz1500_pcg_edit_set_clear(&ch);
    uint8_t pal[8];
    bool pal_changed = false;
    (void)mz1500_pcg_undo_apply(u, redo, s_work, &ch, pal, &pal_changed);

    if (!pv_edit_write_target(s_work, &ch)) {
        /* příkaz fronty při chybě nezapíše nic: stroj i zásobník zůstávají, jak byly */
        pv_edit_write_failed();
        return PV_EDIT_WRITE_FAILED;
    }
    /* znaky jsou ve stroji: krok se posune, aby zásobník odpovídal znakům stroje, i když zápis
     * palety (nese ji jen krok Write to machine v zásobníku Live) selže; to ohlásí stavový řádek */
    mz1500_pcg_undo_step(u, redo);
    if (pal_changed && !project && !pcg_window_write_palette(pal)) {
        pv_edit_write_failed();
        return PV_EDIT_PAL_FAILED;
    }
    if (conflicts > 0) {
        char m[192];
        snprintf(m, sizeof(m),
                 ngettext("%u character had been changed by the machine since; restored anyway.",
                          "%u characters had been changed by the machine since; restored anyway.", conflicts),
                 conflicts);
        pv_status_message(m, UI_STATUS_WARN);
    }
    return PV_EDIT_OK;
}

/**
 * @brief Dokončí operaci nad pracovní kopií: zápis do cíle a krok undo (pv_edit_commit()) s výsledkem.
 * @param ch      Změněné znaky; nesmí být NULL.
 * @param label   Popis kroku undo (N_()).
 * @param changed Výstup: počet změněných znaků (smí být NULL); při neúspěchu zápisu 0.
 * @return PV_EDIT_OK, nebo PV_EDIT_WRITE_FAILED (zápis do stroje selhal, nic se nezměnilo).
 */
static en_PV_EDIT_RES pv_edit_finish(const st_PCG_EDIT_SET *ch, const char *label, unsigned *changed)
{
    const unsigned n = mz1500_pcg_edit_set_count(ch);
    if (!pv_edit_commit(s_before, s_work, ch, label)) return PV_EDIT_WRITE_FAILED;
    if (changed) *changed = n;
    return PV_EDIT_OK;
}

en_PV_EDIT_RES pv_edit_clear_selection(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, unsigned *changed)
{
    if (changed) *changed = 0;
    static uint16_t codes[MZ1500_PCG_CHARS];
    const unsigned n = pv_sel_codes(l, codes);
    if (n == 0) return PV_EDIT_SEL_NO_CHARS;
    memcpy(s_before, snap->plane, sizeof(s_before));
    memcpy(s_work, snap->plane, sizeof(s_work));
    st_PCG_EDIT_SET ch;
    mz1500_pcg_edit_set_clear(&ch);
    mz1500_pcg_edit_clear(s_work, codes, n, &ch);
    return pv_edit_finish(&ch, N_("Clear"), changed);
}

bool pv_edit_ready_for(const st_PCG_SNAPSHOT *snap)
{
    return !pv_edit_blocked(snap) && !s_ed.stroke && !pv_canvas_busy();
}

/** @brief Krátké jméno pv_edit_ready_for() pro vnitřní použití v tomto souboru. */
#define pv_edit_ready(snap) pv_edit_ready_for(snap)

pv_plane_ptr pv_edit_op_begin(const st_PCG_SNAPSHOT *snap)
{
    if (!pv_edit_ready(snap)) return NULL;
    memcpy(s_before, snap->plane, sizeof(s_before));
    memcpy(s_work, snap->plane, sizeof(s_work));
    return s_work;
}

bool pv_edit_op_commit(const st_PCG_EDIT_SET *changed, const char *label)
{
    return pv_edit_commit(s_before, s_work, changed, label);
}

/**
 * @brief Plátno z výběru archu pro geometrickou úpravu.
 * @param l       Sestavené rozvržení archu.
 * @param[out] cv Plátno (platí jen při true).
 * @param report  Při false ohlásit důvod ve stavovém řádku.
 * @return false = výběr je větší než 8 x 8 znaků nebo nemá žádný znak.
 */
static bool pv_sel_canvas(const st_PCG_VIEW_ARRANGE *l, st_PCG_EDIT_CANVAS *cv, bool report)
{
    unsigned c0, r0, c1, r1;
    pv_sel_rect(&c0, &r0, &c1, &r1);
    const unsigned w = c1 - c0 + 1, h = r1 - r0 + 1;
    if (w > PCG_EDIT_CANVAS_MAX || h > PCG_EDIT_CANVAS_MAX) {
        if (report) pv_status_message(_("Select at most 8 x 8 characters to edit them."), UI_STATUS_WARN);
        return false;
    }
    if (!mz1500_pcg_edit_canvas_from_sheet(cv, l, c0, r0, w, h) || mz1500_pcg_edit_canvas_chars(cv) == 0) {
        if (report) pv_status_message(_("The selection has no characters."), UI_STATUS_WARN);
        return false;
    }
    return true;
}

/**
 * @brief Důvod, proč editace teď nejde (pv_edit_ready_for() je false).
 * @param snap Snímek, který okno ukazuje.
 * @return PV_EDIT_BLOCKED (zakázaná editace), nebo PV_EDIT_BUSY (tah nebo tažení na plátně).
 */
static en_PV_EDIT_RES pv_edit_not_ready(const st_PCG_SNAPSHOT *snap)
{
    return pv_edit_blocked(snap) ? PV_EDIT_BLOCKED : PV_EDIT_BUSY;
}

en_PV_EDIT_RES pv_edit_transform(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, en_PCG_EDIT_XFORM op, unsigned *changed)
{
    if (changed) *changed = 0;
    if (!pv_edit_ready(snap)) return pv_edit_not_ready(snap);
    st_PCG_EDIT_CANVAS cv;
    if (!pv_sel_canvas(l, &cv, true)) {
        unsigned c0, r0, c1, r1;
        pv_sel_rect(&c0, &r0, &c1, &r1);
        return (c1 - c0 + 1 > PCG_EDIT_CANVAS_MAX || r1 - r0 + 1 > PCG_EDIT_CANVAS_MAX) ? PV_EDIT_SEL_TOO_LARGE : PV_EDIT_SEL_NO_CHARS;
    }
    if (op == PCG_EDIT_ROTATE_CW && cv.w != cv.h) {
        pv_status_message(_("Rotation needs a square selection."), UI_STATUS_WARN);
        return PV_EDIT_NOT_SQUARE;
    }
    const char *label;
    switch (op) {
        case PCG_EDIT_FLIP_H: label = N_("Flip horizontally"); break;
        case PCG_EDIT_FLIP_V: label = N_("Flip vertically"); break;
        case PCG_EDIT_ROTATE_CW: label = N_("Rotate"); break;
        default: label = N_("Shift dots"); break;
    }
    memcpy(s_before, snap->plane, sizeof(s_before));
    memcpy(s_work, snap->plane, sizeof(s_work));
    st_PCG_EDIT_SET ch;
    mz1500_pcg_edit_set_clear(&ch);
    if (!mz1500_pcg_edit_transform(s_work, &cv, op, &ch)) return PV_EDIT_OK;
    return pv_edit_finish(&ch, label, changed);
}

en_PV_EDIT_RES pv_edit_invert(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, unsigned mask, unsigned *changed)
{
    if (changed) *changed = 0;
    if (!pv_edit_ready(snap)) return pv_edit_not_ready(snap);
    if ((mask & 7u) == 0) return PV_EDIT_OK;
    static uint16_t codes[MZ1500_PCG_CHARS];
    const unsigned n = pv_sel_codes(l, codes);
    if (n == 0) return PV_EDIT_SEL_NO_CHARS;
    memcpy(s_before, snap->plane, sizeof(s_before));
    memcpy(s_work, snap->plane, sizeof(s_work));
    st_PCG_EDIT_SET ch;
    mz1500_pcg_edit_set_clear(&ch);
    mz1500_pcg_edit_invert(s_work, codes, n, mask & 7u, &ch);
    return pv_edit_finish(&ch, N_("Invert"), changed);
}

en_PV_EDIT_RES pv_edit_swap(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, unsigned *changed)
{
    if (changed) *changed = 0;
    if (!pv_edit_ready(snap)) return pv_edit_not_ready(snap);
    static uint16_t codes[MZ1500_PCG_CHARS];
    if (pv_sel_codes(l, codes) != 2) {
        pv_status_message(_("Select exactly two characters to swap them."), UI_STATUS_WARN);
        return PV_EDIT_NEED_TWO;
    }
    memcpy(s_before, snap->plane, sizeof(s_before));
    memcpy(s_work, snap->plane, sizeof(s_work));
    st_PCG_EDIT_SET ch;
    mz1500_pcg_edit_set_clear(&ch);
    if (!mz1500_pcg_edit_swap(s_work, codes[0], codes[1], &ch)) return PV_EDIT_OK;
    return pv_edit_finish(&ch, N_("Swap"), changed);
}

void pv_edit_copy(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l)
{
    if (!snap->valid) return;
    unsigned c0, r0, c1, r1;
    pv_sel_rect(&c0, &r0, &c1, &r1);
    if (!mz1500_pcg_edit_clip_copy(&s_clip, snap->plane, l, c0, r0, c1 - c0 + 1, r1 - r0 + 1)) {
        char m[160];
        snprintf(m, sizeof(m), _("The selection is too large to copy the characters (at most %u positions)."), (unsigned)PCG_EDIT_CLIP_MAX);
        pv_status_message(m, UI_STATUS_WARN);
    }
}

/**
 * @brief Vloží schránku okna od levého horního rohu výběru (jeden krok undo) a vybere vložený obdélník.
 *
 * Prázdná schránka a tvar přes okraj archu jen ohlásí stavový řádek (nic se nezmění). Pozice
 * schránky bez znaku a cílová prázdná místa archu se přeskočí.
 *
 * @param snap Snímek, který okno ukazuje.
 * @param l    Sestavené rozvržení archu.
 */
static void pv_edit_paste(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l)
{
    if (!pv_edit_ready(snap)) return;
    if (!s_clip.valid) {
        pv_status_message(ui_shortcut_text(_("Nothing to paste: copy characters first (Ctrl+C).")).c_str(), UI_STATUS_WARN);
        return;
    }
    unsigned c0, r0, c1, r1;
    pv_sel_rect(&c0, &r0, &c1, &r1);
    memcpy(s_before, snap->plane, sizeof(s_before));
    memcpy(s_work, snap->plane, sizeof(s_work));
    st_PCG_EDIT_SET ch;
    mz1500_pcg_edit_set_clear(&ch);
    if (!mz1500_pcg_edit_clip_paste(&s_clip, s_work, l, c0, r0, &ch)) {
        pv_status_message(_("The copied characters do not fit into the sheet from here."), UI_STATUS_WARN);
        return;
    }
    if (!pv_edit_commit(s_before, s_work, &ch, N_("Paste"))) return;
    st_PCG_VIEW_UI *pv = pv_ui();
    pv->anc_c = c0;
    pv->anc_r = r0;
    pv->cur_c = c0 + s_clip.w - 1;
    pv->cur_r = r0 + s_clip.h - 1;
    pv->scroll_req = true;
}

void pv_edit_keys(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l)
{
    if (s_ed.stroke || pv_canvas_busy()) return;
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
    if (ImGui::IsAnyItemActive() || ui_popup_was_open_last_frame()) return;
    const bool canvas = pv_ui()->opts.chars_view == PCG_VIEW_CHARS_CANVAS;
    const ImGuiIO &io = ImGui::GetIO();
    if (io.KeyAlt) return;
    const bool blocked = pv_edit_blocked(snap);
    if (canvas) pv_canvas_keys(l, blocked);
    /* Ctrl+C v pohledu Canvas; v pohledu Sheet ji vyřizuje arch při fokusu (pv_sheet_keys()) */
    if (canvas && io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
        ui_window_key_consume(ImGuiKey_C);
        pv_copy_bytes(snap, l);
        pv_edit_copy(snap, l);
    }
    if (blocked) return;

    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
        ui_window_key_consume(ImGuiKey_Z);
        (void)pv_edit_undo(snap, io.KeyShift, NULL); /* Ctrl+Shift+Z = redo */
        return;
    }
    if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
        ui_window_key_consume(ImGuiKey_Y);
        (void)pv_edit_undo(snap, true, NULL);
        return;
    }
    if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_V, false)) {
        ui_window_key_consume(ImGuiKey_V);
        pv_edit_paste(snap, l);
        return;
    }
    if (io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_I, false)) {
        ui_window_key_consume(ImGuiKey_I);
        (void)pv_edit_invert(snap, l, (unsigned)pv_ui()->opts.inv_mask, NULL);
        return;
    }
    if (canvas && io.KeyCtrl && !io.KeyShift) {
        /* Ctrl + šipky: posun obsahu plátna o bod s rotací */
        static const ImGuiKey k_arrows[4] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
        static const en_PCG_EDIT_XFORM k_shift[4] = {PCG_EDIT_SHIFT_LEFT, PCG_EDIT_SHIFT_RIGHT, PCG_EDIT_SHIFT_UP, PCG_EDIT_SHIFT_DOWN};
        for (int i = 0; i < 4; i++) {
            if (ImGui::IsKeyPressed(k_arrows[i], true)) {
                ui_window_key_consume(k_arrows[i]);
                (void)pv_edit_transform(snap, l, k_shift[i], NULL);
                return;
            }
        }
    }
    if (io.KeyCtrl || io.KeyShift) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
        ui_window_key_consume(ImGuiKey_Delete);
        (void)pv_edit_clear_selection(snap, l, NULL);
        return;
    }
    static const ImGuiKey k_xkeys[3] = {ImGuiKey_H, ImGuiKey_V, ImGuiKey_R};
    static const en_PCG_EDIT_XFORM k_xops[3] = {PCG_EDIT_FLIP_H, PCG_EDIT_FLIP_V, PCG_EDIT_ROTATE_CW};
    for (int i = 0; i < 3; i++) {
        if (ImGui::IsKeyPressed(k_xkeys[i], false)) {
            ui_window_key_consume(k_xkeys[i]);
            (void)pv_edit_transform(snap, l, k_xops[i], NULL);
            return;
        }
    }
}

void pv_edit_flush(void)
{
    if (s_cnv.drag != PV_DRAG_NONE && s_cnv.frame != ImGui::GetFrameCount()) {
        /* plátno se v tomto snímku nekreslilo (jiný pohled, záložka, zavřené okno): tažení skončí,
         * rozpracovaný tah se dokončí, náhled tvaru se zahodí. Stav tažení se nuluje před
         * pv_stroke_end(): ta volá tuto funkci znovu a se stavem STROKE by se zacyklila. */
        const bool stroke = s_cnv.drag == PV_DRAG_STROKE;
        s_cnv.drag = PV_DRAG_NONE;
        if (stroke) pv_stroke_end();
        return;
    }
    if (!s_ed.stroke || mz1500_pcg_edit_set_count(&s_ed.pending_set) == 0) return;
    if (s_ed.stroke_project != pv_project_mode()) {
        /* režim se během tahu změnil: zbytek tahu se nezapíše */
        mz1500_pcg_edit_set_clear(&s_ed.pending_set);
        return;
    }
    if (!pv_edit_write_target(s_work, &s_ed.pending_set)) {
        pv_edit_write_failed();
        mz1500_pcg_edit_set_clear(&s_ed.pending_set);
        /* tah končí; krok undo pokryje jen znaky, které se zapsaly, se stavem po posledním úspěšném
         * zápisu (příkaz fronty při chybě nezapíše nic, cíl tedy drží s_written) */
        (void)mz1500_pcg_undo_push(pv_edit_stack(), s_ed.stroke_label, s_before, s_written, &s_ed.written_set, NULL, NULL);
        s_ed.stroke = false;
        /* další pohyb s drženým tlačítkem nekreslí; nové tažení až po puštění */
        if (s_cnv.drag == PV_DRAG_STROKE) s_cnv.drag = PV_DRAG_WAIT;
        return;
    }
    uint8_t b[PCG_EDIT_CHAR_BYTES];
    for (unsigned c = 0; c < MZ1500_PCG_CHARS; c++) {
        if (!mz1500_pcg_edit_set_has(&s_ed.pending_set, c)) continue;
        mz1500_pcg_edit_char_get(s_work, c, b);
        mz1500_pcg_edit_char_set(s_written, c, b, NULL);
    }
    mz1500_pcg_edit_set_union(&s_ed.written_set, &s_ed.pending_set);
    mz1500_pcg_edit_set_clear(&s_ed.pending_set);
}

/* ================================================================
 * Plátno (pohled Canvas)
 * ================================================================ */

/** @brief Logické px na bod pro volby `cnv_zoom` 1 až 7 (položka 0 = Fit se počítá). */
static const float k_cnv_px[PCG_CNV_ZOOM_MAX + 1] = {0.0f, 4.0f, 8.0f, 12.0f, 16.0f, 24.0f, 32.0f, 48.0f};
/** @brief Největší počet px na bod při zvětšení Fit. */
#define PCG_CNV_FIT_MAX 64
/** @brief Mřížka bodů se kreslí od tolika px na bod. */
#define PCG_CNV_GRID_MIN_PX 6
/** @brief Alfa bodů náhledu obdélníku a čáry (60 %). */
#define PCG_CNV_PREVIEW_ALPHA 0x99

/** @brief Roviny náhledu tvaru (jen body tvaru s indexem 7); 24 KB, proto statické. */
static uint8_t s_preview[3][MZ1500_PCG_PLANE_SIZE];

bool pv_canvas_busy(void)
{
    return s_cnv.drag == PV_DRAG_STROKE || s_cnv.drag == PV_DRAG_SHAPE;
}

/**
 * @brief Začne tah: before = work = roviny snímku, množiny tahu prázdné.
 * @param snap  Snímek, který okno ukazuje.
 * @param label Popis kroku undo (N_()).
 */
static void pv_stroke_begin(const st_PCG_SNAPSHOT *snap, const char *label)
{
    memcpy(s_before, snap->plane, sizeof(s_before));
    memcpy(s_work, snap->plane, sizeof(s_work));
    memcpy(s_written, snap->plane, sizeof(s_written));
    s_ed.stroke = true;
    s_ed.stroke_project = pv_project_mode();
    s_ed.stroke_label = label;
    mz1500_pcg_edit_set_clear(&s_ed.stroke_set);
    mz1500_pcg_edit_set_clear(&s_ed.pending_set);
    mz1500_pcg_edit_set_clear(&s_ed.written_set);
}

/**
 * @brief Úsek tahu: čára z minulého bodu do nového nad pracovní kopií; změněné znaky do množin tahu.
 * @param cv    Plátno tahu.
 * @param x0    Sloupec minulého bodu.
 * @param y0    Řádek minulého bodu.
 * @param x1    Sloupec nového bodu.
 * @param y1    Řádek nového bodu.
 * @param index Index barvy.
 */
static void pv_stroke_line(const st_PCG_EDIT_CANVAS *cv, int x0, int y0, int x1, int y1, unsigned index)
{
    st_PCG_EDIT_SET ch;
    mz1500_pcg_edit_set_clear(&ch);
    mz1500_pcg_edit_line(s_work, cv, x0, y0, x1, y1, index, &ch);
    mz1500_pcg_edit_set_union(&s_ed.stroke_set, &ch);
    mz1500_pcg_edit_set_union(&s_ed.pending_set, &ch);
}

/** @brief Konec tahu: zbytek do cíle a jeden krok undo se znaky, které se zapsaly (stav po z `s_written`). */
static void pv_stroke_end(void)
{
    if (!s_ed.stroke) return;
    pv_edit_flush();
    if (!s_ed.stroke) return; /* zápis selhal: flush tah ukončil a krok vložil */
    if (s_ed.stroke_project == pv_project_mode())
        (void)mz1500_pcg_undo_push(pv_edit_stack(), s_ed.stroke_label, s_before, s_written, &s_ed.written_set, NULL, NULL);
    s_ed.stroke = false;
}

bool pv_chars_view_switch(void)
{
    st_PCG_VIEW_UI *pv = pv_ui();
    const char *labels[2] = {_("Sheet"), _("Canvas")};
    const bool changed = ui_segmented("##pcg_cview", labels, 2, &pv->opts.chars_view);
    ui_test_mark("pcg.cview");
    ui_tooltip(_("Show all characters, or edit the selected characters on a canvas"));
    return changed;
}

/** @brief Popis nástroje plátna. */
typedef struct st_PV_TOOL_DEF {
    const char *id;   /**< ID tlačítka */
    const char *icon; /**< ikona */
    const char *fb;   /**< text místo ikony bez písma ikon (nepřeložený, N_()) */
    const char *tip;  /**< bublina (nepřeložená, N_()) */
    const char *mark; /**< značka testu */
} st_PV_TOOL_DEF;

/** @brief Nástroje v pořadí en_PCG_CNV_TOOL. */
static const st_PV_TOOL_DEF k_tools[6] = {
    {"##pcg_tool_pencil", ICON_LC_PENCIL, N_("Draw"), N_("Pencil (B)"), "pcg.tool_pencil"},
    {"##pcg_tool_eraser", ICON_LC_ERASER, N_("Erase"), N_("Eraser (E)"), "pcg.tool_eraser"},
    {"##pcg_tool_fill", ICON_LC_PAINT_BUCKET, N_("Fill"), N_("Fill (G)"), "pcg.tool_fill"},
    {"##pcg_tool_rect", ICON_LC_SQUARE, N_("Draw rectangle"), N_("Rectangle (U); hold Shift when releasing for a filled one"), "pcg.tool_rect"},
    {"##pcg_tool_line", ICON_LC_SLASH, N_("Draw line"), N_("Line (L)"), "pcg.tool_line"},
    {"##pcg_tool_pick", ICON_LC_PIPETTE, N_("Pick color"), N_("Color picker (I); Ctrl + click with another tool also picks"), "pcg.tool_pick"},
};

/** @brief Tlačítka geometrických úprav v pořadí en_PCG_EDIT_XFORM. */
static const st_PV_TOOL_DEF k_xforms[7] = {
    {"##pcg_flip_h", ICON_LC_FLIP_HORIZONTAL, N_("Flip horizontally"), N_("Flip horizontally (H)"), "pcg.flip_h"},
    {"##pcg_flip_v", ICON_LC_FLIP_VERTICAL, N_("Flip vertically"), N_("Flip vertically (V)"), "pcg.flip_v"},
    {"##pcg_rotate", ICON_LC_ROTATE_CW, N_("Rotate"), N_("Rotate clockwise (R); the selection must be square"), "pcg.rotate"},
    {"##pcg_shift_l", ICON_LC_ARROW_LEFT, N_("Shift left"), N_("Shift the dots left; the dot that falls out comes back on the other side (Ctrl+Left)"),
     "pcg.shift_left"},
    {"##pcg_shift_r", ICON_LC_ARROW_RIGHT, N_("Shift right"),
     N_("Shift the dots right; the dot that falls out comes back on the other side (Ctrl+Right)"), "pcg.shift_right"},
    {"##pcg_shift_u", ICON_LC_ARROW_UP, N_("Shift up"), N_("Shift the dots up; the dot that falls out comes back on the other side (Ctrl+Up)"),
     "pcg.shift_up"},
    {"##pcg_shift_d", ICON_LC_ARROW_DOWN, N_("Shift down"), N_("Shift the dots down; the dot that falls out comes back on the other side (Ctrl+Down)"),
     "pcg.shift_down"},
};

/**
 * @brief Nabídka inverze: tři zaškrtávací pole rovin a tlačítko Invert (volba se uloží do `opts.inv_mask`).
 * @param snap Snímek, který okno ukazuje.
 * @param l    Sestavené rozvržení archu.
 * @pre Na stejné úrovni zásobníku ID jako ImGui::OpenPopup("##pcg_inv_menu").
 */
static void pv_invert_menu(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l)
{
    if (!ImGui::BeginPopup("##pcg_inv_menu")) return;
    static const char *const k_marks[3] = {"pcg.inv_blue", "pcg.inv_red", "pcg.inv_green"};
    const char *labels[3] = {_L("Blue##pcg_inv_b"), _L("Red##pcg_inv_r"), _L("Green##pcg_inv_g")};
    for (int p = 0; p < 3; p++) {
        bool on = (s_ed.inv_menu_mask >> p) & 1u;
        if (ui_checkbox(labels[p], &on)) s_ed.inv_menu_mask = on ? (s_ed.inv_menu_mask | (1u << p)) : (s_ed.inv_menu_mask & ~(1u << p));
        ui_test_mark(k_marks[p]);
    }
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP)));
    ImGui::BeginDisabled(s_ed.inv_menu_mask == 0);
    if (ui_button(_L("Invert##pcg_inv_apply"), UI_BUTTON_PRIMARY)) {
        pv_ui()->opts.inv_mask = (int)s_ed.inv_menu_mask;
        ImGui::CloseCurrentPopup();
        (void)pv_edit_invert(snap, l, s_ed.inv_menu_mask, NULL);
    }
    ui_test_mark("pcg.inv_apply");
    ImGui::EndDisabled();
    ImGui::EndPopup();
}

void pv_canvas_toolbar_row2(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l)
{
    st_PCG_VIEW_UI *pv = pv_ui();
    const float x_end = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float gap = ui_px(UI_ROW_GAP);
    const bool blocked = pv_edit_blocked(snap);
    const bool ready = pv_edit_ready(snap);
    const char *unfreeze = _("Unfreeze the view to edit.");
    char tip[192];
    static uint16_t codes[MZ1500_PCG_CHARS];
    const unsigned nsel = snap->valid ? pv_sel_codes(l, codes) : 0u;

    /* skupina 0: přepínač pohledu */
    ImGui::BeginGroup();
    (void)pv_chars_view_switch();
    ImGui::EndGroup();
    s_cnv.group_w[0] = ImGui::GetItemRectSize().x;
    float prev_max = ImGui::GetItemRectMax().x;

    /* skupina 1: nástroje (přepínače jedné volby) */
    pv_group_place(s_cnv.group_w[1], ui_px(240.0f), x_end, prev_max);
    ImGui::BeginGroup();
    ImGui::BeginDisabled(blocked || !s_cnv.has_cv);
    for (int i = 0; i < 6; i++) {
        if (i > 0) ImGui::SameLine(0.0f, gap);
        bool on = pv->opts.cnv_tool == i;
        if (ui_toolbar_icon_toggle(k_tools[i].id, k_tools[i].icon, _(k_tools[i].fb), &on, blocked ? _("Unfreeze the view to edit.") : _(k_tools[i].tip)))
            pv->opts.cnv_tool = i;
        ui_test_mark(k_tools[i].mark);
    }
    ImGui::EndDisabled();
    ImGui::EndGroup();
    s_cnv.group_w[1] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;

    /* skupina 2: zrcadla, otočení, posun, inverze, vymazání, prohození */
    pv_group_place(s_cnv.group_w[2], ui_px(400.0f), x_end, prev_max);
    ImGui::BeginGroup();
    for (int i = 0; i < 7; i++) {
        if (i > 0) ImGui::SameLine(0.0f, gap);
        bool en = ready && s_cnv.has_cv;
        if (i == PCG_EDIT_ROTATE_CW) en = en && s_cnv.cv.w == s_cnv.cv.h;
        if (ui_toolbar_icon_button(k_xforms[i].id, k_xforms[i].icon, _(k_xforms[i].fb), en, blocked ? unfreeze : _(k_xforms[i].tip)))
            (void)pv_edit_transform(snap, l, (en_PCG_EDIT_XFORM)i, NULL);
        ui_test_mark(k_xforms[i].mark);
    }
    ImGui::SameLine(0.0f, gap);
    snprintf(tip, sizeof(tip), "%s", blocked ? unfreeze : _("Invert the chosen planes of the selected characters (Ctrl+I repeats the last choice)"));
    if (ui_toolbar_icon_button("##pcg_invert", ICON_LC_CONTRAST, _("Invert"),ready && nsel > 0, tip)) {
        s_ed.inv_menu_mask = (unsigned)pv->opts.inv_mask & 7u;
        ImGui::OpenPopup("##pcg_inv_menu");
    }
    ui_test_mark("pcg.invert");
    pv_invert_menu(snap, l);
    ImGui::SameLine(0.0f, gap);
    if (ui_toolbar_icon_button("##pcg_clear", ICON_LC_TRASH_2, _("Clear"),ready && nsel > 0, blocked ? unfreeze : _("Clear the selected characters (Delete)")))
        (void)pv_edit_clear_selection(snap, l, NULL);
    ui_test_mark("pcg.clear");
    ImGui::SameLine(0.0f, gap);
    if (ui_toolbar_icon_button("##pcg_swap", ICON_LC_ARROW_LEFT_RIGHT, _("Swap"),ready && nsel == 2,
                               blocked ? unfreeze : _("Swap the two selected characters")))
        (void)pv_edit_swap(snap, l, NULL);
    ui_test_mark("pcg.swap");
    ImGui::EndGroup();
    s_cnv.group_w[2] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;

    /* skupina 3: kopie a vložení (schránka okna) */
    pv_group_place(s_cnv.group_w[3], ui_px(80.0f), x_end, prev_max);
    ImGui::BeginGroup();
    if (ui_toolbar_icon_button("##pcg_copy", ICON_LC_COPY, _("Copy"),snap->valid && nsel > 0,
                               _("Copy the selected characters; their bytes also go to the clipboard as text (Ctrl+C)"))) {
        pv_copy_bytes(snap, l);
        pv_edit_copy(snap, l);
    }
    ui_test_mark("pcg.copy");
    ImGui::SameLine(0.0f, gap);
    if (ui_toolbar_icon_button("##pcg_paste", ICON_LC_CLIPBOARD_PASTE, _("Paste"),ready && s_clip.valid,
                               blocked ? unfreeze : _("Paste the copied characters at the top left corner of the selection (Ctrl+V)")))
        pv_edit_paste(snap, l);
    ui_test_mark("pcg.paste");
    ImGui::EndGroup();
    s_cnv.group_w[3] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;

    /* skupina 4: undo, redo (bublina s popisem kroku) */
    pv_group_place(s_cnv.group_w[4], ui_px(80.0f), x_end, prev_max);
    ImGui::BeginGroup();
    const char *ul = mz1500_pcg_undo_label(pv_edit_stack(), false);
    if (ul) snprintf(tip, sizeof(tip), _("Undo: %s (Ctrl+Z)"), _(ul));
    else snprintf(tip, sizeof(tip), "%s", _("Undo (Ctrl+Z)"));
    if (ui_toolbar_icon_button("##pcg_undo", ICON_LC_UNDO_2, _("Undo"),!blocked && ul != NULL, tip)) (void)pv_edit_undo(snap, false, NULL);
    ui_test_mark("pcg.undo");
    ImGui::SameLine(0.0f, gap);
    const char *rl = mz1500_pcg_undo_label(pv_edit_stack(), true);
    if (rl) snprintf(tip, sizeof(tip), _("Redo: %s (Ctrl+Y)"), _(rl));
    else snprintf(tip, sizeof(tip), "%s", _("Redo (Ctrl+Y)"));
    if (ui_toolbar_icon_button("##pcg_redo", ICON_LC_REDO_2, _("Redo"),!blocked && rl != NULL, tip)) (void)pv_edit_undo(snap, true, NULL);
    ui_test_mark("pcg.redo");
    ImGui::EndGroup();
    s_cnv.group_w[4] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;

    /* skupina 5: Zoom, Grid, Palette */
    pv_group_place(s_cnv.group_w[5], ui_px(360.0f), x_end, prev_max);
    ImGui::BeginGroup();
    const char *zl[PCG_CNV_ZOOM_MAX + 1] = {_("Fit"), "4 px", "8 px", "12 px", "16 px", "24 px", "32 px", "48 px"};
    (void)pv_combo_named("##pcg_cnv_zoom", _("Zoom: %s"), zl, PCG_CNV_ZOOM_MAX + 1, &pv->opts.cnv_zoom);
    ui_test_mark("pcg.cnv_zoom");
    ImGui::SameLine(0.0f, gap);
    bool grid = pv->opts.cnv_grid != 0;
    if (ui_checkbox(_L("Grid##pcg_cnv_grid"), &grid)) pv->opts.cnv_grid = grid ? 1 : 0;
    ui_tooltip(_("Lines between dots (from 6 px per dot)"));
    ImGui::SameLine(0.0f, gap);
    const char *pl[2] = {_("Machine"), _("Identity")};
    (void)pv_combo_named("##pcg_palette", _("Palette: %s"), pl, 2, &pv->opts.palette_mode);
    ImGui::EndGroup();
    s_cnv.group_w[5] = ImGui::GetItemRectSize().x;
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
}

/**
 * @brief Myš na plátně: začátek, průběh a konec tahu nebo tvaru, výplň a kapátko.
 * @param snap    Snímek, který okno ukazuje.
 * @param cv      Plátno tohoto snímku.
 * @param mx      Sloupec bodu pod myší (smí být mimo plochu).
 * @param my      Řádek bodu pod myší (smí být mimo plochu).
 * @param hovered Myš je nad plochou plátna.
 */
static void pv_canvas_mouse(const st_PCG_SNAPSHOT *snap, const st_PCG_EDIT_CANVAS *cv, int mx, int my, bool hovered)
{
    st_PCG_VIEW_UI *pv = pv_ui();
    const ImGuiIO &io = ImGui::GetIO();

    if (s_cnv.drag == PV_DRAG_WAIT) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) s_cnv.drag = PV_DRAG_NONE;
        return;
    }
    if (s_cnv.drag == PV_DRAG_STROKE) {
        if (ImGui::IsMouseDown(s_cnv.button)) {
            if (mx != s_cnv.lx || my != s_cnv.ly) {
                pv_stroke_line(&s_cnv.drag_cv, s_cnv.lx, s_cnv.ly, mx, my, s_cnv.index);
                s_cnv.lx = mx;
                s_cnv.ly = my;
            }
        } else {
            pv_stroke_end();
            s_cnv.drag = PV_DRAG_NONE;
        }
        return;
    }
    if (s_cnv.drag == PV_DRAG_SHAPE) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            /* Esc náhled zruší (okno se nezavře); nové tažení až po puštění tlačítka */
            s_cnv.drag = PV_DRAG_WAIT;
            return;
        }
        if (ImGui::IsMouseDown(s_cnv.button)) {
            s_cnv.lx = mx;
            s_cnv.ly = my;
            return;
        }
        memcpy(s_before, snap->plane, sizeof(s_before));
        memcpy(s_work, snap->plane, sizeof(s_work));
        st_PCG_EDIT_SET ch;
        mz1500_pcg_edit_set_clear(&ch);
        if (s_cnv.tool == PCG_CNV_TOOL_RECT) {
            mz1500_pcg_edit_rect(s_work, &s_cnv.drag_cv, s_cnv.ax, s_cnv.ay, s_cnv.lx, s_cnv.ly, s_cnv.index, io.KeyShift, &ch);
            (void)pv_edit_commit(s_before, s_work, &ch, N_("Draw rectangle"));
        } else {
            mz1500_pcg_edit_line(s_work, &s_cnv.drag_cv, s_cnv.ax, s_cnv.ay, s_cnv.lx, s_cnv.ly, s_cnv.index, &ch);
            (void)pv_edit_commit(s_before, s_work, &ch, N_("Draw line"));
        }
        s_cnv.drag = PV_DRAG_NONE;
        return;
    }

    /* začátek: stisk levého nebo pravého tlačítka nad bodem plátna (ne v prázdném místě) */
    if (!hovered || pv_edit_blocked(snap)) return;
    const int button = ImGui::IsMouseClicked(ImGuiMouseButton_Left) ? 0 : ImGui::IsMouseClicked(ImGuiMouseButton_Right) ? 1 : -1;
    if (button < 0) return;
    const uint8_t here = mz1500_pcg_edit_get(snap->plane, cv, mx, my);
    if (here == PCG_EDIT_NONE) return;
    const int tool = io.KeyCtrl ? (int)PCG_CNV_TOOL_PICK : pv->opts.cnv_tool;
    const unsigned index = (tool == PCG_CNV_TOOL_ERASER) ? 0u : (unsigned)(button == 0 ? pv->opts.cnv_color_a : pv->opts.cnv_color_b);

    switch (tool) {
        case PCG_CNV_TOOL_PICK:
            if (button == 0) pv->opts.cnv_color_a = here;
            else pv->opts.cnv_color_b = here;
            break;
        case PCG_CNV_TOOL_FILL: {
            memcpy(s_before, snap->plane, sizeof(s_before));
            memcpy(s_work, snap->plane, sizeof(s_work));
            st_PCG_EDIT_SET ch;
            mz1500_pcg_edit_set_clear(&ch);
            (void)mz1500_pcg_edit_fill(s_work, cv, mx, my, index, &ch);
            (void)pv_edit_commit(s_before, s_work, &ch, N_("Fill"));
            break;
        }
        case PCG_CNV_TOOL_PENCIL:
        case PCG_CNV_TOOL_ERASER:
            pv_stroke_begin(snap, tool == PCG_CNV_TOOL_ERASER ? N_("Erase") : N_("Draw"));
            s_cnv.drag_cv = *cv;
            pv_stroke_line(cv, mx, my, mx, my, index);
            s_cnv.lx = mx;
            s_cnv.ly = my;
            s_cnv.button = button;
            s_cnv.index = index;
            s_cnv.drag = PV_DRAG_STROKE;
            break;
        default: /* obdélník, čára */
            s_cnv.drag_cv = *cv;
            s_cnv.ax = s_cnv.lx = mx;
            s_cnv.ay = s_cnv.ly = my;
            s_cnv.button = button;
            s_cnv.tool = tool;
            s_cnv.index = index;
            s_cnv.drag = PV_DRAG_SHAPE;
            break;
    }
}

/**
 * @brief Nakreslí plátno: body, náhled tvaru, mřížku, hranice a kódy znaků, obrys bodu pod myší.
 * @param dl     Seznam kreslení.
 * @param snap   Snímek (barvy).
 * @param planes Roviny, ze kterých se kreslí (během tahu pracovní kopie).
 * @param cv     Plátno.
 * @param o      Levý horní roh plochy.
 * @param px     px na bod.
 */
static void pv_canvas_draw(ImDrawList *dl, const st_PCG_SNAPSHOT *snap, const uint8_t planes[3][MZ1500_PCG_PLANE_SIZE],
                           const st_PCG_EDIT_CANVAS *cv, ImVec2 o, int px)
{
    const st_PCG_VIEW_UI *pv = pv_ui();
    uint8_t cc[8][4];
    mz1500_pcg_view_colors(snap->palette, snap->color_rgb, PCG_VIEW_COLOR, (en_PCG_VIEW_PALETTE)pv->opts.palette_mode, cc);
    const float fp = (float)px;
    const float cell = fp * 8.0f;
    const int W = (int)cv->w * 8, H = (int)cv->h * 8;

    /* body; index 0 je průhledný (černá karta), prázdné místo archu barvou karty */
    for (unsigned cy = 0; cy < cv->h; cy++) {
        for (unsigned cx = 0; cx < cv->w; cx++) {
            const ImVec2 a(o.x + (float)cx * cell, o.y + (float)cy * cell);
            const int code = cv->code[cy][cx];
            if (code < 0) {
                dl->AddRectFilled(a, ImVec2(a.x + cell, a.y + cell), ui_col(UI_COL_CARD));
                continue;
            }
            for (unsigned y = 0; y < 8; y++) {
                for (unsigned x = 0; x < 8; x++) {
                    const uint8_t idx = mz1500_pcg_view_pixel_index(planes, (unsigned)code, x, y);
                    if (idx == 0) continue;
                    const ImVec2 d(a.x + (float)x * fp, a.y + (float)y * fp);
                    dl->AddRectFilled(d, ImVec2(d.x + fp, d.y + fp), IM_COL32(cc[idx][0], cc[idx][1], cc[idx][2], 0xFF));
                }
            }
        }
    }

    /* náhled obdélníku nebo čáry: body cílové barvy s alfou 60 % (roviny se nemění) */
    if (s_cnv.drag == PV_DRAG_SHAPE) {
        memset(s_preview, 0, sizeof(s_preview));
        if (s_cnv.tool == PCG_CNV_TOOL_RECT)
            mz1500_pcg_edit_rect(s_preview, &s_cnv.drag_cv, s_cnv.ax, s_cnv.ay, s_cnv.lx, s_cnv.ly, 7, ImGui::GetIO().KeyShift, NULL);
        else
            mz1500_pcg_edit_line(s_preview, &s_cnv.drag_cv, s_cnv.ax, s_cnv.ay, s_cnv.lx, s_cnv.ly, 7, NULL);
        const unsigned idx = s_cnv.index & 7u;
        /* index 0 (průhledný) náhled ukazuje šedou plochy karty */
        const ImU32 col = idx ? IM_COL32(cc[idx][0], cc[idx][1], cc[idx][2], PCG_CNV_PREVIEW_ALPHA)
                              : ((ui_col(UI_COL_RAISED) & ~IM_COL32_A_MASK) | ((ImU32)PCG_CNV_PREVIEW_ALPHA << IM_COL32_A_SHIFT));
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                if (mz1500_pcg_edit_get(s_preview, &s_cnv.drag_cv, x, y) != 7) continue;
                const ImVec2 d(o.x + (float)x * fp, o.y + (float)y * fp);
                dl->AddRectFilled(d, ImVec2(d.x + fp, d.y + fp), col);
            }
        }
    }

    const ImVec2 e(o.x + (float)W * fp, o.y + (float)H * fp);
    /* mřížka bodů od 6 px na bod */
    if (pv->opts.cnv_grid && px >= PCG_CNV_GRID_MIN_PX) {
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
    if (cell >= ui_px(PCG_PREVIEW_LABEL_MIN_PX)) {
        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
        for (unsigned cy = 0; cy < cv->h; cy++) {
            for (unsigned cx = 0; cx < cv->w; cx++) {
                if (cv->code[cy][cx] < 0) continue;
                char t[8];
                snprintf(t, sizeof(t), "0x%03X", (unsigned)cv->code[cy][cx]);
                dl->AddText(ImVec2(o.x + (float)cx * cell + ui_px(3.0f), o.y + (float)cy * cell + ui_px(2.0f)), ui_col(UI_COL_TEXT_SECONDARY), t);
            }
        }
        ImGui::PopFont();
    }

    /* obrys bodu pod myší */
    if (s_cnv.hover_x >= 0 && mz1500_pcg_edit_get(planes, cv, s_cnv.hover_x, s_cnv.hover_y) != PCG_EDIT_NONE) {
        const ImVec2 d(o.x + (float)s_cnv.hover_x * fp, o.y + (float)s_cnv.hover_y * fp);
        dl->AddRect(d, ImVec2(d.x + fp, d.y + fp), ui_col(UI_COL_ACCENT), 0.0f, 2.0f);
    }
}

/**
 * @brief Zpráva místo plátna (výběr větší než 8 x 8, výběr bez znaků).
 * @param text Přeložený text.
 */
static void pv_canvas_message(const char *text)
{
    const float pad = ui_px(PCG_SHEET_PAD);
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + pad, ImGui::GetCursorPosY() + pad));
    ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
}

int pv_canvas_left(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l)
{
    st_PCG_VIEW_UI *pv = pv_ui();
    const int notice = pv_notice(snap, true);
    /* plátno se objevilo (přepnutí pohledu nebo záložky) v okně s fokusem: plocha plátna převezme
     * fokus klávesnice; jinak by ho mohla držet záložka nebo přepínač pohledu a šipky by přepínaly je */
    if (s_cnv.frame != ImGui::GetFrameCount() - 1 && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) s_cnv.focus_req = true;
    s_cnv.frame = ImGui::GetFrameCount();
    s_cnv.has_cv = false;
    s_cnv.hover_x = s_cnv.hover_y = -1;
    if (!snap->valid) return notice;

    unsigned c0, r0, c1, r1;
    pv_sel_rect(&c0, &r0, &c1, &r1);
    const unsigned w = c1 - c0 + 1, h = r1 - r0 + 1;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0x00, 0x00, 0x00, 0xFF));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    const bool visible = ImGui::BeginChild("##pcg_canvas", ImVec2(floorf(avail.x), floorf(avail.y)), ImGuiChildFlags_Borders,
                                           ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PopStyleColor(2);
    if (visible) {
        if (w > PCG_EDIT_CANVAS_MAX || h > PCG_EDIT_CANVAS_MAX) {
            pv_canvas_message(_("Select at most 8 x 8 characters to edit them."));
        } else if (!mz1500_pcg_edit_canvas_from_sheet(&s_cnv.cv, l, c0, r0, w, h) || mz1500_pcg_edit_canvas_chars(&s_cnv.cv) == 0) {
            pv_canvas_message(_("The selection has no characters."));
        } else {
            s_cnv.has_cv = true;
            const st_PCG_EDIT_CANVAS *cv = &s_cnv.cv;
            const int W = (int)cv->w * 8, H = (int)cv->h * 8;
            const float pad = ui_px(PCG_SHEET_PAD);
            const ImVec2 inner = ImGui::GetContentRegionAvail();
            int px;
            if (pv->opts.cnv_zoom == 0) {
                /* Fit: největší celý počet px na bod, při kterém se plátno vejde */
                const float fx = (inner.x - 2.0f * pad) / (float)W, fy = (inner.y - 2.0f * pad) / (float)H;
                px = (int)floorf(fx < fy ? fx : fy);
                if (px > PCG_CNV_FIT_MAX) px = PCG_CNV_FIT_MAX;
            } else {
                px = (int)floorf(ui_px(k_cnv_px[pv->opts.cnv_zoom]));
            }
            if (px < 1) px = 1;
            s_cnv.px = px;

            const ImVec2 base = ImGui::GetCursorScreenPos();
            const ImVec2 o(floorf(base.x + pad), floorf(base.y + pad));
            ImGui::SetCursorScreenPos(o);
            ImGui::InvisibleButton("##pcg_canvas_hit", ImVec2((float)(W * px), (float)(H * px)),
                                   ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
            ui_test_mark("pcg.canvas");
            const ImGuiID hit_id = ImGui::GetItemID();
            if (s_cnv.focus_req) {
                ImGui::SetFocusID(hit_id, ImGui::GetCurrentWindow());
                s_cnv.focus_req = false;
            }
            if (ImGui::GetFocusID() == hit_id) {
                /* šipky si plocha při fokusu přivlastní (jako arch), navigace ImGui jimi fokus nepřesouvá */
                static const ImGuiKey k_own[4] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
                for (ImGuiKey k : k_own) ImGui::SetKeyOwner(k, hit_id);
            }
            const bool hovered = ImGui::IsItemHovered();
            const ImVec2 m = ImGui::GetIO().MousePos;
            const int mx = (int)floorf((m.x - o.x) / (float)px), my = (int)floorf((m.y - o.y) / (float)px);
            if (hovered && mx >= 0 && my >= 0 && mx < W && my < H) {
                s_cnv.hover_x = mx;
                s_cnv.hover_y = my;
            }
            pv_canvas_mouse(snap, cv, mx, my, hovered);

            /* Ctrl + kolečko nad plátnem: volba zvětšení o 1 (kolečko si plátno přivlastní) */
            ImGuiIO &io = ImGui::GetIO();
            if (hovered && io.KeyCtrl) {
                ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, hit_id);
                if (io.MouseWheel > 0.0f && pv->opts.cnv_zoom < PCG_CNV_ZOOM_MAX) pv->opts.cnv_zoom++;
                if (io.MouseWheel < 0.0f && pv->opts.cnv_zoom > 0) pv->opts.cnv_zoom--;
            }

            pv_canvas_draw(ImGui::GetWindowDrawList(), snap, s_ed.stroke ? (const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])s_work : snap->plane, cv, o,
                           px);
            ImGui::SetCursorScreenPos(ImVec2(o.x + (float)(W * px), o.y + (float)(H * px)));
            ImGui::Dummy(ImVec2(pad, pad));
        }
    }
    ImGui::EndChild();

    /* zmrazení: jantarový rámeček kolem plátna jako u archu */
    if (pv->frozen) {
        const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_AMBER), 0.0f, 2.0f);
    }
    return notice;
}

/**
 * @brief Karta COLORS: osm políček indexů 0 až 7, levý klik barva A, pravý barva B.
 * @param snap Platný snímek (paleta a tabulka barev).
 */
static void pv_card_colors(const st_PCG_SNAPSHOT *snap)
{
    st_PCG_VIEW_UI *pv = pv_ui();
    char info[32];
    snprintf(info, sizeof(info), "A %d  B %d", pv->opts.cnv_color_a, pv->opts.cnv_color_b);
    if (pv_card_begin("##pcg_card_colors", _("Colors"), info)) {
        const bool machine = pv->opts.palette_mode == PCG_VIEW_PAL_MACHINE;
        const float avail = ImGui::GetContentRegionAvail().x;
        const float gap = ui_px(UI_ROW_GAP);
        float side = floorf((avail - 7.0f * gap) / 8.0f);
        if (side > ui_px(PCG_SWATCH_MAX)) side = floorf(ui_px(PCG_SWATCH_MAX));
        if (side < 4.0f) side = 4.0f;
        const float step = floorf((avail - side) / 7.0f);
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
        const float fh = ImGui::GetFontSize();
        for (int i = 0; i < 8; i++) {
            const unsigned color = machine ? (unsigned)(snap->palette[i] & 7) : (unsigned)i;
            const uint32_t rgb = snap->color_rgb[mz1500_pcg_view_color_to_igrb(color)];
            const ImVec2 a(p0.x + (float)i * step, p0.y);
            const ImVec2 b(a.x + side, a.y + side);
            if (i == 0) {
                /* index 0 je průhledný: šachovnice */
                const float hs = floorf(side * 0.5f);
                dl->AddRectFilled(a, b, ui_col(UI_COL_RAISED));
                dl->AddRectFilled(a, ImVec2(a.x + hs, a.y + hs), ui_col(UI_COL_SELECTED));
                dl->AddRectFilled(ImVec2(a.x + hs, a.y + hs), b, ui_col(UI_COL_SELECTED));
            } else {
                dl->AddRectFilled(a, b, IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, 0xFF));
            }
            const bool is_a = pv->opts.cnv_color_a == i, is_b = pv->opts.cnv_color_b == i;
            dl->AddRect(a, b, ui_col(is_a ? UI_COL_ACCENT : UI_COL_BORDER_CONTROL), 0.0f, is_a ? ui_px(2.0f) : 1.0f);
            char t[8];
            snprintf(t, sizeof(t), "%d%s%s", i, is_a ? " A" : "", is_b ? " B" : "");
            const float tw = ImGui::CalcTextSize(t).x;
            dl->AddText(ImVec2(floorf(a.x + (side - tw) * 0.5f), b.y + ui_px(4.0f)), ui_col(is_a || is_b ? UI_COL_TEXT : UI_COL_TEXT_SECONDARY), t);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(i);
            ImGui::InvisibleButton("##pcg_color", ImVec2(side, side + ui_px(4.0f) + fh), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
            ImGui::PopID();
            /* značka testu musí být řetězcový literál (porovnává se ukazatel) */
            static const char *const k_marks[8] = {"pcg.color0", "pcg.color1", "pcg.color2", "pcg.color3",
                                                   "pcg.color4", "pcg.color5", "pcg.color6", "pcg.color7"};
            ui_test_mark(k_marks[i]);
            if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) pv->opts.cnv_color_a = i;
            if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) pv->opts.cnv_color_b = i;
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                char tip[160];
                snprintf(tip, sizeof(tip), _("Index %d -> color %u"), i, color);
                ImGui::PopFont();
                ui_tooltip_show(tip);
                ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
            }
        }
        ImGui::PopFont();
        ImGui::SetCursorScreenPos(p0);
        ImGui::Dummy(ImVec2(avail, side + ui_px(4.0f) + fh));
    }
    pv_card_end();
}

void pv_canvas_right(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4])
{
    pv_card_colors(snap);
    pv_card_mini_sheet(snap, l, colors);
    pv_card_character(snap, l);
}

void pv_canvas_status_mid(const st_PCG_SNAPSHOT *snap, char *buf, size_t size)
{
    if (size == 0) return;
    buf[0] = 0;
    if (!snap->valid || !s_cnv.has_cv || s_cnv.hover_x < 0) return;
    const int code = s_cnv.cv.code[s_cnv.hover_y / 8][s_cnv.hover_x / 8];
    if (code < 0) return;
    const uint8_t idx = mz1500_pcg_edit_get(s_ed.stroke ? (const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])s_work : snap->plane, &s_cnv.cv,
                                            s_cnv.hover_x, s_cnv.hover_y);
    snprintf(buf, size, _("x %d  y %d  0x%03X  index %u"), s_cnv.hover_x, s_cnv.hover_y, (unsigned)code, (unsigned)idx);
}

/**
 * @brief Klávesy pohledu Canvas: šipky (se Shift rozšíření výběru), nástroje, X, číslice barev.
 *
 * Šipky bez Ctrl posunou kurzor výběru archu (se Shift kotva zůstane) jako v archu; při zakázané
 * editaci platí jen ony. B, E, G, U, L, I vyberou nástroj, X prohodí barvy A a B, číslice 0 až 7
 * (i na numerické klávesnici) nastaví barvu A, se Shift barvu B. Každá vyřízená klávesa se
 * zamkne do konce snímku (ui_window_key_consume()), u šipek všechny čtyři a u číslice obě její
 * klávesy (horní řada i numerická), takže ji globální zkratky ani navigace ImGui už nevidí.
 *
 * @param l       Sestavené rozvržení archu.
 * @param blocked Editace je zakázaná.
 */
static void pv_canvas_keys(const st_PCG_VIEW_ARRANGE *l, bool blocked)
{
    st_PCG_VIEW_UI *pv = pv_ui();
    const ImGuiIO &io = ImGui::GetIO();
    if (io.KeyCtrl) return; /* Ctrl + šipky posouvají obsah plátna, Ctrl + písmena jsou jiné zkratky */

    int dc = 0, dr = 0;
    static const ImGuiKey k_arrows[4] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
    bool arrow = false;
    for (int i = 0; i < 4; i++) {
        if (!ImGui::IsKeyPressed(k_arrows[i], true)) continue;
        if (i < 2) dc = (i == 0) ? -1 : 1;
        else dr = (i == 2) ? -1 : 1;
        arrow = true;
    }
    if (arrow && l->width > 0) {
        for (ImGuiKey k : k_arrows) ui_window_key_consume(k);
        const int rows = (int)mz1500_pcg_view_layout_rows(l);
        int c = (int)pv->cur_c + dc, r = (int)pv->cur_r + dr;
        if (c < 0) c = 0;
        if (c > (int)l->width - 1) c = (int)l->width - 1;
        if (r < 0) r = 0;
        if (r > rows - 1) r = rows - 1;
        pv->cur_c = (unsigned)c;
        pv->cur_r = (unsigned)r;
        if (!io.KeyShift) {
            pv->anc_c = pv->cur_c;
            pv->anc_r = pv->cur_r;
        }
        pv->scroll_req = true;
    }
    if (blocked) return;

    static const ImGuiKey k_tool_keys[6] = {ImGuiKey_B, ImGuiKey_E, ImGuiKey_G, ImGuiKey_U, ImGuiKey_L, ImGuiKey_I};
    if (!io.KeyShift) {
        for (int i = 0; i < 6; i++) {
            if (ImGui::IsKeyPressed(k_tool_keys[i], false)) {
                pv->opts.cnv_tool = i;
                ui_window_key_consume(k_tool_keys[i]);
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_X, false)) {
            const int t = pv->opts.cnv_color_a;
            pv->opts.cnv_color_a = pv->opts.cnv_color_b;
            pv->opts.cnv_color_b = t;
            ui_window_key_consume(ImGuiKey_X);
        }
    }
    for (int i = 0; i < 8; i++) {
        const ImGuiKey kd = (ImGuiKey)(ImGuiKey_0 + i), kp = (ImGuiKey)(ImGuiKey_Keypad0 + i);
        if (ImGui::IsKeyPressed(kd, false) || ImGui::IsKeyPressed(kp, false)) {
            if (io.KeyShift) pv->opts.cnv_color_b = i;
            else pv->opts.cnv_color_a = i;
            ui_window_key_consume(kd);
            ui_window_key_consume(kp);
        }
    }
}

/* ================================================================
 * Write to machine (režim Project)
 * ================================================================ */

void pv_edit_write_request(void)
{
    if (pv_project_mode()) s_ed.write_req = true;
}

bool pv_edit_write_dialog_open(void)
{
    return s_ed.write_open || s_ed.write_req;
}

/**
 * @brief Znaky, jejichž 24 bajtů se v rovinách @p a a @p b liší.
 * @param a Roviny.
 * @param b Roviny.
 * @param[out] out Množina odlišných znaků (přepíše se).
 * @return Počet odlišných znaků.
 */
static unsigned pv_edit_diff(const uint8_t a[3][MZ1500_PCG_PLANE_SIZE], const uint8_t b[3][MZ1500_PCG_PLANE_SIZE], st_PCG_EDIT_SET *out)
{
    mz1500_pcg_edit_set_clear(out);
    uint8_t ca[PCG_EDIT_CHAR_BYTES], cb[PCG_EDIT_CHAR_BYTES];
    for (unsigned c = 0; c < MZ1500_PCG_CHARS; c++) {
        mz1500_pcg_edit_char_get(a, c, ca);
        mz1500_pcg_edit_char_get(b, c, cb);
        if (memcmp(ca, cb, sizeof(ca)) != 0) mz1500_pcg_edit_set_add(out, c);
    }
    return mz1500_pcg_edit_set_count(out);
}

en_PV_EDIT_RES pv_edit_write_machine(const st_PCG_SNAPSHOT *live, const st_PCG_SNAPSHOT *project, bool with_pal, unsigned *written,
                                     bool *pal_written)
{
    if (written) *written = 0;
    if (pal_written) *pal_written = false;
    /* stav stroje před zápisem (snímek lepidla se zápisem může změnit) */
    memcpy(s_before, live->plane, sizeof(s_before));
    uint8_t pal_before[8];
    memcpy(pal_before, live->palette, sizeof(pal_before));
    st_PCG_EDIT_SET ch;
    const unsigned n = pv_edit_diff(s_before, project->plane, &ch);
    if (!pcg_window_write_chars(project->plane, &ch)) {
        pv_edit_write_failed();
        return PV_EDIT_WRITE_FAILED;
    }
    if (written) *written = n;
    const bool pal_ok = with_pal ? pcg_window_write_palette(project->palette) : false;
    if (pal_written) *pal_written = pal_ok;
    pv_edit_init_once();
    (void)mz1500_pcg_undo_push(&s_ed.undo_live, N_("Write to machine"), s_before, project->plane, &ch, pal_ok ? pal_before : NULL,
                               pal_ok ? project->palette : NULL);
    if (with_pal && !pal_ok) {
        pv_edit_write_failed();
        return PV_EDIT_PAL_FAILED;
    }
    char m[128];
    snprintf(m, sizeof(m), ngettext("Wrote %u character to the machine.", "Wrote %u characters to the machine.", n), n);
    pv_status_message(m, UI_STATUS_OK);
    return PV_EDIT_OK;
}

void pv_edit_dialogs(const st_PCG_SNAPSHOT *live, const st_PCG_SNAPSHOT *snap)
{
    char name[128];
    snprintf(name, sizeof(name), "%s###pcg_write_dlg", _("Write to Machine"));
    if (s_ed.write_req) {
        s_ed.write_req = false;
        s_ed.write_pal = false;
        if (pv_project_mode() && live->valid) ImGui::OpenPopup(name);
    }
    s_ed.write_open = false;
    ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar();
#ifdef MZTEST_HEADLESS
        pv_test()->write_open = false;
#endif
        return;
    }
    s_ed.write_open = true;
    ui_layout_push();
    bool close = false;

    st_PCG_EDIT_SET ch;
    const unsigned n = (live->valid && pv_project_mode()) ? pv_edit_diff(live->plane, snap->plane, &ch) : 0u;
    char text[160];
    snprintf(text, sizeof(text),
             ngettext("%u character of the project differs from the machine.", "%u characters of the project differ from the machine.", n), n);
    ImGui::TextUnformatted(text);
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP)));
    (void)ui_checkbox(_L("Also write the palette (port 0xF1)##pcg_write_pal"), &s_ed.write_pal);
    ui_test_mark("pcg.write_palette");

    const char *cancel_lbl = _L("Cancel##pcg_write_cancel");
    const char *write_lbl = _L("Write##pcg_write_ok");
    const char *buttons[2] = {cancel_lbl, write_lbl};
    ui_dialog_footer_begin(NULL, buttons, 2);
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT)) close = true;
    const bool write = ui_dialog_footer_button(write_lbl, UI_BUTTON_PRIMARY);
    ui_test_mark("pcg.write_ok");
    ui_dialog_footer_end();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true;

    if (write && !close) {
        close = true;
        if (live->valid && pv_project_mode()) (void)pv_edit_write_machine(live, snap, s_ed.write_pal, NULL, NULL);
    }
    ui_layout_pop();
    if (close) {
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
        s_ed.write_open = false;
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
#ifdef MZTEST_HEADLESS
    pv_test()->write_open = s_ed.write_open;
#endif
}

#ifdef MZTEST_HEADLESS
/** @brief Snímek, který okno ukazovalo v posledním kreslení (pcg_view_ui_test_char()). */
static const st_PCG_SNAPSHOT *s_test_snap = NULL;

/**
 * @brief [test] Zapamatuje si snímek posledního kreslení a vyplní stav editoru do háčků testu.
 * @param snap Snímek, který okno ukazuje.
 */
void pv_edit_test_state(const st_PCG_SNAPSHOT *snap)
{
    s_test_snap = snap;
    st_PCG_VIEW_UI_TEST *t = pv_test();
    t->undo_count = pv_edit_undo_count(false);
    t->redo_count = pv_edit_undo_count(true);
    t->edit_blocked = pv_edit_blocked(snap);
    const st_PCG_VIEW_OPTS *o = &pv_ui()->opts;
    const bool canvas = o->tab == PCG_VIEW_TAB_CHARACTERS && o->chars_view == PCG_VIEW_CHARS_CANVAS && s_cnv.has_cv;
    t->chars_view = o->chars_view;
    t->cnv_w = canvas ? (int)s_cnv.cv.w : 0;
    t->cnv_h = canvas ? (int)s_cnv.cv.h : 0;
    t->cnv_px = canvas ? s_cnv.px : 0;
    t->cnv_tool = o->cnv_tool;
    t->color_a = o->cnv_color_a;
    t->color_b = o->cnv_color_b;
    t->cnv_hover_x = canvas ? s_cnv.hover_x : -1;
    t->cnv_hover_y = canvas ? s_cnv.hover_y : -1;
}

const st_PCG_SNAPSHOT *pv_edit_test_snap(void)
{
    return s_test_snap;
}

extern "C" bool pcg_view_ui_test_char(unsigned code, uint8_t out[24])
{
    if (!s_test_snap || code >= MZ1500_PCG_CHARS) return false;
    mz1500_pcg_edit_char_get(s_test_snap->plane, code, out);
    return true;
}
#endif

#endif /* (MZARCH == 1500) || defined(MZTEST_HEADLESS) */
