#!/usr/bin/env python3
"""E2E test: ``input_send_joystick`` dojde k programu i bez joysticku v nastavení (MCP pipe).

Výchozí instalace má ``[JOY] joy1_type = joy2_type = NONE``. Dřív port typu NONE vracel
vždy 0FFh a stav z MCP se zahodil, přestože nástroj hlásil ``sent: true`` (podnět
mz-sw-atlas-cc 2026-12-01_193256). Test nahraje smyčku, která se strobe čte port
(``IN A,(0F0h)`` nebo ``IN A,(0F1h)``) a cokoli jiného než 0FFh zapíše na 2100h:

  2000  DI
  2001  LD A,0E0h / OUT (0D0h),A    ; PA4 = PA5 = 0, strobe JOY0 i JOY1
  2005  IN A,(port)
  2007  CP 0FFh / JR Z,200Eh
  200B  LD (2100h),A
  200E  LD A,0F0h / OUT (0D0h),A
  2012  JR 2001h

Kontroly pro oba porty: bez vstupu zůstane 2100h = 0FFh; po ``input_send_joystick``
s FIRE1 (10h) je na 2100h 0EFh (bit 4 = 0; bity 6 a 7 z operandu F0h/F1h = 1 1);
``get_input_joystick_state`` během klidu hlásí 0FFh a ``connected`` false; po uvolnění
program zase čte 0FFh.

Jen MZ-800. Binárka se hledá v kořeni repa nebo v adresáři z proměnné ``MZ_EMU_DIR``.
Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (žádná binárka).
"""

import base64
import gettext
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import test_gdg_cksw as h  # noqa: E402 - PipeEmu

_ = gettext.gettext

#: Adresa, kam smyčka zapisuje přečtený bajt různý od 0FFh.
_OUT = 0x2100


def _make_mzf(path, port):
    """Vytvoří MZF se smyčkou čtení portu ``port`` (load i exec 2000h, 2100h = 0FFh)."""
    code = bytes([0xF3, 0x3E, 0xE0, 0xD3, 0xD0, 0xDB, port, 0xFE, 0xFF, 0x28, 0x03,
                  0x32, _OUT & 0xFF, _OUT >> 8, 0x3E, 0xF0, 0xD3, 0xD0, 0x18, 0xED])
    body = code + bytes(_OUT - 0x2000 - len(code)) + bytes([0xFF])
    hdr = bytearray(128)
    hdr[0] = 0x01
    name = b"JOY MCP TEST\r"
    hdr[1:1 + len(name)] = name
    hdr[0x12:0x14] = len(body).to_bytes(2, "little")
    hdr[0x14:0x16] = (0x2000).to_bytes(2, "little")
    hdr[0x16:0x18] = (0x2000).to_bytes(2, "little")
    path.write_bytes(bytes(hdr) + body)


def _out(emu):
    """Bajt na 2100h (co smyčka naposledy zapsala)."""
    r = emu.call("mem_read", {"addr": _OUT, "len": 1})
    return base64.b64decode(r["data_b64"])[0]


def run_port(exe, port):
    """Ověří jeden port joysticku. Vrací True = PASS."""
    joy = port - 0xF0
    print(f"\n=== {exe.name}: port {port:02X}h (JOY{joy}) ===")
    tmp = Path(tempfile.mkdtemp(prefix="joy_mcp_none_"))
    emu = None
    ok = False
    try:
        mzf = tmp / "joy.mzf"
        _make_mzf(mzf, port)
        emu = h.PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("media_run_mzf", {"path": str(mzf)})
        emu.call("run", {"frames": 10})
        h.check(_out(emu) == 0xFF, "idle port reads 0FFh (2100h unchanged)")
        st = emu.call("get_input_joystick_state")["ports"][joy]
        h.check(not st["connected"] and st["device_name"] == "none",
                f"JOY{joy} has no device in the settings ({st['device_name']})")
        h.check(st["native_state"] == 0xFF, f"idle native_state {st['native_state']:02X}h")
        r = emu.call("input_send_joystick", {"port": joy, "state": 0x10, "frames": 5})
        h.check(r.get("complete") is True, f"input_send_joystick complete ({r})")
        got = _out(emu)
        print(f"  program read {got:02X}h during FIRE1")
        h.check(got == 0xEF, "program sees FIRE1 from MCP on a port with no device (0EFh)")
        emu.call("mem_write", {"addr": _OUT, "data_hex": "FF"})
        emu.call("run", {"frames": 5})
        h.check(_out(emu) == 0xFF, "after the release the port reads 0FFh again")
        ok = True
        return True
    except h.TestFailure as e:
        print(f"  FAILED: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        # po úspěchu smazat, po selhání nechat k rozboru (cesta se vypíše)
        emu_test_proc.tmpdir_finish(tmp, ok)


def main():
    """Vstupní bod: najde binárku MZ-800 a ověří oba porty."""
    emu_test_proc.install(deadline_s=120)
    exe = h._find_exe("mz800emu")
    if exe is None:
        print(_("SKIP: mz800emu binary not found"))
        return 77
    ok = run_port(exe, 0xF0) & run_port(exe, 0xF1)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
