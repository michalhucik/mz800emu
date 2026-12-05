#!/usr/bin/env python3
"""Záloha uživatelského MZ-1R18 po snapshotu s jiným stavem (E23b B1).

Nastavení: MZ-1R18 SRAM 1 MiB se zálohou `user.dat` (výplň 11h). Snapshoty
se pořídí v procesu s jiným nastavením a pomocnou zálohou `aux.dat`:
64 KiB, typ ROM, odpojený, 2 MiB (maska 1Fh v menu není: archiv 1 MiB se
upraví v `devices/ramdisk.xml`) a shodný stav SRAM 1 MiB. Pro každý se
spustí nový proces s nastavením uživatele, načte snapshot, program zapíše
bajt 6Ah na adresu 0 MZ-1R18 a proces skončí. Po ukončení:

  - jiný stav: záloha má délku 1 MiB a SHA-256 původního obsahu,
    událost `ramdisk.backup_detached` přišla s `detached` true;
  - shodný stav: záloha nese zápis (bajt 0 = 6Ah), událost nepřišla.

Případ `disconnected-settings` obrací směr: nastavení odpojené, snapshot
připojený (na 2ed3dd1f6 se záloha přepíše FFh). Na 2ed3dd1f6 selžou 64k,
2m a disconnected-settings (délka 64 KiB / 2 MiB, obsah FFh) a všude chybí
událost. Obnovení zápisu po změně nastavení zkouší C test
snapshot-ramdisk-backup (MCP nástroj pro nastavení RAM disku nemá).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import base64
import hashlib
import io
import re
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402
from test_unicard_ramdisk_snapshot import write_byte  # noqa: E402
from test_unicard_ramdisk_media import _find_exe, save  # noqa: E402

#: Délka a výplň zálohy uživatele.
USER_LEN, USER_FILL = 1024 * 1024, 0x11
#: Téma události.
TOPIC = "ramdisk.backup_detached"

#: Případy: jméno -> (nastavení připojené, INI snapshotu nebo None = odpojený, maska 2 MiB, očekávaný zápis).
CASES = {
    "64k": (True, ("SRAM", "64K"), False, False),
    "2m": (True, ("SRAM", "1M"), True, False),
    "rom": (True, ("ROM", "1M"), False, False),
    "disconnected": (True, None, False, False),
    "disconnected-settings": (False, ("SRAM", "1M"), False, False),
    "same": (True, ("SRAM", "1M"), False, True),
}


def ini_text(path, connected, rtype, size):
    """INI s MZ-1R18 (bez breakpointů a karty)."""
    return ("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
            f"[RAMDISK]\nmr1r18_pluged = {1 if connected else 0}\nmr1r18_type = {rtype}\n"
            f"mr1r18_size = {size}\nmr1r18_filepath = {path.as_posix()}\n")


def with_2m(buf):
    """Archiv snapshotu s maskou bank 1Fh (2 MiB) uživatelského MZ-1R18."""
    key = next(iter(buf))
    src = zipfile.ZipFile(io.BytesIO(base64.b64decode(buf[key])))
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as dst:
        for item in src.infolist():
            data = src.read(item.filename)
            if item.filename == "devices/ramdisk.xml":
                text, n = re.subn(r"<size( [^>]*)?>[^<]*</size>", r"<size\1>31</size>",data.decode("utf-8"), count=1)
                check(n == 1, "snapshot has the size of MZ-1R18")
                data = text.encode("utf-8")
            elif item.filename == "manifest.xml":
                # obsah se změnil; bez uloženého součtu ho čtečka nekontroluje
                text, n = re.subn(r"<checksum.*?</checksum>\s*", "", data.decode("utf-8"), flags=re.S)
                check(n == 1, "snapshot manifest holds one checksum")
                data = text.encode("utf-8")
            dst.writestr(item.filename, data)
    return {key: base64.b64encode(out.getvalue()).decode("ascii")}


def digest(data):
    """(délka, SHA-256) bajtů."""
    return len(data), hashlib.sha256(data).hexdigest()


def run_case(exe, tmp, name):
    """Jeden případ v adresáři `tmp`."""
    settings_on, snap_cfg, two_mb, writes = CASES[name]
    print(f"Case {name}")
    user, aux = tmp / "user.dat", tmp / "aux.dat"
    orig = bytes([USER_FILL]) * USER_LEN
    user.write_bytes(orig)
    aux.write_bytes(bytes([0x33]) * USER_LEN)

    # snapshot v procesu s nastavením snapshotu (pomocná záloha)
    snap_ini = tmp / "snap.ini"
    rtype, size = snap_cfg or ("SRAM", "1M")
    snap_ini.write_text(ini_text(aux, snap_cfg is not None, rtype, size), encoding="utf-8")
    emu = PipeEmu(exe, tmp, snap_ini)
    try:
        emu.call("pause")
        buf = save(emu)
    finally:
        emu.close()
    if two_mb:
        buf = with_2m(buf)

    ini = tmp / "user.ini"
    ini.write_text(ini_text(user, settings_on, "SRAM", "1M"), encoding="utf-8")
    emu = PipeEmu(exe, tmp, ini)
    try:
        emu.call("pause")
        emu.call("event_subscribe", {"topics": [TOPIC]})
        emu.call("snapshot_load_buffer", buf)
        write_byte(emu, 0x6A)
        events = [e for e in (emu.call("event_poll", {"timeout_ms": 0, "max_events": 100}).get("events") or [])
                  if e.get("topic") == TOPIC]
    finally:
        emu.close()

    want = bytes([0x6A]) + orig[1:] if writes else orig
    got = user.read_bytes()
    check(digest(got) == digest(want),
          f"{name}: backup after exit {len(got)} B, byte 0 {got[:1].hex()}h (expected {len(want)} B, "
          f"byte 0 {want[:1].hex()}h, SHA-256 {'equal' if got == want else 'differs'})")
    if writes:
        check(not events, f"{name}: no {TOPIC} event ({events})")
    else:
        d = (events[0].get("data") or {}) if events else {}
        check(len(events) == 1 and d.get("detached") is True
              and d.get("settings_connected") is settings_on and d.get("settings_size_kb") == 1024,
              f"{name}: one {TOPIC} event with detached true ({events})")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    names = sys.argv[1:] or list(CASES)
    if any(n not in CASES for n in names):
        print("usage: test_ramdisk_snapshot_backup.py [" + "|".join(CASES) + " ...]", file=sys.stderr)
        return 2
    failed = 0
    for name in names:
        with tempfile.TemporaryDirectory(prefix="mzt-rdsnapb-") as d:
            try:
                run_case(exe, Path(d), name)
            except TestFailure as e:
                print(f"FAIL: {e}")
                failed += 1
    print("PASS" if not failed else f"FAIL ({failed} of {len(names)} cases)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
