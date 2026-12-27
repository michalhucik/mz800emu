#!/usr/bin/env python3
"""Test MCP wrapperu: nástroje znakového generátoru emu_cg_* (čtení, zápis a okno Character Generator).

Wrapper meze parametrů nekontroluje a výchozí hodnoty neposílá (určuje je emulátor); test
proto ověřuje, co přesně dojde emulátoru. Proti FALEŠNÉMU emulátoru z
``test_wrapper_numbase.py`` (data požadavku vrací zpět):

  A  volání bez argumentů pošle prázdný slovník (výchozí hodnoty určuje emulátor),
  B  čísla zapsaná řetězcem v soustavách (``"0x41"``, ``"2"``) dojdou jako čísla; hex kód bez
     předpony je chyba bez odeslání,
  C  zadané argumenty dojdou beze změny (i false), rozporné argumenty wrapper nezahodí,
  D  nástroje jsou ve výpisu a jejich schéma má ``additionalProperties: false``; neznámý
     argument je chyba bez odeslání; docstring odkazuje na ``emulator://docs/cg``,
  E  nástroje zápisu a okna: ``set`` a ``code`` položek ``chars`` z řetězců jako čísla
     (neplatná hodnota = chyba bez odeslání), podmínka revize a souhlas se zkrácením
     historie dojdou, nástroje okna pošlou jen zadané argumenty, ``action`` je povinná,
     docstringy mají varování o zásahu a zmínku o okně emulátoru.

mcp_server importuje FastMCP; pod systémovým Pythonem bez něj se test re-execne pod venv
interpretem MCP serveru (proměnná MZ_MCP_VENV_PY nebo mcp-server/.venv), bez venv vrací
77 (SKIP).

Exit 0 = vše PASS, 1 = aspoň jeden FAIL, 77 = SKIP.
"""

import asyncio
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů

SKIP_EXIT = 77
REPO_ROOT = Path(__file__).resolve().parents[2]
MCP_DIR = REPO_ROOT / "mcp-server"


def _find_venv_python():
    """Najde venv interpret MCP serveru (priorita: env, .venv, žádný)."""
    env = os.environ.get("MZ_MCP_VENV_PY")
    if env and Path(env).is_file():
        return Path(env)
    for c in (MCP_DIR / ".venv" / "Scripts" / "python.exe",
              MCP_DIR / ".venv" / "bin" / "python",
              MCP_DIR / ".venv" / "bin" / "python3"):
        if c.is_file():
            return c
    return None


if __name__ == "__main__":
    emu_test_proc.install(deadline_s=50)

# Spuštění pod venv interpretem (sentinel MZ_MCP_REEXEC zaručí právě jedno
# opakované spuštění), viz test_wrapper_emu_exit.py.
try:
    import mcp  # noqa: F401
except ImportError:
    _venv = _find_venv_python()
    if _venv is not None and not os.environ.get("MZ_MCP_REEXEC"):
        os.environ["MZ_MCP_REEXEC"] = "1"
        sys.exit(subprocess.call(
            [str(_venv), str(Path(__file__).resolve()), *sys.argv[1:]]))
    print("SKIP: FastMCP/mcp not available (.venv missing or without mcp)",
          file=sys.stderr)
    sys.exit(SKIP_EXIT)

sys.path.insert(0, str(MCP_DIR))
os.environ.setdefault("MZ800EMU_TRANSPORT", "pipe")
import mcp_server as m  # noqa: E402
# falešný emulátor a volání nástroje sdílí test čísel v soustavách (mcp je už k dispozici)
from test_wrapper_numbase import FAKE_EMU, _FakePipeTransport, _call, _cleanup  # noqa: E402

#: Nástroj wrapperu -> příkaz emulátoru.
TOOLS = {
    "emu_cg_chars_read": "cg_chars_read",
    "emu_cg_sheet_png": "cg_sheet_png",
    "emu_cg_screen_map": "cg_screen_map",
}

FAILS = []


def check(cond, what):
    """Vyhodnotí jednu kontrolu a vypíše PASS/FAIL."""
    print(f"  {'PASS' if cond else 'FAIL'}: {what}")
    if not cond:
        FAILS.append(what)


def _sent(r):
    """Data požadavku, která falešný emulátor vrátil (bez jména příkazu a polí ``_hex`` wrapperu)."""
    if r is None:
        return None
    return {k: v for k, v in r.items() if k != "echo_cmd" and not k.endswith("_hex")}


async def part_a():
    print("A: calls without arguments send an empty parameter set")
    for tool, cmd in TOOLS.items():
        r, err = await _call(tool, {})
        check(r is not None and r.get("echo_cmd") == cmd and _sent(r) == {},
              f"{tool}() sends {cmd} {{}} (got {r or err!r})"[:300])


async def part_b():
    print("B: numbers written as strings reach the emulator as numbers")
    r, err = await _call("emu_cg_chars_read", {"codes": ["0x41", 66], "set": "2"})
    check(r is not None and r.get("codes") == [65, 66] and r.get("set") == 2,
          f"codes ['0x41', 66] -> [65, 66], set '2' -> 2 ({r or err!r})"[:200])
    r, err = await _call("emu_cg_chars_read", {"source": "region", "region": "logical", "region_offset": "0x3000",
                                               "first": "040h", "last": "0x7F"})
    check(r is not None and (r.get("region_offset"), r.get("first"), r.get("last")) == (0x3000, 0x40, 0x7F),
          f"region_offset '0x3000', first '040h', last '0x7F' ({r or err!r})"[:200])
    r, err = await _call("emu_cg_sheet_png", {"scale": "3", "sheet_width": "0x10", "ink": "%111"})
    check(r is not None and (r.get("scale"), r.get("sheet_width"), r.get("ink")) == (3, 16, 7),
          f"sheet_png scale '3', sheet_width '0x10', ink '%111' ({r or err!r})"[:200])
    r, err = await _call("emu_cg_screen_map", {"col": "8", "row": "0x2", "cols": "2", "rows": "1"})
    check(r is not None and (r.get("col"), r.get("row"), r.get("cols"), r.get("rows")) == (8, 2, 2, 1),
          f"screen_map rectangle from strings ({r or err!r})"[:200])
    r, err = await _call("emu_vram_view_png", {"mode": "0x02", "palette": "custom", "plt": ["0x0", 9, "0Ah", 15], "plane_mask": "%0011"})
    check(r is not None and (r.get("mode"), r.get("plt"), r.get("plane_mask")) == (2, [0, 9, 10, 15], 3),
          f"vram_view_png mode '0x02', plt with strings, plane_mask '%0011' ({r or err!r})"[:200])
    r, err = await _call("emu_cg_chars_read", {"codes": ["4A"]})
    check(r is None and "4A" in err, f"'4A' (hex without prefix) is an error naming it ({err[:120]!r})")


async def part_c():
    print("C: given arguments reach the emulator unchanged")
    r, err = await _call("emu_cg_chars_read", {"codes": [1], "first": 0, "want_dots": False, "filter": "used",
                                               "bytes_bit_order": "bit7_left", "ascii": "jp"})
    check(r is not None and _sent(r) == {"codes": [1], "first": 0, "want_dots": False, "filter": "used",
                                         "bytes_bit_order": "bit7_left", "ascii": "jp"},
          f"chars_read arguments sent as given ({r or err!r})"[:300])
    r, err = await _call("emu_cg_sheet_png", {"path": "C:/tmp/sheet.png", "want_data": False, "grid": False,
                                              "sets_place": "side", "source": "cgrom"})
    check(r is not None and _sent(r) == {"path": "C:/tmp/sheet.png", "want_data": False, "grid": False,
                                         "sets_place": "side", "source": "cgrom"},
          f"sheet_png arguments sent as given ({r or err!r})"[:200])
    r, err = await _call("emu_cg_screen_map", {"image": True, "format": "cells", "scale": 1, "want_data": False})
    check(r is not None and _sent(r) == {"image": True, "format": "cells", "scale": 1, "want_data": False},
          f"screen_map arguments sent as given ({r or err!r})"[:200])


async def part_d():
    print("D: tools listed, schema closed for unknown arguments")
    tools = {t.name: t for t in await m.mcp.list_tools()}
    for name in TOOLS:
        t = tools.get(name)
        check(t is not None and t.inputSchema.get("additionalProperties") is False
              and "emulator://docs/cg" in (t.description or ""),
              f"{name} is listed with additionalProperties false and a link to emulator://docs/cg")
    t = tools.get("emu_vram_view_png")
    check(t is not None and t.inputSchema.get("additionalProperties") is False
          and "emulator://docs/vram" in (t.description or ""),
          "emu_vram_view_png is listed with additionalProperties false and a link to emulator://docs/vram")
    r, err = await _call("emu_cg_sheet_png", {"colour": "red"})
    check(r is None and "colour" in err, f"unknown argument is an error naming it ({err[:120]!r})")


#: Nástroje zápisu a okna -> příkaz emulátoru.
WRITE_TOOLS = {
    "emu_cg_chars_write": "cg_chars_write",
    "emu_cg_window_get": "cg_window_get",
    "emu_cg_window_set": "cg_window_set",
    "emu_cg_window_action": "cg_window_action",
}


async def part_e():
    print("E: write and window tools")
    dots = ["10000000"] * 8
    r, err = await _call("emu_cg_chars_write", {"source": "cgram", "chars": [{"set": "2", "code": "0x41", "dots": dots}],
                                                "expected_state_rev": "0x10", "on_history_change": "truncate"})
    check(r is not None and r.get("echo_cmd") == "cg_chars_write"
          and _sent(r) == {"source": "cgram", "chars": [{"set": 2, "code": 65, "dots": dots}], "refresh": True,
                           "expected_state_rev": 16, "on_history_change": "truncate"},
          f"chars_write: set '2' and code '0x41' as numbers, revision sent ({r or err!r})"[:300])
    r, err = await _call("emu_cg_chars_write", {"source": "cgram", "chars": [{"code": 1, "bytes": "00" * 8}],
                                                "bytes_bit_order": "bit7_left", "refresh": False})
    check(r is not None and _sent(r) == {"source": "cgram", "refresh": False, "bytes_bit_order": "bit7_left",
                                         "chars": [{"code": 1, "bytes": "00" * 8}]},
          f"chars_write: other members unchanged, refresh false ({r or err!r})"[:300])
    r, err = await _call("emu_cg_chars_write", {"source": "cgram", "chars": [{"code": 1, "dots": dots},
                                                                             {"code": "4A", "dots": dots}]})
    check(r is not None and "echo_cmd" not in r and (r.get("error") or "").startswith("chars[1].code: invalid number")
          and "4A" in r["error"], f"invalid code is an error without sending ({r or err!r})"[:200])
    r, err = await _call("emu_cg_chars_write", {"source": "cgram", "chars": [{"set": "x", "code": 1, "dots": dots}]})
    check(r is not None and "echo_cmd" not in r and (r.get("error") or "").startswith("chars[0].set: invalid number"),
          f"invalid set is an error without sending ({r or err!r})"[:200])
    r, err = await _call("emu_cg_window_get", {})
    check(r is not None and r.get("echo_cmd") == "cg_window_get" and _sent(r) == {}, f"window_get sends {{}} ({r or err!r})")
    r, err = await _call("emu_cg_window_set", {})
    check(r is not None and r.get("echo_cmd") == "cg_window_set" and _sent(r) == {},
          f"window_set without arguments sends {{}} (the emulator reports the error) ({r or err!r})")
    r, err = await _call("emu_cg_window_set", {"open": True, "select_set": "2", "select_code": "0x41", "ink": "%111",
                                               "grid": False, "sheet_width": "0x10", "region_offset": "3000h"})
    check(r is not None and _sent(r) == {"open": True, "select_set": 2, "select_code": 65, "ink": 7, "grid": False,
                                         "sheet_width": 16, "region_offset": 0x3000},
          f"window_set: given arguments only, numbers from strings ({r or err!r})"[:300])
    r, err = await _call("emu_cg_window_action", {"action": "export", "path": "C:/tmp/a.png", "scale": "2", "force": False,
                                                  "sel_col": "0x1", "sel_row": 0})
    check(r is not None and r.get("echo_cmd") == "cg_window_action"
          and _sent(r) == {"action": "export", "path": "C:/tmp/a.png", "scale": 2, "force": False, "sel_col": 1, "sel_row": 0},
          f"window_action: given arguments only ({r or err!r})"[:300])
    r, err = await _call("emu_cg_window_action", {"action": "save_characters", "path": "C:/tmp/c.bin", "from_set": "2",
                                                  "from_code": "0x10", "count": "3", "file_bit_order": "bit7_left",
                                                  "format": "binary", "force": True})
    check(r is not None and _sent(r) == {"action": "save_characters", "path": "C:/tmp/c.bin", "from_set": 2, "from_code": 16,
                                         "count": 3, "file_bit_order": "bit7_left", "format": "binary", "force": True},
          f"window_action save_characters: options sent, numbers from strings ({r or err!r})"[:300])
    r, err = await _call("emu_cg_window_action", {"action": "load_characters", "path": "C:/tmp/c.mzf", "read_as": "mzf_body",
                                                  "address": "1200h", "take": "file_order", "count": 2, "to_set": 1,
                                                  "to_code": "0x20"})
    check(r is not None and _sent(r) == {"action": "load_characters", "path": "C:/tmp/c.mzf", "read_as": "mzf_body",
                                         "address": 0x1200, "take": "file_order", "count": 2, "to_set": 1, "to_code": 32},
          f"window_action load_characters: options sent, numbers from strings ({r or err!r})"[:300])
    r, err = await _call("emu_cg_window_action", {"action": "load_characters", "path": "C:/tmp/c.bin", "offset": "0x80"})
    check(r is not None and _sent(r) == {"action": "load_characters", "path": "C:/tmp/c.bin", "offset": 128},
          f"window_action load_characters: offset ({r or err!r})"[:300])
    r, err = await _call("emu_cg_window_action", {})
    check(r is None and "action" in err and "required" in err.lower() and "Unknown tool" not in err,
          f"window_action without 'action' is an error ({err[:160]!r})")
    r, err = await _call("emu_cg_window_set", {"colour": "red"})
    check(r is None and "colour" in err, f"window_set: unknown argument is an error naming it ({err[:120]!r})")
    tools = {t.name: t for t in await m.mcp.list_tools()}
    for name in WRITE_TOOLS:
        t = tools.get(name)
        desc = t.description or "" if t else ""
        check(t is not None and t.inputSchema.get("additionalProperties") is False and "emulator://docs/cg" in desc,
              f"{name} is listed with additionalProperties false and a link to emulator://docs/cg")
        if name in ("emu_cg_chars_write", "emu_cg_window_action"):
            check(desc.startswith("WARNING: This is a destructive operation."), f"{name} starts with the destructive warning")
        if name.startswith("emu_cg_window_"):
            check("needs the emulator window" in desc, f"{name} says it needs the emulator window")


async def _amain(tmp):
    script = tmp / "fake_emu.py"
    script.write_text(FAKE_EMU, encoding="utf-8")
    _FakePipeTransport.script = script
    m._create_transport = lambda: _FakePipeTransport("fake")
    m.TRANSPORT_KIND = "pipe"
    try:
        await part_a()
        await part_b()
        await part_c()
        await part_d()
        await part_e()
    finally:
        await _cleanup()


def main():
    tmp = Path(tempfile.mkdtemp(prefix="mz_wrapper_cg_"))
    try:
        asyncio.run(_amain(tmp))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if FAILS:
        print(f"FAIL ({len(FAILS)})")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
