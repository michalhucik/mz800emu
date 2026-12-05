#!/usr/bin/env python3
"""Quick Disk karty Unicard s Read-only SD a po neúspěšné výměně strany (E9e).

Read-only SD je ochrana souborů na SD, ne stav karty: firmware 0.26
(``0b8374c``) i 0.37 (``2feaff1``) otevírá obraz Quick Disku pro čtení
i zápis (``emu_QD.c`` ř. 227, 302, 318) a ochranu SD nečte (``diskio.c``
``disk_status`` STA_PROTECT nevrací). Emulátor s Read-only SD obraz vloží
jako kopii v paměti: program vidí zapisovatelný disk, zápisy zůstanou
v paměti, soubor na SD se nezmění; výměna strany funguje.

Neúspěšná výměna strany (``emu_QD_reopen`` neotevře ani nový, ani starý
soubor): karta porty drží dál bez souboru (``QDisc.ready`` = 0), čtení vrací
stránku bufferu karty (512 B), ve které byl poslední přístup před vypnutím
motoru; další vypnutí motoru zkusí výměnu znovu.

Pro každý stroj (MZ-800 uc3-0.37 hlavní mechanika, MZ-1500 uc3-0.26 druhá
mechanika na 74h, MZ-700 uc3-0.26 hlavní mechanika) běh přes MCP pipe
s kartou připojenou až za běhu programu:

  1  Read-only SD: obraz karty je v mechanice a čte se (strana A);
  2  program zapíše dva bajty a přečte je zpět; soubor A se nezměnil;
  3  po vypnutí motoru a QD_CHANGE = 1 s karta vyměnila stranu (čte B),
     soubory A ani B se nezměnily;
  4  totéž bez Read-only SD: zápis se do souboru A dostane (kontrola testu);
  5  neúspěšná výměna: program přečte 600 bajtů strany A (poslední přístup ve
     stránce 1), vypne motor, soubor A dostane atribut jen pro čtení (strana B
     neexistuje); po 80 snímcích mechanika zůstala kartě (hlavní mechanika:
     ``[unicard:no-medium]``) a čte bajt stránky 1;
  6  snapshot uložený bez média a načtený po dalším běhu: zase bez média,
     čte stránku 1;
  7  atribut pryč, motor zap. a vyp.: po QD_CHANGE karta obraz A znovu otevřela
     (čte stránku 0);
  8  snapshot z bodu 6 načtený po novém otevření: mechanika zase bez média
     a čte stránku 1 (médium ze stavu karty).

Na kódu před E9e (``5f6bbdea``) selže bod 1 (s Read-only SD se obraz karty
nevloží) a bod 5 (mechanika se po neúspěchu vrátí uživateli nebo vyprázdní).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí všechny binárky).
"""

import hashlib
import os
import stat
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402
from test_unicard_qd_change import _basename, _find_exe, _prog, _ram, _read_side  # noqa: E402

# (binárka, firmware, port dat A, unicard.cfg, hlavní mechanika)
_MACHINES = [
    ("mz800emu", "uc3-0.37", 0xF4, b"QD_CHANGE = 1", True),
    ("mz1500emu", "uc3-0.26", 0x74, b"[MZ1500]\r\nQD_CHANGE=1\r\n", False),
    ("mz700emu-pal", "uc3-0.26", 0xF4, b"QD_CHANGE = 1 ; s\r\n", True),
]

_NO_MEDIUM = "[unicard:no-medium]"


def _image(base):
    """Obraz 4 KB: každý bajt stránky n (512 B) má hodnotu base + n."""
    return bytes(base + (i >> 9) for i in range(0x1000))


def _sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _start(exe, tmp, name, fw, readonly, sd):
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\n"
                   f"connected = 0\nfirmware = {fw}\nsd_root = {sd}\n"
                   f"runtime_check_on_connect = 0\nreadonly = {readonly}\n", encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini)
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    # program stojí ve smyčce s DI, karta se připojí až teď (IPL ROM QD nečte)
    _prog(emu, "F318FE", 1)
    r = emu.call("periph_attach", {"kind": "unicard"})
    check(r.get("type") == fw, f"{name}: periph_attach unicard gives {fw} ({r})")
    return emu


def _sd(tmp, cfgtxt, files):
    sd = tmp / "sd"
    (sd / "unicard").mkdir(parents=True)
    for name, data in files.items():
        (sd / name).write_bytes(data)
    (sd / "unicard" / "qd.cfg").write_bytes(b"/" + next(iter(files)).encode("ascii"))
    (sd / "unicard" / "unicard.cfg").write_bytes(cfgtxt)
    return sd


def _write_read(emu, port, addr):
    """Motor zap., vysílání, zápis 5Ah a 0A5h, motor vyp.; motor zap., čtení dvou bajtů do `addr`, motor vyp."""
    p = port
    on = f"3E05D3{p + 3:02X}3E80D3{p + 3:02X}"
    off = f"3E05D3{p + 3:02X}AFD3{p + 3:02X}"
    tx = f"3E05D3{p + 2:02X}3E08D3{p + 2:02X}"
    txoff = f"3E05D3{p + 2:02X}AFD3{p + 2:02X}"
    wr = f"3E5AD3{p:02X}3EA5D3{p:02X}"
    rd = f"DB{p:02X}32{addr & 0xFF:02X}{addr >> 8:02X}DB{p:02X}32{(addr + 1) & 0xFF:02X}{(addr + 1) >> 8:02X}"
    _prog(emu, "F3" + on + tx + wr + txoff + off + on + rd + off + "18FE")
    return _ram(emu, addr, 2)


def _read_600(emu, port):
    """Motor zap., 600 bajtů dat A (poslední ve stránce 1), motor vyp."""
    p = port
    on = f"3E05D3{p + 3:02X}3E80D3{p + 3:02X}"
    off = f"3E05D3{p + 3:02X}AFD3{p + 3:02X}"
    _prog(emu, "F3" + on + "215802" + f"DB{p:02X}" + "2B7CB520F9" + off + "18FE")


def readonly_sd(exe, tmp, fw, port, cfgtxt, main_drive):
    """Body 1 až 4."""
    tag = exe.stem
    for ro in (1, 0):
        work = tmp / f"ro{ro}"
        work.mkdir()
        sd = _sd(work, cfgtxt, {"GAME_A.MZQ": _image(0xA0), "GAME_B.MZQ": _image(0xB0)})
        a0, b0 = _sha(sd / "GAME_A.MZQ"), _sha(sd / "GAME_B.MZQ")
        emu = _start(exe, work, "cfg", fw, ro, sd)
        try:
            if main_drive:
                check(_basename(emu) == "GAME_A.MZQ",
                      f"{tag} 1 readonly={ro}: the card image is in the Quick Disk ({_basename(emu)})")
            v = _read_side(emu, port, 0x4000)
            check(v == 0xA0, f"{tag} 1 readonly={ro}: the card drive reads side A ({v:02X}h)")
            got = _write_read(emu, port, 0x4010)
            check(got == bytes([0x5A, 0xA5]),
                  f"{tag} 2 readonly={ro}: the program reads back what it wrote ({got.hex()})")
            if ro:
                check(_sha(sd / "GAME_A.MZQ") == a0, f"{tag} 2 Read-only SD: GAME_A.MZQ is unchanged")
            emu.call("run", {"frames": 80})
            v = _read_side(emu, port, 0x4020)
            check(v == 0xB0, f"{tag} 3 readonly={ro}: after QD_CHANGE the card reads side B ({v:02X}h)")
            if main_drive:
                check(_basename(emu) == "GAME_B.MZQ",
                      f"{tag} 3 readonly={ro}: the Quick Disk has GAME_B.MZQ ({_basename(emu)})")
        finally:
            emu.close()
        a1, b1 = _sha(sd / "GAME_A.MZQ"), _sha(sd / "GAME_B.MZQ")
        if ro:
            check(a1 == a0 and b1 == b0, f"{tag} 3 Read-only SD: GAME_A.MZQ and GAME_B.MZQ are unchanged")
        else:
            check(a1 != a0, f"{tag} 4 without Read-only SD the write reaches GAME_A.MZQ")
            check((sd / "GAME_A.MZQ").read_bytes()[:2] == bytes([0x5A, 0xA5]),
                  f"{tag} 4 GAME_A.MZQ starts with the written bytes")


def failed_swap(exe, tmp, fw, port, cfgtxt, main_drive):
    """Body 5 až 7."""
    tag = exe.stem
    work = tmp / "fail"
    work.mkdir()
    sd = _sd(work, cfgtxt, {"DISK_A.MZQ": _image(0xA0)})
    img = sd / "DISK_A.MZQ"
    emu = _start(exe, work, "cfg", fw, 0, sd)
    try:
        v = _read_side(emu, port, 0x4000)
        check(v == 0xA0, f"{tag} 5 the card drive reads DISK_A.MZQ ({v:02X}h)")
        emu.call("run", {"frames": 80})       # výměna na tentýž obraz (B není)
        _read_600(emu, port)
        os.chmod(img, stat.S_IREAD)
        emu.call("run", {"frames": 80})
        if main_drive:
            check(_basename(emu) == _NO_MEDIUM,
                  f"{tag} 5 the drive stays the card's without a file ({_basename(emu)})")
        v = _read_side(emu, port, 0x4001)
        check(v == 0xA1, f"{tag} 5 without a file the card reads its buffer page 1 ({v:02X}h)")

        snap = work / "nomedia.mzs"
        emu.call("snapshot_save", {"path": str(snap), "description": "QD card without a file"})
        emu.call("run", {"frames": 10})
        emu.call("snapshot_load", {"path": str(snap)})
        if main_drive:
            check(_basename(emu) == _NO_MEDIUM, f"{tag} 6 snapshot_load keeps the drive without a file ({_basename(emu)})")
        v = _read_side(emu, port, 0x4002)
        check(v == 0xA1, f"{tag} 6 after snapshot_load the card reads page 1 ({v:02X}h)")

        os.chmod(img, stat.S_IREAD | stat.S_IWRITE)
        emu.call("run", {"frames": 80})       # _read_side vypnul motor: další pokus
        if main_drive:
            check(_basename(emu) == "DISK_A.MZQ",
                  f"{tag} 7 the next motor stop reopens DISK_A.MZQ ({_basename(emu)})")
        v = _read_side(emu, port, 0x4003)
        check(v == 0xA0, f"{tag} 7 the card reads DISK_A.MZQ again ({v:02X}h)")

        emu.call("snapshot_load", {"path": str(snap)})
        if main_drive:
            check(_basename(emu) == _NO_MEDIUM,
                  f"{tag} 8 snapshot_load after the reopen puts the drive without a file back ({_basename(emu)})")
        v = _read_side(emu, port, 0x4004)
        check(v == 0xA1, f"{tag} 8 the medium from the snapshot reads page 1 ({v:02X}h)")
    finally:
        emu.close()
        os.chmod(img, stat.S_IREAD | stat.S_IWRITE)


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    ran = 0
    try:
        for name, fw, port, cfgtxt, main_drive in _MACHINES:
            exe = _find_exe(name)
            if exe is None:
                print(f"SKIP {name}: binary not found")
                continue
            with tempfile.TemporaryDirectory(prefix=f"mz-uc-qdro-{name}-") as td:
                readonly_sd(exe, Path(td), fw, port, cfgtxt, main_drive)
                failed_swap(exe, Path(td), fw, port, cfgtxt, main_drive)
            print(f"ok {name} {fw}")
            ran += 1
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    if not ran:
        print("SKIP: no emulator binary found")
        return 77
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
