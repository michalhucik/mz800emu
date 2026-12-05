#!/usr/bin/env python3
"""Jednotky karty uc3-0.26 na MZ-1500 (E9b): RAM disk karty, banka na 0A9h, zápis na SD, zrcadla 52h/53h.

Firmware 0.26 (unicard-mk3b ``0b8374c``) připojí při zapnutí karty RAM disk
podle ``/unicard/ramdisc.cfg`` (``emu_RAMDISC_init``). Sestavení ``MZ1500`` má
banku RAM disku na 0A9h (0E9h je na MZ-1500 PSG), data na 0EAh, adresu na
0EBh. Karta bez cache (cache je až od 0.35) drží jednu stránku 512 B: změněnou
stránku zapíše na SD při přístupu na jinou stránku (``emu_RAMDISC_seek``)
a po 1 s klidu (``emu_RAMDISC_timeout``, FRAMES_PER_SECOND = 60 při NTSC
MZ-1500). Karta dekóduje i porty 52h a 53h (``iowrEMU`` / ``iordEMU`` pro
50h až 53h).

Běh přes MCP pipe (vlastní INI, ``--no-save-ini``, dočasný kořen SD):

  1  program na MZ zapíše 5Ah do banky 1 RAM disku (0A9h, 0EBh, 0EAh): MZ-1R18
     nese obraz karty, po 2 a po 54 snímcích je v ``RD.MZR`` ještě původní
     bajt, po 70 snímcích (60 snímků = 1 s) už 5Ah na pozici 10000h;
  2  zápis 66h na 10010h a pak čtení ze stránky 10200h: změněná stránka je na
     SD hned (po 2 snímcích);
  3  REVD přes zrcadla: OUT (52h) 06h, IN (53h) dvakrát = 0 a 26.

Na kódu před E9b selže bod 1 (MZ-1R18 obraz karty nenese, banka 0A9h není)
i bod 3 (MZ-1500 zrcadla 52h a 53h neobsluhoval).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz1500emu).
"""

import base64
import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402

_REPO_ROOT = Path(__file__).resolve().parents[2]


def _find_exe():
    """Binárka mz1500emu (MZ_EMU, MZ_EMU_DIR, jinak kořen repa), jinak None."""
    env = os.environ.get("MZ_EMU")
    if env and Path(env).is_file() and "1500" in Path(env).name:
        return Path(env)
    base = Path(os.environ["MZ_EMU_DIR"]) if os.environ.get("MZ_EMU_DIR") else _REPO_ROOT
    for c in (base / "mz1500emu.exe", base / "mz1500emu"):
        if c.is_file():
            return c
    return None


def _run_prog(emu, code_hex, frames):
    """Nahraje program na 3000h, spustí ho a nechá běžet `frames` snímků."""
    emu.call("mem_write", {"addr": 0x3000, "data_hex": code_hex})
    emu.call("set_register", {"reg": "PC", "value": 0x3000})
    emu.call("run", {"frames": frames}, timeout=60)


def run(exe, tmp):
    cfg = tmp / "cfg"
    cfg.mkdir()
    sd = tmp / "sd"
    (sd / "unicard").mkdir(parents=True)
    rd = bytes([0x11]) * 0x20000
    (sd / "RD.MZR").write_bytes(rd)
    (sd / "unicard" / "ramdisc.cfg").write_text("/RD.MZR", encoding="ascii")
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\nconnected = 1\n"
                   f"firmware = uc3-0.26\nsd_root = {sd}\nruntime_check_on_connect = 0\n",
                   encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        # 1: DI; LD A,1; OUT (0A9h),A; LD BC,00EBh; XOR A; OUT (C),A; LD A,5Ah; OUT (0EAh),A; JR $
        _run_prog(emu, "F3" "3E01" "D3A9" "01EB00" "AF" "ED79" "3E5A" "D3EA" "18FE", 2)
        check((sd / "RD.MZR").read_bytes()[0x10000] == 0x11, "1 right after the write RD.MZR is unchanged")
        emu.call("run", {"frames": 52}, timeout=60)
        check((sd / "RD.MZR").read_bytes()[0x10000] == 0x11,
              "1 after 54 frames (under 1 s at 60 Hz) RD.MZR is still unchanged")
        emu.call("run", {"frames": 16}, timeout=60)
        img = (sd / "RD.MZR").read_bytes()
        check(img[0x10000] == 0x5A, "1 after 1 s of rest the write is in bank 1 of RD.MZR (bank port 0A9h)")
        check(img[0] == 0x11 and len(img) == len(rd), "1 bank 0 unchanged, size kept")
        # 2: LD BC,00EBh; LD A,10h; OUT (C),A; LD A,66h; OUT (0EAh),A; LD BC,02EBh; XOR A; OUT (C),A; IN A,(0EAh); JR $
        _run_prog(emu, "F3" "01EB00" "3E10" "ED79" "3E66" "D3EA" "01EB02" "AF" "ED79" "DBEA" "18FE", 2)
        check((sd / "RD.MZR").read_bytes()[0x10010] == 0x66,
              "2 access to another page writes the changed page at once")
        # 3: LD A,06h; OUT (52h),A; IN A,(53h); LD (4000h),A; IN A,(53h); LD (4001h),A; JR $
        _run_prog(emu, "F3" "3E06" "D352" "DB53" "320040" "DB53" "320140" "18FE", 2)
        out = base64.b64decode(emu.call("mem_read", {"addr": 0x4000, "len": 2})["data_b64"])
        check(out == bytes([0, 26]), f"3 REVD through the mirrors 52h/53h ({out.hex()})")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc26-units-") as td:
            run(exe, Path(td))
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
