#!/usr/bin/env python3
"""Regresní test MCP wrapperu: neznámý argument nástroje je chyba.

FastMCP (1.x) skládá model argumentů nástroje přes pydantic bez
``extra="forbid"``, takže neznámý argument tiše zahodil. Volání
``emu_run_until_addr(addr=..., max_frames="5000")`` (správně je
``deadline_frames``) proto běželo bez meze a nic nehlásilo (podnět
mz-sw-atlas-cc 2026-11-29). Test ověřuje bez emulátoru:

  A  model argumentů každého nástroje odmítá neznámá pole,
  B  ``call_tool`` s neznámým argumentem skončí chybou, která ho jmenuje,
     a nástroj se nespustí (nepokusí se připojit k emulátoru),
  C  schéma nástroje pro klienta nese ``additionalProperties: false``,
  D  platné argumenty dál projdou validací.

mcp_server importuje FastMCP; pod systémovým Pythonem bez něj se test
re-execne pod venv interpretem MCP serveru (proměnná MZ_MCP_VENV_PY nebo
mcp-server/.venv), bez venv vrací 77 (SKIP).

Exit 0 = vše PASS, 1 = aspoň jeden FAIL, 77 = SKIP.
"""
import asyncio
import os
import subprocess
import sys
from pathlib import Path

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

# Neexistující binárka: kdyby nástroj přes neznámý argument přece jen
# doběhl do připojení, selže hned a nespustí skutečný emulátor.
os.environ["MZ800EMU_TRANSPORT"] = "pipe"
os.environ["MZ800EMU_EXE"] = str(REPO_ROOT / "no-such-dir" / "mz800emu.exe")
sys.path.insert(0, str(MCP_DIR))
import mcp_server as m  # noqa: E402

FAILS = []


def check(cond, what):
    """Vyhodnotí jednu kontrolu a vypíše PASS/FAIL."""
    print(f"  {'PASS' if cond else 'FAIL'}: {what}")
    if not cond:
        FAILS.append(what)


async def _amain():
    tools = m.mcp._tool_manager.list_tools()
    print(f"A: {len(tools)} tools forbid unknown arguments")
    lax = [t.name for t in tools
           if t.fn_metadata.arg_model.model_config.get("extra") != "forbid"]
    check(len(tools) > 100 and not lax, f"every tool model forbids extra fields (lax: {lax[:5]})")

    print("B: call_tool with an unknown argument")
    err = ""
    try:
        res = await m.mcp.call_tool("emu_run_until_addr",
                                    {"addr": 0xF633, "max_frames": "5000"})
        err = f"no exception, result: {res!r}"[:300]
    except Exception as e:  # noqa: BLE001 - ToolError i ValidationError
        err = str(e)
    check("max_frames" in err, f"error names the unknown argument ({err[:160]!r})")
    check("not found" not in err, "tool did not run (no connect attempt)")

    print("C: tool schema for clients")
    t = m.mcp._tool_manager.get_tool("emu_bp_add")
    check(t.parameters.get("additionalProperties") is False,
          "emu_bp_add schema has additionalProperties=false")

    print("D: valid arguments still validate")
    t = m.mcp._tool_manager.get_tool("emu_run_until_addr")
    try:
        t.fn_metadata.arg_model.model_validate({"addr": 0xF633, "deadline_frames": 10})
        ok = True
    except Exception as e:  # noqa: BLE001
        ok = False
        print(f"    {e}")
    check(ok, "emu_run_until_addr(addr, deadline_frames) validates")


def main():
    asyncio.run(_amain())
    if FAILS:
        print(f"FAIL ({len(FAILS)})")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
