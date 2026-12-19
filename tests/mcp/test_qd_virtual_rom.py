#!/usr/bin/env python3
"""E2E test: virtuální Quick Disk (adresář MZF) pod monitorem ROM MZ-800 (MCP pipe).

Zachycuje chování virtuálního režimu MZ-1F11, které se nemá měnit
(etapa E4 mutanta qd-lib: hlavičku souboru převádí knihovna src/libs/qd/):

  1  čtení: adresář se souborem VQ1.mzf (spuštění na 00ADh, monitor
     kompatibilní s MZ-700); po resetu ho IPL zavede klávesou Q, tělo leží
     na adrese uložení
  2  zápis: po dalším resetu (nabídka IPL, M) monitor MZ-800 QS uloží 10 B z 3000h jako VQS; v adresáři vznikne
     VQS.mzf a monitor ohlásí konec bez chyby
  3  totéž QS nad obrazem MZQ se souborem VQ1 (typ image): hlavička, kterou
     ROM zapsala do obrazu (64 B), převedená na MZF (typ a jméno 17 B,
     bajty 12h a 13h vynechané, velikost, adresy, 38 B komentáře, zbytek
     hlavičky MZF nuly) a tělo se musí shodovat s VQS.mzf bajt po bajtu
  4  výpis QD na virtuálním disku ukáže obě jména (typ OBJ) v tomto pořadí

Obrazy i soubory vyrábí test sám. Proces izolovaný (dočasný --cfg-dir
a --work-dir, --no-save-ini); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import base64
import json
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
#: Tělo prvního souboru a jeho adresa uložení.
_VQ1_BODY = bytes([0x21, 0x43, 0x65, 0x87, 0xA9, 0xCB, 0xED, 0x0F, 0x31, 0x53])
_VQ1_ADDR = 0x2000
#: Spuštění 00ADh: návrat do monitoru po zavedení z IPL.
_MONITOR = 0x00AD
#: Data, která uloží QS.
_QS_DATA = bytes([0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA])
_QS_ADDR = 0x3000
#: Velikost nového obrazu MZQ (QDISK_FORMAT_SIZE v qdisk.h).
_MZQ_SIZE = 82958


def make_mzf_vq1():
    """MZF souboru VQ1 (typ 01h, komentář 1, 2, 3, ...)."""
    hdr = bytearray(128)
    hdr[0] = 0x01
    hdr[1:18] = b"VQ1\r".ljust(17, b"\r")
    hdr[18:20] = len(_VQ1_BODY).to_bytes(2, "little")
    hdr[20:22] = _VQ1_ADDR.to_bytes(2, "little")
    hdr[22:24] = _MONITOR.to_bytes(2, "little")
    for i in range(24, 128):
        hdr[i] = (i - 23) & 0xFF
    return bytes(hdr) + _VQ1_BODY


def mzq_block(flag_and_body):
    """Blok MZQ: 00 16 16 A5, obsah, text CRC."""
    return bytes([0x00, 0x16, 0x16, 0xA5]) + flag_and_body + b"CRC"


def make_mzq_vq1():
    """Obraz MZQ se souborem VQ1 (hlavička z MZF bez dvou bajtů navíc), doplněný nulami."""
    mzf = make_mzf_vq1()
    hdr64 = mzf[0:18] + bytes(2) + mzf[18:24] + mzf[24:62]
    data = mzq_block(bytes([0x02]))
    data += mzq_block(bytes([0x00, 0x40, 0x00]) + hdr64)
    data += mzq_block(bytes([0x05]) + len(_VQ1_BODY).to_bytes(2, "little") + _VQ1_BODY)
    return data + bytes(_MZQ_SIZE - len(data))


def mzf_from_qd_header(hdr64, body):
    """MZF z hlavičky souboru QD 64 B podle rozložení (typ a jméno, bez 12h a 13h, ...)."""
    out = bytearray(128)
    out[0:18] = hdr64[0:18]
    out[18:24] = hdr64[0x14:0x1A]
    out[24:62] = hdr64[0x1A:0x40]
    return bytes(out) + body


def mzq_blocks(img):
    """Bloky MZQ za sebou od začátku: seznam (příznak, obsah) bez bloku s počtem."""
    count = img[4]
    pos = 8
    out = []
    for _ in range(count):
        if img[pos:pos + 4] != bytes([0x00, 0x16, 0x16, 0xA5]):
            raise TestFailure(f"no block start at {pos} in the MZQ image")
        flag = img[pos + 4]
        size = img[pos + 5] | (img[pos + 6] << 8)
        out.append((flag, img[pos + 7:pos + 7 + size]))
        pos += 7 + size + 3
    return out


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

    def call(self, cmd, data=None, timeout=120.0):
        """Pošle request a vrátí data úspěšné response (jinak TestFailure)."""
        self.rid += 1
        rid = self.rid
        self.proc.stdin.write(json.dumps({"type": "request", "req_id": rid, "cmd": cmd,
                                          "data": data or {}}) + "\n")
        self.proc.stdin.flush()
        resp = self._read(lambda m: m.get("type") == "response" and m.get("req_id") == rid,
                          timeout)
        if resp is None or not resp.get("success"):
            raise TestFailure(f"{cmd} failed: {resp and resp.get('error')}")
        return resp.get("data") or {}

    def run(self, frames):
        """Nechá běžet frames snímků (MCP run bere nejvýš 1000 najednou)."""
        while frames > 0:
            n = min(frames, 1000)
            self.call("run", {"frames": n}, timeout=300.0)
            frames -= n

    def type(self, text, frames):
        """Napíše text na klávesnici a nechá běžet frames snímků."""
        self.call("input_send_keys", {"text": text, "encoding": "ascii"})
        self.run(frames)

    def mem(self, addr, length):
        """Přečte paměť."""
        return base64.b64decode(self.call("mem_read", {"addr": addr, "len": length})
                                .get("data_b64", ""))

    def screen(self):
        """Textový obsah obrazovky (40 x 25 kódů zobrazení) jako řádky."""
        d = self.call("get_video_text_dump")
        if not d.get("available"):
            return []
        chars = base64.b64decode(d["chars_b64"])
        return ["".join(_dc(c) for c in chars[r * 40:r * 40 + 40]).rstrip() for r in range(25)]

    def close(self):
        """Konec přes shutdown, jinak zabije vlastní PID."""
        try:
            self.call("shutdown", timeout=20.0)
            self.proc.wait(timeout=20.0)
        except Exception:  # noqa: BLE001 - úklid nesmí zakrýt výsledek
            self.proc.kill()  # vlastní PID
            self.proc.wait()


def _dc(c):
    """Kód zobrazení -> znak (písmena, číslice, pár znaků; jinak tečka)."""
    if 0x81 <= c <= 0x9A:
        return chr(0x61 + c - 0x81)
    if c == 0:
        return " "
    if 0x01 <= c <= 0x1A:
        return chr(0x40 + c)
    if 0x20 <= c <= 0x29:
        return chr(0x10 + c)
    return {0x6B: "*", 0x61: "!", 0x2E: ":", 0x2F: "="}.get(c, ".")


def show(title, lines):
    """Vypíše neprázdné řádky obrazovky."""
    print(f"  --- screen: {title}")
    for line in lines:
        if line:
            print("      " + line)


def boot_and_qs(emu, label):
    """Reset, v nabídce IPL Q (zavede VQ1), reset, monitor M, pak QS 10 B z 3000h jako VQS."""
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    emu.call("reset")
    emu.run(300)
    show(f"{label}: IPL menu", emu.screen())
    emu.call("input_send_key", {"key": "Q", "frames": 10})
    emu.run(600)
    show(f"{label}: after Q", emu.screen())
    check(emu.mem(_VQ1_ADDR, len(_VQ1_BODY)) == _VQ1_BODY,
          f"{label}: IPL loaded VQ1 to {_VQ1_ADDR:04X}h")
    # 00ADh je monitor kompatibilní s MZ-700 (bez příkazů Q): znovu reset
    # a monitor MZ-800 z nabídky IPL klávesou M
    emu.call("reset")
    emu.run(300)
    emu.call("input_send_key", {"key": "M"})
    emu.run(50)
    emu.call("mem_write", {"addr": _QS_ADDR, "data_hex": _QS_DATA.hex()})
    emu.type("QS\r", 60)
    emu.type("VQS\r", 30)
    emu.type(f"{_QS_ADDR:04X}\r", 30)
    emu.type(f"{_QS_ADDR + len(_QS_DATA) - 1:04X}\r", 30)
    emu.type(f"{_QS_ADDR:04X}\r", 1500)
    lines = emu.screen()
    show(f"{label}: after QS", lines)
    return lines


def main():
    emu_test_proc.install(deadline_s=500)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_qd_virt_"))
    ok = False
    try:
        # 1, 2, 4: virtuální disk
        d = tmp / "virt"
        d.mkdir()
        vdir = d / "vqd"
        vdir.mkdir()
        (vdir / "VQ1.mzf").write_bytes(make_mzf_vq1())
        emu = Pipe(exe, d, ["--qd", str(vdir)])
        try:
            qd = emu.call("get_periph_qd")
            check(qd.get("type") == "virtual", "--qd with a directory inserts a virtual Quick Disk")
            boot_and_qs(emu, "virtual")
            emu.type("QD\r", 1500)
            lines = emu.screen()
            show("virtual: QD", lines)
            listed = [ln.split()[-1].strip(".") for ln in lines if ln.strip().startswith("OBJ")]
            check(listed == ["VQ1", "VQS"], f"QD lists VQ1 and VQS ({listed})")
        finally:
            emu.close()
        vqs = vdir / "VQS.mzf"
        check(vqs.is_file(), "QS created VQS.mzf in the directory")
        virt_mzf = vqs.read_bytes()
        print(f"  VQS.mzf: {len(virt_mzf)} B, header {virt_mzf[:64].hex()}")

        # 3: obraz MZQ
        d = tmp / "image"
        d.mkdir()
        img = d / "disk.mzq"
        img.write_bytes(make_mzq_vq1())
        emu = Pipe(exe, d, ["--qd", str(img)])
        try:
            check(emu.call("get_periph_qd").get("type") == "image", "--qd with .mzq inserts an image")
            boot_and_qs(emu, "image")
            emu.call("media_eject", {"slot": "qd"})
        finally:
            emu.close()
        blocks = mzq_blocks(img.read_bytes())
        check(len(blocks) == 4 and blocks[2][0] == 0x00 and len(blocks[2][1]) == 64
              and blocks[3][0] == 0x05, "QS added a header and a body to the MZQ image")
        print(f"  MZQ header of VQS: {blocks[2][1].hex()}")
        expected = mzf_from_qd_header(blocks[2][1], blocks[3][1])
        check(blocks[3][1] == _QS_DATA, "the body in the MZQ image is the saved data")
        check(virt_mzf == expected,
              "VQS.mzf equals the header and body QS wrote to the MZQ image, converted to MZF")
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    emu_test_proc.tmpdir_finish(tmp, ok)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
