/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_viewer_window.cpp
 * @brief Lepidlo okna VRAM Viewer: snímek stavu stroje a volby v INI (viz vram_viewer_window.h).
 *
 * Zápis palety, borderu a rovin jde frontou příkazů debuggeru, vyřídí ho vlákno emulace.
 *
 * Roviny se čtou z regionů `REGION_KIND_VRAM_PHYS_PLANE`, registry z gdg_mirror_snapshot(),
 * barvy z tabulky zvoleného schématu displeje. Čtení nemá vedlejší účinky; za běhu emulace není
 * atomické (roviny a registry mohou být z různých okamžiků), v pauze je snímek přesný.
 *
 * @par Vlákna
 * Jen UI vlákno.
 */

#include "ui-imgui/debugger/vram_viewer/vram_viewer_window.h"
#include "mzarch/mzarch_config.h"

#if (MZARCH == 800) && (defined(MZ800EMU_CFG_DEBUGGER_ENABLED) || defined(MZTEST_HEADLESS))

#include <limits.h>
#include <string.h>

#include <glib.h>

#include "emulator/cfgmain.h"
#include "libs/cfgfile/cfgelement.h"
#include "libs/cfgfile/cfgmodule.h"
#include "libs/cfgfile/cfgroot.h"

extern "C" {
#include "emulator/debugger/dbgapi_cmdrq.h"
#include "emulator/debugger/dbgapi_regions.h"
#include "emulator/debugger/vram_view/vram_view_regs.h"
#include "emulator/display.h"
#include "emulator/emulator.h"
#include "emulator/mzarch/mz800/gdg/mz800_gdg.h"
#include "emulator/mzarch/mz800/gdg/mz800_gdg_mirror.h"
#include "emulator/mzarch/mz800/memory/mz800_memory.h"
#include "emulator/replay.h"
#ifdef MZTEST_HEADLESS
#include "emulator/debugger/dbgapi_emu.h"
#else
#include "emulator/debugger/dbgapi_ui.h"
#endif
}
#include "ui-imgui/bootstrap/myimgui.h"
#include "ui-imgui/debugger/eventview/event_viewer_window.h"
#include "ui-imgui/debugger/vram_viewer/vram_viewer_view.h"

/** @brief Časový limit jednoho příkazu zápisu do stroje v ms. */
#define VW_WRITE_TIMEOUT_MS 1000
/** @brief Počáteční `out_count` dávky; obsluha ho vždy přepíše, takže po vyřízení znamená, že ji odmítla brána před obsluhou. */
#define VW_OUT_NOT_RUN INT_MIN

/**
 * @brief Stav lepidla.
 *
 * Invariant: `id_ok[i]` znamená, že `id[i]` je ID regionu roviny i z výčtu s generací `gen`.
 */
typedef struct st_VRAM_VIEWER_WINDOW {
    st_VRAM_VIEW_SNAP snap; /**< snímek předávaný tělu */
    bool looked_up;         /**< výčet regionů už proběhl */
    uint32_t gen;           /**< generace rozložení, pro kterou platí ID */
    bool exvram;            /**< osazení rozšíření VRAM při výčtu (jeho změna generaci sama nezvýší) */
    bool id_ok[4];          /**< region roviny nalezen */
    int id[4];              /**< ID regionů rovin I až IV */
} st_VRAM_VIEWER_WINDOW;

/** @brief Stav lepidla. */
static st_VRAM_VIEWER_WINDOW s_vw;

#ifdef MZTEST_HEADLESS
/** @brief [test] Vynucený výsledek zápisu. */
static en_VRAM_VIEWER_WRITE s_test_write_result = VRAM_VIEWER_WRITE_OK;
#endif

/** @brief Najde regiony rovin v novém výčtu. */
static void vw_lookup(void)
{
    dbgapi_regions_refresh();
    for (int i = 0; i < 4; i++) {
        st_REGION_DESC d;
        s_vw.id_ok[i] = dbgapi_regions_find_kind(REGION_KIND_VRAM_PHYS_PLANE, i, &d);
        if (s_vw.id_ok[i]) s_vw.id[i] = d.id;
    }
    s_vw.looked_up = true;
    s_vw.gen = dbgapi_regions_layout_gen();
    s_vw.exvram = g_mz800_exvram_installed != 0;
}

/**
 * @brief Naplní snímek stavu stroje; při zmrazení nic nedělá.
 * @post `snap.valid` říká, zda se přečetly všechny osazené roviny a tabulka barev.
 */
static void vw_fill_snapshot(void)
{
    if (vram_viewer_view_frozen()) return;
    if (!s_vw.looked_up || dbgapi_regions_layout_gen() != s_vw.gen || s_vw.exvram != (g_mz800_exvram_installed != 0)) vw_lookup();

    st_VRAM_VIEW_SNAP *s = &s_vw.snap;
    bool ok = true;
    s->has_exvram = (uint8_t)(g_mz800_exvram_installed ? 1 : 0);
    for (int i = 0; i < 4; i++) {
        if (i >= 2 && !s->has_exvram) {
            memset(s->plane[i], 0xFF, sizeof(s->plane[i])); /* neosazené roviny čte GDG jako 0FFh */
        } else if (!s_vw.id_ok[i]
                   || dbgapi_regions_read(s_vw.id[i], 0, s->plane[i], sizeof(s->plane[i])) != (int)sizeof(s->plane[i])) {
            ok = false;
        }
    }

    st_GDG_MIRROR_MZ800 m;
    gdg_mirror_snapshot(&m);
    vram_view_snap_set_regs(s, &m);

    /* za běhu by poloha jen blikala; při pauze se nemění */
    s->beam_known = EMULATOR_TEST_PAUSED ? 1 : 0;
    unsigned beam_row = 0;
    const unsigned beam_col = gdg_get_beam_pos(g_gdg.total_elapsed.ticks, &beam_row);
    s->beam_x = (int)beam_col - VIDEO_BEAM_CANVAS_FIRST_COLUMN;
    s->beam_y = (int)beam_row - VIDEO_BEAM_CANVAS_FIRST_ROW;

    const uint32_t *table = display_get_default_color_schema();
    if (table) memcpy(s->color_rgb, table, sizeof(s->color_rgb));
    else ok = false;
    s->valid = ok;
}

extern "C" void vram_viewer_window_read_regs(st_VRAM_VIEWER_REGS *regs)
{
    st_GDG_MIRROR_MZ800 m;
    gdg_mirror_snapshot(&m);
    st_VRAM_VIEW_SNAP s; /* jen registry; roviny zůstanou nenaplněné */
    vram_view_snap_set_regs(&s, &m);
    regs->palette = s.palette;
    regs->border = s.border;
    regs->dmd = s.dmd;
}

/**
 * @brief Odešle příkaz debuggeru a počká na vyřízení.
 *
 * V testech (vlákno emulace neběží) ho vykoná přímo skutečná obsluha na vlákně volajícího.
 */
static en_DBGAPI_SUBMIT_STATUS vw_submit(en_DBGAPI_CMD cmd, void *param)
{
#ifdef MZTEST_HEADLESS
    st_DBGAPI_CMDRQ rq;
    memset(&rq, 0, sizeof(rq));
    rq.cmd = cmd;
    rq.cmd_state = DBGAPI_CMDSTATE_PENDING;
    rq.cmd_origin = DBGAPI_CMD_ORIGIN_USER;
    rq.data_ptr = param;
    dbgapi_emu_dispatch(&rq);
    return rq.success ? DBGAPI_SUBMIT_OK : DBGAPI_SUBMIT_FAILED;
#else
    return dbgapi_ui_submit_cmd_sync_ex(&g_dbgapi_cmdrq_queue, cmd, DBGAPI_CMD_ORIGIN_USER, param, NULL, VW_WRITE_TIMEOUT_MS);
#endif
}

/** @brief Výsledek neúspěšného příkazu: odmítnutí záznamem vstupů, nebo obecné selhání. */
static en_VRAM_VIEWER_WRITE vw_refusal(en_DBGAPI_SUBMIT_STATUS st)
{
    if (st == DBGAPI_SUBMIT_FAILED && g_atomic_int_get(&g_replay_mode) == REPLAY_MODE_RECORDING) {
        char refusal[REPLAY_STATUS_TEXT_MAX];
        replay_take_refusal(refusal, sizeof(refusal));
        if (refusal[0]) return VRAM_VIEWER_WRITE_REPLAY_PAUSE;
    }
    return VRAM_VIEWER_WRITE_FAILED;
}

/** @brief Zapíše bajt na port jako instrukce OUT. */
static en_VRAM_VIEWER_WRITE vw_out(uint16_t port, uint8_t value)
{
    st_DBGAPI_IO_PARAM p;
    memset(&p, 0, sizeof(p));
    p.port = port;
    p.value = value;
    const en_DBGAPI_SUBMIT_STATUS st = vw_submit(DBGAPI_CMD_IO_WRITE, &p);
    return st == DBGAPI_SUBMIT_OK ? VRAM_VIEWER_WRITE_OK : vw_refusal(st);
}

extern "C" en_VRAM_VIEWER_WRITE vram_viewer_window_write_palette(const st_VRAM_SIM_PALETTE *pal, int dmd, int border)
{
#ifdef MZTEST_HEADLESS
    if (s_test_write_result != VRAM_VIEWER_WRITE_OK) return s_test_write_result;
#endif
    /* jádro by zápis v minulosti provedlo a historii za tímto bodem tiše zahodilo */
    if (replay_hist_in_past()) return VRAM_VIEWER_WRITE_HISTORY_PAST;
    static const unsigned order[4] = {0, 3, 1, 2}; /* v DMD 07h mění zápis 0 i položku 1, zápis 3 i položku 2 */
    st_VRAM_VIEWER_REGS live;
    en_VRAM_VIEWER_WRITE res = VRAM_VIEWER_WRITE_OK;
    bool sent = false;
    for (unsigned i = 0; i < 4 && res == VRAM_VIEWER_WRITE_OK; i++) {
        const unsigned e = order[i];
        /* registry se čtou znovu: předchozí zápis mohl změnit i tuto položku */
        vram_viewer_window_read_regs(&live);
        if (!pal || !(vram_view_palette_diff(pal, dmd, &live.palette, live.dmd) & (1u << e))) continue;
        res = vw_out(0x00F0, (uint8_t)((e << 4) | (pal->plt[e] & 0x0Fu))); /* bity 5-4 položka, 3-0 barva */
        sent = true;
    }
    vram_viewer_window_read_regs(&live);
    if (res == VRAM_VIEWER_WRITE_OK && pal && (vram_view_palette_diff(pal, dmd, &live.palette, live.dmd) & VRAM_VIEW_DIFF_PALGRP)) {
        res = vw_out(0x00F0, (uint8_t)(0x40u | (pal->palgrp & 0x03u))); /* bit 6 = PALGRP */
        sent = true;
    }
    if (res == VRAM_VIEWER_WRITE_OK && border >= 0 && (border & 0x0F) != live.border) {
        res = vw_out(0x06CF, (uint8_t)(border & 0x0F));
        sent = true;
    }
    if (sent) (void)vw_submit(DBGAPI_CMD_SCREEN_REFRESH, NULL);
    return res;
}

extern "C" en_VRAM_VIEWER_WRITE vram_viewer_window_write_mode(int dmd)
{
#ifdef MZTEST_HEADLESS
    if (s_test_write_result != VRAM_VIEWER_WRITE_OK) return s_test_write_result;
#endif
    if (replay_hist_in_past()) return VRAM_VIEWER_WRITE_HISTORY_PAST;
    st_VRAM_VIEWER_REGS live;
    vram_viewer_window_read_regs(&live);
    if (live.dmd == (dmd & 0x0F)) return VRAM_VIEWER_WRITE_OK;
    const en_VRAM_VIEWER_WRITE res = vw_out(0x00CE, (uint8_t)(dmd & 0x0F));
    if (res != VRAM_VIEWER_WRITE_OK) return res;
    (void)vw_submit(DBGAPI_CMD_SCREEN_REFRESH, NULL);
    vram_viewer_window_read_regs(&live);
    return live.dmd == (dmd & 0x0F) ? VRAM_VIEWER_WRITE_OK : VRAM_VIEWER_WRITE_FAILED;
}

extern "C" void vram_viewer_window_show_events(void)
{
    if (!g_gui) return;
    g_gui->showEventViewerWindow = true;
#ifndef MZTEST_HEADLESS
    event_viewer_window_request_focus();
#endif
}

extern "C" bool vram_viewer_window_live_exvram(void)
{
    return g_mz800_exvram_installed != 0;
}

extern "C" en_VRAM_VIEWER_WRITE vram_viewer_window_write_planes(int first, int count, const uint8_t *data)
{
#ifdef MZTEST_HEADLESS
    if (s_test_write_result != VRAM_VIEWER_WRITE_OK) return s_test_write_result;
#endif
    /* jádro by zápis v minulosti provedlo a historii za tímto bodem tiše zahodilo */
    if (replay_hist_in_past()) return VRAM_VIEWER_WRITE_HISTORY_PAST;
    if (first < 0 || count < 1 || first + count > 4) return VRAM_VIEWER_WRITE_FAILED;
    /* výčet vždy obnovit: změna sestavy HW zvýší generaci až při novém výčtu a dávka by jinak selhala */
    vw_lookup();
    /* druhý pokus jen když se rozložení regionů mezitím změnilo */
    for (int attempt = 0; attempt < 2; attempt++) {
        st_DBGAPI_REGIONS_WRITE_ITEM items[4];
        memset(items, 0, sizeof(items));
        for (int i = 0; i < count; i++) {
            if (!s_vw.id_ok[first + i]) return VRAM_VIEWER_WRITE_FAILED;
            items[i].region_id = s_vw.id[first + i];
            items[i].data = data + (size_t)i * VRAM_SIM_PLANE_SIZE;
            items[i].len = VRAM_SIM_PLANE_SIZE;
        }
        st_DBGAPI_REGIONS_WRITE_MULTI_PARAM prm;
        memset(&prm, 0, sizeof(prm));
        prm.items = items;
        prm.count = (unsigned)count;
        prm.layout_gen = s_vw.gen;
        prm.refresh_screen = 1;
        prm.out_count = VW_OUT_NOT_RUN;
        prm.out_failed_item = -1;
        const en_DBGAPI_SUBMIT_STATUS st = vw_submit(DBGAPI_CMD_REGIONS_WRITE_MULTI, &prm);
        if (st == DBGAPI_SUBMIT_OK && prm.out_count == count * VRAM_SIM_PLANE_SIZE) return VRAM_VIEWER_WRITE_OK;
        if (prm.out_count != DBGAPI_REGIONS_ERR_STALE) return prm.out_count == VW_OUT_NOT_RUN ? vw_refusal(st) : VRAM_VIEWER_WRITE_FAILED;
        vw_lookup();
    }
    return VRAM_VIEWER_WRITE_FAILED;
}

#ifdef MZTEST_HEADLESS
extern "C" void vram_viewer_window_test_write_result(en_VRAM_VIEWER_WRITE res)
{
    s_test_write_result = res;
}
#endif

extern "C" void vram_viewer_window_render(bool *p_open)
{
    vw_fill_snapshot();
    vram_viewer_view_render(&s_vw.snap, p_open);
    if (!*p_open) vram_viewer_view_release();
}

extern "C" void vram_viewer_window_toggle(void)
{
    if (!g_gui) return;
    g_gui->showVramViewerWindow = !g_gui->showVramViewerWindow;
    if (!g_gui->showVramViewerWindow) vram_viewer_view_release();
}

/** @brief Zaregistruje nezápornou volbu typu `int` do modulu konfigurace. */
static void vw_reg(CFGMOD *cmod, const char *name, int *var, int def, int min, int max)
{
    CFGELM *elm = cfgmodule_register_new_element(cmod, (char *)name, CFGENTYPE_UNSIGNED, def, min, max);
    if (elm) cfgelement_set_handlers(elm, (void *)var, (void *)var);
}

extern "C" void imgui_vram_viewer_window_cfg_init(void)
{
    static bool registered = false;
    if (registered) return;
    registered = true;
    CFGMOD *cmod = cfgroot_register_new_module(g_cfgmain, (char *)"VRAM_VIEWER_UI");
    if (!cmod) return; /* duplicitní modul: okno pojede bez persistence */
    cfgmodule_set_registration_owner(cmod, CFGOWNER_UI); /* sekce UI: háčky volá jen vlákno UI */
    st_VRAM_VIEWER_OPTS *o = vram_viewer_view_opts();
    vw_reg(cmod, "view", &o->view.kind, VRAM_VIEW_SCREEN, 0, VRAM_VIEW_KIND_COUNT - 1);
    vw_reg(cmod, "raw_plane", &o->view.raw_plane, 0, 0, 3);
    vw_reg(cmod, "raw_width", &o->view.raw_width, 40, VRAM_VIEW_RAW_WIDTH_MIN, VRAM_VIEW_RAW_WIDTH_MAX);
    static const char *const plt[4] = {"custom_plt0", "custom_plt1", "custom_plt2", "custom_plt3"};
    for (int i = 0; i < 4; i++) vw_reg(cmod, plt[i], &o->view.custom_plt[i], o->view.custom_plt[i], 0, 15);
    vw_reg(cmod, "custom_palgrp", &o->view.custom_palgrp, 0, 0, 3);
    vw_reg(cmod, "zoom", &o->zoom, VRAM_VIEWER_ZOOM_FIT, VRAM_VIEWER_ZOOM_FIT, VRAM_VIEWER_ZOOM_MAX);
    vw_reg(cmod, "grid", &o->grid, VRAM_VIEWER_GRID_OFF, VRAM_VIEWER_GRID_OFF, VRAM_VIEWER_GRID_PIXELS);
    cfgmodule_parse(cmod);
    cfgmodule_propagate(cmod);
}

#else /* mimo MZ-800 nebo bez debuggeru: prázdná těla */

extern "C" void vram_viewer_window_render(bool *p_open)
{
    (void)p_open;
}

extern "C" void vram_viewer_window_toggle(void)
{
}

extern "C" void imgui_vram_viewer_window_cfg_init(void)
{
}

#endif
