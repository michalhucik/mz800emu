#!/usr/bin/env python3
"""Quick Disk karty uc3-0.26 na MZ-1500 (E9c): druhá mechanika na 74h až 77h.

Firmware 0.26 (unicard-mk3b ``0b8374c``) má v sestavení ``MZ1500`` Quick Disk
karty na portech 74h až 77h (``emu_QD.c`` ř. 25-27, ``SW_EMU_QD``) vedle
vestavěné mechaniky MZ-1F11 na 0F4h až 0F7h. Porty registruje jen s obrazem
otevřeným podle ``/unicard/qd.cfg`` (``emu_QD_init`` ř. 194-285). Emulátor:
druhá mechanika (``qdisk_aux_*``) se stejným modelem Z80 SIO jako vestavěná,
obraz se zapisuje rovnou do souboru na SD.

Běh přes MCP pipe (vlastní INI, ``--no-save-ini``, dočasný kořen SD):

  1  s kartou a obrazem: motor (WR5 kanálu B), RR0 kanálu A má DCD, data A
     = první bajt obrazu, zápis (WR5 kanálu A s výstupem) A5h na pozici 1,
     vypnutí motoru: ``CARD.MZQ`` má na pozici 1 A5h; data B = 0FFh;
     vestavěná mechanika (``get_periph_qd``) beze změny;
  1b blok dat s XOR 0 (A5h, A5h) po resetu CRC dostane konec ``CRC`` a bez
     odeslaných dat se po resetu CRC nezapíše nic;
  2  snapshot uprostřed čtení: po ``snapshot_load`` čte 74h znovu týž bajt;
  3  bez karty (druhý běh, ``connected = 0``): 74h až 77h nikdo nedekóduje,
     IN A,(75h) vrátí ducha sběrnice jako nikým nedekódovaný port 71h;
  4  obraz QDF (``qd.cfg`` míří na ``/CARD.QDF``; rozšíření emulátoru,
     firmware karty QDF nezná, etapa E4b qd-lib): stopa za hlavičkou 16 B,
     data A = první bajt stopy, zápis (vysílač s RTS, A5h) skončí ve stopě
     blízko začátku, hlavička a délka souboru beze změny; snapshot
     uprostřed čtení jako v bodě 2.

Na kódu před E9c (``9a10c0bd``) selže bod 1: porty 74h až 77h byly volné.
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

# Obsah obrazu karty: rozlišitelné bajty (na formátu nezáleží, čte se SIO přímo)
_IMG = bytes([0xC3, 0x11, 0x22, 0x33, 0x44]) + bytes(range(0x40, 0x80))


def _find_exe():
    """Binárka mz1500emu (MZ_EMU, MZ_EMU_DIR, jinak kořen repa), jinak None."""
    env = os.environ.get("MZ_EMU")
    if env and Path(env).is_file() and "1500" in Path(env).name:
        return Path(env)
    base = Path(os.environ["MZ_EMU_DIR"]) if os.environ.get("MZ_EMU_DIR") else _REPO_ROOT
    for c in (base / "mz1500emu.exe", base / "mz1500emu"):
        if c.is_file():
            return c
    return None


def _run_prog(emu, code_hex, frames=2):
    """Nahraje program na 3000h, spustí ho a nechá běžet `frames` snímků."""
    emu.call("mem_write", {"addr": 0x3000, "data_hex": code_hex})
    emu.call("set_register", {"reg": "PC", "value": 0x3000})
    emu.call("run", {"frames": frames}, timeout=60)


def _ram(emu, addr, n):
    return base64.b64decode(emu.call("mem_read", {"addr": addr, "len": n})["data_b64"])


def _qd_main(emu):
    """Stav vestavěné mechaniky (jen pole, která se čtením 74h nemají změnit)."""
    st = emu.call("get_periph_qd")
    return {k: st.get(k) for k in ("available", "type", "status", "image_position", "out_crc16", "image_basename")}


def _start(exe, tmp, name, connected):
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\n"
                   f"connected = {connected}\nfirmware = uc3-0.26\nsd_root = {tmp / 'sd'}\n"
                   "runtime_check_on_connect = 0\n", encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini)
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    return emu


# motor zapnout: LD A,05h; OUT (77h),A; LD A,80h; OUT (77h),A
_MOTOR_ON = "3E05" "D377" "3E80" "D377"


def run(exe, tmp):
    sd = tmp / "sd"
    (sd / "unicard").mkdir(parents=True)
    (sd / "CARD.MZQ").write_bytes(_IMG)
    (sd / "unicard" / "qd.cfg").write_text("/CARD.MZQ", encoding="ascii")

    emu = _start(exe, tmp, "cfg1", 1)
    try:
        before = _qd_main(emu)
        # 1: DI; motor; IN A,(76h); LD (4000h),A; IN A,(74h); LD (4001h),A; IN A,(75h); LD (4002h),A;
        #    LD A,05h; OUT (76h),A; LD A,08h; OUT (76h),A; LD A,0A5h; OUT (74h),A;
        #    LD A,05h; OUT (77h),A; XOR A; OUT (77h),A; JR $
        _run_prog(emu, "F3" + _MOTOR_ON + "DB76" "320040" "DB74" "320140" "DB75" "320240"
                  "3E05" "D376" "3E08" "D376" "3EA5" "D374"
                  "3E05" "D377" "AF" "D377" "18FE")
        out = _ram(emu, 0x4000, 3)
        check(out[0] & 0x08, f"1 RR0 of channel A at 76h reports a disk (DCD) ({out[0]:02X}h)")
        check(out[1] == _IMG[0], f"1 data A at 74h reads the first byte of CARD.MZQ ({out[1]:02X}h)")
        check(out[2] == 0xFF, f"1 data B at 75h reads 0FFh ({out[2]:02X}h)")
        img = (sd / "CARD.MZQ").read_bytes()
        check(img[1] == 0xA5, f"1 the write through 74h is in CARD.MZQ at position 1 ({img[1]:02X}h)")
        check(img[0] == _IMG[0] and img[2:] == _IMG[2:], "1 the rest of CARD.MZQ is unchanged")
        check(_qd_main(emu) == before, f"1 the built-in drive at 0F4h is unchanged ({_qd_main(emu)} vs {before})")

        # 1b: motor; WR5 A = 0Ah (zapíše WR6 a WR7 = 00h 00h); WR0 A = reset CRC vysílače (80h);
        #     2x A5h; IN A,(77h) = "CRC"; reset CRC a znovu IN A,(77h) = nic; motor vypnout
        _run_prog(emu, "F3" + _MOTOR_ON + "3E05" "D376" "3E0A" "D376" "3E80" "D376" "3EA5" "D374" "D374"
                  "DB77" "3E80" "D376" "DB77"
                  "3E05" "D377" "AF" "D377" "18FE")
        img = (sd / "CARD.MZQ").read_bytes()
        check(img[:7] == b"\x00\x00\xA5\xA5CRC", f"1b a block with XOR 0 ends with CRC ({img[:7].hex()})")
        check(img[7:] == _IMG[7:], "1b nothing is written after the CRC reset without data")
        (sd / "CARD.MZQ").write_bytes(_IMG[:1] + b"\xA5" + _IMG[2:])

        # 2: motor, jeden bajt (pozice 0), snapshot, další bajt; po načtení snapshotu znovu týž
        _run_prog(emu, "F3" + _MOTOR_ON + "DB74" "320040" "18FE")
        snap = tmp / "qd74.mzs"
        emu.call("snapshot_save", {"path": str(snap), "description": "card QD at 74h"})
        _run_prog(emu, "F3" "DB74" "321040" "18FE")
        first = _ram(emu, 0x4010, 1)[0]
        check(first == 0xA5, f"2 the second byte is the one written in point 1 ({first:02X}h)")
        emu.call("snapshot_load", {"path": str(snap)})
        _run_prog(emu, "F3" "DB74" "321140" "18FE")
        again = _ram(emu, 0x4011, 1)[0]
        check(again == first, f"2 after snapshot_load 74h reads the same byte again ({again:02X}h)")
    finally:
        emu.close()

    # 4: obraz QDF jako stopa ve druhé mechanice
    trk = bytes([0x55, 0xAA]) * 40960
    (sd / "CARD.QDF").write_bytes(b"-QD format-" + bytes([0xFF] * 5) + trk)
    (sd / "unicard" / "qd.cfg").write_text("/CARD.QDF", encoding="ascii")
    emu = _start(exe, tmp, "cfg4", 1)
    try:
        # motor; IN A,(76h); LD (4000h),A; IN A,(74h); LD (4001h),A;
        # vysílač s RTS (WR5 A = 0Ah); A5h na 74h; motor vypnout; JR $
        _run_prog(emu, "F3" + _MOTOR_ON + "DB76" "320040" "DB74" "320140"
                  "3E05" "D376" "3E0A" "D376" "3EA5" "D374"
                  "3E05" "D377" "AF" "D377" "18FE")
        out = _ram(emu, 0x4000, 2)
        check(out[0] & 0x08, f"4 RR0 of channel A reports the QDF disk (DCD) ({out[0]:02X}h)")
        check(out[1] == trk[0], f"4 data A at 74h reads the first track byte of CARD.QDF ({out[1]:02X}h)")
        img = (sd / "CARD.QDF").read_bytes()
        check(len(img) == 16 + len(trk) and img[:16] == b"-QD format-" + bytes([0xFF] * 5),
              "4 CARD.QDF keeps its header and length")
        pos = img.find(b"\xA5", 16)
        check(17 <= pos < 16 + 64, f"4 the byte written through 74h is near the track start (offset {pos - 16})")

        # snapshot uprostřed čtení
        _run_prog(emu, "F3" + _MOTOR_ON + "DB74" "320040" "18FE")
        snap = tmp / "qd74qdf.mzs"
        emu.call("snapshot_save", {"path": str(snap), "description": "card QDF at 74h"})
        _run_prog(emu, "F3" "DB74" "321040" "18FE")
        first = _ram(emu, 0x4010, 1)[0]
        emu.call("snapshot_load", {"path": str(snap)})
        _run_prog(emu, "F3" "DB74" "321140" "18FE")
        again = _ram(emu, 0x4011, 1)[0]
        check(again == first, f"4 after snapshot_load 74h reads the same track byte again ({first:02X}h, {again:02X}h)")
    finally:
        emu.close()

    # 3: bez karty jsou 74h až 77h volné
    emu = _start(exe, tmp, "cfg2", 0)
    try:
        # DI; IN A,(75h); LD (4000h),A; IN A,(71h); LD (4001h),A; JR $
        _run_prog(emu, "F3" "DB75" "320040" "DB71" "320140" "18FE")
        out = _ram(emu, 0x4000, 2)
        check(out[0] != 0xFF, f"3 without the card 75h is not the card drive ({out[0]:02X}h)")
        check((out[0] ^ 0x75) == (out[1] ^ 0x71),
              f"3 without the card 75h is a bus ghost like port 71h ({out[0]:02X}h, {out[1]:02X}h)")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc26-qd74-") as td:
            run(exe, Path(td))
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
