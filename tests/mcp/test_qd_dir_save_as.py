#!/usr/bin/env python3
"""E2E test: výpis souborů Quick Disku a kopie obrazu do MZQ / QDF přes MCP (pipe).

Etapa E4 mutanta qd-lib (knihovna src/libs/qd/):

  1  qd_dir nad obrazem MZQ se dvěma soubory (vyrobí test): jména,
     typ, velikost, adresy, bez problémů, volné místo; bez obrazu chyba
  2  qd_save_as "mzq": kopie je bajt po bajtu soubor obrazu, report null
  3  qd_save_as "qdf": QDF 16 + 81 920 B s hlavičkou `-QD format-`,
     bloky se skutečným CRC-16 (kontrola výpočtem v testu), lossy false
  4  obraz vložený z kopie QDF (od E4b jako stopa): qd_dir ukáže from_qdf
     a tytéž soubory, qd_save_as "mzq" vrátí obraz shodný s původním MZQ
     a report, qd_save_as "qdf" bajtově týž soubor bez reportu
  5  QDF s vadným CRC hlavičky prvního souboru: výpis stopy vadný konec
     ukáže (problém header_tail), kopie do MZQ je ztrátová (lossy true,
     bad_tails 1)
  6  chyby: neplatný formát, prázdná cesta, cesta vloženého obrazu
  7  qd_new_image: čtyři druhy (MZQ / QDF, naformátovaný / prázdný),
     velikosti, začátek naformátovaného MZQ jako po QF monitoru, výpis
     vloženého nového obrazu (počet 0, bez souborů; prázdný MZQ i QDF bez
     počtu; prázdný QDF se od E4b vloží jako stopa), odmítnutí souboru
     vloženého obrazu a neplatných parametrů

Proces izolovaný (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se
jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import json
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import TestFailure, check, _find_exe  # noqa: E402

#: Kořen repa (pracovní adresář emulátoru).
_REPO_ROOT = Path(__file__).resolve().parents[2]
#: Velikost obrazu MZQ v mechanice (QDISK_FORMAT_SIZE v qdisk.h).
_MZQ_SIZE = 82958
#: Délka souboru QDF (QD_QDF_FILE_SIZE).
_QDF_SIZE = 16 + 81920
#: Soubory na disku: jméno, typ, adresa uložení, spuštění, tělo.
_FILES = [
    (b"FIRST", 0x01, 0x1200, 0x1200, bytes(range(1, 41))),
    (b"SECOND FILE", 0x02, 0x6000, 0x0000, bytes([0xA5, 0x5A] * 50)),
]


def mzq_block(content):
    """Blok MZQ: 00 16 16 A5, obsah (příznak, délka, data), text CRC."""
    return bytes([0x00, 0x16, 0x16, 0xA5]) + content + b"CRC"


def make_mzq():
    """Obraz MZQ se soubory _FILES, doplněný nulami na _MZQ_SIZE."""
    data = mzq_block(bytes([2 * len(_FILES)]))
    for name, ftype, start, exe, body in _FILES:
        hdr = bytearray(64)
        hdr[0] = ftype
        hdr[1:18] = (name + b"\r").ljust(17, b"\r")
        hdr[0x14:0x16] = len(body).to_bytes(2, "little")
        hdr[0x16:0x18] = start.to_bytes(2, "little")
        hdr[0x18:0x1A] = exe.to_bytes(2, "little")
        data += mzq_block(bytes([0x00, 0x40, 0x00]) + bytes(hdr))
        data += mzq_block(bytes([0x05]) + len(body).to_bytes(2, "little") + body)
    return data + bytes(_MZQ_SIZE - len(data))


def crc16_qd(data):
    """CRC-16 bloku Quick Disku podle qd_crc16() (qd.h): CRC-16/ARC, polynom 8005h zrcadlově (0A001h), počátek 0."""
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


class Pipe:
    """Emulátor v pipe módu s volbami navíc (INI se neukládá)."""

    @emu_test_proc.kill_on_init_failure
    def __init__(self, exe, d, extra):
        ini = d / "emu.ini"
        ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n", encoding="utf-8")
        args = [str(exe), "--headless", "--no-version-check", "--no-save-ini",
                f"--cfg-dir={d}", f"--work-dir={d}", f"--config={ini}", "--mcp-pipe"] + extra
        self.proc = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL, text=True, bufsize=1,
                                     encoding="utf-8", cwd=str(_REPO_ROOT))
        self.rid = 0
        if self._read(lambda m: m.get("type") == "hello", 30.0) is None:
            raise TestFailure("no hello from emulator")

    def _read(self, pred, timeout):
        deadline = time.time() + timeout
        while time.time() < deadline:
            line = self.proc.stdout.readline()
            if not line:
                return None
            if line.startswith("{"):
                msg = json.loads(line)
                if pred(msg):
                    return msg
        return None

    def call_any(self, cmd, data=None, timeout=60.0):
        """Pošle request a vrátí celou response (i neúspěšnou)."""
        self.rid += 1
        rid = self.rid
        self.proc.stdin.write(json.dumps({"type": "request", "req_id": rid, "cmd": cmd,
                                          "data": data or {}}) + "\n")
        self.proc.stdin.flush()
        resp = self._read(lambda m: m.get("type") == "response" and m.get("req_id") == rid,
                          timeout)
        if resp is None:
            raise TestFailure(f"{cmd}: no response")
        return resp

    def call(self, cmd, data=None, timeout=60.0):
        """Pošle request a vrátí data úspěšné response (jinak TestFailure)."""
        resp = self.call_any(cmd, data, timeout)
        if not resp.get("success"):
            raise TestFailure(f"{cmd} failed: {resp.get('error')}")
        return resp.get("data") or {}

    def close(self):
        """Konec přes shutdown, jinak zabije vlastní PID."""
        try:
            self.call("shutdown", timeout=20.0)
            self.proc.wait(timeout=20.0)
        except Exception:  # noqa: BLE001 - úklid nesmí zakrýt výsledek
            self.proc.kill()  # vlastní PID
            self.proc.wait()


def check_listing(lst, label):
    """Výpis odpovídá _FILES."""
    files = lst.get("files", [])
    check(lst.get("formatted") is True and lst.get("count") == 2 * len(_FILES),
          f"{label}: formatted, count {lst.get('count')}")
    check(len(files) == len(_FILES), f"{label}: {len(files)} files")
    for f, (name, ftype, start, exe, body) in zip(files, _FILES):
        check(f.get("name") == name.decode("ascii"), f"{label}: name {f.get('name')!r}")
        check(f.get("ftype") == ftype and f.get("fsize") == len(body) and f.get("body_size") == len(body)
              and f.get("fstrt") == start and f.get("fexec") == exe and f.get("body_flag") == 5,
              f"{label}: {name.decode()} type, size and addresses ({f})")
        check(f.get("name_raw_hex") == (name + b"\r").ljust(17, b"\r").hex().upper(),
              f"{label}: {name.decode()} raw name")
    return files


def main():
    emu_test_proc.install(deadline_s=300)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_qd_dir_"))
    ok = False
    try:
        src = tmp / "src.mzq"
        mzq = make_mzq()
        src.write_bytes(mzq)
        emu = Pipe(exe, tmp, [])
        try:
            # 1: bez obrazu chyba, s obrazem výpis
            emu.call("media_eject", {"slot": "qd"})
            resp = emu.call_any("qd_dir")
            check(not resp.get("success"), f"1: qd_dir without an image fails: {resp.get('error')}")
            emu.call("media_insert", {"slot": "qd", "path": str(src)})
            lst = emu.call("qd_dir")
            print(f"  qd_dir: {json.dumps(lst)}")
            files = check_listing(lst, "1")
            check(all(not f.get("problems") for f in files), "1: no problems")
            check(lst.get("from_qdf") is False and lst.get("size") == _MZQ_SIZE, "1: MZQ image, size")
            check(lst.get("space") and lst["space"].get("files_left") == 127 - len(_FILES),
                  f"1: space {lst.get('space')}")

            # 2: kopie do MZQ
            c_mzq = tmp / "copy.mzq"
            r = emu.call("qd_save_as", {"path": str(c_mzq), "format": "mzq"})
            check(r.get("report") is None and r.get("lossy") is False and r.get("size") == _MZQ_SIZE,
                  f"2: MZQ copy without a report ({r})")
            check(c_mzq.read_bytes() == mzq, "2: MZQ copy equals the image file")

            # 3: kopie do QDF
            c_qdf = tmp / "copy.qdf"
            r = emu.call("qd_save_as", {"path": str(c_qdf), "format": "qdf"})
            print(f"  qd_save_as qdf: {json.dumps(r)}")
            rep = r.get("report") or {}
            check(r.get("lossy") is False and rep.get("blocks_out") == 1 + 2 * len(_FILES),
                  f"3: QDF copy, {rep.get('blocks_out')} blocks, not lossy")
            qdf = c_qdf.read_bytes()
            check(len(qdf) == _QDF_SIZE and qdf[:11] == b"-QD format-", "3: QDF size and header")
            # první blok souboru (hlavička) ve stopě: za blokem s počtem
            track = qdf[16:]
            pos = track.find(bytes([0x16, 0x16, 0xA5, 0x00, 0x40, 0x00]))
            check(pos > 0, "3: header block found in the QDF track")
            blk = track[pos + 2:pos + 2 + 4 + 64]  # značka, příznak, délka, hlavička
            # CRC od značky včetně, na disku nižším bajtem napřed (qd.h)
            crc = int.from_bytes(track[pos + 2 + 4 + 64:pos + 2 + 4 + 64 + 2], "little")
            check(crc == crc16_qd(blk), f"3: header block CRC {crc:04X} = {crc16_qd(blk):04X}")

            # 6: chyby
            resp = emu.call_any("qd_save_as", {"path": str(tmp / "x.bin"), "format": "dsk"})
            check(not resp.get("success"), f"6: bad format refused: {resp.get('error')}")
            resp = emu.call_any("qd_save_as", {"path": "", "format": "mzq"})
            check(not resp.get("success"), f"6: empty path refused: {resp.get('error')}")
            resp = emu.call_any("qd_save_as", {"path": str(src), "format": "qdf"})
            check(not resp.get("success") and "inserted" in str(resp.get("error")),
                  f"6: inserted image refused: {resp.get('error')}")
            check(src.read_bytes() == mzq, "6: inserted image unchanged")

            # 4: obraz z QDF
            emu.call("media_insert", {"slot": "qd", "path": str(c_qdf)})
            lst = emu.call("qd_dir")
            check(lst.get("from_qdf") is True, "4: listing from a QDF image")
            check_listing(lst, "4")
            back = tmp / "back.mzq"
            r = emu.call("qd_save_as", {"path": str(back), "format": "mzq"})
            check(r.get("from_qdf") is True and r.get("lossy") is False and r.get("report"),
                  f"4: MZQ copy of a QDF image has the insertion report ({r})")
            check(back.read_bytes() == mzq, "4: MZQ -> QDF -> MZQ gives the original image")
            c_qdf2 = tmp / "copy2.qdf"
            r = emu.call("qd_save_as", {"path": str(c_qdf2), "format": "qdf"})
            check(r.get("from_qdf") is True and r.get("report") is None and r.get("size") == _QDF_SIZE,
                  f"4: QDF copy of a QDF track has no report ({r})")
            check(c_qdf2.read_bytes() == c_qdf.read_bytes(), "4: QDF copy of a QDF track equals the file")

            # 5: vadné CRC hlavičky prvního souboru
            bad = bytearray(qdf)
            bad[16 + pos + 2 + 4 + 64] ^= 0xFF
            bad_qdf = tmp / "bad.qdf"
            bad_qdf.write_bytes(bytes(bad))
            emu.call("media_insert", {"slot": "qd", "path": str(bad_qdf)})
            lst = emu.call("qd_dir")
            check(lst["files"][0].get("problems") == ["header_tail"],
                  f"5: the listing of the bad QDF track shows the bad header end ({lst['files'][0]})")
            r = emu.call("qd_save_as", {"path": str(tmp / "bad.mzq"), "format": "mzq"})
            print(f"  qd_save_as bad: {json.dumps(r)}")
            check(r.get("lossy") is True and (r.get("report") or {}).get("bad_tails") == 1,
                  "5: MZQ copy of a QDF with a bad CRC is lossy, bad_tails 1")

            # 7: nové obrazy (vložený je teď bad.qdf)
            kinds = [("mzq", True), ("mzq", False), ("qdf", True), ("qdf", False)]
            for fmt, formatted in kinds:
                path = tmp / f"new-{fmt}-{int(formatted)}.{fmt}"
                r = emu.call("qd_new_image", {"path": str(path), "format": fmt, "formatted": formatted})
                check(r.get("format") == fmt and r.get("formatted") is formatted,
                      f"7: qd_new_image {fmt} formatted={formatted}: {r}")
                data = path.read_bytes()
                check(len(data) == (_MZQ_SIZE if fmt == "mzq" else _QDF_SIZE),
                      f"7: {path.name} size {len(data)}")
                if fmt == "qdf":
                    check(data[:11] == b"-QD format-", f"7: {path.name} QDF header")
                if fmt == "mzq" and formatted:
                    check(data[:8] == b"\x00\x16\x16\xA5\x00CRC", f"7: {path.name} count block {data[:8].hex()}")
                    check(not any(data[61454:]), f"7: {path.name} zeros after 61 454 B of format")
                if fmt == "mzq" and not formatted:
                    check(not any(data), f"7: {path.name} is all zeros")
            for fmt, formatted in [("mzq", True), ("mzq", False), ("qdf", False), ("qdf", True)]:
                path = tmp / f"new-{fmt}-{int(formatted)}.{fmt}"
                emu.call("media_insert", {"slot": "qd", "path": str(path)})
                lst = emu.call("qd_dir")
                check(lst.get("formatted") is formatted and lst.get("count") == 0 and lst.get("files") == [],
                      f"7: listing of {path.name}: formatted {lst.get('formatted')}, count {lst.get('count')}")
            # vložený je new-qdf-1.qdf: jeho soubor se nepřepíše
            inserted = tmp / "new-qdf-1.qdf"
            before = inserted.read_bytes()
            resp = emu.call_any("qd_new_image", {"path": str(inserted), "format": "mzq"})
            check(not resp.get("success") and "inserted" in str(resp.get("error")),
                  f"7: the inserted image file is refused: {resp.get('error')}")
            check(inserted.read_bytes() == before, "7: inserted image file unchanged")
            resp = emu.call_any("qd_new_image", {"path": str(tmp / "x.mzq"), "format": "dsk"})
            check(not resp.get("success"), f"7: bad format refused: {resp.get('error')}")
            resp = emu.call_any("qd_new_image", {"path": str(tmp / "x.mzq"), "formatted": "yes"})
            check(not resp.get("success"), f"7: non-boolean formatted refused: {resp.get('error')}")
            resp = emu.call_any("qd_new_image", {"path": ""})
            check(not resp.get("success"), f"7: empty path refused: {resp.get('error')}")
            check(not (tmp / "x.mzq").exists(), "7: refused requests write nothing")
        finally:
            emu.close()
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
