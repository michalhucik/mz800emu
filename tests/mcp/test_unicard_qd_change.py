#!/usr/bin/env python3
"""Výměna obrazu Quick Disku karty po vypnutí motoru (E9d).

Firmware Unicard 0.26 (``0b8374c``) i 0.37 (``2feaff1``): při vypnutí motoru
(bit 7 WR5 kanálu B 1 -> 0, ``emu_QD.c`` ř. 487-490) nastaví odpočet
``CHANGE_TIME`` s (``QD_CHANGE`` v ``/unicard/unicard.cfg``, výchozí 3,
``main.c`` INI_init); zapnutí motoru ho zruší. Po uplynutí (``emu_QD_timeout``
jednou za snímek) ``emu_QD_reopen`` (ř. 287-331) ve jméně obrazu
``xxx_A.mzq`` / ``xxx-1.mzq`` zvýší znak před příponou a existuje-li soubor,
otevře ho; jinak znovu týž. Emulátor odpočítává snímky MZ (1 s = snímky MZ
za 1 s); volba ``[UNICARD] qd_auto_change = 0`` výměnu vypne.

Pro každý stroj (MZ-800 uc3-0.37 hlavní mechanika, MZ-1500 uc3-0.26 druhá
mechanika na 74h, MZ-700 uc3-0.26 hlavní mechanika) běh přes MCP pipe
s kartou připojenou až za běhu programu (IPL ROM Quick Disk nečte):

  1  motor zap., bajt 0 = strana A, motor vyp.; po 20 snímcích strana A
     (hlavní mechanika: ``get_periph_qd`` ``image_basename``); snapshot;
  2  po dalších 60 snímcích čte motor strana B;
  3  ``snapshot_load`` (odpočet ze snapshotu): hlavní mechanika zase A, po
     60 snímcích čte motor strana B (bez odpočtu ve stavu karty by zůstala A);
  4  další vypnutí motoru: soubor strany C není, karta znovu otevře B;
  5  druhý běh s ``qd_auto_change = 0``: po 80 snímcích čte motor stále A;
  6  (hlavní mechanika) záznam vstupů s výměnou uprostřed (program sám čte A,
     vypne motor, čeká asi 90 snímků a čte B) a přehrání v novém procesu
     nad kopií SD v jiném adresáři: konec bez rozjetí, stejný stav.

``unicard.cfg`` má ``QD_CHANGE = 1``: u 0.37 bez konce řádku (oprava 0.37
čte i poslední řádek), u 0.26 s CR LF (0.26 poslední řádek bez konce
nezpracuje). Na kódu před E9d (``6abfcdba``) selže bod 2 (obraz se neměnil).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí všechny binárky).
"""

import base64
import os
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402

_REPO_ROOT = Path(__file__).resolve().parents[2]

# (binárka, firmware, port dat A, jméno strany A, B, C, cfg s koncem řádku, hlavní mechanika)
_MACHINES = [
    ("mz800emu", "uc3-0.37", 0xF4, "GAME_A.MZQ", "GAME_B.MZQ", "GAME_C.MZQ", b"QD_CHANGE = 1", True),
    ("mz1500emu", "uc3-0.26", 0x74, "SIDE_A.MZQ", "SIDE_B.MZQ", "SIDE_C.MZQ", b"[MZ1500]\r\nQD_CHANGE=1\r\n", False),
    ("mz700emu-pal", "uc3-0.26", 0xF4, "DISK-1.MZQ", "DISK-2.MZQ", "DISK-3.MZQ", b"QD_CHANGE = 1 ; s\r\n", True),
]


def _find_exe(name):
    """Binárka podle jména (MZ_EMU_DIR, jinak kořen repa), jinak None."""
    base = Path(os.environ["MZ_EMU_DIR"]) if os.environ.get("MZ_EMU_DIR") else _REPO_ROOT
    for c in (base / f"{name}.exe", base / name):
        if c.is_file():
            return c
    return None


def _ram(emu, addr, n):
    return base64.b64decode(emu.call("mem_read", {"addr": addr, "len": n})["data_b64"])


def _prog(emu, code_hex, frames=2):
    """Nahraje program na 3000h, spustí ho a nechá běžet `frames` snímků."""
    emu.call("mem_write", {"addr": 0x3000, "data_hex": code_hex})
    emu.call("set_register", {"reg": "PC", "value": 0x3000})
    emu.call("run", {"frames": frames}, timeout=60)


def _read_side(emu, port, addr):
    """Motor zap., RR0 A, bajt dat A do `addr`, motor vyp.; vrátí bajt."""
    p = port
    on = f"3E05D3{p + 3:02X}3E80D3{p + 3:02X}"
    off = f"3E05D3{p + 3:02X}AFD3{p + 3:02X}"
    _prog(emu, "F3" + on + f"DB{p + 2:02X}" + f"DB{p:02X}" + f"32{addr & 0xFF:02X}{addr >> 8:02X}" + off + "18FE")
    return _ram(emu, addr, 1)[0]


def _basename(emu):
    return emu.call("get_periph_qd").get("image_basename") or ""


def _start(exe, tmp, name, fw, auto_change, sd=None):
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\n"
                   f"connected = 0\nfirmware = {fw}\nsd_root = {sd or tmp / 'sd'}\n"
                   f"runtime_check_on_connect = 0\nqd_auto_change = {auto_change}\n", encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini)
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    # program stojí ve smyčce s DI, karta se připojí až teď (IPL ROM QD nečte)
    _prog(emu, "F318FE", 1)
    r = emu.call("periph_attach", {"kind": "unicard"})
    check(r.get("type") == fw, f"{name}: periph_attach unicard gives {fw} ({r})")
    return emu


def _motor_read(port, addr):
    """Kód: motor zap., RR0 A, bajt dat A do `addr`, motor vyp."""
    p = port
    return (f"3E05D3{p + 3:02X}3E80D3{p + 3:02X}" f"DB{p + 2:02X}DB{p:02X}"
            f"32{addr & 0xFF:02X}{addr >> 8:02X}" f"3E05D3{p + 3:02X}AFD3{p + 3:02X}")


def _state(emu):
    """Stav pro porovnání: registry, SHA-256 RAM po 16 KB, jméno obrazu."""
    regs = emu.call("get_registers")
    ram = [emu.call("mem_read", {"addr": a, "len": 0x4000, "want_data": False}).get("sha256")
           for a in range(0, 0x10000, 0x4000)]
    return {"regs": regs, "ram": ram, "qd": _basename(emu)}


def replay_swap(exe, tmp, fw, port):
    """Bod 6: výměna strany uprostřed záznamu vstupů a přehrání nad jiným kořenem SD."""
    tag = exe.stem
    rec = tmp / "swap.mzr"
    # čtení A, motor vyp., 4 x 65536 x 26 T (asi 90 snímků), čtení B, JR $
    code = ("F3" + _motor_read(port, 0x4000) + "0604" "210000" "2B7CB520FB" "10F6"
            + _motor_read(port, 0x4001) + "18FE")
    emu = _start(exe, tmp, "rec6", fw, 1)
    try:
        emu.call("mem_write", {"addr": 0x3000, "data_hex": code})
        emu.call("set_register", {"reg": "PC", "value": 0x3000})
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 5,
                                              "description": "unicard qd change"})
        check(st.get("mode") == "recording", f"{tag} 6 recording started")
        emu.call("run", {"frames": 140}, timeout=60)
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"{tag} 6 recording saved ({st.get('outcome_message')})")
        got = _ram(emu, 0x4000, 2)
        check(got == bytes([0xA1, 0xB1]), f"{tag} 6 the program read side A, then side B ({got.hex()})")
        want = _state(emu)
    finally:
        emu.close()
    sd2 = tmp / "sd-play"
    shutil.copytree(tmp / "sd", sd2)
    emu = _start(exe, tmp, "play6", fw, 1, sd2)
    try:
        play_run = emu.call("get_state")["run_seq"] + 1
        st = emu.call("replay_play", {"path": str(rec)})
        check(st.get("mode") == "playing", f"{tag} 6 playback started ({st.get('outcome_message')})")
        w = emu.call("wait_stop", {"run_seq": play_run, "timeout_ms": 20000}, timeout=30)
        reason = (w.get("record") or {}).get("reason")
        st = emu.call("replay_status")
        check(reason == "replay_end" and st.get("outcome") == "ended" and st.get("deviated") is False,
              f"{tag} 6 playback ended without desync ({reason}: {st.get('outcome_message')})")
        got = _state(emu)
        check(got == want, f"{tag} 6 the state after playback equals the recording ({got['qd']} / {want['qd']})")
    finally:
        emu.close()


def run_machine(exe, tmp, fw, port, a, b, c, cfgtxt, main_drive):
    tag = exe.stem
    sd = tmp / "sd"
    (sd / "unicard").mkdir(parents=True)
    (sd / a).write_bytes(bytes([0xA1]) + bytes(range(0x20, 0x60)))
    (sd / b).write_bytes(bytes([0xB1]) + bytes(range(0x60, 0xA0)))
    (sd / "unicard" / "qd.cfg").write_bytes(b"/" + a.encode("ascii"))
    (sd / "unicard" / "unicard.cfg").write_bytes(cfgtxt)
    assert not (sd / c).exists()

    emu = _start(exe, tmp, "cfg1", fw, 1)
    try:
        if main_drive:
            check(_basename(emu) == a, f"{tag} 0 the card image {a} is in the Quick Disk ({_basename(emu)})")
        v = _read_side(emu, port, 0x4000)
        check(v == 0xA1, f"{tag} 1 the card drive reads side A ({v:02X}h)")
        emu.call("run", {"frames": 20})
        if main_drive:
            check(_basename(emu) == a, f"{tag} 1 20 frames after the motor stopped side A stays ({_basename(emu)})")
        snap = tmp / "mid.mzs"
        emu.call("snapshot_save", {"path": str(snap), "description": "QD change countdown"})
        emu.call("run", {"frames": 60})
        if main_drive:
            check(_basename(emu) == b, f"{tag} 2 after QD_CHANGE = 1 s the Quick Disk has {b} ({_basename(emu)})")
        v = _read_side(emu, port, 0x4001)
        check(v == 0xB1, f"{tag} 2 after QD_CHANGE = 1 s the card drive reads side B ({v:02X}h)")

        emu.call("snapshot_load", {"path": str(snap)})
        if main_drive:
            check(_basename(emu) == a, f"{tag} 3 snapshot_load puts side A back ({_basename(emu)})")
        emu.call("run", {"frames": 60})
        v = _read_side(emu, port, 0x4002)
        check(v == 0xB1, f"{tag} 3 the countdown from the snapshot changes to side B ({v:02X}h)")

        emu.call("run", {"frames": 80})
        v = _read_side(emu, port, 0x4003)
        check(v == 0xB1, f"{tag} 4 without {c} the card reopens side B ({v:02X}h)")
        if main_drive:
            check(_basename(emu) == b, f"{tag} 4 the Quick Disk keeps {b} ({_basename(emu)})")
        check(not (sd / c).exists(), f"{tag} 4 {c} was not created")
    finally:
        emu.close()

    emu = _start(exe, tmp, "cfg2", fw, 0)
    try:
        v = _read_side(emu, port, 0x4000)
        check(v == 0xA1, f"{tag} 5 with qd_auto_change = 0 the drive reads side A ({v:02X}h)")
        emu.call("run", {"frames": 80})
        v = _read_side(emu, port, 0x4001)
        check(v == 0xA1, f"{tag} 5 with qd_auto_change = 0 side A stays ({v:02X}h)")
        if main_drive:
            check(_basename(emu) == a, f"{tag} 5 the Quick Disk keeps {a} ({_basename(emu)})")
    finally:
        emu.close()

    if main_drive:
        replay_swap(exe, tmp, fw, port)


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    ran = 0
    try:
        for name, fw, port, a, b, c, cfgtxt, main_drive in _MACHINES:
            exe = _find_exe(name)
            if exe is None:
                print(f"SKIP {name}: binary not found")
                continue
            with tempfile.TemporaryDirectory(prefix=f"mz-uc-qdchg-{name}-") as td:
                run_machine(exe, Path(td), fw, port, a, b, c, cfgtxt, main_drive)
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
