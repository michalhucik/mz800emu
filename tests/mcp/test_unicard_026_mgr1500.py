#!/usr/bin/env python3
"""Manažer V2.11b na MZ-1500 s kartou uc3-0.26: zavedení z Quick Disku a výpis kořene SD.

Firmware 0.26 je od E9 věrný přenos vydané verze (unicard-mk3b ``0b8374c``).
Dřívější emulace měla kvůli pádu manažeru V2.11b ve výpisu kořene "ochcávku"
(I6: první adresář přesunutý na začátek výpisu, když výpis začínal souborem).
Přenos ji nemá: pořadí položek dává společná vrstva unicard_ff (R6, adresáře
první), takže výpis kořene souborem nezačne nikdy (``/unicard`` je vždy).

Běh přes MCP pipe (vlastní INI, ``--no-save-ini``, dočasný kořen SD se dvěma
soubory a adresářem): reset, v nabídce IPL klávesa Q (zavaděč SC3SROM z Quick
Disku karty), manažer se spustí a vypíše kořen. Kontroly: manažer běží
(PC v jeho kódu 3000h až 3FFFh), na obrazovce jsou řádky ``UNICARD/``,
``ZDIR/``, ``AAA.MZF`` a ``BBB.MZF`` v tomto pořadí a velikost 200.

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
#: Textová VRAM MZ-1500 (40 x 25 kódů displeje).
VRAM = 0xD000


def _find_exe():
    """Binárka mz1500emu (MZ_EMU_DIR, jinak kořen repa), jinak None."""
    base = Path(os.environ["MZ_EMU_DIR"]) if os.environ.get("MZ_EMU_DIR") else _REPO_ROOT
    for c in (base / "mz1500emu.exe", base / "mz1500emu"):
        if c.is_file():
            return c
    return None


def _disp(text):
    """Text (velká písmena, číslice, tečka, mezera) v kódech displeje MZ."""
    out = []
    for ch in text:
        if "A" <= ch <= "Z":
            out.append(ord(ch) - 0x40)
        elif "0" <= ch <= "9":
            out.append(0x20 + ord(ch) - 0x30)
        elif ch == ".":
            out.append(0x2E)
        elif ch == " ":
            out.append(0x00)
        else:
            raise ValueError(ch)
    return bytes(out)


def run(exe, tmp):
    cfg = tmp / "cfg"
    cfg.mkdir()
    sd = tmp / "sd"
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\nconnected = 1\n"
                   f"firmware = uc3-0.26\nsd_root = {sd}\nruntime_check_on_connect = 0\n",
                   encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        for n in ("AAA.MZF", "BBB.MZF"):
            (sd / n).write_bytes(bytes(200))
        (sd / "ZDIR").mkdir()
        emu.call("reset")
        emu.call("run", {"frames": 50}, timeout=60)
        emu.call("input_send_keys", {"text": '["Q"]', "encoding": "key_names", "frame_per_key": 10},
                 timeout=60)
        emu.call("run", {"frames": 1000}, timeout=120)
        pc = int(emu.call("get_registers")["PC"])
        check(0x3000 <= pc <= 0x3FFF, f"the manager runs (PC {pc:04X}h)")
        v = base64.b64decode(emu.call("mem_read", {"addr": VRAM, "len": 1000})["data_b64"])
        rows = [v[r * 40:(r + 1) * 40] for r in range(25)]
        names = ["UNICARD", "ZDIR", "AAA.MZF", "BBB.MZF"]
        found = []
        for name in names:
            idx = next((i for i, row in enumerate(rows) if row.startswith(_disp(name))), -1)
            check(idx >= 0, f"root listing shows {name}")
            found.append(idx)
        check(found == sorted(found) and len(set(found)) == 4,
              f"order of the root listing: directories first, then files (rows {found})")
        check(rows[found[2]].rstrip(b"\x00").endswith(_disp("200")), "file size 200 in the listing")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc26-mgr-") as td:
            run(exe, Path(td))
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
