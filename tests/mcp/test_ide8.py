#!/usr/bin/env python3
"""E2E test: disk IDE8 (porty 78h až 7Fh) z programu Z80 a jeho obraz v MCP.

Registry ATA leží od 78h stejně jako u karty GIDE od ``x8h``. Přečtením stavového
registru se chyba smaže, program proto uloží stav po příkazu i stav po přenosu.

  1  LBA sektor 0 a 5, zápis změní jen svůj sektor, neplatná adresa CHS nic
     nepřepíše, odpojený slave hlásí chybu,
  2  chybějící obraz z INI se při startu nezaloží a INI zůstane,
  3  obraz, do kterého zapisuje karta GIDE, se vloží jen pro čtení
     s ``warning``; zápis programu skončí chybou,
  4  snapshot s jiným vloženým obrazem disk odpojí a obraz nezmění,
  5  záznam vstupů s obrazem nad 64 MB začne s ``warning``; po zápisu
     programu přehrání projde až s kopií obrazu z doby startu.

Každý proces běží izolovaně (dočasný ``--cfg-dir``, vlastní INI), obrazy jsou
v dočasném adresáři. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import os
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from gide_programs import (  # noqa: E402
    CHS0, CMD_READ, CMD_WRITE, LBA0, LBA1, RBUF, RESULT, WBUF, image_bytes, image_sector, make_image, mem_read,
    mem_write, refused, run_prog, sector, slot)
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_gide import make_shared_dsk  # noqa: E402
from test_replay_media import _ini_values  # noqa: E402

#: Stavový registr: hotovo, data, zápis na chráněný disk, odpojený disk, neplatná adresa.
READY, DRQ, WRITE_PROTECTED, NO_DRIVE, BAD_ADDRESS = 0x40, 0x48, 0x61, 0x01, 0x41


def access(emu, devhead, sec, cmd):
    """Přenese jeden sektor; vrátí stav po příkazu a stav po přenosu 512 bajtů.

    DI; osmibitový přenos (OUT (79h),1; OUT (7Fh),0EFh); počet 1, sektor ``sec``,
    stopa 0; příkaz; IN A,(7Fh) do 4200h; 2x INIR nebo OTIR; IN A,(7Fh) do 4201h; JR $.
    """
    buf, op = (WBUF, 0xB3) if cmd == CMD_WRITE else (RBUF, 0xB2)
    prog = [0xF3]
    for port, value in ((0x7E, devhead), (0x79, 1), (0x7F, 0xEF), (0x7A, 1), (0x7B, sec), (0x7C, 0), (0x7D, 0), (0x7F, cmd)):
        prog += [0x3E, value, 0xD3, port]
    prog += [0xDB, 0x7F, 0x32, RESULT & 0xFF, RESULT >> 8]
    prog += [0x21, buf & 0xFF, buf >> 8, 0x01, 0x78, 0x00, 0xED, op, 0xED, op]
    prog += [0xDB, 0x7F, 0x32, (RESULT + 1) & 0xFF, RESULT >> 8, 0x18, 0xFE]
    run_prog(emu, bytes(prog))
    return tuple(mem_read(emu, RESULT, 2))


def start(exe, tmp, name, ini="", save_ini=False):
    """Emulátor v novém profilu se sekcemi ``ini``."""
    cfg = tmp / name
    cfg.mkdir()
    path = cfg / "t.ini"
    path.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n" + ini, encoding="utf-8")
    emu = PipeEmu(exe, cfg, path, save_ini=save_ini)
    emu.call("pause")
    return emu, path


def t1_addressing(exe, tmp):
    """Adresace a meze sektorů."""
    img = make_image(tmp / "t1.img", 3)
    emu, _ = start(exe, tmp, "t1")
    try:
        emu.call("media_insert", {"slot": "ide8", "path": img.as_posix()})
        for n in (0, 5):
            st = access(emu, LBA0, n, CMD_READ)
            check(st == (DRQ, READY) and mem_read(emu, RBUF, 512) == sector(3, n), f"1 LBA {n} reads sector {n} ({bytes(st).hex(' ')})")
        mem_write(emu, WBUF, sector(0x77, 0))
        st = access(emu, CHS0, 0, CMD_WRITE)
        check(st[0] == BAD_ADDRESS, f"1 CHS sector 0 is an error ({bytes(st).hex(' ')})")
        for cmd, name in ((CMD_READ, "read"), (CMD_WRITE, "write")):
            st = access(emu, LBA1, 0, cmd)
            check(st[0] == NO_DRIVE, f"1 {name} of a disconnected slave ends with an error ({bytes(st).hex(' ')})")
        check(img.read_bytes() == image_bytes(3), "1 the refused commands left the image unchanged")
        st = access(emu, LBA0, 0, CMD_WRITE)
        check(st == (DRQ, READY) and image_sector(img, 0) == sector(0x77, 0), f"1 LBA 0 writes sector 0 ({bytes(st).hex(' ')})")
        check(img.read_bytes()[512:] == image_bytes(3)[512:], "1 the other sectors are unchanged")
    finally:
        emu.close()


def t2_missing_image(exe, tmp):
    """Chybějící obraz z INI."""
    img = tmp / "missing.img"
    ini = f"[IDE8]\nhdd0_connected = 1\nhdd0_filepath = {img.as_posix()}\n"
    emu, path = start(exe, tmp, "t2", ini, save_ini=True)
    s = slot(emu, "ide8")
    emu.close()
    check(not s["inserted"], f"2 the disk is disconnected ({s})")
    check(not img.exists(), "2 the image was not created")
    saved = _ini_values(path, [("IDE8", "hdd0_connected"), ("IDE8", "hdd0_filepath")])
    check([str(v) for v in saved] == ["1", img.as_posix()], f"2 the INI keeps the disk ({saved})")


def t3_one_writer(exe, tmp):
    """Obraz zapisovaný kartou GIDE."""
    img = make_image(tmp / "t3.img", 5)
    emu, _ = start(exe, tmp, "t3")
    try:
        emu.call("periph_attach", {"kind": "gide"})
        emu.call("media_insert", {"slot": "gide0", "path": img.as_posix()})
        r = emu.call("media_insert", {"slot": "ide8", "path": img.as_posix()})
        check("read-only" in r.get("warning", ""), f"3 media_insert warns ({r.get('warning')})")
        check(slot(emu, "ide8")["ro"] is True, "3 media_state shows the protection")
        # opačně: disketa ze souboru, do kterého zapisuje disk IDE8
        dsk = make_shared_dsk(tmp / "t3.dsk")
        emu.call("media_insert", {"slot": "ide8", "path": dsk.as_posix()})
        r = emu.call("media_insert", {"slot": "fdc0_fd0", "path": dsk.as_posix()})
        check("Another medium already writes" in r.get("warning", "") and slot(emu, "fdc0_fd0")["ro"] is True,
              f"3 a floppy image written by the IDE8 disk: protected, with a warning ({r.get('warning')})")
        emu.call("media_eject", {"slot": "fdc0_fd0"})
        emu.call("media_insert", {"slot": "ide8", "path": img.as_posix()})
        mem_write(emu, WBUF, sector(0x77, 0))
        st = access(emu, LBA0, 2, CMD_WRITE)
        check(st[0] == WRITE_PROTECTED and img.read_bytes() == image_bytes(5), f"3 the write ends with an error ({bytes(st).hex(' ')})")
        check(access(emu, LBA0, 2, CMD_READ) == (DRQ, READY) and mem_read(emu, RBUF, 512) == sector(5, 2), "3 reading works")
    finally:
        emu.close()


def t4_snapshot(exe, tmp):
    """Snapshot uložený s jiným obrazem."""
    a, b = make_image(tmp / "t4a.img", 8), make_image(tmp / "t4b.img", 9)
    snap = tmp / "t4.mzs"
    emu, path = start(exe, tmp, "t4", save_ini=True)
    try:
        emu.call("media_insert", {"slot": "ide8", "path": a.as_posix()})
        emu.call("snapshot_save", {"path": snap.as_posix()})
        emu.call("snapshot_load", {"path": snap.as_posix()})
        check(slot(emu, "ide8")["inserted"], "4 the same image stays connected")
        emu.call("media_insert", {"slot": "ide8", "path": b.as_posix()})
        emu.call("snapshot_load", {"path": snap.as_posix()})
        check(not slot(emu, "ide8")["inserted"], "4 another image is disconnected")
        mem_write(emu, WBUF, sector(0x77, 0))
        access(emu, LBA0, 2, CMD_WRITE)  # bez připojeného disku není na sběrnici ani karta
        check(b.read_bytes() == image_bytes(9), "4 the write of the program does not reach it")
    finally:
        emu.close()
    saved = _ini_values(path, [("IDE8", "hdd0_connected"), ("IDE8", "hdd0_filepath")])
    check([str(v) for v in saved] == ["1", b.as_posix()], f"4 the INI keeps the disk ({saved})")


def play(emu, rec):
    """Přehraje záznam do konce; vrátí (outcome, zpráva)."""
    run = emu.call("get_state")["run_seq"] + 1
    emu.call("replay_play", {"path": rec.as_posix()}, timeout=60)
    emu.call("wait_stop", {"run_seq": run, "timeout_ms": 20000}, timeout=40)
    s = emu.call("replay_status")
    return s["outcome"], s["outcome_message"]


def t5_large_recording(exe, tmp):
    """Záznam s obrazem nad limitem uložených médií."""
    img, copy, rec = tmp / "t5.img", tmp / "t5-copy.img", tmp / "t5.mzr"
    with open(img, "wb") as f:
        f.truncate(64 * 1024 * 1024 + 512)
    shutil.copyfile(img, copy)
    emu, _ = start(exe, tmp, "t5")
    try:
        emu.call("media_insert", {"slot": "ide8", "path": img.as_posix()})
        mem_write(emu, WBUF, sector(0x77, 0))
        r = emu.call("replay_record_start", {"path": rec.as_posix(), "hash_interval": 1}, timeout=60)
        check("IDE8 HDD0" in r.get("warning", "") and "copy the file" in r["warning"], f"5 warning ({r.get('warning')})")
        emu.call("run", {"frames": 3}, timeout=60)
        st = emu.call("replay_record_stop", timeout=60)
        check(st["outcome"] == "recorded", f"5 recorded ({st['outcome_message']})")
        check(access(emu, LBA0, 2, CMD_WRITE) == (DRQ, READY), "5 the program wrote to the disk")
        refused(emu, "replay_play", {"path": rec.as_posix()}, "5 playback with the changed image", "differs")
        emu.call("media_insert", {"slot": "ide8", "path": copy.as_posix()})
        got = play(emu, rec)
        check(got[0] == "ended", f"5 playback with the copy ({got})")
    finally:
        emu.close()


def main():
    """Spustí scénáře, každý ve vlastním procesu emulátoru."""
    emu_test_proc.install(deadline_s=170)
    exe = _find_exe()
    tmp = Path(tempfile.mkdtemp(prefix="mz_ide8_"))
    (tmp / "temp").mkdir()
    for var in ("TEMP", "TMP", "TMPDIR"):  # dočasné soubory emulátoru mimo souběžné testy
        os.environ[var] = str(tmp / "temp")
    try:
        for case in (t1_addressing, t2_missing_image, t3_one_writer, t4_snapshot, t5_large_recording):
            case(exe, tmp)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    finally:
        emu_test_proc.rmtree_retry(tmp)
    print("PASS: IDE8 disk from a Z80 program, its image, snapshots and input recording")
    return 0


if __name__ == "__main__":
    sys.exit(main())
