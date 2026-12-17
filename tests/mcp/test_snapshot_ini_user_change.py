#!/usr/bin/env python3
"""Volba zařízení změněná po načtení snapshotu a vrácená zpět se uloží do INI (MCP pipe).

Snapshot připojí řadič disket, který je v INI odpojený. Nastavení uživatele
snapshot nemění, do INI proto jde dál původní hodnota. Když ale uživatel
řadič odpojí a znovu připojí, je to jeho volba; emulátor ji při ukončení
zahodil, protože hodnota vypadala jako nezměněná. Na původním kódu selže
bod 2.

  1  po snapshotu bez zásahu uživatele zůstane v INI ``connected = 0``
  2  odpojení a připojení po snapshotu: v INI je ``connected = 1``

Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402
from test_gdg_cksw import _find_exe  # noqa: E402


def ini_value(ini, section, key):
    """Hodnota klíče v sekci INI (None = chybí)."""
    cur = None
    for line in ini.read_text(encoding="utf-8").splitlines():
        if line.startswith("["):
            cur = line.strip("[]\r ")
        elif cur == section and line.split("=")[0].strip() == key:
            return line.split("=", 1)[1].strip()
    return None


def session(exe, d, toggle):
    """Snapshot s připojeným FDC nad INI s odpojeným; vrátí uložené [FDC] connected."""
    d.mkdir()
    ini = d / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n", encoding="utf-8")
    emu = PipeEmu(exe, d, ini, save_ini=True)
    try:
        emu.call("pause")
        emu.call("periph_attach", {"kind": "fdc"})
        snap = emu.call("snapshot_save_buffer")["bytes_b64"]
        emu.call("periph_detach", {"kind": "fdc"})
        emu.call("snapshot_load_buffer", {"bytes_b64": snap})
        emu.call("pause")
        if toggle:
            emu.call("periph_detach", {"kind": "fdc"})
            emu.call("periph_attach", {"kind": "fdc"})
    finally:
        emu.close()
    return ini_value(ini, "FDC", "connected")


def main():
    emu_test_proc.install(deadline_s=100)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_snap_ini_"))
    ok = False
    try:
        v = session(exe, tmp / "a", False)
        check(v == "0", f"1 the snapshot alone does not change the INI ({v})")
        v = session(exe, tmp / "b", True)
        check(v == "1", f"2 disconnect and connect after the snapshot is saved ({v})")
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    finally:
        emu_test_proc.rmtree_retry(tmp)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
