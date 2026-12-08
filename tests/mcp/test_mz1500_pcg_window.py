#!/usr/bin/env python3
"""E2E test ovládání okna PCG Editor přes MCP (příkazy pcg_window_*, MCP pipe).

Okno PCG Editor potřebuje emulátor s oknem. Test běží v MCP pipe (bez okna), proto má dvě části:

  T1   bez okna: pcg_window_get, pcg_window_set a pcg_window_action vrátí chybu "needs the
       emulator window" rychle (do 5 s); mz800emu (je-li sestavený) vrátí "not available"
  T2   až T12 s testovací výjimkou MZ800EMU_TEST_PCG_WINDOW_NO_GUI=1: tělo okna běží bez
       kreslení (jen stav), takže celý řetězec dispatch -> vlákno UI -> lepidlo okna -> tělo
       jde ověřit bez okna:
  T2   výchozí stav okna (zavřené, arch šířky 32, jeden úsek, režim Live)
  T3   set rozvržení a výběru; neplatná volba = chyba a stav beze změny
  T4   flip_h, undo a redo nad znakem stroje (bajty přes pcg_chars_read, zrcadlení spočítané
       v testu); akce otevře zavřené okno; zápis z MCP nezmění "poslední akci uživatele"
  T5   grab_from_screen, sprite_rename, sprite_duplicate, sprite_delete
  T6   export spritu do ASM (návěští, mapa, řádky DB); existující soubor bez force = chyba
  T7   export archu do PNG proti pcg_sheet_png se stejným rozvržením (RGBA bod po bodu)
  T8   charset_save (roviny = region_read), charset_load znaků na jiné kódy
  T9   project_save, project_open, úprava v režimu Project (stroj beze změny), back_to_live
       bez force = chyba, write_to_machine, back_to_live s force
  T10  break_on_write: breakpoint v bp_list, druhé volání nový nevytvoří
  T11  historie: v minulosti historie úprava v Live = chyba a stroj beze změny
  T12  za běhu emulace: get a flip_h projdou

Data obrazovky a znaků jsou z testu skládání barvy bodu (PCG_DEFS, _cells()); očekávané
hodnoty se počítají v testu. Proces běží izolovaně (dočasný --cfg-dir a --work-dir,
--no-save-ini, dočasné soubory jen v dočasném adresáři); zabíjí se jen vlastní PID.
Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz1500emu).
"""

import base64
import os
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402
from test_mz1500_pcg_colors import (PCG_DEFS, PAL_ROT, _cells, _load_screen, _park_cpu,  # noqa: E402
                                    _region_read, _regions, _set_ports)
from test_mz1500_pcg_tools import _call_raw, _expect_error, _planes_of, _png_decode  # noqa: E402

#: Proměnná prostředí testovací výjimky (tělo okna bez okna emulátoru).
_NO_GUI_ENV = "MZ800EMU_TEST_PCG_WINDOW_NO_GUI"
#: Chyba bez okna emulátoru.
_NO_GUI_TEXT = "the PCG Editor window needs the emulator window; it is not available with --headless or --mcp-pipe"
#: Chyba mimo MZ-1500.
_UNAVAILABLE_TEXT = "PCG tools are not available on this platform (MZ-1500 only)"
#: Znak z PCG_DEFS s levou polovinou plnou (zrcadlení ho změní).
_CODE = 0x19


def _hex_planes(code):
    """Roviny znaku podle PCG_DEFS jako hex velkými písmeny (modrá, červená, zelená)."""
    return [p.hex().upper() for p in _planes_of(code)]


def _flip_h(planes_hex):
    """Vodorovně zrcadlené roviny (hex): bit 7 <-> bit 0 v každém bajtu."""
    out = []
    for h in planes_hex:
        out.append(bytes(int(f"{b:08b}"[::-1], 2) for b in bytes.fromhex(h)).hex().upper())
    return out


def _machine_char(emu, code):
    """Roviny znaku ve stroji (pcg_chars_read) jako hex (modrá, červená, zelená)."""
    c = emu.call("pcg_chars_read", {"codes": [code]})["chars"][0]
    return [c["blue"], c["red"], c["green"]]


def _plane_bytes(emu, rid):
    """Celá rovina PCG (2000h bajtů) z regionu, po 4 KB."""
    return _region_read(emu, rid, 0, 4096) + _region_read(emu, rid, 4096, 4096)


def _err(r):
    return r.get("error") or ""


def run_no_gui(exe):
    """T1: bez testovací výjimky všechny tři příkazy vrátí chybu bez okna, rychle."""
    print(f"\n=== {exe.name} without the emulator window ===")
    tmp = Path(tempfile.mkdtemp(prefix="mz1500_pcg_window_nogui_"))
    emu = None
    ok = False
    try:
        os.environ.pop(_NO_GUI_ENV, None)
        emu = PipeEmu(exe, tmp)
        for cmd, data in (("pcg_window_get", {}), ("pcg_window_set", {"tab": "screen"}),
                          ("pcg_window_action", {"action": "undo"})):
            t0 = time.monotonic()
            r = _call_raw(emu, cmd, data)
            dt = time.monotonic() - t0
            check(not r.get("success") and _NO_GUI_TEXT in _err(r), f"T1 {cmd} fails without the window ({_err(r)})")
            check(dt < 5.0, f"T1 {cmd} answers within 5 s ({dt * 1000:.0f} ms)")
        ok = True
        return True
    except TestFailure as e:
        print(f"  FAIL: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        emu_test_proc.tmpdir_finish(tmp, ok)


def run_other_arch(exe):
    """T1: mimo MZ-1500 okno PCG Editor není."""
    print(f"\n=== {exe.name} (not MZ-1500) ===")
    tmp = Path(tempfile.mkdtemp(prefix="mz800_pcg_window_"))
    emu = None
    ok = False
    try:
        emu = PipeEmu(exe, tmp)
        r = _call_raw(emu, "pcg_window_get", {})
        check(not r.get("success") and _UNAVAILABLE_TEXT in _err(r), f"T1 pcg_window_get is not available ({_err(r)})")
        ok = True
        return True
    except TestFailure as e:
        print(f"  FAIL: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        emu_test_proc.tmpdir_finish(tmp, ok)


def run_window(exe):
    """T2 až T12 s testovací výjimkou (tělo okna bez okna emulátoru)."""
    print(f"\n=== {exe.name} with {_NO_GUI_ENV}=1 ===")
    tmp = Path(tempfile.mkdtemp(prefix="mz1500_pcg_window_"))
    emu = None
    ok = False
    try:
        os.environ[_NO_GUI_ENV] = "1"
        try:
            emu = PipeEmu(exe, tmp)
        finally:
            os.environ.pop(_NO_GUI_ENV, None)
        emu.call("reset")
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        reg = _regions(emu)
        cells = _cells()
        grid = {(c, r): pcg for c, r, _ch, _fg, _bg, pcg in cells}
        _park_cpu(emu)
        _load_screen(emu, reg, cells)
        _set_ports(emu, 0x03, PAL_ROT)
        emu.call("run", {"frames": 3})
        emu.call("pause")
        orig = _hex_planes(_CODE)
        check(_machine_char(emu, _CODE) == orig, "setup: character 19h is in the machine")

        # T2 výchozí stav
        st = emu.call("pcg_window_get")
        check(st["open"] is False and st["sheet_width"] == 32 and st["sections"] == "000:1x1"
              and st["mode"] == "live" and st["tab"] == "characters" and st["dialog"] == ""
              and st["undo"] == 0 and st["sprites"] == [],
              f"T2 default state ({ {k: st.get(k) for k in ('open', 'sheet_width', 'sections', 'mode', 'tab', 'undo')} })")

        # T3 rozvržení a výběr; neplatná volba nic nezmění
        st = emu.call("pcg_window_set", {"sheet_width": 16, "sections": "000:1x1;040:2x2r", "select_code": 0x41})
        check(st["sheet_width"] == 16 and st["sections"] == "000:1x1;040:2x2r" and st["open"] is False
              and st["selection"]["first_code"] == 0x41 and st["selection"]["first_code_hex"] == "0x041"
              and st["selection"]["count"] == 1 and st["selection"]["codes"] == [0x41],
              f"T3 layout and selection ({st['sheet_width']}, {st['sections']}, {st['selection']})")
        before = emu.call("pcg_window_get")
        _expect_error(emu, "pcg_window_set", {"view": "Color", "tab": "screen"}, "'view' must be")
        check(emu.call("pcg_window_get") == before, "T3 a refused set changes nothing")
        _expect_error(emu, "pcg_window_set", {"tab": "screen", "sel_col": 0, "sel_row": 600, "sel_cols": 1, "sel_rows": 1},
                      "'sel_row' must be")
        check(emu.call("pcg_window_get") == before, "T3 a refused selection changes nothing")

        # T4 flip_h, undo, redo; akce otevře okno; původ MCP nezapíše poslední akci uživatele
        lua_before = emu.call("get_state").get("last_user_action")
        d = emu.call("pcg_window_action", {"action": "flip_h", "select_code": _CODE})
        flipped = _flip_h(orig)
        check(d["action"] == "flip_h" and d["opened"] is True and d["changed"] == 1 and d["machine_written"] is True,
              f"T4 flip_h result ({ {k: d.get(k) for k in ('action', 'opened', 'changed', 'machine_written')} })")
        check(d["state"]["open"] is True and d["state"]["undo"] == 1, "T4 the window is open, one undo step")
        check(_machine_char(emu, _CODE) == flipped, f"T4 the machine has the mirrored character ({flipped})")
        check(emu.call("get_state").get("last_user_action") == lua_before,
              "T4 the write from MCP does not change last_user_action")
        d = emu.call("pcg_window_action", {"action": "undo"})
        check(d["machine_written"] is True and d["opened"] is False and d["state"]["undo"] == 0
              and d["state"]["redo"] == 1, "T4 undo")
        check(_machine_char(emu, _CODE) == orig, "T4 undo restores the character")
        emu.call("pcg_window_action", {"action": "redo"})
        check(_machine_char(emu, _CODE) == flipped, "T4 redo mirrors it again")
        emu.call("pcg_window_action", {"action": "undo"})
        check(_machine_char(emu, _CODE) == orig, "T4 undo again")
        _expect_error(emu, "pcg_window_action", {"action": "rotate", "sel_col": 0, "sel_row": 2, "sel_cols": 2, "sel_rows": 1},
                      "rotation needs a square selection")

        # T5 sprity
        rect = {"scr_col": 4, "scr_row": 2, "scr_cols": 6, "scr_rows": 1}
        d = emu.call("pcg_window_action", dict(rect, action="grab_from_screen"))
        sp = d["sprite"]
        check(sp["w"] == 6 and sp["h"] == 1 and sp["name"].startswith("sprite_") and d["state"]["tab"] == "sprites"
              and len(d["state"]["sprites"]) == 1, f"T5 grab_from_screen ({sp}, tab {d['state']['tab']})")
        d = emu.call("pcg_window_action", {"action": "sprite_rename", "sprite": sp["name"], "name": "hero"})
        check(d["sprite"]["name"] == "hero" and d["state"]["active_sprite"] == "hero", f"T5 sprite_rename ({d['sprite']})")
        d = emu.call("pcg_window_action", {"action": "sprite_duplicate", "sprite": "hero"})
        copy = d["sprite"]["name"]
        check(copy != "hero" and (d["sprite"]["w"], d["sprite"]["h"]) == (6, 1) and len(d["state"]["sprites"]) == 2,
              f"T5 sprite_duplicate ({d['sprite']})")
        d = emu.call("pcg_window_action", {"action": "sprite_delete", "sprite": copy})
        check(d["deleted"] == copy and [s["name"] for s in d["state"]["sprites"]] == ["hero"], "T5 sprite_delete")
        _expect_error(emu, "pcg_window_action", {"action": "sprite_delete", "sprite": "nobody"}, "no sprite named 'nobody'")

        # T6 export spritu do ASM
        asm = tmp / "hero.asm"
        d = emu.call("pcg_window_action", {"action": "export", "what": "sprite", "sprite": "hero", "format": "asm_char",
                                           "path": str(asm)})
        text = asm.read_text(encoding="utf-8")
        codes = sorted({grid.get((c, 2)) for c in range(4, 10)} - {None})
        db = [ln for ln in text.splitlines() if ln.lstrip().startswith("DB")]
        check(d["path"] == str(asm) and d["bytes"] == asm.stat().st_size and d["format"] == "asm_char",
              f"T6 export result ({d.get('path')}, {d.get('bytes')}, {d.get('format')})")
        check("hero_map:" in text and len(db) == 3 * len(codes),
              f"T6 ASM has the map and 3 DB lines per character ({len(db)} lines, {len(codes)} characters)")
        _expect_error(emu, "pcg_window_action", {"action": "export", "what": "sprite", "format": "asm_char", "path": str(asm)},
                      f"the file '{asm}' exists; pass force: true to overwrite it")
        emu.call("pcg_window_action", {"action": "export", "what": "sprite", "format": "hex24", "path": str(asm),
                                       "force": True})
        check(len(asm.read_text(encoding="utf-8").splitlines()) == len(codes), "T6 force overwrites the file")

        # T7 arch PNG proti pcg_sheet_png se stejným rozvržením
        png = tmp / "sheet.png"
        d = emu.call("pcg_window_action", {"action": "export", "what": "sheet", "path": str(png), "scale": 1})
        w1, h1, rgba1 = _png_decode(png.read_bytes())
        s = emu.call("pcg_sheet_png", {"sheet_width": 16, "sections": "000:1x1;040:2x2r", "scale": 1, "want_codes": False})
        w2, h2, rgba2 = _png_decode(base64.b64decode(s["data_b64"]))
        check((d["width"], d["height"]) == (w1, h1) == (w2, h2), f"T7 sizes {w1} x {h1} and {w2} x {h2}")
        diff = sum(1 for i in range(0, len(rgba1), 4) if rgba1[i:i + 4] != rgba2[i:i + 4])
        check(diff == 0, f"T7 the window sheet PNG equals pcg_sheet_png ({diff} dots differ)")

        # T8 sada znaků: uložení rovin a načtení znaků na jiné kódy
        binp = tmp / "chars.bin"
        d = emu.call("pcg_window_action", {"action": "charset_save", "path": str(binp)})
        data = binp.read_bytes()
        planes = b"".join(_plane_bytes(emu, reg[("pcg_1500", j)]) for j in range(3))
        check(d["bytes"] == 24576 and data == planes, f"T8 charset_save bin_planes = three planes ({len(data)} bytes)")
        binc = tmp / "two.bin"
        d = emu.call("pcg_window_action", {"action": "charset_save", "path": str(binc), "format": "bin_chars",
                                           "first": 0x10, "count": 2})
        check(d["bytes"] == 48, f"T8 two characters by character = 48 bytes ({d['bytes']})")
        d = emu.call("pcg_window_action", {"action": "charset_load", "path": str(binc), "format": "bin_chars",
                                           "first": 0x100})
        check(d["chars"] == 2 and d["machine_written"] is True, f"T8 charset_load ({d.get('chars')}, {d.get('machine_written')})")
        check(_machine_char(emu, 0x100) == _hex_planes(0x10) and _machine_char(emu, 0x101) == _hex_planes(0x11),
              "T8 characters 10h and 11h are at 100h and 101h")

        # T9 projekt
        prj = tmp / "p.mzpcg"
        d = emu.call("pcg_window_action", {"action": "project_save", "path": str(prj)})
        check(prj.is_file() and d["bytes"] == prj.stat().st_size and d["state"]["doc_dirty"] is False
              and d["state"]["project_path"] == str(prj), f"T9 project_save ({d['state']['project_path']})")
        d = emu.call("pcg_window_action", {"action": "project_open", "path": str(prj), "force": True})
        check(d["state"]["mode"] == "project" and d["sprites"] == 1 and d["state"]["project_path"] == str(prj)
              and d["state"]["project_name"] == prj.name, f"T9 project_open ({d['state']['mode']}, {d.get('sprites')})")
        d = emu.call("pcg_window_action", {"action": "flip_h", "select_code": _CODE})
        check(d["changed"] == 1 and d["machine_written"] is False and d["state"]["planes_dirty"] is True,
              "T9 flip_h in Project mode changes the project")
        check(_machine_char(emu, _CODE) == orig, "T9 the machine is unchanged")
        _expect_error(emu, "pcg_window_action", {"action": "back_to_live"},
                      "the project characters have unsaved changes; pass force: true to discard them")
        d = emu.call("pcg_window_action", {"action": "write_to_machine", "palette": False})
        check(d["machine_written"] is True and d["written"] >= 1 and d["palette_written"] is False,
              f"T9 write_to_machine ({d.get('written')})")
        check(_machine_char(emu, _CODE) == flipped, "T9 the machine has the project character")
        d = emu.call("pcg_window_action", {"action": "back_to_live", "force": True})
        check(d["state"]["mode"] == "live", "T9 back_to_live with force")
        _expect_error(emu, "pcg_window_action", {"action": "write_to_machine"},
                      "write_to_machine needs Project mode (open a project first)")

        # T10 breakpoint na zápis znaku
        d = emu.call("pcg_window_action", {"action": "break_on_write", "code": 0x12})
        bp = d["bp_id"]
        check(d["bp_created"] is True and bp >= 0, f"T10 break_on_write creates a breakpoint ({bp})")
        ids = [b.get("id") for b in emu.call("bp_list").get("breakpoints") or []]
        check(bp in ids, f"T10 the breakpoint is in bp_list ({ids})")
        d = emu.call("pcg_window_action", {"action": "break_on_write", "code": 0x12})
        check(d["bp_created"] is False and d["bp_id"] == bp, "T10 the same breakpoint is not created twice")
        emu.call("bp_remove", {"id": bp})

        # T11 v minulosti historie úprava v Live odmítnuta
        now = _machine_char(emu, _CODE)
        emu.call("history_config", {"enabled": True})
        emu.call("run", {"frames": 5}, timeout=60)
        emu.call("pause")
        emu.call("step_back", {"count": 20, "timeout_ms": 20000}, timeout=40)
        h = emu.call("history_info")["history"]
        check(h.get("past") is True, f"T11 the machine is in the past of the history ({h.get('past')})")
        _expect_error(emu, "pcg_window_action", {"action": "flip_h", "select_code": _CODE},
                      "the machine is in the past of the step-back history: this action writes to the machine")
        check(_machine_char(emu, _CODE) == now, "T11 the refused action wrote nothing")
        emu.call("history_config", {"truncate_here": True})
        emu.call("history_config", {"enabled": False})

        # T12 za běhu
        emu.call("run", {})
        st = emu.call("pcg_window_get")
        check(st["open"] is True and st["mode"] == "live", "T12 get while running")
        d = emu.call("pcg_window_action", {"action": "flip_h", "select_code": _CODE})
        check(d["machine_written"] is True, "T12 flip_h while running writes to the machine")
        emu.call("pcg_window_action", {"action": "undo"})
        emu.call("pause")
        check(_machine_char(emu, _CODE) == now, "T12 undo while running restores the character")
        ok = True
        return True
    except TestFailure as e:
        print(f"  FAIL: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        emu_test_proc.tmpdir_finish(tmp, ok)


def _hooks_missing():
    """True = binárka je sestavená bez testovacích háčků (MZ_TEST_HOOKS=OFF, ctest předá 0)."""
    return os.environ.get("MZ800EMU_TEST_HOOKS_BUILT", "1") == "0"


def main():
    emu_test_proc.install(deadline_s=170)
    exe = _find_exe("mz1500emu")
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    ok = run_no_gui(exe)
    other = _find_exe("mz800emu")
    if other is not None:
        ok = run_other_arch(other) and ok
    if _hooks_missing():
        if not ok:
            print("\nRESULT: FAIL")
            return 1
        print("\nSKIP: built without test hooks (MZ_TEST_HOOKS=OFF), run_window needs the no-window exception")
        return 77
    ok = run_window(exe) and ok
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
