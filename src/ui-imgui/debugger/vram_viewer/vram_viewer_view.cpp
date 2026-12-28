/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_viewer_view.cpp
 * @brief Tělo okna VRAM Viewer: lišta, obraz, pruh palety, karty MACHINE a PIXEL, stavový řádek (viz vram_viewer_view.h).
 *
 * Obraz skládá čistý modul `vram_view` do bufferu barev IGRB; na texturu (GL_NEAREST) se
 * převede jen při změně obsahu. Mřížka, meze scrollu a obrys vybraného bodu se kreslí přes
 * ImDrawList nad texturou. Zvětšení je v celých bodech obrazovky na bod obrazu.
 *
 * Bod karty PIXEL je bod pod myší, jinak vybraný (klik, šipky).
 *
 * V testech (MZTEST_HEADLESS) se textura nevytváří (bez kontextu GL).
 */

#include "mzarch/mzarch_config.h"

#if (MZARCH == 800) && (defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS))

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef MZTEST_HEADLESS
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#endif

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "ui-imgui/debugger/membrowser/membrowser_window.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_doc.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_edit.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_files.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_view.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_window.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_chip.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_scale.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

/** @brief Výchozí šířka okna v logických px. */
#define VV_WIN_W 1130.0f
/** @brief Výchozí výška okna v logických px. */
#define VV_WIN_H 672.0f
/** @brief Nejmenší šířka okna v logických px. */
#define VV_WIN_MIN_W 820.0f
/** @brief Nejmenší výška okna v logických px. */
#define VV_WIN_MIN_H 520.0f
/** @brief Šířka sloupce karet v logických px. */
#define VV_RIGHT_W 360.0f
/** @brief Okraj kolem obrazu v logických px. */
#define VV_PAD 8.0f
/** @brief Největší zvětšení volby Fit. */
#define VV_FIT_MAX 16
/** @brief Nejmenší bod dat v px obrazovky, od kterého se kreslí mřížka bodů. */
#define VV_PIXEL_GRID_MIN 4.0f
/** @brief Zvětšení volby Fit, když se obraz nevejde ani 1:1 (dva body obrazu na bod obrazovky). */
#define VV_ZOOM_HALF 0.5f
/** @brief Nejmenší zvětšení volby Fit. */
#define VV_ZOOM_MIN 0.1f
/** @brief Svislá mezera popisku dlaždice v logických px. */
#define VV_LABEL_PAD 4.0f
/** @brief Počet skupin druhé řady lišty. */
#define VV_GROUPS 7

/** @brief Strana políčka barvy v pruhu palety a ve výběru barvy. */
#define VV_SWATCH 28.0f
/** @brief Vnitřní okraj pruhu palety svisle a vodorovně. */
#define VV_STRIP_PAD_X 12.0f
#define VV_STRIP_PAD_Y 8.0f
/** @brief Mezera mezi položkami pruhu palety. */
#define VV_STRIP_GAP 12.0f
/** @brief Průměr tečky "liší se od stroje". */
#define VV_DOT 6.0f
/** @brief Index borderu ve výběru barvy (0 až 3 jsou PLT0 až PLT3). */
#define VV_PICK_BORDER 4
/** @brief Jak dlouho svítí zpráva ve stavovém řádku, v sekundách. */
#define VV_MSG_TIME 5.0
/** @brief Jak dlouho musí být paleta jednobarevná, než to pruh nad obrazem ohlásí (programy obraz krátce zatmívají). */
#define VV_SINGLE_TIME 1.0

/** @brief Jména rovin. */
static const char *const k_planes[4] = {"I", "II", "III", "IV"};

/**
 * @brief Jména režimů DMD 00h až 07h (texty jako okno GDG State).
 */
static const char *const k_modes[8] = {
    N_("320x200 4-color VBANK A"), N_("320x200 4-color VBANK B"), N_("320x200 16-color"), N_("320x200 16-color undoc"),
    N_("640x200 2-color VBANK A"), N_("640x200 2-color VBANK B"), N_("640x200 4-color"),  N_("640x200 4-color undoc"),
};

/** @brief Jména režimů s rámci v pohledu Frames, který ukazuje oba (DMD 00h a 01h, 04h a 05h). */
static const char *const k_frame_modes[2] = {N_("320x200 4-color"), N_("640x200 2-color")};

/** @brief Jména režimů zápisu WF (en_VRAM_SIM_WF_MODE; 5 není definováno). */
static const char *const k_wf_modes[7] = {N_("SINGLE"), N_("EXOR"), N_("OR"), N_("RESET"), N_("REPLACE"), N_("???"), N_("PSET")};

/**
 * @brief Stav těla (jediná instance).
 *
 * Invariant: `img_valid` = `img` odpovídá rozvržení `img_w` x `img_h` a textura barvám `img_rgb`.
 */
typedef struct st_VV_STATE {
    bool init;                      /**< výchozí volby nastavené */
    st_VRAM_VIEWER_OPTS opts;       /**< volby */
    bool frozen;                    /**< snímek se neobnovuje */
    bool drawn;                     /**< okno se už kreslilo */
    int last_frame;                 /**< snímek ImGui posledního kreslení */
    float group_w[VV_GROUPS];       /**< šířky skupin lišty z minulého snímku */
    bool img_valid;                 /**< obraz a textura platí */
    int img_w, img_h;               /**< rozměr obrazu v `img` */
    uint32_t img_rgb[16];           /**< barvy, se kterými vznikla textura */
    unsigned tex;                   /**< textura OpenGL, 0 = žádná */
    int tex_w, tex_h;               /**< rozměr textury */
    unsigned tex_dead;              /**< textura zavřeného okna; smaže se až po snímku, který ji ještě kreslí */
    int dead_frame;                 /**< snímek ImGui, ve kterém textura `tex_dead` přestala být potřeba */
    bool tex_failed;                /**< vytvoření textury selhalo, do zavření okna se nezkouší */
    int hover_x, hover_y;           /**< bod obrazu pod myší, -1 = žádný */
    bool sel;                       /**< je vybraný bod */
    int sel_x, sel_y;               /**< vybraný bod obrazu */
    bool anchor;                    /**< po změně zvětšení kolečkem posunout obraz na kotvu */
    float anchor_u, anchor_v;       /**< bod obrazu pod myší při změně zvětšení */
    float anchor_px, anchor_py;     /**< poloha myši v okně obrazu při změně zvětšení */
    float anchor_fixed;             /**< výška popisků nad bodem v px obrazovky (se zvětšením se nemění) */
    bool reveal;                    /**< po posunu výběru klávesou dorolovat obraz k výběru */
    st_VRAM_VIEW_PIXEL menu_px;     /**< bod v okamžiku otevření nabídky (za běhu se scroll i režim mění) */
    float zoom;                     /**< zvětšení posledního kreslení, 0 = obraz se nekreslil */
    int notice;                     /**< pruh posledního kreslení */
    st_VRAM_VIEWER_REGS live;       /**< barevné registry stroje v tomto snímku ImGui, i při zmrazení */
    uint32_t view_rgb[16];          /**< barvy obrazu (vram_view_colors()) */
    int pick;                       /**< položka otevřeného výběru barvy: 0 až 3, nebo VV_PICK_BORDER */
    ImVec2 pick_at;                 /**< levý horní roh políčka, nad kterým je výběr */
    char msg[256];                  /**< zpráva stavového řádku */
    en_UI_STATUS msg_tone;          /**< tón zprávy */
    double msg_until;               /**< čas ImGui, do kterého zpráva svítí */
    double single_since;            /**< čas ImGui, od kterého je paleta jednobarevná, < 0 = není */
} st_VV_STATE;

/** @brief Stav těla. */
static st_VV_STATE s_vv;
/** @brief Barvy IGRB obrazu v textuře. */
static uint8_t s_img[VRAM_VIEW_PIXELS_MAX];
/** @brief Právě složený obraz (porovnává se s @ref s_img). */
static uint8_t s_new[VRAM_VIEW_PIXELS_MAX];
#ifndef MZTEST_HEADLESS
/** @brief Buffer RGBA textury. */
static uint8_t s_rgba[VRAM_VIEW_PIXELS_MAX * 4];
#endif
#ifdef MZTEST_HEADLESS
/** @brief Stav pro testy. */
static st_VRAM_VIEWER_TEST s_test;
#endif

/** @brief Nastaví výchozí volby při prvním použití. */
static void vv_init_once(void)
{
    if (s_vv.init) return;
    s_vv.init = true;
    vram_view_opts_default(&s_vv.opts.view);
    s_vv.opts.border = -1;
    s_vv.single_since = -1.0;
    s_vv.opts.zoom = VRAM_VIEWER_ZOOM_FIT;
    s_vv.opts.grid = VRAM_VIEWER_GRID_OFF;
    s_vv.hover_x = s_vv.hover_y = -1;
}

/** @brief Opraví volby mimo rozsah. */
static void vv_sanitize(void)
{
    vram_view_opts_sanitize(&s_vv.opts.view);
    if (s_vv.opts.border < -1 || s_vv.opts.border > 15) s_vv.opts.border = -1;
    if (s_vv.opts.zoom < 0 || s_vv.opts.zoom > VRAM_VIEWER_ZOOM_MAX) s_vv.opts.zoom = VRAM_VIEWER_ZOOM_FIT;
    if (s_vv.opts.grid < 0 || s_vv.opts.grid > VRAM_VIEWER_GRID_PIXELS) s_vv.opts.grid = VRAM_VIEWER_GRID_OFF;
}

/** @brief Nekreslilo se okno aspoň jeden snímek (bylo zavřené)? */
static bool vv_closed_since_last_draw(void)
{
    if (!s_vv.drawn || ImGui::GetCurrentContext() == NULL) return false;
    const int frame = ImGui::GetFrameCount();
    return s_vv.last_frame != frame - 1 && s_vv.last_frame != frame;
}

/** @brief Přeložené jméno režimu DMD 0..15. */
static const char *vv_mode_name(int dmd)
{
    return (dmd & 0x08) ? _("MZ-700 text") : _(k_modes[dmd & 7]);
}

/** @brief Přeložené jméno režimu v daném pohledu; Frames ukazuje oba rámce, proto bez VBANK. */
static const char *vv_mode_name_in_view(int kind, int dmd)
{
    if (kind == VRAM_VIEW_FRAMES && vram_view_mode_has_frames(dmd)) return _(k_frame_modes[(dmd >> 2) & 1]);
    return vv_mode_name(dmd);
}

/** @brief Bublina poslední položky, i zakázané. */
static void vv_tip(const char *text)
{
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ui_tooltip(text);
}

/** @brief Barva 0xRRGGBB jako barva ImGui. */
static ImU32 vv_rgb(uint32_t c)
{
    return IM_COL32((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, 0xFF);
}

/** @brief Barva displeje pro IGRB jako barva ImGui. */
static ImU32 vv_color(const st_VRAM_VIEW_SNAP *snap, int igrb)
{
    return vv_rgb(snap->color_rgb[igrb & 0x0F]);
}

/** @brief Zpráva vlevo ve stavovém řádku na dobu VV_MSG_TIME. */
static void vv_message(const char *text, en_UI_STATUS tone)
{
    snprintf(s_vv.msg, sizeof(s_vv.msg), "%s", text);
    s_vv.msg_tone = tone;
    s_vv.msg_until = ImGui::GetTime() + VV_MSG_TIME;
}

void vv_ok_message(const char *text)
{
    vv_message(text, UI_STATUS_OK);
}

void vv_warn_message(const char *text)
{
    vv_message(text, UI_STATUS_WARN);
}

void vv_write_message(en_VRAM_VIEWER_WRITE res, const char *ok_text)
{
    switch (res) {
        case VRAM_VIEWER_WRITE_OK:
            vv_message(ok_text, UI_STATUS_IDLE);
            break;
        case VRAM_VIEWER_WRITE_HISTORY_PAST:
            vv_message(_("The machine is in the past of the step-back history; use Go to end or Resume live here first."), UI_STATUS_WARN);
            break;
        case VRAM_VIEWER_WRITE_REPLAY_PAUSE:
            vv_message(_("While recording a replay, edits are refused in a pause between frame boundaries; run the emulation and pause it again."),
                       UI_STATUS_WARN);
            break;
        default:
            vv_message(_("Writing to the machine failed."), UI_STATUS_ERROR);
            break;
    }
}

/** @brief Má pohled paletu (Screen nebo Frames v grafickém režimu)? */
static bool vv_has_palette(const st_VRAM_VIEW_SNAP *snap)
{
    const st_VRAM_VIEW_OPTS *o = &s_vv.opts.view;
    return (o->kind == VRAM_VIEW_SCREEN || o->kind == VRAM_VIEW_FRAMES) && !(vram_view_dmd(snap, o) & 0x08);
}

/* ================================================================
 * Lišta
 * ================================================================ */

bool vv_combo(const char *id, const char *fmt, const char *const *items, int count, int *value)
{
    char previews[12][128];
    const char *pv[12];
    IM_ASSERT(count <= 12);
    for (int i = 0; i < count; i++) {
        snprintf(previews[i], sizeof(previews[i]), fmt, items[i]);
        pv[i] = previews[i];
    }
    ImGui::SetNextItemWidth(ui_combo_fit_width(pv, count));
    const int cur = (*value >= 0 && *value < count) ? *value : 0;
    bool changed = false;
    if (ui_combo_begin(id, pv[cur])) {
        for (int i = 0; i < count; i++) {
            ImGui::PushID(i);
            if (ImGui::Selectable(items[i], i == cur) && *value != i) {
                *value = i;
                changed = true;
            }
            ImGui::PopID();
        }
        ui_combo_end();
    }
    return changed;
}

/**
 * @brief První řada: pohled vlevo, vpravo soubory, Edit, Events, Follow machine a Freeze; s otevřeným obrázkem místo
 *        posledních čtyř Write to machine... a Back to Live.
 */
static void vv_toolbar_row1(const st_VRAM_VIEW_SNAP *snap)
{
    st_VRAM_VIEW_OPTS *o = &s_vv.opts.view;
    ui_toolbar_begin("vv_row1");
    const char *views[VRAM_VIEW_KIND_COUNT] = {_("Screen"), _("Frames A, B"), _("Planes"), _("Raw")};
    ui_toolbar_item();
    ImGui::SetNextItemWidth(ui_segmented_fit_width(views, VRAM_VIEW_KIND_COUNT));
    if (ui_segmented("##vv_view", views, VRAM_VIEW_KIND_COUNT, &o->kind)) s_vv.sel = false;
    ui_test_mark("vv.view");
    ui_toolbar_right();
    vv_files_buttons(snap);
    if (vv_doc_open()) {
        vv_files_doc_buttons();
        ui_toolbar_end();
        return;
    }

    /* kopie je z toho, co okno ukazuje; do stroje se nekreslí */
    if (ui_toolbar_icon_button("##vv_edit_copy", ICON_LC_SQUARE_PEN, _("Edit"), snap->valid && !(vram_view_dmd(snap, o) & 0x08),
                               (vram_view_dmd(snap, o) & 0x08) ? _("Only pictures of the graphics display modes can be drawn into.")
                                                               : _("Draw into a copy of this picture. The machine changes only by Write to machine.")))
        vv_files_edit_copy(snap, o);
    ui_test_mark("vv.edit_copy");
    if (vv_doc_open()) { /* snímek dál patří stroji, zbytek lišty počká na další snímek */
        ui_toolbar_end();
        return;
    }

    if (ui_toolbar_icon_button("##vv_events", ICON_LC_LOGS, _("Events"), true,
                               _("Open the Events window: it shows at which raster line the program wrote the palette, mode, border and scroll.")))
        vram_viewer_window_show_events();
    ui_test_mark("vv.events");

    const bool modal_view = o->kind == VRAM_VIEW_SCREEN || o->kind == VRAM_VIEW_FRAMES;
    bool follow = vram_view_follows_machine(o);
    ImGui::BeginDisabled(!modal_view);
    if (ui_toolbar_toggle(_L("Follow machine##vv_follow"), ICON_LC_LINK, &follow, NULL)) {
        if (follow) {
            vram_view_follow_machine(o);
            s_vv.opts.border = -1;
        } else {
            o->dmd = vram_view_dmd(snap, o);
        }
    }
    ui_test_mark("vv.follow");
    ImGui::EndDisabled();
    vv_tip(modal_view ? _("Use the display mode, palette, scroll and planes of the machine. Off: the view keeps the current mode.")
                      : _("Planes and Raw always show the VRAM as it is."));

    /* jméno se se stavem nemění, aby se sousední tlačítko neposouvalo; Frozen říká stavový řádek */
    (void)ui_toolbar_toggle(_L("Freeze##vv_freeze"), ICON_LC_SNOWFLAKE, &s_vv.frozen, _("Freeze the view (F)"));
    ui_test_mark("vv.freeze");
    if (s_vv.frozen)
        ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ui_col(UI_COL_AMBER),
                                            ui_px(UI_RADIUS_CONTROL), ui_border_px());
    ui_toolbar_end();
}

/** @brief Pravý okraj poslední skupiny druhé řady (0 = řada začíná). */
static float s_row2_max;

/** @brief Začne skupinu druhé řady; nevejde-li se podle minulé šířky, jde na nový řádek. */
static void vv_group_begin(int index, float x_end)
{
    const float gap = ui_px(UI_GROUP_GAP);
    if (s_row2_max > 0.0f && s_row2_max + gap + s_vv.group_w[index] <= x_end) ImGui::SameLine(0.0f, gap);
    ImGui::BeginGroup();
}

/** @brief Ukončí skupinu a zapamatuje její šířku. */
static void vv_group_end(int index)
{
    ImGui::EndGroup();
    s_vv.group_w[index] = ImGui::GetItemRectSize().x;
    s_row2_max = ImGui::GetItemRectMax().x;
}

/** @brief Text vedlejší barvou na výšku ovládacího prvku. */
static void vv_label(const char *text)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 ts = ImGui::CalcTextSize(text);
    const float ch = ui_px(UI_CONTROL_H);
    ImGui::GetWindowDrawList()->AddText(ImVec2(p.x, floorf(p.y + (ch - ts.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), text);
    ImGui::Dummy(ImVec2(ceilf(ts.x), ch));
}

/** @brief Druhá řada: režim, scroll a roviny (nebo rovina a šířka Raw), zvětšení a mřížka. */
static void vv_toolbar_row2(const st_VRAM_VIEW_SNAP *snap)
{
    st_VRAM_VIEW_OPTS *o = &s_vv.opts.view;
    const float x_end = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float gap = ui_px(UI_ROW_GAP);
    const int dmd = vram_view_dmd(snap, o);
    s_row2_max = 0.0f;

    if (o->kind == VRAM_VIEW_SCREEN || o->kind == VRAM_VIEW_FRAMES) {
        const bool doc = vv_doc_open();
        const bool png = doc && vv_doc_info()->png;
        vv_group_begin(0, x_end);
        char names[10][96];
        const char *items[10];
        snprintf(names[0], sizeof(names[0]), _("as the machine (%s)"), vv_mode_name_in_view(o->kind, snap->dmd));
        for (int i = 0; i < 9; i++) snprintf(names[i + 1], sizeof(names[0]), "0x%02X  %s", (unsigned)i, vv_mode_name_in_view(o->kind, i));
        for (int i = 0; i < 10; i++) items[i] = names[i];
        int sel = (o->dmd == VRAM_VIEW_DMD_MACHINE) ? 0 : (o->dmd > 8 ? 8 : o->dmd) + 1;
        if (!doc) {
            if (vv_combo("##vv_mode", _("Mode: %s"), items, 10, &sel)) o->dmd = sel - 1;
        } else {
            /* obrázek má vlastní režim; převod z PNG jen do dokumentovaných grafických */
            static const int k_png[6] = {0, 1, 2, 4, 5, 6};
            static const int k_all[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
            const int *modes = png ? k_png : k_all;
            const int n = png ? 6 : 9;
            const char *doc_items[9];
            sel = 0;
            for (int i = 0; i < n; i++) {
                doc_items[i] = names[modes[i] + 1];
                if (modes[i] == (dmd > 8 ? 8 : dmd)) sel = i;
            }
            if (vv_combo("##vv_mode", _("Mode: %s"), doc_items, n, &sel)) vv_edit_set_mode(modes[sel]);
        }
        ui_test_mark("vv.mode");
        vv_tip(!doc ? _("Display mode of the view. The machine does not change.")
                    : (png ? _("Display mode the PNG picture is converted to.")
                           : _("Display mode of the picture. The bytes of the planes do not change.")));
        vv_group_end(0);
        if (png) {
            vv_group_begin(6, x_end);
            const char *colors[2] = {_("best for the picture"), _("palette below")};
            int pick = vv_doc_info()->best_palette ? 0 : 1;
            if (vv_combo("##vv_colors", _("Colors: %s"), colors, 2, &pick)) vv_doc_set_best_palette(pick == 0);
            ui_test_mark("vv.colors");
            vv_tip(_("How the PNG picture is converted: choose the colors by the picture, or use the nearest colors of the palette below the picture."));
            vv_group_end(6);
        }

        vv_group_begin(5, x_end);
        const char *palettes[VRAM_VIEW_PAL_COUNT] = {doc ? _("of the picture") : _("as the machine"), _("Custom"), _("Identity"), "BASIC", _("Gray by code")};
        ImGui::BeginDisabled((dmd & 0x08) != 0);
        (void)vv_combo("##vv_palette", _("Palette: %s"), palettes, VRAM_VIEW_PAL_COUNT, &o->palette);
        ui_test_mark("vv.palette");
        ImGui::EndDisabled();
        vv_tip((dmd & 0x08) ? _("The MZ-700 text mode does not use it.")
                            : _("Palette of the view. Identity: color = code of the dot. BASIC: the default palette of BASIC 1Z-016."));
        vv_group_end(5);

        const bool text = (dmd & 0x08) != 0;
        if (!doc) { /* roviny obrázku leží bez scrollu */
            vv_group_begin(1, x_end);
            const char *scroll[2] = {_("as the machine"), _("off")};
            ImGui::BeginDisabled(text);
            (void)vv_combo("##vv_scroll", _("Scroll: %s"), scroll, 2, &o->scroll);
            ui_test_mark("vv.scroll");
            ImGui::EndDisabled();
            vv_tip(text ? _("The MZ-700 text mode does not use it.") : _("HW scroll of the machine, or the VRAM from offset 0."));
            vv_group_end(1);
        }

        vv_group_begin(2, x_end);
        vv_label(_("Planes"));
        ImGui::SameLine(0.0f, gap);
        bool on[4];
        for (int i = 0; i < 4; i++) on[i] = (o->plane_mask >> i) & 1;
        ImGui::BeginDisabled((dmd & 0x08) != 0);
        ImGui::SetNextItemWidth(ui_toggle_chips_fit_width(k_planes, 4));
        const unsigned unused = text ? 0u : ~vram_pic_mode_planes(dmd) & 0x0Fu;
        if (ui_toggle_chips_ex("##vv_planes", k_planes, on, 4, unused)) {
            o->plane_mask = 0;
            for (int i = 0; i < 4; i++) o->plane_mask |= on[i] ? 1 << i : 0;
        }
        ui_test_mark("vv.planes");
        ImGui::EndDisabled();
        vv_group_end(2);
        char tip[512];
        snprintf(tip, sizeof(tip), "%s%s%s",
                 text ? _("The MZ-700 text mode does not use it.")
                      : (doc ? _("Planes the picture is made of and that drawing writes. A plane that is off reads as 0 and does not change.")
                             : _("Planes the picture is made of. A plane that is off reads as 0.")),
                 unused ? "\n" : "", unused ? _("The display mode does not use the dimmed planes.") : "");
        vv_tip(tip);
    } else if (o->kind == VRAM_VIEW_RAW) {
        vv_group_begin(3, x_end);
        (void)vv_combo("##vv_raw_plane", _("Plane: %s"), k_planes, 4, &o->raw_plane);
        ui_test_mark("vv.raw_plane");
        vv_tip(_("Plane to show, 8192 bytes."));
        ImGui::SameLine(0.0f, gap);
        vv_label(_("Bytes per row"));
        ImGui::SameLine(0.0f, gap);
        ImGui::SetNextItemWidth(ui_px(140.0f));
        (void)ui_stepper_int("##vv_raw_width", &o->raw_width, VRAM_VIEW_RAW_WIDTH_MIN, VRAM_VIEW_RAW_WIDTH_MAX, 1, NULL);
        vv_tip(_("Bytes in one row of the picture."));
        vv_group_end(3);
    }

    vv_group_begin(4, x_end);
    const char *zooms[VRAM_VIEWER_ZOOM_MAX + 1] = {_("Fit"), "1x", "2x", "3x", "4x", "5x", "6x", "7x", "8x"};
    (void)vv_combo("##vv_zoom", _("Zoom: %s"), zooms, VRAM_VIEWER_ZOOM_MAX + 1, &s_vv.opts.zoom);
    ui_test_mark("vv.zoom");
    vv_tip(_("Fit: the largest zoom that shows the whole picture."));
    ImGui::SameLine(0.0f, gap);
    const char *grids[3] = {_("off"), "8 x 8", _("pixels")};
    (void)vv_combo("##vv_grid", _("Grid: %s"), grids, 3, &s_vv.opts.grid);
    ui_test_mark("vv.grid");
    vv_tip(_("Grid of 8 x 8 dots, or also single dots (from 4 screen pixels per dot)."));
    vv_group_end(4);
    ui_gap(4.0f);
}

/* ================================================================
 * Obraz
 * ================================================================ */

/** @brief Smaže texturu zavřeného okna, jakmile ji žádný rozdělaný snímek nekreslí. */
static void vv_tex_collect(void)
{
    if (!s_vv.tex_dead || s_vv.dead_frame == ImGui::GetFrameCount()) return;
#ifndef MZTEST_HEADLESS
    const GLuint t = (GLuint)s_vv.tex_dead;
    glDeleteTextures(1, &t);
#endif
    s_vv.tex_dead = 0;
}

/** @brief Zruší texturu a příznak selhání. */
static void vv_tex_release(void)
{
#ifndef MZTEST_HEADLESS
    if (s_vv.tex) {
        const GLuint t = (GLuint)s_vv.tex;
        glDeleteTextures(1, &t);
    }
#endif
    s_vv.tex = 0;
    s_vv.tex_w = s_vv.tex_h = 0;
    s_vv.tex_failed = false;
}

/** @brief Nahraje obraz @ref s_img do textury v barvách pohledu (body bez dat průhledné). */
static void vv_tex_upload(int w, int h)
{
#ifdef MZTEST_HEADLESS
    (void)w;
    (void)h;
#else
    if (s_vv.tex && (s_vv.tex_w != w || s_vv.tex_h != h)) vv_tex_release();
    if (s_vv.tex_failed) return;
    uint8_t *p = s_rgba;
    for (int i = 0; i < w * h; i++, p += 4) {
        const bool data = s_img[i] < VRAM_VIEW_NO_DATA;
        const uint32_t c = data ? s_vv.view_rgb[s_img[i]] : 0u;
        p[0] = (uint8_t)(c >> 16);
        p[1] = (uint8_t)(c >> 8);
        p[2] = (uint8_t)c;
        p[3] = data ? 0xFF : 0x00;
    }
    GLuint t = (GLuint)s_vv.tex;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (!t) {
        glGenTextures(1, &t);
        if (!t) {
            s_vv.tex_failed = true;
            return;
        }
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); /* jen zmenšení 0,5x */
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, s_rgba);
        s_vv.tex = (unsigned)t;
        s_vv.tex_w = w;
        s_vv.tex_h = h;
    } else {
        glBindTexture(GL_TEXTURE_2D, t);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, s_rgba);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
#endif
}

/** @brief Složí obraz a při změně obsahu nebo barev obnoví texturu. */
static void vv_update_image(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_LAYOUT *l)
{
    const size_t size = (size_t)l->w * (size_t)l->h;
    vram_view_render(snap, &s_vv.opts.view, l, s_new);
    if (s_vv.img_valid && s_vv.img_w == l->w && s_vv.img_h == l->h && memcmp(s_new, s_img, size) == 0
        && memcmp(s_vv.img_rgb, s_vv.view_rgb, sizeof(s_vv.img_rgb)) == 0)
        return;
    memcpy(s_img, s_new, size);
    memcpy(s_vv.img_rgb, s_vv.view_rgb, sizeof(s_vv.img_rgb));
    s_vv.img_w = l->w;
    s_vv.img_h = l->h;
    s_vv.img_valid = true;
    vv_tex_upload(l->w, l->h);
#ifdef MZTEST_HEADLESS
    s_test.renders++;
#endif
}

/** @brief Upozornění k paletě pohledu (čísla 4 až 6 v st_VRAM_VIEWER_TEST::notice), 0 = žádné. */
static int vv_notice_palette(const st_VRAM_VIEW_SNAP *snap, int dmd)
{
    st_VRAM_VIEW_OPTS *o = &s_vv.opts.view;
    st_VRAM_SIM_PALETTE pal;
    unsigned used = 0;
    bool single = false;
    if (vv_has_palette(snap)) {
        vram_view_palette(snap, o, dmd, &pal);
        used = vram_view_palette_used(dmd, pal.palgrp);
        int first = -1;
        single = vram_view_mode_codes(dmd) < 16 && (o->palette == VRAM_VIEW_PAL_MACHINE || o->palette == VRAM_VIEW_PAL_CUSTOM);
        for (int i = 0; i < 4; i++) {
            if (!(used >> i & 1u)) continue;
            if (first < 0) first = pal.plt[i];
            else if (pal.plt[i] != first) single = false;
        }
    }
    if (!single) s_vv.single_since = -1.0;
    else if (s_vv.single_since < 0.0) s_vv.single_since = ImGui::GetTime();
    if (!vv_has_palette(snap)) return 0;

    if (o->palette == VRAM_VIEW_PAL_MACHINE && (snap->dmd & 0x08)) {
        if (ui_notice_bar("vv_notice", _("The machine is in the MZ-700 mode: this is the last palette set, leaving the mode overwrites it."),
                          _L("Use Identity##vv_use_identity"), NULL))
            o->palette = VRAM_VIEW_PAL_IDENTITY;
        return 4;
    }
    const st_VRAM_SIM_PALETTE *lp = &s_vv.live.palette;
    if (o->palette != VRAM_VIEW_PAL_MACHINE && o->palette != VRAM_VIEW_PAL_GRAY && s_vv.live.dmd == 7
        && ((!(used & 0x02u) && lp->plt[1] != lp->plt[0]) || ((used & 0x0Cu) == 0x08u && lp->plt[2] != lp->plt[3]))) {
        (void)ui_notice_bar("vv_notice", _("Display mode 0x07 of the machine: writing PLT0 also changes PLT1, writing PLT3 also changes PLT2."), NULL,
                            NULL);
        return 5;
    }
    if (single && ImGui::GetTime() - s_vv.single_since >= VV_SINGLE_TIME) {
        if (ui_notice_bar("vv_notice", _("All used palette entries have the same color."), _L("Use Identity##vv_use_identity"), NULL))
            o->palette = VRAM_VIEW_PAL_IDENTITY;
        return 6;
    }
    return 0;
}

/**
 * @brief Pruh upozornění nad obrazem (nejvýš jeden). Otevřený obrázek má přednost: okno neukazuje stroj.
 * @return Číslo pruhu (st_VRAM_VIEWER_TEST::notice).
 */
static int vv_notice(const st_VRAM_VIEW_SNAP *snap)
{
    const st_VRAM_VIEW_OPTS *o = &s_vv.opts.view;
    const int dmd = vram_view_dmd(snap, o);
    if (vv_doc_open()) {
        s_vv.single_since = -1.0;
        /* při kreslení by pruh s další řadou lišty ubral obrazu zvětšení; obrázek hlásí rám, karta i stavový řádek */
        if (vv_edit_active(o)) return 0;
        char text[384];
        snprintf(text, sizeof(text), _("Showing the picture %s, not the machine."), vv_doc_info()->name);
        (void)ui_notice_bar("vv_notice", text, NULL, NULL);
        return 7;
    }
    if (!snap->has_exvram && (vram_view_planes_used(snap, o) & 0x0Cu)) {
        (void)ui_notice_bar("vv_notice", _("The VRAM extension is not installed: planes III and IV read as 0xFF."), NULL, NULL);
        return 1;
    }
    if (o->kind == VRAM_VIEW_FRAMES && !vram_view_mode_has_frames(dmd)) {
        (void)ui_notice_bar("vv_notice", _("This display mode has no frames A and B."), NULL, NULL);
        return 2;
    }
    if ((o->kind == VRAM_VIEW_SCREEN || o->kind == VRAM_VIEW_FRAMES) && dmd >= 0x0C) {
        (void)ui_notice_bar("vv_notice", _("Display mode 0x0C to 0x0F: the machine draws the cells differently; the map shows the characters only."),
                            NULL, NULL);
        return 3;
    }
    return vv_notice_palette(snap, dmd);
}

/**
 * @brief Zvětšení: pevné, nebo největší, se kterým se obraz vejde a body dat mají celý počet bodů obrazovky
 *        (celé, u dat šířky 320 i s krokem 0,5); nevejde-li se ani 1:1, poloviční,
 *        a když ani to ne, podle místa (nejméně VV_ZOOM_MIN).
 */
static float vv_zoom(const st_VRAM_VIEW_LAYOUT *l, float avail_w, float avail_h)
{
    if (s_vv.opts.zoom != VRAM_VIEWER_ZOOM_FIT) return (float)s_vv.opts.zoom;
    const float fx = avail_w / (float)l->w;
    const float fy = avail_h / (float)(l->h * l->y_aspect);
    const float fit = fx < fy ? fx : fy, z = floorf(fit);
    if (z < 1.0f) return fit >= VV_ZOOM_HALF ? VV_ZOOM_HALF : ImMax(fit, VV_ZOOM_MIN);
    /* bod režimu 320 x 200 je při 1x dvojnásobný, s krokem 0,5 má pořád celý počet bodů obrazovky */
    if (l->tiles > 0 && l->tile[0].x_scale == 2 && z < (float)VV_FIT_MAX) return floorf(fit * 2.0f) * 0.5f;
    return z > (float)VV_FIT_MAX ? (float)VV_FIT_MAX : z;
}

/** @brief Řada dlaždice shora (nad každou řadou je místo na popisky). */
static int vv_tile_row(const st_VRAM_VIEW_LAYOUT *l, int tile)
{
    int row = 0;
    for (int i = 1; i <= tile; i++) row += l->tile[i].y0 > l->tile[i - 1].y0 ? 1 : 0;
    return row;
}

/**
 * @brief Poloha obrazu na obrazovce.
 *
 * Bod obrazu (x, y) dlaždice i leží na `o.x + x * ux`, `o.y + y * uy + strip * (řada + 1)`.
 */
typedef struct st_VV_MAP {
    ImVec2 o;     /**< levý horní roh oblasti obrazu */
    float ux, uy; /**< velikost bodu obrazu na obrazovce */
    float strip;  /**< výška pruhu popisků nad každou řadou dlaždic, 0 = bez popisků */
} st_VV_MAP;

/** @brief Výška popisků nad bodem dlaždice v px obrazovky. */
static float vv_tile_fixed(const st_VRAM_VIEW_LAYOUT *l, const st_VV_MAP *m, int tile)
{
    return m->strip * (float)(vv_tile_row(l, tile) + 1);
}

/** @brief Obdélník dlaždice na obrazovce (x, y = levý horní roh, z, w = pravý dolní). */
static ImVec4 vv_tile_rect(const st_VRAM_VIEW_LAYOUT *l, const st_VV_MAP *m, int tile)
{
    const st_VRAM_VIEW_TILE *t = &l->tile[tile];
    const float x = m->o.x + (float)t->x0 * m->ux;
    const float y = m->o.y + (float)t->y0 * m->uy + vv_tile_fixed(l, m, tile);
    return ImVec4(x, y, x + (float)(t->w * t->x_scale) * m->ux, y + (float)t->h * m->uy);
}

/** @brief Popisek dlaždice pohledu Planes nebo Frames. */
static void vv_tile_label(const st_VRAM_VIEW_TILE *t, char *buf, size_t size)
{
    if (t->plane >= 0) snprintf(buf, size, _("Plane: %s"), k_planes[t->plane]);
    else snprintf(buf, size, _("Frame %s"), (t->dmd & 1) ? "B" : "A");
}

/** @brief Posune výběr o krok v bodech dat; přes mezeru přeskočí do sousední dlaždice. */
static void vv_move_sel(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_LAYOUT *l, int dx, int dy)
{
    st_VRAM_VIEW_PIXEL px;
    if (!s_vv.sel) {
        s_vv.sel = true;
        s_vv.sel_x = s_vv.sel_y = 0;
        return;
    }
    int x = s_vv.sel_x, y = s_vv.sel_y;
    if (dx && vram_view_pixel(snap, &s_vv.opts.view, l, x, y, &px)) dx *= l->tile[px.tile].x_scale;
    for (int i = 0; i <= VRAM_VIEW_GAP; i++) {
        x += dx;
        y += dy;
        if (vram_view_pixel(snap, &s_vv.opts.view, l, x, y, &px)) {
            s_vv.sel_x = x;
            s_vv.sel_y = y;
            return;
        }
    }
}

/** @brief Klávesa F zmrazí nebo pustí pohled; platí v celém okně, ne při psaní do pole. */
static void vv_key_freeze(void)
{
    const ImGuiIO &io = ImGui::GetIO();
    if (vv_doc_open()) return;
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || io.WantTextInput || ui_popup_was_open_last_frame()) return;
    if (io.KeyAlt || io.KeyCtrl || io.KeyShift || !ImGui::IsKeyPressed(ImGuiKey_F, false)) return;
    s_vv.frozen = !s_vv.frozen;
    ui_window_key_consume(ImGuiKey_F);
}

/** @brief Šipky obrazu s fokusem posouvají výběr (Shift = po 8). */
static void vv_keys(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_LAYOUT *l, ImGuiID owner)
{
    static const ImGuiKey nav[4] = {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_UpArrow, ImGuiKey_DownArrow};
    static const int dir[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (ImGuiKey k : nav) ImGui::SetKeyOwner(k, owner);
    if (ui_popup_was_open_last_frame()) return;
    const ImGuiIO &io = ImGui::GetIO();
    if (io.KeyAlt || io.KeyCtrl) return;
    for (int i = 0; i < 4; i++) {
        if (!ImGui::IsKeyPressed(nav[i], ImGuiInputFlags_Repeat, owner)) continue;
        for (int n = io.KeyShift ? 8 : 1; n > 0; n--) vv_move_sel(snap, l, dir[i][0], dir[i][1]);
        s_vv.reveal = true;
    }
}

/** @brief Ctrl + kolečko mění zvětšení o 1; bod pod myší zůstane pod myší. */
static void vv_wheel(float zoom, bool hovered, ImGuiID owner, const st_VV_MAP *m, float fixed)
{
    const ImVec2 origin = m->o;
    const float ux = m->ux, uy = m->uy;
    ImGuiWindow *win = ImGui::GetCurrentWindow();
    ImGuiIO &io = ImGui::GetIO();
    if (s_vv.anchor) {
        ImGui::SetScrollX(origin.x - win->Pos.x + win->Scroll.x + s_vv.anchor_u * ux - s_vv.anchor_px);
        ImGui::SetScrollY(origin.y - win->Pos.y + win->Scroll.y + s_vv.anchor_v * uy + s_vv.anchor_fixed - s_vv.anchor_py);
        s_vv.anchor = false;
    }
    if (!hovered || !io.KeyCtrl) return;
    ImGui::SetKeyOwner(ImGuiKey_MouseWheelY, owner);
    ImGui::SetKeyOwner(ImGuiKey_MouseWheelX, owner);
    if (io.MouseWheel == 0.0f) return;
    /* z poloviny jde nahoru na 1x; pod 1x je jen Fit */
    float z = io.MouseWheel > 0.0f ? floorf(zoom) + 1.0f : zoom - 1.0f;
    if (z < 1.0f) z = zoom < 1.0f ? zoom : 1.0f;
    if (z > (float)VRAM_VIEWER_ZOOM_MAX) z = (float)VRAM_VIEWER_ZOOM_MAX;
    if (z == zoom) return;
    s_vv.opts.zoom = (int)z;
    s_vv.anchor = true;
    s_vv.anchor_u = (io.MousePos.x - origin.x) / ux;
    s_vv.anchor_v = (io.MousePos.y - origin.y - fixed) / uy;
    s_vv.anchor_fixed = fixed;
    s_vv.anchor_px = io.MousePos.x - win->Pos.x;
    s_vv.anchor_py = io.MousePos.y - win->Pos.y;
}

/** @brief Mřížka jedné dlaždice; čáry jen ve viditelné části. */
static void vv_draw_grid(ImDrawList *dl, const st_VRAM_VIEW_TILE *t, const ImVec4 &r, float ux, float uy)
{
    const float dx = ux * (float)t->x_scale; /* bod dat na obrazovce */
    const float x0 = r.x, y0 = r.y, x1 = r.z, y1 = r.w;
    if (dx < 1.0f || uy < 1.0f) return; /* zmenšený obraz: čáry by ho zakryly */
    const ImVec2 cmin = dl->GetClipRectMin(), cmax = dl->GetClipRectMax();
    const bool pixels = s_vv.opts.grid == VRAM_VIEWER_GRID_PIXELS && dx >= VV_PIXEL_GRID_MIN && uy >= VV_PIXEL_GRID_MIN;
    for (int pass = pixels ? 0 : 1; pass < 2; pass++) {
        const int step = pass ? 8 : 1;
        const ImU32 col = ui_col(pass ? UI_COL_MUTED : UI_COL_BORDER);
        for (int x = step; x < t->w; x += step) {
            const float px = x0 + (float)x * dx; /* půl bodu přidá AddLine() */
            if (px >= cmin.x && px <= cmax.x) dl->AddLine(ImVec2(px, y0), ImVec2(px, y1), col);
        }
        for (int y = step; y < t->h; y += step) {
            const float py = y0 + (float)y * uy;
            if (py >= cmin.y && py <= cmax.y) dl->AddLine(ImVec2(x0, py), ImVec2(x1, py), col);
        }
    }
}

/** @brief Meze okna scrollu (SSA, SEA) jako čáry přes dlaždici režimu; jen když pohled scroll používá. */
static void vv_draw_scroll(ImDrawList *dl, const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_TILE *t, const ImVec4 &tr, float uy)
{
    if (t->plane >= 0 || (t->dmd & 0x08) || !snap->scroll_enabled || s_vv.opts.view.scroll != VRAM_VIEW_SCROLL_MACHINE) return;
    const int rows[2] = {snap->scroll_ssa / 40, snap->scroll_sea / 40};
    const float x0 = tr.x, x1 = tr.z;
    for (int r : rows) {
        if (r > t->h) continue;
        const float y = tr.y + (float)r * uy;
        dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), IM_COL32_BLACK, 3.0f);
        dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), ui_col(UI_COL_AMBER), 1.0f);
    }
}

/** @brief Leží paprsek v obrazu 640 x 200? */
static bool vv_beam_in_picture(const st_VRAM_VIEW_SNAP *snap)
{
    return snap->beam_known && snap->beam_x >= 0 && snap->beam_x < 640 && snap->beam_y >= 0 && snap->beam_y < 200;
}

/** @brief Poloha paprsku při pauze: čára řádku a značka sloupce; jen v pohledu Screen stroje. */
static void vv_draw_beam(ImDrawList *dl, const st_VRAM_VIEW_SNAP *snap, const ImVec4 &tr, float uy)
{
    if (s_vv.opts.view.kind != VRAM_VIEW_SCREEN || vv_doc_open() || !vv_beam_in_picture(snap)) return;
    const float y = floorf(tr.y + ((float)snap->beam_y + 0.5f) * uy);
    const float x = floorf(tr.x + ((float)snap->beam_x + 0.5f) * (tr.z - tr.x) / 640.0f);
    const float d = ui_px(5.0f);
    /* plné obdélníky: jednobodová čára by se vyhlazením mohla rozplynout */
    dl->AddRectFilled(ImVec2(tr.x, y - 1.0f), ImVec2(tr.z, y + 2.0f), IM_COL32_BLACK);
    dl->AddRectFilled(ImVec2(tr.x, y), ImVec2(tr.z, y + 1.0f), ui_col(UI_COL_GREEN_TEXT));
    dl->AddCircleFilled(ImVec2(x, y), d + 1.0f, IM_COL32_BLACK);
    dl->AddCircleFilled(ImVec2(x, y), d, ui_col(UI_COL_GREEN_TEXT));
#ifdef MZTEST_HEADLESS
    s_test.beam = ImVec2(x, y);
#endif
}

/** @brief Zkopíruje hodnotu do schránky jako 0xNNNN a ohlásí to. */
static void vv_copy(unsigned value)
{
    char t[16], msg[96];
    snprintf(t, sizeof(t), "0x%04X", value);
    ImGui::SetClipboardText(t);
    snprintf(msg, sizeof(msg), _("Copied %s"), t);
    vv_message(msg, UI_STATUS_IDLE);
}

/**
 * @brief Nabídka bodu `s_vv.menu_px`: jeho bajty v Memory Browseru, kopie adresy CPU a offsetu.
 *
 * V textu MZ-700 leží oba bajty v rovině I, popisky proto místo roviny říkají znak a atribut.
 */
static void vv_point_menu(void)
{
    if (!ImGui::BeginPopup("##vv_point_menu")) return;
    const st_VRAM_VIEW_PIXEL *px = &s_vv.menu_px;
    const bool text = px->cell_col >= 0;
    char label[160];
    for (int i = 0; i < px->n; i++) {
        const st_VRAM_VIEW_BYTE *b = &px->byte[i];
        if (text)
            snprintf(label, sizeof(label),
                     i ? _("Show the attribute, offset 0x%04X in Memory Browser") : _("Show the character, offset 0x%04X in Memory Browser"),
                     (unsigned)b->offset);
        else snprintf(label, sizeof(label), _("Show plane %s, offset 0x%04X in Memory Browser"), k_planes[b->plane], (unsigned)b->offset);
        ImGui::PushID(i);
        if (ImGui::Selectable(label)) membrowser_window_show_at(REGION_KIND_VRAM_PHYS_PLANE, b->plane, b->offset);
        ImGui::PopID();
        if (i == 0) ui_test_mark("vv.menu_show");
    }
    ImGui::Separator();
    /* roviny téhož bodu mají adresu i offset zpravidla společné: každá hodnota jen jednou */
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < px->n; i++) {
            const int v = pass ? px->byte[i].offset : px->byte[i].cpu_addr;
            bool skip = v < 0;
            for (int j = 0; j < i; j++) skip |= v == (pass ? px->byte[j].offset : px->byte[j].cpu_addr);
            if (skip) continue;
            const char *fmt = pass ? _("Copy plane offset 0x%04X") : _("Copy CPU address 0x%04X");
            if (text && i) fmt = pass ? _("Copy plane offset of the attribute 0x%04X") : _("Copy CPU address of the attribute 0x%04X");
            else if (text) fmt = pass ? _("Copy plane offset of the character 0x%04X") : _("Copy CPU address of the character 0x%04X");
            snprintf(label, sizeof(label), fmt, (unsigned)v);
            ImGui::PushID(4 + pass * 4 + i);
            if (ImGui::Selectable(label)) vv_copy((unsigned)v);
            ImGui::PopID();
            if (i == 0) ui_test_mark(pass ? "vv.menu_offset" : "vv.menu_cpu");
        }
    }
    ImGui::EndPopup();
}

/** @brief Oblast obrazu: textura, popisky dlaždic, mřížka, meze scrollu, výběr, myš a klávesy. */
static void vv_canvas(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_LAYOUT *l, ImVec2 size)
{
    const float pad = ui_px(VV_PAD);
    st_VV_MAP map;
    map.strip = 0.0f;
    if (l->tiles > 1) {
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        map.strip = ceilf(ImGui::GetTextLineHeight() + ui_px(VV_LABEL_PAD));
        ImGui::PopFont();
    }
    const float strips = map.strip * (float)(vv_tile_row(l, l->tiles - 1) + 1);
    const float zoom = vv_zoom(l, size.x - 2.0f * pad - 2.0f, size.y - 2.0f * pad - 2.0f - strips);
    map.ux = zoom;
    map.uy = zoom * (float)l->y_aspect;
    s_vv.zoom = zoom;
    vv_update_image(snap, l);

    const bool not_live = s_vv.frozen || vv_doc_open();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui_col(UI_COL_CARD));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(not_live ? UI_COL_AMBER : UI_COL_BORDER));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, not_live ? 2.0f : 1.0f); /* zmrazení a obrázek: jantarově a tlustěji */
    const bool visible = ImGui::BeginChild("##vv_canvas", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
#ifdef MZTEST_HEADLESS
    s_test.beam = ImVec2(-1.0f, -1.0f);
#endif
    if (visible) {
        ImGuiWindow *win = ImGui::GetCurrentWindow();
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 isz((float)l->w * map.ux, (float)l->h * map.uy + strips);
        /* obraz menší než oblast uprostřed */
        const ImVec2 av = ImGui::GetContentRegionAvail();
        const float ox = av.x > isz.x + 2.0f * pad ? (av.x - isz.x) * 0.5f : pad;
        const float oy = av.y > isz.y + 2.0f * pad ? (av.y - isz.y) * 0.5f : pad;
        map.o = ImVec2(floorf(origin.x + ox), floorf(origin.y + oy));
        const ImVec2 e(map.o.x + isz.x, map.o.y + isz.y);

        ImGui::SetCursorScreenPos(map.o);
        const bool edit = vv_edit_takes_mouse(&s_vv.opts.view);
        ImGui::InvisibleButton("##vv_hit", isz, edit ? ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight : ImGuiButtonFlags_None);
        ui_test_mark("vv.canvas");
        const ImGuiID hit = ImGui::GetItemID();
        const bool hovered = ImGui::IsItemHovered() && ImGui::IsMousePosValid();
        st_VRAM_VIEW_PIXEL px;
        float fixed = 0.0f;
        bool menu = false, menu_key = false;
        if (hovered) {
            const ImVec2 m = ImGui::GetIO().MousePos;
            for (int i = 0; i < l->tiles; i++) {
                const ImVec4 r = vv_tile_rect(l, &map, i);
                if (m.x < r.x || m.x >= r.z || m.y < r.y || m.y >= r.w) continue;
                fixed = vv_tile_fixed(l, &map, i);
                const int x = (int)floorf((m.x - map.o.x) / map.ux), y = (int)floorf((m.y - map.o.y - fixed) / map.uy);
                if (!vram_view_pixel(snap, &s_vv.opts.view, l, x, y, &px)) break;
                s_vv.hover_x = x;
                s_vv.hover_y = y;
                if (edit) break; /* tlačítka patří nástroji */
                menu = ImGui::IsMouseClicked(ImGuiMouseButton_Right);
                if (menu || (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left))) {
                    s_vv.sel = true;
                    s_vv.sel_x = x;
                    s_vv.sel_y = y;
                }
                break;
            }
        }
        const ImVec4 tr = vv_tile_rect(l, &map, 0);
        const st_VV_EDIT_MAP em = {ImVec2(tr.x, tr.y), map.ux * (float)l->tile[0].x_scale, map.uy};
        if (edit) vv_edit_mouse(&s_vv.opts.view, &em, hovered);
        vv_wheel(zoom, hovered, hit, &map, fixed);
        if (ImGui::GetFocusID() == hit && ImGui::IsWindowFocused()) {
            vv_keys(snap, l, hit);
            menu_key = s_vv.sel && !ui_popup_was_open_last_frame()
                       && (ImGui::IsKeyPressed(ImGuiKey_Menu, false) || (ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_F10, false)));
        }

        for (int i = 0; i < l->tiles; i++) {
            const st_VRAM_VIEW_TILE *t = &l->tile[i];
            const ImVec4 r = vv_tile_rect(l, &map, i);
#ifdef MZTEST_HEADLESS
            s_test.tile_rect[i] = r;
#endif
            /* okraj oddělí černý obraz od podkladu */
            dl->AddRect(ImVec2(r.x - 1.0f, r.y - 1.0f), ImVec2(r.z + 1.0f, r.w + 1.0f), ui_col(UI_COL_BORDER_CONTROL));
            if (s_vv.tex) {
                const ImVec2 uv0((float)t->x0 / (float)l->w, (float)t->y0 / (float)l->h);
                const ImVec2 uv1((float)(t->x0 + t->w * t->x_scale) / (float)l->w, (float)(t->y0 + t->h) / (float)l->h);
                if (zoom >= 1.0f) ui_draw_sampler_nearest_begin(dl); /* zmenšený obraz sousední body průměruje */
                dl->AddImage((ImTextureID)(intptr_t)s_vv.tex, ImVec2(r.x, r.y), ImVec2(r.z, r.w), uv0, uv1);
                if (zoom >= 1.0f) ui_draw_sampler_nearest_end(dl);
            }
            if (map.strip > 0.0f) {
                char label[64];
                vv_tile_label(t, label, sizeof(label));
                ImGui::PushFont(NULL, UI_FONT_SMALL);
                dl->AddText(ImVec2(r.x, floorf(r.y - map.strip)), ui_col(UI_COL_TEXT_SECONDARY), label);
                ImGui::PopFont();
            }
            if (s_vv.opts.grid != VRAM_VIEWER_GRID_OFF) vv_draw_grid(dl, t, r, map.ux, map.uy);
            vv_draw_scroll(dl, snap, t, r, map.uy);
            vv_draw_beam(dl, snap, r, map.uy);
        }
        if (vv_edit_active(&s_vv.opts.view)) vv_edit_draw(dl, &em);
        const bool have_sel = s_vv.sel && vram_view_pixel(snap, &s_vv.opts.view, l, s_vv.sel_x, s_vv.sel_y, &px);
        if (have_sel) {
            const st_VRAM_VIEW_TILE *t = &l->tile[px.tile];
            const ImVec4 r = vv_tile_rect(l, &map, px.tile);
            const ImVec2 a(r.x + (float)(px.x * t->x_scale) * map.ux, r.y + (float)px.y * map.uy);
            const ImVec2 b(a.x + (float)t->x_scale * map.ux, a.y + map.uy);
            dl->AddRect(ImVec2(a.x - 2.5f, a.y - 2.5f), ImVec2(b.x + 2.5f, b.y + 2.5f), IM_COL32_BLACK, 0.0f, 1.0f);
            dl->AddRect(ImVec2(a.x - 1.0f, a.y - 1.0f), ImVec2(b.x + 1.0f, b.y + 1.0f), ui_col(UI_COL_ACCENT), 0.0f, 2.0f);
            const ImRect box(a.x - 4.0f, a.y - 4.0f, b.x + 4.0f, b.y + 4.0f);
            if (menu_key) {
                /* bod může být odrolovaný: nabídka zůstane u obrazu a bod se doroluje */
                const ImRect in = win->InnerRect;
                ImGui::SetNextWindowPos(ImVec2(ImClamp(b.x + 4.0f, in.Min.x, in.Max.x), ImClamp(b.y + 4.0f, in.Min.y, in.Max.y)), ImGuiCond_Appearing);
                s_vv.reveal = true;
            }
            if (menu || menu_key) {
                s_vv.menu_px = px;
                ImGui::OpenPopup("##vv_point_menu");
            }
            if (s_vv.reveal) ImGui::ScrollToRect(win, box, ImGuiScrollFlags_KeepVisibleEdgeX | ImGuiScrollFlags_KeepVisibleEdgeY);
#ifdef MZTEST_HEADLESS
            s_test.sel_visible = win->InnerRect.Contains(box);
#endif
        }
        vv_point_menu();
        s_vv.reveal = false;
        ImGui::SetCursorScreenPos(e);
        ImGui::Dummy(ImVec2(pad, pad));
    }
    ImGui::EndChild();
}

/* ================================================================
 * Karty
 * ================================================================ */

/**
 * @brief Začne kartu pravého sloupce s nadpisem; vv_card_end() se volá vždy.
 * @return true = obsah se má kreslit.
 */
static bool vv_card_begin(const char *id, const char *caption)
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
    ImGui::PushFont(ui_font_bold(), UI_FONT_SMALL);
    ImGui::PushStyleColor(ImGuiCol_Text, ui_col(UI_COL_TEXT_SECONDARY));
    ImGui::TextUnformatted(upper);
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ui_gap(4.0f);
    return true;
}

/** @brief Ukončí kartu a nechá pod ní mezeru. */
static void vv_card_end(void)
{
    ImGui::EndChild();
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_ROW_GAP)));
}

/** @brief Políčko barvy s hexadecimální hodnotou za ním; záporná hodnota se nepíše. */
static void vv_swatch(ImU32 color, int value)
{
    const float d = ImGui::GetTextLineHeight();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + d, p.y + d), color);
    ImGui::GetWindowDrawList()->AddRect(p, ImVec2(p.x + d, p.y + d), ui_col(UI_COL_BORDER_CONTROL));
    ImGui::Dummy(ImVec2(d, d));
    if (value < 0) return;
    ImGui::SameLine(0.0f, ui_px(4.0f));
    ImGui::PushFont(ui_font_mono(), 0.0f);
    ImGui::Text("0x%X", (unsigned)value);
    ImGui::PopFont();
}

/** @brief Maska rovin slovy ("I, III"), prázdná = "-". */
static void vv_plane_list(unsigned mask, char *buf, size_t size)
{
    size_t n = 0;
    snprintf(buf, size, "-");
    for (int i = 0; i < 4; i++)
        if (mask & (1u << i)) n += (size_t)snprintf(buf + n, size - n, "%s%s", n ? ", " : "", k_planes[i]);
}

/** @brief Karta MACHINE: režim, paleta, border, scroll, formáty WF a RF a poloha paprsku. */
static void vv_card_machine(const st_VRAM_VIEW_SNAP *snap)
{
    if (vv_card_begin("##vv_card_machine", _("Machine state")) && ui_kv_table_begin("vv_machine")) {
        char buf[96], planes[24];
        ui_kv_row("DMD");
        snprintf(buf, sizeof(buf), "0x%02X  %s", (unsigned)snap->dmd, vv_mode_name(snap->dmd));
        ui_kv_text(buf, false, NULL, 0);

        ui_kv_row(_("Palette"));
        for (int i = 0; i < 4; i++) {
            if (i) ImGui::SameLine(0.0f, ui_px(10.0f));
            vv_swatch(vv_color(snap, snap->palette.plt[i]), snap->palette.plt[i]);
        }
        ui_kv_row("PALGRP");
        vv_tip(_("Palette group: which four codes of the 16-color mode go through PLT0-3."));
        snprintf(buf, sizeof(buf), "%u", (unsigned)snap->palette.palgrp);
        ui_kv_text(buf, false, NULL, 0);
        ui_kv_row(_("Border"));
        vv_swatch(vv_color(snap, snap->border), snap->border);

        ui_kv_row(_("HW scroll"));
        if (snap->scroll_enabled) {
            snprintf(buf, sizeof(buf), "SOF 0x%04X  SW 0x%04X", (unsigned)snap->scroll_sof, (unsigned)snap->scroll_sw);
            ui_kv_text(buf, false, NULL, 0);
            ui_kv_row("");
            snprintf(buf, sizeof(buf), "SSA 0x%04X  SEA 0x%04X", (unsigned)snap->scroll_ssa, (unsigned)snap->scroll_sea);
            ui_kv_text(buf, false, NULL, 0);
        } else {
            ui_kv_text(_("off"), true, NULL, 0);
        }

        const char *bank = snap->wfrf_vbank ? "B" : "A";
        ui_kv_row(_("CPU write"));
        vv_tip(_("Write format (WF): mode, planes (\"-\" = none) and the frame A or B in parentheses."));
        vv_plane_list(snap->wf_plane, planes, sizeof(planes));
        snprintf(buf, sizeof(buf), "%s  %s  (%s)", snap->wf_mode < 7u ? _(k_wf_modes[snap->wf_mode]) : "?", planes, bank);
        ui_kv_text(buf, false, NULL, 0);
        ui_kv_row(_("CPU read"));
        vv_tip(_("Read format (RF): kind, planes (\"-\" = none) and the frame A or B in parentheses."));
        vv_plane_list(snap->rf_plane, planes, sizeof(planes));
        snprintf(buf, sizeof(buf), "%s  %s  (%s)", snap->rf_search ? _("search") : _("plane"), planes, bank);
        ui_kv_text(buf, false, NULL, 0);
        ui_kv_row(_("Beam"));
        vv_tip(_("Where the machine draws right now: row and dot of the 640 x 200 picture. Shown while the emulation is paused; the green line marks it "
                 "in the Screen view."));
        if (!snap->beam_known) snprintf(buf, sizeof(buf), "-");
        else if (vv_beam_in_picture(snap)) snprintf(buf, sizeof(buf), "y %d  x %d", snap->beam_y, snap->beam_x);
        else snprintf(buf, sizeof(buf), "%s", _("outside the picture"));
        ui_kv_text(buf, !vv_beam_in_picture(snap), NULL, 0);
        ui_kv_table_end();
    }
    vv_card_end();
}

/** @brief Karta PICTURE otevřeného obrázku místo karty stroje: soubor, režim, roviny, zdroj a shoda barev. */
static void vv_card_picture(const st_VRAM_VIEW_SNAP *snap)
{
    const st_VV_DOC_INFO *d = vv_doc_info();
    if (vv_card_begin("##vv_card_picture", _("Picture")) && ui_kv_table_begin("vv_picture")) {
        char buf[96];
        ui_kv_row(_("File"));
        ui_kv_text(d->name, false, NULL, 0);
        vv_tip(d->name);
        ui_kv_row("DMD");
        snprintf(buf, sizeof(buf), "0x%02X  %s", (unsigned)snap->dmd, vv_mode_name(snap->dmd));
        ui_kv_text(buf, false, NULL, 0);
        ui_kv_row(_("Planes"));
        vv_plane_list(d->plane_mask, buf, sizeof(buf));
        ui_kv_text(buf, false, NULL, 0);
        if (d->png) {
            ui_kv_row("PNG");
            snprintf(buf, sizeof(buf), "%d x %d", d->src_w, d->src_h);
            ui_kv_text(buf, false, NULL, 0);
            ui_kv_row(_("Colors"));
            ui_kv_text(d->exact ? _("exact") : _("nearest"), false, NULL, 0);
            vv_tip(d->exact ? _("The conversion did not change any color.") : _("Some colors were replaced by the nearest color of the machine."));
        }
        ui_kv_row(_("Changes"));
        ui_kv_text(d->dirty ? _("not saved") : C_("changes of the picture", "none"), !d->dirty, NULL, 0);
        ui_kv_table_end();
    }
    vv_card_end();
}

/**
 * @brief Karta PIXEL: poloha, kód a barva bodu, tabulka bajtů, ze kterých bod je.
 * @param px    Bod; bez bodu pod myší i výběru libovolný bod obrazu (určuje jen řádky karty).
 * @param empty true = místo hodnot pomlčky; karta má stejnou výšku, takže karta pod ní neskáče.
 */
static void vv_card_pixel(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_LAYOUT *l, const st_VRAM_VIEW_PIXEL *px, bool empty)
{
    if (vv_card_begin("##vv_card_pixel", _("Pixel"))) {
        const st_VRAM_VIEW_TILE *t = &l->tile[px->tile];
        const bool cell = px->cell_col >= 0;
        char buf[96];
        if (ui_kv_table_begin("vv_pixel")) {
            ui_kv_row(_("Position"));
            snprintf(buf, sizeof(buf), "x %d  y %d", px->x, px->y);
            ui_kv_text(empty ? "-" : buf, empty, NULL, 0);
            ui_kv_row(cell ? _("Cell") : _("Code"));
            if (cell) snprintf(buf, sizeof(buf), "%d, %d", px->cell_col, px->cell_row);
            else if (px->palette_entry >= 0) snprintf(buf, sizeof(buf), "%d  (PLT%d)", px->code, px->palette_entry);
            else snprintf(buf, sizeof(buf), "%d", px->code);
            ui_kv_text(empty ? "-" : buf, empty, NULL, 0);
            if (t->plane < 0) {
                ui_kv_row(_("Color"));
                if (empty) ui_kv_text("-", true, NULL, 0);
                else vv_swatch(vv_rgb(s_vv.view_rgb[px->igrb & 0x0F]), vv_has_palette(snap) && s_vv.opts.view.palette == VRAM_VIEW_PAL_GRAY ? -1 : px->igrb);
            }
            ui_kv_table_end();
        }
        ui_gap(UI_ROW_GAP);
        if (ui_table_begin_ex("vv_bytes", 5, UI_TABLE_ROW_DENSE_H)) {
            ImGui::TableSetupColumn(_("Plane"), ImGuiTableColumnFlags_WidthStretch);
            const char *heads[4] = {_("Offset"), "CPU", _("Value"), _("Bit")};
            static const char *const widest[4] = {"0x0000", "0x0000", "0x00", "0"};
            for (int i = 0; i < 4; i++) {
                /* šířka podle hlavičky i podle nejširší hodnoty; samotný obsah by dlouhý překlad usekl */
                const float w = ImMax(ImGui::CalcTextSize(heads[i]).x, ImGui::CalcTextSize(widest[i]).x);
                ImGui::TableSetupColumn(heads[i], ImGuiTableColumnFlags_WidthFixed, ceilf(w));
            }
            ui_table_headers();
            for (int i = 0; i < px->n; i++) {
                const st_VRAM_VIEW_BYTE *b = &px->byte[i];
                char v[4][16] = {"-", "-", "-", "-"};
                if (!empty) {
                    snprintf(v[0], sizeof(v[0]), "0x%04X", (unsigned)b->offset);
                    if (b->cpu_addr >= 0) snprintf(v[1], sizeof(v[1]), "0x%04X", (unsigned)b->cpu_addr & 0xFFFFu);
                    snprintf(v[2], sizeof(v[2]), "0x%02X", (unsigned)b->value);
                    if (!cell) snprintf(v[3], sizeof(v[3]), "%u", (unsigned)b->bit);
                }
                ui_table_row();
                ImGui::TableSetColumnIndex(0);
                ui_table_text(k_planes[b->plane], false, false);
                for (int c = 0; c < 4; c++) {
                    ImGui::TableSetColumnIndex(c + 1);
                    ui_table_text(v[c], true, v[c][0] == '-');
                }
            }
            ui_table_end();
        }
    }
    vv_card_end();
}

/* ================================================================
 * Pruh palety
 * ================================================================ */

/** @brief Šířky částí pruhu palety; nezávisí na režimu ani na hodnotách, aby se rozvržení za běhu neměnilo. */
typedef struct st_VV_STRIP {
    float text_w;   /**< text vedle políčka */
    float item_w;   /**< políčko s textem */
    float items_w;  /**< čtyři položky s mezerami */
    float combo_w;  /**< PALGRP: popisek a nabídka */
    float border_w; /**< popisek a políčko borderu */
    float button_w; /**< tlačítko Read a u stroje i Write */
    float sep_w;    /**< oddělovač s mezerami */
    int rows;       /**< 1, nebo 2, když se všechno na šířku nevejde */
    float h;        /**< výška pruhu */
} st_VV_STRIP;

/** @brief Jména nabídky PALGRP: kódy, které jdou přes paletu. */
static const char *const k_palgrp[4] = {"0-3", "4-7", "8-11", "12-15"};

/** @brief Změří pruh palety pro šířku @p w. */
static void vv_strip_measure(float w, st_VV_STRIP *m)
{
    const float gap = ui_px(VV_STRIP_GAP), row = ui_px(UI_ROW_GAP);
    ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
    const float code_w = ImGui::CalcTextSize("15").x + ui_px(3.0f + VV_DOT);
    ImGui::PopFont();
    ImGui::PushFont(ui_font_mono(), 0.0f);
    m->text_w = ceilf(ImMax(ImGui::CalcTextSize("0xF").x, code_w));
    ImGui::PopFont();
    m->item_w = ui_px(VV_SWATCH + 4.0f) + m->text_w;
    m->items_w = 4.0f * m->item_w + 3.0f * gap;
    m->combo_w = ceilf(ImGui::CalcTextSize("PALGRP").x) + row + ui_combo_fit_width(k_palgrp, 4);
    m->border_w = ceilf(ImGui::CalcTextSize(_("Border")).x) + row + m->item_w + ui_px(VV_DOT);
    m->button_w = ui_button_icon_fit_width(_L("Read##vv_pal_read"), NULL)
                  + (vv_doc_open() ? 0.0f : row + ui_button_icon_fit_width(_L("Write##vv_pal_write"), NULL));
    m->sep_w = 2.0f * row + 1.0f;
    const float one = m->items_w + m->combo_w + m->border_w + m->button_w + 3.0f * m->sep_w;
    m->rows = one + 2.0f * ui_px(VV_STRIP_PAD_X) + 2.0f <= w ? 1 : 2;
    m->h = 2.0f * ui_px(VV_STRIP_PAD_Y) + (float)m->rows * ui_px(UI_CONTROL_H) + (float)(m->rows - 1) * row;
}

/** @brief Kódy bodu, kterým dává barvu položka palety @p entry; "-" = v režimu se nepoužívá. */
static void vv_entry_codes(int dmd, int palgrp, int entry, char *buf, size_t size)
{
    if (!(vram_view_palette_used(dmd, palgrp) >> entry & 1u)) snprintf(buf, size, "-");
    else if (dmd == 3) snprintf(buf, size, "%s", k_palgrp[entry]); /* celá skupina přes jednu položku */
    else snprintf(buf, size, "%d", dmd == 2 ? palgrp * 4 + entry : entry);
}

/**
 * @brief Před změnou zobrazené palety: převezme ji do vlastní a přepne na ni; je-li vlastní už zvolená, nic nedělá.
 *
 * S otevřeným obrázkem jen přepne na paletu obrázku; barvy mu zapíše až volající, aby vznikl jeden krok undo.
 *
 * @param pal Zobrazená paleta.
 */
static void vv_customize(const st_VRAM_SIM_PALETTE *pal)
{
    st_VRAM_VIEW_OPTS *o = &s_vv.opts.view;
    if (vv_doc_open()) {
        if (o->palette == VRAM_VIEW_PAL_MACHINE) return;
        o->palette = VRAM_VIEW_PAL_MACHINE;
        vv_message(_("The picture took over the colors shown."), UI_STATUS_IDLE);
        return;
    }
    if (o->palette == VRAM_VIEW_PAL_CUSTOM) return;
    for (int i = 0; i < 4; i++) o->custom_plt[i] = pal->plt[i];
    o->custom_palgrp = pal->palgrp;
    o->palette = VRAM_VIEW_PAL_CUSTOM;
    vv_message(_("Custom palette started from the colors shown."), UI_STATUS_IDLE);
}

/**
 * @brief Nastaví barvu položky palety, kterou okno právě upravuje: vlastní paleta, nebo paleta obrázku.
 * @param pal   Zobrazená paleta. @param entry Položka 0..3. @param igrb Barva 0..15.
 */
static void vv_set_entry(const st_VRAM_SIM_PALETTE *pal, int entry, int igrb)
{
    if (!vv_doc_open()) {
        s_vv.opts.view.custom_plt[entry] = igrb;
        return;
    }
    st_VRAM_SIM_PALETTE p = *pal;
    p.plt[entry] = (uint8_t)igrb;
    vv_doc_set_palette(&p);
}

/** @brief Tečka "liší se od stroje". */
static void vv_dot(ImDrawList *dl, float x, float cy)
{
    const float r = ui_px(VV_DOT) * 0.5f;
    dl->AddCircleFilled(ImVec2(x + r, cy), r, ImGui::GetColorU32(ui_col(UI_COL_AMBER)));
}

/**
 * @brief Políčko pruhu s textem vpravo (nahoře @p top, dole @p value); klik nebo Enter otevře výběr barvy.
 * @param index Položka výběru: 0 až 3, nebo VV_PICK_BORDER.
 * @param diff  Kreslit tečku.
 * @return true = otevřít výběr.
 */
static bool vv_strip_item(int index, const st_VV_STRIP *m, ImU32 color, const char *top, const char *value, bool diff)
{
    const float d = ui_px(VV_SWATCH);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImGui::PushID(index);
    const bool pressed = ImGui::InvisibleButton("##vv_entry", ImVec2(m->item_w, d), ImGuiButtonFlags_EnableNav);
    ImGui::PopID();
    const ImVec2 b(p.x + d, p.y + d);
    dl->AddRectFilled(p, b, ImGui::GetColorU32(color), ui_px(UI_RADIUS_CONTROL));
    dl->AddRect(p, b, ImGui::GetColorU32(ui_col(ImGui::IsItemHovered() ? UI_COL_TEXT : UI_COL_BORDER_CONTROL)), ui_px(UI_RADIUS_CONTROL));
    ImGui::PushFont(ui_font_mono(), 0.0f);
    const float x = b.x + ui_px(4.0f), vh = ImGui::GetTextLineHeight();
    const bool alone = !top[0]; /* border: hodnota na střed, tečka za ní */
    const float vw = ImGui::CalcTextSize(value).x;
    dl->AddText(ImVec2(x, floorf(alone ? p.y + (d - vh) * 0.5f : b.y - vh + ui_px(1.0f))), ImGui::GetColorU32(ui_col(UI_COL_TEXT)), value);
    ImGui::PopFont();
    ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
    const float lh = ImGui::GetTextLineHeight();
    const float y = floorf(p.y - ui_px(1.0f));
    dl->AddText(ImVec2(x, y), ImGui::GetColorU32(ui_col(UI_COL_TEXT_SECONDARY)), top);
    if (diff) vv_dot(dl, x + (alone ? vw : ImGui::CalcTextSize(top).x) + ui_px(3.0f), y + lh * 0.5f);
    ImGui::PopFont();
    if (pressed) {
        s_vv.pick = index;
        s_vv.pick_at = p;
    }
    return pressed;
}

/** @brief Svislý oddělovač pruhu; kurzor je za ním ve stejné řadě. */
static void vv_strip_sep(void)
{
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + 1.0f, p.y + ui_px(UI_CONTROL_H)), ui_col(UI_COL_BORDER));
    ImGui::Dummy(ImVec2(1.0f, ui_px(UI_CONTROL_H)));
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
}

/**
 * @brief Výběr z 16 barev nad políčkem; Enter nebo klik barvu zvolí a zavře, Esc zavře bez změny.
 * @param pal    Zobrazená paleta.
 * @param dmd    Grafický režim pohledu (jméno položky).
 * @param border Zobrazený border.
 */
static void vv_picker(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_SIM_PALETTE *pal, int dmd, int border)
{
    ImGui::SetNextWindowPos(ImVec2(s_vv.pick_at.x, s_vv.pick_at.y - ui_px(UI_ROW_GAP)), ImGuiCond_Always, ImVec2(0.0f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui_px2(12.0f, 10.0f));
    const bool open = ImGui::BeginPopup("##vv_picker");
    ImGui::PopStyleVar();
    if (!open) return;
    const bool is_border = s_vv.pick == VV_PICK_BORDER;
    if (!is_border && (vram_view_dmd(snap, &s_vv.opts.view) & 0x08)) { /* stroj přešel do textu MZ-700 */
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const int cur = is_border ? border : pal->plt[s_vv.pick & 3];
    if (is_border) {
        ImGui::TextUnformatted(_("Border"));
    } else {
        char codes[8];
        vv_entry_codes(dmd, pal->palgrp, s_vv.pick & 3, codes, sizeof(codes));
        ImGui::Text(_("PLT%d (code %s)"), s_vv.pick & 3, codes);
    }
    ui_gap(4.0f);
    const float d = ui_px(VV_SWATCH);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImGui::PushFont(ui_font_mono(), UI_FONT_SMALL);
    const float lh = ImGui::GetTextLineHeight();
    for (int c = 0; c < 16; c++) {
        if (c & 7) ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 b(p.x + d, p.y + d);
        ImGui::PushID(c);
        const bool pressed = ImGui::InvisibleButton("##vv_color", ImVec2(d, d + ui_px(2.0f) + lh), ImGuiButtonFlags_EnableNav);
        ImGui::PopID();
        if (c == cur) {
            ImGui::SetItemDefaultFocus();
            /* dvojitý obrys je vidět na světlé i tmavé barvě */
            dl->AddRect(ImVec2(p.x - 3.0f, p.y - 3.0f), ImVec2(b.x + 3.0f, b.y + 3.0f), ui_col(UI_COL_ACCENT), ui_px(UI_RADIUS_CONTROL), 2.0f);
        }
        dl->AddRectFilled(p, b, vv_color(snap, c), ui_px(UI_RADIUS_CONTROL));
        dl->AddRect(p, b, ui_col(c == cur ? UI_COL_PANEL : (ImGui::IsItemHovered() ? UI_COL_TEXT : UI_COL_BORDER_CONTROL)), ui_px(UI_RADIUS_CONTROL));
        char t[4];
        snprintf(t, sizeof(t), "%X", (unsigned)c);
        dl->AddText(ImVec2(floorf(p.x + (d - ImGui::CalcTextSize(t).x) * 0.5f), b.y + ui_px(2.0f)), ui_col(UI_COL_TEXT_SECONDARY), t);
#ifdef MZTEST_HEADLESS
        /* značka si drží ukazatel na jméno */
        static const char *const k_marks[16] = {"vv.color0", "vv.color1", "vv.color2",  "vv.color3",  "vv.color4",  "vv.color5",  "vv.color6",  "vv.color7",
                                                "vv.color8", "vv.color9", "vv.color10", "vv.color11", "vv.color12", "vv.color13", "vv.color14", "vv.color15"};
        ui_test_mark(k_marks[c]);
#endif
        if (!pressed) continue;
        if (is_border && vv_doc_open()) {
            vv_doc_set_border(c);
        } else if (is_border) {
            s_vv.opts.border = c == s_vv.live.border ? -1 : c;
        } else {
            vv_customize(pal);
            vv_set_entry(pal, s_vv.pick & 3, c);
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::PopFont();
    ImGui::EndPopup();
}

/** @brief Tlačítko Read: paleta stroje do vlastní palety, s otevřeným obrázkem do jeho palety. */
static void vv_read_machine(void)
{
    st_VRAM_VIEW_OPTS *o = &s_vv.opts.view;
    if (vv_doc_open()) {
        vv_doc_set_palette(&s_vv.live.palette);
        o->palette = VRAM_VIEW_PAL_MACHINE;
        vv_message(_("Palette of the machine copied to the picture."), UI_STATUS_IDLE);
        return;
    }
    for (int i = 0; i < 4; i++) o->custom_plt[i] = s_vv.live.palette.plt[i];
    o->custom_palgrp = s_vv.live.palette.palgrp;
    o->palette = VRAM_VIEW_PAL_CUSTOM;
    vv_message(_("Palette of the machine copied to Custom."), UI_STATUS_IDLE);
}

/** @brief Tlačítko Write: odlišné hodnoty do stroje (@p border -1 = nezapisovat); výsledek řekne stavový řádek. */
static void vv_write_machine(const st_VRAM_SIM_PALETTE *pal, int dmd, int border)
{
    const en_VRAM_VIEWER_WRITE res = vram_viewer_window_write_palette(pal, dmd, border);
    if (res == VRAM_VIEWER_WRITE_OK) s_vv.opts.border = -1;
    vv_write_message(res, _("Written to the machine."));
    vram_viewer_window_read_regs(&s_vv.live);
}

/**
 * @brief Pruh palety pod obrazem: PLT0 až PLT3, PALGRP, border, Read a Write.
 *
 * Kreslí se v pohledech Screen a Frames vždy ve stejné výšce; v textu MZ-700 je paleta zakázaná.
 * Rozdíly (tečky) se počítají proti současným registrům stroje i při zmrazeném pohledu. S otevřeným obrázkem
 * pruh upravuje jeho paletu a border.
 */
static void vv_strip(const st_VRAM_VIEW_SNAP *snap, const st_VV_STRIP *m, float w)
{
    st_VRAM_VIEW_OPTS *o = &s_vv.opts.view;
    const int dmd = vram_view_dmd(snap, o);
    const bool text = (dmd & 0x08) != 0;
    const bool gray = o->palette == VRAM_VIEW_PAL_GRAY;
    const bool doc = vv_doc_open();
    const bool own = !text && !gray && (doc || o->palette != VRAM_VIEW_PAL_MACHINE); /* paleta, která jde zapsat */
    const bool live_text = (s_vv.live.dmd & 0x08) != 0;
    st_VRAM_SIM_PALETTE pal = snap->palette;
    if (!text) vram_view_palette(snap, o, dmd, &pal);
    const unsigned used = text ? 0u : vram_view_palette_used(dmd, pal.palgrp);
    const unsigned diff = own ? vram_view_palette_diff(&pal, dmd, &s_vv.live.palette, s_vv.live.dmd) : 0u;
    const int border_want = doc ? snap->border : s_vv.opts.border; /* border k zápisu, -1 = žádný */
    const int border = border_want >= 0 ? border_want : (s_vv.frozen ? snap->border : s_vv.live.border);
    const bool border_diff = border_want >= 0 && border_want != s_vv.live.border;
#ifdef MZTEST_HEADLESS
    s_test.strip_rows = m->rows;
    s_test.pal_diff = diff;
#endif

    ImGui::PushStyleColor(ImGuiCol_ChildBg, ui_col(UI_COL_CARD));
    ImGui::PushStyleColor(ImGuiCol_Border, ui_col(UI_COL_BORDER));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ui_px(UI_RADIUS_CARD));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ui_px2(VV_STRIP_PAD_X, VV_STRIP_PAD_Y));
    const bool vis = ImGui::BeginChild("##vv_strip", ImVec2(w, m->h),
                                       ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_NavFlattened,
                                       ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    if (!vis) {
        ImGui::EndChild();
        return;
    }
    bool pick = false;
    char tip[384];
    for (int i = 0; i < 4; i++) {
        if (i) ImGui::SameLine(0.0f, ui_px(VV_STRIP_GAP));
        char codes[8], top[8], value[8];
        if (text) snprintf(codes, sizeof(codes), "-");
        else vv_entry_codes(dmd, pal.palgrp, i, codes, sizeof(codes));
        /* skupina kódů DMD 03h se vedle políčka nevejde: jen první kód, celá je v bublině */
        if (strchr(codes, '-') && codes[1]) snprintf(top, sizeof(top), "%d..", i * 4);
        else snprintf(top, sizeof(top), "%s", codes);
        const bool on = (used >> i & 1u) != 0;
        const bool d = (diff >> i & 1u) != 0;
        const int code = codes[0] == '-' ? 0 : atoi(codes);
        snprintf(value, sizeof(value), "0x%X", (unsigned)pal.plt[i]);
        ImGui::BeginDisabled(!on || gray);
        pick |= vv_strip_item(i, m, gray && on ? vv_rgb(s_vv.view_rgb[code]) : vv_color(snap, pal.plt[i]), top, gray ? "-" : value, d);
        ImGui::EndDisabled();
#ifdef MZTEST_HEADLESS
        static const char *const k_marks[4] = {"vv.plt0", "vv.plt1", "vv.plt2", "vv.plt3"};
        ui_test_mark(k_marks[i]);
#endif
        if (text) snprintf(tip, sizeof(tip), "%s", _("The MZ-700 text mode does not use it."));
        else if (!on) snprintf(tip, sizeof(tip), _("PLT%d is not used in this display mode."), i);
        else if (gray) snprintf(tip, sizeof(tip), "%s", _("Shades of gray are not colors of the machine."));
        else {
            const int n = snprintf(tip, sizeof(tip), _("PLT%d, code %s, color 0x%X"), i, codes, (unsigned)pal.plt[i]);
            if (d && n > 0 && (size_t)n < sizeof(tip) - 1)
                snprintf(tip + n, sizeof(tip) - (size_t)n, "\n%s: 0x%X", _("Differs from the machine"), (unsigned)s_vv.live.palette.plt[i]);
        }
        vv_tip(tip);
    }
    vv_strip_sep();
    const bool group_on = !text && !gray && vram_view_mode_codes(dmd) == 16;
    ImGui::BeginGroup();
    vv_label("PALGRP");
    if (diff & VRAM_VIEW_DIFF_PALGRP) vv_dot(ImGui::GetWindowDrawList(), ImGui::GetItemRectMax().x + 1.0f, ImGui::GetItemRectMin().y + ui_px(6.0f));
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    int grp = pal.palgrp;
    ImGui::BeginDisabled(!group_on);
    if (vv_combo("##vv_palgrp", "%s", k_palgrp, 4, &grp)) {
        vv_customize(&pal);
        if (doc) {
            st_VRAM_SIM_PALETTE p = pal;
            p.palgrp = (uint8_t)grp;
            vv_doc_set_palette(&p);
        } else {
            o->custom_palgrp = grp;
        }
    }
    ui_test_mark("vv.palgrp");
    ImGui::EndDisabled();
    ImGui::EndGroup();
    if (group_on) {
        int n = snprintf(tip, sizeof(tip), "%s", _("Codes whose color comes from PLT0-3; the other codes show their own number as the color."));
        if ((diff & VRAM_VIEW_DIFF_PALGRP) && n > 0 && (size_t)n < sizeof(tip) - 1)
            snprintf(tip + n, sizeof(tip) - (size_t)n, "\n%s: %s", _("Differs from the machine"), k_palgrp[s_vv.live.palette.palgrp & 3]);
    }
    vv_tip(group_on ? tip
                    : (gray && !text ? _("Shades of gray are not colors of the machine.") : _("Only the 320x200 16-color mode uses PALGRP.")));

    if (m->rows == 1) vv_strip_sep();
    else ImGui::SetCursorPosY(ui_px(VV_STRIP_PAD_Y + UI_CONTROL_H + UI_ROW_GAP));
    vv_label(_("Border"));
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    char bv[8];
    snprintf(bv, sizeof(bv), "0x%X", (unsigned)border);
    pick |= vv_strip_item(VV_PICK_BORDER, m, vv_color(snap, border), "", bv, border_diff);
    ui_test_mark("vv.border");
    {
        const int n = snprintf(tip, sizeof(tip), "%s", doc ? _("Border of the picture. The view does not draw it.")
                                                                  : _("Border of the machine. The view does not draw it; Write sends the chosen color to the machine."));
        if (border_diff && n > 0 && (size_t)n < sizeof(tip) - 1)
            snprintf(tip + n, sizeof(tip) - (size_t)n, "\n%s: 0x%X", _("Differs from the machine"), (unsigned)s_vv.live.border);
        vv_tip(tip);
    }

    ImGui::SameLine();
    const float right = ImGui::GetWindowPos().x + w - ui_px(VV_STRIP_PAD_X) - 1.0f;
    ImGui::SetCursorScreenPos(ImVec2(floorf(right - m->button_w), ImGui::GetCursorScreenPos().y));
    ImGui::BeginDisabled(text);
    const bool read = ui_button(_L("Read##vv_pal_read"), UI_BUTTON_DEFAULT);
    ui_test_mark("vv.read");
    ImGui::EndDisabled();
    vv_tip(text ? _("The MZ-700 text mode does not use it.")
                : (doc ? _("Copy the palette of the machine to the picture.") : _("Copy the palette of the machine to Custom.")));
    /* obrázek zapisuje jen Write to machine..., které se nejdřív zeptá */
    const bool can_write = !doc && (diff != 0 || border_diff);
    bool write = false;
    if (!doc) {
        ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
        ImGui::BeginDisabled(!can_write);
        write = ui_button(_L("Write##vv_pal_write"), UI_BUTTON_PRIMARY);
        ui_test_mark("vv.write");
        ImGui::EndDisabled();
        if (can_write) vv_tip(_("Write the values marked with a dot to the machine, as the program would (ports 0xF0 and 0x06CF). There is no undo."));
        else if (own && live_text) vv_tip(_("The machine is in the MZ-700 mode. Leaving it overwrites the palette registers, so the palette cannot be written now."));
        else if (gray && !text) vv_tip(_("Shades of gray are not colors of the machine."));
        else if (!text && !own) vv_tip(_("The view already uses the palette of the machine."));
        else vv_tip(_("Nothing differs from the machine."));
    }

    if (pick) ImGui::OpenPopup("##vv_picker");
    vv_picker(snap, &pal, dmd & 7, border);
    if (read) vv_read_machine();
    if (write) vv_write_machine(own ? &pal : NULL, dmd, border_want);
    ImGui::EndChild();
}

/* ================================================================
 * Stavový řádek a okno
 * ================================================================ */

/** @brief Důvod, proč obraz není, uprostřed plochy obrazu. */
static void vv_empty(ImVec2 size)
{
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + size.x, p.y + size.y), ui_col(UI_COL_CARD));
    const char *text = _("VRAM is not available.");
    const ImVec2 ts = ImGui::CalcTextSize(text);
    dl->AddText(ImVec2(floorf(p.x + (size.x - ts.x) * 0.5f), floorf(p.y + (size.y - ts.y) * 0.5f)), ui_col(UI_COL_TEXT_SECONDARY), text);
}

/** @brief Stavový řádek: rozměr a zvětšení, bod (nebo nápověda), Live / Frozen. */
static void vv_statusline(const st_VRAM_VIEW_SNAP *snap, const st_VRAM_VIEW_LAYOUT *l, const st_VRAM_VIEW_PIXEL *px)
{
    char left[288], mid[128];
    const bool doc = vv_doc_open();
    mid[0] = 0;
    const bool msg = s_vv.msg[0] && ImGui::GetTime() < s_vv.msg_until;
    /* rozměr v bodech dat (jedna rovina nebo rámec); režim je na liště */
    if (!snap->valid) snprintf(left, sizeof(left), "%s", _("VRAM is not available."));
    else if (msg) snprintf(left, sizeof(left), "%s", s_vv.msg);
    else snprintf(left, sizeof(left), "%d x %d    %.2gx", l->tile[0].w, l->tile[0].h, (double)s_vv.zoom);
    /* stavový řádek nakreslí levý text; prostřední se vynechá, když by se s ním nebo s pravým překryl */
    ui_statusline_tone(left, !snap->valid ? UI_STATUS_ERROR : (msg ? s_vv.msg_tone : UI_STATUS_IDLE), doc ? _("Picture") : (s_vv.frozen ? _("Frozen") : _("Live")));
    const ImVec4 rr = ui_statusline_right_rect();
    if (rr.z > rr.x) {
        const float d = ui_px(8.0f);
        ui_led_draw(ImGui::GetWindowDrawList(), ImVec2(rr.x - ui_px(6.0f) - d, floorf((rr.y + rr.w - d) * 0.5f)), d,
                    doc || s_vv.frozen ? UI_STATUS_WARN : UI_STATUS_OK);
        if (px) snprintf(mid, sizeof(mid), "x %d  y %d  %s:0x%04X", px->x, px->y, k_planes[px->byte[0].plane], (unsigned)px->byte[0].offset);
        else if (snap->valid) snprintf(mid, sizeof(mid), "%s", vv_edit_active(&s_vv.opts.view) ? vv_edit_hint() : _("Point at the picture, or click to select a pixel."));
        if (mid[0]) {
            ImGui::PushFont(NULL, UI_FONT_SMALL);
            const ImVec2 ts = ImGui::CalcTextSize(mid);
            const float cx = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x * 0.5f;
            const float half = ts.x * 0.5f + ui_px(UI_GROUP_GAP);
            const float left_end = ImGui::GetCursorScreenPos().x + ImGui::CalcTextSize(left).x;
            if (cx - half > left_end && cx + half < rr.x - d) ImGui::GetWindowDrawList()->AddText(ImVec2(floorf(cx - ts.x * 0.5f), floorf((rr.y + rr.w - ts.y) * 0.5f)),
                                                ui_col(UI_COL_TEXT_SECONDARY), mid);
            ImGui::PopFont();
        }
    }
#ifdef MZTEST_HEADLESS
    snprintf(s_test.status_msg, sizeof(s_test.status_msg), "%s", msg ? s_vv.msg : "");
    snprintf(s_test.status_mid, sizeof(s_test.status_mid), "%s", mid);
#endif
}

void vv_doc_shown(void)
{
    vram_view_follow_machine(&s_vv.opts.view);
    s_vv.opts.view.kind = VRAM_VIEW_SCREEN;
    s_vv.opts.border = -1;
    s_vv.frozen = false;
    s_vv.sel = false;
    vv_edit_reset();
}

extern "C" void vram_viewer_view_render(const st_VRAM_VIEW_SNAP *live, bool *p_open)
{
    vv_init_once();
    if (vv_closed_since_last_draw()) vram_viewer_view_release();
    if (!vv_edit_takes_mouse(&s_vv.opts.view)) vv_edit_finish();
    const st_VRAM_VIEW_SNAP *snap = vv_doc_snap(live); /* otevřený obrázek místo stroje */
    s_vv.drawn = true;
    s_vv.last_frame = ImGui::GetFrameCount();
    vv_sanitize();

    st_VRAM_VIEW_LAYOUT l;
    st_VRAM_VIEW_PIXEL px;
    bool have_px = false;
    memset(&l, 0, sizeof(l));
    s_vv.notice = 0;
    s_vv.zoom = 0.0f;
    vv_tex_collect();
    s_vv.hover_x = s_vv.hover_y = -1;
    vram_viewer_window_read_regs(&s_vv.live);
#ifdef MZTEST_HEADLESS
    s_test.strip_rows = 0;
    s_test.pal_diff = 0;
#endif

    const st_UI_WINDOW_SPEC spec = {_("VRAM Viewer"),
                                    "vram_viewer",
                                    VV_WIN_W,
                                    VV_WIN_H,
                                    VV_WIN_MIN_W,
                                    VV_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse,
                                    UI_WINDOW_PLACE_PORTRAIT,
                                    UI_WINDOW_KIND_TOOL,
                                    false};
    if (ui_window_begin(&spec, p_open)) {
        const bool do_close = ui_window_escape_pressed();
        vv_toolbar_row1(snap);
        snap = vv_doc_snap(live); /* tlačítka mohla obrázek otevřít nebo zavřít */
        vv_toolbar_row2(snap);
        if (vv_edit_active(&s_vv.opts.view)) vv_edit_toolbar(snap, &s_vv.opts.view);
        if (vv_doc_open()) vv_edit_keys(&s_vv.opts.view);
        vv_key_freeze();
        vv_sanitize(); /* volby se mohly na liště změnit */

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float gap = ui_px(UI_ROW_GAP);
        const float right_w = ui_px(VV_RIGHT_W);
        const float body_h = ImMax(1.0f, floorf(avail.y - ui_statusline_height()));
        const float left_w = ImMax(1.0f, floorf(avail.x - right_w - gap));
        if (ImGui::BeginChild("##vv_left", ImVec2(left_w, body_h), ImGuiChildFlags_NavFlattened,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
            && !snap->valid) {
            vv_empty(ImGui::GetContentRegionAvail());
        } else if (snap->valid) {
            s_vv.notice = vv_notice(snap);
            vram_view_layout(snap, &s_vv.opts.view, &l);
            vram_view_colors(snap, &s_vv.opts.view, s_vv.view_rgb);
            const ImVec2 sa = ImGui::GetContentRegionAvail();
            const bool strip = s_vv.opts.view.kind == VRAM_VIEW_SCREEN || s_vv.opts.view.kind == VRAM_VIEW_FRAMES;
            st_VV_STRIP m;
            vv_strip_measure(floorf(sa.x), &m);
            vv_canvas(snap, &l, ImVec2(floorf(sa.x), ImMax(1.0f, floorf(sa.y - (strip ? m.h + gap : 0.0f)))));
            if (s_vv.hover_x >= 0) have_px = vram_view_pixel(snap, &s_vv.opts.view, &l, s_vv.hover_x, s_vv.hover_y, &px);
            else if (s_vv.sel) have_px = vram_view_pixel(snap, &s_vv.opts.view, &l, s_vv.sel_x, s_vv.sel_y, &px);
            if (strip) {
                ImGui::SetCursorPosY(floorf(ImGui::GetWindowHeight() - m.h));
                vv_strip(snap, &m, floorf(sa.x));
            }
        }
        ImGui::EndChild();
        ImGui::SameLine(0.0f, gap);
        if (ImGui::BeginChild("##vv_right", ImVec2(right_w, body_h), ImGuiChildFlags_None, 0) && snap->valid) {
            /* bez bodu určí řádky karty bod 0, 0; na něm data leží vždy */
            if (have_px || vram_view_pixel(snap, &s_vv.opts.view, &l, 0, 0, &px)) vv_card_pixel(snap, &l, &px, !have_px);
            if (vv_doc_open()) vv_card_picture(snap);
            else vv_card_machine(snap);
        }
        ImGui::EndChild();
        vv_files_dialogs(snap, &s_vv.opts.view, &l, s_img);
        if (snap->valid) snap = vv_doc_snap(live);
        vv_statusline(snap, &l, have_px ? &px : NULL);
        if (do_close) *p_open = false;
    }
    ui_window_end();

#ifdef MZTEST_HEADLESS
    s_test.notice = s_vv.notice;
    s_test.zoom = s_vv.zoom;
    s_test.layout = l;
    s_test.have_pixel = have_px;
    if (have_px) s_test.pixel = px;
    s_test.img_x = s_vv.hover_x >= 0 ? s_vv.hover_x : s_vv.sel_x;
    s_test.img_y = s_vv.hover_x >= 0 ? s_vv.hover_y : s_vv.sel_y;
#endif
}

extern "C" st_VRAM_VIEWER_OPTS *vram_viewer_view_opts(void)
{
    vv_init_once();
    return &s_vv.opts;
}

extern "C" bool vram_viewer_view_frozen(void)
{
    /* zavření okna zruší zmrazení ještě před plněním snímku */
    if (s_vv.frozen && vv_closed_since_last_draw()) vram_viewer_view_release();
    return s_vv.frozen;
}

extern "C" void vram_viewer_view_release(void)
{
    vv_init_once();
    if (s_vv.tex && ImGui::GetCurrentContext() != NULL) {
        /* rozdělaný snímek může texturu ještě kreslit: smaže se až při dalším otevření nebo zavření */
        vv_tex_collect();
        if (!s_vv.tex_dead) {
            s_vv.tex_dead = s_vv.tex;
            s_vv.dead_frame = ImGui::GetFrameCount();
            s_vv.tex = 0;
        }
    }
    vv_tex_release();
    s_vv.img_valid = false;
    s_vv.frozen = false;
    s_vv.sel = false;
    s_vv.anchor = false;
    s_vv.drawn = false;
    s_vv.opts.border = -1;
    s_vv.msg[0] = 0;
    vv_edit_finish();
    vv_files_reset();
    s_vv.single_since = -1.0;
    vram_view_follow_machine(&s_vv.opts.view);
}

#ifdef MZTEST_HEADLESS
extern "C" const st_VRAM_VIEWER_TEST *vram_viewer_view_test_state(void)
{
    return &s_test;
}

extern "C" const uint8_t *vram_viewer_view_test_image(void)
{
    return s_img;
}

extern "C" void vram_viewer_view_test_reset(void)
{
    memset(&s_vv, 0, sizeof(s_vv));
    memset(&s_test, 0, sizeof(s_test));
    vv_files_reset();
    vv_edit_reset();
    vv_edit_test_reset();
    vv_doc_close();
    vv_init_once();
}
#endif

#endif /* MZ-800 s debuggerem nebo testy */
