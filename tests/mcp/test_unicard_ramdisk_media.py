#!/usr/bin/env python3
"""RAM disk karty Unicard: snapshot, připojené médium, stránka 0.26, opakování zápisu, MOUNT 4 a odpojení (E20, E21).

Podle zkoušky druhé revize (`ramdisk_snapshot.py`, režimy identity, page, retry):

  identity (MZ-800, uc3-0.37, R03a)
     snapshot karty A se 128KiB obrazem se načte s kartou B a 64KiB obrazem;
     obraz B musí mít stejnou délku i SHA-256 po načtení, po odpojení karty
     i po ukončení procesu (první bajt v paměti zůstane 42h);
  page (MZ-1500, uc3-0.26, R03b)
     zápis 5Ah na stránku 0, snapshot, přechod na stránku 1 zapíše 5Ah, zápis
     A5h a přechod zapíše A5h; po načtení snapshotu musí přechod na stránku 1
     zapsat obnovenou stránku 0 (5Ah);
  retry (MZ-1500, uc3-0.26, R07)
     obraz je při přechodu stránky dočasně nedostupný; po jeho vrácení musí
     do 130 snímků dojít k dalšímu pokusu (na SD 5Ah) bez dalších zápisů z MZ.

Podle zkoušky třetí revize (`ramdisk_mount.py`, režimy remount a detach;
INI s uživatelským MZ-1R18 SRAM 1 MB, obraz karty 128 KB s 42h, zápis 5Ah
jen do RAM):

  remount37 / remount26 (MZ-800 uc3-0.37 / MZ-1500 uc3-0.26, N04)
     příkaz karty MOUNT 4 téhož obrazu před odloženým zápisem: hned po
     příkazu 5Ah v RAM i na SD, po ukončení procesu 5Ah na SD;
  detach37 / detach26 (R07)
     obraz je při `periph_detach unicard` dočasně nedostupný; po jeho vrácení
     a 130 snímcích je na SD 5Ah a vrátil se uživatelský MZ-1R18 (16 bank),
     druhé odpojení nic nemění; po ukončení 5Ah na SD.
  snapload37 / snapload26 (E22)
     snapshot s připojenou kartou, pak odpojení čekající na zápis (obraz
     dočasně nedostupný) a načtení snapshotu: po 130 snímcích je na SD 5Ah,
     obraz karty (2 banky) zůstal připojený a karta také (další odpojení
     ji odpojí a vrátí uživatelský MZ-1R18); po ukončení 5Ah na SD.

Na 6924bfaf9 selže identity (obraz B má po ukončení 131072 B), page (na SD
zůstane A5h) i retry (na SD zůstane 00h). Na 2d485c122 selže remount (po
MOUNT 4 v RAM 42h, po ukončení na SD 42h) i detach (viditelné 2 banky). Na
0a8698099 selže snapload (čekání po načtení snapshotu kartu odpojilo,
viditelných 16 bank).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka).
"""

import hashlib
import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402
from test_unicard_units import ramdisk_head  # noqa: E402
from test_unicard_ramdisk_snapshot import write_byte  # noqa: E402
from test_unicard_cloud import Card  # noqa: E402

_REPO_ROOT = Path(__file__).resolve().parents[2]


def _find_exe(name):
    """Binárka `name` (MZ_EMU se jménem stroje, MZ_EMU_DIR, jinak kořen repa), jinak None."""
    env = os.environ.get("MZ_EMU")
    if env and Path(env).is_file() and name in Path(env).name:
        return Path(env)
    base = Path(os.environ["MZ_EMU_DIR"]) if os.environ.get("MZ_EMU_DIR") else _REPO_ROOT
    for c in (base / f"{name}.exe", base / name):
        if c.is_file():
            return c
    return None


def fixture(work, size, fw, fill):
    """Samostatná karta s vlastním obrazem RAM disku a INI; vrátí (ini, obraz)."""
    card = work / "sd" / "unicard"
    card.mkdir(parents=True)
    (card / "ramdisc.cfg").write_bytes(b"/RD.MZR")
    (card / "mzfloader.cfg").write_bytes(b"/unicard/x.mzf\r")
    disk = card.parent / "RD.MZR"
    disk.write_bytes(bytes([fill]) * size)
    ini = work / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   "[SNAPSHOT]\ninclude_ramdisk = 1\n"
                   f"[UNICARD]\nsd_min_free_mb = 0\nconnected = 1\nfirmware = {fw}\n"
                   f"sd_root = {card.parent.as_posix()}\n"
                   "runtime_check_on_connect = 0\nnet_cable = 0\n", encoding="utf-8")
    return ini, disk


def save(emu):
    """Parametry snapshot_load_buffer pro právě uložený snapshot."""
    snap = emu.call("snapshot_save_buffer")
    name = next(k for k in snap if k.endswith("b64"))
    return {name: snap[name]}


def digest(path):
    """(délka, SHA-256) souboru."""
    data = path.read_bytes()
    return len(data), hashlib.sha256(data).hexdigest()


def case_identity(exe, base):
    """R03a: snapshot karty A nezmění obraz karty B (délka ani obsah)."""
    wa, wb = base / "A", base / "B"
    ia, _ = fixture(wa, 128 * 1024, "uc3-0.37", 0x21)
    ib, disk = fixture(wb, 64 * 1024, "uc3-0.37", 0x42)
    before = digest(disk)
    emu = PipeEmu(exe, wa, ia)
    try:
        emu.call("pause")
        check(ramdisk_head(emu, 1) == b"!", "identity fixture: card A image is mounted")
        snapshot = save(emu)
    finally:
        emu.close()
    emu = PipeEmu(exe, wb, ib)
    try:
        emu.call("pause")
        check(ramdisk_head(emu, 1) == b"B", "identity fixture: card B image is mounted")
        emu.call("snapshot_load_buffer", snapshot)
        got = ramdisk_head(emu, 1)
        check(got == b"B", f"identity: B first byte after loading A stays 42h (got {got.hex()})")
        check(digest(disk) == before, f"identity: B after load {digest(disk)[0]} B, expected {before[0]} B")
        emu.call("periph_detach", {"kind": "unicard"})
        check(digest(disk) == before, f"identity: B after detach {digest(disk)[0]} B, expected {before[0]} B")
    finally:
        emu.close()
    after = digest(disk)
    check(after == before, f"identity: B after exit {after[0]} B {after[1][:12]}, expected {before[0]} B {before[1][:12]}")


def _access(emu, code):
    """Program na 3000h (DI, kód, JR $) a 2 snímky běhu."""
    emu.call("mem_write", {"addr": 0x3000, "data_hex": "F3" + code + "18FE"})
    emu.call("set_register", {"reg": "PC", "value": 0x3000})
    emu.call("run", {"frames": 2})


def _read_page_one(emu):
    """BC = 02EBh nastaví adresu 0200h, čtení portu 0EAh sáhne do druhé stránky."""
    _access(emu, "01EB02AFED79DBEA")


def case_page(exe, base, retry):
    """R03b (retry = False) nebo R07 (retry = True) na kartě uc3-0.26."""
    ini, disk = fixture(base, 128 * 1024, "uc3-0.26", 0)
    emu = PipeEmu(exe, base, ini)
    try:
        emu.call("pause")
        _access(emu, "AFD3EB3E5AD3EA")
        check(ramdisk_head(emu, 1) == b"\x5a" and disk.read_bytes()[0] == 0, "page fixture: 5Ah only in memory")
        if retry:
            parked = disk.with_suffix(".offline")
            disk.rename(parked)
            try:
                _read_page_one(emu)
            finally:
                parked.rename(disk)
            emu.call("run", {"frames": 130})
            got = disk.read_bytes()[0]
            check(got == 0x5A, f"retry: first byte after the image returned and 130 frames = {got:02X}h, expected 5Ah")
            return
        snap = save(emu)
        _read_page_one(emu)
        check(disk.read_bytes()[0] == 0x5A, "page fixture: leaving page 0 writes 5Ah")
        _access(emu, "AFD3EB3EA5D3EA")
        _read_page_one(emu)
        check(disk.read_bytes()[0] == 0xA5, "page fixture: leaving page 0 writes A5h")
        emu.call("snapshot_load_buffer", snap)
        check(ramdisk_head(emu, 1) == b"\x5a", "page: restored memory holds 5Ah")
        _read_page_one(emu)
        got = disk.read_bytes()[0]
        check(got == 0x5A, f"page: first byte after leaving the restored page = {got:02X}h, expected 5Ah")
    finally:
        emu.close()


def _ramdisk_banks(emu):
    """Počet bank MZ-1R18 v seznamu oblastí paměti."""
    return len([r for r in emu.call("regions_list")["regions"]
                if r.get("name", "").startswith("Ramdisk STD bank")])


def case_mount(exe, base, fw, mode):
    """N04 (mode = "remount"), R07 (mode = "detach") nebo E22 (mode = "snapload") na kartě `fw`."""
    ini, disk = fixture(base, 128 * 1024, fw, 0x42)
    with ini.open("a", encoding="utf-8") as out:
        out.write("[RAMDISK]\nmr1r18_pluged = 1\nmr1r18_type = SRAM\nmr1r18_size = 1M\n")
    emu = PipeEmu(exe, base, ini)
    try:
        emu.call("pause")
        check(ramdisk_head(emu, 1) == b"B", f"{mode} fixture: card image is mounted")
        write_byte(emu, 0x5A)
        check(ramdisk_head(emu, 1) == b"\x5a" and disk.read_bytes()[0] == 0x42,
              f"{mode} fixture: 5Ah only in memory")
        if mode == "remount":
            card = Card(emu)
            card.cmd(0x10, b"\x04/RD.MZR\r")
            status = card.status()
            check(status[0] & 0xC0 == 0, f"remount: MOUNT 4 failed, status {bytes(status).hex()}")
            ram, sd = ramdisk_head(emu, 1)[0], disk.read_bytes()[0]
            check(ram == 0x5A, f"remount: RAM after MOUNT 4 = {ram:02X}h, expected 5Ah")
            check(sd == 0x5A, f"remount: SD after MOUNT 4 = {sd:02X}h, expected 5Ah")
        elif mode == "snapload":
            snap = save(emu)
            parked = disk.with_suffix(".offline")
            disk.rename(parked)
            try:
                first = emu.call("periph_detach", {"kind": "unicard"})
            finally:
                parked.rename(disk)
            check(first.get("changed") is True, f"snapload: detach disconnects the card ({first})")
            emu.call("snapshot_load_buffer", snap)
            emu.call("run", {"frames": 130})
            sd = disk.read_bytes()[0]
            check(sd == 0x5A, f"snapload: SD after the snapshot load and 130 frames = {sd:02X}h, expected 5Ah")
            banks = _ramdisk_banks(emu)
            check(banks == 2, f"snapload: card image (2 banks) stays mounted after the write-back, visible {banks}")
            again = emu.call("periph_detach", {"kind": "unicard"})
            check(again.get("changed") is True, f"snapload: the card restored by the snapshot stays connected ({again})")
            check(_ramdisk_banks(emu) == 16, "snapload: user MZ-1R18 returns after detaching the restored card")
        else:
            parked = disk.with_suffix(".offline")
            disk.rename(parked)
            try:
                first = emu.call("periph_detach", {"kind": "unicard"})
            finally:
                parked.rename(disk)
            check(first.get("changed") is True, f"detach: first detach disconnects the card ({first})")
            emu.call("run", {"frames": 130})
            sd = disk.read_bytes()[0]
            check(sd == 0x5A, f"detach: SD after the image returned and 130 frames = {sd:02X}h, expected 5Ah")
            banks = _ramdisk_banks(emu)
            check(banks == 16, f"detach: user MZ-1R18 expected 16 banks, visible {banks}")
            second = emu.call("periph_detach", {"kind": "unicard"})
            check(second.get("changed") is False, f"detach: second detach changes nothing ({second})")
            check(_ramdisk_banks(emu) == 16, "detach: user MZ-1R18 stays after the second detach")
    finally:
        emu.close()
    after = disk.read_bytes()[0]
    check(after == 0x5A, f"{mode}: SD after exit = {after:02X}h, expected 5Ah")


#: Případy MOUNT 4 a odpojení: jméno -> (režim, firmware, binárka).
MOUNT_CASES = {
    "remount37": ("remount", "uc3-0.37", "mz800emu"),
    "remount26": ("remount", "uc3-0.26", "mz1500emu"),
    "detach37": ("detach", "uc3-0.37", "mz800emu"),
    "detach26": ("detach", "uc3-0.26", "mz1500emu"),
    "snapload37": ("snapload", "uc3-0.37", "mz800emu"),
    "snapload26": ("snapload", "uc3-0.26", "mz1500emu"),
}


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    case = sys.argv[1] if len(sys.argv) > 1 else ""
    if case not in ("identity", "page", "retry") and case not in MOUNT_CASES:
        print("usage: test_unicard_ramdisk_media.py identity|page|retry|" + "|".join(MOUNT_CASES),
              file=sys.stderr)
        return 2
    if case in MOUNT_CASES:
        exe = _find_exe(MOUNT_CASES[case][2])
    else:
        exe = _find_exe("mz800emu" if case == "identity" else "mz1500emu")
    if exe is None:
        print("SKIP: emulator binary not found")
        return 77
    os.environ["MZ800EMU_UNICARD_NET"] = "offline"
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-rdmedia-") as td:
            if case in MOUNT_CASES:
                case_mount(exe.resolve(), Path(td), MOUNT_CASES[case][1], MOUNT_CASES[case][0])
            elif case == "identity":
                case_identity(exe.resolve(), Path(td))
            else:
                case_page(exe.resolve(), Path(td), retry=(case == "retry"))
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
