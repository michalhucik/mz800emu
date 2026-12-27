#!/usr/bin/env python3
"""E2E test: vestavěné monitory MZ-700 podle televizní normy (MCP pipe).

  PAL  (mz700emu-pal)   evropský 1Z-013A
  NTSC (mz700emu-ntsc)  japonský 1Z-009A; obraz je rekonstruovaný z 1Z-009B
                        podle výčtu rozdílů (hlavička ROM_MZ700_9A_0000.c)

Běží bez INI, ověřuje tedy i výchozí ROM stroje (default_rom). Ověřuje text
verze v ROM a chování, kterým se 1Z-009A liší od 1Z-009B: převod
ASCII na hex (03E5h) bere znak ':' bez chyby, znak 'G' hlásí chybu (CF = 1).

Proces izolovaný (dočasný --cfg-dir a --work-dir). Výstup anglicky.
Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárky).
"""

import base64
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import TestFailure, check, _find_exe  # noqa: E402
from test_qd_virtual_rom import Pipe  # noqa: E402

_CASES = (("mz700emu-pal", b"1Z-013A"), ("mz700emu-ntsc", b"1Z-009A"))
_VERSION, _HEXJ, _CODE = 0x06F3, 0x03E5, 0x3000


def hexj(emu, char):
    """Zavolá převod ASCII na hex v ROM; vrací (A, CF)."""
    emu.call("mem_write", {"addr": _CODE, "data_hex": "cd%02x%02x18fe" % (_HEXJ & 0xFF, _HEXJ >> 8)})
    emu.call("set_register", {"reg": "SP", "value": 0x10F0})
    emu.call("set_register", {"reg": "AF", "value": ord(char) << 8})
    emu.call("set_register", {"reg": "PC", "value": _CODE})
    emu.run(1)
    af = emu.call("get_registers")["AF"]
    af = int(af, 0) if isinstance(af, str) else af
    return af >> 8, af & 1


def main():
    """Projde obě sestavení MZ-700. Vrací exit code."""
    emu_test_proc.install(deadline_s=60)
    found = [(name, _find_exe(name), want) for name, want in _CASES]
    if not any(exe for _, exe, _ in found):
        print("SKIP: no emulator found")
        return 77
    try:
        for name, exe, want in found:
            if exe is None:
                print(f"  SKIP: {name} not found")
                continue
            tmp = Path(tempfile.mkdtemp(prefix="mz_rom700_"))
            emu = Pipe(exe, tmp, [])
            try:
                emu.call("pause")
                emu.call("set_speed", {"mode": "max"})
                emu.call("reset")
                emu.run(100)
                got = base64.b64decode(emu.call("mem_read", {"addr": _VERSION, "len": 7})["data_b64"])
                check(got == want, f"{name}: monitor version {got}")
                if want == b"1Z-009A":
                    for char, result in (("9", (9, 0)), (":", (3, 0)), ("A", (10, 0)), ("F", (15, 0))):
                        r = hexj(emu, char)
                        check(r == result, f"{name}: hex digit {char!r} gives A, CF = {r}")
                    check(hexj(emu, "G")[1] == 1, f"{name}: 'G' is rejected")
            finally:
                emu.close()
                shutil.rmtree(tmp, ignore_errors=True)
    except TestFailure as e:
        print(f"FAILED: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
