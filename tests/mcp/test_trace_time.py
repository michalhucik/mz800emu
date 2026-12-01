#!/usr/bin/env python3
"""E2E test: čas záznamů trace-suite je v celém snímku konzistentní (CLI, bez MCP).

Každý záznam hwlog, iorqlog a intlog nese ``pxclk_total``, ``screens_total``
a ``pxclk_in_screen``; dokumentace formátů slibuje
``pxclk_total = screens_total * pxclk_per_screen + pxclk_in_screen`` a
``pxclk_in_screen`` v rozsahu 0 až ``pxclk_per_screen - 1``. Záznam pořízený
mezi koncem posledního řádku a zpracováním konce snímku (HS_END posledního
řádku, ``--hwlog-hs-decimation 1``) nesl do mz800new ``b540e521`` číslo snímku
o 1 menší (na MZ-800 300 z 300 snímků), na MZ-700 a MZ-1500 místo toho
``pxclk_in_screen`` za koncem snímku.

Pro každou binárku (mz800emu, mz700emu-pal, mz1500emu) vytvoří MZF se
smyčkou ``IN A,(0FEh)`` / ``OUT (0FEh),A`` (volný port, záznamy iorqlog po
celém snímku), spustí ho ``--run-mzf`` s nahráváním všech kanálů, HS hranami
bez decimace a ``--exit-after-frames 20`` a zkontroluje vztah u všech záznamů.
Binárky se hledají v adresáři z proměnné ``MZ_EMU_DIR``, jinak v kořeni
repa; chybějící binárka se přeskočí, bez jediné binárky SKIP.

Proces běží izolovaně (dočasný ``--cfg-dir``/``--work-dir``, ``--no-save-ini``);
zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů

_REPO_ROOT = Path(__file__).resolve().parent.parent.parent
#: Binárky, které test zkouší (každá platforma jednou).
_EXES = ["mz800emu", "mz700emu-pal", "mz1500emu"]
#: Počet snímků záznamu.
_FRAMES = 20
#: Program na 2000h: DI; loop: IN A,(0FEh); OUT (0FEh),A; JR loop.
_PROG = bytes([0xF3, 0xDB, 0xFE, 0xD3, 0xFE, 0x18, 0xFA])


def _find_exe(name):
    """Najde binárku (MZ_EMU_DIR, jinak kořen repa; .exe i bez), jinak None."""
    base = Path(os.environ["MZ_EMU_DIR"]) if os.environ.get("MZ_EMU_DIR") else _REPO_ROOT
    for c in (base / (name + ".exe"), base / name):
        if c.is_file():
            return c
    return None


def _make_mzf(path):
    """MZF s programem _PROG (zavedení i start 2000h)."""
    hdr = bytearray(128)
    hdr[0] = 0x01
    name = b"TRACE TIME\r"
    hdr[1:1 + len(name)] = name
    hdr[0x12:0x14] = len(_PROG).to_bytes(2, "little")
    hdr[0x14:0x16] = (0x2000).to_bytes(2, "little")
    hdr[0x16:0x18] = (0x2000).to_bytes(2, "little")
    path.write_bytes(bytes(hdr) + _PROG)


def _check_channel(trace_dir, name):
    """Zkontroluje jeden kanál. Vrací seznam chyb (prázdný = v pořádku)."""
    manifest = json.loads((trace_dir / f"{name}.json").read_text(encoding="utf-8"))
    pps = manifest["pxclk_per_screen"]
    errors = []
    total = 0
    for chunk in manifest["chunks"]:
        data = (trace_dir / chunk["file"]).read_bytes()
        for off in range(0, len(data) - 23, 24):
            px, screens, px_in = struct.unpack_from("<QII", data, off)
            total += 1
            if px != screens * pps + px_in or px_in >= pps:
                if len(errors) < 3:
                    errors.append(f"{name} record {off // 24}: pxclk_total {px}, screens {screens}, "
                                  f"pxclk_in {px_in}, chip/type {data[off + 16]:02X}h "
                                  f"sub/dir {data[off + 17]:02X}h")
                else:
                    errors.append(None)
    print(f"  {name}: {total} records, {len(errors)} inconsistent")
    if total == 0 and name != "intlog":
        errors.append(f"{name}: no records")
    return [e for e in errors if e]


def run(exe):
    """Záznam jedné platformy. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="trace_time_"))
    ok = False
    try:
        mzf = tmp / "prog.mzf"
        _make_mzf(mzf)
        out = tmp / "rec"
        args = [str(exe), "--headless", "--speed", "max", "--no-save-ini", "--no-version-check",
                f"--cfg-dir={tmp}", f"--work-dir={tmp}", "--run-mzf", str(mzf),
                "--all-traces-mode", "always", "--all-traces-dir", str(out),
                "--iorqlog-save-on-exit", "on", "--intlog-save-on-exit", "on",
                "--hwlog-save-on-exit", "on", "--hwlog-hs-decimation", "1",
                "--exit-after-frames", str(_FRAMES), "--automation-dir", str(tmp / "auto")]
        with open(tmp / "emu.log", "w", encoding="utf-8", errors="replace") as log:
            proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=log,
                                    stderr=subprocess.STDOUT, cwd=str(tmp))
            try:
                rc = proc.wait(timeout=90)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
                print("  FAILED: emulator did not exit within 90 s")
                return False
        if rc != 0:
            print(f"  FAILED: emulator exit code {rc}")
            return False
        errors = []
        for name in ("hwlog", "iorqlog", "intlog"):
            errors += _check_channel(out, name)
        for e in errors:
            print(f"  FAIL: {e}")
        ok = not errors
        print(f"  {'PASS' if ok else 'FAIL'}: pxclk_total = screens_total * pxclk_per_screen + pxclk_in_screen")
        return ok
    finally:
        # po úspěchu smazat, po selhání nechat k rozboru (cesta se vypíše)
        emu_test_proc.tmpdir_finish(tmp, ok)


def main():
    """Vstupní bod: projde dostupné binárky."""
    emu_test_proc.install(deadline_s=280)
    found = [e for e in (_find_exe(n) for n in _EXES) if e]
    if not found:
        print("SKIP: no emulator binary found")
        return 77
    ok = True
    for exe in found:
        ok &= run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
