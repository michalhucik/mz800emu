#!/usr/bin/env python3
"""Konec bloku "CRC" při zápisu na Quick Disk v MZQ nezávisí na datech (MCP pipe, monitor ROM MZ-800).

Emulátor zapisuje za blok obrazu MZQ text ``CRC``. Rozhodoval o tom podle
hodnoty součtu (XOR bajtů od značky A5h), takže bloku s XOR 0 konec chyběl:
u hlavičky souboru skončil QS chybou a soubor se neuložil, u těla ohlásil OK
a obraz měl vadný konec. Na původním kódu selžou body 2 a 3.

  1  běžný soubor: z jeho bloků v obrazu se spočítá XOR hlavičky a těla
  2  hlavička s XOR 0 (jiný nižší bajt adresy spuštění)
  3  tělo s XOR 0 (jiný první bajt dat)
  4  adresářový Quick Disk: soubory z bodů 2 a 3 vzniknou celé jako MZF

V bodech 1 až 3 má každý blok obrazu konec ``CRC``, ``qd_dir`` soubor vidí
a QL ho zavede zpět se stejnými daty.

Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import TestFailure, check, _find_exe  # noqa: E402
from test_qd_virtual_rom import Pipe, show  # noqa: E402

#: Velikost nového obrazu MZQ (QDISK_FORMAT_SIZE v qdisk.h).
_MZQ_SIZE = 82958
#: Data souboru (uloží QS z adresy _ADDR).
_DATA = bytes([0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA])
_ADDR = 0x2000


def xor(data):
    """XOR bajtů."""
    x = 0
    for b in data:
        x ^= b
    return x


def blocks(img):
    """Bloky obrazu s jedním souborem: počet, hlavička, tělo jako (bajty od značky A5h, tři bajty za nimi)."""
    p = img.index(b"\xA5")
    out = [(img[p:p + 2], img[p + 2:p + 5])]
    end = p + 2
    for _ in range(2):
        p = img.index(b"\xA5", end)
        end = p + 4 + int.from_bytes(img[p + 2:p + 4], "little")
        out.append((img[p:end], img[end:end + 3]))
    return out


def start(exe, tmp, name, extra=None):
    """Emulátor v monitoru ROM (klávesa M v nabídce IPL); vrátí (emu, pracovní adresář)."""
    d = tmp / name
    d.mkdir()
    emu = Pipe(exe, d, extra or [])
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    return emu, d


def to_monitor(emu):
    emu.call("reset")
    emu.run(300)
    emu.call("input_send_key", {"key": "M"})
    emu.run(50)


def qs(emu, data, exe_addr):
    """QS souboru AAA; vrátí text obrazovky."""
    emu.call("mem_write", {"addr": _ADDR, "data_hex": data.hex()})
    emu.type("QS\r", 60)
    for text, frames in (("AAA\r", 30), (f"{_ADDR:04X}\r", 30), (f"{_ADDR + len(data) - 1:04X}\r", 30),
                         (f"{exe_addr:04X}\r", 1500)):
        emu.type(text, frames)
    return emu.screen()


def save_to_mzq(exe, tmp, point, data, exe_addr):
    """QF a QS na nový obraz MZQ, kontrola konců bloků a načtení QL; vrátí bloky obrazu."""
    emu, d = start(exe, tmp, f"p{point}")
    img = d / "disk.mzq"
    img.write_bytes(bytes(_MZQ_SIZE))
    try:
        emu.call("media_insert", {"slot": "qd", "path": str(img), "ro": False})
        to_monitor(emu)
        emu.type("QF\r", 100)
        emu.call("input_send_key", {"key": "Y", "frames": 10})
        emu.run(1500)
        show(f"{point} after QS", qs(emu, data, exe_addr))
        files = emu.call("qd_dir").get("files") or []
        emu.call("mem_write", {"addr": _ADDR, "data_hex": "00" * len(data)})
        emu.type("QL\r", 60)
        emu.type("AAA\r", 1500)
        got = emu.mem(_ADDR, len(data))
        emu.call("media_eject", {"slot": "qd"})
    finally:
        emu.close()
    blk = blocks(img.read_bytes())
    for name, (content, tail) in zip(("count", "header", "body"), blk):
        check(tail == b"CRC", f"{point} {name} block (XOR {xor(content):02X}h) ends with CRC ({tail!r})")
    check(len(files) == 1, f"{point} qd_dir lists the file ({len(files)})")
    check(got == data, f"{point} QL loads the data back ({got.hex()})")
    return blk


def save_to_folder(exe, tmp, point, data, exe_addr):
    """QS do adresářového Quick Disku; soubor MZF nese adresu spuštění a celé tělo."""
    folder = tmp / f"vqd{point}"
    folder.mkdir()
    emu, _ = start(exe, tmp, f"p{point}", [f"--qd={folder}"])
    try:
        to_monitor(emu)
        show(f"{point} after QS", qs(emu, data, exe_addr))
    finally:
        emu.close()
    made = list(folder.glob("*.mzf"))
    check(len(made) == 1, f"{point} QS made one file in the folder ({[f.name for f in made]})")
    mzf = made[0].read_bytes()
    check(mzf[22:24] == exe_addr.to_bytes(2, "little") and mzf[128:128 + len(data)] == data,
          f"{point} the file has the start address and the body")


def run(exe, tmp):
    blk = save_to_mzq(exe, tmp, 1, _DATA, _ADDR)
    exe_addr = _ADDR ^ xor(blk[1][0])
    data = bytes([_DATA[0] ^ xor(blk[2][0])]) + _DATA[1:]
    check(exe_addr != _ADDR and data != _DATA, "1 both blocks of the plain file have a non-zero XOR")

    blk = save_to_mzq(exe, tmp, 2, _DATA, exe_addr)
    check(xor(blk[1][0]) == 0, "2 the header block really has XOR 0")
    blk = save_to_mzq(exe, tmp, 3, data, _ADDR)
    check(xor(blk[2][0]) == 0, "3 the body block really has XOR 0")

    save_to_folder(exe, tmp, "4a", _DATA, exe_addr)
    save_to_folder(exe, tmp, "4b", data, _ADDR)


def main():
    emu_test_proc.install(deadline_s=900)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_qd_end_"))
    ok = False
    try:
        run(exe, tmp)
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    finally:
        emu_test_proc.rmtree_retry(tmp)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
