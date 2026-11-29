#!/usr/bin/env python3
"""E2E test: ``media_state`` hlásí cestu vloženého obrazu, ne cestu z INI (krok S33).

INI předem nastaví obraz každého slotu (``[IDE8] hdd0_filepath``,
``[FDC] wd279x_fdd0_dskpath``, ``[QDISK] mz1f11_std_filepath``); emulátor ho
při startu otevře. Pak MCP ``media_insert`` vloží do slotu jiný obraz
a ``media_state`` musí hlásit ``inserted`` a cestu vloženého obrazu:

  1  ``ide8``: dřív (2.0.7 i větev ui-redesign do S33) hlásil cestu z INI,
     protože ``media_insert`` obraz otevřel, ale cestu nikam neuložil
     (``ide8_drive_open_image()``), a ``media_state`` četl
     ``ide8_drive_get_filepath()`` = prvek INI;
  2  ``fdc0_fd0`` (disketa), 3  ``qd`` (Quick Disk) - stejná kontrola;
  4  ``cmt`` (páska: dvě ``media_insert`` po sobě): ``media_state`` hlásí jen
     jméno souboru bez složky (``cmt_get_ui_base_filename()``), kontroluje se
     tedy jméno;
  5  po ``media_eject`` slotu ``ide8`` je ``inserted`` false.

Před vložením test vypíše, co ``media_state`` hlásí pro obraz z INI (jen
výpis). RAM disk a MemExt ``media_state`` nemá (sloty jsou jen cmt, fdc*, qd,
ide8). Proces běží izolovaně (dočasný ``--cfg-dir``, ``--no-save-ini``);
zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu  # noqa: E402
from test_media_qd import QD_IMAGE_SIZE  # noqa: E402
from test_replay_media import make_dsk  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402

_REPO_ROOT = Path(__file__).resolve().parent.parent.parent

#: Velikost obrazu IDE8 v testu (prázdný obraz bez geometrie NIPOS).
_HDD_SIZE = 1024 * 1024


def _find_exe(name):
    """Najde binárku v kořeni repa (s příponou .exe i bez), jinak None."""
    for c in (_REPO_ROOT / (name + ".exe"), _REPO_ROOT / name):
        if c.is_file():
            return c
    return None


def _make_mzf(path, name):
    """MZF s jménem ``name`` (ASCII) a krátkým tělem na 1200h."""
    body = bytes([0x18, 0xFE])
    hdr = bytearray(128)
    hdr[0] = 0x01
    raw = name.encode("ascii") + b"\r"
    hdr[1:1 + len(raw)] = raw
    hdr[0x12:0x14] = len(body).to_bytes(2, "little")
    hdr[0x14:0x16] = (0x1200).to_bytes(2, "little")
    hdr[0x16:0x18] = (0x1200).to_bytes(2, "little")
    path.write_bytes(bytes(hdr) + body)


def _slot(emu, name):
    """Položka slotu z ``media_state`` (dict), nebo None."""
    st = emu.call("media_state")
    return next((s for s in st.get("slots") or [] if s.get("slot") == name), None)


def run(exe, tmp):
    """Vložení do každého slotu a kontrola media_state; selhání sbírá."""
    cfg = tmp / "cfg"
    cfg.mkdir()
    ini_hdd, new_hdd = cfg / "hdd-ini.img", cfg / "hdd-new.img"
    for p in (ini_hdd, new_hdd):
        p.write_bytes(bytes(_HDD_SIZE))
    ini_dsk, new_dsk = cfg / "disk-ini.dsk", cfg / "disk-new.dsk"
    make_dsk(ini_dsk)
    make_dsk(new_dsk)
    ini_qd, new_qd = cfg / "qd-ini.mzq", cfg / "qd-new.mzq"
    for p in (ini_qd, new_qd):
        p.write_bytes(bytes(QD_IMAGE_SIZE))
    tape1, tape2 = cfg / "tape-1.mzf", cfg / "tape-2.mzf"
    _make_mzf(tape1, "T1")
    _make_mzf(tape2, "T2")
    ini = cfg / "emu.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   f"[IDE8]\nhdd0_connected = 1\nhdd0_filepath = {ini_hdd.as_posix()}\n"
                   f"[FDC]\nwd279x_fdd0_dskpath = {ini_dsk.as_posix()}\n"
                   f"[QDISK]\nmz1f11_connected = 1\nmz1f11_type = STANDARD\nmz1f11_std_filepath = {ini_qd.as_posix()}\n",
                   encoding="utf-8")
    failed = []
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        st = emu.call("media_state")
        print("media_state slots: " + ", ".join(s.get("slot", "?") for s in st.get("slots") or []))
        cases = [("ide8", ini_hdd, new_hdd), ("fdc0_fd0", ini_dsk, new_dsk), ("qd", ini_qd, new_qd),
                 ("cmt", None, tape2)]
        for i, (name, from_ini, new) in enumerate(cases, 1):
            before = _slot(emu, name)
            print(f"  {i} {name} before insert (INI {from_ini.name if from_ini else '-'}): "
                  f"inserted {before and before.get('inserted')}, path {before and before.get('path')!r}")
            if name == "cmt":
                emu.call("media_insert", {"slot": "cmt", "path": str(tape1), "ro": False})
            emu.call("media_insert", {"slot": name, "path": str(new), "ro": False})
            s = _slot(emu, name)
            path = s.get("path") if s else None
            # Páska: media_state hlásí jen jméno souboru (cmt_get_ui_base_filename()),
            # ne celou cestu (stejně ve 2.0.7; od S34 tak popsané v tools-overview.md) - kontroluje se jméno.
            same = (Path(path).name == new.name) if name == "cmt" else (Path(path) == new) if path else False
            ok = bool(s and s.get("inserted") and path and same)
            print(f"  {i} {name} after media_insert {new.name}: inserted {s and s.get('inserted')}, "
                  f"path {path!r}: {'ok' if ok else 'FAIL'}")
            if not ok:
                failed.append(f"{name}: media_state reports {path!r} (inserted {s and s.get('inserted')}), "
                              f"expected {str(new)!r}")
        emu.call("media_eject", {"slot": "ide8"})
        s = _slot(emu, "ide8")
        ok = bool(s and not s.get("inserted"))
        print(f"  5 ide8 after media_eject: inserted {s and s.get('inserted')}, path {s and s.get('path')!r}: "
              f"{'ok' if ok else 'FAIL'}")
        if not ok:
            failed.append(f"ide8 after eject: inserted {s and s.get('inserted')}")
    finally:
        emu.close()
    if failed:
        raise TestFailure(f"{len(failed)} check(s) failed: {'; '.join(failed)}")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    emu_test_proc.install(deadline_s=150)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_media_state_"))
    ok = False
    try:
        run(exe, tmp)
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    if ok:
        emu_test_proc.rmtree_retry(tmp)
        print("PASS")
        return 0
    print(f"Artifacts kept in {tmp}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
