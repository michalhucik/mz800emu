#!/usr/bin/env python3
"""E2E test: monitor ROM MZ-800 nad obrazem QDF vloženým jako stopa (MCP pipe).

Etapa E4b mutanta qd-lib: vložený QDF je stopa 81 920 B, po které jede hlava
v čase emulace; ROM na ní čte a píše přes SIO jako na skutečném disku
(mezery, znaky synchronizace, skutečné CRC-16). Monitor nad prázdným QDF
(hlavička ``-QD format-`` a nuly):

  QF  naformátuje disk (s kontrolním čtením)
  QS  uloží AAA (10 B z 2000h) a BB (4 B)
  QD  vypíše soubory
  QL  zavede první soubor (AAA) do paměti

Kontroluje se, co je vidět (OK! po QF, soubory ve výpisu QD, data po QL),
výpis knihovny (MCP ``qd_dir``: počet bloků 4, dva soubory, žádná vada
párování) a rozbor stopy: hlavička QDF beze změny, pět bloků (počet, hlavička
a data AAA, hlavička a data BB) s řadou 16h před značkou 0A5h a se
správným CRC-16 (0A001h, od značky včetně, nižší bajt první), mezera před
blokem počtu v rozsahu kolem kanonických 4 826 B.

Snapshot: během QS souboru BB se uloží snapshot (breakpoint na @QWBYT
zachytí první zapsaný bajt, značku 0A5h hlavičky, a pak 2 ms běhu: vysílač
je uprostřed hlavičky souboru), QS doběhne
a kopie stopy (``qd_save_as``) se zapamatuje. Pak se snapshot načte (obsah
obrazu snapshot nenese, stopa zůstává zapsaná) a QS doběhne znovu: kopie
stopy musí být bajtově shodná. Při ztrátě stavu vysílače (čas, CRC,
režim) by se blok zapsal jinam nebo s jiným CRC.

Proces izolovaný (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se
jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import base64
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import TestFailure, check, _find_exe  # noqa: E402
from test_qd_virtual_rom import Pipe, show  # noqa: E402

#: Hlavička QDF (QD_QDF_HEADER_SIZE) a délka stopy (QD_QDF_TRACK_SIZE).
_QDF_HEADER = 16
_QDF_TRACK = 81920
#: Data souboru AAA (uloží QS, zavede QL).
_AAA = bytes([0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA])
#: Snímků po Enter u QS souboru BB, než se uloží snapshot (zápis běží).
#: @QWBYT v ROM MZ-800 (zápis bajtu na Quick Disk; výpis
#: ``public/ROM/komentovany-vypis/horni_monitor_E000-F3FF.txt`` báze, CALL @QWBYT na E09Eh).
_QWBYT = 0xE3DB
#: Za prvním bajtem bloku BB (značka 0A5h) ještě tolik ms, než se uloží snapshot
#: (asi 25 znaků: uprostřed hlavičky souboru, vysílač vysílá data).
_SNAP_MS = 2


def crc16(data):
    """CRC-16 Quick Disku (polynom 0A001h zrcadlený, počátek 0)."""
    c = 0
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ 0xA001 if c & 1 else c >> 1
    return c


def blocks(track):
    """Najde bloky ve stopě: [(mezera, počet 16h, poloha značky, flag, délka od značky, CRC OK)].

    Blok začíná řadou 16h a značkou 0A5h. Blok počtu (první na disku) je
    0A5h a jeden bajt počtu; blok hlavičky (flag 00h) a dat (flag 05h) má
    za flagem délku těla (2 B) a tělo. Za blokem jsou 2 B CRC.
    """
    out = []
    i = 0
    n = len(track)
    first = True
    while i < n:
        j = i
        while j < n and track[j] != 0x16:
            j += 1
        k = j
        while k < n and track[k] == 0x16:
            k += 1
        if k >= n or track[k] != 0xA5 or k - j < 2:
            break
        if first:
            end = k + 2
        else:
            ln = track[k + 2] | track[k + 3] << 8
            end = k + 4 + ln
        if end + 2 > n:
            break
        ok = crc16(track[k:end]) == (track[end] | track[end + 1] << 8)
        out.append((j - i, k - j, k, track[k + 1], end - k, ok))
        first = False
        i = end + 2
        while i < n and track[i] == 0x16:
            i += 1
    return out


def qs(emu, name, end, exe_addr, last_frames):
    """Zadá monitoru QS se jménem a adresami; po posledním Enter běží `last_frames` snímků."""
    emu.type("QS\r", 60)
    emu.type(name + "\r", 30)
    emu.type("2000\r", 30)
    emu.type(end + "\r", 30)
    emu.type(exe_addr + "\r", last_frames)


def main():
    emu_test_proc.install(deadline_s=900)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_qd_sio_qdf_"))
    ok = False
    try:
        img = tmp / "disk.qdf"
        emu = Pipe(exe, tmp, [])
        try:
            emu.call("qd_new_image", {"path": str(img), "format": "qdf", "formatted": False})
            check(img.stat().st_size == _QDF_HEADER + _QDF_TRACK, f"blank QDF has {img.stat().st_size} B")
            emu.call("pause")
            emu.call("set_speed", {"mode": "max"})
            emu.call("media_insert", {"slot": "qd", "path": str(img), "ro": False})
            emu.call("reset")
            emu.run(300)
            emu.call("input_send_key", {"key": "M"})
            emu.run(50)

            emu.type("QF\r", 100)
            emu.call("input_send_key", {"key": "Y", "frames": 10})
            emu.run(1500)
            scr = emu.screen()
            show("after QF", scr)
            check("OK!" in "\n".join(scr), "QF ends with OK!")

            emu.call("mem_write", {"addr": 0x2000, "data_hex": _AAA.hex()})
            qs(emu, "AAA", "2009", "2000", 1500)

            # QS souboru BB: snapshot uprostřed zápisu, dvakrát doběhnout
            qs(emu, "BB", "2003", "2001", 2)
            bp = emu.call("bp_add", {"addr": _QWBYT})["id"]
            try:
                emu.call("run", {"frames": 200}, timeout=120.0)
                pc = int(emu.call("get_registers")["PC"])
            finally:
                emu.call("bp_remove", {"id": bp})
            check(pc == _QWBYT, f"QS BB reaches the first written byte (PC {pc:04X}h)")
            emu.call("run", {"deadline": {"emulated_ms": _SNAP_MS}})
            pos = emu.call("get_periph_qd")["image_position"]
            print(f"  snapshot during QS BB at track position {pos}")
            check(8240 < pos < 8320, f"snapshot taken inside the BB header block ({pos})")
            snap = emu.call("snapshot_save_buffer", {"description": "qdf track write"})["bytes_b64"]
            emu.run(1500)
            copy1 = tmp / "copy1.qdf"
            emu.call("qd_save_as", {"path": str(copy1), "format": "qdf"})
            emu.call("snapshot_load_buffer", {"bytes_b64": snap})
            emu.run(1500)
            copy2 = tmp / "copy2.qdf"
            emu.call("qd_save_as", {"path": str(copy2), "format": "qdf"})
            show("after QS", emu.screen())
            check(copy1.read_bytes() == copy2.read_bytes(),
                  "QS BB resumed from a snapshot writes the same track")

            emu.type("QD\r", 1500)
            scr = emu.screen()
            show("QD", scr)
            text = "\n".join(scr)
            check("AAA" in text and "BB" in text, "QD lists AAA and BB")

            emu.call("mem_write", {"addr": 0x2000, "data_hex": "00" * len(_AAA)})
            emu.type("QL\r", 60)
            emu.type("AAA\r", 1500)
            show("QL", emu.screen())
            got = base64.b64decode(emu.call("mem_read", {"addr": 0x2000, "len": len(_AAA)})["data_b64"])
            check(got == _AAA, f"QL loads AAA back ({got.hex()})")

            d = emu.call("qd_dir")
            print(f"  qd_dir: count {d.get('count')}, check {d.get('check')}")
            check(d.get("from_qdf") is True and d.get("size") == _QDF_HEADER + _QDF_TRACK,
                  "qd_dir sees the QDF track")
            check(d.get("formatted") is True and d.get("count") == 4, "count block says 4 blocks")
            names = [f.get("name") for f in d.get("files", [])]
            check(names == ["AAA", "BB"], f"files {names}")
            c = d.get("check", {})
            check(c.get("missing_blocks") == 0 and c.get("bad_pairs") == 0 and c.get("extra_blocks") == 0
                  and c.get("bad_tails") == 0 and not c.get("truncated"), "library check of the track is clean")
            emu.call("media_eject", {"slot": "qd"})
        finally:
            emu.close()

        data = img.read_bytes()
        check(len(data) == _QDF_HEADER + _QDF_TRACK, f"QDF size {len(data)}")
        check(data[:11] == b"-QD format-", "QDF header kept")
        bl = blocks(data[_QDF_HEADER:])
        for b in bl:
            print("  block: gap %d, sync %d, marker at %d, flag %02Xh, length %d, CRC %s"
                  % (b[0], b[1], b[2], b[3], b[4], "OK" if b[5] else "BAD"))
        check(len(bl) == 5, f"5 blocks on the track ({len(bl)})")
        check([b[3] for b in bl[1:]] == [0x00, 0x05, 0x00, 0x05], "header / data pairs")
        check(all(b[5] for b in bl), "every block has a valid CRC-16")
        check(all(b[1] >= 8 for b in bl), "every block starts with at least 8x 16h")
        check(4700 <= bl[0][0] <= 4950, f"gap before the count block {bl[0][0]} (canonical 4826)")
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    finally:
        emu_test_proc.rmtree_retry(tmp)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
