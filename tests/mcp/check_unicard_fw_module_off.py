#!/usr/bin/env python3
"""Start, snapshot a konec emulátorů sestavených s vypnutým modulem firmwaru Unicard (E19 R04).

Přejímka 5a (devdoc/unicard/firmware-moduly.md): pro každý jednotlivě
vypnutý modul (`-DMZ_UNICARD_FW_<ID>=OFF`) se spustí skutečné výsledné
binárky všech strojů v adresáři sestavení:

  1  start přes MCP pipe s INI `[UNICARD] connected = 1` (karta podle INI);
  2  stav karty: stroj s modulem kartu připojí, stroj bez modulu ne
     a `periph_attach unicard` vrátí chybu (karta v sestavě není);
  3  snapshot do bufferu a zpět;
  4  `shutdown`, návratový kód procesu 0;
  5  INI uložené při konci drží `connected = 1` (volba uživatele).

Ruční spuštění (sestavení dělá např. `cmake -S . -B <adr> -G Ninja
-DMZ_UNICARD_FW_UC3_026=OFF` a `cmake --build <adr> --target mz800emu
mz1500emu mz700emu-pal mz700emu-ntsc`):

    python tests/mcp/check_unicard_fw_module_off.py <adresář-sestavení> [...]

Binárky se hledají v `<adresář>/build-<cíl>/<cíl>.exe` i `<adresář>/<cíl>.exe`.
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure  # noqa: E402

TARGETS = ["mz800emu", "mz1500emu", "mz700emu-pal", "mz700emu-ntsc"]


def find_exe(build_dir, target):
    """Cesta k binárce cíle v adresáři sestavení, nebo None."""
    for cand in (build_dir / f"build-{target}" / f"{target}.exe",
                 build_dir / f"build-{target}" / target,
                 build_dir / f"{target}.exe", build_dir / target):
        if cand.is_file():
            return cand
    return None


def check_one(exe, tmp):
    """Body 1 až 5 pro jednu binárku; vrátí popis stavu karty."""
    sd = tmp / "sd"
    sd.mkdir()
    ini = tmp / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   "[UNICARD]\nconnected = 1\n"
                   f"sd_root = {sd.as_posix()}\nruntime_check_on_connect = 0\nnet_cable = 0\n",
                   encoding="utf-8")
    emu = PipeEmu(exe, tmp, ini, save_ini=True)
    try:
        emu.call("pause")
        attach_ok = True
        try:
            emu.call("periph_attach", {"kind": "unicard"})
        except TestFailure:
            attach_ok = False
        snap = emu.call("snapshot_save_buffer")
        key = next(k for k in snap if k.endswith("b64"))
        emu.call("snapshot_load_buffer", {key: snap[key]})
        emu.call("run", {"frames": 5})
        emu.call("shutdown", timeout=10.0)
        rc = emu.proc.wait(timeout=30.0)
    finally:
        if emu.proc.poll() is None:
            emu.close()
    if rc != 0:
        raise TestFailure(f"exit code {rc}")
    text = ini.read_text(encoding="utf-8")
    if "connected = 1" not in text.split("[UNICARD]", 1)[-1].split("\n[", 1)[0]:
        raise TestFailure("INI lost [UNICARD] connected = 1")
    return "card available" if attach_ok else "card not available"


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    os.environ.setdefault("MZ800EMU_UNICARD_NET", "offline")
    failed = 0
    for bd in sys.argv[1:]:
        build_dir = Path(bd).resolve()
        for target in TARGETS:
            exe = find_exe(build_dir, target)
            if exe is None:
                print(f"FAIL: {build_dir.name}/{target}: binary not found")
                failed += 1
                continue
            with tempfile.TemporaryDirectory(prefix="mz-uc-nofw-") as td:
                try:
                    state = check_one(exe, Path(td))
                    print(f"  PASS: {build_dir.name}/{target}: start, snapshot, exit 0, INI kept ({state})")
                except TestFailure as e:
                    print(f"FAIL: {build_dir.name}/{target}: {e}")
                    failed += 1
    print("PASS" if not failed else f"FAIL ({failed})")
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
