/**
 * @file   callstack_window.cpp
 * @brief  Okno Callstack (experimental): rám okna nástroje kolem dbg_callstack_render() (viz callstack_window.h).
 *
 * ----------------------------- License -------------------------------------
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * ---------------------------------------------------------------------------
 */

#include "ui-imgui/uikit/ui_scale.h"
#include "main.h"
#include "mzarch/mzarch_config.h"

#ifdef MZ800EMU_CFG_DEBUGGER_ENABLED

#include "libs/imgui/imgui.h"
#include "i18n.h"

#include "callstack_window.h"
#include "ui-imgui/debugger/sections/dbg_callstack.h"
#include "ui-imgui/debugger/sections/dbg_disassembled.h"
#include "ui-imgui/uikit/ui_window.h"


extern "C" void callstack_window_render(bool *p_open)
{
    if (!p_open || !*p_open) return;

    /* takt obnovy debuggeru i bez hlavního okna Debugger (idempotentní v rámci snímku) */
    dbg_disassembled_frame_init();

    const st_UI_WINDOW_SPEC spec = {_L("Callstack (experimental)###callstack_window"), "callstack_window", CALLSTACK_WIN_W,
                                    CALLSTACK_WIN_H, CALLSTACK_WIN_MIN_W, CALLSTACK_WIN_MIN_H,
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_MenuBar, UI_WINDOW_PLACE_PORTRAIT,
                                    UI_WINDOW_KIND_TOOL};
    if (ui_window_begin(&spec, p_open)) dbg_callstack_render();
    ui_window_end();
}

#endif /* MZ800EMU_CFG_DEBUGGER_ENABLED */
