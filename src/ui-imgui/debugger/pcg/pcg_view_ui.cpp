/**
 * @file   pcg_view_ui.cpp
 * @brief  Tělo okna PCG Editor: prohlížeč znaků PCG MZ-1500 kreslený ze snímku stavu (viz pcg_view_ui.h).
 *
 * Okno nástroje `###pcg_editor` se záložkou Characters: arch všech 1024 znaků
 * v barvách stroje vlevo, karty výběru, palety a údajů o znaku vpravo,
 * dvouřadá lišta nahoře a stavový řádek dole. Dekódování dělá čistý modul
 * mz1500_pcg_view.c; tělo stav stroje nečte ani nemění (snímek mu dává
 * lepidlo pcg_window.cpp, v testech test).
 *
 * Rozvržení archu je šířka a nejvýš 16 úseků kódů s vlastním pravidlem bloku
 * (panel Layout); pro kreslení a dotazy se sestaví do tabulek pozice <-> kód
 * a arch drží poslední platné sestavení, dokud nové nejde sestavit.
 *
 * Arch se kreslí z bufferu RGBA modulu jako jedna textura OpenGL (filtr
 * GL_NEAREST), přegenerovaná jen při změně obsahu (otisk rovin, barev,
 * rozvržení a pohledu). Mřížka, zvýraznění, výběr a hlavičky os se kreslí
 * přes ImDrawList nad texturou. Zoom je v celých bodech obrazovky na bod
 * znaku, nezávisle na měřítku UI.
 *
 * Celý obsah souboru je pod `#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)`:
 * soubory z `src/ui-imgui/debugger/pcg/` se globem překládají do všech binárek
 * a mimo MZ-1500 tělo potřeba není; testy se překládají s MZARCH=800
 * a MZTEST_HEADLESS. V testech se textura nevytváří (bez kontextu GL), arch
 * je jen vyhrazená plocha s obsluhou myši.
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

#if (MZARCH == 1500) || defined(MZTEST_HEADLESS)

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

#include <glib.h>
#include <glib/gstdio.h>

#ifndef MZTEST_HEADLESS
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include "libs/igfd/ImGuiFileDialog.h"
#include "ui-imgui/filechooser/imgui_filechooser.h"
#endif

#include "emulator/debugger/png_encode.h"

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"
#include "ui-imgui/debugger/pcg/pcg_view_ui.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
extern "C" {
#include "emulator/debugger/dbgapi_regions.h"
}
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
#endif

/* ================================================================
 * Konstanty
 * ================================================================ */

/** @brief Výchozí šířka okna v logických px. */
#define PCG_WIN_W 1280.0f
/** @brief Výchozí výška okna v logických px. */
#define PCG_WIN_H 800.0f
/** @brief Nejmenší šířka okna v logických px. */
#define PCG_WIN_MIN_W 880.0f
/** @brief Nejmenší výška okna v logických px. */
#define PCG_WIN_MIN_H 560.0f
/** @brief Šířka pravého sloupce karet v logických px. */
#define PCG_RIGHT_W 360.0f
/** @brief Vnitřní okraj karty archu v logických px. */
#define PCG_SHEET_PAD 8.0f
/** @brief Největší zoom, který volba Fit použije (ochrana proti obřím bodům u úzkých archů). */
#define PCG_FIT_ZOOM_MAX 16
/** @brief Průhlednost černé, kterou se tlumí nepoužité znaky (55 % = zůstane 45 % jasu). */
#define PCG_DIM_ALPHA 0x8C
/** @brief Barva okraje mřížky mezi znaky (jemná linka, hodnota UI_COL_RAISED). */
#define PCG_GRID_COL UI_COL_RAISED
/** @brief Barva silnější linky mezi bloky seskupení (hodnota UI_COL_BORDER_STRONG). */
#define PCG_GRID_BLOCK_COL UI_COL_BORDER_STRONG
/** @brief Alfa čáry hranice úseků (akcentní barva se sníženou průhledností, 0 až 255). */
#define PCG_SECTION_LINE_ALPHA 0xA0

/* ================================================================
 * Stav těla
 * ================================================================ */

/**
 * @brief Stav těla okna (jediná instance).
 *
 * Výběr je obdélník **pozic** archu mezi kotvou (`anc_*`) a kurzorem (`cur_*`), včetně
 * obou; kurzor je "aktivní znak" (karty a klávesnice). Při změně rozvržení se kotva
 * i kurzor přesunou na pozici znaku, který byl pod kurzorem.
 *
 * Invarianty: `n_defined`, `n_used`, `n_changed` odpovídají polím `flags` a `changed_hold`
 * z posledního nezmrazeného snímku; `prev_valid == false` znamená, že `prev` ještě nemá
 * kopii; `sheet_valid == false` vynutí nové vykreslení archu do textury.
 */
typedef struct st_PCG_VIEW_UI {
    st_PCG_VIEW_OPTS opts;                              /**< volby ukládané do INI */
    bool frozen;                                        /**< zmrazení pohledu */
    uint8_t flags[MZ1500_PCG_CHARS];                    /**< příznaky PCG_VIEW_F_* z posledního snímku */
    uint16_t use_count[MZ1500_PCG_CHARS];               /**< počet buněk obrazovky se znakem */
    uint8_t changed_hold[MZ1500_PCG_CHARS];             /**< zbývající snímky značky změny (dohasínání) */
    uint8_t prev[3][MZ1500_PCG_PLANE_SIZE];             /**< roviny z minulého snímku (pro CHANGED) */
    bool prev_valid;                                    /**< `prev` obsahuje kopii */
    unsigned n_defined, n_used, n_changed;              /**< počty pro stavový řádek */
    unsigned anc_c, anc_r;                              /**< kotva výběru (pozice) */
    unsigned cur_c, cur_r;                              /**< kurzor výběru (pozice aktivního znaku) */
    st_PCG_VIEW_LAYOUT lay;                             /**< upravované rozvržení (úseky z panelu Layout; šířka z `opts.layout_width`) */
    int group_seen;                                     /**< hodnota `opts.layout_group`, která odpovídá `lay` (jiná = změněná zvenku) */
    char lay_msg[160];                                  /**< vysvětlení posledního nepřijatého zápisu From v panelu (prázdné = nic) */
    char sug_msg[384];                                  /**< zpráva o posledním návrhu pravidla z obrazovky (prázdná = nic; platí do zavření panelu) */
    int sug_result;                                     /**< výsledek posledního návrhu: 0 žádný, 1 povedl se (zelená zpráva), 2 nepovedl */
    int from_edit_idx;                                  /**< řádek tabulky Sections, jehož pole From se upravuje (-1 = žádný) */
    unsigned from_edit_val;                             /**< rozepsaná hodnota pole From; převezme se po dokončení úpravy */
    st_PCG_VIEW_LAYOUT arr_lay;                         /**< rozvržení, ze kterého je sestavené `s_arr_buf[s_arr_cur]` */
    bool lay_error;                                     /**< poslední požadované rozvržení nešlo sestavit (arch drží poslední platné) */
    st_PCG_VIEW_LAYOUT fail_lay;                        /**< rozvržení, které naposledy nešlo sestavit (platí při `lay_error`) */
    bool scroll_req;                                    /**< při příštím kreslení odrolovat arch ke kurzoru */
    bool zoom_anchor;                                   /**< po změně zvětšení Ctrl + kolečkem: při příštím kreslení srovnat rolování podle kotvy */
    float zoom_anchor_u, zoom_anchor_v;                 /**< kotva: bod archu pod kurzorem ve znacích (sloupec, řádek, i zlomek) */
    float zoom_anchor_vx, zoom_anchor_vy;               /**< kotva: poloha kurzoru ve viditelné ploše karty archu (px od levého horního rohu okna) */
    uint32_t sheet_hash;                                /**< otisk obsahu textury archu */
    bool sheet_valid;                                   /**< textura odpovídá `sheet_hash` */
    unsigned tex;                                       /**< textura OpenGL archu (GLuint), 0 = není */
    unsigned tex_w, tex_h;                              /**< rozměr textury v bodech */
    bool tex_failed;                                    /**< glGenTextures() selhalo; arch se nekreslí (nuluje pcg_view_ui_release()) */
    bool sheet_overflow;                                /**< rozvržení by přesáhlo buffer archu; arch se nekreslí (pojistka) */
    bool win_focus_req;                                 /**< pcg_view_ui_focus_char(): při příštím kreslení přenést okno do popředí s fokusem */
    bool drawn_before;                                  /**< tělo se už aspoň jednou kreslilo (`last_frame` platí) */
    int last_frame;                                     /**< ImGui::GetFrameCount() posledního kreslení těla */
    int hover_code;                                     /**< znak pod myší, -1 = žádný */
    unsigned hover_c, hover_r;                          /**< pozice pod myší (platí při hover_code >= 0) */
    unsigned visible_rows;                              /**< kolik řádků archu je vidět (krok PgUp / PgDn), aspoň 1 */
    bool focus_char_field;                              /**< při příštím kreslení dát fokus poli Character (Ctrl+G) */
    bool char_edit;                                     /**< pole Character se právě upravuje */
    unsigned char_field_val;                            /**< hodnota upravovaného pole Character */
    float group_w[3];                                   /**< šířka skupin řady 2 lišty z minulého snímku (0 = neznámá) */
    bool focus_req;                                     /**< pcg_view_ui_focus_char(): při příštím kreslení vybrat `focus_req_code` */
    unsigned focus_req_code;                            /**< znak k výběru z pcg_view_ui_focus_char() */
    bool export_req;                                    /**< otevřít dialog Export PNG při příštím kreslení */
    bool export_open;                                   /**< dialog Export PNG je otevřený */
    int exp_what;                                       /**< co exportovat: 0 celý arch, 1 výběr */
    int exp_scale;                                      /**< zvětšení exportu 1 až 8 */
    bool exp_grid;                                      /**< mřížka mezi znaky */
    bool exp_transparent;                               /**< zachovat průhlednost (alfa 0) */
    bool error_open;                                    /**< modál chyby exportu je otevřený */
    char error_text[640];                               /**< text modálu chyby */
    char status_msg[160];                               /**< zpráva o uložení ve stavovém řádku (prázdná = počty) */
    int status_frames;                                  /**< kolik snímků UI ještě ukazovat `status_msg` */
} st_PCG_VIEW_UI;

/** @brief Stav těla. */
static st_PCG_VIEW_UI s_pv;


/**
 * @brief Buffer RGBA archu: (width * 8) x (rows * 8) bodů po 4 bajtech.
 *
 * Zvětšuje se podle skutečného rozměru archu (nejhorší případ 128 x 512 pozic = 16 MB by
 * staticky zbytečně držel paměť); nezmenšuje se.
 */
static std::vector<uint8_t> s_rgba;

/**
 * @brief Dvě sestavená rozvržení (každé asi 130 KB, proto statická): aktuální a místo pro nové.
 *
 * Nové rozvržení se sestaví do druhé položky; když se nepovede, aktuální zůstane beze změny
 * (arch drží poslední platné rozvržení).
 */
static st_PCG_VIEW_ARRANGE s_arr_buf[2];

/** @brief Index aktuálního sestavení v `s_arr_buf`, -1 = zatím žádné. */
static int s_arr_cur = -1;

#ifdef MZTEST_HEADLESS
/** @brief [test] Kopie stavu z posledního kreslení. */
static st_PCG_VIEW_UI_TEST s_test;
#endif

/** @brief Výchozí volby okna. */
static void pv_opts_default(st_PCG_VIEW_OPTS *o)
{
    o->layout_width = PCG_VIEW_DEFAULT_WIDTH;
    o->layout_group = PCG_VIEW_GROUP_NONE;
    o->zoom = PCG_VIEW_ZOOM_FIT_WIDTH;
    o->view = PCG_VIEW_COLOR;
    o->palette_mode = PCG_VIEW_PAL_MACHINE;
    o->hl_used = 0;
    o->hl_changed = 1;
}

/** @brief Výchozí volby dialogu Export PNG (neukládají se). */
static void pv_export_defaults(void)
{
    s_pv.exp_what = 0;
    s_pv.exp_scale = 2;
    s_pv.exp_grid = false;
    s_pv.exp_transparent = false;
}

/** @brief Opraví volby mimo rozsah (např. z ručně upraveného INI) na výchozí hodnoty. */
static void pv_opts_sanitize(st_PCG_VIEW_OPTS *o)
{
    if (o->layout_width < PCG_VIEW_WIDTH_MIN || o->layout_width > PCG_VIEW_WIDTH_MAX) o->layout_width = PCG_VIEW_DEFAULT_WIDTH;
    if (o->layout_group != PCG_VIEW_GROUP_NONE && o->layout_group != PCG_VIEW_GROUP_2X2_ROWS && o->layout_group != PCG_VIEW_GROUP_2X2_COLS)
        o->layout_group = PCG_VIEW_GROUP_NONE;
    if ((o->zoom < PCG_VIEW_ZOOM_FIT || o->zoom > PCG_VIEW_ZOOM_MAX) && o->zoom != PCG_VIEW_ZOOM_FIT_WIDTH) o->zoom = PCG_VIEW_ZOOM_FIT_WIDTH;
    if (o->view < PCG_VIEW_COLOR || o->view > PCG_VIEW_GREEN) o->view = PCG_VIEW_COLOR;
    if (o->palette_mode != PCG_VIEW_PAL_MACHINE && o->palette_mode != PCG_VIEW_PAL_IDENTITY) o->palette_mode = PCG_VIEW_PAL_MACHINE;
    o->hl_used = o->hl_used ? 1 : 0;
    o->hl_changed = o->hl_changed ? 1 : 0;
}

/** @brief Inicializace stavu při prvním použití (statická struktura je nulová). */
static void pv_init_once(void)
{
    static bool done = false;
    if (done) return;
    done = true;
    pv_opts_default(&s_pv.opts);
    pv_export_defaults();
    mz1500_pcg_view_layout_simple(&s_pv.lay, PCG_VIEW_DEFAULT_WIDTH, PCG_VIEW_GROUP_NONE);
    s_pv.group_seen = PCG_VIEW_GROUP_NONE;
    s_pv.from_edit_idx = -1;
    s_pv.hover_code = -1;
}

/**
 * @brief Předvolba prvního úseku pro prvek INI `layout_group` (u CUSTOM NONE).
 * @param l Rozvržení s aspoň jedním úsekem.
 * @return Hodnota en_PCG_VIEW_GROUP mimo CUSTOM.
 */
static int pv_layout_group_of(const st_PCG_VIEW_LAYOUT *l)
{
    const en_PCG_VIEW_GROUP g = l->sec[0].group;
    return (g == PCG_VIEW_GROUP_2X2_ROWS || g == PCG_VIEW_GROUP_2X2_COLS) ? (int)g : (int)PCG_VIEW_GROUP_NONE;
}

/**
 * @brief Srovná upravované rozvržení s volbami a vrátí ho.
 *
 * - Šířka se bere vždy z `opts.layout_width`.
 * - Když `opts.layout_group` někdo za běhu změnil zvenku (test, jiný kód), rozvržení se
 *   nahradí jedním úsekem s touto předvolbou. Načtení INI to nepotřebuje: rozvržení určí
 *   už pcg_view_ui_layout_load_text() a `group_seen` srovná.
 * - `opts.layout_group` se pak nastaví na předvolbu prvního úseku (pro uložení do INI).
 *
 * @pre pv_opts_sanitize() proběhlo.
 * @return Ukazatel na `s_pv.lay`.
 */
static const st_PCG_VIEW_LAYOUT *pv_layout(void)
{
    if (s_pv.opts.layout_group != s_pv.group_seen) {
        mz1500_pcg_view_layout_simple(&s_pv.lay, (unsigned)s_pv.opts.layout_width, (en_PCG_VIEW_GROUP)s_pv.opts.layout_group);
    }
    if (s_pv.lay.nsections < 1 || s_pv.lay.nsections > PCG_VIEW_MAX_SECTIONS) {
        mz1500_pcg_view_layout_simple(&s_pv.lay, (unsigned)s_pv.opts.layout_width, PCG_VIEW_GROUP_NONE);
    }
    s_pv.lay.width = (unsigned)s_pv.opts.layout_width;
    s_pv.opts.layout_group = pv_layout_group_of(&s_pv.lay);
    s_pv.group_seen = s_pv.opts.layout_group;
    return &s_pv.lay;
}

/** @brief Aktuální sestavené rozvržení archu; NULL, dokud se žádné nesestavilo. */
static const st_PCG_VIEW_ARRANGE *pv_arr(void)
{
    return (s_arr_cur >= 0) ? &s_arr_buf[s_arr_cur] : NULL;
}

/* ================================================================
 * Výběr
 * ================================================================ */

/**
 * @brief Normalizovaný obdélník výběru (včetně krajních pozic).
 * @param[out] c0 Levý sloupec.
 * @param[out] r0 Horní řádek.
 * @param[out] c1 Pravý sloupec.
 * @param[out] r1 Dolní řádek.
 */
static void pv_sel_rect(unsigned *c0, unsigned *r0, unsigned *c1, unsigned *r1)
{
    *c0 = s_pv.anc_c < s_pv.cur_c ? s_pv.anc_c : s_pv.cur_c;
    *c1 = s_pv.anc_c < s_pv.cur_c ? s_pv.cur_c : s_pv.anc_c;
    *r0 = s_pv.anc_r < s_pv.cur_r ? s_pv.anc_r : s_pv.cur_r;
    *r1 = s_pv.anc_r < s_pv.cur_r ? s_pv.cur_r : s_pv.anc_r;
}

/**
 * @brief Sestaví rozvržení, když se od minula změnilo, a srovná s ním výběr.
 *
 * Nové rozvržení se sestaví do volné položky `s_arr_buf`; když se sestavit nedá (statická
 * neplatnost nebo víc než 512 řádků), zůstane aktuální sestavení beze změny a nastaví se
 * `lay_error`. Po úspěšné změně se kotva i kurzor výběru přenesou na novou pozici znaku, který
 * byl pod kurzorem (když kurzor stál na prázdném místě, prvního znaku výběru), a arch se k němu
 * odroluje; výběr jen z prázdných míst zůstane na místě. Nakonec se pozice výběru oříznou do
 * archu (nejbližší platná pozice).
 *
 * @param l Požadované rozvržení.
 * @return Aktuální sestavení (po změně nové), NULL jen když se ještě nikdy nic nesestavilo.
 */
static int pv_sel_first_code(const st_PCG_VIEW_ARRANGE *l);

static const st_PCG_VIEW_ARRANGE *pv_arrange_update(const st_PCG_VIEW_LAYOUT *l)
{
    if (s_pv.lay_error && memcmp(l, &s_pv.fail_lay, sizeof(*l)) == 0) {
        /* totéž neplatné rozvržení jako minule: nesestavovat znovu každý snímek */
    } else if (s_arr_cur < 0 || memcmp(l, &s_pv.arr_lay, sizeof(*l)) != 0) {
        const int next = (s_arr_cur == 0) ? 1 : 0;
        if (mz1500_pcg_view_arrange_build(l, &s_arr_buf[next])) {
            const st_PCG_VIEW_ARRANGE *old = pv_arr();
            if (old) {
                /* vybraný znak (pod kurzorem, jinak první znak výběru) zůstane vybraný na své nové pozici;
                 * výběr jen z prázdných míst zůstane na místě a níže se ořízne na nejbližší platnou pozici */
                int code = mz1500_pcg_view_layout_code_at(old, s_pv.cur_c, s_pv.cur_r);
                if (code < 0) code = pv_sel_first_code(old);
                unsigned c = 0, r = 0;
                if (code >= 0 && mz1500_pcg_view_layout_pos_of(&s_arr_buf[next], (unsigned)code, &c, &r)) {
                    s_pv.anc_c = s_pv.cur_c = c;
                    s_pv.anc_r = s_pv.cur_r = r;
                    s_pv.scroll_req = true;
                }
            }
            s_arr_cur = next;
            s_pv.arr_lay = *l;
            s_pv.lay_error = false;
        } else {
            s_pv.lay_error = true;
            s_pv.fail_lay = *l;
        }
    } else {
        s_pv.lay_error = false;
    }

    const st_PCG_VIEW_ARRANGE *a = pv_arr();
    if (!a) return NULL;
    if (s_pv.anc_c >= a->width) s_pv.anc_c = a->width - 1;
    if (s_pv.cur_c >= a->width) s_pv.cur_c = a->width - 1;
    if (s_pv.anc_r >= a->rows) s_pv.anc_r = a->rows - 1;
    if (s_pv.cur_r >= a->rows) s_pv.cur_r = a->rows - 1;
    return a;
}

/* ================================================================
 * Příznaky znaků
 * ================================================================ */

/**
 * @brief Spočítá příznaky znaků ze snímku a obnoví dohasínání značky změny.
 *
 * @param snap Platný snímek.
 * @post `prev` = roviny snímku; počty odpovídají novým příznakům.
 */
static void pv_update_flags(const st_PCG_SNAPSHOT *snap)
{
    mz1500_pcg_view_scan(snap->plane, s_pv.prev_valid ? (const uint8_t(*)[MZ1500_PCG_PLANE_SIZE])s_pv.prev : NULL,
                         snap->vram_code, snap->vram_hi, s_pv.flags, s_pv.use_count);
    s_pv.n_defined = s_pv.n_used = s_pv.n_changed = 0;
    for (unsigned c = 0; c < MZ1500_PCG_CHARS; c++) {
        if (s_pv.flags[c] & PCG_VIEW_F_CHANGED) {
            s_pv.changed_hold[c] = PCG_VIEW_CHANGED_HOLD_FRAMES;
        } else if (s_pv.changed_hold[c] > 0) {
            s_pv.changed_hold[c]--;
        }
        if (s_pv.flags[c] & PCG_VIEW_F_DEFINED) s_pv.n_defined++;
        if (s_pv.flags[c] & PCG_VIEW_F_USED) s_pv.n_used++;
        if (s_pv.changed_hold[c] > 0) s_pv.n_changed++;
    }
    memcpy(s_pv.prev, snap->plane, sizeof(s_pv.prev));
    s_pv.prev_valid = true;
}

/* ================================================================
 * Textura archu
 * ================================================================ */

/**
 * @brief Otisk FNV-1a 32 bitů, pokračování z dané hodnoty.
 * @param h    Předchozí otisk (začátek 2166136261).
 * @param data Data.
 * @param len  Délka v bajtech.
 * @return Nový otisk.
 */
static uint32_t pv_fnv1a(uint32_t h, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

/**
 * @brief Nahraje buffer RGBA do textury archu (vytvoří nebo znovu vytvoří ji při změně rozměru).
 *
 * V testech (MZTEST_HEADLESS) prázdná: testy nemají kontext GL.
 *
 * @param rgba Těsné řádky, 4 bajty na bod R, G, B, A.
 * @param w    Šířka v bodech.
 * @param h    Výška v bodech.
 * @post Při úspěchu `s_pv.tex != 0`, `tex_w == w`, `tex_h == h`; při selhání glGenTextures()
 *       `tex_failed == true` a arch se dál nekreslí (bez opakování pokusu).
 */
static void pv_texture_upload(const uint8_t *rgba, unsigned w, unsigned h)
{
#ifdef MZTEST_HEADLESS
    (void)rgba;
    (void)w;
    (void)h;
#else
    if (s_pv.tex_failed) return;
    GLuint tex = (GLuint)s_pv.tex;
    if (tex && (s_pv.tex_w != w || s_pv.tex_h != h)) {
        glDeleteTextures(1, &tex);
        tex = 0;
        s_pv.tex = 0;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (!tex) {
        glGenTextures(1, &tex);
        if (!tex) {
            s_pv.tex_failed = true;
            return;
        }
        glBindTexture(GL_TEXTURE_2D, tex);
        /* body znaků ostré při zvětšení i zmenšení */
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        glBindTexture(GL_TEXTURE_2D, 0);
        s_pv.tex = (unsigned)tex;
        s_pv.tex_w = w;
        s_pv.tex_h = h;
    } else {
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)w, (GLsizei)h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
#endif
}

/**
 * @brief Vykreslí arch do bufferu a textury, když se od minula změnil obsah.
 * Buffer `s_rgba` se zvětší podle rozměru archu (nedostatek paměti hlásí std::vector výjimkou
 * std::bad_alloc, kterou okna debuggeru nikde neošetřují). Pojistka: když rozměr archu
 * přesahuje @ref PCG_VIEW_SHEET_MAX_PX (sestavení to nedovolí), arch se nekreslí a do stderr
 * jde jednou zpráva.
 *
 * @param snap   Platný snímek.
 * @param a      Sestavené rozvržení.
 * @param colors Barvy indexů.
 */
static void pv_sheet_update(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *a, const uint8_t colors[8][4])
{
    uint32_t h = 2166136261u;
    h = pv_fnv1a(h, snap->plane, sizeof(snap->plane));
    h = pv_fnv1a(h, colors, 8 * 4);
    h = pv_fnv1a(h, &a->width, sizeof(a->width));
    h = pv_fnv1a(h, &a->rows, sizeof(a->rows));
    h = pv_fnv1a(h, a->pos_of, sizeof(a->pos_of)); /* s šířkou určuje celé rozvržení */
    h = pv_fnv1a(h, &s_pv.opts.view, sizeof(s_pv.opts.view));
    if (s_pv.sheet_valid && h == s_pv.sheet_hash && (s_pv.tex || s_pv.tex_failed)) return;

    const unsigned rows = mz1500_pcg_view_layout_rows(a);
    const unsigned w = a->width * 8u;
    const unsigned hpx = rows * 8u;
    const size_t need = (size_t)w * hpx * 4u;
    if (w > PCG_VIEW_SHEET_MAX_PX || hpx > PCG_VIEW_SHEET_MAX_PX) {
        /* pojistka: sestavení takový arch nedovolí - arch nekreslit */
        if (!s_pv.sheet_overflow) fprintf(stderr, "PCG Editor: sheet %u x %u characters exceeds the texture limit, not drawn\n", a->width, rows);
        s_pv.sheet_overflow = true;
        s_pv.sheet_valid = false;
        return;
    }
    /* nejvýš 1024 x 4096 bodů = 16 MB */
    if (s_rgba.size() < need) s_rgba.resize(need);
    s_pv.sheet_overflow = false;
    mz1500_pcg_view_render_sheet(snap->plane, a, (en_PCG_VIEW_PLANES)s_pv.opts.view, colors, s_rgba.data(), (size_t)w * 4u);
    pv_texture_upload(s_rgba.data(), w, hpx);
    s_pv.sheet_hash = h;
    s_pv.sheet_valid = true;
}

/* ================================================================
 * Lišta
 * ================================================================ */

/** @brief ID lišty záložek okna. */
#define PCG_TABS_ID "pcg_editor_tabs"

/**
 * @brief Řada 1 lišty: záložky (Screen a Sprites zakázané) a vpravo tlačítka Freeze a Export PNG...
 *
 * Záložky Screen a Sprites zatím nemají obsah; jsou zakázané s bublinou.
 * Aktivní je vždy Characters (žádost o výběr záložky 0 každý snímek, aby se na zakázanou
 * záložku nedalo přejít ani šipkou).
 *
 * @return true = uživatel stiskl Export PNG...
 */
static bool pv_toolbar_row1(void)
{
    const ImVec2 row_pos = ImGui::GetCursorScreenPos();
    ui_tabs_request_select(PCG_TABS_ID, 0);
    if (ui_tabs_begin(PCG_TABS_ID)) {
        (void)ui_tab(_L("Characters##pcg_tab_chars"));
        ImGui::BeginDisabled(true);
        (void)ui_tab(_L("Screen##pcg_tab_screen"));
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui_tooltip_show(_("Not available yet"));
        (void)ui_tab(_L("Sprites##pcg_tab_sprites"));
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ui_tooltip_show(_("Not available yet"));
        ImGui::EndDisabled();
        ui_tabs_end();
    }
    const float after_tabs_y = ImGui::GetCursorScreenPos().y;

    /* tlačítka vpravo v řadě záložek */
    ImGui::SetCursorScreenPos(row_pos);
    bool export_pressed = false;
    ui_toolbar_begin("pcg_row1");
    ui_toolbar_right();
    char freeze_label[64];
    snprintf(freeze_label, sizeof(freeze_label), "%s###pcg_freeze", s_pv.frozen ? _("Frozen") : _("Freeze"));
    (void)ui_toolbar_toggle(freeze_label, ICON_LC_SNOWFLAKE, &s_pv.frozen, _("Freeze the view (F)"));
    ui_test_mark("pcg.freeze");
    if (s_pv.frozen) {
        /* jantarový obrys zapnutého zmrazení */
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ui_col(UI_COL_AMBER), ui_px(UI_RADIUS_CONTROL), 0,
                                            ui_border_px());
    }
    export_pressed = ui_toolbar_button(_L("Export PNG...##pcg_export"), ICON_LC_IMAGE_DOWN, true, _("Save the characters as a PNG image"));
    ui_test_mark("pcg.export");
    ui_toolbar_end();
    if (ImGui::GetCursorScreenPos().y < after_tabs_y) ImGui::SetCursorScreenPos(ImVec2(row_pos.x, after_tabs_y));
    return export_pressed;
}

/**
 * @brief Umístí další skupinu řady 2: vedle předchozí, nebo na nový řádek, když se celá nevejde.
 *
 * @param idx   Index skupiny 0 až 2.
 * @param est_w Odhad šířky skupiny v px (použije se, dokud není změřená).
 * @param x_end Pravý okraj obsahu okna v souřadnicích obrazovky.
 * @param prev_max_x Pravý okraj předchozí skupiny (0 = první skupina).
 */
static void pv_group_place(int idx, float est_w, float x_end, float prev_max_x)
{
    if (prev_max_x <= 0.0f) return;
    const float w = s_pv.group_w[idx] > 0.0f ? s_pv.group_w[idx] : est_w;
    const float gap = ui_px(UI_GROUP_GAP);
    if (prev_max_x + gap + w <= x_end) ImGui::SameLine(0.0f, gap);
}

/** @brief Popisek svisle vystředěný na výšku ovládacího prvku (vedlejší barvou). */
static void pv_label_control_h(const char *text)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const float ch = ui_px(UI_CONTROL_H);
    ImGui::GetWindowDrawList()->AddText(ImVec2(p.x, floorf(p.y + (ch - ts.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), text);
    ImGui::Dummy(ImVec2(ceilf(ts.x), ch));
}

/** @brief Největší počet voleb rozbalovacího pole pv_combo_named() (nejvíc má Zoom: Fit, Fit width a 1x až 8x). */
#define PCG_COMBO_MAX_ITEMS 12

/**
 * @brief Rozbalovací pole s pevným seznamem voleb a náhledem "Jméno: volba".
 *
 * @param id     ID prvku.
 * @param fmt    Přeložený formát náhledu s jedním %s.
 * @param items  Přeložené volby.
 * @param count  Počet voleb (nejvýš @ref PCG_COMBO_MAX_ITEMS, další se nezobrazí).
 * @param value  Index zvolené volby; mění se výběrem.
 * @return true = volba se změnila.
 */
static bool pv_combo_named(const char *id, const char *fmt, const char *const *items, int count, int *value)
{
    char previews[PCG_COMBO_MAX_ITEMS][96];
    const char *pv[PCG_COMBO_MAX_ITEMS];
    if (count > PCG_COMBO_MAX_ITEMS) count = PCG_COMBO_MAX_ITEMS;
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
 * @brief Přeložený popis pravidla bloku úseku: "1 x 1", "2 x 2 rows", "2 x 2 columns" nebo "2 x 2 step 16, 1".
 * @param s Úsek.
 * @param[out] buf  Výstup.
 * @param      size Velikost výstupu.
 */
static void pv_rule_text(const st_PCG_VIEW_SECTION *s, char *buf, size_t size)
{
    switch (s->group) {
        case PCG_VIEW_GROUP_2X2_ROWS:
            snprintf(buf, size, "%s", _("2 x 2 rows"));
            break;
        case PCG_VIEW_GROUP_2X2_COLS:
            snprintf(buf, size, "%s", _("2 x 2 columns"));
            break;
        case PCG_VIEW_GROUP_CUSTOM:
            snprintf(buf, size, _("%u x %u step %u, %u"), s->gw, s->gh, s->step_x, s->step_y);
            break;
        case PCG_VIEW_GROUP_NONE:
        default:
            snprintf(buf, size, "%s", _("1 x 1"));
            break;
    }
}

/**
 * @brief Náhled volby Layout: "Layout: 32 wide", "Layout: 32 wide, 2 x 2 rows", "Layout: 32 wide, 2 x 2 step 16, 1"
 *        nebo při více úsecích "Layout: 32 wide, 3 sections".
 * @param[out] buf  Výstup.
 * @param      size Velikost výstupu.
 */
static void pv_layout_preview(char *buf, size_t size)
{
    const st_PCG_VIEW_LAYOUT *l = &s_pv.lay;
    if (l->nsections > 1) {
        snprintf(buf, size, ngettext("Layout: %d wide, %u section", "Layout: %d wide, %u sections", l->nsections), s_pv.opts.layout_width,
                 l->nsections);
    } else if (l->sec[0].group == PCG_VIEW_GROUP_NONE) {
        snprintf(buf, size, _("Layout: %d wide"), s_pv.opts.layout_width);
    } else {
        char rule[64];
        pv_rule_text(&l->sec[0], rule, sizeof(rule));
        snprintf(buf, size, _("Layout: %d wide, %s"), s_pv.opts.layout_width, rule);
    }
}

/** @brief Počet sloupců tabulky Sections (From, Block, W, H, Step right, Step down, koš, návrh z obrazovky). */
#define PCG_SEC_COLS 8

/** @brief Šířka sloupců tabulky Sections v px. */
typedef struct st_PV_SEC_COLS {
    float w[PCG_SEC_COLS]; /**< šířka obsahu sloupce */
    float total;           /**< šířka celé tabulky včetně okrajů buněk */
} st_PV_SEC_COLS;

/**
 * @brief Spočítá stálé šířky sloupců tabulky Sections (nezávisle na obsahu řádků, aby se panel neroztahoval).
 * @param[out] c Šířky.
 * @param block_items Přeložené volby rozbalovací volby Block.
 */
static void pv_sec_cols(st_PV_SEC_COLS *c, const char *const *block_items)
{
    const char *heads[PCG_SEC_COLS] = {_("From"), _("Block"), _("W"), _("H"), _("Step right"), _("Step down"), "", ""};
    /* pole ui_hex_field_prefixed() se 3 číslicemi: "0x" a 3 číslice písmem mono, dva vnitřní okraje a rezerva pole */
    ImGui::PushFont(ui_font_mono(), 0.0f);
    c->w[0] = ImGui::CalcTextSize("0x000").x + 2.0f * ui_px(UI_CONTROL_PAD_X) + ui_px(UI_NUM_FIELD_SLACK);
    ImGui::PopFont();
    c->w[1] = ui_combo_fit_width(block_items, 4);
    c->w[2] = c->w[3] = ui_stepper_width(ui_stepper_field_width(1, PCG_VIEW_BLOCK_W_MAX), NULL);
    c->w[4] = c->w[5] = ui_stepper_width(ui_stepper_field_width(1, PCG_VIEW_STEP_MAX), NULL);
    c->w[6] = c->w[7] = ui_px(UI_CONTROL_H);
    c->total = 0.0f;
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    for (int i = 0; i < PCG_SEC_COLS; i++) {
        const float hw = ImGui::CalcTextSize(heads[i]).x;
        if (c->w[i] < hw) c->w[i] = ceilf(hw);
        c->w[i] = ceilf(c->w[i]);
        c->total += c->w[i] + 2.0f * ui_px(UI_TABLE_CELL_PAD_X);
    }
    ImGui::PopFont();
    c->total += ui_px(4.0f); /* okraje tabulky */
}

/** @brief Značky ui_test_mark() pole From řádků 0 až 3 tabulky Sections (literály, značka ukládá ukazatel). */
static const char *const k_mark_sec_from[4] = {"pcg.sec_from0", "pcg.sec_from1", "pcg.sec_from2", "pcg.sec_from3"};
/** @brief Značky ui_test_mark() rozbalovací volby Block řádků 0 až 3. */
static const char *const k_mark_sec_block[4] = {"pcg.sec_block0", "pcg.sec_block1", "pcg.sec_block2", "pcg.sec_block3"};
/** @brief Značky ui_test_mark() tlačítka koše řádků 0 až 3. */
static const char *const k_mark_sec_del[4] = {"pcg.sec_del0", "pcg.sec_del1", "pcg.sec_del2", "pcg.sec_del3"};
/** @brief Značky ui_test_mark() tlačítka návrhu pravidla z obrazovky řádků 0 až 3. */
static const char *const k_mark_sec_suggest[4] = {"pcg.sec_suggest0", "pcg.sec_suggest1", "pcg.sec_suggest2", "pcg.sec_suggest3"};
/** @brief Značky ui_test_mark() voleb otevřené rozbalovací volby Block (otevřená je vždy nejvýš jedna). */
static const char *const k_mark_blk_item[4] = {"pcg.blk_item0", "pcg.blk_item1", "pcg.blk_item2", "pcg.blk_item3"};

/**
 * @brief Kam se přidá nový úsek: u prvního kódu výběru, když leží v úseku dál než jeho začátek; jinak v polovině posledního úseku.
 *
 * @param a Sestavené rozvržení (výběr je v jeho pozicích).
 * @param[out] split Index úseku, který se rozdělí (nový úsek bude za ním a převezme jeho pravidlo).
 * @param[out] from  Začátek nového úseku.
 * @return false = úsek přidat nejde (16 úseků, nebo poslední úsek má jen jeden kód a výběr nepomůže).
 */
static bool pv_section_add_target(const st_PCG_VIEW_ARRANGE *a, unsigned *split, unsigned *from);

static int pv_sel_first_code(const st_PCG_VIEW_ARRANGE *l);

/** @brief Stav upravovaného rozvržení (pv_layout_error()). */
enum en_PV_LAYOUT_ERROR {
    PV_LAYOUT_OK = 0,   /**< rozvržení je sestavené a platí */
    PV_LAYOUT_TOO_WIDE, /**< blok některého úseku je širší než arch */
    PV_LAYOUT_TOO_TALL  /**< arch by měl víc než 512 řádků (nebo jiná neplatnost, kterou panel nedovolí) */
};

/**
 * @brief Proč upravované rozvržení neplatí (arch pak drží poslední platné).
 * @return Hodnota en_PV_LAYOUT_ERROR.
 */
static int pv_layout_error(void)
{
    for (unsigned i = 0; i < s_pv.lay.nsections && i < PCG_VIEW_MAX_SECTIONS; i++) {
        unsigned gw, gh, sx, sy;
        mz1500_pcg_view_section_rule(&s_pv.lay.sec[i], &gw, &gh, &sx, &sy);
        if (gw > (unsigned)s_pv.opts.layout_width) return PV_LAYOUT_TOO_WIDE;
    }
    return s_pv.lay_error ? PV_LAYOUT_TOO_TALL : PV_LAYOUT_OK;
}

/** @brief Zahodí zprávu o návrhu pravidla (po změně úseků, která ji zneplatní: Add section, Reset, koš, Block). */
static void pv_sug_clear(void)
{
    s_pv.sug_msg[0] = 0;
    s_pv.sug_result = 0;
}

/**
 * @brief Připojí ke zprávě návrhu mezeru a text (když se vejde).
 * @param text Přeložený text.
 */
static void pv_sug_append(const char *text)
{
    const size_t n = strlen(s_pv.sug_msg);
    if (n + 1u < sizeof(s_pv.sug_msg)) snprintf(s_pv.sug_msg + n, sizeof(s_pv.sug_msg) - n, " %s", text);
}

/**
 * @brief Vloží do upravovaného rozvržení úsek na index @p k (následující úseky se posunou).
 * @param k Index nového úseku (1 až nsections).
 * @param s Nový úsek.
 * @pre `s_pv.lay.nsections < PCG_VIEW_MAX_SECTIONS`; `s->from` leží mezi začátky sousedních úseků.
 */
static void pv_section_insert(unsigned k, const st_PCG_VIEW_SECTION *s)
{
    st_PCG_VIEW_LAYOUT *lay = &s_pv.lay;
    for (unsigned j = lay->nsections; j > k; j--) lay->sec[j] = lay->sec[j - 1u];
    lay->sec[k] = *s;
    lay->nsections++;
}

/**
 * @brief Navrhne pravidlo úseku z obrazovky snímku a nastaví ho (tlačítko návrhu v tabulce Sections).
 *
 * Volá mz1500_pcg_view_suggest_rule() pro kódy úseku nad VRAM snímku (při zmrazení je to zmrazený
 * snímek, jiný tělo nedostává). Při úspěchu se ze struktury (kódy `code_min` až `code_max` návrhu)
 * udělá vlastní úsek: když `code_min` > začátek úseku, vloží se úsek od `code_min` (část před
 * strukturou si nechá původní pravidlo); když `code_max + 1` < konec úseku, vloží se za strukturu
 * úsek od `code_max + 1` s původním pravidlem. Kdyby úseků bylo víc než
 * @ref PCG_VIEW_MAX_SECTIONS, úsek se nerozdělí, návrh platí pro celý úsek a zpráva to řekne
 * (bez rozsahu struktury). Úsek se strukturou dostane předvolbu, když se s ní návrh shoduje ve
 * všech čtyřech hodnotách (1 x 1, 2 x 2 rows, 2 x 2 columns), jinak Custom s navrženými hodnotami;
 * blok širší než arch změní šířku archu na nejmenší z 16, 32, 40, která blok pojme, jinak na šířku
 * bloku (pojistka: dnes nedosažitelné, obrazovka má 40 sloupců). Při neúspěchu (i neplatný
 * snímek) se nic nemění. Výsledek popisuje `s_pv.sug_msg`.
 *
 * @param snap Snímek stavu; nesmí být NULL.
 * @param i    Index úseku (< `s_pv.lay.nsections`).
 * @post `s_pv.sug_result` je 1 (nastaveno) nebo 2 (nic se nezměnilo); `s_pv.lay_msg` je prázdné.
 */
static void pv_section_suggest(const st_PCG_SNAPSHOT *snap, unsigned i)
{
    st_PCG_VIEW_LAYOUT *lay = &s_pv.lay;
    const unsigned from = lay->sec[i].from;
    const unsigned to = (i + 1u < lay->nsections) ? lay->sec[i + 1u].from : (unsigned)MZ1500_PCG_CHARS;
    st_PCG_VIEW_SUGGEST sg;
    s_pv.lay_msg[0] = 0;
    if (!snap->valid || !mz1500_pcg_view_suggest_rule(snap->vram_code, snap->vram_hi, from, to, &sg)) {
        s_pv.sug_result = 2;
        snprintf(s_pv.sug_msg, sizeof(s_pv.sug_msg), "%s", _("Nothing on the screen to learn from in this section."));
        return;
    }

    /* vyčlenění struktury do vlastního úseku (jen když se nové úseky vejdou) */
    const bool split_before = sg.code_min > from;
    const bool split_after = sg.code_max + 1u < to;
    const unsigned need = (split_before ? 1u : 0u) + (split_after ? 1u : 0u);
    const bool no_room = need > 0u && lay->nsections + need > PCG_VIEW_MAX_SECTIONS;
    if (!no_room) {
        const st_PCG_VIEW_SECTION orig = lay->sec[i];
        if (split_before) {
            st_PCG_VIEW_SECTION ns = orig;
            ns.from = sg.code_min;
            pv_section_insert(i + 1u, &ns);
            i++;
        }
        if (split_after) {
            st_PCG_VIEW_SECTION ns = orig;
            ns.from = sg.code_max + 1u;
            pv_section_insert(i + 1u, &ns);
        }
    }
    st_PCG_VIEW_SECTION *s = &lay->sec[i];

    /* předvolba, když se s ní návrh shoduje, jinak Custom */
    static const en_PCG_VIEW_GROUP k_presets[3] = {PCG_VIEW_GROUP_NONE, PCG_VIEW_GROUP_2X2_ROWS, PCG_VIEW_GROUP_2X2_COLS};
    s->group = PCG_VIEW_GROUP_CUSTOM;
    for (int k = 0; k < 3; k++) {
        st_PCG_VIEW_SECTION p = *s;
        p.group = k_presets[k];
        unsigned gw, gh, sx, sy;
        mz1500_pcg_view_section_rule(&p, &gw, &gh, &sx, &sy);
        if (gw == sg.gw && gh == sg.gh && sx == sg.step_x && sy == sg.step_y) {
            s->group = k_presets[k];
            break;
        }
    }
    if (s->group == PCG_VIEW_GROUP_CUSTOM) {
        s->gw = sg.gw, s->gh = sg.gh, s->step_x = sg.step_x, s->step_y = sg.step_y;
    } else {
        mz1500_pcg_view_section_rule(s, &s->gw, &s->gh, &s->step_x, &s->step_y);
    }

    char rule[64];
    pv_rule_text(s, rule, sizeof(rule));
    const unsigned pairs = sg.samples_x + sg.samples_y;
    if (no_room) {
        /* pravidlo platí pro celý úsek: rozsah struktury by zprávu mátl */
        snprintf(s_pv.sug_msg, sizeof(s_pv.sug_msg), ngettext("Suggested %s from %u cell pair.", "Suggested %s from %u cell pairs.", pairs), rule,
                 pairs);
        pv_sug_append(_("No room for more sections, rule applied to the whole section."));
    } else {
        snprintf(s_pv.sug_msg, sizeof(s_pv.sug_msg),
                 ngettext("Suggested %s for 0x%03X - 0x%03X from %u cell pair.", "Suggested %s for 0x%03X - 0x%03X from %u cell pairs.", pairs),
                 rule, sg.code_min, sg.code_max, pairs);
    }

    /* blok širší než arch: nejmenší z pevných šířek, která ho pojme, jinak šířka bloku */
    if (sg.gw > (unsigned)s_pv.opts.layout_width) {
        static const unsigned k_widths[3] = {16, 32, 40};
        /* dnes se nepoužije (obrazovka má 40 sloupců, gw <= 40); pojistka pro případnou širší obrazovku */
        unsigned w = sg.gw;
        for (int k = 0; k < 3; k++) {
            if (k_widths[k] >= sg.gw) {
                w = k_widths[k];
                break;
            }
        }
        s_pv.opts.layout_width = (int)w;
        char t[96];
        snprintf(t, sizeof(t), _("Sheet width changed to %u."), w);
        pv_sug_append(t);
    }
    s_pv.sug_result = 1;
}

/** @brief Kolik řádků tabulky Sections je vidět bez rolování. */
#define PCG_SEC_VISIBLE_ROWS 8u

/**
 * @brief Pole Layout: vyskakovací panel se šířkou archu (16, 32, 40, Custom 2 až 128) a tabulkou úseků.
 *
 * Tabulka Sections má řádek na úsek: From (první úsek jen text 0x000), Block (1 x 1, 2 x 2 rows,
 * 2 x 2 columns, Custom), u Custom čtyři číselná pole W (1 až 64), H (1 až 32), Step right,
 * Step down (1 až 1023), koš (ne u prvního úseku) a tlačítko návrhu pravidla z obrazovky
 * (pv_section_suggest(); zelená zpráva o úspěchu, jinak vedlejší barvou zpráva o neúspěchu pod
 * tabulkou; zpráva platí do zavření panelu nebo do změny úseků přes Add section, Reset, koš
 * nebo Block). Pod tabulkou Add section a Reset. Zápis From, který by
 * porušil pořadí úseků, se
 * nepřijme (pod tabulkou krátké vysvětlení). Blok širší než arch a rozvržení přes 512 řádků
 * ukáže červený text; arch zůstává v posledním platném rozvržení. Šířka panelu nezávisí na
 * obsahu tabulky; při mnoha úsecích se tabulka roluje.
 *
 * @param snap Snímek stavu (obrazovka pro návrh pravidla); nesmí být NULL.
 * @param a    Aktuální sestavené rozvržení (výběr pro Add section).
 */
static void pv_layout_combo(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *a)
{
    char preview[96];
    pv_layout_preview(preview, sizeof(preview));
    char sample[96];
    snprintf(sample, sizeof(sample), _("Layout: %d wide, %s"), 128, _("2 x 2 columns"));
    const char *samples[2] = {preview, sample};
    ImGui::SetNextItemWidth(ui_combo_fit_width(samples, 2));
    /* panel není seznam voleb: bez meze výšky rolety podle počtu položek (BeginCombo jinak omezí výšku na 8 řádků
     * a tlačítka pod tabulkou by se odrolovala); BeginCombo omezení převezme jen pro svou roletu */
    ImGui::SetNextWindowSizeConstraints(ImVec2(0.0f, 0.0f), ImVec2(FLT_MAX, FLT_MAX));
    const bool open = ui_combo_begin("##pcg_layout", preview);
    if (!open) {
        ui_test_mark("pcg.layout"); /* jen zavřené pole: po otevření je poslední položkou roleta */
        s_pv.lay_msg[0] = 0;      /* vysvětlení platí jen do zavření panelu */
        pv_sug_clear();           /* zpráva návrhu také */
        s_pv.from_edit_idx = -1;  /* úprava From nedokončená při zavření panelu se zahodí */
        return;
    }

    ImGui::TextUnformatted(_("Width"));
    static const int k_widths[3] = {16, 32, 40};
    const char *wl[4] = {"16", "32", "40", _("Custom")};
    int wsel = 3;
    for (int i = 0; i < 3; i++)
        if (s_pv.opts.layout_width == k_widths[i]) wsel = i;
    /** @brief Uživatel zvolil Custom, i když šířka zatím odpovídá jedné z pevných voleb (jen UI vlákno). */
    static bool s_custom = false;
    if (wsel != 3) s_custom = false;
    int shown = s_custom ? 3 : wsel;
    if (ui_segmented("##pcg_layout_width", wl, 4, &shown)) {
        if (shown < 3) {
            s_pv.opts.layout_width = k_widths[shown];
            s_custom = false;
        } else {
            s_custom = true;
        }
    }
    if (shown == 3 || wsel == 3) {
        int w = s_pv.opts.layout_width;
        if (ui_stepper_int("##pcg_layout_custom", &w, PCG_VIEW_WIDTH_MIN, PCG_VIEW_WIDTH_MAX, 1, "2 - 128")) s_pv.opts.layout_width = w;
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(_("Sections"));

    st_PCG_VIEW_LAYOUT *lay = &s_pv.lay;
    const char *block_items[4] = {_("1 x 1"), _("2 x 2 rows"), _("2 x 2 columns"), _("Custom")};
    st_PV_SEC_COLS cols;
    pv_sec_cols(&cols, block_items);
    /* tabulka v podřízeném okně stálé šířky; nad PCG_SEC_VISIBLE_ROWS řádků se roluje */
    const float row_h = ui_px(UI_TABLE_ROW_H);
    const unsigned vis = lay->nsections < PCG_SEC_VISIBLE_ROWS ? lay->nsections : PCG_SEC_VISIBLE_ROWS;
    const float list_h = ui_px(UI_CONTROL_H) + row_h * (float)vis + ui_px(6.0f);
    const float list_w = cols.total + ImGui::GetStyle().ScrollbarSize;
    int remove_idx = -1;
    int suggest_idx = -1;
    /* NavFlattened: Esc z prvku tabulky zavře panel hned (podřízené okno není zvláštní vrstva navigace) */
    if (ImGui::BeginChild("##pcg_sec_list", ImVec2(list_w, list_h), ImGuiChildFlags_NavFlattened, 0)) {
        if (ui_table_begin("##pcg_sec_table", PCG_SEC_COLS)) {
            const char *heads[PCG_SEC_COLS] = {_("From"), _("Block"), _("W"), _("H"), _("Step right"), _("Step down"), "", ""};
            for (int i = 0; i < PCG_SEC_COLS; i++) ImGui::TableSetupColumn(heads[i], ImGuiTableColumnFlags_WidthFixed, cols.w[i]);
            ui_table_headers();
            for (unsigned i = 0; i < lay->nsections; i++) {
                st_PCG_VIEW_SECTION *s = &lay->sec[i];
                ImGui::PushID((int)i);
                ui_table_row();

                /* From: první úsek vždy 000 */
                ImGui::TableSetColumnIndex(0);
                if (i == 0) {
                    ui_table_text("0x000", true, true);
                } else {
                    /* pole mění hodnotu při každé číslici; ověří a převezme se až po dokončení úpravy,
                     * jinak by se přijala mezilehlá hodnota (při psaní 250 třeba 025) */
                    /* během úpravy dostává pole rozepsanou hodnotu: Esc ji vrátí na hodnotu z doby před
                     * úpravou (s->from) a tím úpravu zahodí */
                    unsigned v = (s_pv.from_edit_idx == (int)i) ? s_pv.from_edit_val : s->from;
                    if (ui_hex_field_prefixed("##pcg_sec_from", &v, 3) || s_pv.from_edit_idx == (int)i) {
                        s_pv.from_edit_idx = (int)i;
                        s_pv.from_edit_val = v;
                    }
                    const bool active = ImGui::IsItemActive();
                    if (i < 4) ui_test_mark(k_mark_sec_from[i]);
                    if (!active && s_pv.from_edit_idx == (int)i) {
                        v = s_pv.from_edit_val;
                        s_pv.from_edit_idx = -1;
                        if (v != s->from) {
                            const bool ok =
                                v < MZ1500_PCG_CHARS && v > lay->sec[i - 1].from && (i + 1 >= lay->nsections || v < lay->sec[i + 1].from);
                            if (ok) {
                                s->from = v;
                                s_pv.lay_msg[0] = 0;
                            } else {
                                snprintf(s_pv.lay_msg, sizeof(s_pv.lay_msg), "%s",
                                         _("A section must start after the previous section and before the next one."));
                            }
                        }
                    }
                }

                /* Block: předvolba nebo Custom */
                ImGui::TableSetColumnIndex(1);
                const int cur = (int)s->group;
                ImGui::SetNextItemWidth(cols.w[1]);
                const bool bopen = ui_combo_begin("##pcg_sec_block", block_items[cur >= 0 && cur < 4 ? cur : 0]);
                if (i < 4 && !bopen) ui_test_mark(k_mark_sec_block[i]);
                if (bopen) {
                    for (int k = 0; k < 4; k++) {
                        ImGui::PushID(k);
                        if (ImGui::Selectable(block_items[k], k == cur) && k != cur) {
                            /* nové pravidlo začíná hodnotami dosavadního (Custom tak navazuje na předvolbu) */
                            unsigned gw, gh, sx, sy;
                            mz1500_pcg_view_section_rule(s, &gw, &gh, &sx, &sy);
                            s->group = (en_PCG_VIEW_GROUP)k;
                            pv_sug_clear();
                            if (s->group == PCG_VIEW_GROUP_CUSTOM) {
                                s->gw = gw, s->gh = gh, s->step_x = sx, s->step_y = sy;
                            } else {
                                mz1500_pcg_view_section_rule(s, &s->gw, &s->gh, &s->step_x, &s->step_y);
                            }
                        }
                        ui_test_mark(k_mark_blk_item[k]);
                        ImGui::PopID();
                    }
                    ui_combo_end();
                }

                /* W, H, Step right, Step down: u Custom pole, jinak hodnoty předvolby vedlejší barvou */
                unsigned rv[4];
                mz1500_pcg_view_section_rule(s, &rv[0], &rv[1], &rv[2], &rv[3]);
                static const char *const k_ids[4] = {"##pcg_sec_w", "##pcg_sec_h", "##pcg_sec_sx", "##pcg_sec_sy"};
                for (int k = 0; k < 4; k++) {
                    ImGui::TableSetColumnIndex(2 + k);
                    if (s->group == PCG_VIEW_GROUP_CUSTOM) {
                        int v = (int)rv[k];
                        static const int k_vmax[4] = {PCG_VIEW_BLOCK_W_MAX, PCG_VIEW_BLOCK_H_MAX, PCG_VIEW_STEP_MAX, PCG_VIEW_STEP_MAX};
                        const int vmax = k_vmax[k];
                        if (ui_stepper_int(k_ids[k], &v, 1, vmax, 1, NULL)) {
                            unsigned *dst[4] = {&s->gw, &s->gh, &s->step_x, &s->step_y};
                            *dst[k] = (unsigned)v;
                        }
                    } else {
                        char t[8];
                        snprintf(t, sizeof(t), "%u", rv[k]);
                        ui_table_text(t, true, true);
                    }
                }

                /* koš */
                ImGui::TableSetColumnIndex(6);
                if (i > 0) {
                    if (ui_tool_icon_button("##pcg_sec_del", ICON_LC_TRASH_2, "x", _("Remove section"))) remove_idx = (int)i;
                    if (i < 4) ui_test_mark(k_mark_sec_del[i]);
                }

                /* návrh pravidla z obrazovky */
                ImGui::TableSetColumnIndex(7);
                if (ui_tool_icon_button("##pcg_sec_suggest", ICON_LC_WAND_SPARKLES, "*", _("Suggest the block rule from the screen"))) suggest_idx = (int)i;
                if (i < 4) ui_test_mark(k_mark_sec_suggest[i]);
                ImGui::PopID();
            }
            ui_table_end();
        }
    }
    ImGui::EndChild();

    if (suggest_idx >= 0 && (unsigned)suggest_idx < lay->nsections) pv_section_suggest(snap, (unsigned)suggest_idx);
    if (remove_idx > 0) {
        /* kódy odebraného úseku připadnou předchozímu úseku */
        for (unsigned i = (unsigned)remove_idx; i + 1 < lay->nsections; i++) lay->sec[i] = lay->sec[i + 1];
        lay->nsections--;
        memset(&lay->sec[lay->nsections], 0, sizeof(lay->sec[0]) * (PCG_VIEW_MAX_SECTIONS - lay->nsections));
        s_pv.lay_msg[0] = 0;
        pv_sug_clear();
    }

    /* Add section, Reset */
    unsigned split = 0, from = 0;
    const bool can_add = pv_section_add_target(a, &split, &from);
    ImGui::BeginDisabled(!can_add);
    if (ui_button(_L("Add section##pcg_sec_add"), UI_BUTTON_DEFAULT) && can_add) {
        for (unsigned i = lay->nsections; i > split + 1; i--) lay->sec[i] = lay->sec[i - 1];
        lay->sec[split + 1] = lay->sec[split];
        lay->sec[split + 1].from = from;
        lay->nsections++;
        s_pv.lay_msg[0] = 0;
        pv_sug_clear();
    }
    ui_test_mark("pcg.sec_add");
    ImGui::EndDisabled();
    ui_tooltip(_("Start a new section at the first selected character"));
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    if (ui_button(_L("Reset##pcg_sec_reset"), UI_BUTTON_DEFAULT)) {
        mz1500_pcg_view_layout_simple(lay, (unsigned)s_pv.opts.layout_width, PCG_VIEW_GROUP_NONE);
        s_pv.lay_msg[0] = 0;
        pv_sug_clear();
    }
    ui_test_mark("pcg.sec_reset");
    ui_tooltip(_("One section with 1 x 1 blocks"));

    /* vysvětlení a chyby pod tabulkou (šířka textu nesmí panel roztáhnout) */
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + list_w);
    if (s_pv.sug_msg[0]) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(s_pv.sug_result == 1 ? UI_COL_GREEN_TEXT : UI_COL_TEXT_SECONDARY));
        ImGui::TextWrapped("%s", s_pv.sug_msg);
        ImGui::PopStyleColor();
    }
    if (s_pv.lay_msg[0]) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
        ImGui::TextWrapped("%s", s_pv.lay_msg);
        ImGui::PopStyleColor();
    }
    const int err = pv_layout_error();
    if (err != PV_LAYOUT_OK) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_RED_TEXT));
        ImGui::TextWrapped("%s", err == PV_LAYOUT_TOO_WIDE ? _("Block is wider than the sheet.") : _("Layout is too tall (more than 512 rows)."));
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    ui_combo_end();
}

static bool pv_section_add_target(const st_PCG_VIEW_ARRANGE *a, unsigned *split, unsigned *from)
{
    const st_PCG_VIEW_LAYOUT *lay = &s_pv.lay;
    if (lay->nsections >= PCG_VIEW_MAX_SECTIONS) return false;
    /* u prvního kódu výběru, když leží v úseku dál než jeho začátek */
    const int code = pv_sel_first_code(a);
    if (code >= 0) {
        const unsigned s = mz1500_pcg_view_layout_section_of(lay, (unsigned)code);
        if ((unsigned)code > lay->sec[s].from) {
            *split = s;
            *from = (unsigned)code;
            return true;
        }
    }
    /* jinak v polovině posledního úseku */
    const unsigned last = lay->nsections - 1;
    const unsigned mid = (lay->sec[last].from + MZ1500_PCG_CHARS) / 2u;
    if (mid <= lay->sec[last].from) return false;
    *split = last;
    *from = mid;
    return true;
}

/**
 * @brief Řada 2 lišty: skupiny (Layout, Zoom), (View, Palette), (Highlight: Used, Changed).
 *
 * Skupina, která se do zbytku řádku celá nevejde, se zalomí na další řádek; nic se neořezává.
 *
 * @param snap Snímek stavu (obrazovka pro návrh pravidla v panelu Layout).
 * @param a    Aktuální sestavené rozvržení (pro Add section v panelu Layout).
 */
static void pv_toolbar_row2(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *a)
{
    const float x_end = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float gap = ui_px(UI_ROW_GAP);

    /* skupina 1: Layout, Zoom */
    ImGui::BeginGroup();
    pv_layout_combo(snap, a);
    ImGui::SameLine(0.0f, gap);
    /* položka nabídky -> hodnota opts.zoom: Fit, Fit width, 1x až 8x */
    const char *zl[PCG_VIEW_ZOOM_MAX + 2] = {_("Fit"), _("Fit width"), "1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};
    int zsel = (s_pv.opts.zoom == PCG_VIEW_ZOOM_FIT) ? 0 : (s_pv.opts.zoom == PCG_VIEW_ZOOM_FIT_WIDTH) ? 1 : s_pv.opts.zoom + 1;
    if (pv_combo_named("##pcg_zoom", _("Zoom: %s"), zl, PCG_VIEW_ZOOM_MAX + 2, &zsel)) {
        s_pv.opts.zoom = (zsel == 0) ? PCG_VIEW_ZOOM_FIT : (zsel == 1) ? PCG_VIEW_ZOOM_FIT_WIDTH : zsel - 1;
    }
    ImGui::EndGroup();
    s_pv.group_w[0] = ImGui::GetItemRectSize().x;
    float prev_max = ImGui::GetItemRectMax().x;

    /* skupina 2: View, Palette */
    pv_group_place(1, ui_px(320.0f), x_end, prev_max);
    ImGui::BeginGroup();
    const char *vl[4] = {_("Color"), _("Blue"), _("Red"), _("Green")};
    (void)pv_combo_named("##pcg_view", _("View: %s"), vl, 4, &s_pv.opts.view);
    ImGui::SameLine(0.0f, gap);
    const char *pl[2] = {_("Machine"), _("Identity")};
    (void)pv_combo_named("##pcg_palette", _("Palette: %s"), pl, 2, &s_pv.opts.palette_mode);
    ImGui::EndGroup();
    s_pv.group_w[1] = ImGui::GetItemRectSize().x;
    prev_max = ImGui::GetItemRectMax().x;

    /* skupina 3: Highlight: Used, Changed */
    pv_group_place(2, ui_px(260.0f), x_end, prev_max);
    ImGui::BeginGroup();
    pv_label_control_h(_("Highlight:"));
    ImGui::SameLine(0.0f, gap);
    bool used = s_pv.opts.hl_used != 0;
    if (ui_checkbox(_L("Used##pcg_hl_used"), &used)) s_pv.opts.hl_used = used ? 1 : 0;
    ui_tooltip(_("Dim characters that no screen cell uses"));
    ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    bool changed = s_pv.opts.hl_changed != 0;
    if (ui_checkbox(_L("Changed##pcg_hl_changed"), &changed)) s_pv.opts.hl_changed = changed ? 1 : 0;
    ui_tooltip(_("Mark characters changed in the last frames"));
    ImGui::EndGroup();
    s_pv.group_w[2] = ImGui::GetItemRectSize().x;
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
}

/* ================================================================
 * Výběr: znak, kopie bajtů, skok do Memory Browseru
 * ================================================================ */

/**
 * @brief Vybere jeden znak a požádá o odrolování archu k němu.
 * @param a    Sestavené rozvržení.
 * @param code Kód znaku (nad 1023 se ořízne).
 */
static void pv_select_code(const st_PCG_VIEW_ARRANGE *a, unsigned code)
{
    if (code >= MZ1500_PCG_CHARS) code = MZ1500_PCG_CHARS - 1;
    unsigned c = 0, r = 0;
    if (mz1500_pcg_view_layout_pos_of(a, code, &c, &r)) {
        s_pv.anc_c = s_pv.cur_c = c;
        s_pv.anc_r = s_pv.cur_r = r;
        s_pv.scroll_req = true;
    }
}

/**
 * @brief Text pro schránku: pro každý znak výběru (po řádcích pozic) řádek "04C: B .. | R .. | G ..".
 * @param snap Platný snímek.
 * @param a    Sestavené rozvržení.
 * @param[out] buf  Výstup (ukončený nulou, při nedostatku místa zkrácený po celých řádcích).
 * @param size Velikost výstupu.
 */
static void pv_bytes_text(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *a, char *buf, size_t size)
{
    static const char k_plane_tag[3] = {'B', 'R', 'G'};
    unsigned c0, r0, c1, r1;
    pv_sel_rect(&c0, &r0, &c1, &r1);
    size_t len = 0;
    buf[0] = 0;
    for (unsigned r = r0; r <= r1; r++) {
        for (unsigned c = c0; c <= c1; c++) {
            const int code = mz1500_pcg_view_layout_code_at(a, c, r);
            if (code < 0) continue;
            char line[128];
            int n = snprintf(line, sizeof(line), "%03X:", (unsigned)code);
            for (int p = 0; p < 3; p++) {
                n += snprintf(line + n, sizeof(line) - (size_t)n, "%s %c", p ? " |" : "", k_plane_tag[p]);
                for (int y = 0; y < 8; y++) n += snprintf(line + n, sizeof(line) - (size_t)n, " %02X", snap->plane[p][code * 8 + y]);
            }
            n += snprintf(line + n, sizeof(line) - (size_t)n, "\n");
            if (len + (size_t)n + 1 > size) return;
            memcpy(buf + len, line, (size_t)n + 1);
            len += (size_t)n;
        }
    }
}

/** @brief Copy bytes: bajty tří rovin všech znaků výběru do schránky. */
static void pv_copy_bytes(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *a)
{
    static char buf[MZ1500_PCG_CHARS * 96];
    pv_bytes_text(snap, a, buf, sizeof(buf));
    ImGui::SetClipboardText(buf);
}

/**
 * @brief Show in Memory Browser: otevře Memory Browser na řádku aktivního znaku.
 *
 * Rovina podle pohledu: Color a Blue = rovina 1 (sub_id 0), Red = 2, Green = 3.
 *
 * @param code Kód aktivního znaku.
 */
static void pv_show_in_membrowser(unsigned code)
{
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
    int plane = 0;
    if (s_pv.opts.view == PCG_VIEW_RED) plane = 1;
    if (s_pv.opts.view == PCG_VIEW_GREEN) plane = 2;
    membrowser_window_show_at(REGION_KIND_PCG_1500, plane, (uint32_t)code * 8u);
#else
    (void)code;
#endif
}

/* ================================================================
 * Arch
 * ================================================================ */

/**
 * @brief Pruh upozornění nad archem (nejvýš jeden, podle pořadí důležitosti).
 * @param snap Snímek.
 * Pruh 3 (paleta stroje má jedinou barvu) jen při paletě Machine a pohledu Color.
 * @return Číslo zobrazeného pruhu: 0 žádný, 1 data nejsou, 2 vrstva PCG vypnutá, 3 paleta jedné barvy.
 */
static int pv_notice(const st_PCG_SNAPSHOT *snap)
{
    if (!snap->valid) {
        (void)ui_notice_bar("pcg_notice", _("PCG data is not available."), NULL, NULL);
        return 1;
    }
    if (!(snap->dmd & 0x01)) {
        (void)ui_notice_bar("pcg_notice", _("PCG layer is off (MZ-700 mode)."), NULL, NULL);
        return 2;
    }
    /* jen v pohledu Color: v pohledu na jednu rovinu se paleta neuplatní */
    if (s_pv.opts.palette_mode == PCG_VIEW_PAL_MACHINE && s_pv.opts.view == PCG_VIEW_COLOR) {
        bool single = true;
        for (int i = 1; i < 8; i++) {
            if ((snap->palette[i] & 7) != (snap->palette[0] & 7)) single = false;
        }
        if (single) {
            if (ui_notice_bar("pcg_notice", _("Machine palette has a single color."), _L("Use Identity##pcg_use_identity"), NULL)) {
                s_pv.opts.palette_mode = PCG_VIEW_PAL_IDENTITY;
            }
            return 3;
        }
    }
    return 0;
}

/**
 * @brief Bublina nad znakem: kód, adresa v okně 0D000h, počet buněk obrazovky.
 * @param code Kód znaku 0 až 1023.
 */
static void pv_char_tooltip(unsigned code)
{
    const unsigned cells = s_pv.use_count[code];
    char addr[48];
    char screen[64];
    snprintf(addr, sizeof(addr), _("Address 0x%04X"), 0xD000u + code * 8u);
    snprintf(screen, sizeof(screen), ngettext("On screen: %u cell", "On screen: %u cells", cells), cells);
    ui_tooltipf("0x%03X (%u)\n%s\n%s", code, code, addr, screen);
}

/**
 * @brief Klávesy archu: šipky (se Shift rozšíření), Home / End, PgUp / PgDn, Ctrl+G, Ctrl+C, F.
 *
 * Volá se jen při fokusu archu. Navigační klávesy si arch přivlastní (SetKeyOwner),
 * aby jimi navigace ImGui nepřesouvala fokus na jiné prvky. Žádná z kláves nekoliduje
 * s globálními zkratkami emulátoru (ty mají Alt, nebo jsou to F10 až F12).
 *
 * @param snap   Platný snímek (Copy bytes).
 * @param l      Sestavené rozvržení.
 * @param rows   Výška archu ve znacích.
 * @param owner  ID plochy archu (vlastník kláves).
 */
static void pv_sheet_keys(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, unsigned rows, ImGuiID owner)
{
    static const ImGuiKey k_nav[] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow,
                                     ImGuiKey_Home,      ImGuiKey_End,        ImGuiKey_PageUp,  ImGuiKey_PageDown};
    for (ImGuiKey k : k_nav) ImGui::SetKeyOwner(k, owner);
    if (ui_popup_was_open_last_frame()) return;

    const ImGuiIO &io = ImGui::GetIO();
    int c = (int)s_pv.cur_c;
    int r = (int)s_pv.cur_r;
    const int page = (int)s_pv.visible_rows;
    bool moved = false;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, ImGuiInputFlags_Repeat, owner)) { c--; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, ImGuiInputFlags_Repeat, owner)) { c++; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, owner)) { r--; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, owner)) { r++; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_Home, ImGuiInputFlags_None, owner)) { c = 0; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_End, ImGuiInputFlags_None, owner)) { c = (int)l->width - 1; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp, ImGuiInputFlags_Repeat, owner)) { r -= page; moved = true; }
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown, ImGuiInputFlags_Repeat, owner)) { r += page; moved = true; }
    if (moved) {
        if (c < 0) c = 0;
        if (c > (int)l->width - 1) c = (int)l->width - 1;
        if (r < 0) r = 0;
        if (r > (int)rows - 1) r = (int)rows - 1;
        s_pv.cur_c = (unsigned)c;
        s_pv.cur_r = (unsigned)r;
        if (!io.KeyShift) {
            s_pv.anc_c = s_pv.cur_c;
            s_pv.anc_r = s_pv.cur_r;
        }
        s_pv.scroll_req = true;
    }

    if (io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_G, false)) {
        s_pv.focus_char_field = true;
        ui_window_key_consume(ImGuiKey_G);
    }
    if (io.KeyCtrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_C, false)) {
        pv_copy_bytes(snap, l);
        ui_window_key_consume(ImGuiKey_C);
    }
    if (!io.KeyCtrl && !io.KeyAlt && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_F, false)) {
        s_pv.frozen = !s_pv.frozen;
        ui_window_key_consume(ImGuiKey_F);
    }
}

/**
 * @brief Karta archu: hlavičky os, textura, mřížka, zvýraznění, výběr, obsluha myši.
 *
 * Zvětšení Fit: arch se vejde celý; Fit width: arch se vejde na šířku a na výšku se roluje (obojí
 * nejvýš @ref PCG_FIT_ZOOM_MAX). Ctrl + kolečko nad archem mění `opts.zoom` o 1 v mezích 1 až
 * @ref PCG_VIEW_ZOOM_MAX (z Fit a Fit width od skutečně použitého zvětšení) a v příštím snímku srovná rolování karty tak, aby bod archu pod
 * kurzorem zůstal pod kurzorem (když to meze rolování dovolí). Kolečko bez Ctrl kartu roluje.
 *
 * @param snap   Platný snímek.
 * @param lay    Rozvržení, ze kterého je @p l sestavené (pravidla úseků pro mřížku a hlavičky).
 * @param l      Sestavené rozvržení.
 * @param colors Barvy indexů.
 * @param size   Rozměr karty (podřízeného okna) v px.
 */
static void pv_sheet(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_LAYOUT *lay, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4],
                     ImVec2 size)
{
    const unsigned rows = mz1500_pcg_view_layout_rows(l);
    const bool grouped = !(lay->nsections == 1 && lay->sec[0].group == PCG_VIEW_GROUP_NONE);

    /* rozměry hlaviček písmem mono */
    ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
    const float hdr_w = ceilf(ImGui::CalcTextSize("000").x) + ui_px(12.0f);
    const float hdr_h = ceilf(ImGui::GetFontSize()) + ui_px(8.0f);
    ImGui::PopFont();
    const float pad = ui_px(PCG_SHEET_PAD);
    const float sb = ImGui::GetStyle().ScrollbarSize;

    /* zoom: celé body obrazovky na bod znaku, nezávisle na měřítku UI */
    int zoom = s_pv.opts.zoom;
    if (zoom == PCG_VIEW_ZOOM_FIT || zoom == PCG_VIEW_ZOOM_FIT_WIDTH) {
        /* Fit: arch se vejde celý; Fit width: jen na šířku (svislý posuvník je započtený), na výšku se roluje */
        const float fx = (size.x - hdr_w - 2.0f * pad - sb) / (float)(l->width * 8u);
        const float fy = (size.y - hdr_h - 2.0f * pad - sb) / (float)(rows * 8u);
        zoom = (int)floorf((zoom == PCG_VIEW_ZOOM_FIT_WIDTH || fx < fy) ? fx : fy);
        if (zoom < 1) zoom = 1;
        if (zoom > PCG_FIT_ZOOM_MAX) zoom = PCG_FIT_ZOOM_MAX;
    }
    const float cell = (float)(zoom * 8);

    pv_sheet_update(snap, l, colors);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0x00, 0x00, 0x00, 0xFF));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    const bool visible = ImGui::BeginChild("##pcg_sheet", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PopStyleColor(2);
    if (visible) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 smin(floorf(origin.x + hdr_w), floorf(origin.y + hdr_h));
        const ImVec2 ssz((float)l->width * cell, (float)rows * cell);
        const ImVec2 smax(smin.x + ssz.x, smin.y + ssz.y);

        /* obsluha myši: plocha archu jako neviditelné tlačítko (funguje i bez textury) */
        ImGui::SetCursorScreenPos(smin);
        ImGui::InvisibleButton("##pcg_sheet_hit", ssz);
        ui_test_mark("pcg.sheet");
        const ImGuiID hit_id = ImGui::GetItemID();
        const bool hit_hovered = ImGui::IsItemHovered();
        const ImVec2 m = ImGui::GetIO().MousePos;
        float fc = floorf((m.x - smin.x) / cell);
        float fr = floorf((m.y - smin.y) / cell);
        if (fc < 0.0f) fc = 0.0f;
        if (fr < 0.0f) fr = 0.0f;
        if (fc > (float)(l->width - 1)) fc = (float)(l->width - 1);
        if (fr > (float)(rows - 1)) fr = (float)(rows - 1);
        const unsigned mc = (unsigned)fc;
        const unsigned mr = (unsigned)fr;
        if (ImGui::IsItemActivated()) {
            if (!ImGui::GetIO().KeyShift) {
                s_pv.anc_c = mc;
                s_pv.anc_r = mr;
            }
            s_pv.cur_c = mc;
            s_pv.cur_r = mr;
        } else if (ImGui::IsItemActive()) {
            s_pv.cur_c = mc;
            s_pv.cur_r = mr;
        }
        s_pv.hover_code = -1;
        if (hit_hovered) {
            s_pv.hover_code = mz1500_pcg_view_layout_code_at(l, mc, mr);
            s_pv.hover_c = mc;
            s_pv.hover_r = mr;
        }

        /* Ctrl + kolečko nad archem: zvětšení o 1 (z Fit od skutečně použitého zvětšení, výsledek je
         * pevná hodnota); bod archu pod kurzorem zůstane pod kurzorem */
        {
            ImGuiIO &io = ImGui::GetIO();
            ImGuiWindow *win = ImGui::GetCurrentWindow();
            if (s_pv.zoom_anchor) {
                /* snímek po změně: arch už má nový rozměr; SetScroll se uplatní při dalším Begin, kdy
                 * ImGui zná nový rozměr obsahu (jinak by rolování ořízl podle starého) */
                const float sx0 = smin.x - win->Pos.x + win->Scroll.x; /* levý okraj archu v obsahu karty */
                const float sy0 = smin.y - win->Pos.y + win->Scroll.y;
                ImGui::SetScrollX(sx0 + s_pv.zoom_anchor_u * cell - s_pv.zoom_anchor_vx);
                ImGui::SetScrollY(sy0 + s_pv.zoom_anchor_v * cell - s_pv.zoom_anchor_vy);
                s_pv.zoom_anchor = false;
            }
            if (hit_hovered && io.KeyCtrl) {
                /* ImGui 1.92.6 s Ctrl kolečkem neroluje (UpdateMouseWheel() při io.KeyCtrl končí);
                 * vlastnictví obou os kolečka je pojistka pro případ, že by se to změnilo (platí od
                 * příštího snímku, drží se, dokud je kurzor nad archem s Ctrl) */
                ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, hit_id);
                ImGui::SetKeyOwner(ImGuiKey_MouseWheelX, hit_id);
                if (io.MouseWheel != 0.0f) {
                    /* nahoru: o 1, při skutečném zvětšení >= 8 (Fit smí až 16) beze změny; dolů: skutečné - 1,
                     * oříznuté na 8; nikdy ne pod 1 */
                    int nz = zoom;
                    if (io.MouseWheel > 0.0f) {
                        if (zoom < PCG_VIEW_ZOOM_MAX) nz = zoom + 1;
                    } else {
                        nz = zoom - 1;
                        if (nz > PCG_VIEW_ZOOM_MAX) nz = PCG_VIEW_ZOOM_MAX;
                        if (nz < 1) nz = 1;
                    }
                    if (nz != zoom && nz != s_pv.opts.zoom) {
                        s_pv.opts.zoom = nz;
                        s_pv.zoom_anchor = true;
                        s_pv.zoom_anchor_u = (m.x - smin.x) / cell;
                        s_pv.zoom_anchor_v = (m.y - smin.y) / cell;
                        s_pv.zoom_anchor_vx = m.x - win->Pos.x;
                        s_pv.zoom_anchor_vy = m.y - win->Pos.y;
                    }
                }
            }
        }

        /* kolik řádků archu je vidět (krok PgUp / PgDn) */
        {
            const float vis_h = ImGui::GetCurrentWindow()->InnerClipRect.GetHeight() - hdr_h;
            const int vr = (int)floorf(vis_h / cell);
            s_pv.visible_rows = vr > 1 ? (unsigned)vr : 1u;
        }

        /* klávesnice při fokusu archu */
        if (ImGui::GetFocusID() == hit_id && ImGui::IsWindowFocused()) pv_sheet_keys(snap, l, rows, hit_id);

        /* textura archu (alfa: průhledné body ukazují černou kartu) */
        if (s_pv.tex && !s_pv.sheet_overflow) {
            dl->AddImage((ImTextureID)(intptr_t)s_pv.tex, smin, smax);
        }

        /* prázdná místa barvou pozadí okna */
        const ImU32 panel = ui_col(UI_COL_PANEL);
        const bool dim = s_pv.opts.hl_used && s_pv.n_used > 0;
        const float tri = (float)(zoom * 3 < 4 ? 4 : zoom * 3);
        for (unsigned r = 0; r < rows; r++) {
            for (unsigned c = 0; c < l->width; c++) {
                const ImVec2 a(smin.x + (float)c * cell, smin.y + (float)r * cell);
                const ImVec2 b(a.x + cell, a.y + cell);
                const int code = mz1500_pcg_view_layout_code_at(l, c, r);
                if (code < 0) {
                    dl->AddRectFilled(a, b, panel);
                    continue;
                }
                if (dim && !(s_pv.flags[code] & PCG_VIEW_F_USED)) {
                    dl->AddRectFilled(a, b, IM_COL32(0x00, 0x00, 0x00, PCG_DIM_ALPHA));
                }
            }
        }

        /* mřížka od 2x: tenká linka mezi znaky, silnější mezi bloky podle pravidla úseku */
        if (zoom >= 2) {
            const ImU32 thin = ui_col(PCG_GRID_COL);
            const ImU32 thick = ui_col(PCG_GRID_BLOCK_COL);
            for (unsigned c = 1; c < l->width; c++) {
                const float x = smin.x + (float)c * cell + 0.5f;
                dl->AddLine(ImVec2(x, smin.y), ImVec2(x, smax.y), thin);
            }
            for (unsigned r = 1; r < rows; r++) {
                const float y = smin.y + (float)r * cell + 0.5f;
                dl->AddLine(ImVec2(smin.x, y), ImVec2(smax.x, y), thin);
            }
            for (unsigned s = 0; s < l->nsections; s++) {
                unsigned gw, gh, sx, sy;
                mz1500_pcg_view_section_rule(&lay->sec[s], &gw, &gh, &sx, &sy);
                if (gw * gh <= 1u) continue; /* 1 x 1: bloky nejsou */
                const unsigned r0 = l->sec_first_row[s];
                const unsigned r1 = (s + 1u < l->nsections) ? l->sec_first_row[s + 1u] : rows;
                const float y0 = smin.y + (float)r0 * cell, y1 = smin.y + (float)r1 * cell;
                const unsigned cmax = (l->width / gw) * gw; /* za posledním celým blokem řady už bloky nejsou */
                for (unsigned c = gw; c <= cmax && c < l->width; c += gw) {
                    const float x = smin.x + (float)c * cell + 0.5f;
                    dl->AddLine(ImVec2(x, y0), ImVec2(x, y1), thick);
                }
                for (unsigned r = r0 + gh; r < r1; r += gh) {
                    const float y = smin.y + (float)r * cell + 0.5f;
                    dl->AddLine(ImVec2(smin.x, y), ImVec2(smin.x + (float)cmax * cell, y), thick);
                }
            }
        }

        /* hranice úseků: vodorovná čára přes celou šířku akcentní barvou se sníženou alfou */
        {
            const ImU32 acc = (ui_col(UI_COL_ACCENT) & ~IM_COL32_A_MASK) | ((ImU32)PCG_SECTION_LINE_ALPHA << IM_COL32_A_SHIFT);
            for (unsigned s = 1; s < l->nsections; s++) {
                const float y = smin.y + (float)l->sec_first_row[s] * cell;
                dl->AddLine(ImVec2(origin.x, y), ImVec2(smax.x, y), acc, 2.0f);
            }
        }

        /* značka změny: jantarový trojúhelník s černým okrajem v pravém horním rohu */
        if (s_pv.opts.hl_changed) {
            const ImU32 amber = ui_col(UI_COL_AMBER);
            for (unsigned r = 0; r < rows; r++) {
                for (unsigned c = 0; c < l->width; c++) {
                    const int code = mz1500_pcg_view_layout_code_at(l, c, r);
                    if (code < 0 || s_pv.changed_hold[code] == 0) continue;
                    const float x1 = smin.x + (float)(c + 1) * cell;
                    const float y0 = smin.y + (float)r * cell;
                    const ImVec2 p0(x1 - tri, y0), p1(x1, y0), p2(x1, y0 + tri);
                    dl->AddTriangleFilled(p0, p1, p2, amber);
                    dl->AddTriangle(p0, p1, p2, IM_COL32(0x00, 0x00, 0x00, 0xFF), 1.0f);
                }
            }
        }

        /* výběr: obrys 2 px akcentní barvou s černou linkou 1 px z obou stran */
        {
            unsigned c0, r0, c1, r1;
            pv_sel_rect(&c0, &r0, &c1, &r1);
            const ImVec2 a(smin.x + (float)c0 * cell, smin.y + (float)r0 * cell);
            const ImVec2 b(smin.x + (float)(c1 + 1) * cell, smin.y + (float)(r1 + 1) * cell);
            const ImU32 black = IM_COL32(0x00, 0x00, 0x00, 0xFF);
            dl->AddRect(ImVec2(a.x - 2.5f, a.y - 2.5f), ImVec2(b.x + 2.5f, b.y + 2.5f), black, 0.0f, 0, 1.0f);
            dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_ACCENT), 0.0f, 0, 2.0f);
            dl->AddRect(ImVec2(a.x + 0.5f, a.y + 0.5f), ImVec2(b.x - 0.5f, b.y - 0.5f), black, 0.0f, 0, 1.0f);
        }

        /* hlavičky os: roh "Hex", přírůstky sloupců (jen při jednom úseku 1 x 1), kód první obsazené pozice řádku */
        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
        const ImU32 hdr_col = ui_col(UI_COL_TEXT_SECONDARY);
        const float fh = ImGui::GetFontSize();
        dl->AddText(ImVec2(origin.x, origin.y + floorf((hdr_h - fh) * 0.5f)), hdr_col, _("Hex"));
        if (!grouped) {
            for (unsigned c = 0; c < l->width; c += 4) {
                char t[8];
                snprintf(t, sizeof(t), "+%02X", c);
                dl->AddText(ImVec2(smin.x + (float)c * cell, origin.y + floorf((hdr_h - fh) * 0.5f)), hdr_col, t);
            }
        }
        const unsigned row_step = (zoom >= 2) ? 1u : 4u;
        for (unsigned r = 0; r < rows; r += row_step) {
            /* kód první obsazené pozice řádku (prázdný řádek bez čísla) */
            int code = -1;
            for (unsigned c = 0; c < l->width && code < 0; c++) code = mz1500_pcg_view_layout_code_at(l, c, r);
            if (code < 0) continue;
            char t[8];
            snprintf(t, sizeof(t), "%03X", (unsigned)code);
            dl->AddText(ImVec2(origin.x, smin.y + (float)r * cell + floorf((cell - fh) * 0.5f)), hdr_col, t);
        }
        ImGui::PopFont();

        /* bublina úseku při najetí na hranici úseku v hlavičkovém sloupci (štítek by zakryl čísla řádků) */
        if (ImGui::IsWindowHovered() && m.x >= origin.x && m.x < smin.x) {
            const float tol = ui_px(4.0f);
            for (unsigned s = 1; s < l->nsections; s++) {
                const float y = smin.y + (float)l->sec_first_row[s] * cell;
                if (fabsf(m.y - y) <= tol) {
                    char rule[64];
                    pv_rule_text(&lay->sec[s], rule, sizeof(rule));
                    ui_tooltipf(_("Section %u of %u: from 0x%03X, %s"), s + 1u, l->nsections, lay->sec[s].from, rule);
                    break;
                }
            }
        }

        /* okraj pod a vpravo od archu */
        ImGui::SetCursorScreenPos(smax);
        ImGui::Dummy(ImVec2(pad, pad));

        /* odrolování ke kurzoru výběru, když není celý vidět */
        if (s_pv.scroll_req) {
            ImGuiWindow *win = ImGui::GetCurrentWindow();
            const ImVec2 a(smin.x + (float)s_pv.cur_c * cell, smin.y + (float)s_pv.cur_r * cell);
            const ImRect cr(a, ImVec2(a.x + cell, a.y + cell));
            if (!win->InnerClipRect.Contains(cr)) {
                ImGui::SetScrollFromPosY(cr.GetCenter().y - win->Pos.y, 0.5f);
                ImGui::SetScrollFromPosX(cr.GetCenter().x - win->Pos.x, 0.5f);
            }
            s_pv.scroll_req = false;
        }

        if (hit_hovered && s_pv.hover_code >= 0) pv_char_tooltip((unsigned)s_pv.hover_code);

#ifdef MZTEST_HEADLESS
        s_test.dim_active = dim;
        s_test.scroll_y = ImGui::GetScrollY();
        s_test.scroll_max_y = ImGui::GetScrollMaxY();
        s_test.scroll_x = ImGui::GetScrollX();
        s_test.cell_px = cell;
        s_test.zoom = zoom;
        s_test.hover_code = s_pv.hover_code;
#endif
    }
    ImGui::EndChild();

    /* zmrazení: jantarový rámeček 2 px kolem karty archu */
    if (s_pv.frozen) {
        const ImVec2 a = ImGui::GetItemRectMin();
        const ImVec2 b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_AMBER), 0.0f, 0, 2.0f);
    }
}

/* ================================================================
 * Pravý sloupec: karty SELECTION, PALETTE, CHARACTER
 * ================================================================ */

/** @brief Velikost náhledu výběru (čtverec) v logických px. */
#define PCG_PREVIEW_SIDE 288.0f
/** @brief Největší strana výběru ve znacích, kterou náhled ještě kreslí. */
#define PCG_PREVIEW_MAX_CHARS 8
/** @brief Nejmenší šířka znaku v náhledu (px), od které se do rohu znaku píše jeho kód. */
#define PCG_PREVIEW_LABEL_MIN_PX 48.0f
/** @brief Největší strana políčka palety v logických px. */
#define PCG_SWATCH_MAX 32.0f

/**
 * @brief Začne kartu pravého sloupce: plocha UI_COL_CARD s okrajem, nadpis verzálkami vlevo a údaj vpravo.
 *
 * @param id      ID podřízeného okna karty.
 * @param caption Přeložený nadpis (na verzálky se převádí při kreslení).
 * @param info    Údaj vpravo v nadpisu (mono); NULL = bez údaje.
 * @return true = obsah karty se má kreslit.
 * @post Volající MUSÍ zavolat pv_card_end() bez ohledu na návratovou hodnotu.
 */
static bool pv_card_begin(const char *id, const char *caption, const char *info)
{
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui_col(UI_COL_CARD));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ui_px(UI_RADIUS_CARD));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui_px2(12.0f, 10.0f));
    const bool vis = ImGui::BeginChild(id, ImVec2(ImGui::GetContentRegionAvail().x, 0.0f),
                                       ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding,
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    if (!vis) return false;

    char upper[64];
    ui_text_upper(upper, (int)sizeof(upper), caption);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::PushFont(ui_font_bold(), UI_FONT_SMALL);
    const ImVec2 ts = ImGui::CalcTextSize(upper);
    dl->AddText(p, ui_col(UI_COL_TEXT_SECONDARY), upper);
    ImGui::PopFont();
    if (info && *info) {
        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
        const ImVec2 is = ImGui::CalcTextSize(info);
        dl->AddText(ImVec2(floorf(p.x + w - is.x), p.y), ui_col(UI_COL_TEXT_SECONDARY), info);
        ImGui::PopFont();
    }
    ImGui::Dummy(ImVec2(w, ceilf(ts.y) + ui_px(UI_ROW_GAP)));
    return true;
}

/** @brief Uzavře kartu z pv_card_begin() a nechá pod ní mezeru. */
static void pv_card_end(void)
{
    ImGui::EndChild();
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP)));
}

/**
 * @brief První znak výběru (po řádcích pozic, bez prázdných míst).
 * @param l Sestavené rozvržení.
 * @return Kód, nebo -1, když výběr obsahuje jen prázdná místa.
 */
static int pv_sel_first_code(const st_PCG_VIEW_ARRANGE *l)
{
    unsigned c0, r0, c1, r1;
    pv_sel_rect(&c0, &r0, &c1, &r1);
    for (unsigned r = r0; r <= r1; r++)
        for (unsigned c = c0; c <= c1; c++) {
            const int code = mz1500_pcg_view_layout_code_at(l, c, r);
            if (code >= 0) return code;
        }
    return -1;
}

/**
 * @brief Karta SELECTION: zvětšený náhled výběru, Copy bytes, Show in Memory Browser.
 *
 * Náhled je čtverec PCG_PREVIEW_SIDE; bod má celý počet px (výběr větší než 1 znak se
 * zmenší na celé násobky). Body s indexem 0 (průhledné) se nekreslí, je pod nimi černá.
 *
 * @param snap   Platný snímek.
 * @param l      Sestavené rozvržení.
 * @param colors Barvy indexů (stejné jako arch).
 */
static void pv_card_selection(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const uint8_t colors[8][4])
{
    unsigned c0, r0, c1, r1;
    pv_sel_rect(&c0, &r0, &c1, &r1);
    const unsigned sw = c1 - c0 + 1, sh = r1 - r0 + 1;
    const int first = pv_sel_first_code(l);
    char info[48];
    if (first >= 0) snprintf(info, sizeof(info), "0x%03X  %u x %u", (unsigned)first, sw, sh);
    else snprintf(info, sizeof(info), "%u x %u", sw, sh);

    if (pv_card_begin("##pcg_card_sel", _("Selection"), info)) {
        const float avail = ImGui::GetContentRegionAvail().x;
        float side = ui_px(PCG_PREVIEW_SIDE);
        if (side > avail) side = floorf(avail);
        const unsigned n = sw > sh ? sw : sh;
        if (n > PCG_PREVIEW_MAX_CHARS) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
            ImGui::TextWrapped("%s", _("Selection is too large to preview."));
            ImGui::PopStyleColor();
        } else {
            float ps = floorf(side / (float)(8u * n));
            if (ps < 1.0f) ps = 1.0f;
            const float cw = ps * 8.0f;
            ImDrawList *dl = ImGui::GetWindowDrawList();
            const ImVec2 p0 = ImGui::GetCursorScreenPos();
            const ImVec2 o(floorf(p0.x + (avail - cw * (float)sw) * 0.5f), p0.y);
            dl->AddRectFilled(o, ImVec2(o.x + cw * (float)sw, o.y + cw * (float)sh), IM_COL32(0x00, 0x00, 0x00, 0xFF));
            uint8_t tmp[8 * 8 * 4];
            for (unsigned r = 0; r < sh; r++) {
                for (unsigned c = 0; c < sw; c++) {
                    const ImVec2 a(o.x + (float)c * cw, o.y + (float)r * cw);
                    const int code = mz1500_pcg_view_layout_code_at(l, c0 + c, r0 + r);
                    if (code < 0) {
                        dl->AddRectFilled(a, ImVec2(a.x + cw, a.y + cw), ui_col(UI_COL_CARD));
                        continue;
                    }
                    mz1500_pcg_view_render_char(snap->plane, (unsigned)code, (en_PCG_VIEW_PLANES)s_pv.opts.view, colors, tmp, 8 * 4);
                    for (unsigned y = 0; y < 8; y++) {
                        for (unsigned x = 0; x < 8; x++) {
                            const uint8_t *px = &tmp[(y * 8 + x) * 4];
                            if (px[3] == 0) continue;
                            const ImVec2 b(a.x + (float)x * ps, a.y + (float)y * ps);
                            dl->AddRectFilled(b, ImVec2(b.x + ps, b.y + ps), IM_COL32(px[0], px[1], px[2], 0xFF));
                        }
                    }
                    if (cw >= PCG_PREVIEW_LABEL_MIN_PX) {
                        char t[8];
                        snprintf(t, sizeof(t), "0x%03X", (unsigned)code);
                        ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
                        dl->AddText(ImVec2(a.x + 3.0f, a.y + 2.0f), ui_col(UI_COL_TEXT_SECONDARY), t);
                        ImGui::PopFont();
                    }
                }
            }
            /* mřížka mezi znaky a okraj náhledu */
            for (unsigned c = 1; c < sw; c++) {
                const float x = o.x + (float)c * cw + 0.5f;
                dl->AddLine(ImVec2(x, o.y), ImVec2(x, o.y + cw * (float)sh), ui_col(UI_COL_BORDER));
            }
            for (unsigned r = 1; r < sh; r++) {
                const float y = o.y + (float)r * cw + 0.5f;
                dl->AddLine(ImVec2(o.x, y), ImVec2(o.x + cw * (float)sw, y), ui_col(UI_COL_BORDER));
            }
            dl->AddRect(o, ImVec2(o.x + cw * (float)sw, o.y + cw * (float)sh), ui_col(UI_COL_BORDER));
            ImGui::Dummy(ImVec2(avail, cw * (float)sh));
        }

        ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
        if (ui_button(_L("Copy bytes##pcg_copy_bytes"), UI_BUTTON_DEFAULT)) pv_copy_bytes(snap, l);
        ui_tooltip(_("Copy the bytes of the selected characters (Ctrl+C)"));
#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED
        ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
        ImGui::BeginDisabled(first < 0);
        int code = mz1500_pcg_view_layout_code_at(l, s_pv.cur_c, s_pv.cur_r);
        if (code < 0) code = first;
        if (ui_button(_L("Show in Memory Browser##pcg_show_mb"), UI_BUTTON_DEFAULT) && code >= 0) pv_show_in_membrowser((unsigned)code);
        ui_test_mark("pcg.show_mb");
        ImGui::EndDisabled();
#endif
    }
    pv_card_end();
}

/**
 * @brief Karta PALETTE: osm políček palety (port 0F1h nebo identita), pod nimi index, bublina s hodnotou a RGB.
 *
 * Barvy jdou stejnou cestou jako arch (mapa barva -> IGRB a tabulka schématu). Políčko 0
 * ukazuje barvu položky 0 (tou stroj barví text s barvou 0), ne průhlednost.
 *
 * @param snap Platný snímek.
 */
static void pv_card_palette(const st_PCG_SNAPSHOT *snap)
{
    const bool machine = s_pv.opts.palette_mode == PCG_VIEW_PAL_MACHINE;
    if (pv_card_begin("##pcg_card_pal", _("Palette"), machine ? _("Port 0xF1") : _("Identity"))) {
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
            dl->AddRectFilled(a, b, IM_COL32((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF, 0xFF), ui_px(3.0f));
            dl->AddRect(a, b, ui_col(UI_COL_BORDER_CONTROL), ui_px(3.0f));
            char t[4];
            snprintf(t, sizeof(t), "%d", i);
            const float tw = ImGui::CalcTextSize(t).x;
            dl->AddText(ImVec2(floorf(a.x + (side - tw) * 0.5f), b.y + ui_px(4.0f)), ui_col(UI_COL_TEXT_SECONDARY), t);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(i);
            ImGui::InvisibleButton("##pcg_swatch", ImVec2(side, side + ui_px(4.0f) + fh));
            ImGui::PopID();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                char tip[256];
                int n = snprintf(tip, sizeof(tip), _("Entry %d -> color %u\nRGB 0x%06X"), i, color, (unsigned)(rgb & 0xFFFFFF));
                if (i == 0 && n > 0 && (size_t)n < sizeof(tip)) snprintf(tip + n, sizeof(tip) - (size_t)n, "\n%s", _("PCG dots with index 0 are transparent."));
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

/**
 * @brief Karta CHARACTER (první znak výběru): pole Character (hex a dekadicky, Enter skočí na znak), Address,
 *        On screen, Section (pořadí úseku a jeho pravidlo) a tabulka bajtů tří rovin.
 *
 * Pole se při úpravě nemění podle výběru; skok proběhne až po dokončení úpravy (Enter,
 * Tab, klik jinam). Esc úpravu zahodí. Ctrl+G v archu dá poli fokus. Když výběr obsahuje
 * jen prázdná místa, ukazuje pole i Address "-" (pole se ukáže znovu, až do něj uživatel
 * začne psát přes Ctrl+G) a tabulka bajtů chybí.
 *
 * @param snap Platný snímek.
 * @param l    Sestavené rozvržení.
 */
static void pv_card_character(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l)
{
    const int first = pv_sel_first_code(l);
    if (pv_card_begin("##pcg_card_char", _("Character"), NULL)) {
        const char *labels[4] = {_("Character"), _("Address"), _("On screen"), _("Section")};
        float lw = 0.0f;
        for (int i = 0; i < 4; i++) {
            const float w = ImGui::CalcTextSize(labels[i]).x;
            if (w > lw) lw = w;
        }
        lw = ceilf(lw + ui_px(UI_GROUP_GAP));
        const float x0 = ImGui::GetCursorPosX();

        /* Character: hex + dekadicky; skok po dokončení úpravy */
        pv_label_control_h(labels[0]);
        ImGui::SameLine(x0 + lw, 0.0f);
        char field_text[16];
        if (first >= 0 || s_pv.char_edit || s_pv.focus_char_field) {
            /* pole se ukáže i při výběru prázdného místa, když do něj uživatel píše (Ctrl+G) */
            unsigned v = s_pv.char_edit ? s_pv.char_field_val : (first >= 0 ? (unsigned)first : 0u);
            if (s_pv.focus_char_field) {
                ImGui::SetKeyboardFocusHere(0);
                s_pv.focus_char_field = false;
            }
            (void)ui_hexdec_field("##pcg_char", &v, MZ1500_PCG_CHARS - 1);
            ui_test_mark("pcg.char_field");
            if (ImGui::IsItemActive()) {
                s_pv.char_edit = true;
                s_pv.char_field_val = v;
            } else if (s_pv.char_edit) {
                s_pv.char_edit = false;
                if ((int)v != first) pv_select_code(l, v);
            }
            snprintf(field_text, sizeof(field_text), "0x%03X", v);
        } else {
            /* výběr jen z prázdných míst: žádný znak, pole i adresa "-" */
            snprintf(field_text, sizeof(field_text), "-");
            ImGui::PushFont(ui_font_mono(), 0.0f);
            pv_label_control_h(field_text);
            ImGui::PopFont();
        }

        char t[64];
        pv_label_control_h(labels[1]);
        ImGui::SameLine(x0 + lw, 0.0f);
        if (first >= 0) snprintf(t, sizeof(t), "0x%04X", 0xD000u + (unsigned)first * 8u);
        else snprintf(t, sizeof(t), "-");
#ifdef MZTEST_HEADLESS
        snprintf(s_test.char_field_text, sizeof(s_test.char_field_text), "%s", field_text);
        snprintf(s_test.char_address_text, sizeof(s_test.char_address_text), "%s", t);
#endif
        ImGui::PushFont(ui_font_mono(), 0.0f);
        pv_label_control_h(t);
        ImGui::PopFont();

        pv_label_control_h(labels[2]);
        ImGui::SameLine(x0 + lw, 0.0f);
        const unsigned cells = first >= 0 ? s_pv.use_count[first] : 0u;
        snprintf(t, sizeof(t), ngettext("%u cell", "%u cells", cells), cells);
        pv_label_control_h(t);

        /* Section: pořadí úseku znaku a jeho pravidlo ("2 of 3, 2 x 2 columns") */
        pv_label_control_h(labels[3]);
        ImGui::SameLine(x0 + lw, 0.0f);
        char sec_text[96];
        if (first >= 0) {
            const st_PCG_VIEW_LAYOUT *lay = &s_pv.arr_lay;
            const unsigned s = mz1500_pcg_view_layout_section_of(lay, (unsigned)first);
            char rule[64];
            pv_rule_text(&lay->sec[s], rule, sizeof(rule));
            snprintf(sec_text, sizeof(sec_text), _("%u of %u, %s"), s + 1u, lay->nsections, rule);
        } else {
            snprintf(sec_text, sizeof(sec_text), "-");
        }
        pv_label_control_h(sec_text);
#ifdef MZTEST_HEADLESS
        snprintf(s_test.char_section_text, sizeof(s_test.char_section_text), "%s", sec_text);
#endif

        ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP) * 0.5f));
        if (first >= 0 && ui_table_begin("##pcg_char_bytes", 2)) {
            ImGui::TableSetupColumn(_("Plane"));
            ImGui::TableSetupColumn(_("Hex"), ImGuiTableColumnFlags_WidthStretch);
            ui_table_headers();
            const char *pn[3] = {_("Blue"), _("Red"), _("Green")};
            for (int p = 0; p < 3; p++) {
                ui_table_row();
                ImGui::TableSetColumnIndex(0);
                ui_table_text(pn[p], false, false);
                ImGui::TableSetColumnIndex(1);
                char hex[32];
                int n = 0;
                for (int y = 0; y < 8; y++) n += snprintf(hex + n, sizeof(hex) - (size_t)n, y ? " %02X" : "%02X", snap->plane[p][first * 8 + y]);
                ui_table_text(hex, true, false);
            }
            ui_table_end();
        }
    }
    pv_card_end();
}

/* ================================================================
 * Export PNG
 * ================================================================ */

/** @brief Klíč souborového dialogu exportu (v aplikaci jedinečný). */
#define PCG_EXPORT_FD_KEY "PcgExportFch"
/** @brief Kolik snímků UI zůstane zpráva o uložení ve stavovém řádku. */
#define PCG_STATUS_FRAMES 240

/**
 * @brief Složí obrázek exportu a zakóduje ho do PNG.
 *
 * Obraz skládá mz1500_pcg_view_export_compose() se stejným rozvržením, pohledem a paletou
 * jako arch v okně.
 *
 * @param snap        Platný snímek.
 * @param l           Sestavené rozvržení.
 * @param selection   true = jen obdélník výběru, false = celý arch.
 * @param scale       Zvětšení 1 až 8.
 * @param grid        Mřížka mezi znaky.
 * @param transparent Zachovat průhlednost.
 * @param[out] out_len Délka PNG v bajtech; nesmí být NULL.
 * @param[out] out_w   Šířka obrázku; smí být NULL.
 * @param[out] out_h   Výška obrázku; smí být NULL.
 * @return PNG v paměti (uvolnit g_free()), NULL při chybě.
 */
static uint8_t *pv_export_encode(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, bool selection, unsigned scale, bool grid,
                                 bool transparent, size_t *out_len, unsigned *out_w, unsigned *out_h)
{
    *out_len = 0;
    unsigned c0 = 0, r0 = 0, c1 = l->width - 1, r1 = mz1500_pcg_view_layout_rows(l) - 1;
    if (selection) pv_sel_rect(&c0, &r0, &c1, &r1);
    const unsigned cols = c1 - c0 + 1, rows = r1 - r0 + 1;
    unsigned w = 0, h = 0;
    mz1500_pcg_view_export_size(cols, rows, scale, grid, &w, &h);
    uint8_t colors[8][4];
    mz1500_pcg_view_colors(snap->palette, snap->color_rgb, (en_PCG_VIEW_PLANES)s_pv.opts.view, (en_PCG_VIEW_PALETTE)s_pv.opts.palette_mode,
                           colors);
    uint8_t *rgba = (uint8_t *)g_malloc((gsize)w * h * 4u);
    if (!mz1500_pcg_view_export_compose(snap->plane, l, c0, r0, cols, rows, (en_PCG_VIEW_PLANES)s_pv.opts.view, colors, scale, grid, transparent,
                                        rgba)) {
        g_free(rgba);
        return NULL;
    }
    uint8_t *png = png_encode_rgba(rgba, w, h, out_len);
    g_free(rgba);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    return png;
}

/**
 * @brief Připraví text modálu Export Failed (příčina, soubor, systémová chyba) a modál otevře.
 * @param cause  Přeložená příčina.
 * @param path   Cílový soubor.
 * @param err_no errno, 0 = bez systémové chyby.
 */
static void pv_export_error(const char *cause, const char *path, int err_no)
{
    char file_line[400];
    snprintf(file_line, sizeof(file_line), _("File: %s"), path);
    char sys_line[200];
    snprintf(sys_line, sizeof(sys_line), _("System error: %s"), err_no ? g_strerror(err_no) : "-");
    snprintf(s_pv.error_text, sizeof(s_pv.error_text), "%s\n\n%s\n%s", cause, file_line, sys_line);
    s_pv.error_open = true;
}

/**
 * @brief Zapíše export do souboru PNG (g_fopen(): cesta v UTF-8 i na Windows) a ohlásí výsledek.
 *
 * Úspěch ukáže stavový řádek (jméno souboru), chybu modál Export Failed s příčinou podle kroku.
 *
 * @param snap Platný snímek.
 * @param l    Sestavené rozvržení.
 * @param path Cílový soubor (UTF-8); NULL nebo prázdná = nic.
 * @return true = soubor je zapsaný celý.
 */
static bool pv_export_save(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l, const char *path)
{
    if (!path || !path[0]) return false;
    size_t len = 0;
    uint8_t *png = pv_export_encode(snap, l, s_pv.exp_what == 1, (unsigned)s_pv.exp_scale, s_pv.exp_grid, s_pv.exp_transparent, &len, NULL, NULL);
    if (!png || len == 0) {
        if (png) g_free(png);
        pv_export_error(_("The PNG image could not be created."), path, 0);
        return false;
    }
    errno = 0;
    FILE *f = g_fopen(path, "wb");
    if (!f) {
        const int e = errno;
        g_free(png);
        pv_export_error(_("Cannot open the file for writing."), path, e);
        return false;
    }
    errno = 0;
    const size_t wr = fwrite(png, 1, len, f);
    const int e_write = errno;
    g_free(png);
    if (wr != len) {
        fclose(f);
        pv_export_error(_("Writing to the file failed; the file may be incomplete."), path, e_write);
        return false;
    }
    errno = 0;
    if (fclose(f) != 0) {
        pv_export_error(_("Closing the file failed; the data may not be complete on the disk."), path, errno);
        return false;
    }
    gchar *base = g_path_get_basename(path);
    snprintf(s_pv.status_msg, sizeof(s_pv.status_msg), _("Saved to %s"), base);
    g_free(base);
    s_pv.status_frames = PCG_STATUS_FRAMES;
    return true;
}

/** @brief Otevře souborový dialog pro uložení exportu (v testech nic: testy nemají souborový dialog). */
static void pv_export_open_file_dialog(void)
{
#ifndef MZTEST_HEADLESS
    IGFD::FileDialogConfig config;
    config.path = ".";
    config.fileName = "pcg.png"; /* jméno souboru se nepřekládá */
    config.countSelectionMax = 1;
    config.flags = ImGuiFileDialogFlags_Modal | ImGuiFileDialogFlags_DontShowHiddenFiles | ImGuiFileDialogFlags_ShowDevicesButton |
                   ImGuiFileDialogFlags_ConfirmOverwrite;
    imgui_filechooser_prepare_config(BASEUI_FCHOOSER_CAT_DBG_EXPORT, config);
    ImGuiFileDialog::Instance()->OpenDialog(PCG_EXPORT_FD_KEY, _("Export PCG characters"), ".png", config);
#endif
}

/**
 * @brief Dialog Export PNG (modál): What, Scale, Grid, Transparent background; Cancel a Save...
 *
 * Save... modál zavře a otevře souborový dialog; zápis proběhne po jeho potvrzení
 * (pv_export_dialogs()). Esc a Cancel modál zavřou bez exportu.
 *
 * @pre Uvnitř okna, každý snímek na stejné úrovni zásobníku ID.
 */
static void pv_export_modal(void)
{
    char name[128];
    snprintf(name, sizeof(name), "%s###pcg_export_dlg", _("Export PNG"));
    if (s_pv.export_req) {
        ImGui::OpenPopup(name);
        s_pv.export_req = false;
    }
    s_pv.export_open = false;
    ImGui::SetNextWindowPos(ImGui::GetWindowViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui_px(UI_WINDOW_PAD), ui_px(UI_WINDOW_PAD)));
    if (!ImGui::BeginPopupModal(name, NULL, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::PopStyleVar();
        return;
    }
    s_pv.export_open = true;
    ui_layout_push();
    bool close = false;

    const char *labels[3] = {_("What"), _("Scale"), _("Options")};
    if (ui_form_begin("pcg_export_form", labels, 3)) {
        ui_form_row(labels[0]);
        const char *what[2] = {_("Whole sheet"), _("Selection")};
        (void)ui_segmented("##pcg_exp_what", what, 2, &s_pv.exp_what);
        ui_form_row(labels[1]);
        const char *scales[PCG_VIEW_EXPORT_SCALE_MAX] = {"1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};
        int si = s_pv.exp_scale - 1;
        ImGui::SetNextItemWidth(ui_combo_fit_width(scales, PCG_VIEW_EXPORT_SCALE_MAX));
        if (ui_combo("##pcg_exp_scale", &si, scales, PCG_VIEW_EXPORT_SCALE_MAX)) s_pv.exp_scale = si + 1;
        ui_form_row(labels[2]);
        (void)ui_checkbox(_L("Grid##pcg_exp_grid"), &s_pv.exp_grid);
        ui_form_row_nolabel();
        (void)ui_checkbox(_L("Transparent background##pcg_exp_transp"), &s_pv.exp_transparent);
        ui_form_hint(_("Without it, transparent dots and empty places are black."));
        ui_form_end();
    }

    const char *cancel_lbl = _L("Cancel##pcg_exp_cancel");
    const char *save_lbl = _L("Save...##pcg_exp_save");
    const char *buttons[2] = {cancel_lbl, save_lbl};
    ui_dialog_footer_begin(NULL, buttons, 2);
    if (ui_dialog_footer_button(cancel_lbl, UI_BUTTON_DEFAULT)) close = true;
    const bool save = ui_dialog_footer_button(save_lbl, UI_BUTTON_PRIMARY);
    ui_test_mark("pcg.export_save");
    ui_dialog_footer_end();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) close = true;

    if (save && !close) {
        close = true;
        pv_export_open_file_dialog();
    }
    ui_layout_pop();
    if (close) {
        ui_modal_consume_keys();
        ImGui::CloseCurrentPopup();
        s_pv.export_open = false;
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

/**
 * @brief Souborový dialog exportu a modál chyby; volá se každý snímek uvnitř okna.
 * @param snap Snímek (při neplatném se nic nezapíše).
 * @param l    Sestavené rozvržení.
 */
static void pv_export_dialogs(const st_PCG_SNAPSHOT *snap, const st_PCG_VIEW_ARRANGE *l)
{
#ifndef MZTEST_HEADLESS
    if (ui_file_dialog_display(PCG_EXPORT_FD_KEY)) {
        if (ImGuiFileDialog::Instance()->IsOk() && snap->valid) {
            const std::string path = ImGuiFileDialog::Instance()->GetFilePathName();
            (void)pv_export_save(snap, l, path.c_str());
        }
        ImGuiFileDialog::Instance()->Close();
    }
#else
    (void)snap;
    (void)l;
#endif
    (void)ui_message_modal("pcg_export_error", &s_pv.error_open, _("Export Failed"), s_pv.error_text);
}

/* ================================================================
 * Stavový řádek
 * ================================================================ */

/**
 * @brief Stavový řádek: počty vlevo, znak pod myší (nebo aktivní znak) uprostřed, Live / Frozen s kontrolkou vpravo.
 * @param l Sestavené rozvržení.
 */
static void pv_statusline(const st_PCG_VIEW_ARRANGE *l)
{
    char left[128];
    snprintf(left, sizeof(left), _("Defined: %u    Used: %u    Changed: %u"), s_pv.n_defined, s_pv.n_used, s_pv.n_changed);
    const char *right = s_pv.frozen ? _("Frozen") : _("Live");
    if (s_pv.status_frames > 0) {
        /* zpráva o uložení exportu má na chvíli přednost před počty */
        s_pv.status_frames--;
        ui_statusline_tone(s_pv.status_msg, UI_STATUS_OK, right);
    } else {
        ui_statusline(left, false, right);
    }

    /* kontrolka před pravým textem */
    const ImVec4 rr = ui_statusline_right_rect();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (rr.z > rr.x) {
        const float d = ui_px(8.0f);
        const float gap = ui_px(6.0f);
        ui_led_draw(dl, ImVec2(rr.x - gap - d, floorf((rr.y + rr.w - d) * 0.5f)), d, s_pv.frozen ? UI_STATUS_WARN : UI_STATUS_OK);

        /* uprostřed znak pod myší, jinak aktivní znak výběru */
        unsigned c = s_pv.cur_c, r = s_pv.cur_r;
        int code = mz1500_pcg_view_layout_code_at(l, c, r);
        if (s_pv.hover_code >= 0) {
            c = s_pv.hover_c;
            r = s_pv.hover_r;
            code = s_pv.hover_code;
        }
        if (code >= 0) {
            char mid[64];
            snprintf(mid, sizeof(mid), _("0x%03X  x %u  y %u"), (unsigned)code, c, r);
            ImGui::PushFont(NULL, UI_FONT_SMALL);
            const ImVec2 ts = ImGui::CalcTextSize(mid);
            const ImVec2 wmin = ImGui::GetWindowContentRegionMin();
            const ImVec2 wmax = ImGui::GetWindowContentRegionMax();
            const ImVec2 wp = ImGui::GetWindowPos();
            const float cx = wp.x + (wmin.x + wmax.x) * 0.5f;
            dl->AddText(ImVec2(floorf(cx - ts.x * 0.5f), floorf((rr.y + rr.w - ts.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), mid);
            ImGui::PopFont();
        }
    }
#ifdef MZTEST_HEADLESS
    snprintf(s_test.status_left, sizeof(s_test.status_left), "%s", left);
    snprintf(s_test.status_right, sizeof(s_test.status_right), "%s", right);
#endif
}

/* ================================================================
 * Okno
 * ================================================================ */

extern "C" void pcg_view_ui_render(const st_PCG_SNAPSHOT *snap, bool *p_open)
{
    pv_init_once();

    /* Okno bylo aspoň jeden snímek zavřené (zavřel ho kdokoli: křížek, Esc, nabídka, zkratka):
     * uvolnit texturu a zahodit předchozí kopii rovin a značky změn, aby se změny z doby
     * zavření neukázaly jako Changed. Nezávisí na tom, kdo příznak otevření shodil. */
    const int frame = ImGui::GetFrameCount();
    if (s_pv.drawn_before && s_pv.last_frame != frame - 1 && s_pv.last_frame != frame) pcg_view_ui_release();
    s_pv.drawn_before = true;
    s_pv.last_frame = frame;

    pv_opts_sanitize(&s_pv.opts);
    const st_PCG_VIEW_ARRANGE *l = pv_arrange_update(pv_layout());
    if (!l) {
        /* první rozvržení nešlo sestavit (např. ručně upravený INI): jeden úsek 1 x 1 se šířkou
         * z voleb, aby arch souhlasil s lištou; jde sestavit vždy (šířka 2 až 128 po sanitaci) */
        st_PCG_VIEW_LAYOUT def;
        mz1500_pcg_view_layout_simple(&def, (unsigned)s_pv.opts.layout_width, PCG_VIEW_GROUP_NONE);
        l = pv_arrange_update(&def);
    }
    if (s_pv.focus_req) {
        pv_select_code(l, s_pv.focus_req_code);
        s_pv.focus_req = false;
        s_pv.char_edit = false;
    }

    if (snap->valid && !s_pv.frozen) {
        pv_update_flags(snap);
    } else if (!snap->valid) {
        s_pv.prev_valid = false;
    }

    const st_UI_WINDOW_SPEC spec = {_("PCG Editor"),
                                    "pcg_editor",
                                    PCG_WIN_W,
                                    PCG_WIN_H,
                                    PCG_WIN_MIN_W,
                                    PCG_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse,
                                    UI_WINDOW_PLACE_PORTRAIT,
                                    UI_WINDOW_KIND_TOOL,
                                    false};
    /* skok z jiného okna: SetNextWindowFocus() musí být před Begin (vzor membrowser_window_render()) */
    if (s_pv.win_focus_req) {
        ImGui::SetNextWindowFocus();
        s_pv.win_focus_req = false;
    }
    if (ui_window_begin(&spec, p_open)) {
        const bool do_close = ui_window_escape_pressed();
        if (pv_toolbar_row1() && snap->valid) s_pv.export_req = true;
        pv_toolbar_row2(snap, l);
        /* volby mohl změnit panel Layout: rozvržení pro zbytek snímku se bere až v příštím snímku */

        uint8_t colors[8][4];
        mz1500_pcg_view_colors(snap->palette, snap->color_rgb, (en_PCG_VIEW_PLANES)s_pv.opts.view,
                               (en_PCG_VIEW_PALETTE)s_pv.opts.palette_mode, colors);

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float body_h = floorf(avail.y - ui_statusline_height());
        const float gap = ui_px(UI_ROW_GAP);
        const float right_w = ui_px(PCG_RIGHT_W);
        float left_w = floorf(avail.x - right_w - gap);
        if (left_w < 1.0f) left_w = 1.0f;

        int notice = 0;
        if (ImGui::BeginChild("##pcg_left", ImVec2(left_w, body_h > 1.0f ? body_h : 1.0f), ImGuiChildFlags_None,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            notice = pv_notice(snap);
            if (snap->valid) {
                const ImVec2 sa = ImGui::GetContentRegionAvail();
                pv_sheet(snap, &s_pv.arr_lay, l, colors, ImVec2(floorf(sa.x), floorf(sa.y)));
            }
        }
        ImGui::EndChild();
        ImGui::SameLine(0.0f, gap);
        if (ImGui::BeginChild("##pcg_right", ImVec2(right_w, body_h > 1.0f ? body_h : 1.0f), ImGuiChildFlags_None, 0)) {
            if (snap->valid) {
                pv_card_selection(snap, l, colors);
                pv_card_palette(snap);
                pv_card_character(snap, l);
            }
        }
        ImGui::EndChild();

        pv_statusline(l);
        pv_export_modal();
        pv_export_dialogs(snap, l);
        if (do_close) *p_open = false;

#ifdef MZTEST_HEADLESS
        s_test.notice = notice;
        s_test.export_open = s_pv.export_open;
#else
        (void)notice;
#endif
    }
    ui_window_end();

#ifdef MZTEST_HEADLESS
    s_test.layout_error = pv_layout_error();
    s_test.suggest_result = s_pv.sug_result;
    unsigned c0, r0, c1, r1;
    pv_sel_rect(&c0, &r0, &c1, &r1);
    s_test.sel_col0 = c0;
    s_test.sel_row0 = r0;
    s_test.sel_col1 = c1;
    s_test.sel_row1 = r1;
    s_test.sel_first_code = mz1500_pcg_view_layout_code_at(l, c0, r0);
    s_test.sel_count = 0;
    for (unsigned r = r0; r <= r1; r++)
        for (unsigned c = c0; c <= c1; c++)
            if (mz1500_pcg_view_layout_code_at(l, c, r) >= 0) s_test.sel_count++;
#endif
}

extern "C" bool pcg_view_ui_frozen(void)
{
    return s_pv.frozen;
}

extern "C" st_PCG_VIEW_OPTS *pcg_view_ui_opts(void)
{
    pv_init_once();
    return &s_pv.opts;
}

extern "C" bool pcg_view_ui_layout_load_text(const char *text)
{
    pv_init_once();
    pv_opts_sanitize(&s_pv.opts);
    /* rozvržení se určí hned (ne až při kreslení), aby uložení bez otevřeného okna uložilo totéž */
    const bool ok = mz1500_pcg_view_layout_from_text(&s_pv.lay, text);
    if (!ok) {
        /* chybějící nebo neplatný text: jeden úsek z layout_group (INI ze starší verze okna) */
        mz1500_pcg_view_layout_simple(&s_pv.lay, (unsigned)s_pv.opts.layout_width, (en_PCG_VIEW_GROUP)s_pv.opts.layout_group);
    }
    s_pv.lay.width = (unsigned)s_pv.opts.layout_width;
    s_pv.opts.layout_group = pv_layout_group_of(&s_pv.lay);
    s_pv.group_seen = s_pv.opts.layout_group;
    return ok;
}

extern "C" void pcg_view_ui_layout_for_save(st_PCG_VIEW_LAYOUT *out)
{
    pv_init_once();
    st_PCG_VIEW_LAYOUT cand = s_pv.lay;
    cand.width = (unsigned)s_pv.opts.layout_width;
    if (s_arr_cur >= 0 && memcmp(&cand, &s_pv.arr_lay, sizeof(cand)) != 0) {
        /* upravené rozvržení se liší od sestaveného: platí, jen když jde sestavit (zkouška do volné položky) */
        const int spare = (s_arr_cur == 0) ? 1 : 0;
        if (!mz1500_pcg_view_arrange_build(&cand, &s_arr_buf[spare])) {
            *out = s_pv.arr_lay; /* poslední platné: šířka i úseky z něj */
            return;
        }
    }
    *out = cand;
}

extern "C" void pcg_view_ui_layout_save_text(char *buf, size_t size)
{
    st_PCG_VIEW_LAYOUT save;
    pcg_view_ui_layout_for_save(&save);
    const st_PCG_VIEW_LAYOUT *l = &save;
    if (mz1500_pcg_view_layout_to_text(l, buf, size)) return;
    if (size > 0) buf[0] = 0;
    st_PCG_VIEW_LAYOUT def;
    mz1500_pcg_view_layout_simple(&def, PCG_VIEW_DEFAULT_WIDTH, PCG_VIEW_GROUP_NONE);
    if (!mz1500_pcg_view_layout_to_text(&def, buf, size) && size > 0) buf[0] = 0;
}

extern "C" void pcg_view_ui_focus_char(unsigned code)
{
    s_pv.focus_req = true;
    s_pv.focus_req_code = code < MZ1500_PCG_CHARS ? code : MZ1500_PCG_CHARS - 1;
    s_pv.win_focus_req = true;
}

extern "C" void pcg_view_ui_release(void)
{
#ifndef MZTEST_HEADLESS
    if (s_pv.tex) {
        GLuint tex = (GLuint)s_pv.tex;
        glDeleteTextures(1, &tex);
    }
#endif
    s_pv.tex = 0;
    s_pv.tex_w = s_pv.tex_h = 0;
    s_pv.tex_failed = false; /* po dalším otevření zkusit texturu znovu */
    s_pv.sheet_valid = false;
    s_pv.prev_valid = false;
    memset(s_pv.changed_hold, 0, sizeof(s_pv.changed_hold));
    s_pv.n_changed = 0;
}

#ifdef MZTEST_HEADLESS
extern "C" const st_PCG_VIEW_UI_TEST *pcg_view_ui_test_state(void)
{
    return &s_test;
}

extern "C" const st_PCG_VIEW_LAYOUT *pcg_view_ui_test_layout(void)
{
    pv_init_once();
    return &s_pv.lay;
}

extern "C" const char *pcg_view_ui_test_layout_msg(void)
{
    return s_pv.lay_msg;
}

extern "C" const char *pcg_view_ui_test_suggest_msg(void)
{
    return s_pv.sug_msg;
}

extern "C" int pcg_view_ui_test_code_at(unsigned col, unsigned row)
{
    return mz1500_pcg_view_layout_code_at(pv_arr(), col, row);
}

extern "C" void pcg_view_ui_test_reset(void)
{
    memset(&s_pv, 0, sizeof(s_pv));
    memset(&s_test, 0, sizeof(s_test));
    s_arr_cur = -1;
    pv_opts_default(&s_pv.opts);
    pv_export_defaults();
    mz1500_pcg_view_layout_simple(&s_pv.lay, PCG_VIEW_DEFAULT_WIDTH, PCG_VIEW_GROUP_NONE);
    s_pv.group_seen = PCG_VIEW_GROUP_NONE;
    s_pv.from_edit_idx = -1;
    s_pv.hover_code = -1;
}

extern "C" uint8_t *pcg_view_ui_test_export_png(const st_PCG_SNAPSHOT *snap, bool selection, unsigned scale, bool grid, bool transparent,
                                                size_t *len, unsigned *w, unsigned *h)
{
    pv_opts_sanitize(&s_pv.opts);
    const st_PCG_VIEW_ARRANGE *a = pv_arrange_update(pv_layout());
    if (!a) {
        *len = 0;
        return NULL;
    }
    return pv_export_encode(snap, a, selection, scale, grid, transparent, len, w, h);
}
#endif

#endif /* (MZARCH == 1500) || defined(MZTEST_HEADLESS) */
