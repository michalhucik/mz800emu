#!/usr/bin/env python3
"""Test MCP wrapperu: čísla v soustavách na vstupu, hex ve výstupu.

Argumenty MCP jsou čísla v JSON, takže agent dřív převáděl hex adresy do
desítkové soustavy z hlavy; chybný převod (0F633h -> 62515 = 0F433h) se tvářil
jako chyba emulátoru (podnět mz-sw-atlas-cc 2026-11-29). Test ověřuje proti
FALEŠNÉMU emulátoru (Python skript s JSONL protokolem, data požadavku vrací
zpět, na ``get_registers`` pevný obsah):

  A  ``_parse_num()``: platné zápisy (desítkově, hex, dvojkově, osmičkově)
     a odmítnuté zápisy s chybou, která zápis jmenuje,
  B  každý celočíselný parametr každého nástroje má ve schématu i řetězec,
  C  řetězec v parametru (``"0xF633"``, ``"$F633"``) dojde emulátoru jako
     číslo, čísla ve ``values`` u ``emu_bp_create_with_init`` /
     ``emu_bp_update`` také, textová pole zůstanou; neplatný zápis je chyba
     a k emulátoru nic nepošle,
  D  výstup: u přirozeně šestnáctkových klíčů (adresy, registry, porty,
     hodnoty, masky) přibude ``<klíč>_hex`` ve tvaru ``0xF633`` i ve
     vnořených objektech a polích, počty a jiné klíče hex nedostanou,
     existující ``_hex`` pole se nepřepíše, bool se nepřevádí.

mcp_server importuje FastMCP; pod systémovým Pythonem bez něj se test
re-execne pod venv interpretem MCP serveru (proměnná MZ_MCP_VENV_PY nebo
mcp-server/.venv), bez venv vrací 77 (SKIP).

Exit 0 = vše PASS, 1 = aspoň jeden FAIL, 77 = SKIP.
"""
import ast
import asyncio
import json
import os
import re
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

#: Falešný emulátor: hello; get_registers vrátí pevné registry, ostatní
#: příkazy vrátí v datech kopii dat požadavku (pod klíčem "echo" i přímo).
FAKE_EMU = r'''
import json, sys
print(json.dumps({"type": "hello", "commands": []}), flush=True)
REGS = {"AF": 0x1234, "BC": 0, "PC": 0x1000, "SP": 0xFFFF, "IR": 0x3F05,
        "count": 5, "flag": True, "nested": [{"pc": 1, "frames": 2},
                                             {"addr": 2, "addr_hex": "keep"}],
        "port": 0xCE, "value": 7, "regDMD": 8, "name": "x"}
for line in sys.stdin:
    try:
        req = json.loads(line)
    except ValueError:
        continue
    cmd, rid, data = req.get("cmd"), req.get("req_id"), req.get("data", {})
    out = dict(REGS) if cmd == "get_registers" else dict(data, echo_cmd=cmd)
    print(json.dumps({"req_id": rid, "success": True, "data": out}), flush=True)
    if cmd in ("emu_stop", "shutdown"):
        sys.exit(0)
'''

FAILS = []


def check(cond, what):
    """Vyhodnotí jednu kontrolu a vypíše PASS/FAIL."""
    print(f"  {'PASS' if cond else 'FAIL'}: {what}")
    if not cond:
        FAILS.append(what)


class _FakePipeTransport(m._PipeTransport):
    """Pipe transport spouštějící falešný emulátor (Python skript)."""

    script: Path = Path()

    async def connect(self) -> None:
        self.process = subprocess.Popen(
            [sys.executable, str(self.script)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, text=True, bufsize=1)
        self._loop = asyncio.get_event_loop()


async def _cleanup():
    """Ukončí falešný emulátor (vlastní PID) a vynuluje stav bridge."""
    tr = m._transport
    if isinstance(tr, m._PipeTransport) and tr.process is not None \
            and tr.process.poll() is None:
        tr.process.kill()
        tr.process.wait()
    if m._reader_task is not None:
        m._reader_task.cancel()
        try:
            await m._reader_task
        except (asyncio.CancelledError, Exception):
            pass
    m._transport = None
    m._reader_task = None
    m._response_queue = None
    m._event_queue = None
    m._send_lock = None
    m._next_req_id = 1
    m._last_exit = None
    m._restart_notice = None


async def _call(name, args):
    """Zavolá nástroj přes FastMCP; vrátí (dekódovaný JSON nebo None, text chyby)."""
    try:
        res = await m.mcp.call_tool(name, args)
    except Exception as e:  # noqa: BLE001 - ToolError i ValidationError
        return None, str(e)
    content = res[0] if isinstance(res, tuple) else res
    text = content[0].text if content else ""
    try:
        return json.loads(text), ""
    except ValueError:
        return None, text


def part_a():
    print("A: _parse_num")
    good = [("63027", 63027), (" 63027 ", 63027), ("017", 17), ("-5", -5), ("+5", 5),
            ("0xF633", 0xF633), ("0XF633", 0xF633), ("F633h", 0xF633), ("0F633h", 0xF633),
            ("0f633H", 0xF633), ("$F633", 0xF633), ("#F633", 0xF633), ("&HF633", 0xF633),
            ("&hf633", 0xF633), ("0Bh", 11), ("1Bh", 27), ("0b1010", 10), ("1010b", 10),
            ("%1010", 10), ("0o17", 15), ("17q", 15), ("17o", 15), ("-0x10", -16), (63027, 63027)]
    for text, want in good:
        try:
            got = m._parse_num(text)
        except Exception as e:  # noqa: BLE001
            got = f"error {e}"
        check(got == want, f"{text!r} -> {want} (got {got!r})")
    bad = ["F633", "0x", "12b", "1Ab", "0b102", "0o8", "", "  ", "0xF633h", "--1", "1.5", "0x 12", "$"]
    for text in bad:
        try:
            got = m._parse_num(text)
            ok = False
        except ValueError as e:
            ok = repr(text) in str(e) or text.strip() in str(e)
            got = str(e)[:60]
        check(ok, f"{text!r} refused with a message naming it ({got!r})")


def _int_params():
    """Vrátí {nástroj: [jména parametrů]} s celočíselnou anotací ve zdroji wrapperu."""
    src = (MCP_DIR / "mcp_server.py").read_text(encoding="utf-8")
    out = {}
    for n in ast.parse(src).body:
        if not isinstance(n, (ast.AsyncFunctionDef, ast.FunctionDef)):
            continue
        if not any(isinstance(d, ast.Call) and getattr(d.func, "attr", "") == "tool"
                   for d in n.decorator_list):
            continue
        for a in n.args.args + n.args.kwonlyargs:
            ann = ast.unparse(a.annotation) if a.annotation else ""
            if re.search(r"\b(int|NumInt)\b", ann) and "str" not in ann and "dict" not in ann:
                out.setdefault(n.name, []).append(a.arg)
    return out


def _accepts_string(schema):
    """True, když schéma parametru (i v anyOf / items) připouští řetězec."""
    if not isinstance(schema, dict) or not schema:
        return False
    if schema.get("type") == "string":
        return True
    return any(_accepts_string(s) for s in schema.get("anyOf", [])) \
        or _accepts_string(schema.get("items", {}))


def part_b():
    params = _int_params()
    total = sum(len(v) for v in params.values())
    print(f"B: {total} integer parameters of {len(params)} tools accept a string")
    lax = []
    for tool_name, names in params.items():
        props = m.mcp._tool_manager.get_tool(tool_name).parameters.get("properties", {})
        for p in names:
            if not _accepts_string(props.get(p, {})):
                lax.append(f"{tool_name}.{p}")
    check(total >= 190 and not lax, f"schema allows a string (missing: {lax[:6]}, {len(lax)} total)")


async def part_c():
    print("C: string arguments reach the emulator as numbers")
    r, err = await _call("emu_run_until_addr", {"addr": "0xF633", "deadline_frames": "#10"})
    check(r is not None and r.get("addr") == 63027, f"addr '0xF633' -> 63027 ({r or err!r})"[:160])
    r, err = await _call("emu_bp_create_with_init",
                         {"addr": "$F633", "fields": ["addr_end", "name", "type", "port"],
                          "values": {"addr_end": "0F640h", "name": "0x12", "type": "MEM_W",
                                     "port": "%1100"}})
    ok = r is not None and r.get("addr") == 0xF633 and r.get("addr_end") == 0xF640 \
        and r.get("name") == "0x12" and r.get("type") == "MEM_W" and r.get("port") == 12
    check(ok, f"bp_create_with_init values converted, text fields kept ({r or err!r})"[:200])
    r, err = await _call("emu_bp_update", {"id": "0x2", "fields": ["sp_threshold"],
                                           "values": {"sp_threshold": "0xFF00"}})
    check(r is not None and r.get("id") == 2 and r.get("sp_threshold") == 0xFF00,
          f"bp_update id and values converted ({r or err!r})"[:160])
    r, err = await _call("emu_bp_add", {"addr": "F633"})
    check(r is None and "F633" in err, f"'F633' (no prefix) is an error naming it ({err[:120]!r})")
    r, err = await _call("emu_bp_update", {"id": 1, "fields": ["addr_end"],
                                           "values": {"addr_end": "12b"}})
    check((r is None or "error" in r) and "12b" in (err or json.dumps(r)),
          f"bad number in values is an error naming it ({(err or json.dumps(r))[:120]!r})")


async def part_d():
    print("D: hex in the output")
    r, err = await _call("emu_get_registers", {})
    if r is None:
        check(False, f"emu_get_registers returned JSON ({err[:120]!r})")
        return
    check(r.get("PC_hex") == "0x1000" and r.get("SP_hex") == "0xFFFF"
          and r.get("AF_hex") == "0x1234" and r.get("BC_hex") == "0x0000"
          and r.get("IR_hex") == "0x3F05", "registers get 4-digit _hex")
    check(r.get("port_hex") == "0xCE" and r.get("value_hex") == "0x07"
          and r.get("regDMD_hex") == "0x08", "port, value, chip register get 2-digit _hex")
    check("count_hex" not in r and "flag_hex" not in r and "name_hex" not in r,
          "count, bool and text get no _hex")
    nested = r.get("nested", [{}, {}])
    check(nested[0].get("pc_hex") == "0x0001" and "frames_hex" not in nested[0],
          "nested list item: pc_hex, no frames_hex")
    check(nested[1].get("addr_hex") == "keep", "existing addr_hex is kept")
    check(r.get("PC") == 0x1000, "decimal values unchanged")


async def _amain(tmp):
    part_a()
    part_b()
    script = tmp / "fake_emu.py"
    script.write_text(FAKE_EMU, encoding="utf-8")
    _FakePipeTransport.script = script
    m._create_transport = lambda: _FakePipeTransport("fake")
    m.TRANSPORT_KIND = "pipe"
    try:
        await part_c()
        await part_d()
    finally:
        await _cleanup()


def main():
    tmp = Path(tempfile.mkdtemp(prefix="mz_wrapper_numbase_"))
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
