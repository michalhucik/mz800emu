#!/usr/bin/env python3
"""E2E test portu 0E8h na MZ-1500 bez hlasové karty MZ-1M08 (MCP pipe).

Zdroj: schéma MZ-1500 (servisní manuál, tištěná str. 222). Základní deska budí při
čtení jen D4 (invertovaný ACK z konektoru T-15, vstup má odpor na +5 V), bez karty je
tedy bit 4 = 0. Zápis jde do registru LS175 na desce. Na stroji neměřeno. BASIC
MZ-5Z001 čeká v příkazu VOICE, až bude bit 4 nulový, bez časové meze.

Kroky: zápisy 00h, 0FFh a 10h na 0E8h a po každém 256 čtení IN A,(C) s různým B;
bit 4 nesmí být nikdy 1. Potom čekací smyčka jako v BASICu musí doběhnout.

Proces běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se jen
vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz1500emu).
"""

import base64
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402

#: Adresa programu a výsledku (OR všech přečtených hodnot, značka konce).
_CODE = 0x2000
_RES = 0x3000


def _program():
    """Sestaví program; vrací (bajty, adresa konce)."""
    c = bytearray([0xF3, 0x1E, 0x00])                    # DI; LD E,0
    for v in (0x00, 0xFF, 0x10):
        c.extend([0x3E, v, 0xD3, 0xE8])                  # LD A,v; OUT (0E8h),A
        c.extend([0x01, 0xE8, 0x00])                     # LD BC,00E8h
        c.extend([0xED, 0x78, 0xB3, 0x5F, 0x10, 0xFA])   # L: IN A,(C); OR E; LD E,A; DJNZ L
    c.extend([0x7B, 0x32, _RES & 0xFF, _RES >> 8])       # LD A,E; LD (RES),A
    c.extend([0x01, 0xE8, 0x00])                         # LD BC,00E8h
    c.extend([0xED, 0x78, 0xE6, 0x10, 0x20, 0xFA])       # W: IN A,(C); AND 10h; JR NZ,W
    c.extend([0x3E, 0x77, 0x32, (_RES + 1) & 0xFF, _RES >> 8])
    end = _CODE + len(c)
    c.extend([0x18, 0xFE])                               # JR $
    return bytes(c), end


def run(exe):
    """Všechny kroky testu. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="mz1500_voice_port_"))
    emu = None
    try:
        emu = PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("set_cpu_flags", {"iff1": False, "iff2": False})
        code, end = _program()
        emu.call("mem_write", {"addr": _RES, "data_hex": "ff00"})
        emu.call("mem_write", {"addr": _CODE, "data_hex": code.hex()})
        emu.call("set_register", {"reg": "PC", "value": _CODE})
        r = emu.call("run_until_addr", {"addr": end, "deadline": {"frames": 25}})
        emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 20000})
        pc = emu.call("get_registers")["PC"]
        res = base64.b64decode(emu.call("mem_read", {"addr": _RES, "len": 2})["data_b64"])
        check(res[0] & 0x10 == 0, f"bit 4 of port 0E8h is always 0 without a card (OR {res[0]:02X})")
        check(pc == end and res[1] == 0x77, f"the wait loop of BASIC ends (PC {pc:04X}, end {end:04X})")
        return True
    except TestFailure as e:
        print(f"  FAIL: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    emu_test_proc.install(deadline_s=60)
    exe = _find_exe("mz1500emu")
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
