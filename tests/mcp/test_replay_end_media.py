#!/usr/bin/env python3
"""E2E test: ochrana vložených médií po konci přehrávání záznamu vstupů (mz800emu).

Po přehrávání zůstane stroj ve stavu z konce záznamu. Program, který pořád
dokola zapisuje na disketu, Quick Disk, disk IDE8 a disk GIDE, proto poběží dál
nad médii uživatele:

  1  po doběhnutí, zastavení i rozjetí jsou všechna čtyři média chráněná proti
     zápisu a zpráva i ``media_state`` to řeknou; program zapisuje dál, soubory
     uživatele se nezmění,
  2  načtení snapshotu ochranu nezruší, reset ano; program puštěný po
     resetu pak zapíše na všechna média,
  3  další přehrávání, které selže v přípravě médií, ochranu nechá; bez
     předchozího přehrávání ji nezapne,
  4  při přehrávání se vložení a vysunutí média i připojení zařízení odmítne,
  5  INI se po celou dobu nezmění,
  6  záznam pořízený hned po přehrávání: reset uprostřed ochranu nezruší
     a záznam se přehraje bez rozjetí.

Každý proces běží izolovaně (dočasný ``--cfg-dir``, vlastní INI), obrazy jsou
v dočasném adresáři; zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import hashlib
import json
import os
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from gide_programs import (  # noqa: E402
    CMD_WRITE, COUNTER, LBA0, PROG, WBUF, make_image, mem_read, mem_write, prog_sector, refused, sector, slot,
    start_prog)
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_replay_media import _ini_values, make_dsk  # noqa: E402

#: Délka záznamu ve snímcích.
FRAMES = 40
#: Nejdelší čekání na konec přehrávání [ms].
WAIT_MS = 20000
#: Sloty médií a soubor obrazu ve složce profilu.
MEDIA = {"fdc0_fd0": "d.dsk", "qd": "d.mzq", "ide8": "h.img", "gide0": "g.img"}
#: Text o ochraně ve zprávě o konci přehrávání.
PROTECTED = "the disks are write-protected until you reset the machine"
#: Klíče INI médií.
KEYS = [("FDC", "wd279x_fdd0_dskpath"), ("FDC", "wd279x_fdd0_readonly"), ("QDISK", "mz1f11_std_filepath"),
        ("QDISK", "mz1f11_write_protected"), ("IDE8", "hdd0_filepath"), ("GIDE", "hdd0_filepath"),
        ("GIDE", "hdd0_readonly")]


def out(*pairs):
    """LD A,n; OUT (port),A pro každou dvojici (port, hodnota)."""
    return bytes(b for port, value in pairs for b in (0x3E, value, 0xD3, port))


def fdd_write():
    """WRITE SECTOR stopy 0, sektoru 1 mechaniky 0; data = doplněk čítače (sběrnice FDC je invertovaná).

    Výběr mechaniky s motorem, strana 0, stopa 0, sektor 1, příkaz A0h, pak
        loop: IN A,(0D8h); CPL; RRCA; JR NC,done   ; BUSY = 0: hotovo nebo odmítnuto
              RRCA; JR NC,loop                     ; DRQ = 0: čekat
              LD A,(COUNTER); OUT (0DBh),A; JR loop
        done:
    """
    body = bytes([0xDB, 0xD8, 0x2F, 0x0F, 0x30, 0x0A, 0x0F, 0x30, 0xF7,
                  0x3A, COUNTER & 0xFF, COUNTER >> 8, 0xD3, 0xDB, 0x18, 0xF0])
    return out((0xDC, 0x84), (0xDD, 0), (0xD9, 0xFF), (0xDA, 0xFE), (0xD8, 0x5F)) + body


def qd_write():
    """Motor, vysílač kanálu A s RTS (zapíše dva znaky synchronizace), 16 bajtů čítače za ně, vysílač a motor vypnout."""
    loop = bytes([0x06, 16, 0x3A, COUNTER & 0xFF, COUNTER >> 8, 0xD3, 0xF4, 0x10, 0xFC])
    return (out((0xF7, 5), (0xF7, 0x80), (0xF6, 5), (0xF6, 0x0A)) + loop
            + out((0xF6, 5), (0xF6, 0), (0xF7, 5), (0xF7, 0)))


def ide8_write():
    """Osmibitový zápis LBA sektoru 5 z 5000h (2x OTIR)."""
    return (out((0x7E, LBA0), (0x79, 1), (0x7F, 0xEF), (0x7A, 1), (0x7B, 5), (0x7C, 0), (0x7D, 0), (0x7F, CMD_WRITE))
            + bytes([0x21, WBUF & 0xFF, WBUF >> 8, 0x01, 0x78, 0x00, 0xED, 0xB3, 0xED, 0xB3]))


def program():
    """Nekonečná smyčka: zvýší čítač (první bajt dat) a zapíše na všechna čtyři média."""
    body = bytes([0x21, COUNTER & 0xFF, COUNTER >> 8, 0x34, 0x7E, 0x32, WBUF & 0xFF, WBUF >> 8])
    body += fdd_write() + qd_write() + ide8_write() + prog_sector(0x80, LBA0, 5, CMD_WRITE)[1:-2]
    return b"\xF3" + body + bytes([0xC3, (PROG + 1) & 0xFF, (PROG + 1) >> 8])


def start(exe, tmp, name):
    """Emulátor s vloženými čtyřmi obrazy; vrátí (emulátor, soubory podle slotu, INI)."""
    home = tmp / name
    home.mkdir()
    files = {s: home / f for s, f in MEDIA.items()}
    make_dsk(files["fdc0_fd0"])
    files["qd"].write_bytes(bytes(81920))
    make_image(files["ide8"], 3)
    make_image(files["gide0"], 4)
    ini = home / "t.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n", encoding="utf-8")
    emu = PipeEmu(exe, home, ini, save_ini=True)
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    emu.call("periph_attach", {"kind": "gide"})
    for s, f in files.items():
        emu.call("media_insert", {"slot": s, "path": f.as_posix()})
    return emu, files, ini


def start_writer(emu):
    """Pustí zapisující program od začátku."""
    mem_write(emu, WBUF, sector(0x33, 0))
    start_prog(emu, program())


def counter(emu):
    """Počet průchodů programu (mod 256)."""
    return mem_read(emu, COUNTER, 1)[0]


def record(exe, tmp):
    """Nahraje program; záznam skutečně zapisoval na všechna média."""
    rec = tmp / "writer.mzr"
    emu, files, _ = start(exe, tmp, "rec")
    before = {s: f.read_bytes() for s, f in files.items()}
    try:
        start_writer(emu)
        emu.call("replay_record_start", {"path": str(rec), "hash_interval": 1})
        emu.call("run", {"frames": FRAMES}, timeout=60)
        st = emu.call("replay_record_stop", timeout=60)
        check(st.get("outcome") == "recorded", f"recorded ({st.get('outcome_message')})")
        for s in files:
            emu.call("media_eject", {"slot": s})
        for s, f in files.items():
            check(f.read_bytes() != before[s], f"the recorded program writes to {s}")
    finally:
        emu.close()
    return rec


def edited(rec, name, edit):
    """Kopie záznamu, ve které ``edit(jméno, data)`` vrátí nový obsah položky."""
    path = rec.with_name(name)
    with zipfile.ZipFile(rec) as zi, zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as zo:
        for it in zi.infolist():
            zo.writestr(it.filename, edit(it.filename, zi.read(it.filename)))
    return path


def other_hashes(name, data):
    """Otisky od snímku 5 se změněným obsahem části ram: přehrávání se tam rozejde."""
    if name != "hashes.csv":
        return data
    rows = data.decode().splitlines()
    col = rows[0].split(",").index("ram")
    for i, row in enumerate(rows[1:], 1):
        cells = row.split(",")
        if int(cells[0]) >= 5:
            cells[col] = ("0" if cells[col][0] != "0" else "1") + cells[col][1:]
        rows[i] = ",".join(cells)
    return ("\n".join(rows) + "\n").encode()


def bad_disk(rec):
    """Úprava pro edited(): disk GIDE (nasazuje se poslední) není násobek sektoru, příprava médií selže."""
    other = bytes(1000)
    with zipfile.ZipFile(rec) as z:
        manifest = json.loads(z.read("manifest.json"))
    for m in manifest["media"]:
        if m["slot"] == "gide.0":
            m["size"], m["sha256"] = len(other), hashlib.sha256(other).hexdigest()
    new = {"media/gide.0.bin": other, "manifest.json": json.dumps(manifest).encode()}
    return lambda name, data: new.get(name, data)


def play(emu, rec, end):
    """Přehraje záznam do požadovaného konce; vrátí výsledek."""
    if end == "stopped":
        emu.call("replay_play", {"path": str(rec), "pause_after_load": True}, timeout=60)
        for s in MEDIA:
            refused(emu, "media_eject", {"slot": s}, f"4 media_eject {s} during playback", "replay")
        refused(emu, "media_insert", {"slot": "ide8", "path": slot(emu, "ide8")["path"]}, "4 media_insert during playback",
                "replay")
        refused(emu, "periph_detach", {"kind": "gide"}, "4 periph_detach during playback", "replay")
        emu.call("run", {"frames": 10}, timeout=60)
        emu.call("replay_play_stop")
    else:
        run = emu.call("get_state")["run_seq"] + 1
        emu.call("replay_play", {"path": str(rec)}, timeout=60)
        emu.call("wait_stop", {"run_seq": run, "timeout_ms": WAIT_MS}, timeout=40)
    emu.call("pause")
    return emu.call("replay_status")


def protected(emu, on, what):
    """Stav ochrany všech čtyř slotů v ``media_state``."""
    for s in MEDIA:
        got = slot(emu, s)
        check(got["inserted"] is True and got["ro"] is on and got["ro_until_reset"] is on, f"{what}: {s} ({got})")


def unchanged(emu, files, before, what):
    """Program po konci zapisuje dál, soubory uživatele zůstanou."""
    n = counter(emu)
    emu.call("run", {"frames": 10}, timeout=60)
    check(counter(emu) != n, f"{what}: the program goes on")
    check(all(f.read_bytes() == before[s] for s, f in files.items()), f"{what}: the files are unchanged")


def record_again(emu, tmp, files, before):
    """Bod 6: nový záznam nad chráněnými médii s resetem uprostřed a jeho přehrání."""
    rec = {"path": (tmp / "again.mzr").as_posix()}
    emu.call("run", {"frames": 1}, timeout=60)
    emu.call("replay_record_start", dict(rec, hash_interval=1))
    emu.call("run", {"frames": 10}, timeout=60)
    emu.call("reset")
    emu.call("run", {"frames": 10}, timeout=60)
    start_writer(emu)
    emu.call("run", {"frames": 20}, timeout=60)
    protected(emu, True, "6 a reset while recording")
    st = emu.call("replay_record_stop", timeout=60)
    check(st.get("outcome") == "recorded", f"6 recorded after a playback ({st.get('outcome_message')})")
    protected(emu, True, "6 the recording ended")
    unchanged(emu, files, before, "6 recorded after a playback")
    st = play(emu, rec["path"], "ended")
    check(st["outcome"] == "ended" and st.get("deviated") is False, f"6 it plays without a difference ({st['outcome_message']})")
    protected(emu, True, "6 played")


def case(exe, tmp, recs, end):
    """Body 1 až 6 pro jeden druh konce."""
    emu, files, ini = start(exe, tmp, end)
    before = {s: f.read_bytes() for s, f in files.items()}
    try:
        protected(emu, False, f"1 {end}: before playback")
        if end == "ended":
            start_writer(emu)
            err = refused(emu, "replay_play", {"path": str(recs["bad_media"])}, "3 a bad disk image in the recording", "slot gide.0")
            check(PROTECTED not in err, "3 a failed preparation without a previous playback protects nothing")
            protected(emu, False, "3 failed preparation")
        st = play(emu, recs[end], end)
        check(st["outcome"] == end and PROTECTED in st["outcome_message"], f"1 {end}: {st['outcome']}: {st['outcome_message']}")
        protected(emu, True, f"1 {end}")
        unchanged(emu, files, before, f"1 {end}")

        snap = {"path": (tmp / f"{end}.mzs").as_posix()}
        emu.call("snapshot_save", snap)
        emu.call("snapshot_load", snap)
        protected(emu, True, f"2 {end}: after a snapshot load")
        refused(emu, "replay_play", {"path": str(recs["bad_media"])}, f"3 {end}: the next playback")
        protected(emu, True, f"3 {end}: after the next playback failed")
        unchanged(emu, files, before, f"3 {end}")
        if end == "ended":
            record_again(emu, tmp, files, before)

        emu.call("reset")
        protected(emu, False, f"2 {end}: after reset")
        start_writer(emu)
        emu.call("run", {"frames": 10}, timeout=60)
    finally:
        emu.close()
    for s, f in files.items():  # disketa a Quick Disk se uloží při ukončení
        check(f.read_bytes() != before[s], f"2 {end}: after reset the program writes to {s}")
    want = [files["fdc0_fd0"].as_posix(), "0", files["qd"].as_posix(), "0", files["ide8"].as_posix(),
            files["gide0"].as_posix(), "0"]
    got = [str(v) for v in _ini_values(ini, KEYS)]
    check(got == want, f"5 {end}: the INI keeps the media ({got})")


def main():
    """Nahraje záznam a projde druhy konce, každý ve vlastním procesu."""
    emu_test_proc.install(deadline_s=280)
    exe = _find_exe()
    tmp = Path(tempfile.mkdtemp(prefix="mz_replay_end_"))
    (tmp / "temp").mkdir()
    for var in ("TEMP", "TMP", "TMPDIR"):  # dočasné soubory emulátoru mimo souběžné testy
        os.environ[var] = str(tmp / "temp")
    try:
        rec = record(exe, tmp)
        recs = {"ended": rec, "stopped": rec, "desync": edited(rec, "desync.mzr", other_hashes),
                "bad_media": edited(rec, "bad_media.mzr", bad_disk(rec))}
        for end in ("ended", "stopped", "desync"):
            case(exe, tmp, recs, end)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    finally:
        emu_test_proc.rmtree_retry(tmp)
    print("PASS: the media are write-protected after every end of a playback until reset")
    return 0


if __name__ == "__main__":
    sys.exit(main())
