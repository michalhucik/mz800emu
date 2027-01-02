#!/usr/bin/env python3
"""E2E test obrazu Quick Disku ve formátu QDF na MZ-1500: zavedení ze stopy a ochrana proti zápisu (MCP pipe).

Test si sám vyrobí obraz QDF z vlastního krátkého programu ve strojovém kódu
(žádná cizí data):

  hlavička 16 B ("-QD format-" a pět bajtů 0FFh), pak proud disku 81920 B:
  mezera z nul, bloky oddělené mezerami z nul; každý blok = 10 bajtů 16h,
  značka 0A5h, obsah, CRC-16/ARC (polynom 8005h zrcadlově 0A001h, počátek 0,
  od značky po poslední bajt obsahu, nižší bajt napřed) a 6 bajtů 16h.
  Bloky: počet bloků (2), hlavička souboru 64 B (příznak 00h), tělo (příznak 05h).

  0  chybné obrazy QDF se nevloží a mechanika po nich nehlásí ochranu ani
     vložený obraz: soubor větší než mez QDISK_QDF_MAX_FILE_SIZE v qdisk.c (platný
     obraz níže doplněný nulami na 16 + 4 x 82958 + 1 B) a soubor bez stopy
     (jen hlavička 16 B)
  1  obraz se vloží přes MCP media_insert (slot qd, bez žádosti o ochranu);
     od etapy E4b qd-lib je QDF stopa a zapisovatelný (get_periph_qd)
  2  reset, v nabídce IPL klávesa Q: program se zavede ze stopy a běží
     (značka 5Ah na 3000h, PC ve smyčce programu); čas stopy na MZ-1500
     vychází z jiného taktu GDG než na MZ-800
  3  obraz se vloží znovu s ochranou (``ro``); vlastní strojový kód zkusí
     zapsat na disk přes SIO (motor, vysílač, data na port 0F4h); RR0
     kanálu A hlásí ochranu (CTS = 0) a soubor .qdf je po ukončení
     emulátoru bajtově beze změny

Proces běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se jen
vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz1500emu).
"""

import base64
import hashlib
import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402

#: Adresa zavedení a spuštění programu a adresa značky.
_LOAD = 0x1200
_MARK_ADDR = 0x3000
_MARK = 0x5A
#: Program: LD A,5Ah; LD (3000h),A; JR $.
_PROG = bytes([0x3E, _MARK, 0x32, _MARK_ADDR & 0xFF, _MARK_ADDR >> 8, 0x18, 0xFE])
#: Adresa smyčky JR $ v zavedeném programu.
_LOOP = _LOAD + 5
#: Mez velikosti souboru QDF: 16 + 4 x QDISK_FORMAT_SIZE (QDISK_QDF_MAX_FILE_SIZE v qdisk.c).
_QDF_MAX = 16 + 4 * 82958
#: Program pokusu o zápis přes SIO Quick Disku (porty 0F4h až 0F7h).
_WR_CODE = 0x2000
_WR_RES = 0x3010


def crc16_arc(data):
    """CRC-16/ARC: polynom 0A001h (zrcadlený 8005h), počátek 0, bez inverze."""
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def qdf_block(content):
    """Blok QDF: 10 x 16h, 0A5h, obsah, CRC (LE) a 6 x 16h."""
    body = bytes([0xA5]) + content
    crc = crc16_arc(body)
    return bytes([0x16] * 10) + body + bytes([crc & 0xFF, crc >> 8]) + bytes([0x16] * 6)


def make_qdf():
    """Sestaví obraz QDF s jedním souborem typu OBJ (81936 B)."""
    name = b"QDFTEST\r".ljust(17, b"\r")
    hdr = bytearray(64)
    hdr[0] = 0x01                                   # OBJ
    hdr[1:18] = name
    size = len(_PROG)
    hdr[20:22] = bytes([size & 0xFF, size >> 8])
    hdr[22:24] = bytes([_LOAD & 0xFF, _LOAD >> 8])
    hdr[24:26] = bytes([_LOAD & 0xFF, _LOAD >> 8])
    stream = bytearray(4826)
    stream += qdf_block(bytes([0x02]))              # počet bloků
    stream += bytes(2800)
    stream += qdf_block(bytes([0x00, 64, 0]) + bytes(hdr))
    stream += bytes(260)
    stream += qdf_block(bytes([0x05, size & 0xFF, size >> 8]) + _PROG)
    stream += bytes(81920 - len(stream))
    return b"-QD format-" + bytes([0xFF] * 5) + bytes(stream)


def _write_attempt_code():
    """Strojový kód: motor, vysílač kanálu A s RTS (Write Gate), 16 bajtů na disk, RR0 kanálu A do _WR_RES."""
    c = bytearray([0xF3])                           # DI
    for port, vals in ((0xF7, (0x05, 0x80)),        # kanál B WR5: motor
                       (0xF6, (0x05, 0x0A))):       # kanál A WR5: vysílač a RTS
        for v in vals:
            c += bytes([0x3E, v, 0xD3, port])
    c += bytes([0x06, 16, 0x3E, 0xEE, 0xD3, 0xF4, 0x10, 0xFA])  # LD B,16; LD A,0EEh; OUT (0F4h),A; DJNZ
    c += bytes([0xDB, 0xF6, 0x32, _WR_RES & 0xFF, _WR_RES >> 8])  # IN A,(0F6h): RR0 kanálu A
    c += bytes([0x3E, 0x05, 0xD3, 0xF7, 0x3E, 0x00, 0xD3, 0xF7])  # motor vypnout
    end = _WR_CODE + len(c)
    c += bytes([0x18, 0xFE])
    return bytes(c), end


def _call_result(emu, cmd, data):
    """Pošle request a vrátí (success, data nebo error) - neúspěch nevyhazuje."""
    emu.rid += 1
    rid = emu.rid
    req = {"type": "request", "req_id": rid, "cmd": cmd, "data": data}
    emu.proc.stdin.write(json.dumps(req) + "\n")
    emu.proc.stdin.flush()
    resp = emu._read(30.0, lambda m: m.get("type") == "response" and m.get("req_id") == rid)
    if resp is None:
        raise TestFailure(f"no response to {cmd}")
    return bool(resp.get("success")), (resp.get("data") if resp.get("success") else resp.get("error"))


def run(exe):
    """Všechny kroky testu. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="mz1500_qdf_"))
    emu = None
    ok = False
    fails = []

    def chk(cond, what):
        print(f"  {'PASS' if cond else 'FAIL'}: {what}")
        if not cond:
            fails.append(what)

    try:
        img = tmp / "qdftest.qdf"
        data = make_qdf()
        img.write_bytes(data)
        before = hashlib.sha256(data).hexdigest()
        check(crc16_arc(bytes([0xA5, 0x04])) == 0x937A, "CRC-16/ARC of A5 04 is 937Ah (reference value)")
        emu = PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})

        # 0 - chybné obrazy QDF: příliš velký a bez stopy
        # MZ-1500 can start with the built-in MZF loader in the drive.
        emu.call("media_eject", {"slot": "qd"})
        big = tmp / "toolarge.qdf"
        good = make_qdf()
        big.write_bytes(good + bytes(_QDF_MAX + 1 - len(good)))   # platné bloky, jen dlouhý
        empty = tmp / "notrack.qdf"
        empty.write_bytes(b"-QD format-" + bytes([0xFF] * 5))
        for path, what in ((big, f"QDF larger than {_QDF_MAX} B"), (empty, "QDF without a track")):
            okr, res = _call_result(emu, "media_insert",
                                    {"slot": "qd", "path": str(path).replace("\\", "/"), "ro": False})
            qd = emu.call("get_periph_qd")
            print(f"  {what}: media_insert success {okr} ({res}); status {qd.get('status')} "
                  f"readonly {qd.get('readonly')} fs {qd.get('fs_readonly')} "
                  f"storage {qd.get('storage_mode')} name '{qd.get('image_basename')}'")
            chk(not okr, f"{what} is refused by media_insert")
            chk(qd.get("status", 0) & 1 == 0 and not qd.get("image_basename"),
                f"{what}: no image is inserted")
            chk(qd.get("readonly") is False and qd.get("fs_readonly") is False
                and qd.get("storage_mode") == 0,
                f"{what}: no write protection and default storage mode left behind")

        # 1 - vložení
        emu.call("media_insert", {"slot": "qd", "path": str(img).replace("\\", "/"), "ro": False})
        qd = emu.call("get_periph_qd")
        print(f"  get_periph_qd: type {qd.get('type')} readonly {qd.get('readonly')} "
              f"user {qd.get('user_readonly')} fs {qd.get('fs_readonly')}")
        chk(qd.get("readonly") is False and qd.get("fs_readonly") is False,
            "QDF image is mounted as a writable track")

        # 2 - zavedení z nabídky IPL klávesou Q
        emu.call("reset")
        emu.call("run", {"frames": 200}, timeout=60)
        emu.call("input_send_keys", {"text": '["Q"]', "encoding": "key_names", "frame_per_key": 10},
                 timeout=60)
        emu.call("run", {"frames": 600}, timeout=60)
        mark = base64.b64decode(emu.call("mem_read", {"addr": _MARK_ADDR, "len": 1})["data_b64"])[0]
        pc = emu.call("get_registers")["PC"]
        chk(mark == _MARK, f"loaded program ran (marker {mark:02X}, expected {_MARK:02X})")
        chk(pc in (_LOOP, _LOOP + 1), f"CPU is in the program loop (PC {pc:04X}, loop {_LOOP:04X})")

        # 3 - pokus o zápis na obraz vložený s ochranou
        emu.call("media_insert", {"slot": "qd", "path": str(img).replace("\\", "/"), "ro": True})
        qd = emu.call("get_periph_qd")
        chk(qd.get("readonly") is True, "QDF image inserted with ro is write protected")
        code, end = _write_attempt_code()
        emu.call("mem_write", {"addr": _WR_CODE, "data_hex": code.hex()})
        emu.call("set_cpu_flags", {"iff1": False, "iff2": False})
        emu.call("set_register", {"reg": "PC", "value": _WR_CODE})
        r = emu.call("run_until_addr", {"addr": end, "deadline": {"frames": 10}})
        emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 20000})
        rr0 = base64.b64decode(emu.call("mem_read", {"addr": _WR_RES, "len": 1})["data_b64"])[0]
        chk(rr0 & 0x20 == 0, f"SIO RR0 of channel A reports write protection (CTS = 0, RR0 {rr0:02X})")
        emu.close()
        emu = None
        after = hashlib.sha256(img.read_bytes()).hexdigest()
        chk(after == before, "the .qdf file is unchanged after the write attempt and shutdown")
        ok = not fails
        return ok
    except TestFailure as e:
        print(f"  FAIL: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        emu_test_proc.tmpdir_finish(tmp, ok)


def main():
    emu_test_proc.install(deadline_s=150)
    exe = _find_exe("mz1500emu")
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
