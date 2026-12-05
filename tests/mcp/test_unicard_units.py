#!/usr/bin/env python3
"""Jednotky karty Unicard uc3-0.37 v zařízeních emulátoru (E4b).

Firmware 0.37 při zapnutí připojí jednotky podle souborů `/unicard/*.cfg`
(unicard-mk3b `2feaff1`: `emu_FDC_Init`, `emu_QD_init`, `emu_RAMDISC_init`).
Emulátor obrazy karty vkládá do svých zařízení (R4): `fd0.cfg` do mechaniky
řadiče, který karta spravuje, `qd.cfg` do Quick Disku, `ramdisc.cfg` jako
RAM disk MZ-1R18. Uživatel má v INI vlastní obrazy (DSK v mechanice 0,
MZQ v MZ-1F11, záložní soubor MZ-1R18).

Jeden proces přes MCP pipe (vlastní INI se zápisem při ukončení, dočasný kořen SD):

  1  start s kartou: mechanika fdc0_fd0 má A.DSK ze SD, Quick Disk typ unicard
     s Q.MZQ, RAM disk má obsah RD.MZR (128 KB, maska bank 1);
  2b zápis MZ do RAM disku karty je v RD.MZR po 1 s (50 snímků) klidu, dřív ne
     (E4b-3, firmware rdc_timeout), bez odpojení karty; reset MZ zapíše změny hned
     (emu_RAMDISC_reset);
  2  `periph_detach unicard`: mechanika má zase DSK uživatele, Quick Disk je
     MZ-1F11 s obrazem uživatele, RAM disk má obsah záložního souboru
     uživatele; zápisy MZ do RAM disku karty jsou v RD.MZR;
  3  `periph_attach unicard`: obrazy karty znovu;
  4  `qd.cfg` přepsaný na Q2.MZQ a reset MZ: Quick Disk má Q2.MZQ (emu_QD_init
     při každém resetu);
  5  po ukončení INI drží obrazy uživatele (fdd0, Quick Disk, MZ-1R18), ne obrazy karty.

Běží s ``boot_srom = 1`` (E18, zavádění zavaděčem SROM jako skutečná karta).
Na kódu před E4b selže bod 1 (zařízení emulátoru obrazy karty neměla).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_replay_media import make_dsk  # noqa: E402

#: Velikost prázdného obrazu MZQ (QDISK_FORMAT_SIZE, test_cli_qd.py).
MZQ_SIZE = 82958


def ini_value(ini, section, key):
    """Hodnota klíče v INI (None = není)."""
    cur = None
    for line in ini.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line.startswith("[") and line.endswith("]"):
            cur = line[1:-1]
        elif cur == section and "=" in line:
            k, v = line.split("=", 1)
            if k.strip() == key:
                return v.strip()
    return None


def slots(emu):
    """Sloty médií podle jména."""
    return {s["slot"]: s for s in emu.call("media_state")["slots"]}


def ramdisk_head(emu, n=16):
    """Prvních n bajtů RAM disku MZ-1R18 (oblast regions_list)."""
    regs = emu.call("regions_list").get("regions", [])
    rd = next((r for r in regs if r.get("name", "").startswith("Ramdisk STD bank 0x00")), None)
    check(rd is not None, f"RAM disk region exists ({[r.get('name') for r in regs if 'disk' in r.get('name', '').lower()]})")
    r = emu.call("region_read", {"region_id": rd["id"], "offset": 0, "length": n})
    data = r.get("data_b64") or r.get("bytes_b64")
    return base64.b64decode(data) if data else bytes.fromhex(r.get("data_hex", ""))


def same(a, b):
    """Stejná cesta (bez ohledu na oddělovače a velikost písmen na Windows)."""
    return Path(a).resolve().as_posix().lower() == Path(b).resolve().as_posix().lower()


def run(exe, tmp):
    sd = tmp / "sd"
    (sd / "unicard").mkdir(parents=True)
    make_dsk(sd / "A.DSK")
    (sd / "Q.MZQ").write_bytes(bytes(MZQ_SIZE))
    (sd / "Q2.MZQ").write_bytes(bytes(MZQ_SIZE))
    rd = bytes((i * 3 + 1) & 0xFF for i in range(128 * 1024))
    (sd / "RD.MZR").write_bytes(rd)
    (sd / "unicard" / "fd0.cfg").write_bytes(b"/A.DSK")
    (sd / "unicard" / "qd.cfg").write_bytes(b"/Q.MZQ")
    (sd / "unicard" / "ramdisc.cfg").write_bytes(b"/RD.MZR")
    (sd / "unicard" / "mzfloader.cfg").write_bytes(b"/unicard/x.mzf\r")

    user = tmp / "user"
    user.mkdir()
    make_dsk(user / "U.DSK")
    (user / "U.MZQ").write_bytes(bytes(MZQ_SIZE))
    cfg = tmp / "cfg"
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n"
                   f"[FDC]\nwd279x_fdd0_dskpath = {(user / 'U.DSK').as_posix()}\n"
                   f"[QDISK]\nmz1f11_type = STANDARD\nmz1f11_std_filepath = {(user / 'U.MZQ').as_posix()}\n"
                   "[RAMDISK]\nmr1r18_pluged = 1\nmr1r18_type = SRAM\nmr1r18_size = 1M\n"
                   "[UNICARD]\nconnected = 1\nfirmware = uc3-0.37\n"
                   f"sd_root = {sd.as_posix()}\nruntime_check_on_connect = 0\n"
                   # zavádění jako skutečná karta (E18): Quick Disk je mechanikou
                   # uživatele, obraz karty v ní INI nemění; bez volby je Quick
                   # Disk zavaděčem karty jako u ostatních firmwarů
                   "boot_srom = 1\n", encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini, save_ini=True)
    try:
        emu.call("pause")
        s = slots(emu)
        check(s["fdc0_fd0"]["inserted"] and same(s["fdc0_fd0"]["path"], sd / "A.DSK"),
              f"1 fdc0_fd0 has the card image A.DSK ({s['fdc0_fd0']['path']})")
        qd = emu.call("get_periph_qd")
        check(qd.get("type") == "unicard" and s["qd"]["inserted"] and same(s["qd"]["path"], sd / "Q.MZQ"),
              f"1 Quick Disk has the card image Q.MZQ ({qd.get('type')}, {s['qd']['path']})")
        check(ramdisk_head(emu) == rd[:16], "1 RAM disk MZ-1R18 holds RD.MZR")

        # zápis MZ do RAM disku karty: EBh adresa 0, EAh data
        emu.call("mem_write", {"addr": 0x3000, "data_hex": "F3" "AF" "D3EB" "3E5A" "D3EA" "18FE"})
        emu.call("set_register", {"reg": "PC", "value": 0x3000})
        emu.call("run", {"frames": 2})
        check(ramdisk_head(emu, 1) == b"\x5a", "2 the MZ wrote 5Ah to the card RAM disk")
        # E4b-3: zápis na SD po 1 s (50 snímků) klidu jako firmware (rdc_timeout), bez odpojení karty
        check((sd / "RD.MZR").read_bytes()[:1] != b"\x5a", "2b right after the write RD.MZR is unchanged")
        emu.call("run", {"frames": 40})
        check((sd / "RD.MZR").read_bytes()[:1] != b"\x5a", "2b after 42 frames of rest RD.MZR is still unchanged")
        emu.call("run", {"frames": 15})
        check((sd / "RD.MZR").read_bytes()[:1] == b"\x5a", "2b after 1 s of rest the write is in RD.MZR")
        check(len((sd / "RD.MZR").read_bytes()) == len(rd), "2b RD.MZR keeps its size")
        # reset MZ zapíše změny hned (emu_FS_reset -> emu_RAMDISC_reset)
        emu.call("mem_write", {"addr": 0x3000, "data_hex": "F3" "01EB00" "3E01" "ED79" "3E66" "D3EA" "18FE"})
        emu.call("set_register", {"reg": "PC", "value": 0x3000})
        emu.call("run", {"frames": 2})
        check((sd / "RD.MZR").read_bytes()[1:2] != b"\x66", "2c the second write is not on the SD card yet")
        emu.call("reset")
        check((sd / "RD.MZR").read_bytes()[1:2] == b"\x66", "2c an MZ reset writes the changes to the SD card at once")

        r = emu.call("periph_detach", {"kind": "unicard"})
        check(r.get("changed") is True, "2 periph_detach unicard")
        s = slots(emu)
        check(s["fdc0_fd0"]["inserted"] and same(s["fdc0_fd0"]["path"], user / "U.DSK"),
              f"2 fdc0_fd0 has the user image again ({s['fdc0_fd0']['path']})")
        qd = emu.call("get_periph_qd")
        check(qd.get("type") == "image" and same(s["qd"]["path"], user / "U.MZQ"),
              f"2 Quick Disk is MZ-1F11 with the user image ({qd.get('type')}, {s['qd']['path']})")
        check(ramdisk_head(emu, 1) != b"\x5a", "2 RAM disk MZ-1R18 is the user one again")
        check((sd / "RD.MZR").read_bytes()[:1] == b"\x5a", "2 the write went back into RD.MZR")

        r = emu.call("periph_attach", {"kind": "unicard"})
        check(r.get("changed") is True and r.get("type") == "uc3-0.37", "3 periph_attach unicard")
        s = slots(emu)
        check(same(s["fdc0_fd0"]["path"], sd / "A.DSK") and same(s["qd"]["path"], sd / "Q.MZQ")
              and ramdisk_head(emu, 1) == b"\x5a", "3 the card images are in the devices again")

        (sd / "unicard" / "qd.cfg").write_bytes(b"/Q2.MZQ")
        emu.call("reset")
        emu.call("run", {"frames": 2})
        s = slots(emu)
        check(same(s["qd"]["path"], sd / "Q2.MZQ"), f"4 after an MZ reset Quick Disk follows qd.cfg ({s['qd']['path']})")
    finally:
        emu.close()

    check(same(ini_value(ini, "FDC", "wd279x_fdd0_dskpath") or "", user / "U.DSK"),
          f"5 INI keeps the user DSK ({ini_value(ini, 'FDC', 'wd279x_fdd0_dskpath')})")
    check(ini_value(ini, "QDISK", "mz1f11_type") == "STANDARD",
          f"5 INI keeps the user Quick Disk type ({ini_value(ini, 'QDISK', 'mz1f11_type')})")
    check(same(ini_value(ini, "QDISK", "mz1f11_std_filepath") or "", user / "U.MZQ"),
          f"5 INI keeps the user MZQ ({ini_value(ini, 'QDISK', 'mz1f11_std_filepath')})")
    check(ini_value(ini, "RAMDISK", "mr1r18_size") == "1M" and ini_value(ini, "RAMDISK", "mr1r18_type") == "SRAM",
          f"5 INI keeps the user MZ-1R18 ({ini_value(ini, 'RAMDISK', 'mr1r18_type')}, {ini_value(ini, 'RAMDISK', 'mr1r18_size')})")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-units-") as td:
            run(_find_exe(), Path(td))
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
