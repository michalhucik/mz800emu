/**
 * @file   cg_view_ui.cpp
 * @brief  Tělo okna Character Generator: rám, lišta, pruh upozornění, stavový řádek a příznaky znaků (viz cg_view_ui.h).
 *
 * Okno nástroje `###cg_editor`: nahoře lišta (zdroj znaků, Freeze), pod ní pruh upozornění,
 * vlevo podle pohledu arch znaků (Sheet), plátno (Canvas, cg_view_edit.cpp) nebo mapa textu
 * obrazovky (Screen, cg_view_screen.cpp), vpravo sloupec karet, dole stavový řádek. Tělo kreslí jen ze snímku
 * (@ref st_CG_SNAPSHOT) a stav stroje samo nečte; úpravy znaků (cg_view_edit.cpp) a operace
 * nabídky CG-ROM (cg_view_rom.cpp) zapisuje do stroje jen přes lepidlo (cg_window_write()).
 * Pruh upozornění 5 (MZ-800 z CG-ROM nekreslí) má na stroji s CG-RAM akci Copy to CG-RAM
 * (potvrzení jako CG-ROM > Copy to CG-RAM > Everything).
 *
 * Příznaky znaků (Blank, Differs from reference, Changed) počítá čistý modul cg_glyph.c nad
 * zobrazeným zdrojem: referencí je předloha karty COMPARE (cv_ref(): současná CG-ROM, CG-ROM
 * nainstalované ROM nebo vestavěná varianta; jen u zdroje s protějšky v CG-ROM), předchozí
 * kopie dat drží tělo. Změna předlohy příznaky přepočítá i při zmrazení. Při změně zdroje, posunu, pořadí bitů nebo regionu
 * se předchozí kopie i značky zahodí.
 *
 * Celý obsah souboru je pod `#if defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS)`.
 *
 * @par Vlákna
 * Jen UI vlákno.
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
#include "ui-imgui/debugger/cg/cg_view_internal.h"
#include "ui-imgui/debugger/cg/cg_view_ui.h"
#include "ui-imgui/debugger/cg/cg_window.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/* ================================================================
 * Stav těla
 * ================================================================ */

/** @brief Stav těla (struktura v cg_view_internal.h; ostatní soubory těla přes cv_ui()). */
static st_CG_VIEW_UI s_cv;

#ifdef MZTEST_HEADLESS
/** @brief [test] Kopie stavu z posledního kreslení. */
static st_CG_VIEW_UI_TEST s_test;

st_CG_VIEW_UI_TEST *cv_test(void)
{
    return &s_test;
}
#endif

st_CG_VIEW_UI *cv_ui(void)
{
    return &s_cv;
}

/**
 * @brief Výchozí volby okna.
 * @param o Volby.
 * @note Výchozí zdroj je CG-RAM; na stroji bez CG-RAM ho cv_opts_sanitize() nahradí CG-ROM.
 */
static void cv_opts_default(st_CG_VIEW_OPTS *o)
{
    o->source = CG_SOURCE_CGRAM;
    o->sheet_width = CG_VIEW_DEFAULT_WIDTH;
    o->sets_place = CG_SETS_STACKED;
    o->zoom = CG_VIEW_ZOOM_FIT_WIDTH;
    o->grid = 1;
    o->ink = 7;
    o->paper = 0;
    o->hl_differs = 0;
    o->hl_changed = 1;
    o->ascii_jp = 0;
    o->raw_kind = 0; /* REGION_KIND_LOGICAL */
    o->raw_sub_id = 0;
    o->raw_offset = 0;
    o->raw_bit7 = 0;
    o->view = CG_VIEW_SHEET;
    o->cnv_zoom = 0;
    o->cnv_grid = 1;
    o->cnv_tool = CG_TOOL_PENCIL;
    o->file_bit7 = 0;
    o->scr_zoom = CG_VIEW_ZOOM_FIT;
    o->scr_grid = 1;
    o->scr_hl_sel = 1;
    o->hl_used = 0;
}

/**
 * @brief Okno se od minulého snímku UI nekreslilo (zavřel ho kdokoli)?
 * @return true = tělo se už kreslilo a poslední kreslení není z tohoto ani z minulého snímku ImGui;
 *         bez kontextu ImGui (volání MCP bez okna) false.
 */
static bool cv_closed_since_last_draw(void)
{
    if (!s_cv.drawn_before || ImGui::GetCurrentContext() == NULL) return false;
    const int frame = ImGui::GetFrameCount();
    return s_cv.drawn_before && s_cv.last_frame != frame - 1 && s_cv.last_frame != frame;
}

/** @brief Inicializace stavu při prvním použití (statická struktura je nulová). */
static void cv_init_once(void)
{
    static bool done = false;
    if (done) return;
    done = true;
    cv_opts_default(&s_cv.opts);
    s_cv.exp_scale = 2;
}

/**
 * @brief Výchozí zdroj stroje: CG-RAM, kde je, jinak CG-ROM.
 * @param snap Snímek.
 * @return en_CG_SOURCE.
 */
static int cv_default_source(const st_CG_SNAPSHOT *snap)
{
    return snap->src[CG_SOURCE_CGRAM].present ? CG_SOURCE_CGRAM : CG_SOURCE_CGROM;
}

/**
 * @brief Opraví volby mimo rozsah (ručně upravený INI, zdroj, který stroj nemá).
 * @param o    Volby.
 * @param snap Snímek (zdroje stroje); NULL = zdroj se neověřuje.
 */
static void cv_opts_sanitize(st_CG_VIEW_OPTS *o, const st_CG_SNAPSHOT *snap)
{
    if (o->source < 0 || o->source >= CG_SOURCE_COUNT) o->source = snap ? cv_default_source(snap) : CG_SOURCE_CGROM;
    if (snap && !snap->src[o->source].present) o->source = cv_default_source(snap);
    if (o->sheet_width < (int)CG_SHEET_WIDTH_MIN || o->sheet_width > (int)CG_SHEET_WIDTH_MAX) o->sheet_width = CG_VIEW_DEFAULT_WIDTH;
    if (o->sets_place != CG_SETS_STACKED && o->sets_place != CG_SETS_SIDE) o->sets_place = CG_SETS_STACKED;
    if ((o->zoom < CG_VIEW_ZOOM_FIT || o->zoom > CG_VIEW_ZOOM_MAX) && o->zoom != CG_VIEW_ZOOM_FIT_WIDTH) o->zoom = CG_VIEW_ZOOM_FIT_WIDTH;
    o->grid = o->grid ? 1 : 0;
    if (o->ink < 0 || o->ink > 7) o->ink = 7;
    if (o->paper < 0 || o->paper > 7) o->paper = 0;
    if (o->ink == o->paper) o->paper = (o->ink == 0) ? 7 : 0;
    o->hl_differs = o->hl_differs ? 1 : 0;
    o->hl_changed = o->hl_changed ? 1 : 0;
    o->ascii_jp = o->ascii_jp ? 1 : 0;
    if (o->raw_kind < 0) o->raw_kind = 0;
    if (o->raw_sub_id < 0) o->raw_sub_id = 0;
    if (o->raw_offset < 0) o->raw_offset = 0;
    o->raw_bit7 = o->raw_bit7 ? 1 : 0;
    if (o->view != CG_VIEW_SHEET && o->view != CG_VIEW_CANVAS && o->view != CG_VIEW_SCREEN) o->view = CG_VIEW_SHEET;
    if ((o->scr_zoom < CG_VIEW_ZOOM_FIT || o->scr_zoom > CG_VIEW_ZOOM_MAX) && o->scr_zoom != CG_VIEW_ZOOM_FIT_WIDTH) o->scr_zoom = CG_VIEW_ZOOM_FIT;
    o->scr_grid = o->scr_grid ? 1 : 0;
    o->scr_hl_sel = o->scr_hl_sel ? 1 : 0;
    o->hl_used = o->hl_used ? 1 : 0;
    if (o->cnv_zoom < 0 || o->cnv_zoom > CG_CNV_ZOOM_MAX) o->cnv_zoom = 0;
    o->cnv_grid = o->cnv_grid ? 1 : 0;
    if (o->cnv_tool < 0 || o->cnv_tool >= CG_TOOL_COUNT) o->cnv_tool = CG_TOOL_PENCIL;
}

const st_CG_SOURCE_INFO *cv_source(const st_CG_SNAPSHOT *snap)
{
    int s = s_cv.opts.source;
    if (s < 0 || s >= CG_SOURCE_COUNT) s = CG_SOURCE_CGROM;
    return &snap->src[s];
}

bool cv_ref_source_ok(const st_CG_SNAPSHOT *snap)
{
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    return src->rom_comparable || s_cv.opts.source == CG_SOURCE_CGROM;
}

int cv_ref_effective(const st_CG_SNAPSHOT *snap)
{
    (void)snap;
    /* zdroj CG-ROM proti sobě samému nedává smysl: místo něj původní CG-ROM */
    if (s_cv.opts.source == CG_SOURCE_CGROM && s_cv.cmp_ref == CV_CMP_REF_CGROM) return CV_CMP_REF_INSTALLED;
    return s_cv.cmp_ref;
}

bool cv_ref(const st_CG_SNAPSHOT *snap, st_CV_REF *r)
{
    if (!snap->valid || !cv_ref_source_ok(snap)) return false;
    st_CV_REF tmp;
    if (r == NULL) r = &tmp;
    const int eff = cv_ref_effective(snap);
    if (eff == CV_CMP_REF_CGROM) {
        const st_CG_SOURCE_INFO *rom = &snap->src[CG_SOURCE_CGROM];
        if (!rom->available) return false;
        r->data = rom->data;
        r->bytes = rom->bytes;
        r->order = rom->order;
        r->name = _("CG-ROM");
        return true;
    }
    if (eff == CV_CMP_REF_INSTALLED) {
        if (!snap->cgrom_orig_valid) return false;
        r->data = snap->cgrom_orig;
        r->bytes = CG_SRC_BYTES_MAX;
        r->order = CG_BIT0_LEFT;
        r->name = _("Installed ROM");
        return true;
    }
    const st_CG_ROM_VARIANT *v = NULL;
    const unsigned n = cg_window_rom_variants(&v);
    const int i = eff - CV_CMP_REF_VARIANT;
    if (v == NULL || i < 0 || (unsigned)i >= n) return false;
    r->data = v[i].data;
    r->bytes = 4096u;
    r->order = CG_BIT0_LEFT;
    r->name = _(v[i].name);
    return true;
}

/**
 * @brief Vrátí neplatnou předlohu srovnání na @ref CV_CMP_REF_CGROM (zdroj bez protějšků, varianta mimo seznam).
 * @param snap Snímek.
 */
static void cv_ref_sanitize(const st_CG_SNAPSHOT *snap)
{
    const int n = CV_CMP_REF_VARIANT + (int)cg_window_rom_variants(NULL);
    if (s_cv.cmp_ref < 0 || s_cv.cmp_ref >= n || !cv_ref_source_ok(snap)) s_cv.cmp_ref = CV_CMP_REF_CGROM;
}

bool cv_layout(const st_CG_SNAPSHOT *snap, st_CG_FONT *f, st_CG_SHEET *s)
{
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    if (!snap->valid || !src->available) return false;
    const unsigned chars = src->bytes / CG_CHAR_BYTES;
    const unsigned sets = (src->sets == 2u && chars >= 2u) ? 2u : 1u;
    if (chars < 1u || chars > CG_CHARS_MAX) return false;
    f->data = src->data;
    f->chars = chars;
    f->order = src->order;
    s->sets = sets;
    s->per_set = chars / sets;
    s->width = (unsigned)s_cv.opts.sheet_width;
    s->place = (sets == 2u) ? (en_CG_SETS_PLACE)s_cv.opts.sets_place : CG_SETS_STACKED;
    return cg_sheet_valid(s);
}

void cv_code_text(const st_CG_SOURCE_INFO *src, const st_CG_SHEET *s, unsigned ch, char *buf, size_t size)
{
    if (s->sets == 2u) {
        const unsigned per_set = s->per_set ? s->per_set : 1u;
        snprintf(buf, size, "%u:%02X", ch / per_set + 1u, src->first_code + ch % per_set);
    } else {
        snprintf(buf, size, "%03X", ch);
    }
}

void cv_sel_rect(unsigned *c0, unsigned *r0, unsigned *c1, unsigned *r1)
{
    *c0 = s_cv.anc_c < s_cv.cur_c ? s_cv.anc_c : s_cv.cur_c;
    *c1 = s_cv.anc_c < s_cv.cur_c ? s_cv.cur_c : s_cv.anc_c;
    *r0 = s_cv.anc_r < s_cv.cur_r ? s_cv.anc_r : s_cv.cur_r;
    *r1 = s_cv.anc_r < s_cv.cur_r ? s_cv.cur_r : s_cv.anc_r;
}

int cv_sel_first(const st_CG_SHEET *s)
{
    unsigned c0, r0, c1, r1;
    cv_sel_rect(&c0, &r0, &c1, &r1);
    for (unsigned r = r0; r <= r1; r++)
        for (unsigned c = c0; c <= c1; c++) {
            const int ch = cg_sheet_char_at(s, c, r);
            if (ch >= 0) return ch;
        }
    return -1;
}

/* ================================================================
 * Příznaky znaků
 * ================================================================ */

/**
 * @brief Klíč dat zobrazeného zdroje.
 * @param snap Snímek.
 * @param[out] k Klíč.
 */
static void cv_data_key(const st_CG_SNAPSHOT *snap, st_CV_DATA_KEY *k)
{
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    memset(k, 0, sizeof(*k));
    k->source = s_cv.opts.source;
    k->bytes = src->bytes;
    k->order = (int)src->order;
    k->region_kind = src->region_kind;
    k->region_sub_id = src->region_sub_id;
    k->region_offset = src->region_offset;
}

/** @brief Zahodí předchozí kopii dat a značky změn. */
static void cv_history_reset(void)
{
    s_cv.prev_valid = false;
    memset(s_cv.changed_hold, 0, sizeof(s_cv.changed_hold));
    s_cv.n_changed = 0;
}

/**
 * @brief Spočítá příznaky znaků zobrazeného zdroje a obnoví dohasínání značky změny.
 *
 * Reference pro Differs je zdroj CG-ROM, když platí a zobrazený zdroj má protějšky v CG-ROM;
 * protějšek znaku (sada s, pořadí i) leží na offsetu `s * 800h + (first_code + i) * 8`.
 *
 * @param snap Platný snímek.
 * @post `prev` = data zobrazeného zdroje; počty odpovídají novým příznakům.
 */
static void cv_update_flags(const st_CG_SNAPSHOT *snap)
{
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    st_CV_DATA_KEY key;
    cv_data_key(snap, &key);
    if (memcmp(&key, &s_cv.prev_key, sizeof(key)) != 0) {
        /* jiná data (zdroj, posun, pořadí bitů, region): stará kopie by označila vše jako změněné */
        cv_history_reset();
        s_cv.prev_key = key;
    }
    s_cv.chars = src->available ? src->bytes / CG_CHAR_BYTES : 0u;
    s_cv.n_blank = s_cv.n_differs = s_cv.n_changed = 0;
    if (s_cv.chars == 0) {
        memset(s_cv.flags, 0, sizeof(s_cv.flags));
        s_cv.prev_valid = false;
        return;
    }
    const st_CG_FONT f = {src->data, s_cv.chars, src->order};
    /* předloha podle volby karty COMPARE (výchozí současná CG-ROM, u zdroje CG-ROM původní CG-ROM) */
    st_CV_REF ref;
    const bool use_ref = cv_ref(snap, &ref);
    s_cv.flags_ref = use_ref ? cv_ref_effective(snap) : -1;
    static uint16_t ref_of[CG_CHARS_MAX];
    if (use_ref) {
        const unsigned sets = src->sets ? src->sets : 1u;
        const unsigned per_set = s_cv.chars / sets ? s_cv.chars / sets : 1u;
        for (unsigned c = 0; c < s_cv.chars; c++) {
            const unsigned s = c / per_set, i = c % per_set;
            ref_of[c] = (uint16_t)(s * 0x800u + (src->first_code + i) * CG_CHAR_BYTES);
        }
    }
    cg_glyph_scan(&f, use_ref ? ref.data : NULL, use_ref ? ref.bytes : 0u, use_ref ? ref_of : NULL, s_cv.prev_valid ? s_cv.prev : NULL, s_cv.flags);
    for (unsigned c = 0; c < s_cv.chars; c++) {
        if (s_cv.flags[c] & CG_F_CHANGED) {
            s_cv.changed_hold[c] = CG_VIEW_CHANGED_HOLD_FRAMES;
        } else if (s_cv.changed_hold[c] > 0) {
            s_cv.changed_hold[c]--;
        }
        if (s_cv.flags[c] & CG_F_BLANK) s_cv.n_blank++;
        if (s_cv.flags[c] & CG_F_DIFFERS) s_cv.n_differs++;
        if (s_cv.changed_hold[c] > 0) s_cv.n_changed++;
    }
    memcpy(s_cv.prev, src->data, src->bytes);
    s_cv.prev_valid = true;
}

/**
 * @brief Označí znaky zobrazeného zdroje, které jsou na obrazovce (příznak CG_F_USED), a spočítá je.
 *
 * Volá se každý snímek okna (i při zmrazení: snímek se nemění, výsledek také ne). Bez použití
 * znaků obrazovky (cv_screen_usage() == NULL) nemá příznak žádný znak.
 *
 * @param snap Snímek.
 * @post `use_avail`, `n_used` a bit CG_F_USED v `flags` odpovídají snímku a zobrazenému zdroji.
 */
static void cv_apply_used(const st_CG_SNAPSHOT *snap)
{
    const uint16_t *use = cv_screen_usage(snap);
    st_CG_FONT f;
    st_CG_SHEET s;
    const bool lay = use && cv_layout(snap, &f, &s);
    const unsigned first = cv_source(snap)->first_code;
    s_cv.use_avail = use != NULL;
    s_cv.n_used = 0;
    for (unsigned c = 0; c < CG_CHARS_MAX; c++) {
        s_cv.flags[c] &= (uint8_t)~CG_F_USED;
        if (!lay || c >= s_cv.chars) continue;
        const int g = cg_screen_index_to_glyph(c, s.sets, s.per_set, first);
        if (g < 0 || use[g] == 0) continue;
        s_cv.flags[c] |= CG_F_USED;
        s_cv.n_used++;
    }
}

/* ================================================================
 * Lišta
 * ================================================================ */

const char *cv_source_name(int s)
{
    switch (s) {
        case CG_SOURCE_CGRAM:
            return N_("CG-RAM");
        case CG_SOURCE_CGROM:
            return N_("CG-ROM");
        case CG_SOURCE_PCG700_RAM:
            return N_("PCG-700 RAM");
        case CG_SOURCE_PCG700_EFFECTIVE:
            return N_("PCG-700 effective generator");
        default:
            return N_("Memory region");
    }
}

const char *cv_unavailable_text(int s)
{
    if (s == CG_SOURCE_PCG700_RAM || s == CG_SOURCE_PCG700_EFFECTIVE) return _("The PCG-700 is not connected.");
    if (s == CG_SOURCE_RAW) return _("The selected region is not available.");
    return _("This source is not available.");
}

/**
 * @brief Nabídka zdroje znaků: položky v pořadí výčtu, jen zdroje, které stroj má; zdroj bez dat je zakázaný s bublinou důvodu.
 * @param snap Snímek.
 * @return true = zdroj se změnil.
 */
static bool cv_source_combo(const st_CG_SNAPSHOT *snap)
{
    /* značky položek pro testy (ui_test_mark() porovnává ukazatele, proto pevné řetězce) */
    static const char *const k_marks[CG_SOURCE_COUNT] = {"cg.src_0", "cg.src_1", "cg.src_2", "cg.src_3", "cg.src_4"};
    char preview[96];
    snprintf(preview, sizeof(preview), _("Source: %s"), _(cv_source_name(s_cv.opts.source)));
    const char *pv[1] = {preview};
    ImGui::SetNextItemWidth(ui_combo_fit_width(pv, 1) + ui_px(40.0f));
    bool changed = false;
    if (ui_combo_begin("##cg_source", preview)) {
        for (int i = 0; i < CG_SOURCE_COUNT; i++) {
            const st_CG_SOURCE_INFO *s = &snap->src[i];
            if (!s->present) continue;
            ImGui::PushID(i);
            ImGui::BeginDisabled(!s->available && i != CG_SOURCE_RAW);
            if (ImGui::Selectable(_(cv_source_name(i)), i == s_cv.opts.source)) {
                if (s_cv.opts.source != i) changed = true;
                s_cv.opts.source = i;
            }
            ui_test_mark(k_marks[i]);
            ImGui::EndDisabled();
            if (!s->available && i != CG_SOURCE_RAW && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                ui_tooltip_show(cv_unavailable_text(i));
            ImGui::PopID();
        }
        ui_combo_end();
    }
    ui_test_mark("cg.source");
    return changed;
}

/**
 * @brief Řada 1 lišty: vlevo nabídka zdroje, vpravo Load a Save characters, Restore from CG-ROM, nabídka CG-ROM
 *        (cv_rom_button()), Freeze a Export... (zakázané, když zdroj nemá znaky).
 * @param snap Snímek.
 */
static void cv_toolbar_row1(const st_CG_SNAPSHOT *snap)
{
    ui_toolbar_begin("cg_row1");
    (void)cv_source_combo(snap);
    ui_toolbar_right();
    cv_files_buttons(snap);
    {
        st_CG_FONT rf;
        st_CG_SHEET rs;
        const bool have = cv_layout(snap, &rf, &rs);
        cv_edit_restore_button(snap, have ? &rs : NULL);
        cv_rom_button(snap, have ? &rs : NULL);
    }
    char freeze_label[64];
    snprintf(freeze_label, sizeof(freeze_label), "%s###cg_freeze", s_cv.frozen ? _("Frozen") : _("Freeze"));
    (void)ui_toolbar_toggle(freeze_label, ICON_LC_SNOWFLAKE, &s_cv.frozen, _("Freeze the view (F)"));
    ui_test_mark("cg.freeze");
    if (s_cv.frozen) {
        /* jantarový obrys zapnutého zmrazení */
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ui_col(UI_COL_AMBER), ui_px(UI_RADIUS_CONTROL), ui_border_px());
    }
    st_CG_FONT f;
    st_CG_SHEET s;
    if (ui_toolbar_button(_L("Export...##cg_export"), ICON_LC_IMAGE_DOWN, cv_layout(snap, &f, &s), _("Save the characters as a PNG image, ASM source or hex text")))
        s_cv.export_req = true;
    ui_test_mark("cg.export");
#ifdef MZTEST_HEADLESS
    s_test.row1_max_x = ImGui::GetItemRectMax().x;
    s_test.row1_end_x = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
#endif
    ui_toolbar_end();
}

/**
 * @brief Umístí další skupinu řady lišty: na tentýž řádek, když se tam vejde celá, jinak na nový.
 * @param measured_w Šířka skupiny z minulého snímku (0 = ještě neměřená).
 * @param est_w      Odhad šířky pro první snímek.
 * @param x_end      Pravý okraj obsahu.
 * @param prev_max_x Pravý okraj předchozí skupiny (<= 0 = první skupina).
 */
static void cv_group_place(float measured_w, float est_w, float x_end, float prev_max_x)
{
    if (prev_max_x <= 0.0f) return;
    const float w = measured_w > 0.0f ? measured_w : est_w;
    const float gap = ui_px(UI_GROUP_GAP);
    if (prev_max_x + gap + w <= x_end) ImGui::SameLine(0.0f, gap);
}

/**
 * @brief Text vedlejší barvou na výšku ovládacího prvku (popisek skupiny lišty).
 * @param text Text.
 */
static void cv_label_control_h(const char *text)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const float ch = ui_px(UI_CONTROL_H);
    ImGui::GetWindowDrawList()->AddText(ImVec2(p.x, floorf(p.y + (ch - ts.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), text);
    ImGui::Dummy(ImVec2(ceilf(ts.x), ch));
}

/** @brief Největší počet voleb rozbalovacího pole cv_combo_named() (Zoom: Fit width, Fit, 1x až 8x). */
#define CG_COMBO_MAX_ITEMS 12

/**
 * @brief Rozbalovací pole s náhledem "Jméno: volba" a šířkou podle nejdelšího náhledu.
 * @param id    ID prvku ("##...").
 * @param fmt   Přeložený formát náhledu s jedním %s.
 * @param items Přeložené volby.
 * @param count Počet voleb (nejvýš @ref CG_COMBO_MAX_ITEMS).
 * @param value Index zvolené volby.
 * @return true = volba se změnila.
 */
static bool cv_combo_named(const char *id, const char *fmt, const char *const *items, int count, int *value)
{
    char previews[CG_COMBO_MAX_ITEMS][96];
    const char *pv[CG_COMBO_MAX_ITEMS];
    if (count > CG_COMBO_MAX_ITEMS) count = CG_COMBO_MAX_ITEMS;
    for (int i = 0; i < count; i++) {
        snprintf(previews[i], sizeof(previews[i]), fmt, items[i]);
        pv[i] = previews[i];
    }
    ImGui::SetNextItemWidth(ui_combo_fit_width(pv, count));
    bool changed = false;
    const int cur = (*value >= 0 && *value < count) ? *value : 0;
    if (ui_combo_begin(id, pv[cur])) {
        for (int i = 0; i < count; i++) {
            ImGui::PushID(i);
            if (ImGui::Selectable(items[i], i == cur)) {
                if (*value != i) changed = true;
                *value = i;
            }
            ImGui::PopID();
        }
        ui_combo_end();
    }
    return changed;
}

/**
 * @brief Přeložené jméno barvy stroje; jediné místo jmen barev pro kartu CELL i nabídky Ink a Paper.
 *
 * Pořadí jmen je pořadí barev stroje 0 až 7 (bit 2 zelená, bit 1 červená, bit 0 modrá).
 *
 * @param color Barva 0 až 7 (vyšší bity se ignorují).
 * @return Přeložený text (statický řetězec katalogu); platí do změny jazyka.
 */
const char *cv_color_name(unsigned color)
{
    static const char *const k_names[8] = {N_("Black"), N_("Blue"), N_("Red"), N_("Magenta"), N_("Green"), N_("Cyan"), N_("Yellow"), N_("White")};
    return _(k_names[color & 7u]);
}

bool cv_color_combo(const char *id, const char *fmt, const st_CG_SNAPSHOT *snap, int *value)
{
    const char *names[8];
    for (unsigned i = 0; i < 8u; i++) names[i] = cv_color_name(i);
    char previews[8][96];
    const char *pv[8];
    for (int i = 0; i < 8; i++) {
        snprintf(previews[i], sizeof(previews[i]), fmt, names[i]);
        pv[i] = previews[i];
    }
    const float sw = ImGui::GetFontSize();
    ImGui::SetNextItemWidth(ui_combo_fit_width(pv, 8) + sw + ui_px(UI_ROW_GAP));
    const int cur = (*value >= 0 && *value < 8) ? *value : 0;
    bool changed = false;
    if (ui_combo_begin(id, pv[cur])) {
        for (int i = 0; i < 8; i++) {
            uint8_t c[4];
            cg_glyph_color_rgba(snap->color_rgb, (unsigned)i, c);
            ImGui::PushID(i);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos(ImVec2(p.x + sw + ui_px(UI_ROW_GAP), p.y));
            if (ImGui::Selectable(names[i], i == cur)) {
                if (*value != i) changed = true;
                *value = i;
            }
            ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + sw, p.y + sw), IM_COL32(c[0], c[1], c[2], 0xFF));
            ImGui::GetWindowDrawList()->AddRect(p, ImVec2(p.x + sw, p.y + sw), ui_col(UI_COL_BORDER_CONTROL));
            ImGui::PopID();
        }
        ui_combo_end();
    }
    return changed;
}

void cv_raw_shift(const st_CG_SNAPSHOT *snap, long delta)
{
    /* region není (odpojené zařízení): meze nejsou známé a uložený posun se nesmí ztratit */
    if (snap->raw_region_size < CG_CHAR_BYTES) return;
    const st_CG_SOURCE_INFO *raw = &snap->src[CG_SOURCE_RAW];
    long base = raw->available ? (long)raw->region_offset : (long)s_cv.opts.raw_offset;
    long v = base + delta;
    const long max = (long)(snap->raw_region_size - CG_CHAR_BYTES);
    if (v > max) v = max;
    if (v < 0) v = 0;
    s_cv.opts.raw_offset = (int)v;
}

/**
 * @brief Skupina řady 2 pro zdroj Memory region: Region (nabídka regionů debuggeru), Offset s posuny, Bit order.
 *
 * Nabídka regionů může mít stovky položek, kreslí se přes ImGuiListClipper. Region, který
 * v sestavě není, nabídka neukáže; volba zůstane (náhled ukáže "-").
 *
 * @param snap Snímek.
 */
static void cv_raw_group(const st_CG_SNAPSHOT *snap)
{
    const float gap = ui_px(UI_ROW_GAP);
    const st_CG_RAW_REGION *list = NULL;
    const unsigned n = cg_window_raw_regions(&list);
    char preview[128];
    snprintf(preview, sizeof(preview), _("Region: %s"), snap->raw_name[0] ? _(snap->raw_name) : "-");
    const char *pv[1] = {preview};
    float cw = ui_combo_fit_width(pv, 1);
    if (cw > ui_px(320.0f)) cw = ui_px(320.0f);
    ImGui::SetNextItemWidth(cw);
    if (ui_combo_begin("##cg_raw_region", preview)) {
        ImGuiListClipper clip;
        clip.Begin((int)n);
        while (clip.Step()) {
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
                const st_CG_RAW_REGION *e = &list[i];
                ImGui::PushID(i);
                const bool sel = e->kind == s_cv.opts.raw_kind && e->sub_id == s_cv.opts.raw_sub_id;
                if (ImGui::Selectable(_(e->name), sel)) {
                    s_cv.opts.raw_kind = e->kind;
                    s_cv.opts.raw_sub_id = e->sub_id;
                }
                ImGui::PopID();
            }
        }
        ui_combo_end();
    }
    ui_test_mark("cg.raw_region");
    ImGui::SameLine(0.0f, gap);
    cv_label_control_h(_("Offset"));
    ImGui::SameLine(0.0f, gap);
    const st_CG_SOURCE_INFO *raw = &snap->src[CG_SOURCE_RAW];
    const long used = raw->available ? (long)raw->region_offset : (long)s_cv.opts.raw_offset;
    unsigned off = (unsigned)used;
    /* zápis do pole = posun od použitého posunu (cv_raw_shift() ořízne do mezí regionu) */
    if (ui_hex_field_prefixed("##cg_raw_offset", &off, 5)) cv_raw_shift(snap, (long)off - used);
    ui_test_mark("cg.raw_offset");
    static const struct {
        const char *label;
        long delta;
        const char *mark;
    } k_steps[4] = {{"-8", -8, "cg.raw_m8"}, {"-1", -1, "cg.raw_m1"}, {"+1", 1, "cg.raw_p1"}, {"+8", 8, "cg.raw_p8"}};
    for (int i = 0; i < 4; i++) {
        ImGui::SameLine(0.0f, ui_px(4.0f));
        ImGui::PushID(i);
        if (ui_button(k_steps[i].label, UI_BUTTON_DEFAULT)) cv_raw_shift(snap, k_steps[i].delta);
        ImGui::PopID();
        ui_test_mark(k_steps[i].mark);
        ui_tooltip(k_steps[i].delta == 1 || k_steps[i].delta == -1 ? _("Move by one byte (Ctrl+Left / Ctrl+Right)")
                                                                     : _("Move by one character"));
    }
    ImGui::SameLine(0.0f, gap);
    const char *bl[2] = {_("Bit 0 left"), _("Bit 7 left")};
    int bit = s_cv.opts.raw_bit7 ? 1 : 0;
    ImGui::SetNextItemWidth(ui_px(200.0f));
    if (ui_segmented("##cg_raw_bit", bl, 2, &bit)) s_cv.opts.raw_bit7 = bit ? 1 : 0;
    ui_test_mark("cg.raw_bit");
    ui_tooltip(_("Which bit of a byte is the left dot of the character"));
}

/**
 * @brief Zakončí řadu 2 lišty: mezera pod řadou a háčky testů (pravý okraj nejpravějšího prvku a obsahu).
 * @param max_x Pravý okraj nejpravějšího prvku řady.
 * @param x_end Pravý okraj obsahu.
 */
static void cv_toolbar_row2_end(float max_x, float x_end)
{
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
#ifdef MZTEST_HEADLESS
    s_test.row2_max_x = max_x;
    s_test.row2_end_x = x_end;
#else
    (void)max_x;
    (void)x_end;
#endif
}

/**
 * @brief Skupiny úprav a schránky okna v řadě 2 lišty (oba pohledy).
 * @param snap     Snímek.
 * @param x_end    Pravý okraj obsahu.
 * @param prev_max Pravý okraj předchozí skupiny; po návratu pravý okraj poslední skupiny.
 * @param max_x    Pravý okraj nejpravějšího prvku; po návratu aktualizovaný.
 */
static void cv_toolbar_edit_groups(const st_CG_SNAPSHOT *snap, float x_end, float *prev_max, float *max_x)
{
    st_CG_FONT f;
    st_CG_SHEET s;
    const st_CG_SHEET *sp = cv_layout(snap, &f, &s) ? &s : NULL;
    /* skupina 5: zrcadla, otočení, posun, inverze, vymazání, prohození */
    cv_group_place(s_cv.group_w[5], ui_px(360.0f), x_end, *prev_max);
    ImGui::BeginGroup();
    cv_edit_transform_group(snap, sp);
    ImGui::EndGroup();
    s_cv.group_w[5] = ImGui::GetItemRectSize().x;
    *prev_max = ImGui::GetItemRectMax().x;
    if (*prev_max > *max_x) *max_x = *prev_max;
    /* skupina 12: schránka okna */
    cv_group_place(s_cv.group_w[12], ui_px(80.0f), x_end, *prev_max);
    ImGui::BeginGroup();
    cv_edit_clip_group(snap, sp);
    ImGui::EndGroup();
    s_cv.group_w[12] = ImGui::GetItemRectSize().x;
    *prev_max = ImGui::GetItemRectMax().x;
    if (*prev_max > *max_x) *max_x = *prev_max;
}

/**
 * @brief Řada 2 lišty v pohledu Canvas (za přepínačem pohledu): nástroje, úpravy, schránka, Undo / Redo, Zoom plátna + Grid + Ink + Paper.
 * @param snap     Snímek.
 * @param x_end    Pravý okraj obsahu.
 * @param prev_max Pravý okraj předchozí skupiny.
 * @param max_x    Pravý okraj nejpravějšího prvku dosud.
 */
static void cv_toolbar_row2_canvas(const st_CG_SNAPSHOT *snap, float x_end, float prev_max, float max_x)
{
    const float gap = ui_px(UI_ROW_GAP);
    /* skupina 9: nástroje */
    cv_group_place(s_cv.group_w[9], ui_px(200.0f), x_end, prev_max);
    ImGui::BeginGroup();
    cv_canvas_tools_group(snap);
    ImGui::EndGroup();
    s_cv.group_w[9] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    if (prev_max > max_x) max_x = prev_max;

    cv_toolbar_edit_groups(snap, x_end, &prev_max, &max_x);

    /* skupina 7: Undo, Redo */
    cv_group_place(s_cv.group_w[7], ui_px(80.0f), x_end, prev_max);
    ImGui::BeginGroup();
    cv_edit_undo_group(snap);
    ImGui::EndGroup();
    s_cv.group_w[7] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    if (prev_max > max_x) max_x = prev_max;

    /* skupina 10: Zoom plátna, Grid, Ink, Paper */
    cv_group_place(s_cv.group_w[10], ui_px(560.0f), x_end, prev_max);
    ImGui::BeginGroup();
    {
        const char *zl[CG_CNV_ZOOM_MAX + 1] = {_("Fit"), "4 px", "8 px", "12 px", "16 px", "24 px", "32 px", "48 px"};
        (void)cv_combo_named("##cg_cnv_zoom", _("Zoom: %s"), zl, CG_CNV_ZOOM_MAX + 1, &s_cv.opts.cnv_zoom);
        ui_test_mark("cg.cnv_zoom");
        ImGui::SameLine(0.0f, gap);
        bool grid = s_cv.opts.cnv_grid != 0;
        if (ui_checkbox(_L("Grid##cg_cnv_grid"), &grid)) s_cv.opts.cnv_grid = grid ? 1 : 0;
        ui_tooltip(_("Lines between dots (from 6 px per dot)"));
        ImGui::SameLine(0.0f, gap);
        if (cv_color_combo("##cg_ink", _("Ink: %s"), snap, &s_cv.opts.ink) && s_cv.opts.ink == s_cv.opts.paper)
            s_cv.opts.paper = (s_cv.opts.ink == 0) ? 7 : 0;
        ImGui::SameLine(0.0f, gap);
        if (cv_color_combo("##cg_paper", _("Paper: %s"), snap, &s_cv.opts.paper) && s_cv.opts.ink == s_cv.opts.paper)
            s_cv.opts.ink = (s_cv.opts.paper == 7) ? 0 : 7;
    }
    ImGui::EndGroup();
    s_cv.group_w[10] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    if (prev_max > max_x) max_x = prev_max;
    cv_toolbar_row2_end(max_x, x_end);
}

/**
 * @brief Řada 2 lišty v pohledu Screen (za přepínačem pohledu): Zoom mapy + Grid a Highlight: Selected characters.
 *
 * Volby Ink a Paper se mapy netýkají (barvy jsou z atributů), proto tu nejsou; úpravy znaků
 * v pohledu Screen nejsou (výběr archu není vidět). Tlačítko Edit text zapíná úpravy textu
 * obrazovky s vlastní řadou lišty (cv_text_toolbar()).
 *
 * @param x_end    Pravý okraj obsahu.
 * @param prev_max Pravý okraj předchozí skupiny.
 * @param max_x    Pravý okraj nejpravějšího prvku dosud.
 */
static void cv_toolbar_row2_screen(float x_end, float prev_max, float max_x)
{
    const float gap = ui_px(UI_ROW_GAP);
    /* skupina 13: Zoom mapy, Grid */
    cv_group_place(s_cv.group_w[13], ui_px(220.0f), x_end, prev_max);
    ImGui::BeginGroup();
    {
        const char *zl[CG_VIEW_ZOOM_MAX + 2] = {_("Fit width"), _("Fit"), "1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};
        int zsel = (s_cv.opts.scr_zoom == CG_VIEW_ZOOM_FIT_WIDTH) ? 0 : (s_cv.opts.scr_zoom == CG_VIEW_ZOOM_FIT) ? 1 : s_cv.opts.scr_zoom + 1;
        if (cv_combo_named("##cg_scr_zoom", _("Zoom: %s"), zl, CG_VIEW_ZOOM_MAX + 2, &zsel)) {
            s_cv.opts.scr_zoom = (zsel == 0) ? CG_VIEW_ZOOM_FIT_WIDTH : (zsel == 1) ? CG_VIEW_ZOOM_FIT : zsel - 1;
        }
        ui_test_mark("cg.scr_zoom");
        ImGui::SameLine(0.0f, gap);
        bool grid = s_cv.opts.scr_grid != 0;
        if (ui_checkbox(_L("Grid##cg_scr_grid"), &grid)) s_cv.opts.scr_grid = grid ? 1 : 0;
        ui_test_mark("cg.scr_grid");
        ui_tooltip(_("Lines between cells (from zoom 2x)"));
    }
    ImGui::EndGroup();
    s_cv.group_w[13] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    if (prev_max > max_x) max_x = prev_max;

    /* skupina 14: Highlight: Selected characters */
    cv_group_place(s_cv.group_w[14], ui_px(260.0f), x_end, prev_max);
    ImGui::BeginGroup();
    cv_label_control_h(_("Highlight:"));
    ImGui::SameLine(0.0f, gap);
    bool sel = s_cv.opts.scr_hl_sel != 0;
    if (ui_checkbox(_L("Selected characters##cg_scr_hl_sel"), &sel)) s_cv.opts.scr_hl_sel = sel ? 1 : 0;
    ui_test_mark("cg.scr_hl_sel");
    ui_tooltip(_("Outline the cells that show a character selected on the sheet"));
    ImGui::EndGroup();
    s_cv.group_w[14] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    if (prev_max > max_x) max_x = prev_max;

    /* skupina 16: Edit text */
    cv_group_place(s_cv.group_w[16], ui_px(32.0f), x_end, prev_max);
    ImGui::BeginGroup();
    cv_text_toggle_button();
    ImGui::EndGroup();
    s_cv.group_w[16] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    if (prev_max > max_x) max_x = prev_max;
    cv_toolbar_row2_end(max_x, x_end);
}

/**
 * @brief Řada 2 lišty: přepínač pohledu, v pohledu Sheet u zdroje Memory region skupina regionu, pak Width, Sets,
 *        Zoom + Grid, Ink + Paper, Highlight, úpravy, schránka okna, Undo / Redo (pohled Canvas viz
 *        cv_toolbar_row2_canvas(), pohled Screen cv_toolbar_row2_screen()); při úzkém
 *        okně se skupiny zalamují celé.
 * @param snap Snímek.
 */
static void cv_toolbar_row2(const st_CG_SNAPSHOT *snap)
{
    const float x_end = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float gap = ui_px(UI_ROW_GAP);
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    float prev_max = 0.0f;
    float max_x = 0.0f;

    /* skupina 0: přepínač pohledu Sheet | Canvas | Screen (ve všech pohledech) */
    ImGui::BeginGroup();
    (void)cv_view_switch();
    ImGui::EndGroup();
    s_cv.group_w[8] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    max_x = prev_max;

    if (s_cv.opts.view == CG_VIEW_CANVAS) {
        cv_toolbar_row2_canvas(snap, x_end, prev_max, max_x);
        return;
    }
    if (s_cv.opts.view == CG_VIEW_SCREEN) {
        cv_toolbar_row2_screen(x_end, prev_max, max_x);
        return;
    }

    if (s_cv.opts.source == CG_SOURCE_RAW) {
        cv_group_place(s_cv.group_w[6], ui_px(520.0f), x_end, prev_max);
        ImGui::BeginGroup();
        cv_raw_group(snap);
        ImGui::EndGroup();
        s_cv.group_w[6] = ImGui::GetItemRectSize().x;
        prev_max = ImGui::GetItemRectMax().x;
        if (prev_max > max_x) max_x = prev_max;
    }

    /* skupina 1: Width (16, 32, Custom + krokovač) */
    cv_group_place(s_cv.group_w[0], ui_px(160.0f), x_end, prev_max);
    ImGui::BeginGroup();
    {
        const char *wl[3] = {"16", "32", _("Custom")};
        int wsel = s_cv.width_custom ? 2 : (s_cv.opts.sheet_width == 16 ? 0 : (s_cv.opts.sheet_width == 32 ? 1 : 2));
        if (cv_combo_named("##cg_width", _("Width: %s"), wl, 3, &wsel)) {
            s_cv.width_custom = wsel == 2;
            if (wsel == 0) s_cv.opts.sheet_width = 16;
            if (wsel == 1) s_cv.opts.sheet_width = 32;
        }
        ui_test_mark("cg.width");
        if (wsel == 2) {
            ImGui::SameLine(0.0f, gap);
            ImGui::SetNextItemWidth(ui_px(140.0f));
            (void)ui_stepper_int("##cg_width_n", &s_cv.opts.sheet_width, (int)CG_SHEET_WIDTH_MIN, (int)CG_SHEET_WIDTH_MAX, 1, NULL);
        }
    }
    ImGui::EndGroup();
    s_cv.group_w[0] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    if (prev_max > max_x) max_x = prev_max;

    /* skupina 2: Sets (jen u zdroje se dvěma sadami) */
    if (src->sets == 2u) {
        cv_group_place(s_cv.group_w[1], ui_px(240.0f), x_end, prev_max);
        ImGui::BeginGroup();
        cv_label_control_h(_("Sets"));
        ImGui::SameLine(0.0f, gap);
        const char *sl[2] = {_("Stacked"), _("Side by side")};
        ImGui::SetNextItemWidth(ui_px(200.0f));
        (void)ui_segmented("##cg_sets", sl, 2, &s_cv.opts.sets_place);
        ImGui::EndGroup();
        s_cv.group_w[1] = ImGui::GetItemRectSize().x;
        prev_max = ImGui::GetItemRectMax().x;
        if (prev_max > max_x) max_x = prev_max;
    }

    /* skupina 3: Zoom, Grid */
    cv_group_place(s_cv.group_w[2], ui_px(220.0f), x_end, prev_max);
    ImGui::BeginGroup();
    {
        const char *zl[CG_VIEW_ZOOM_MAX + 2] = {_("Fit width"), _("Fit"), "1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};
        int zsel = (s_cv.opts.zoom == CG_VIEW_ZOOM_FIT_WIDTH) ? 0 : (s_cv.opts.zoom == CG_VIEW_ZOOM_FIT) ? 1 : s_cv.opts.zoom + 1;
        if (cv_combo_named("##cg_zoom", _("Zoom: %s"), zl, CG_VIEW_ZOOM_MAX + 2, &zsel)) {
            s_cv.opts.zoom = (zsel == 0) ? CG_VIEW_ZOOM_FIT_WIDTH : (zsel == 1) ? CG_VIEW_ZOOM_FIT : zsel - 1;
        }
        ui_test_mark("cg.zoom");
        ImGui::SameLine(0.0f, gap);
        bool grid = s_cv.opts.grid != 0;
        if (ui_checkbox(_L("Grid##cg_grid"), &grid)) s_cv.opts.grid = grid ? 1 : 0;
        ui_tooltip(_("Lines between characters (from zoom 2x)"));
    }
    ImGui::EndGroup();
    s_cv.group_w[2] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    if (prev_max > max_x) max_x = prev_max;

    /* skupina 4: Ink, Paper */
    cv_group_place(s_cv.group_w[3], ui_px(300.0f), x_end, prev_max);
    ImGui::BeginGroup();
    if (cv_color_combo("##cg_ink", _("Ink: %s"), snap, &s_cv.opts.ink) && s_cv.opts.ink == s_cv.opts.paper)
        s_cv.opts.paper = (s_cv.opts.ink == 0) ? 7 : 0;
    ui_test_mark("cg.ink");
    ImGui::SameLine(0.0f, gap);
    if (cv_color_combo("##cg_paper", _("Paper: %s"), snap, &s_cv.opts.paper) && s_cv.opts.ink == s_cv.opts.paper)
        s_cv.opts.ink = (s_cv.opts.paper == 7) ? 0 : 7;
    ui_test_mark("cg.paper");
    ImGui::EndGroup();
    s_cv.group_w[3] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    if (prev_max > max_x) max_x = prev_max;

    /* skupina 5: Highlight: Differs from reference (předloha karty COMPARE), Changed, Used on screen */
    cv_group_place(s_cv.group_w[4], ui_px(480.0f), x_end, prev_max);
    ImGui::BeginGroup();
    cv_label_control_h(_("Highlight:"));
    ImGui::SameLine(0.0f, gap);
    const bool comparable = cv_ref(snap, NULL);
    ImGui::BeginDisabled(!comparable);
    bool differs = s_cv.opts.hl_differs != 0;
    if (ui_checkbox(_L("Differs from reference##cg_hl_differs"), &differs)) s_cv.opts.hl_differs = differs ? 1 : 0;
    ui_test_mark("cg.hl_differs");
    ImGui::EndDisabled();
    if (!comparable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui_tooltip_show(_("This source has no CG-ROM counterpart."));
    else if (comparable) ui_tooltip(_("Dim characters that are the same as in the reference chosen on the Compare card"));
    ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    bool changed = s_cv.opts.hl_changed != 0;
    if (ui_checkbox(_L("Changed##cg_hl_changed"), &changed)) s_cv.opts.hl_changed = changed ? 1 : 0;
    ui_test_mark("cg.hl_changed");
    ui_tooltip(_("Mark characters changed in the last frames"));
    ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    ImGui::BeginDisabled(!s_cv.use_avail);
    bool used = s_cv.opts.hl_used != 0;
    if (ui_checkbox(_L("Used on screen##cg_hl_used"), &used)) s_cv.opts.hl_used = used ? 1 : 0;
    ui_test_mark("cg.hl_used");
    ImGui::EndDisabled();
    if (!s_cv.use_avail && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui_tooltip_show(_("Screen text is not available."));
    else if (s_cv.use_avail) ui_tooltip(_("Dim characters that are not on the screen"));
    ImGui::EndGroup();
    s_cv.group_w[4] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    if (prev_max > max_x) max_x = prev_max;

    cv_toolbar_edit_groups(snap, x_end, &prev_max, &max_x);

    /* skupina 7: Undo, Redo */
    cv_group_place(s_cv.group_w[7], ui_px(80.0f), x_end, prev_max);
    ImGui::BeginGroup();
    cv_edit_undo_group(snap);
    ImGui::EndGroup();
    s_cv.group_w[7] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;
    if (prev_max > max_x) max_x = prev_max;
    cv_toolbar_row2_end(max_x, x_end);
}

/* ================================================================
 * Pruh upozornění
 * ================================================================ */

/**
 * @brief Pruh upozornění nad archem (nejvýš jeden, v pořadí priority).
 * @param snap Snímek.
 * @return 0 žádný, 1 data nejsou, 2 zdroj není k dispozici, 3 CG-RAM nese obraz, 4 PCG-700 nekreslí,
 *         5 zdroj CG-ROM na stroji, který z CG-ROM nekreslí (MZ-800), 6 zdroj CG-ROM na MZ-700
 *         s kreslením z karty PCG-700 (kódy 80h až 0FFh nejdou z CG-ROM).
 */
static int cv_notice(const st_CG_SNAPSHOT *snap)
{
    const st_CG_SOURCE_INFO *src = cv_source(snap);
    if (!snap->valid) {
        (void)ui_notice_bar("cg_notice", _("Character data is not available."), NULL, NULL);
        return 1;
    }
    if (!src->available) {
        (void)ui_notice_bar("cg_notice", cv_unavailable_text(s_cv.opts.source), NULL, NULL);
        return 2;
    }
    if (snap->machine == CG_MACHINE_MZ800 && s_cv.opts.source == CG_SOURCE_CGRAM && snap->mz800_picture_mode) {
        (void)ui_notice_bar("cg_notice", _("Screen is in MZ-800 mode: this memory holds picture data; editing changes the picture."), NULL,
                            NULL);
        return 3;
    }
    if (s_cv.opts.source == CG_SOURCE_PCG700_EFFECTIVE && !snap->pcg700_display) {
        (void)ui_notice_bar("cg_notice", _("PCG-700 display is off: the screen is drawn from the CG-ROM."), NULL, NULL);
        return 4;
    }
    if (s_cv.opts.source == CG_SOURCE_CGROM && !snap->cgrom_drawn) {
        /* akce jen na stroji s CG-RAM: totéž co CG-ROM > Copy to CG-RAM > Everything (s potvrzením) */
        const bool can_copy = snap->src[CG_SOURCE_CGRAM].present;
        if (ui_notice_bar("cg_notice",
                          _("The MZ-800 never draws from the CG-ROM. An edit shows on the screen after the CG-ROM is copied to the CG-RAM "
                            "(cold start, or Copy to CG-RAM). Programs read the CG-ROM as data."),
                          can_copy ? _L("Copy to CG-RAM##cg_notice_copy") : NULL, can_copy ? ICON_LC_COPY : NULL))
            cv_rom_copy_all_request();
        return 5;
    }
    if (s_cv.opts.source == CG_SOURCE_CGROM && snap->machine == CG_MACHINE_MZ700 && snap->pcg700_display) {
        (void)ui_notice_bar("cg_notice", _("PCG-700 display is on: codes 0x80 to 0xFF are drawn from the PCG-700 RAM, not from the CG-ROM."),
                            NULL, NULL);
        return 6;
    }
    return 0;
}

/* ================================================================
 * Stavový řádek
 * ================================================================ */

void cv_status_message(const char *text, en_UI_STATUS tone)
{
    snprintf(s_cv.status_msg, sizeof(s_cv.status_msg), "%s", text ? text : "");
    s_cv.status_tone = tone;
    s_cv.status_frames = CG_STATUS_FRAMES;
#ifdef MZTEST_HEADLESS
    snprintf(s_test.status_text, sizeof(s_test.status_text), "%s", s_cv.status_msg);
    s_test.status_tone = (int)tone;
#endif
}

void cv_prev_note_written(int source, const uint8_t *data, unsigned bytes, const st_CG_CHARSET *chars)
{
    if (!s_cv.prev_valid || s_cv.prev_key.source != source) return;
    const unsigned limit = bytes < s_cv.prev_key.bytes ? bytes : s_cv.prev_key.bytes;
    for (unsigned c = 0; c < CG_CHARS_MAX; c++) {
        if (!cg_charset_has(chars, c) || (c + 1u) * CG_CHAR_BYTES > limit) continue;
        memcpy(&s_cv.prev[c * CG_CHAR_BYTES], &data[c * CG_CHAR_BYTES], CG_CHAR_BYTES);
    }
}

/**
 * @brief Stavový řádek: vlevo počty (nebo dočasná zpráva), uprostřed znak pod myší (jinak aktivní znak)
 *        a jeho pozice (v pohledu Canvas bod plátna pod myší a jeho znak), vpravo Live / Frozen s kontrolkou.
 *
 * Když je CG-ROM stroje upravená (`snap->cgrom_modified`), u každého zdroje: jantarová kontrolka
 * před levým textem, před počty text "CG-ROM modified" a bublina levé části se jménem
 * nainstalované ROM.
 *
 * @param snap Snímek.
 */
static void cv_statusline(const st_CG_SNAPSHOT *snap)
{
    char counts[160];
    if (s_cv.use_avail)
        snprintf(counts, sizeof(counts), _("Blank: %u    Differs: %u    Changed: %u    Used: %u"), s_cv.n_blank, s_cv.n_differs, s_cv.n_changed,
                 s_cv.n_used);
    else snprintf(counts, sizeof(counts), _("Blank: %u    Differs: %u    Changed: %u"), s_cv.n_blank, s_cv.n_differs, s_cv.n_changed);
    const bool editing = s_cv.opts.view == CG_VIEW_SCREEN && cv_text_on() && cv_screen_has_map(snap);
    const char *right = s_cv.frozen ? _("Frozen") : (editing ? _("Editing the machine") : _("Live"));
    /* upravená CG-ROM mění stroj, i když se okno dívá na jiný zdroj: kontrolka a text u každého zdroje */
    const bool modified = snap->valid && snap->cgrom_modified;
    if (modified) {
        static char tip[512];
        snprintf(tip, sizeof(tip),
                 _("The CG-ROM differs from the installed ROM (%s). The edit is lost when a ROM is installed again or the emulator ends; "
                   "save it with CG-ROM > Save as ROM."),
                 snap->rom_name[0] ? _(snap->rom_name) : "?");
        ui_statusline_set_next_left_tooltip(tip);
    }
    if (s_cv.status_frames > 0) {
        s_cv.status_frames--;
        if (modified) ui_statusline_led(UI_STATUS_WARN, s_cv.status_msg, s_cv.status_tone, right);
        else ui_statusline_tone(s_cv.status_msg, s_cv.status_tone, right);
    } else if (modified) {
        char left[224];
        snprintf(left, sizeof(left), "%s    %s", _("CG-ROM modified"), counts);
        ui_statusline_led(UI_STATUS_WARN, left, UI_STATUS_IDLE, right);
    } else {
        ui_statusline(counts, false, right);
    }
    const ImVec4 rr = ui_statusline_right_rect();
    if (rr.z > rr.x) {
        const float d = ui_px(8.0f);
        const float gap = ui_px(6.0f);
        ui_led_draw(ImGui::GetWindowDrawList(), ImVec2(rr.x - gap - d, floorf((rr.y + rr.w - d) * 0.5f)), d,
                    s_cv.frozen ? UI_STATUS_WARN : UI_STATUS_OK);
    }
    char mid[64];
    mid[0] = 0;
    if (s_cv.opts.view == CG_VIEW_CANVAS) {
        st_CG_FONT f;
        st_CG_SHEET s;
        if (cv_layout(snap, &f, &s)) cv_canvas_status_mid(snap, &s, mid, sizeof(mid));
    } else if (s_cv.opts.view == CG_VIEW_SCREEN) {
        cv_screen_status_mid(snap, mid, sizeof(mid));
    } else {
        cv_sheet_status_mid(snap, mid, sizeof(mid));
    }
    if (mid[0] && rr.z > rr.x) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        const ImVec2 ts = ImGui::CalcTextSize(mid);
        const ImVec2 wmin = ImGui::GetWindowContentRegionMin();
        const ImVec2 wmax = ImGui::GetWindowContentRegionMax();
        const ImVec2 wp = ImGui::GetWindowPos();
        const float cx = wp.x + (wmin.x + wmax.x) * 0.5f;
        ImGui::GetWindowDrawList()->AddText(ImVec2(floorf(cx - ts.x * 0.5f), floorf((rr.y + rr.w - ts.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), mid);
        ImGui::PopFont();
    }
#ifdef MZTEST_HEADLESS
    snprintf(s_test.status_msg, sizeof(s_test.status_msg), "%s", s_cv.status_frames > 0 ? s_cv.status_msg : "");
    snprintf(s_test.status_mid, sizeof(s_test.status_mid), "%s", mid);
#endif
}

/* ================================================================
 * Okno
 * ================================================================ */

extern "C" void cg_view_ui_render(const st_CG_SNAPSHOT *snap, bool *p_open)
{
    cv_init_once();

    /* Okno bylo aspoň jeden snímek zavřené (zavřel ho kdokoli): uvolnit texturu, zahodit
     * předchozí kopii a značky, aby se změny z doby zavření neukázaly jako Changed, a zrušit
     * zmrazení. */
    if (cv_closed_since_last_draw()) cg_view_ui_release();
    s_cv.drawn_before = true;
    s_cv.last_frame = ImGui::GetFrameCount();

    cv_opts_sanitize(&s_cv.opts, snap);
    cv_ref_sanitize(snap);
    st_CV_DATA_KEY key0;
    cv_data_key(snap, &key0);
    const int want_ref = cv_ref(snap, NULL) ? cv_ref_effective(snap) : -1;
    if (snap->valid && (!s_cv.frozen || memcmp(&key0, &s_cv.prev_key, sizeof(key0)) != 0 || want_ref != s_cv.flags_ref)) {
        /* při zmrazení jen při změně klíče dat (jiný zdroj) nebo předlohy: příznaky ze zmrazeného snímku */
        cv_update_flags(snap);
    } else if (!snap->valid) {
        s_cv.prev_valid = false;
        s_cv.chars = 0;
    }
    cv_apply_used(snap);

    const st_UI_WINDOW_SPEC spec = {_("Character Generator"),
                                    "cg_editor",
                                    CG_WIN_W,
                                    CG_WIN_H,
                                    CG_WIN_MIN_W,
                                    CG_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse,
                                    UI_WINDOW_PLACE_PORTRAIT,
                                    UI_WINDOW_KIND_TOOL,
                                    false};
    int notice = 0;
    /* tažení na plátně před vyhodnocením myši: Esc ho zruší a okno při tom nezavře */
    const bool drag_busy = cv_canvas_busy() || cv_text_busy();
    /* požadavek na popředí (nástroj MCP): SetNextWindowFocus() musí být před Begin */
    if (s_cv.win_focus_req) {
        ImGui::SetNextWindowFocus();
        s_cv.win_focus_req = false;
    }
    if (ui_window_begin(&spec, p_open)) {
        const bool do_close = ui_window_escape_pressed() && !drag_busy;
        cv_toolbar_row1(snap);
        cv_opts_sanitize(&s_cv.opts, snap);
        cv_toolbar_row2(snap);
        if (s_cv.opts.view == CG_VIEW_SCREEN && cv_text_on()) cv_text_toolbar(snap);
        /* zdroj a volby se mohly na liště změnit: opravit volby a srovnat příznaky ještě v tomto snímku.
         * Při zmrazení se příznaky nového zdroje spočítají ze zmrazeného snímku (nese všechny zdroje
         * z téhož okamžiku): Blank a Differs platí, předchozí kopie se zahodí, takže Changed nic
         * neoznačí; jinak by se kreslily příznaky starého zdroje. */
        cv_opts_sanitize(&s_cv.opts, snap);
        cv_ref_sanitize(snap);
        if (snap->valid) {
            st_CV_DATA_KEY key;
            cv_data_key(snap, &key);
            const int ref_now = cv_ref(snap, NULL) ? cv_ref_effective(snap) : -1;
            if (memcmp(&key, &s_cv.prev_key, sizeof(key)) != 0 || ref_now != s_cv.flags_ref) cv_update_flags(snap);
        }
        cv_apply_used(snap);

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float body_h = floorf(avail.y - ui_statusline_height());
        const float gap = ui_px(UI_ROW_GAP);
        const float right_w = ui_px(CG_RIGHT_W);
        float left_w = floorf(avail.x - right_w - gap);
        if (left_w < 1.0f) left_w = 1.0f;

        st_CG_FONT font;
        st_CG_SHEET sheet;
        const bool have_sheet = cv_layout(snap, &font, &sheet);
        s_cv.hover = -1;
        s_cv.zoom_px = 0;
        if (ImGui::BeginChild("##cg_left", ImVec2(left_w, body_h > 1.0f ? body_h : 1.0f), ImGuiChildFlags_None,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            if (s_cv.opts.view == CG_VIEW_SCREEN) {
                /* pohled Screen má vlastní pruhy (pruhy zdroje znaků se týkají archu) */
                cv_screen_left(snap);
            } else {
                notice = cv_notice(snap);
                if (have_sheet) {
                    const ImVec2 sa = ImGui::GetContentRegionAvail();
                    if (s_cv.opts.view == CG_VIEW_CANVAS) cv_canvas(snap, &sheet, ImVec2(floorf(sa.x), floorf(sa.y)));
                    else cv_sheet(snap, &font, &sheet, ImVec2(floorf(sa.x), floorf(sa.y)));
                }
            }
        }
        ImGui::EndChild();
        ImGui::SameLine(0.0f, gap);
        if (ImGui::BeginChild("##cg_right", ImVec2(right_w, body_h > 1.0f ? body_h : 1.0f), ImGuiChildFlags_None, 0)) {
            if (s_cv.opts.view == CG_VIEW_SCREEN) cv_screen_right(snap);
            else if (have_sheet && s_cv.opts.view == CG_VIEW_CANVAS) cv_cards_canvas(snap, &font, &sheet);
            else if (have_sheet) cv_cards(snap, &font, &sheet);
        }
        ImGui::EndChild();
#ifdef MZTEST_HEADLESS
        if (!have_sheet) {
            s_test.char_use = -1;
            s_test.char_code = -1;
            s_test.cmp_shown = false;
            s_test.cmp_dots = -1;
        }
#endif

        cv_statusline(snap);
        cv_export_dialogs(snap);
        cv_files_dialogs(snap);
        cv_edit_dialogs(snap, have_sheet ? &sheet : NULL);
        cv_rom_dialogs(snap, have_sheet ? &sheet : NULL);
        cv_edit_keys(snap, have_sheet ? &sheet : NULL);
        if (do_close) *p_open = false;

#ifdef MZTEST_HEADLESS
        unsigned c0, r0, c1, r1;
        cv_sel_rect(&c0, &r0, &c1, &r1);
        s_test.sel_col0 = c0;
        s_test.sel_row0 = r0;
        s_test.sel_col1 = c1;
        s_test.sel_row1 = r1;
        s_test.sel_first = have_sheet ? cv_sel_first(&sheet) : -1;
        s_test.sel_count = 0;
        if (have_sheet) {
            for (unsigned r = r0; r <= r1; r++)
                for (unsigned c = c0; c <= c1; c++)
                    if (cg_sheet_char_at(&sheet, c, r) >= 0) s_test.sel_count++;
        }
        s_test.raw_offset = snap->src[CG_SOURCE_RAW].region_offset;
        s_test.raw_bytes = snap->src[CG_SOURCE_RAW].available ? snap->src[CG_SOURCE_RAW].bytes : 0u;
        s_test.dot00 = have_sheet ? (cg_glyph_dot(&font, 0, 0, 0) ? 1 : 0) : -1;
        s_test.sheet_cols = have_sheet ? cg_sheet_cols(&sheet) : 0u;
        s_test.sheet_rows = have_sheet ? cg_sheet_rows(&sheet) : 0u;
        if (!have_sheet) s_test.dim_active = false;
#endif
    }
    ui_window_end();
    /* rozpracovaný tah do stroje jednou za snímek (i když se plátno v tomto snímku nekreslilo) */
    cv_edit_flush();
    cv_text_flush();

#ifdef MZTEST_HEADLESS
    cv_canvas_test_state();
    s_test.undo_count = cv_edit_undo_count(false);
    s_test.redo_count = cv_edit_undo_count(true);
    s_test.edit_blocked = cv_edit_blocked(snap);
    s_test.restore_confirm_open = cv_edit_restore_confirm_open();
    s_test.rom_confirm_open = cv_rom_confirm_kind();
    s_test.notice = notice;
    s_test.cgrom_modified = snap->valid && snap->cgrom_modified;
    s_test.source = s_cv.opts.source;
    s_test.frozen = s_cv.frozen;
    s_test.n_blank = s_cv.n_blank;
    s_test.n_differs = s_cv.n_differs;
    s_test.n_changed = s_cv.n_changed;
    s_test.n_used = s_cv.n_used;
    s_test.chars = s_cv.chars;
    s_test.zoom_px = s_cv.zoom_px;
    s_test.hover = s_cv.hover;
    s_test.export_open = s_cv.export_open;
#else
    (void)notice;
#endif
}

extern "C" bool cg_view_ui_frozen(void)
{
    /* okno se od minulého snímku nekreslilo: zavření zmrazení zruší ještě před plněním snímku */
    if (s_cv.frozen && cv_closed_since_last_draw()) cg_view_ui_release();
    return s_cv.frozen;
}

extern "C" st_CG_VIEW_OPTS *cg_view_ui_opts(void)
{
    cv_init_once();
    return &s_cv.opts;
}

extern "C" void cg_view_ui_release(void)
{
    cv_tex_release(&s_cv.tex); /* vynuluje i příznak selhání: po dalším otevření zkusit texturu znovu */
    s_cv.sheet_valid = false;
    cv_screen_release();
    s_cv.frozen = false; /* zavření okna zmrazení ruší */
    cv_history_reset();
    /* tažení na plátně skončí: rozpracovaný tah se zapíše a vznikne krok undo */
    cv_edit_end_drag();
    cv_text_finish();
    /* obsah načítaného souboru a textura náhledu se uvolní */
    cv_files_reset();
    /* potvrzení nabídky CG-ROM se zavřením okna ruší */
    cv_rom_reset();
}

#ifdef MZTEST_HEADLESS
extern "C" const st_CG_VIEW_UI_TEST *cg_view_ui_test_state(void)
{
    return &s_test;
}

extern "C" void cg_view_ui_test_set_cmp_ref(int ref)
{
    s_cv.cmp_ref = ref;
}

extern "C" void cg_view_ui_test_reset(void)
{
    memset(&s_cv, 0, sizeof(s_cv));
    memset(&s_test, 0, sizeof(s_test));
    cv_edit_reset();
    cv_text_reset();
    cv_files_reset();
    cv_rom_reset();
    cv_screen_reset();
    cv_opts_default(&s_cv.opts);
    s_cv.exp_scale = 2;
    s_cv.hover = -1;
    s_test.hover = -1;
    s_test.sel_first = -1;
}

extern "C" uint8_t *cg_view_ui_test_export_png(const st_CG_SNAPSHOT *snap, bool selection, unsigned scale, bool grid, size_t *len)
{
    cv_opts_sanitize(&s_cv.opts, snap);
    return cv_export_encode(snap, selection, scale, grid, len);
}
#endif

#endif /* defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS) */
