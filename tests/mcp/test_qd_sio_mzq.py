#!/usr/bin/env python3
"""E2E test: přístupy monitoru ROM MZ-800 k SIO Quick Disku nad obrazem MZQ (MCP pipe).

Zachycuje chování emulace MZQ, které se v etapě E4b mutanta qd-lib (QDF jako
stopa) nesmí změnit. Monitor nad prázdným obrazem MZQ (82 958 nul):

  QF  naformátuje disk (s kontrolním čtením)
  QS  uloží AAA (10 B z 2000h) a BB (4 B)
  QD  vypíše soubory
  QL  zavede první soubor (AAA) do paměti (a spustí ho na 2000h; data nejsou
      program, stroj skončí v nabídce IPL - kontrole to nevadí, běh je
      deterministický)

Během celého běhu se zaznamenávají přístupy na porty SIO 0F4h až 0F7h
(trace-suite iorqlog: směr, port, hodnota). Otisk SHA-256 té posloupnosti
a otisk výsledného obrazu se porovnají s hodnotami zaznamenanými na kódu
před E4b (mz800new-qd-lib 79011a20d). Kromě otisků test hlídá i to, co je
vidět: soubory na obrazovce QD a data zavedená QL.

Volba ``--record`` otisky jen vypíše (pro nové zaznamenání, když se mění
něco mimo Quick Disk, co pořadí přístupů posune - např. časování ROM).

Proces izolovaný (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se
jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import base64
import hashlib
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import TestFailure, check, _find_exe  # noqa: E402
from test_qd_virtual_rom import Pipe, show  # noqa: E402

#: Velikost nového obrazu MZQ (QDISK_FORMAT_SIZE v qdisk.h).
_MZQ_SIZE = 82958
#: Data souboru AAA (uloží QS, zavede QL).
_AAA = bytes([0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA])
#: Otisky zaznamenané před E4b: (počet přístupů na SIO, SHA-256 přístupů, SHA-256 obrazu).
_EXPECTED = (497056,
             "9b91d214e4db895a3cf1ae41556506aa21e0fa1db87af8d9b1a3a42aecb79db7",
             "b19aa36b5e28835f24afbec6881200afcd66c72f9bad10caf1379acda46a8ca3")


def _num(v):
    """Číslo ze sloupce iorqlog (int, nebo hex text bez předpony jako "E000")."""
    return v if isinstance(v, int) else int(str(v), 16)


def sio_accesses(emu):
    """Přečte celý záznam iorqlog a vrátí přístupy na porty 0F4h až 0F7h jako bajty (dir, port, hodnota)."""
    out = bytearray()
    cursor = ""
    total = 0
    while True:
        data = {"channel": "iorqlog", "limit": 5000, "format": "rows",
                "columns": ["dir", "addr", "value"], "max_chars": 45000}
        if cursor:
            data["cursor"] = cursor
        else:
            data["start"] = "oldest"
        page = emu.call("trace_read", data, timeout=300.0)
        rows = page.get("rows") or []
        for r in rows:
            d, addr, value = r[0], _num(r[1]), _num(r[2])
            if 0xF4 <= (addr & 0xFF) <= 0xF7:
                out += bytes([1 if d == "out" else 0, addr & 0xFF, value & 0xFF])
                total += 1
        cursor = page.get("next_cursor") or ""
        if page.get("end_of_data") or not rows:
            break
    return total, bytes(out)


def main():
    record = "--record" in sys.argv[1:]
    emu_test_proc.install(deadline_s=900)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_qd_sio_"))
    ok = False
    try:
        img = tmp / "disk.mzq"
        img.write_bytes(bytes(_MZQ_SIZE))
        emu = Pipe(exe, tmp, [])
        try:
            emu.call("pause")
            emu.call("set_speed", {"mode": "max"})
            emu.call("media_insert", {"slot": "qd", "path": str(img), "ro": False})
            emu.call("reset")
            emu.run(300)
            emu.call("input_send_key", {"key": "M"})
            emu.run(50)
            emu.call("trace_start", {"channel": "iorqlog"})

            emu.type("QF\r", 100)
            emu.call("input_send_key", {"key": "Y", "frames": 10})
            emu.run(1500)
            show("after QF", emu.screen())

            emu.call("mem_write", {"addr": 0x2000, "data_hex": _AAA.hex()})
            for name, end, exe_addr in (("AAA", "2009", "2000"), ("BB", "2003", "2001")):
                emu.type("QS\r", 60)
                emu.type(name + "\r", 30)
                emu.type("2000\r", 30)
                emu.type(end + "\r", 30)
                emu.type(exe_addr + "\r", 1500)
            show("after QS", emu.screen())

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

            emu.call("trace_stop", {"channel": "iorqlog"})
            n, acc = sio_accesses(emu)
            emu.call("media_eject", {"slot": "qd"})
        finally:
            emu.close()
        h_acc = hashlib.sha256(acc).hexdigest()
        h_img = hashlib.sha256(img.read_bytes()).hexdigest()
        print(f"  SIO accesses: {n}, sha256 {h_acc}")
        print(f"  image: {img.stat().st_size} B, sha256 {h_img}")
        if record or _EXPECTED is None:
            print("RECORD: expected values not checked")
        else:
            check((n, h_acc, h_img) == _EXPECTED, f"SIO accesses and image as before E4b {_EXPECTED}")
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    finally:
        emu_test_proc.rmtree_retry(tmp)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
