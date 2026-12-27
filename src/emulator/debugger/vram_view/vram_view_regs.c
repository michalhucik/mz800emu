/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_view_regs.c
 * @brief Registry snímku VRAM Vieweru z kopie registrů GDG MZ-800 (viz vram_view_regs.h).
 */

#include "vram_view_regs.h"

#if MZARCH == 800

void vram_view_snap_set_regs(st_VRAM_VIEW_SNAP *s, const st_GDG_MIRROR_MZ800 *m)
{
    s->dmd = (uint8_t)(m->regDMD & 0x0F);
    s->palette.plt[0] = (uint8_t)(m->regPAL0 & 0x0F);
    s->palette.plt[1] = (uint8_t)(m->regPAL1 & 0x0F);
    s->palette.plt[2] = (uint8_t)(m->regPAL2 & 0x0F);
    s->palette.plt[3] = (uint8_t)(m->regPAL3 & 0x0F);
    s->palette.palgrp = (uint8_t)(m->regPALGRP & 0x03);
    s->border = (uint8_t)(m->regBOR & 0x0F);
    s->scroll_sof = (uint16_t)m->hs_sof;
    s->scroll_sw = (uint16_t)m->hs_sw;
    s->scroll_ssa = (uint16_t)m->hs_ssa;
    s->scroll_sea = (uint16_t)m->hs_sea;
    s->scroll_enabled = m->hs_enabled;
    s->wf_plane = m->vc_wf_plane;
    s->wf_mode = m->vc_wf_mode;
    s->rf_plane = m->vc_rf_plane;
    s->rf_search = m->vc_rf_search;
    s->wfrf_vbank = m->vc_wfrf_vbank;
    /* V grafice čítač počítá řádky obrazu, ne textu: vyžádaný text pak má ustálené rozložení. */
    const bool text = (m->regDMD & 0x08) != 0;
    for (unsigned r = 0; r < 25u; r++) s->text_row_off[r] = (uint16_t)(((text ? m->text_row_addr[r] : r) * 40u) & 0x3FFu);
}

#endif /* MZARCH == 800 */
