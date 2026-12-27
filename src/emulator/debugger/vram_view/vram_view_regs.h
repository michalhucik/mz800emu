/*
 * Copyright (c) 2026 Michal Hucik
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
/**
 * @file vram_view_regs.h
 * @brief Registry snímku VRAM Vieweru z kopie registrů GDG MZ-800 (okno VRAM Viewer a nástroj MCP).
 */

#ifndef VRAM_VIEW_REGS_H
#define VRAM_VIEW_REGS_H

#include "mzarch/mzarch_config.h"

#if MZARCH == 800

#include "emulator/mzarch/mz800/gdg/mz800_gdg_mirror.h"
#include "vram_view.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Doplní do snímku registry GDG.
 *
 * Naplní režim, paletu, border, HW scroll, WF/RF a začátky řádků textu (v režimu MZ-700 podle čítače
 * stroje, v grafickém režimu ustálené, tedy po 40 bajtech). Roviny, `has_exvram`,
 * `color_rgb` a `valid` nemění, ty patří volajícímu. Čistý převod, smí ho volat kterékoli vlákno.
 *
 * @param[in,out] s Snímek; nesmí být NULL.
 * @param         m Kopie registrů z gdg_mirror_snapshot(); nesmí být NULL.
 */
void vram_view_snap_set_regs(st_VRAM_VIEW_SNAP *s, const st_GDG_MIRROR_MZ800 *m);

#ifdef __cplusplus
}
#endif

#endif /* MZARCH == 800 */

#endif /* VRAM_VIEW_REGS_H */
