#!/usr/bin/env python3
"""Test MCP wrapperu: nástroje emu_pcg_* pro PCG MZ-1500.

Wrapper meze parametrů nekontroluje (texty chyb jsou jen v emulátoru); test proto ověřuje,
co přesně dojde emulátoru. Proti FALEŠNÉMU emulátoru z ``test_wrapper_numbase.py`` (data
požadavku vrací zpět):

  A  výchozí volání každého nástroje pošle přesně slovník parametrů s výchozími hodnotami,
  B  čísla zapsaná řetězcem v soustavách (``"0x100"``, ``"0x4C"``, ``"2"``) dojdou jako čísla,
  C  rozporné argumenty (``codes`` i ``first``) wrapper nezahodí, chybu hlásí emulátor;
     ``path`` se pošle jen neprázdná,
  D  nástroje jsou ve výpisu a jejich schéma má ``additionalProperties: false``; neznámý
     argument je chyba bez odeslání,
  E  zápis ``emu_pcg_chars_write``: ``code`` položek v soustavách dojde jako číslo, ostatní
     členy beze změny, ``refresh`` výchozí true, podmínka revize; neplatný kód je chyba
     a k emulátoru se nepošle nic; docstring začíná varováním o zápisu,
  F  ovládání okna ``emu_pcg_window_get``, ``emu_pcg_window_set`` a ``emu_pcg_window_action``:
     posílají jen zadané argumenty (výchozí hodnoty určuje emulátor), čísla v soustavách dojdou
     jako čísla, nástroje jsou ve výpisu se schématem ``additionalProperties: false``, neznámý
     argument je chyba bez odeslání, docstring akcí nese varování o zápisu.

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

#: Nástroje PCG pro čtení a výchozí slovník parametrů, který dojde emulátoru.
DEFAULTS = {
    "emu_pcg_chars_read": ("pcg_chars_read", {
        "filter": "all", "want_bytes": True, "want_pixels": True, "want_cells": True}),
    "emu_pcg_screen_map": ("pcg_screen_map", {
        "col": 0, "row": 0, "cols": 40, "rows": 25, "format": "text", "image": False, "layers": "all",
        "palette_mode": "machine", "scale": 2, "transparent": False, "want_data": True}),
    "emu_pcg_sheet_png": ("pcg_sheet_png", {
        "sheet_width": 32, "sections": "000:1x1", "view": "color", "palette_mode": "machine", "scale": 2,
        "grid": False, "transparent": False, "first": 0, "last": 1023, "want_codes": True, "want_data": True}),
    "emu_pcg_suggest_layout": ("pcg_suggest_layout", {
        "first": 0, "last": 1023, "sheet_width": 32, "sections": "000:1x1"}),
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
    print("A: default calls send the full parameter set")
    for tool, (cmd, want) in DEFAULTS.items():
        r, err = await _call(tool, {})
        check(r is not None and r.get("echo_cmd") == cmd and _sent(r) == want,
              f"{tool}() sends {cmd} {want} (got {r or err!r})"[:300])


async def part_b():
    print("B: numbers written as strings reach the emulator as numbers")
    r, err = await _call("emu_pcg_chars_read", {"codes": ["0x4C", 77]})
    check(r is not None and r.get("codes") == [76, 77], f"codes ['0x4C', 77] -> [76, 77] ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_sheet_png", {"first": "0x100", "last": "0x1FF", "scale": "2",
                                               "sheet_width": "%100000"})
    check(r is not None and (r.get("first"), r.get("last"), r.get("scale"), r.get("sheet_width")) == (256, 511, 2, 32),
          f"sheet_png first '0x100', last '0x1FF', scale '2', sheet_width '%100000' ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_screen_map", {"col": "8", "row": "0x2", "cols": "2", "rows": "1"})
    check(r is not None and (r.get("col"), r.get("row"), r.get("cols"), r.get("rows")) == (8, 2, 2, 1),
          f"screen_map rectangle from strings ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_suggest_layout", {"first": "040h", "last": "0x7F"})
    check(r is not None and (r.get("first"), r.get("last")) == (0x40, 0x7F),
          f"suggest_layout first '040h', last '0x7F' ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_chars_read", {"codes": ["4C"]})
    check(r is None and "4C" in err, f"'4C' (no prefix) is an error naming it ({err[:120]!r})")


async def part_c():
    print("C: the wrapper drops nothing; path only when not empty")
    r, err = await _call("emu_pcg_chars_read", {"codes": [1], "first": 0})
    check(r is not None and r.get("codes") == [1] and r.get("first") == 0 and "last" not in r,
          f"codes and first both sent, the emulator reports the error ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_chars_read", {"first": 0x10, "last": 0x1F, "filter": "used",
                                                "want_bytes": False})
    check(r is not None and _sent(r) == {"first": 16, "last": 31, "filter": "used", "want_bytes": False,
                                         "want_pixels": True, "want_cells": True} and "codes" not in r,
          f"range with filter ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_sheet_png", {"path": "C:/tmp/sheet.png", "want_data": False})
    check(r is not None and r.get("path") == "C:/tmp/sheet.png" and r.get("want_data") is False,
          f"sheet_png path sent ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_screen_map", {"image": True, "path": "map.png", "layers": "pcg"})
    check(r is not None and r.get("path") == "map.png" and r.get("image") is True and r.get("layers") == "pcg",
          f"screen_map path and image sent ({r or err!r})"[:200])


async def part_d():
    print("D: tools listed, schema closed for unknown arguments")
    tools = {t.name: t for t in await m.mcp.list_tools()}
    for name in DEFAULTS:
        t = tools.get(name)
        check(t is not None and t.inputSchema.get("additionalProperties") is False,
              f"{name} is listed with additionalProperties false")
    r, err = await _call("emu_pcg_sheet_png", {"colour": "red"})
    check(r is None and "colour" in err, f"unknown argument is an error naming it ({err[:120]!r})")


async def part_e():
    print("E: emu_pcg_chars_write")
    pix = ["0" * 8] * 8
    r, err = await _call("emu_pcg_chars_write", {"chars": [{"code": "0x4C", "pixels": pix},
                                                           {"code": 77, "blue": "00" * 8, "red": "FF" * 8,
                                                            "green": "00" * 8}]})
    check(r is not None and r.get("echo_cmd") == "pcg_chars_write"
          and _sent(r) == {"chars": [{"code": 76, "pixels": pix},
                                     {"code": 77, "blue": "00" * 8, "red": "FF" * 8, "green": "00" * 8}],
                           "refresh": True},
          f"code '0x4C' -> 76, other members kept, refresh true by default ({r or err!r})"[:300])
    r, err = await _call("emu_pcg_chars_write", {"chars": [{"code": 1, "pixels": pix}], "refresh": False,
                                                 "expected_state_rev": "0x10", "on_history_change": "truncate"})
    check(r is not None and r.get("refresh") is False and r.get("expected_state_rev") == 16
          and r.get("on_history_change") == "truncate",
          f"refresh, expected_state_rev and on_history_change sent ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_chars_write", {"chars": [{"code": 1, "pixels": pix}, {"code": "4C", "pixels": pix}]})
    check(r is not None and "echo_cmd" not in r and (r.get("error") or "").startswith("chars[1].code: invalid number")
          and "'4C'" in r.get("error", ""), f"bad code is an error without sending ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_chars_write", {"chars": [{"pixels": pix, "x": 1}]})
    check(r is not None and r.get("chars") == [{"pixels": pix, "x": 1}],
          f"items without code are sent unchanged, the emulator reports the error ({r or err!r})"[:200])
    tools = {t.name: t for t in await m.mcp.list_tools()}
    t = tools.get("emu_pcg_chars_write")
    check(t is not None and t.inputSchema.get("additionalProperties") is False
          and (t.description or "").startswith("WARNING: This is a destructive operation."),
          "emu_pcg_chars_write is listed, closed schema, docstring starts with the warning")


async def part_f():
    print("F: emu_pcg_window_get, emu_pcg_window_set, emu_pcg_window_action")
    r, err = await _call("emu_pcg_window_get", {})
    check(r is not None and r.get("echo_cmd") == "pcg_window_get" and _sent(r) == {},
          f"emu_pcg_window_get() sends pcg_window_get {{}} ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_window_set", {"tab": "screen"})
    check(r is not None and r.get("echo_cmd") == "pcg_window_set" and _sent(r) == {"tab": "screen"},
          f"set with one argument sends only it ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_window_set", {"select_code": "0x41", "open": False, "freeze": False})
    check(r is not None and _sent(r) == {"select_code": 65, "open": False, "freeze": False},
          f"set select_code '0x41' -> 65, false booleans are sent ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_window_action", {"action": "export", "path": "C:/tmp/a.asm"})
    check(r is not None and r.get("echo_cmd") == "pcg_window_action"
          and _sent(r) == {"action": "export", "path": "C:/tmp/a.asm"},
          f"action with action and path sends only these two ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_window_action", {"action": "charset_save", "path": "c.bin", "format": "bin_chars",
                                                   "first": "0x100", "count": "16", "force": True})
    check(r is not None and _sent(r) == {"action": "charset_save", "path": "c.bin", "format": "bin_chars",
                                         "first": 256, "count": 16, "force": True},
          f"action first '0x100' -> 256, count '16' -> 16 ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_window_action", {"action": "break_on_write", "code": "012h"})
    check(r is not None and r.get("code") == 0x12, f"action code '012h' -> 18 ({r or err!r})"[:200])
    r, err = await _call("emu_pcg_window_action", {"path": "x"})
    check(r is None and "action" in err and "required" in err.lower() and "Unknown tool" not in err,
          f"action without 'action' is an error ({err[:120]!r})")
    tools = {t.name: t for t in await m.mcp.list_tools()}
    for name in ("emu_pcg_window_get", "emu_pcg_window_set", "emu_pcg_window_action"):
        t = tools.get(name)
        check(t is not None and t.inputSchema.get("additionalProperties") is False,
              f"{name} is listed with additionalProperties false")
    r, err = await _call("emu_pcg_window_set", {"colour": "red"})
    check(r is None and "colour" in err, f"set: unknown argument is an error naming it ({err[:120]!r})")
    t = tools.get("emu_pcg_window_action")
    check(t is not None and "WARNING: some actions change the machine" in (t.description or ""),
          "emu_pcg_window_action docstring carries the warning")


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
        await part_f()
    finally:
        await _cleanup()


def main():
    tmp = Path(tempfile.mkdtemp(prefix="mz_wrapper_pcg_"))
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
