/**
 * @file   bpt_edit_logic.cpp
 * @brief  Logika editoru breakpointu bez kreslení (viz bpt_edit_logic.h).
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

#include "main.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "bpt_edit_logic.h"

#include <stdio.h>
#include <string.h>

#include "i18n.h"

/**
 * @brief Je jméno prázdné nebo jen z mezer a tabulátorů?
 * @param s Jméno; NULL = prázdné.
 * @return true = prázdné.
 */
static bool bel_name_empty(const char *s)
{
    if (!s) return true;
    for (const char *p = s; *p; p++)
        if (*p != ' ' && *p != '\t') return false;
    return true;
}

/**
 * @brief Je typ breakpointu adresový (PC_EXEC, MEM_R, MEM_W)?
 * @param t Typ.
 * @return true = typ má pole Address, zónu a režim porovnání adresy.
 */
static bool bel_is_mem_type(en_BPT_TYPE t)
{
    return t == BPT_TYPE_PC_EXEC || t == BPT_TYPE_MEM_R || t == BPT_TYPE_MEM_W;
}

/**
 * @brief Chyba záložky Trigger pro současný typ.
 * @param ep Pracovní kopie breakpointu.
 * @return Anglický zdrojový text první chyby, nebo NULL.
 */
static const char *bel_trigger_error(const BptEditPanelState *ep)
{
    switch (ep->wc_type) {
        case BPT_TYPE_PC_EXEC:
        case BPT_TYPE_MEM_R:
        case BPT_TYPE_MEM_W:
            if (ep->wc_zone == BP_ZONE_MMEXT_BANK && ep->wc_bank_match_mode == BP_MATCH_RANGE && ep->wc_bank_id_end < ep->wc_bank_id)
                return N_("End bank must not be lower than Bank ID.");
            if (ep->wc_addr_match_mode == BP_MATCH_RANGE && ep->wc_addr_end < ep->wc_addr)
                return N_("End address must not be lower than Address.");
            break;
        case BPT_TYPE_IORQ_R:
        case BPT_TYPE_IORQ_W:
            if (ep->wc_port_match_mode == BP_MATCH_RANGE && ep->wc_port_end < ep->wc_port) return N_("End port must not be lower than Port.");
            break;
        case BPT_TYPE_HW_EVENT:
            if (ep->wc_event == BP_EVENT_NONE) return N_("Select an event.");
            if (bp_event_get_kind(ep->wc_event) == BP_EVT_KIND_POINT_PARAM && ep->wc_event_param[0] == '\0')
                return N_("Enter the event parameter.");
            break;
        case BPT_TYPE_SP_THRESHOLD:
            if (ep->wc_sp_mode == BP_SP_WINDOW && ep->wc_sp_upper < ep->wc_sp_threshold)
                return N_("Upper bound must not be lower than Lower bound.");
            break;
        case BPT_TYPE_IRQ:
            if (!ep->wc_im0_enabled && !ep->wc_im1_enabled && !ep->wc_im2_enabled) return N_("Select at least one IM mode.");
            /* celá adresa včetně bitu 0, stejně jako v breakpoints_enforce_irq() */
            if (ep->wc_im2_enabled && ep->wc_im2_vector_enabled && ep->wc_im2_vector_match_mode == BP_MATCH_RANGE &&
                ep->wc_im2_vector_addr_end < ep->wc_im2_vector_addr)
                return N_("Vector End must not be lower than IM2 Vector.");
            if (ep->wc_im2_enabled && ep->wc_im2_isr_enabled && ep->wc_im2_isr_match_mode == BP_MATCH_RANGE &&
                ep->wc_im2_isr_addr_end < ep->wc_im2_isr_addr)
                return N_("ISR End must not be lower than IM2 ISR.");
            break;
        case BPT_TYPE_IRQ_SIG:
            if (ep->wc_irq_sig_source_mask == 0) return N_("Select at least one source.");
            break;
        default:
            break;
    }
    return NULL;
}

/**
 * @brief Chyba jména.
 * @param ep Pracovní kopie.
 * @return Anglický zdrojový text chyby, nebo NULL.
 */
static const char *bel_name_error(const BptEditPanelState *ep)
{
    const bool auto_name = (ep->type == BPT_ITEM_EVENT) && ep->wc_auto_name;
    if (!auto_name && bel_name_empty(ep->wc_name)) return N_("Name must not be empty.");
    return NULL;
}

bool bpt_edit_validate(const BptEditPanelState *ep, st_BPT_EDIT_ERROR *err)
{
    st_BPT_EDIT_ERROR e = {BPT_EDIT_TAB_NAME, NULL};
    if (ep->type == BPT_ITEM_EVENT) {
        e.message = bel_trigger_error(ep);
        if (e.message) e.tab = BPT_EDIT_TAB_TRIGGER;
    }
    if (!e.message) {
        e.message = bel_name_error(ep);
        e.tab = BPT_EDIT_TAB_NAME;
    }
    if (err) *err = e;
    return e.message == NULL;
}

bool bpt_edit_tab_has_error(const BptEditPanelState *ep, en_BPT_EDIT_TAB tab)
{
    switch (tab) {
        case BPT_EDIT_TAB_TRIGGER:
            return bel_trigger_error(ep) != NULL;
        case BPT_EDIT_TAB_CONDITION:
            return ep->wc_expr_validated && ep->wc_expr_err[0] != '\0';
        case BPT_EDIT_TAB_ACTION:
            return ep->wc_action_validated && ep->wc_action_err[0] != '\0';
        case BPT_EDIT_TAB_NAME:
            return bel_name_error(ep) != NULL;
        default:
            return false;
    }
}

unsigned bpt_edit_request_addr(const BptEditPanelState *ep)
{
    return bel_is_mem_type(ep->wc_type) ? (ep->wc_addr & 0xFFFFu) : 0u;
}

void bpt_edit_auto_name(const BptEditPanelState *ep, char *buf, size_t size)
{
    /* stejný tvar jako breakpoints_set_auto_name() a breakpoints_set_addr() v jádře */
    snprintf(buf, size, "Addr: 0x%04X", bpt_edit_request_addr(ep));
}

void bpt_edit_effective_name(const BptEditPanelState *ep, char *buf, size_t size)
{
    if (ep->wc_auto_name) bpt_edit_auto_name(ep, buf, size);
    else snprintf(buf, size, "%s", ep->wc_name);
}

BptActionMode bpt_edit_detect_action_mode(const char *action)
{
    if (!action) return BPT_ACTION_MODE_STOP;
    const char *p = action;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (!*p) return BPT_ACTION_MODE_STOP;

    /* tvar: log "<text>"; continue [mezery] */
    if (strncmp(p, "log", 3) != 0) return BPT_ACTION_MODE_CUSTOM;
    p += 3;
    if (*p != ' ' && *p != '\t') return BPT_ACTION_MODE_CUSTOM;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '"') return BPT_ACTION_MODE_CUSTOM;
    p++;
    /* po uzavírací uvozovku (\" je součást textu) */
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) p += 2;
        else p++;
    }
    if (*p != '"') return BPT_ACTION_MODE_CUSTOM;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != ';') return BPT_ACTION_MODE_CUSTOM;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (strncmp(p, "continue", 8) != 0) return BPT_ACTION_MODE_CUSTOM;
    p += 8;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ';') p++;
    if (*p) return BPT_ACTION_MODE_CUSTOM;
    return BPT_ACTION_MODE_LOG_ONLY;
}

void bpt_edit_generate_log_action(char *buf, size_t buflen, const char *bp_name)
{
    snprintf(buf, buflen, "log \"BP %s\"; continue", (bp_name && *bp_name) ? bp_name : "?");
}

/**
 * @brief Převede barvu ze složek 0 až 1 na 0xRRGGBB.
 * @param c Tři složky R, G, B.
 * @return Barva 0xRRGGBB.
 */
static uint32_t bel_rgb_to_u32(const float c[3])
{
    return ((uint32_t)(c[0] * 255.0f) << 16) | ((uint32_t)(c[1] * 255.0f) << 8) | (uint32_t)(c[2] * 255.0f);
}

void bpt_edit_build_request(const BptEditPanelState *ep, st_DBGAPI_BP_UPDATE_PARAM *p, st_BPT_EDIT_REQUEST_BUF *buf)
{
    memset(p, 0, sizeof(*p));
    uint64_t mask = 0;
    const bool mem_type = bel_is_mem_type(ep->wc_type);
    const uint16_t addr = (uint16_t)bpt_edit_request_addr(ep);

    /* identifikace */
    p->enabled = ep->wc_enabled;
    mask |= DBGAPI_BP_UM_ENABLED;
    p->auto_name = ep->wc_auto_name;
    mask |= DBGAPI_BP_UM_AUTO_NAME;
    p->name = ep->wc_name;
    /* s automatickým jménem jméno skládá jádro samo, text uživatele se neposílá */
    if (!ep->wc_auto_name) mask |= DBGAPI_BP_UM_NAME;
    p->bg_rgb = bel_rgb_to_u32(ep->wc_bg_color);
    p->fg_rgb = bel_rgb_to_u32(ep->wc_fg_color);
    mask |= DBGAPI_BP_UM_COLORS;
    p->parent = ep->wc_parent_group_id;
    mask |= DBGAPI_BP_UM_PARENT;

    /* typ a adresa */
    p->type = (uint8_t)ep->wc_type;
    mask |= DBGAPI_BP_UM_TYPE;
    p->addr = addr;
    mask |= DBGAPI_BP_UM_ADDR;
    /* konec rozsahu u všech adresových typů: jádro rozsah podporuje i u PC_EXEC (registruje všechny adresy
     * rozsahu, breakpoints_sync_bptmap()); mimo režim Range je konec roven adrese */
    p->addr_end = (mem_type && ep->wc_addr_match_mode == BP_MATCH_RANGE) ? (uint16_t)ep->wc_addr_end : addr;
    mask |= DBGAPI_BP_UM_ADDR_END;

    if (mem_type) {
        p->zone = (uint8_t)ep->wc_zone;
        mask |= DBGAPI_BP_UM_ZONE;
        if (ep->wc_zone == BP_ZONE_MMEXT_BANK) {
            p->bank_id = (uint8_t)(ep->wc_bank_id & 0xFFu);
            mask |= DBGAPI_BP_UM_BANK_ID;
        }
    }

    if (ep->wc_type == BPT_TYPE_IORQ_R || ep->wc_type == BPT_TYPE_IORQ_W) {
        p->port = (uint16_t)ep->wc_port;
        mask |= DBGAPI_BP_UM_PORT;
    }

    if (ep->wc_type == BPT_TYPE_HW_EVENT && ep->wc_event != BP_EVENT_NONE) {
        const char *ename = bp_event_to_string(ep->wc_event);
        if (bp_event_get_kind(ep->wc_event) == BP_EVT_KIND_POINT_PARAM && ep->wc_event_param[0]) {
            snprintf(buf->event_name, sizeof(buf->event_name), "%s:%s", ename, ep->wc_event_param);
            p->event_name = buf->event_name;
        } else {
            p->event_name = ename;
        }
        mask |= DBGAPI_BP_UM_EVENT_NAME;
        /* podmínka spuštění platí jen u signálů; u ostatních událostí ji jádro uloží a nepoužije */
        p->event_trigger = (uint8_t)ep->wc_event_trigger;
        mask |= DBGAPI_BP_UM_EVENT_TRIGGER;
    }

    if (ep->wc_type == BPT_TYPE_SP_THRESHOLD) {
        p->sp_threshold = (uint16_t)ep->wc_sp_threshold;
        mask |= DBGAPI_BP_UM_SP_THRESHOLD;
    }

    /* podmínka: jádro uloží i text, který nerozebere (breakpoint se pak chová jako bez podmínky) */
    p->expr = ep->wc_expr[0] ? ep->wc_expr : NULL;
    mask |= DBGAPI_BP_UM_EXPR;

    /* akce podle režimu; Log only se skládá vždy znovu ze jména, které breakpoint ponese */
    if (ep->wc_action_mode == BPT_ACTION_MODE_STOP) {
        p->action = NULL;
    } else if (ep->wc_action_mode == BPT_ACTION_MODE_LOG_ONLY) {
        char name[sizeof(ep->wc_name) + 16];
        bpt_edit_effective_name(ep, name, sizeof(name));
        bpt_edit_generate_log_action(buf->action, sizeof(buf->action), name);
        p->action = buf->action;
    } else {
        p->action = ep->wc_action[0] ? ep->wc_action : NULL;
    }
    mask |= DBGAPI_BP_UM_ACTION;

    p->hit_count = ep->wc_hit_count;
    mask |= DBGAPI_BP_UM_HIT_COUNT;
    p->skip_count = ep->wc_skip_count;
    mask |= DBGAPI_BP_UM_SKIP_COUNT;
    p->edge_triggered = ep->wc_edge_triggered;
    mask |= DBGAPI_BP_UM_EDGE_TRIGGERED;

    /* režimy porovnání: zapisují se u všech typů, aby přepnutí typu hodnoty nesmazalo */
    p->addr_match_mode = (uint8_t)ep->wc_addr_match_mode;
    mask |= DBGAPI_BP_UM_ADDR_MATCH_MODE;
    p->addr_mask = (uint16_t)ep->wc_addr_mask;
    mask |= DBGAPI_BP_UM_ADDR_MASK;

    p->port_match_mode = (uint8_t)ep->wc_port_match_mode;
    mask |= DBGAPI_BP_UM_PORT_MATCH_MODE;
    p->port_end = (uint16_t)ep->wc_port_end;
    mask |= DBGAPI_BP_UM_PORT_END;
    p->port_mask = (uint16_t)ep->wc_port_mask;
    mask |= DBGAPI_BP_UM_PORT_MASK;
    /* v 8bitovém režimu se hodnota portu nekrátí; vyšší bajt ignoruje až jádro */
    p->port_mode = (uint8_t)ep->wc_port_mode;
    mask |= DBGAPI_BP_UM_PORT_MODE;

    p->bank_match_mode = (uint8_t)ep->wc_bank_match_mode;
    mask |= DBGAPI_BP_UM_BANK_MATCH_MODE;
    p->bank_id_end = (uint8_t)(ep->wc_bank_id_end & 0xFFu);
    mask |= DBGAPI_BP_UM_BANK_ID_END;
    p->bank_id_mask = (uint8_t)(ep->wc_bank_id_mask & 0xFFu);
    mask |= DBGAPI_BP_UM_BANK_ID_MASK;
    p->bp_addr_space = (uint8_t)ep->wc_bp_addr_space;
    mask |= DBGAPI_BP_UM_ADDR_SPACE;

    p->sp_mode = (uint8_t)ep->wc_sp_mode;
    mask |= DBGAPI_BP_UM_SP_MODE;
    p->sp_upper = (uint16_t)ep->wc_sp_upper;
    mask |= DBGAPI_BP_UM_SP_UPPER;

    /* filtry IM 2 */
    p->im2_vector_enabled = ep->wc_im2_vector_enabled;
    p->im2_vector_addr = (uint16_t)ep->wc_im2_vector_addr;
    mask |= DBGAPI_BP_UM_IM2_VECTOR_FILTER;
    p->im2_vector_match_mode = (uint8_t)ep->wc_im2_vector_match_mode;
    mask |= DBGAPI_BP_UM_IM2_VECTOR_MATCH_MODE;
    p->im2_vector_addr_end = (uint16_t)ep->wc_im2_vector_addr_end;
    mask |= DBGAPI_BP_UM_IM2_VECTOR_ADDR_END;
    p->im2_vector_mask = (uint16_t)ep->wc_im2_vector_mask;
    mask |= DBGAPI_BP_UM_IM2_VECTOR_MASK;

    p->im2_isr_enabled = ep->wc_im2_isr_enabled;
    p->im2_isr_addr = (uint16_t)ep->wc_im2_isr_addr;
    mask |= DBGAPI_BP_UM_IM2_ISR_FILTER;
    p->im2_isr_match_mode = (uint8_t)ep->wc_im2_isr_match_mode;
    mask |= DBGAPI_BP_UM_IM2_ISR_MATCH_MODE;
    p->im2_isr_addr_end = (uint16_t)ep->wc_im2_isr_addr_end;
    mask |= DBGAPI_BP_UM_IM2_ISR_ADDR_END;
    p->im2_isr_mask = (uint16_t)ep->wc_im2_isr_mask;
    mask |= DBGAPI_BP_UM_IM2_ISR_MASK;

    /* režimy přerušení, maska RST a zdroje IRQ_SIG */
    p->im0_enabled = ep->wc_im0_enabled;
    mask |= DBGAPI_BP_UM_IM0_ENABLED;
    p->im1_enabled = ep->wc_im1_enabled;
    mask |= DBGAPI_BP_UM_IM1_ENABLED;
    p->im2_enabled = ep->wc_im2_enabled;
    mask |= DBGAPI_BP_UM_IM2_ENABLED;
    p->im0_rst_mask = ep->wc_im0_rst_mask;
    mask |= DBGAPI_BP_UM_IM0_RST_MASK;
    p->irq_sig_source_mask = ep->wc_irq_sig_source_mask;
    mask |= DBGAPI_BP_UM_IRQ_SIG_SOURCE_MASK;

    p->update_mask = mask;
}

bool bpt_edit_close_after_apply(bool applied, bool expr_error, bool action_error)
{
    return applied && !expr_error && !action_error;
}

bool bpt_edit_dirty_after_apply(bool applied, bool expr_error, bool action_error)
{
    return !applied || expr_error || action_error;
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
