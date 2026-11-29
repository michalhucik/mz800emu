/**
 * @file   bpt_edit_panel.cpp
 * @brief  Editor breakpointu a skupiny breakpointů: samostatné nemodální okno, formulář se čtyřmi záložkami.
 *
 * Jedno okno `###bpt_edit_panel`, jedna instance. Editor breakpointu má
 * hlavičku (Enabled, u existujícího breakpointu Hits a Reset), záložky
 * "Trigger", "Condition", "Action" a "Name and group" a patičku s tlačítky
 * Cancel a OK. Editor skupiny je krátký formulář bez záložek.
 *
 * Pracovní kopie (BptEditPanelState) se plní z g_breakpoints při otevření
 * a do jádra se zapisuje jedním synchronním příkazem dbgapi při OK
 * (dbg_ui_bp_update(), dbg_ui_bp_create_with_init(), dbg_ui_bpgrp_update(),
 * dbg_ui_bpgrp_add()). Kontrola polí, skládání požadavku a rozhodnutí
 * o zavření jsou v bpt_edit_logic.cpp.
 *
 * Neuložené změny: otevření jiné položky se zeptá "Discard changes?",
 * křížek, Esc i Cancel se zeptají "Discard and close?". Selže-li příkaz
 * dbgapi (vypršení času, položka mezitím zanikla), editor zůstává otevřený
 * se změnami a chybou v patičce.
 *
 * @par Vlákna
 * Jen UI vlákno. g_breakpoints čte bez zámku jako okno Breakpoints (jádro
 * zámek nenabízí); zapisuje jen přes frontu dbgapi.
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "bpt_edit_panel.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <glib.h>

#include "libs/imgui/imgui.h"
#include "libs/imgui/imgui_internal.h"

#include "i18n.h"
#include "bpt_edit_logic.h"
#include "ui-imgui/overlay/res/IconsLucide.h"
#include "ui-imgui/uikit/ui_fonts.h"
#include "ui-imgui/uikit/ui_form.h"
#include "ui-imgui/uikit/ui_table_tool.h"
#include "ui-imgui/uikit/ui_tokens.h"
#include "ui-imgui/uikit/ui_widgets.h"
#include "ui-imgui/uikit/ui_window.h"

#include "emulator/debugger/breakpoints.h"
#include "emulator/debugger/bp_event.h"
#include "emulator/debugger/bp_zone.h"
#include "emulator/debugger/bp_expr.h"
#include "emulator/debugger/bp_action.h"
#include "ui-imgui/debugger/dbgapi_helpers.h"
extern "C" {
#include "emulator/hw-generic/gdg/video.h" /* VIDEO_SCREEN_HEIGHT: největší číslo řádku rastru */
}

/* ================================================================
 * Rozměry v logických pixelech
 * ================================================================ */

/** @brief Výchozí šířka okna editoru breakpointu. */
#define BPT_EDIT_WIN_W 640.0f
/** @brief Výchozí šířka okna editoru skupiny. */
#define BPT_EDIT_GROUP_WIN_W 440.0f
/** @brief Počet řádků víceřádkového pole podmínky a akce. */
#define BPT_EDIT_TEXT_ROWS 5.0f
/** @brief Největší hodnota polí Hit count a Skip count. */
#define BPT_EDIT_COUNT_MAX 1000000000
/** @brief ID lišty záložek editoru (cíl ui_tabs_request_select()). */
#define BPT_EDIT_TABS_ID "bpt_edit_tabs"
/** @brief Počet instrukcí RST ve filtru IM 0. */
#define BPT_EDIT_RST_COUNT 8
/** @brief Počet zdrojů IRQ_SIG. */
#define BPT_EDIT_SIG_COUNT 5

/** @brief Globální stav okna breakpointů (definuje bpt_window.cpp). */
extern BptUIState g_bpt_ui;

/** @brief V příštím snímku dát oknu editoru fokus (otevření položky, která už je otevřená). */
static bool s_focus_request = false;

/* ================================================================
 * Pomocné funkce
 * ================================================================ */

/**
 * @brief Převede barvu 0xRRGGBB na složky 0 až 1.
 * @param v Barva.
 * @param[out] c Tři složky R, G, B.
 */
static void u32_to_rgb(uint32_t v, float c[3])
{
    c[0] = ((v >> 16) & 0xFF) / 255.0f;
    c[1] = ((v >> 8) & 0xFF) / 255.0f;
    c[2] = (v & 0xFF) / 255.0f;
}

/**
 * @brief Převede barvu ze složek 0 až 1 na 0xRRGGBB.
 * @param c Tři složky R, G, B.
 * @return Barva 0xRRGGBB.
 */
static uint32_t rgb_to_u32(const float c[3])
{
    return ((uint32_t)(c[0] * 255.0f) << 16) | ((uint32_t)(c[1] * 255.0f) << 8) | (uint32_t)(c[2] * 255.0f);
}

/**
 * @brief Označí pracovní kopii za změněnou a zahodí chybu posledního uložení.
 * @param ep Stav editoru.
 */
static void mark_dirty(BptEditPanelState *ep)
{
    ep->dirty = true;
    ep->apply_error[0] = '\0';
}

/**
 * @brief Je typ breakpointu adresový (PC_EXEC, MEM_R, MEM_W)?
 * @param t Typ.
 * @return true = typ má zónu, adresu a režim porovnání adresy.
 */
static bool is_mem_type(en_BPT_TYPE t)
{
    return t == BPT_TYPE_PC_EXEC || t == BPT_TYPE_MEM_R || t == BPT_TYPE_MEM_W;
}

/**
 * @brief Text bubliny typu breakpointu.
 * @param t Typ.
 * @return Přeložený text.
 */
static const char *get_type_help(en_BPT_TYPE t)
{
    switch (t) {
        case BPT_TYPE_PC_EXEC:
            return _("PC execution - trigger when Z80 PC reaches the address.");
        case BPT_TYPE_MEM_R:
            return _("Memory read - trigger on read from address or address range.");
        case BPT_TYPE_MEM_W:
            return _("Memory write - trigger on write to address or address range.");
        case BPT_TYPE_IORQ_R:
            return _("I/O read - trigger on IN instruction targeting the port.");
        case BPT_TYPE_IORQ_W:
            return _("I/O write - trigger on OUT instruction targeting the port.");
        case BPT_TYPE_IRQ:
            return _("IRQ - trigger on CPU acknowledged INT (post-dispatch). "
                     "Filter by IM mode (0/1/2), IM 0 RST opcode, IM 2 vector / ISR.");
        case BPT_TYPE_IRQ_SIG:
            return _("IRQ signal - trigger on peripheral INT line raise (pre-dispatch). "
                     "Filter by source: PIOZ80 PORT_A/B, CTC2, FDC, Other.");
        case BPT_TYPE_HW_EVENT:
            return _("HW event - trigger on named hardware event (vsync, raster, ctc:zc0, ...).");
        case BPT_TYPE_SP_THRESHOLD:
            return _("SP threshold - trigger when stack pointer crosses the threshold.");
        case BPT_TYPE_GLOBAL:
            return _("Global - no address; fires when expression condition is true (per-instruction probe).");
        default:
            return _("(unknown type)");
    }
}

/**
 * @brief Text bubliny události HW_EVENT.
 * @param e Událost.
 * @return Přeložený text, nebo jméno události (bez překladu); platí do příštího volání.
 */
static const char *get_event_help(en_BP_EVENT e)
{
    static char raster_help[160];
    switch (e) {
        case BP_EVENT_NONE:
            return _("(no event selected)");
        case BP_EVENT_GDG_VSYNC:
            return _("GDG vertical sync - start of new frame (raster row 0).");
        case BP_EVENT_GDG_RASTER:
            /* rozsah závisí na stroji: 0 až 311 (PAL), 0 až 261 (NTSC) */
            snprintf(raster_help, sizeof(raster_help), _("GDG raster line - parametrized N (0..%u); trigger at start of given scanline."),
                     (unsigned)(VIDEO_SCREEN_HEIGHT - 1));
            return raster_help;
        default:
            return bp_event_to_string(e);
    }
}

/**
 * @brief Popisek podmínky spuštění události druhu signál.
 * @param t Podmínka.
 * @return Přeložený text.
 */
static const char *trigger_label(en_BP_EVENT_TRIGGER t)
{
    switch (t) {
        case BP_EVT_TRIG_LOW:
            return _("Low (0)");
        case BP_EVT_TRIG_HIGH:
            return _("High (1)");
        case BP_EVT_TRIG_RISING:
            return _("Rising");
        case BP_EVT_TRIG_FALLING:
            return _("Falling");
        case BP_EVT_TRIG_CHANGED:
            return _("Changed");
        default:
            return _("(invalid)");
    }
}

/**
 * @brief Nakreslí před položku rolety značku podmínky spuštění (šipka nahoru, dolů, obě, "0", "1").
 *
 * Volá se před ImGui::Selectable() položky; za značkou nechá kurzor na
 * témže řádku.
 *
 * @param t Podmínka.
 */
static void draw_trigger_arrow(en_BP_EVENT_TRIGGER t)
{
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetTextLineHeight();
    const float cx = p.x + ui_px(5.0f);
    const float cy = p.y + h * 0.5f;
    const ImU32 col = ImGui::GetColorU32(ImGuiCol_Text);
    const float r = h * 0.35f;
    const float r2 = r * 0.6f;

    switch (t) {
        case BP_EVT_TRIG_RISING:
            dl->AddTriangleFilled(ImVec2(cx, cy - r), ImVec2(cx - r, cy + r), ImVec2(cx + r, cy + r), col);
            break;
        case BP_EVT_TRIG_FALLING:
            dl->AddTriangleFilled(ImVec2(cx, cy + r), ImVec2(cx - r, cy - r), ImVec2(cx + r, cy - r), col);
            break;
        case BP_EVT_TRIG_CHANGED:
            dl->AddTriangleFilled(ImVec2(cx, cy - r), ImVec2(cx - r2, cy), ImVec2(cx + r2, cy), col);
            dl->AddTriangleFilled(ImVec2(cx, cy + r), ImVec2(cx - r2, cy), ImVec2(cx + r2, cy), col);
            break;
        case BP_EVT_TRIG_LOW:
        case BP_EVT_TRIG_HIGH: {
            const char *txt = (t == BP_EVT_TRIG_LOW) ? "0" : "1";
            const ImVec2 sz = ImGui::CalcTextSize(txt);
            dl->AddText(ImVec2(cx - sz.x * 0.5f, cy - sz.y * 0.5f), col, txt);
            break;
        }
        default:
            break;
    }
    ImGui::Dummy(ImVec2(ui_px(9.0f), h));
    ImGui::SameLine();
}

/**
 * @brief Nadpis oddílu rolety událostí podle druhu události.
 * @param k Druh.
 * @return Přeložený text.
 */
static const char *event_kind_section_label(en_BP_EVENT_KIND k)
{
    switch (k) {
        case BP_EVT_KIND_SIGNAL:
            return _("Signal (with trigger)");
        case BP_EVT_KIND_CHANGE:
            return _("Change");
        case BP_EVT_KIND_POINT_PARAM:
            return _("Point (parametrized)");
        case BP_EVT_KIND_POINT_NOPARAM:
            return _("CPU / Point");
        default:
            return _("Other");
    }
}

/* ================================================================
 * Pracovní kopie
 * ================================================================ */

/**
 * @brief Naplní pracovní kopii výchozími hodnotami nového breakpointu.
 * @param ep Stav editoru.
 */
static void working_copy_defaults_event(BptEditPanelState *ep)
{
    ep->wc_enabled = true;
    ep->wc_auto_name = true;
    ep->wc_name[0] = '\0';
    ep->wc_addr = 0;
    ep->wc_parent_group_id = -1;
    ep->wc_fg_color[0] = ep->wc_fg_color[1] = ep->wc_fg_color[2] = 1.0f;
    ep->wc_bg_color[0] = ep->wc_bg_color[1] = ep->wc_bg_color[2] = 0.0f;

    ep->wc_type = BPT_TYPE_PC_EXEC;
    ep->wc_addr_end = 0;
    ep->wc_zone = BP_ZONE_CPU_VIEW;
    ep->wc_bank_id = 0;
    ep->wc_port = 0;
    ep->wc_event = BP_EVENT_NONE;
    ep->wc_event_param[0] = '\0';
    ep->wc_event_trigger = BP_EVT_TRIG_RISING;
    ep->wc_sp_threshold = 0;
    ep->wc_expr[0] = '\0';
    ep->wc_action[0] = '\0';
    ep->wc_hit_count = 0;
    ep->wc_skip_count = 0;
    ep->wc_edge_triggered = false;
    ep->wc_action_mode = BPT_ACTION_MODE_STOP;

    ep->wc_addr_match_mode = BP_MATCH_SINGLE;
    ep->wc_addr_mask = 0xFFFF;
    ep->wc_port_match_mode = BP_MATCH_SINGLE;
    ep->wc_port_end = 0;
    ep->wc_port_mask = 0xFFFF;
    ep->wc_port_mode = BP_PORT_8BIT;
    ep->wc_bank_match_mode = BP_MATCH_SINGLE;
    ep->wc_bank_id_end = 0;
    ep->wc_bank_id_mask = 0xFF;
    ep->wc_bp_addr_space = BP_ADDR_SPACE_CPU_VIEW;
    ep->wc_sp_mode = BP_SP_SINGLE;
    ep->wc_sp_upper = 0;

    ep->wc_im2_vector_enabled = false;
    ep->wc_im2_vector_addr = 0;
    ep->wc_im2_isr_enabled = false;
    ep->wc_im2_isr_addr = 0;
    ep->wc_im2_vector_match_mode = BP_MATCH_SINGLE;
    ep->wc_im2_vector_addr_end = 0;
    ep->wc_im2_vector_mask = 0xFFFF;
    ep->wc_im2_isr_match_mode = BP_MATCH_SINGLE;
    ep->wc_im2_isr_addr_end = 0;
    ep->wc_im2_isr_mask = 0xFFFF;

    /* všechny režimy přerušení a žádná maska RST = spouštět při každém přerušení */
    ep->wc_im0_enabled = true;
    ep->wc_im1_enabled = true;
    ep->wc_im2_enabled = true;
    ep->wc_im0_rst_mask = 0;
    /* žádný zdroj = neplatné; uživatel musí aspoň jeden zvolit */
    ep->wc_irq_sig_source_mask = 0;
}

/**
 * @brief Naplní pracovní kopii z breakpointu jádra.
 * @param ep  Stav editoru.
 * @param bpt Breakpoint.
 */
static void working_copy_from_bpt(BptEditPanelState *ep, const st_BPT *bpt)
{
    ep->wc_enabled = bpt->enabled;
    ep->wc_auto_name = bpt->auto_name;
    /* u automatického jména pole Name začíná prázdné: jméno z jádra se do něj nepřepisuje */
    snprintf(ep->wc_name, sizeof(ep->wc_name), "%s", (!bpt->auto_name && bpt->name) ? bpt->name : "");
    ep->wc_addr = bpt->addr;
    ep->wc_parent_group_id = bpt->parent;
    u32_to_rgb(bpt->fg_rgb, ep->wc_fg_color);
    u32_to_rgb(bpt->bg_rgb, ep->wc_bg_color);

    ep->wc_type = bpt->type;
    ep->wc_addr_end = bpt->addr_end;
    ep->wc_zone = bpt->zone;
    ep->wc_bank_id = bpt->bank_id;
    ep->wc_port = bpt->port;
    ep->wc_event = bpt->parsed_event;
    snprintf(ep->wc_event_param, sizeof(ep->wc_event_param), "%d", (int)bpt->event_param);
    ep->wc_event_trigger = bpt->event_trigger;
    ep->wc_sp_threshold = bpt->sp_threshold;
    snprintf(ep->wc_expr, sizeof(ep->wc_expr), "%s", bpt->expr ? bpt->expr : "");
    snprintf(ep->wc_action, sizeof(ep->wc_action), "%s", bpt->action ? bpt->action : "");
    ep->wc_hit_count = bpt->hit_count;
    ep->wc_skip_count = bpt->skip_count;
    ep->wc_edge_triggered = bpt->edge_triggered;
    ep->wc_action_mode = bpt_edit_detect_action_mode(bpt->action);

    ep->wc_addr_match_mode = bpt->addr_match_mode;
    ep->wc_addr_mask = bpt->addr_mask;
    ep->wc_port_match_mode = bpt->port_match_mode;
    ep->wc_port_end = bpt->port_end;
    ep->wc_port_mask = bpt->port_mask;
    ep->wc_port_mode = bpt->port_mode;
    ep->wc_bank_match_mode = bpt->bank_match_mode;
    ep->wc_bank_id_end = bpt->bank_id_end;
    ep->wc_bank_id_mask = bpt->bank_id_mask;
    ep->wc_bp_addr_space = bpt->bp_addr_space;
    ep->wc_sp_mode = bpt->sp_mode;
    ep->wc_sp_upper = bpt->sp_upper;

    ep->wc_im2_vector_enabled = bpt->im2_vector_enabled;
    ep->wc_im2_vector_addr = bpt->im2_vector_addr;
    ep->wc_im2_isr_enabled = bpt->im2_isr_enabled;
    ep->wc_im2_isr_addr = bpt->im2_isr_addr;
    ep->wc_im2_vector_match_mode = bpt->im2_vector_match_mode;
    ep->wc_im2_vector_addr_end = bpt->im2_vector_addr_end;
    ep->wc_im2_vector_mask = bpt->im2_vector_mask;
    ep->wc_im2_isr_match_mode = bpt->im2_isr_match_mode;
    ep->wc_im2_isr_addr_end = bpt->im2_isr_addr_end;
    ep->wc_im2_isr_mask = bpt->im2_isr_mask;

    ep->wc_im0_enabled = bpt->im0_enabled;
    ep->wc_im1_enabled = bpt->im1_enabled;
    ep->wc_im2_enabled = bpt->im2_enabled;
    ep->wc_im0_rst_mask = bpt->im0_rst_mask;
    ep->wc_irq_sig_source_mask = bpt->irq_sig_source_mask;
}

/**
 * @brief Naplní pracovní kopii pro danou položku.
 *
 * Existující položku čte z g_breakpoints; chybí-li tam (mezitím zanikla),
 * nebo je-li @p edit_id -1, použije výchozí hodnoty nové položky.
 *
 * @param type    Skupina, nebo breakpoint.
 * @param edit_id ID položky, -1 = nová.
 * @post dirty je false, chyby a zkouška výrazu jsou prázdné.
 */
static void working_copy_init(BptItemType type, int edit_id)
{
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;

    working_copy_defaults_event(ep);
    if (type == BPT_ITEM_GROUP) {
        const st_BPTGROUP *grp = (edit_id >= 0) ? breakpoints_group_find_by_id(edit_id) : NULL;
        if (grp) {
            ep->wc_enabled = grp->enabled;
            snprintf(ep->wc_name, sizeof(ep->wc_name), "%s", grp->name ? grp->name : "");
            u32_to_rgb(grp->fg_rgb, ep->wc_fg_color);
            u32_to_rgb(grp->bg_rgb, ep->wc_bg_color);
        }
    } else {
        const st_BPT *bpt = (edit_id >= 0) ? breakpoints_find_by_id(edit_id) : NULL;
        if (bpt) working_copy_from_bpt(ep, bpt);
    }

    ep->wc_expr_err[0] = '\0';
    ep->wc_action_err[0] = '\0';
    ep->wc_expr_validated = false;
    ep->wc_action_validated = false;
    ep->wc_test_expr[0] = '\0';
    ep->wc_test_result[0] = '\0';
    ep->wc_test_failed = false;
    ep->apply_error[0] = '\0';

    ep->dirty = false;
    ep->initialized_for_id = true;
    ep->initialized_for_id_value = edit_id;
}

/**
 * @brief Zapíše pracovní kopii do jádra jedním příkazem dbgapi.
 *
 * Nový breakpoint nebo skupinu založí a `edit_id` nastaví na přidělené ID.
 *
 * @return true = příkaz se provedl; false = vypršel čas příkazu, položka
 *         už neexistuje nebo jádro zápis odmítlo (pracovní kopie se nemění).
 * @pre UI vlákno; blokuje do vyřízení příkazu. bpt_edit_validate() vrátila true.
 */
static bool working_copy_apply(void)
{
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;

    if (ep->type == BPT_ITEM_GROUP) {
        st_DBGAPI_BPGRP_UPDATE_PARAM p;
        memset(&p, 0, sizeof(p));
        p.enabled = ep->wc_enabled;
        p.name = ep->wc_name;
        p.bg_rgb = rgb_to_u32(ep->wc_bg_color);
        p.fg_rgb = rgb_to_u32(ep->wc_fg_color);
        if (ep->edit_id >= 0) {
            p.id = ep->edit_id;
            p.update_mask = DBGAPI_BPGRP_UM_ENABLED | DBGAPI_BPGRP_UM_NAME | DBGAPI_BPGRP_UM_COLORS;
            return dbg_ui_bpgrp_update(&p);
        }
        int new_id = -1;
        if (!dbg_ui_bpgrp_add(ep->wc_name, -1, &new_id) || new_id < 0) return false;
        /* založení nastavilo jméno a rodiče; povolení a barvy se doplní druhým příkazem */
        ep->edit_id = new_id;
        ep->initialized_for_id_value = new_id;
        p.id = new_id;
        p.update_mask = DBGAPI_BPGRP_UM_ENABLED | DBGAPI_BPGRP_UM_COLORS;
        return dbg_ui_bpgrp_update(&p);
    }

    st_DBGAPI_BP_UPDATE_PARAM p;
    st_BPT_EDIT_REQUEST_BUF buf;
    bpt_edit_build_request(ep, &p, &buf);
    if (ep->edit_id < 0) {
        int new_id = -1;
        p.id = -1;
        if (!dbg_ui_bp_create_with_init(&p, &new_id)) return false;
        ep->edit_id = new_id;
        ep->initialized_for_id_value = new_id;
        return true;
    }
    p.id = ep->edit_id;
    return dbg_ui_bp_update(&p);
}

/* ================================================================
 * Veřejné funkce otevření a zavření
 * ================================================================ */

/**
 * @brief Otevře editor pro položku bez ohledu na neuložené změny.
 * @param type Skupina, nebo breakpoint.
 * @param id   ID položky, -1 = nová.
 */
static void open_now(BptItemType type, int id)
{
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    ep->visible = true;
    ep->type = type;
    ep->edit_id = id;
    ep->show_discard_confirm = false;
    ep->show_close_confirm = false;
    working_copy_init(type, id);
    ui_tabs_request_select(BPT_EDIT_TABS_ID, BPT_EDIT_TAB_TRIGGER);
    s_focus_request = true;
}

/**
 * @brief Přepíše pracovní kopii nového breakpointu předvyplněným typem a hodnotou.
 * @param type  IORQ_R / IORQ_W (hodnota je port) nebo MEM_R / MEM_W (hodnota je adresa).
 * @param value Port nebo adresa.
 */
static void apply_prefill(en_BPT_TYPE type, unsigned value)
{
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    ep->wc_type = type;
    if (type == BPT_TYPE_IORQ_R || type == BPT_TYPE_IORQ_W) {
        ep->wc_port = value & 0xFFFFu;
        ep->wc_port_end = ep->wc_port;
        /* port nad 0xFF se do 8bitového pole nevejde */
        if (ep->wc_port > 0xFFu) ep->wc_port_mode = BP_PORT_16BIT;
    } else {
        ep->wc_addr = value & 0xFFFFu;
        ep->wc_addr_end = ep->wc_addr;
    }
}

/**
 * @brief Otevře editor nového breakpointu s předvyplněným typem a hodnotou; při neuložených změnách se nejdřív zeptá.
 * @param type  Typ breakpointu.
 * @param value Port nebo adresa.
 */
static void open_prefilled(en_BPT_TYPE type, unsigned value)
{
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    if (ep->visible && ep->dirty) {
        ep->show_discard_confirm = true;
        ep->pending_type = BPT_ITEM_EVENT;
        ep->pending_edit_id = -1;
        ep->pending_prefill = true;
        ep->pending_prefill_type = type;
        ep->pending_prefill_value = value;
        s_focus_request = true;
        return;
    }
    open_now(BPT_ITEM_EVENT, -1);
    apply_prefill(type, value);
}

void bpt_edit_panel_open(BptItemType type, int id)
{
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;

    if (ep->visible && ep->type == type && ep->edit_id == id) {
        /* táž položka už je otevřená: jen ji ukázat, rozdělanou práci nepřepisovat */
        s_focus_request = true;
        return;
    }
    if (ep->visible && ep->dirty) {
        ep->show_discard_confirm = true;
        ep->pending_type = type;
        ep->pending_edit_id = id;
        ep->pending_prefill = false;
        s_focus_request = true;
        return;
    }
    open_now(type, id);
}

void bpt_edit_panel_close(void)
{
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    if (!ep->visible) return;
    if (ep->dirty) {
        /* okno zůstává vidět, dotaz se kreslí nad ním */
        ep->show_close_confirm = true;
        return;
    }
    ep->visible = false;
}

void bpt_edit_panel_open_new_iorq(uint16_t port_addr, bool is_write)
{
    open_prefilled(is_write ? BPT_TYPE_IORQ_W : BPT_TYPE_IORQ_R, port_addr);
}

void bpt_edit_panel_open_new_mem(uint16_t mem_addr, bool is_write)
{
    open_prefilled(is_write ? BPT_TYPE_MEM_W : BPT_TYPE_MEM_R, mem_addr);
}

/* ================================================================
 * Prvky formuláře
 * ================================================================ */

/** @brief Popisky řádků záložky Trigger (index do pole přeložených popisků). */
enum {
    TL_TYPE,
    TL_ZONE,
    TL_BANK_ID,
    TL_BANK_MM,
    TL_BANK_END,
    TL_BANK_MASK,
    TL_ADDR_AS,
    TL_ADDR,
    TL_OFFSET,
    TL_MATCH,
    TL_ADDR_END,
    TL_MASK,
    TL_PORT_MODE,
    TL_PORT,
    TL_PORT_END,
    TL_EVENT,
    TL_TRIGGER,
    TL_PARAM,
    TL_SP,
    TL_SP_LOWER,
    TL_SP_MODE,
    TL_SP_UPPER,
    TL_IM_MODES,
    TL_RST,
    TL_VEC,
    TL_VEC_MM,
    TL_VEC_END,
    TL_VEC_MASK,
    TL_ISR,
    TL_ISR_MM,
    TL_ISR_END,
    TL_ISR_MASK,
    TL_SOURCES,
    TL_COUNT
};

/**
 * @brief Naplní pole přeložených popisků záložky Trigger.
 * @param[out] l Pole o TL_COUNT prvcích.
 */
static void trigger_labels(const char **l)
{
    l[TL_TYPE] = _("Type");
    l[TL_ZONE] = _("Zone");
    l[TL_BANK_ID] = _("Bank ID");
    l[TL_BANK_MM] = _("Bank match mode");
    l[TL_BANK_END] = _("End bank");
    l[TL_BANK_MASK] = _("Bank mask");
    l[TL_ADDR_AS] = _("Address as");
    l[TL_ADDR] = _("Address");
    l[TL_OFFSET] = _("Offset");
    l[TL_MATCH] = _("Match mode");
    l[TL_ADDR_END] = _("End address");
    l[TL_MASK] = _("Mask");
    l[TL_PORT_MODE] = _("Port mode");
    l[TL_PORT] = _("Port");
    l[TL_PORT_END] = _("End port");
    l[TL_EVENT] = _("Event");
    l[TL_TRIGGER] = _("Trigger");
    l[TL_PARAM] = _("Parameter");
    l[TL_SP] = _("SP threshold");
    l[TL_SP_LOWER] = _("Lower bound");
    l[TL_SP_MODE] = _("Mode");
    l[TL_SP_UPPER] = _("Upper bound");
    l[TL_IM_MODES] = _("IM modes");
    l[TL_RST] = _("IM 0 RST filter");
    l[TL_VEC] = _("IM2 vector");
    l[TL_VEC_MM] = _("Vector match mode");
    l[TL_VEC_END] = _("Vector end");
    l[TL_VEC_MASK] = _("Vector mask");
    l[TL_ISR] = _("IM2 ISR");
    l[TL_ISR_MM] = _("ISR match mode");
    l[TL_ISR_END] = _("ISR end");
    l[TL_ISR_MASK] = _("ISR mask");
    l[TL_SOURCES] = _("Sources");
}

/**
 * @brief Naplní pole přeložených jmen režimů porovnání v pořadí en_BP_MATCH_MODE.
 * @param[out] items Pole o třech prvcích: Single, Range, Mask.
 */
static void match_mode_items(const char *items[3])
{
    items[BP_MATCH_SINGLE] = _("Single");
    items[BP_MATCH_RANGE] = _("Range");
    items[BP_MATCH_MASK] = _("Mask");
}

/**
 * @brief Šířka, kterou potřebuje nejširší prvek editoru breakpointu (bez značky nápovědy).
 * @return Šířka v pixelech.
 * @pre Uvnitř snímku ImGui.
 */
static float control_need(void)
{
    const char *mm[3];
    match_mode_items(mm);
    float need = ui_segmented_fit_width(mm, 3);
    const char *modes[3] = {_("Stop"), _("Log only"), _("Custom")};
    need = ImMax(need, ui_segmented_fit_width(modes, 3));
    static const char *const rst[BPT_EDIT_RST_COUNT] = {"0x00", "0x08", "0x10", "0x18", "0x20", "0x28", "0x30", "0x38"};
    need = ImMax(need, ui_toggle_chips_fit_width(rst, BPT_EDIT_RST_COUNT));
    return need + ui_help_marker_width();
}

/**
 * @brief Nastaví příštímu prvku šířku: požadovanou, nejvýš sloupec prvků bez místa pro značku nápovědy.
 * @param want_px Požadovaná šířka v pixelech; <= 0 = celý sloupec bez značky.
 */
static void next_width(float want_px)
{
    const float avail = ui_form_control_width() - ui_help_marker_width();
    ImGui::SetNextItemWidth((want_px > 0.0f && want_px < avail) ? want_px : avail);
}

/**
 * @brief Řádek s režimem porovnání (Single, Range, Mask) jako segmentový přepínač.
 * @param label Přeložený popisek řádku.
 * @param id    ID prvku.
 * @param mode  Režim; mění se na místě.
 * @param help  Přeložený text nápovědy.
 * @return true = uživatel režim změnil.
 */
static bool row_match_mode(const char *label, const char *id, en_BP_MATCH_MODE *mode, const char *help)
{
    const char *items[3];
    match_mode_items(items);
    int v = (int)*mode;
    ui_form_row(label);
    next_width(ui_segmented_fit_width(items, 3));
    const bool changed = ui_segmented(id, items, 3, &v);
    ui_help_marker(help);
    if (changed && v >= 0 && v < (int)BP_MATCH_COUNT) *mode = (en_BP_MATCH_MODE)v;
    return changed;
}

/**
 * @brief Řádek s hex polem a předponou "0x".
 * @param label    Přeložený popisek řádku.
 * @param id       ID prvku.
 * @param value    Hodnota; mění se na místě.
 * @param digits   Počet hex číslic.
 * @param disabled true = řádek je vidět, ale zakázaný.
 * @param help     Přeložený text nápovědy; NULL = bez značky.
 * @return true = hodnota se změnila.
 */
static bool row_hex(const char *label, const char *id, unsigned *value, int digits, bool disabled, const char *help)
{
    ui_form_disabled_begin(disabled);
    ui_form_row(label);
    const bool changed = ui_hex_field_prefixed(id, value, digits);
    ui_form_disabled_end();
    ui_help_marker(help);
    return changed;
}

/**
 * @brief Řádek "konec rozsahu / maska" pod režimem porovnání.
 *
 * V režimu Mask ukazuje pole masky, jinak pole konce rozsahu (v režimu
 * Single zakázané), takže se výška formuláře s režimem nemění.
 *
 * @param mode       Režim porovnání.
 * @param end_label  Popisek pole konce.
 * @param mask_label Popisek pole masky.
 * @param id         Základ ID (připojí se "_end" a "_mask").
 * @param end        Konec rozsahu.
 * @param mask       Maska.
 * @param digits     Počet hex číslic.
 * @param off        true = celý řádek zakázaný (nadřazený filtr je vypnutý).
 * @param end_help   Nápověda pole konce.
 * @param mask_help  Nápověda pole masky.
 * @return true = hodnota se změnila.
 */
static bool row_end_or_mask(en_BP_MATCH_MODE mode, const char *end_label, const char *mask_label, const char *id, unsigned *end, unsigned *mask,
                            int digits, bool off, const char *end_help, const char *mask_help)
{
    char full[64];
    if (mode == BP_MATCH_MASK) {
        snprintf(full, sizeof(full), "%s_mask", id);
        return row_hex(mask_label, full, mask, digits, off, mask_help);
    }
    snprintf(full, sizeof(full), "%s_end", id);
    return row_hex(end_label, full, end, digits, off || mode != BP_MATCH_RANGE, end_help);
}

/**
 * @brief Po přepnutí na režim Range srovná konec rozsahu, který leží pod začátkem.
 * @param mode  Režim po změně.
 * @param start Začátek rozsahu.
 * @param end   Konec rozsahu; mění se na místě.
 */
static void fix_range_end(en_BP_MATCH_MODE mode, unsigned start, unsigned *end)
{
    if (mode == BP_MATCH_RANGE && *end < start) *end = start;
}

/**
 * @brief Chybová hláška pod polem (UI_FONT_SMALL, barva chyby), zalomená na šířku formuláře.
 * @param text Text; NULL nebo prázdný = nic.
 */
static void error_text(const char *text)
{
    if (!text || !*text) return;
    ImGui::PushFont(NULL, UI_FONT_SMALL);
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_RED_TEXT);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

/**
 * @brief Víceřádkové pole přes šířku formuláře, neproporcionálním písmem.
 * @param id       ID pole.
 * @param buf      Text.
 * @param buf_size Velikost bufferu.
 * @return true = text se změnil.
 * @note Enter v poli vkládá řádek (okno nepotvrzuje, viz ui_dialog_footer_button()).
 */
static bool multiline_field(const char *id, char *buf, size_t buf_size)
{
    UiMonoFontScope mono;
    const float h = ImGui::GetTextLineHeight() * BPT_EDIT_TEXT_ROWS + ImGui::GetStyle().FramePadding.y * 2.0f;
    return ImGui::InputTextMultiline(id, buf, buf_size, ImVec2(-FLT_MIN, h));
}

/* ================================================================
 * Záložka Trigger
 * ================================================================ */

/**
 * @brief Řádky typů PC_EXEC, MEM_R a MEM_W: zóna, banka, adresa a režim porovnání.
 * @param ep Stav editoru.
 * @param l  Přeložené popisky (TL_COUNT).
 */
static void trigger_rows_mem(BptEditPanelState *ep, const char *const *l)
{
    /* zóna */
    ui_form_row(l[TL_ZONE]);
    const char *zone_items[BP_ZONE_COUNT];
    int zone_values[BP_ZONE_COUNT];
    int zone_count = 0, zone_sel = -1;
    for (int z = 0; z < (int)BP_ZONE_COUNT; z++) {
#if MZARCH != 1500
        /* zóna PCG existuje jen na MZ-1500 */
        if ((en_BP_ZONE)z == BP_ZONE_PCG) continue;
#endif
        if ((int)ep->wc_zone == z) zone_sel = zone_count;
        zone_values[zone_count] = z;
        zone_items[zone_count++] = bp_zone_to_string((en_BP_ZONE)z);
    }
    next_width(ui_combo_fit_width(zone_items, zone_count));
    if (ui_combo("##bpt_zone", &zone_sel, zone_items, zone_count) && zone_sel >= 0) {
        ep->wc_zone = (en_BP_ZONE)zone_values[zone_sel];
        mark_dirty(ep);
    }
    /* nápověda cituje zónu tak, jak ji ukazuje roleta (identifikátor z bp_zone_to_string(), nepřekládá se) */
    ui_help_marker(_("Banking-aware filter. CPU_VIEW = whatever PC sees now. "
                     "Specific zone = only when the bank is paged in."));

    const bool bank = (ep->wc_zone == BP_ZONE_MMEXT_BANK);
    if (bank) {
        if (row_hex(l[TL_BANK_ID], "##bpt_bank_id", &ep->wc_bank_id, 2, false, NULL)) mark_dirty(ep);
        if (row_match_mode(l[TL_BANK_MM], "##bpt_bank_mm", &ep->wc_bank_match_mode,
                           _("Single = trigger on exact bank ID (default).\n"
                             "Range  = trigger when active bank within [Bank ID..End Bank].\n"
                             "Mask   = trigger when (bank & Mask) == (Bank ID & Mask).\n"
                             "         Useful for matching multiple overlay banks at once.\n"
                             "Reference: docs/cz/debugger/breakpoints/match-modes.md"))) {
            fix_range_end(ep->wc_bank_match_mode, ep->wc_bank_id, &ep->wc_bank_id_end);
            mark_dirty(ep);
        }
        if (row_end_or_mask(ep->wc_bank_match_mode, l[TL_BANK_END], l[TL_BANK_MASK], "##bpt_bank_id", &ep->wc_bank_id_end, &ep->wc_bank_id_mask, 2, false,
                            _("Upper bound for RANGE match (inclusive). "
                              "Active only when Match Mode = Range."),
                            _("AND mask for MASK match. Example: Bank=0x08, "
                              "Mask=0x18 triggers on banks 8, 9, 10, 11 (= 0x08..0x0B "
                              "with high bits cleared).\n"
                              "Reference: docs/cz/debugger/breakpoints/match-modes.md")))
            mark_dirty(ep);

        ui_form_row(l[TL_ADDR_AS]);
        const char *as_items[2] = {_("CPU view"), _("Bank offset")};
        int as = (ep->wc_bp_addr_space == BP_ADDR_SPACE_BANK_OFFSET) ? 1 : 0;
        next_width(ui_combo_fit_width(as_items, 2));
        if (ui_combo("##bpt_addr_space", &as, as_items, 2)) {
            ep->wc_bp_addr_space = (as == 1) ? BP_ADDR_SPACE_BANK_OFFSET : BP_ADDR_SPACE_CPU_VIEW;
            mark_dirty(ep);
        }
        ui_help_marker(_("CPU view = Address is a Z80 address (0000-FFFF).\n"
                         "Bank offset = Address is an offset within the PEHU bank "
                         "(0000-1FFF), matched wherever the bank is mapped.\n"
                         "PEHU memext only."));
    }

    /* adresa; v režimu posunu v bance se jmenuje Offset */
    const bool offset_mode = bank && ep->wc_bp_addr_space == BP_ADDR_SPACE_BANK_OFFSET;
    if (row_hex(offset_mode ? l[TL_OFFSET] : l[TL_ADDR], "##bpt_addr", &ep->wc_addr, 4, false,
                offset_mode ? _("Offset within the PEHU bank (0000-1FFF).")
                            : _("CPU address for PC_EXEC, memory address for MEM_R/W. "
                                "For MEM range use End Addr below as well.")))
        mark_dirty(ep);

    if (row_match_mode(l[TL_MATCH], "##bpt_addr_mm", &ep->wc_addr_match_mode,
                       _("Single = trigger only on exact value (default V1 behavior).\n"
                         "Range  = trigger when value is within [Address..End Addr] inclusive.\n"
                         "Mask   = trigger when (value & Mask) == (Address & Mask).\n"
                         "         Useful for groups of addresses sharing a bit pattern.\n"
                         "Reference: docs/cz/debugger/breakpoints/match-modes.md"))) {
        fix_range_end(ep->wc_addr_match_mode, ep->wc_addr, &ep->wc_addr_end);
        mark_dirty(ep);
    }
    if (row_end_or_mask(ep->wc_addr_match_mode, l[TL_ADDR_END], l[TL_MASK], "##bpt_addr", &ep->wc_addr_end, &ep->wc_addr_mask, 4, false,
                        _("Upper bound for RANGE match (inclusive). "
                          "Active only when Match Mode = Range."),
                        _("AND mask for MASK match. Trigger when "
                          "(value & Mask) == (Address & Mask). "
                          "Example: Address=0x0042, Mask=0x00FF triggers on any "
                          "address with low byte 0x42 (0x0042, 0x0142, ...). "
                          "Default 0xFFFF = identical to Single mode. "
                          "Note: PC_EXEC MASK is V1.5.E-limited (fallback to "
                          "ref addr only) - use MEM_R/W for full mask support.\n"
                          "Reference: docs/cz/debugger/breakpoints/match-modes.md")))
        mark_dirty(ep);
}

/**
 * @brief Řádky typů IORQ_R a IORQ_W: šířka portu, port a režim porovnání.
 * @param ep Stav editoru.
 * @param l  Přeložené popisky (TL_COUNT).
 */
static void trigger_rows_iorq(BptEditPanelState *ep, const char *const *l)
{
    ui_form_row(l[TL_PORT_MODE]);
    /* pořadí podle en_BP_PORT_MODE; do souboru se ukládá "8BIT" / "16BIT", ne tento text */
    const char *pm_items[BP_PORT_MODE_COUNT] = {_("8-bit"), _("16-bit")};
    int pm = (int)ep->wc_port_mode;
    if (pm < 0 || pm >= (int)BP_PORT_MODE_COUNT) pm = (int)BP_PORT_8BIT;
    next_width(ui_combo_fit_width(pm_items, BP_PORT_MODE_COUNT));
    if (ui_combo("##bpt_port_pm", &pm, pm_items, BP_PORT_MODE_COUNT)) {
        ep->wc_port_mode = (en_BP_PORT_MODE)pm;
        mark_dirty(ep);
    }
    ui_help_marker(_("Port Mode:\n"
                     "  8-bit  = IN A,(n) / OUT (n),A pattern "
                     "(port literal 0..0xFF, B register on bus is don't care).\n"
                     "  16-bit = IN r,(C) / OUT (C),r pattern "
                     "(port = full BC register 0..0xFFFF, B = high, C = low).\n"
                     "Default 8-bit covers most Z80 software. 16-bit needed for "
                     "hardware that decodes B as part of port address.\n"
                     "Reference: docs/cz/debugger/breakpoints/match-modes.md"));

    const int digits = (ep->wc_port_mode == BP_PORT_8BIT) ? 2 : 4;
    if (row_hex(l[TL_PORT], "##bpt_port", &ep->wc_port, digits, false,
                _("Z80 I/O port value. Width follows Port Mode "
                  "(8-bit = 0..0xFF, 16-bit = 0..0xFFFF where B = high, "
                  "C = low byte). In 8-bit mode upper byte of input is "
                  "ignored at runtime.")))
        mark_dirty(ep);

    if (row_match_mode(l[TL_MATCH], "##bpt_port_mm", &ep->wc_port_match_mode,
                       _("Single = trigger on exact port (default).\n"
                         "Range  = trigger when port within [Port..End Port].\n"
                         "Mask   = trigger when (port & Mask) == (Port & Mask).\n"
                         "         Useful for I/O port group matching (e.g. 0xCC..0xCF).\n"
                         "Reference: docs/cz/debugger/breakpoints/match-modes.md"))) {
        fix_range_end(ep->wc_port_match_mode, ep->wc_port, &ep->wc_port_end);
        mark_dirty(ep);
    }
    if (row_end_or_mask(ep->wc_port_match_mode, l[TL_PORT_END], l[TL_MASK], "##bpt_port", &ep->wc_port_end, &ep->wc_port_mask, digits, false,
                        _("Upper bound for RANGE match (inclusive). "
                          "Active only when Match Mode = Range."),
                        _("AND mask for MASK match. Example: Port=0xCC, "
                          "Mask=0xFC triggers on 0xCC, 0xCD, 0xCE, 0xCF.\n"
                          "Reference: docs/cz/debugger/breakpoints/match-modes.md")))
        mark_dirty(ep);
}

/**
 * @brief Řádky typu HW_EVENT: událost, podmínka spuštění a parametr.
 * @param ep Stav editoru.
 * @param l  Přeložené popisky (TL_COUNT).
 */
static void trigger_rows_event(BptEditPanelState *ep, const char *const *l)
{
    ui_form_row(l[TL_EVENT]);
    next_width(0.0f);
    const char *evt_preview = (ep->wc_event == BP_EVENT_NONE) ? _("(select event)") : bp_event_to_string(ep->wc_event);
    if (ui_combo_begin("##bpt_event", evt_preview)) {
        const bool none_selected = (ep->wc_event == BP_EVENT_NONE);
        if (ImGui::Selectable(_("(none)"), none_selected) && !none_selected) {
            ep->wc_event = BP_EVENT_NONE;
            mark_dirty(ep);
        }
        static const en_BP_EVENT_KIND order[] = {BP_EVT_KIND_SIGNAL, BP_EVT_KIND_CHANGE, BP_EVT_KIND_POINT_PARAM, BP_EVT_KIND_POINT_NOPARAM};
        for (size_t k = 0; k < G_N_ELEMENTS(order); k++) {
            bool section_emitted = false;
            for (int e = 1; e < (int)BP_EVENT_COUNT; e++) {
                const en_BP_EVENT ev = (en_BP_EVENT)e;
                if (bp_event_get_kind(ev) != order[k]) continue;
                /* události, které současný stroj nemá, se nenabízejí */
                if (!bp_event_is_supported_on_current_arch(ev)) continue;
                if (!section_emitted) {
                    ImGui::SeparatorText(event_kind_section_label(order[k]));
                    section_emitted = true;
                }
                const bool is_sel = (ep->wc_event == ev);
                if (ImGui::Selectable(bp_event_to_string(ev), is_sel) && !is_sel) {
                    ep->wc_event = ev;
                    mark_dirty(ep);
                }
                ui_tooltip(get_event_help(ev));
            }
        }
        ui_combo_end();
    }
    ui_help_marker(_("Hardware event to monitor. Categorized:\n"
                     "  Signal - 0/1 line with trigger condition (Low/High/Rising/Falling/Changed)\n"
                     "  Change - fires on every change (mode, palette, palgrp, border)\n"
                     "  Point  - parametrized (raster:N) or one-shot (CPU events)\n"
                     "Reference: docs/cz/debugger/breakpoints/hw-events.md"));

    /* podmínka spuštění: jen u signálů, jinak zakázaný řádek */
    const bool has_trigger = (bp_event_get_kind(ep->wc_event) == BP_EVT_KIND_SIGNAL);
    ui_form_disabled_begin(!has_trigger);
    ui_form_row(l[TL_TRIGGER]);
    next_width(0.0f);
    if (ui_combo_begin("##bpt_event_trigger", has_trigger ? trigger_label(ep->wc_event_trigger) : "-")) {
        static const en_BP_EVENT_TRIGGER order_trig[] = {BP_EVT_TRIG_LOW, BP_EVT_TRIG_HIGH, BP_EVT_TRIG_RISING, BP_EVT_TRIG_FALLING, BP_EVT_TRIG_CHANGED};
        for (size_t i = 0; i < G_N_ELEMENTS(order_trig); i++) {
            const en_BP_EVENT_TRIGGER t = order_trig[i];
            draw_trigger_arrow(t);
            const bool is_sel = (ep->wc_event_trigger == t);
            char item[96];
            snprintf(item, sizeof(item), "%s###bpt_trig_%d", trigger_label(t), (int)t);
            if (ImGui::Selectable(item, is_sel) && !is_sel) {
                ep->wc_event_trigger = t;
                mark_dirty(ep);
            }
        }
        ui_combo_end();
    }
    ui_form_disabled_end();
    ui_help_marker(_("Trigger condition (only for Signal events):\n"
                     "  0 (Low)   - fires while signal level is low\n"
                     "  1 (High)  - fires while signal level is high\n"
                     "  Rising    - fires on 0->1 transition\n"
                     "  Falling   - fires on 1->0 transition\n"
                     "  Changed   - fires on any transition\n"
                     "Default Rising preserves legacy 'fire-on-event' behavior.\n"
                     "Reference: docs/cz/debugger/breakpoints/hw-events.md"));

    /* parametr: jen u událostí s parametrem (řádek rastru), jinak zakázaný řádek */
    const bool has_param = (bp_event_get_kind(ep->wc_event) == BP_EVT_KIND_POINT_PARAM);
    ui_form_disabled_begin(!has_param);
    ui_form_row(l[TL_PARAM]);
    {
        UiMonoFontScope mono;
        ImGui::SetNextItemWidth(ui_field_width("00000") + 2.0f * ui_px(UI_CONTROL_PAD_X));
        if (ImGui::InputText("##bpt_event_param", ep->wc_event_param, sizeof(ep->wc_event_param), ImGuiInputTextFlags_CharsDecimal)) mark_dirty(ep);
    }
    ui_form_disabled_end();
    if (ep->wc_event == BP_EVENT_GDG_RASTER) {
        char hint[64];
        snprintf(hint, sizeof(hint), _("(scanline 0..%u)"), (unsigned)(VIDEO_SCREEN_HEIGHT - 1));
        ui_form_hint(hint);
    }
}

/**
 * @brief Řádky typu SP_THRESHOLD: práh nebo dolní mez, režim a horní mez.
 * @param ep Stav editoru.
 * @param l  Přeložené popisky (TL_COUNT).
 */
static void trigger_rows_sp(BptEditPanelState *ep, const char *const *l)
{
    const bool window = (ep->wc_sp_mode == BP_SP_WINDOW);
    if (row_hex(window ? l[TL_SP_LOWER] : l[TL_SP], "##bpt_sp_threshold", &ep->wc_sp_threshold, 4, false,
                _("SINGLE: SP value to cross down (stack overflow detect).\n"
                  "WINDOW: Lower bound of allowed SP range.")))
        mark_dirty(ep);

    ui_form_row(l[TL_SP_MODE]);
    /* pořadí podle en_BP_SP_MODE; do souboru se ukládá "SINGLE" / "WINDOW" */
    const char *sp_items[BP_SP_MODE_COUNT] = {_("Single"), _("Window")};
    int sm = (int)ep->wc_sp_mode;
    if (sm < 0 || sm >= (int)BP_SP_MODE_COUNT) sm = (int)BP_SP_SINGLE;
    next_width(ui_combo_fit_width(sp_items, BP_SP_MODE_COUNT));
    if (ui_combo("##bpt_sp_mode", &sm, sp_items, BP_SP_MODE_COUNT)) {
        ep->wc_sp_mode = (en_BP_SP_MODE)sm;
        if (ep->wc_sp_mode == BP_SP_WINDOW && ep->wc_sp_upper < ep->wc_sp_threshold) ep->wc_sp_upper = ep->wc_sp_threshold;
        mark_dirty(ep);
    }
    ui_help_marker(_("Single = trigger when SP descends through SP Threshold "
                     "(stack overflow detect, default V1).\n"
                     "Window = trigger when SP leaves [Lower..Upper] range "
                     "(stack corruption / cross-task switch detect).\n"
                     "Reference: docs/cz/debugger/breakpoints/match-modes.md"));

    if (row_hex(l[TL_SP_UPPER], "##bpt_sp_upper", &ep->wc_sp_upper, 4, ep->wc_sp_mode != BP_SP_WINDOW,
                _("Upper SP value of the allowed window. Lower = SP Threshold. "
                  "Trigger fires on transition from inside [Lower..Upper] to outside. "
                  "Edge-triggered: pre-existing outside SP at startup will not "
                  "spam - waits for transition.\n"
                  "Reference: docs/cz/debugger/breakpoints/match-modes.md")))
        mark_dirty(ep);
}

/**
 * @brief Řádky typu IRQ: režimy přerušení, filtr RST v IM 0 a filtry vektoru a obsluhy v IM 2.
 * @param ep Stav editoru.
 * @param l  Přeložené popisky (TL_COUNT).
 */
static void trigger_rows_irq(BptEditPanelState *ep, const char *const *l)
{
    ui_form_row_wide();
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
    ImGui::TextUnformatted(_("IRQ - CPU acknowledged INT (post-dispatch)"));
    ImGui::PopStyleColor();

    ui_form_row(l[TL_IM_MODES]);
    if (ui_checkbox(_L("IM 0##bpt_irq_im0_en"), &ep->wc_im0_enabled)) mark_dirty(ep);
    ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    if (ui_checkbox(_L("IM 1##bpt_irq_im1_en"), &ep->wc_im1_enabled)) mark_dirty(ep);
    ImGui::SameLine(0.0f, ui_px(UI_GROUP_GAP));
    if (ui_checkbox(_L("IM 2##bpt_irq_im2_en"), &ep->wc_im2_enabled)) mark_dirty(ep);
    ui_help_marker(_("Choose Z80 interrupt modes to monitor. At least one "
                     "must be selected. BP fires only when CPU dispatches in "
                     "an enabled mode. Each enabled IM mode reveals its own "
                     "sub-filter section below.\n"
                     "Reference: docs/cz/debugger/breakpoints/irq-filter.md"));

    if (ep->wc_im0_enabled) {
        /* osm instrukcí RST jako přepínací štítky; bit i = instrukce 0xC7 + i * 8 */
        static const char *const rst[BPT_EDIT_RST_COUNT] = {"0x00", "0x08", "0x10", "0x18", "0x20", "0x28", "0x30", "0x38"};
        bool states[BPT_EDIT_RST_COUNT];
        for (int i = 0; i < BPT_EDIT_RST_COUNT; i++) states[i] = (ep->wc_im0_rst_mask & (uint8_t)(1u << i)) != 0;
        ui_form_row(l[TL_RST]);
        next_width(ui_toggle_chips_fit_width(rst, BPT_EDIT_RST_COUNT));
        if (ui_toggle_chips("##bpt_irq_rst", rst, states, BPT_EDIT_RST_COUNT)) {
            uint8_t m = 0;
            for (int i = 0; i < BPT_EDIT_RST_COUNT; i++)
                if (states[i]) m |= (uint8_t)(1u << i);
            ep->wc_im0_rst_mask = m;
            mark_dirty(ep);
        }
        ui_help_marker(_("Filter triggers by RST opcode pushed on the bus "
                         "during IM 0 dispatch. Empty (no checkbox set) = "
                         "match all RSTs (legacy V1 behavior). Mask bit i "
                         "matches RST opcode (0xC7 + i*8).\n"
                         "Reference: docs/cz/debugger/breakpoints/irq-filter.md"));
        ui_form_hint(_("None selected = match all."));
    }

    if (ep->wc_im1_enabled) {
        ui_form_row_wide();
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
        ImGui::TextUnformatted(_("IM 1 always dispatches RST 0x38 (no extra filter)"));
        ImGui::PopStyleColor();
        ui_help_marker(_("In IM 1 the Z80 always dispatches via RST 38h. "
                         "There are no per-vector or per-source sub-filters "
                         "available - if IM 1 is enabled, every IM 1 "
                         "dispatch will fire the BP (subject to other "
                         "BP rules - condition, hits, skip).\n"
                         "Reference: docs/cz/debugger/breakpoints/irq-filter.md"));
    }

    if (!ep->wc_im2_enabled) return;

    ui_form_section(_("IM 2 sub-filters"));

    /* filtr podle adresy vektoru */
    ui_form_row_nolabel();
    if (ui_checkbox(_L("Filter by IM2 vector address##bpt_irq_vec_en"), &ep->wc_im2_vector_enabled)) mark_dirty(ep);
    ui_help_marker(_("Filter triggers only when CPU dispatches IM2 INT "
                     "through this exact vector slot. Vector address is "
                     "computed as (I register << 8) | low byte from the "
                     "data bus, including bit 0 (the Z80 does not mask "
                     "it). To ignore bit 0, use match mode Mask with "
                     "mask 0xFFFE.\n"
                     "Reference: docs/cz/debugger/breakpoints/irq-filter.md"));
    const bool vec_off = !ep->wc_im2_vector_enabled;
    if (row_hex(l[TL_VEC], "##bpt_irq_vec_addr", &ep->wc_im2_vector_addr, 4, vec_off, NULL)) mark_dirty(ep);
    ui_form_disabled_begin(vec_off);
    if (row_match_mode(l[TL_VEC_MM], "##bpt_irq_vec_mm", &ep->wc_im2_vector_match_mode,
                       _("Single = trigger on exact vector address (default V1.5).\n"
                         "Range  = trigger when vector within [Vector..End] inclusive.\n"
                         "Mask   = trigger when (vector & Mask) == (Vector & Mask).\n"
                         "         Useful for matching vector page slots.\n"
                         "Note: the whole vector address is compared, including "
                         "bit 0 (no mask is applied implicitly). To ignore bit 0, "
                         "use Mask with mask 0xFFFE.\n"
                         "Reference: docs/cz/debugger/breakpoints/irq-filter.md"))) {
        fix_range_end(ep->wc_im2_vector_match_mode, ep->wc_im2_vector_addr, &ep->wc_im2_vector_addr_end);
        mark_dirty(ep);
    }
    ui_form_disabled_end();
    if (row_end_or_mask(ep->wc_im2_vector_match_mode, l[TL_VEC_END], l[TL_VEC_MASK], "##bpt_irq_vec", &ep->wc_im2_vector_addr_end,
                        &ep->wc_im2_vector_mask, 4, vec_off,
                        _("Upper bound for RANGE match (inclusive). "
                          "Active only when Vector Match Mode = Range."),
                        _("AND mask for MASK match. Trigger when "
                          "(vector & Mask) == (Vector & Mask). "
                          "Default 0xFFFF = identical to Single mode. "
                          "Example: Vector=0xFE10, Mask=0xFFE0 triggers on "
                          "any vector in 0xFE00..0xFE1F page slot range.")))
        mark_dirty(ep);

    /* filtr podle adresy obsluhy */
    ui_form_row_nolabel();
    if (ui_checkbox(_L("Filter by IM2 ISR address##bpt_irq_isr_en"), &ep->wc_im2_isr_enabled)) mark_dirty(ep);
    ui_help_marker(_("Filter triggers only when CPU jumps to this ISR "
                     "after IM2 dispatch. ISR address is read by CPU "
                     "from the IM2 vector table during dispatch.\n"
                     "Reference: docs/cz/debugger/breakpoints/irq-filter.md"));
    const bool isr_off = !ep->wc_im2_isr_enabled;
    if (row_hex(l[TL_ISR], "##bpt_irq_isr_addr", &ep->wc_im2_isr_addr, 4, isr_off, NULL)) mark_dirty(ep);
    ui_form_disabled_begin(isr_off);
    if (row_match_mode(l[TL_ISR_MM], "##bpt_irq_isr_mm", &ep->wc_im2_isr_match_mode,
                       _("Single = trigger on exact ISR address (default V1.5).\n"
                         "Range  = trigger when ISR within [ISR..End] inclusive.\n"
                         "Mask   = trigger when (isr & Mask) == (ISR & Mask).\n"
                         "         Useful for matching ISR memory regions.\n"
                         "Reference: docs/cz/debugger/breakpoints/irq-filter.md"))) {
        fix_range_end(ep->wc_im2_isr_match_mode, ep->wc_im2_isr_addr, &ep->wc_im2_isr_addr_end);
        mark_dirty(ep);
    }
    ui_form_disabled_end();
    if (row_end_or_mask(ep->wc_im2_isr_match_mode, l[TL_ISR_END], l[TL_ISR_MASK], "##bpt_irq_isr", &ep->wc_im2_isr_addr_end, &ep->wc_im2_isr_mask, 4,
                        isr_off,
                        _("Upper bound for RANGE match (inclusive). "
                          "Active only when ISR Match Mode = Range."),
                        _("AND mask for MASK match. Trigger when "
                          "(isr & Mask) == (ISR & Mask). "
                          "Default 0xFFFF = identical to Single mode.")))
        mark_dirty(ep);
}

/**
 * @brief Řádky typu IRQ_SIG: zdroje přerušení.
 * @param ep Stav editoru.
 * @param l  Přeložené popisky (TL_COUNT).
 */
static void trigger_rows_irq_sig(BptEditPanelState *ep, const char *const *l)
{
    ui_form_row_wide();
    ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
    ImGui::TextUnformatted(_("IRQ_SIG - peripheral INT line raise (pre-dispatch)"));
    ImGui::PopStyleColor();

    static const struct {
        uint8_t bit;       /**< bit masky zdrojů */
        const char *label; /**< popisek s ID (jména čipů se nepřekládají, "Other" ano) */
    } sig_items[BPT_EDIT_SIG_COUNT] = {
        {(uint8_t)BP_IRQ_SIG_PIOZ80_PORT_A, N_("PIOZ80 PORT_A##bpt_sig_pa")}, {(uint8_t)BP_IRQ_SIG_PIOZ80_PORT_B, N_("PIOZ80 PORT_B##bpt_sig_pb")},
        {(uint8_t)BP_IRQ_SIG_CTC2, N_("CTC2##bpt_sig_ctc2")},                {(uint8_t)BP_IRQ_SIG_FDC, N_("FDC##bpt_sig_fdc")},
        {(uint8_t)BP_IRQ_SIG_OTHER, N_("Other (bus latch)##bpt_sig_other")},
    };
    for (int i = 0; i < BPT_EDIT_SIG_COUNT; i++) {
        /* první zdroj na řádku s popiskem, další pod ním ve sloupci prvků */
        if (i == 0) ui_form_row(l[TL_SOURCES]);
        else ui_form_row_nolabel();
        bool checked = (ep->wc_irq_sig_source_mask & sig_items[i].bit) != 0;
        if (ui_checkbox(_L(sig_items[i].label), &checked)) {
            if (checked) ep->wc_irq_sig_source_mask |= sig_items[i].bit;
            else ep->wc_irq_sig_source_mask &= (uint8_t)~sig_items[i].bit;
            mark_dirty(ep);
        }
        if (i == 0)
            ui_help_marker(_("Choose peripheral INT line sources to monitor "
                             "(pre-dispatch). PIOZ80 PORT_A/B = Z80 PIO chip "
                             "interrupts. CTC2 = CTC channel 2 (timer/counter). "
                             "FDC = floppy disk controller (WD279x). Other = "
                             "other unrecognized INT sources (bus latch). "
                             "Multi-source BP fires when ANY selected source "
                             "raises (OR semantics).\n"
                             "Reference: docs/cz/debugger/breakpoints/irq-sig.md"));
    }
    ui_form_hint(_("(at least one required, OR semantics)"));
}

/**
 * @brief Oddíl "Live test" záložky Trigger: pole výrazu, tlačítko Test a výsledek.
 *
 * Výraz vyhodnotí emulační vlákno (dbg_ui_bp_test_eval(): kontext jako
 * u breakpointu mimo zásah, znak `!` se ignoruje); UI vlákno stav
 * emulátoru nečte. Volání blokuje do vyřízení příkazu.
 *
 * @param ep Stav editoru.
 */
static void trigger_live_test(BptEditPanelState *ep)
{
    ui_form_section(_("Live test"));
    ui_form_row_wide();
    const char *test_lbl = _L("Test##bpt_panel_test");
    const float btn_w = ui_button_icon_fit_width(test_lbl, NULL);
    bool run = false;
    {
        UiMonoFontScope mono;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - btn_w - ui_px(UI_ROW_GAP));
        if (ImGui::InputTextWithHint("##bpt_test_expr", _("expression"), ep->wc_test_expr, sizeof(ep->wc_test_expr), ImGuiInputTextFlags_EnterReturnsTrue))
            run = true;
    }
    ImGui::SameLine(0.0f, ui_px(UI_ROW_GAP));
    if (ui_button(test_lbl, UI_BUTTON_DEFAULT)) run = true;
    ui_tooltip(_("Evaluate the expression now, with the current state of the emulator."));

    if (run && !ui_tabs_body_hidden()) {
        st_DBGAPI_BP_TEST_EVAL_PARAM p;
        memset(&p, 0, sizeof(p));
        p.expr_text = ep->wc_test_expr;
        if (!dbg_ui_bp_test_eval(&p)) {
            snprintf(ep->wc_test_result, sizeof(ep->wc_test_result), "%s", _("The emulator did not respond in time."));
            ep->wc_test_failed = true;
        } else if (p.out_ok) {
            snprintf(ep->wc_test_result, sizeof(ep->wc_test_result), "= %d  (0x%X)", (int)p.out_value, (unsigned)p.out_value);
            ep->wc_test_failed = false;
        } else {
            snprintf(ep->wc_test_result, sizeof(ep->wc_test_result), "%s", p.out_error);
            ep->wc_test_failed = true;
        }
    }
    /* řádek výsledku je vyhrazený vždy, aby se výška záložky po zkoušce nezměnila */
    ui_form_row_wide();
    {
        UiMonoFontScope mono;
        ImGui::PushStyleColor(ImGuiCol_Text, ep->wc_test_failed ? UI_COL_RED_TEXT : UI_COL_GREEN_TEXT);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(ep->wc_test_result[0] ? ep->wc_test_result : " ");
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
}

/**
 * @brief Tělo záložky Trigger: typ, řádky podle typu a oddíl Live test.
 * @param ep Stav editoru.
 */
static void render_tab_trigger(BptEditPanelState *ep)
{
    const char *l[TL_COUNT];
    trigger_labels(l);
    ui_form_set_next_control_need(control_need());
    if (!ui_form_begin("trigger", l, TL_COUNT)) return;

    ui_form_row(l[TL_TYPE]);
    const char *type_items[BPT_TYPE_COUNT];
    for (int t = 0; t < (int)BPT_TYPE_COUNT; t++) type_items[t] = bpt_type_to_string((en_BPT_TYPE)t);
    next_width(ui_combo_fit_width(type_items, BPT_TYPE_COUNT));
    if (ui_combo_begin("##bpt_smart_type", bpt_type_to_string(ep->wc_type))) {
        for (int t = 0; t < (int)BPT_TYPE_COUNT; t++) {
            const bool is_selected = (ep->wc_type == (en_BPT_TYPE)t);
            if (ImGui::Selectable(type_items[t], is_selected) && !is_selected) {
                ep->wc_type = (en_BPT_TYPE)t;
                mark_dirty(ep);
            }
            ui_tooltip(get_type_help((en_BPT_TYPE)t));
        }
        ui_combo_end();
    }
    ui_help_marker(get_type_help(ep->wc_type));

    if (is_mem_type(ep->wc_type)) {
        trigger_rows_mem(ep, l);
    } else if (ep->wc_type == BPT_TYPE_IORQ_R || ep->wc_type == BPT_TYPE_IORQ_W) {
        trigger_rows_iorq(ep, l);
    } else if (ep->wc_type == BPT_TYPE_HW_EVENT) {
        trigger_rows_event(ep, l);
    } else if (ep->wc_type == BPT_TYPE_SP_THRESHOLD) {
        trigger_rows_sp(ep, l);
    } else if (ep->wc_type == BPT_TYPE_IRQ) {
        trigger_rows_irq(ep, l);
    } else if (ep->wc_type == BPT_TYPE_IRQ_SIG) {
        trigger_rows_irq_sig(ep, l);
    } else if (ep->wc_type == BPT_TYPE_GLOBAL) {
        ui_form_row_wide();
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(_("Global BP - fires when condition is true (per-instruction probe)"));
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

    trigger_live_test(ep);
    ui_form_end();
}

/* ================================================================
 * Záložky Condition, Action, Name and group
 * ================================================================ */

/**
 * @brief Tělo záložky Condition: podmínka, hrana a počty průchodů.
 * @param ep Stav editoru.
 */
static void render_tab_condition(BptEditPanelState *ep)
{
    const char *l[2] = {_("Hit count"), _("Skip count")};
    ui_form_set_next_control_need(control_need());
    if (!ui_form_begin("condition", l, 2)) return;

    ui_form_row_wide();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(_("Condition (expression)"));
    ui_help_marker(_("Expression evaluated BEFORE the trigger. Returns zero = "
                     "BP does not fire. Reference: docs/cz/debugger/breakpoints/expression-syntax.md"));
    ui_form_row_wide();
    if (multiline_field("##bpt_expr", ep->wc_expr, sizeof(ep->wc_expr))) {
        mark_dirty(ep);
        ep->wc_expr_validated = false;
        ep->wc_expr_err[0] = '\0';
    }
    if (ep->wc_expr_validated && ep->wc_expr_err[0]) {
        ui_form_row_wide();
        error_text(ep->wc_expr_err);
    }

    ui_form_row_wide();
    if (ui_checkbox(_L("Edge-triggered##bpt_edge"), &ep->wc_edge_triggered)) mark_dirty(ep);
    ui_help_marker(_("Trigger only on false->true transition (= for state machines "
                     "and global conditions where level-trigger would spam)."));

    ui_form_row(l[0]);
    int hc = (ep->wc_hit_count > (uint32_t)BPT_EDIT_COUNT_MAX) ? BPT_EDIT_COUNT_MAX : (int)ep->wc_hit_count;
    if (ui_stepper_int("##bpt_hitc", &hc, 0, BPT_EDIT_COUNT_MAX, 1, NULL)) {
        ep->wc_hit_count = (uint32_t)hc;
        mark_dirty(ep);
    }
    ui_help_marker(_("Fire on Nth pass (0 = every hit)."));

    ui_form_row(l[1]);
    int sc = (ep->wc_skip_count > (uint32_t)BPT_EDIT_COUNT_MAX) ? BPT_EDIT_COUNT_MAX : (int)ep->wc_skip_count;
    if (ui_stepper_int("##bpt_skipc", &sc, 0, BPT_EDIT_COUNT_MAX, 1, NULL)) {
        ep->wc_skip_count = (uint32_t)sc;
        mark_dirty(ep);
    }
    ui_help_marker(_("Ignore first N passes, then start counting hit count."));

    ui_form_end();
}

/**
 * @brief Tělo záložky Action: režim a text akce.
 *
 * Stop = bez akce (pole je prázdné a zakázané), Log only = vygenerovaný
 * text se jménem, které breakpoint ponese (pole zakázané), Custom =
 * upravitelný skript.
 *
 * @param ep Stav editoru.
 */
static void render_tab_action(BptEditPanelState *ep)
{
    const char *l[1] = {_("Mode")};
    ui_form_set_next_control_need(control_need());
    if (!ui_form_begin("action", l, 1)) return;

    ui_form_row(l[0]);
    /* pořadí podle BptActionMode */
    const char *modes[3] = {_("Stop"), _("Log only"), _("Custom")};
    int mode = (int)ep->wc_action_mode;
    next_width(ui_segmented_fit_width(modes, 3));
    if (ui_segmented("##bpt_act_mode", modes, 3, &mode) && mode >= 0 && mode <= (int)BPT_ACTION_MODE_CUSTOM) {
        ep->wc_action_mode = (BptActionMode)mode;
        ep->wc_action_validated = false;
        ep->wc_action_err[0] = '\0';
        mark_dirty(ep);
    }
    ui_help_marker(_("Reaction AFTER the trigger:\n"
                     "  Stop = classic BP, halts the emulator\n"
                     "  Log only = TTY output + continue (log \"BP X\"; continue)\n"
                     "  Custom = full mini-DSL script\n"
                     "Reference: docs/cz/debugger/breakpoints/action-dsl.md"));

    ui_form_row_wide();
    if (ep->wc_action_mode == BPT_ACTION_MODE_CUSTOM) {
        if (multiline_field("##bpt_action", ep->wc_action, sizeof(ep->wc_action))) {
            mark_dirty(ep);
            ep->wc_action_validated = false;
            ep->wc_action_err[0] = '\0';
        }
    } else {
        /* náhled: prázdná akce, nebo vygenerovaný záznam se jménem, které breakpoint ponese */
        char preview[BPT_EDIT_ACTION_BUFLEN] = "";
        if (ep->wc_action_mode == BPT_ACTION_MODE_LOG_ONLY) {
            char name[sizeof(ep->wc_name) + 16];
            bpt_edit_effective_name(ep, name, sizeof(name));
            bpt_edit_generate_log_action(preview, sizeof(preview), name);
        }
        ImGui::BeginDisabled(true);
        multiline_field("##bpt_action_preview", preview, sizeof(preview));
        ImGui::EndDisabled();
    }
    if (ep->wc_action_mode == BPT_ACTION_MODE_STOP) ui_form_hint_wide(_("(action empty - BP halts the emulator)"));
    if (ep->wc_action_validated && ep->wc_action_err[0]) {
        ui_form_row_wide();
        error_text(ep->wc_action_err);
    }

    ui_form_end();
}

/**
 * @brief Barevné políčko s výběrem barvy v okénku.
 * @param id    ID políčka a okénka.
 * @param color Barva, složky 0 až 1; mění se na místě.
 * @return true = uživatel barvu změnil.
 */
static bool color_field(const char *id, float color[3])
{
    bool changed = false;
    const ImVec4 col4(color[0], color[1], color[2], 1.0f);
    const float h = ui_px(UI_CONTROL_H);
    if (ImGui::ColorButton(id, col4, ImGuiColorEditFlags_NoTooltip, ImVec2(h * 2.0f, h))) ImGui::OpenPopup(id);
    if (ImGui::BeginPopup(id)) {
        if (ImGui::ColorPicker3("##picker", color, ImGuiColorEditFlags_NoSidePreview)) changed = true;
        ImGui::EndPopup();
    }
    return changed;
}

/**
 * @brief Tělo záložky Name and group: skupina, automatické jméno, jméno a barvy.
 *
 * Při automatickém jménu je pole Name zakázané a ukazuje jméno, které
 * vytvoří jádro; jméno zadané uživatelem zůstává v pracovní kopii pro
 * případ vypnutí volby.
 *
 * @param ep Stav editoru.
 */
static void render_tab_name(BptEditPanelState *ep)
{
    const char *l[4] = {_("Group"), _("Name"), _("Text color"), _("Background color")};
    ui_form_set_next_control_need(control_need());
    if (!ui_form_begin("name", l, 4)) return;

    ui_form_row(l[0]);
    next_width(0.0f);
    const char *current = _("(root)");
    if (ep->wc_parent_group_id >= 0) {
        const st_BPTGROUP *grp = breakpoints_group_find_by_id(ep->wc_parent_group_id);
        if (grp && grp->name) current = grp->name;
    }
    if (ui_combo_begin("##bpt_grp_dd", current)) {
        const bool root_sel = (ep->wc_parent_group_id < 0);
        if (ImGui::Selectable(_("(root)"), root_sel) && !root_sel) {
            ep->wc_parent_group_id = -1;
            mark_dirty(ep);
        }
        for (unsigned i = 0; i < g_breakpoints.groups->len; i++) {
            const st_BPTGROUP *grp = &g_array_index(g_breakpoints.groups, st_BPTGROUP, i);
            const bool is_sel = (ep->wc_parent_group_id == grp->id);
            char item[192];
            snprintf(item, sizeof(item), "%s###grp_%d", (grp->name && grp->name[0]) ? grp->name : _("(unnamed)"), grp->id);
            if (ImGui::Selectable(item, is_sel) && !is_sel) {
                ep->wc_parent_group_id = grp->id;
                mark_dirty(ep);
            }
        }
        ui_combo_end();
    }
    ui_help_marker(_("Tree organization. Drag-drop in BP list = move between groups."));

    ui_form_row_nolabel();
    if (ui_checkbox(_L("Auto-generated name##bpt_panel"), &ep->wc_auto_name)) mark_dirty(ep);

    ui_form_row(l[1]);
    if (ep->wc_auto_name) {
        char preview[64];
        bpt_edit_auto_name(ep, preview, sizeof(preview));
        ImGui::BeginDisabled(true);
        ImGui::InputText("##bpt_name_auto", preview, sizeof(preview), ImGuiInputTextFlags_ReadOnly);
        ImGui::EndDisabled();
    } else {
        if (ImGui::InputText("##bpt_name", ep->wc_name, sizeof(ep->wc_name))) mark_dirty(ep);
    }

    ui_form_row(l[2]);
    if (color_field("##bpt_fg", ep->wc_fg_color)) mark_dirty(ep);
    ui_form_row(l[3]);
    if (color_field("##bpt_bg", ep->wc_bg_color)) mark_dirty(ep);

    ui_form_end();
}

/* ================================================================
 * Okno
 * ================================================================ */

/**
 * @brief Hlavička editoru breakpointu: Enabled vlevo, u existujícího breakpointu vpravo Hits a Reset.
 * @param ep Stav editoru.
 */
static void render_event_header(BptEditPanelState *ep)
{
    ui_layout_push();
    if (ui_checkbox(_L("Enabled##bpt_panel_top"), &ep->wc_enabled)) mark_dirty(ep);
    const st_BPT *bpt = (ep->edit_id >= 0) ? breakpoints_find_by_id(ep->edit_id) : NULL;
    if (bpt) {
        char num[32];
        snprintf(num, sizeof(num), "%llu", (unsigned long long)bpt->hits);
        const char *reset_lbl = _L("Reset###bpt_hits");
        const char *hits_lbl = _("Hits");
        const float gap = ui_px(UI_ROW_GAP);
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        const float lbl_w = ceilf(ImGui::CalcTextSize(hits_lbl).x);
        ImGui::PopFont();
        float num_w;
        {
            UiMonoFontScope mono;
            num_w = ceilf(ImGui::CalcTextSize(num).x);
        }
        const float btn_w = ui_button_icon_fit_width(reset_lbl, NULL);
        const float total = lbl_w + gap + num_w + gap + btn_w;
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::SameLine();
        const float x = right - total;
        if (x > ImGui::GetCursorPosX()) ImGui::SetCursorPosX(x);
        ImGui::AlignTextToFramePadding();
        ImGui::PushFont(NULL, UI_FONT_SMALL);
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
        ImGui::TextUnformatted(hits_lbl);
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::SameLine(0.0f, gap);
        {
            UiMonoFontScope mono;
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(num);
        }
        ImGui::SameLine(0.0f, gap);
        /* počítadlo zvyšuje emulační vlákno, nuluje ho proto také ono */
        if (ui_button(reset_lbl, UI_BUTTON_DEFAULT)) (void)dbg_ui_bp_reset_hits(ep->edit_id);
        ui_tooltip(_("Reset the hit counter of this breakpoint to zero."));
    }
    ui_layout_pop();
}

/**
 * @brief Obsah editoru breakpointu: hlavička a čtyři záložky.
 * @param ep Stav editoru.
 */
static void render_event_panel(BptEditPanelState *ep)
{
    render_event_header(ep);
    ui_gap(UI_ROW_GAP);
    if (!ui_tabs_begin(BPT_EDIT_TABS_ID)) return;
    static const struct {
        const char *label;           /**< popisek záložky (msgid) */
        const char *id;              /**< ID těla */
        void (*render)(BptEditPanelState *); /**< kreslení těla */
    } tabs[BPT_EDIT_TAB_COUNT] = {
        {N_("Trigger##bpt_tab_trigger"), "trigger", render_tab_trigger},
        {N_("Condition##bpt_tab_condition"), "condition", render_tab_condition},
        {N_("Action##bpt_tab_action"), "action", render_tab_action},
        {N_("Name and group##bpt_tab_name"), "name", render_tab_name},
    };
    for (int i = 0; i < (int)BPT_EDIT_TAB_COUNT; i++) {
        const bool body = ui_tab(_L(tabs[i].label));
        if (bpt_edit_tab_has_error(ep, (en_BPT_EDIT_TAB)i)) ui_tab_mark_error();
        if (body) {
            ui_tabs_body_begin(tabs[i].id);
            tabs[i].render(ep);
            ui_tabs_body_end();
        }
    }
    ui_tabs_end();
}

/**
 * @brief Obsah editoru skupiny: Enabled (cascade), jméno, barvy a počet členů.
 * @param ep Stav editoru.
 */
static void render_group_panel(BptEditPanelState *ep)
{
    const char *l[3] = {_("Name"), _("Text color"), _("Background color")};
    if (!ui_form_begin("group", l, 3)) return;

    ui_form_row_wide();
    if (ui_checkbox(_L("Enabled (cascade)##bpt_grp_panel"), &ep->wc_enabled)) mark_dirty(ep);

    ui_form_row(l[0]);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    if (ImGui::InputText("##bpt_grp_name", ep->wc_name, sizeof(ep->wc_name))) mark_dirty(ep);

    ui_form_row(l[1]);
    if (color_field("##bpt_grp_fg", ep->wc_fg_color)) mark_dirty(ep);
    ui_form_row(l[2]);
    if (color_field("##bpt_grp_bg", ep->wc_bg_color)) mark_dirty(ep);

    if (ep->edit_id >= 0) {
        int total = 0, enabled = 0;
        for (unsigned i = 0; i < g_breakpoints.breakpoints->len; i++) {
            const st_BPT *bpt = &g_array_index(g_breakpoints.breakpoints, st_BPT, i);
            if (bpt->parent != ep->edit_id) continue;
            total++;
            if (bpt->enabled) enabled++;
        }
        char text[128];
        snprintf(text, sizeof(text), _("Children: %d BP (%d enabled)"), total, enabled);
        ui_form_row_wide();
        ImGui::PushStyleColor(ImGuiCol_Text, UI_COL_TEXT_SECONDARY);
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
    }
    ui_form_end();
}

/**
 * @brief Složí titulek okna editoru (bez ID).
 * @param ep        Stav editoru.
 * @param[out] buf  Titulek: "New Breakpoint", "Edit Breakpoint #N", "New Group" nebo "Edit Group <jméno>", u neuložených změn s " *".
 * @param size      Velikost bufferu.
 */
static void compose_title(const BptEditPanelState *ep, char *buf, size_t size)
{
    const char *dirty_mark = ep->dirty ? " *" : "";
    if (ep->type == BPT_ITEM_GROUP) {
        if (ep->edit_id >= 0) snprintf(buf, size, "%s %s%s", _("Edit Group"), ep->wc_name[0] ? ep->wc_name : "?", dirty_mark);
        else snprintf(buf, size, "%s%s", _("New Group"), dirty_mark);
    } else {
        if (ep->edit_id >= 0) snprintf(buf, size, "%s #%d%s", _("Edit Breakpoint"), ep->edit_id, dirty_mark);
        else snprintf(buf, size, "%s%s", _("New Breakpoint"), dirty_mark);
    }
}

/**
 * @brief Zpracuje stisk OK: rozbor podmínky a akce, zápis do jádra, rozhodnutí o zavření.
 *
 * Chyba rozboru zápis neblokuje (jádro text uloží a breakpoint se chová
 * jako bez podmínky nebo akce), editor ale zůstane otevřený na záložce
 * s chybou a s příznakem neuložených změn. Selže-li příkaz dbgapi, editor
 * zůstane otevřený se změnami a chybou v patičce.
 *
 * @param ep Stav editoru.
 */
static void handle_ok(BptEditPanelState *ep)
{
    bool expr_error = false, action_error = false;
    if (ep->type == BPT_ITEM_EVENT) {
        ep->wc_expr_validated = true;
        ep->wc_action_validated = true;
        ep->wc_expr_err[0] = '\0';
        ep->wc_action_err[0] = '\0';
        if (ep->wc_expr[0]) {
            bp_expr_t *e = bp_expr_parse(ep->wc_expr, ep->wc_expr_err, sizeof(ep->wc_expr_err));
            if (e) bp_expr_free(e);
        }
        if (ep->wc_action_mode == BPT_ACTION_MODE_CUSTOM && ep->wc_action[0]) {
            bp_action_t *a = bp_action_parse(ep->wc_action, ep->wc_action_err, sizeof(ep->wc_action_err));
            if (a) bp_action_free(a);
        }
        expr_error = ep->wc_expr_err[0] != '\0';
        action_error = ep->wc_action_err[0] != '\0';
    }

    const bool applied = working_copy_apply();
    ep->dirty = bpt_edit_dirty_after_apply(applied, expr_error, action_error);
    if (!applied) {
        snprintf(ep->apply_error, sizeof(ep->apply_error), "%s",
                 _("Not saved: the emulator did not respond in time, or the item no longer exists. Your changes are kept."));
    } else {
        ep->apply_error[0] = '\0';
    }
    if (bpt_edit_close_after_apply(applied, expr_error, action_error)) {
        ep->visible = false;
    } else if (applied && ep->type == BPT_ITEM_EVENT) {
        /* chyba rozboru: ukázat záložku, na které leží */
        ui_tabs_request_select(BPT_EDIT_TABS_ID, expr_error ? BPT_EDIT_TAB_CONDITION : BPT_EDIT_TAB_ACTION);
    }
}

/**
 * @brief Dotazy na zahození neuložených změn (otevření jiné položky, zavření okna).
 * @param ep Stav editoru.
 * @pre Uvnitř okna editoru.
 */
static void render_confirm_dialogs(BptEditPanelState *ep)
{
    const int discard = ui_confirm_modal("bpt_discard", &ep->show_discard_confirm, _("Discard changes?"), _("Editor has unsaved changes. Discard them?"),
                                         _L("Discard##bpt_disc"), true);
    if (discard == 1) {
        const bool prefill = ep->pending_prefill;
        open_now(ep->pending_type, ep->pending_edit_id);
        if (prefill) apply_prefill(ep->pending_prefill_type, ep->pending_prefill_value);
    }
    if (discard >= 0) ep->pending_prefill = false;

    if (ui_confirm_modal("bpt_close", &ep->show_close_confirm, _("Discard and close?"), _("Editor has unsaved changes. Close anyway?"),
                         _L("Close##bpt_clo"), true) == 1) {
        ep->visible = false;
        ep->dirty = false;
    }
}

void bpt_edit_panel_render(void)
{
    BptEditPanelState *ep = &g_bpt_ui.edit_panel;
    if (!ep->visible) return;

    /* pracovní kopie se plní při otevření; pojistka pro stav nastavený mimo funkce otevření */
    if (!ep->initialized_for_id || ep->initialized_for_id_value != ep->edit_id) working_copy_init(ep->type, ep->edit_id);

    const bool is_event = (ep->type == BPT_ITEM_EVENT);
    char title[224];
    compose_title(ep, title, sizeof(title));

    float win_w = BPT_EDIT_GROUP_WIN_W;
    if (is_event) {
        const char *l[TL_COUNT];
        trigger_labels(l);
        win_w = ui_form_fit_window_width(BPT_EDIT_WIN_W, l, TL_COUNT, control_need());
    }
    if (s_focus_request) {
        ImGui::SetNextWindowFocus();
        s_focus_request = false;
    }
    /* šířka obsahu se zadává výslovně: okno s automatickou velikostí by se jinak po přepnutí z editoru
     * breakpointu na užší editor skupiny nezúžilo (formulář bere šířku, kterou okno mělo) */
    ImGui::SetNextWindowContentSize(ImVec2(floorf(ui_px(win_w) - 2.0f * ui_px(UI_WINDOW_PAD)), 0.0f));
    bool window_open = true;
    bool close_request = false;
    const st_UI_WINDOW_SPEC spec = {title, "bpt_edit_panel", win_w, 0.0f, win_w, 0.0f, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse,
                                    UI_WINDOW_PLACE_NEAR_MOUSE, UI_WINDOW_KIND_FORM};
    if (ui_window_begin(&spec, &window_open)) {
        if (ui_window_escape_pressed()) close_request = true;

        if (is_event) render_event_panel(ep);
        else render_group_panel(ep);

        /* položka mohla mezitím zaniknout (smazání, načtení souboru, MCP) */
        const bool vanished = (ep->edit_id >= 0) &&
                              (is_event ? (breakpoints_find_by_id(ep->edit_id) == NULL) : (breakpoints_group_find_by_id(ep->edit_id) == NULL));
        st_BPT_EDIT_ERROR err;
        const bool valid = bpt_edit_validate(ep, &err) && !vanished;
        const char *footer_error = NULL;
        if (vanished) footer_error = is_event ? _("This breakpoint no longer exists.") : _("This group no longer exists.");
        else if (ep->apply_error[0]) footer_error = ep->apply_error;
        else if (err.message) footer_error = _(err.message);

        const char *buttons[] = {_L("Cancel##bpt_panel_btn"), _L("OK##bpt_panel_btn")};
        ui_dialog_footer_begin_error(footer_error, buttons, 2);
        if (ui_dialog_footer_button(buttons[0], UI_BUTTON_DEFAULT)) close_request = true;
        ImGui::BeginDisabled(!valid);
        const bool ok = ui_dialog_footer_button(buttons[1], UI_BUTTON_PRIMARY);
        ImGui::EndDisabled();
        ui_dialog_footer_end();

        if (ok && valid) handle_ok(ep);
        render_confirm_dialogs(ep);
    }
    ui_window_end();

    /* křížek, Esc a Cancel: při neuložených změnách se zeptat */
    if (!window_open) close_request = true;
    if (close_request && ep->visible) bpt_edit_panel_close();
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
