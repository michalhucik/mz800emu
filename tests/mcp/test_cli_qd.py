#!/usr/bin/env python3
"""E2E test: CLI volby Quick Disku --qd a --qd-readonly.

Ověřuje na skutečném emulátoru (mz1500emu celý scénář, mz800emu a mz700emu-pal
vložení obrazu, chybu voleb a vadné QDF; chybějící binárka se přeskočí):

  1  obraz .mzq (MCP pipe, INI s jiným obrazem a výchozím Unicardem):
     ``--qd new.mzq --qd-readonly`` nahradí obraz z INI, mechanika přejde ze
     zavaděče Unicard na MZ-1F11 (typ image), ``get_periph_qd`` a
     ``media_state`` ukážou obraz chráněný proti zápisu (user_readonly);
     po ukončení je v INI cesta z CLI a ochrana z CLI v INI není
  2  obraz .qdf (syntetický, vyrobí ho test jako mcp_mz1500_qdf): vložený
     jako stopa a zapisovatelný (od etapy E4b qd-lib QDF chráněný není)
  3  adresář se souborem MZF: virtuální Quick Disk (typ virtual), cesta
     v INI (mz1f11_virtual_filepath); s ``--qd-readonly`` stav chráněný
  4  ``--no-save-ini``: INI po ukončení beze změny
  5  ``--run-mzf prog.mzf --run-mzf-device qd --qd x.mzq`` (headless bez MCP,
     pipe ``--run-mzf`` nezná, ``--exit-after-frames``): konec s kódem 0,
     výpis ohlásí vložený disk, ``result.json`` má PC ve smyčce programu
     a BC = 0300h
  6  chyby (headless bez MCP): chybějící soubor a ``--qd`` dvakrát = kód 1
     před startem (stejný kód jako ``--fdd`` s chybějícím souborem); QDF bez
     stopy (jen hlavička 16 B) = kód 3 při startu (stejný kód jako ``--fdd``
     s vadným obrazem)

Procesy izolované (dočasný ``--cfg-dir`` / ``--work-dir``, vlastní INI);
zabíjí se jen vlastní PID. Žádné cizí obrazy, vše vyrábí test. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (žádná binárka).
"""

import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import TestFailure, check, _find_exe  # noqa: E402
from test_mz1500_qdf import make_qdf  # noqa: E402

#: Kořen repa (pracovní adresář emulátoru).
_REPO_ROOT = Path(__file__).resolve().parents[2]
#: Velikost nového obrazu MZQ (QDISK_FORMAT_SIZE v qdisk.h).
_MZQ_SIZE = 82958
#: Bit QDSTS_IMG_READY a QDSTS_IMG_READONLY ve stavu mechaniky (qdisk.h).
_ST_READY = 0x01
_ST_RO = 0x08
#: Adresa programu z --run-mzf (JR $).
_PROG_ADDR = 0x1200


def _make_mzf(path):
    """MZF typu OBJ: tělo JR $ na _PROG_ADDR."""
    body = bytes([0x18, 0xFE])
    hdr = bytearray(128)
    hdr[0] = 0x01
    hdr[1:18] = b"QDCLI\r".ljust(17, b"\r")
    hdr[18:20] = len(body).to_bytes(2, "little")
    hdr[20:22] = _PROG_ADDR.to_bytes(2, "little")
    hdr[22:24] = _PROG_ADDR.to_bytes(2, "little")
    path.write_bytes(bytes(hdr) + body)


def _args(exe, d, ini):
    """Společné argumenty: headless, izolované prostředí."""
    return [str(exe), "--headless", "--no-version-check",
            f"--cfg-dir={d}", f"--work-dir={d}", f"--config={ini}"]


class Pipe:
    """Emulátor v pipe módu s vlastními volbami (INI se při konci ukládá)."""

    @emu_test_proc.kill_on_init_failure
    def __init__(self, exe, d, ini, extra):
        self.proc = subprocess.Popen(_args(exe, d, ini) + ["--mcp-pipe"] + extra,
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE,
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

    def call(self, cmd, data=None):
        """Pošle request a vrátí data úspěšné response (jinak TestFailure)."""
        self.rid += 1
        rid = self.rid
        self.proc.stdin.write(json.dumps({"type": "request", "req_id": rid, "cmd": cmd,
                                          "data": data or {}}) + "\n")
        self.proc.stdin.flush()
        resp = self._read(lambda m: m.get("type") == "response" and m.get("req_id") == rid, 30.0)
        if resp is None or not resp.get("success"):
            raise TestFailure(f"{cmd} failed: {resp and resp.get('error')}")
        return resp.get("data") or {}

    def close(self):
        """Řádný konec přes shutdown (uloží INI), jinak zabije vlastní PID."""
        try:
            self.call("shutdown")
            self.proc.wait(timeout=20.0)
        except Exception:  # noqa: BLE001 - úklid nesmí zakrýt výsledek
            self.proc.kill()  # vlastní PID
            self.proc.wait()


def _ini_value(ini, section, key):
    """Hodnota klíče v sekci INI (None = chybí)."""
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


def _same_path(value, path):
    """Shoduje se cesta z INI se souborem? (lomítka a velikost písmen podle OS)."""
    return value is not None and os.path.normcase(os.path.normpath(value)) == \
        os.path.normcase(os.path.normpath(str(path)))


def _qd(emu):
    """Stav mechaniky (get_periph_qd) a slot qd z media_state."""
    qd = emu.call("get_periph_qd")
    slots = {s["slot"]: s for s in emu.call("media_state")["slots"]}
    return qd, slots.get("qd", {})


def case_image(exe, d):
    """Scénáře 1 a 2: obraz .mzq s --qd-readonly a obraz .qdf."""
    old, new = d / "old.mzq", d / "new.mzq"
    old.write_bytes(bytes(_MZQ_SIZE))
    new.write_bytes(bytes(_MZQ_SIZE))
    ini = d / "img.ini"
    ini.write_text(f"[QDISK]\nmz1f11_std_filepath = {old.as_posix()}\n", encoding="utf-8")
    emu = Pipe(exe, d, ini, ["--qd", str(new), "--qd-readonly"])
    try:
        qd, slot = _qd(emu)
        print(f"  --qd new.mzq --qd-readonly: {qd.get('type')} status {qd.get('status')} "
              f"name {qd.get('image_basename')} ro {qd.get('readonly')} user {qd.get('user_readonly')} "
              f"fs {qd.get('fs_readonly')}; media_state {slot}")
        check(qd.get("type") == "image" and qd.get("status", 0) & _ST_READY
              and qd.get("image_basename") == "new.mzq",
              "the image from --qd replaces the one from the INI, the drive is MZ-1F11 (was the Unicard boot loader)")
        check(qd.get("readonly") is True and qd.get("user_readonly") is True and qd.get("fs_readonly") is False,
              "--qd-readonly write-protects the drive")
        check(slot.get("inserted") and slot.get("ro") is True and Path(slot.get("path", "")).name == "new.mzq",
              "media_state slot qd shows the image write-protected")
    finally:
        emu.close()
    check(_same_path(_ini_value(ini, "QDISK", "mz1f11_std_filepath"), new),
          "the --qd path is saved to the INI like an image inserted from the menu")
    check(_ini_value(ini, "QDISK", "mz1f11_write_protected") == "0",
          "--qd-readonly is not saved to the INI")

    qdf = d / "test.qdf"
    qdf.write_bytes(make_qdf())
    ini2 = d / "qdf.ini"
    ini2.write_text("", encoding="utf-8")
    emu = Pipe(exe, d, ini2, ["--qd", str(qdf), "--no-save-ini"])
    try:
        qd, _ = _qd(emu)
        check(qd.get("type") == "image" and qd.get("status", 0) & _ST_READY
              and qd.get("image_basename") == "test.qdf"
              and qd.get("readonly") is False and qd.get("fs_readonly") is False
              and qd.get("user_readonly") is False,
              f"--qd with a .qdf image: inserted, writable ({qd})")
    finally:
        emu.close()


def case_dir_and_ini(exe, d):
    """Scénáře 3 a 4: adresář (virtuální QD) a --no-save-ini."""
    vdir = d / "vqd"
    vdir.mkdir()
    _make_mzf(vdir / "prog.mzf")
    ini = d / "dir.ini"
    ini.write_text("", encoding="utf-8")
    emu = Pipe(exe, d, ini, ["--qd", str(vdir)])
    try:
        qd, _ = _qd(emu)
        print(f"  --qd <dir>: {qd.get('type')} status {qd.get('status')}")
        check(qd.get("type") == "virtual" and qd.get("status", 0) & _ST_READY
              and not qd.get("status", 0) & _ST_RO,
              "--qd with a directory inserts a virtual Quick Disk (writable)")
    finally:
        emu.close()
    check(_same_path(_ini_value(ini, "QDISK", "mz1f11_virtual_filepath"), vdir),
          "the directory path is saved to the INI")
    emu = Pipe(exe, d, ini, ["--qd", str(vdir), "--qd-readonly", "--no-save-ini"])
    try:
        qd, _ = _qd(emu)
        check(qd.get("type") == "virtual" and qd.get("status", 0) & _ST_RO,
              f"--qd-readonly also protects a virtual Quick Disk (status {qd.get('status')})")
    finally:
        emu.close()

    other = d / "other.mzq"
    other.write_bytes(bytes(_MZQ_SIZE))
    before = ini.read_text(encoding="utf-8")
    emu = Pipe(exe, d, ini, ["--qd", str(other), "--no-save-ini"])
    try:
        qd, _ = _qd(emu)
        check(qd.get("image_basename") == "other.mzq", "--qd with --no-save-ini inserts the image")
    finally:
        emu.close()
    check(ini.read_text(encoding="utf-8") == before, "with --no-save-ini the INI is unchanged")


def case_run_mzf(exe, d):
    """Scénář 5: --run-mzf s --run-mzf-device qd a disk z --qd (headless bez MCP)."""
    img = d / "run.mzq"
    img.write_bytes(bytes(_MZQ_SIZE))
    prog = d / "prog.mzf"
    _make_mzf(prog)
    ini = d / "run.ini"
    ini.write_text("", encoding="utf-8")
    res = d / "run-result.json"
    rc, out = _run(exe, d, ini, ["--qd", str(img), "--run-mzf", str(prog), "--run-mzf-device", "qd",
                                 "--speed", "max", "--exit-after-frames", "20", f"--result-json={res}"])
    check(rc == 0, f"--qd with --run-mzf --run-mzf-device qd: exit code {rc}")
    check(f"CLI --qd: image {img.as_posix()} inserted" in out.replace("\\", "/"),
          "the emulator reports the Quick Disk from --qd as inserted")
    cpu = json.loads(res.read_text(encoding="utf-8")).get("cpu") or {}
    check(cpu.get("pc") in (_PROG_ADDR, _PROG_ADDR + 1) and cpu.get("bc") == 0x0300,
          f"--run-mzf program runs with BC = 0300h (PC {cpu.get('pc', 0):04X}, BC {cpu.get('bc', 0):04X})")


def _run(exe, d, ini, extra, timeout=60.0):
    """Spustí headless emulátor bez MCP; vrátí (kód, výstup)."""
    p = subprocess.run(_args(exe, d, ini) + ["--no-save-ini"] + extra, capture_output=True,
                       text=True, encoding="utf-8", errors="replace", timeout=timeout,
                       cwd=str(_REPO_ROOT))
    return p.returncode, p.stdout + p.stderr


def case_errors(exe, d):
    """Scénář 6: chyby voleb a vadný obraz, kódy jako u --fdd."""
    ini = d / "err.ini"
    ini.write_text("", encoding="utf-8")
    good = d / "good.mzq"
    good.write_bytes(bytes(_MZQ_SIZE))
    bad_qdf = d / "notrack.qdf"
    bad_qdf.write_bytes(b"-QD format-" + bytes([0xFF] * 5))
    bad_dsk = d / "bad.dsk"
    bad_dsk.write_bytes(b"not a DSK image")
    rc_fdd_missing, _ = _run(exe, d, ini, ["--fdd", f"0={d / 'missing.dsk'}"])
    rc_fdd_bad, _ = _run(exe, d, ini, ["--fdd", f"0={bad_dsk}"])
    cases = (
        (["--qd", str(d / "missing.mzq")], rc_fdd_missing, "Quick Disk image file or directory not found"),
        (["--qd", str(good), "--qd", str(good)], rc_fdd_missing, "--qd is given more than once"),
        (["--qd", str(bad_qdf)], rc_fdd_bad, "--qd: cannot open Quick Disk image"),
    )
    print(f"  --fdd exit codes: missing file {rc_fdd_missing}, bad image {rc_fdd_bad}")
    check(rc_fdd_missing == 1 and rc_fdd_bad == 3, "--fdd reference exit codes are 1 and 3")
    for extra, code, text in cases:
        rc, out = _run(exe, d, ini, extra)
        check(rc == code and text in out,
              f"{' '.join(extra[:1])} {Path(extra[-1]).name}: exit code {rc} (same as --fdd: {code}), "
              f"message '{text}'")


def main():
    emu_test_proc.install(deadline_s=400)
    exes = [(n, _find_exe(n)) for n in ("mz1500emu", "mz800emu", "mz700emu-pal")]
    exes = [(n, e) for n, e in exes if e is not None]
    if not exes:
        print("SKIP: no emulator binary found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_cli_qd_"))
    ok = False
    try:
        for name, exe in exes:
            print(f"\n=== {exe.name} ===")
            d = tmp / name
            d.mkdir()
            case_image(exe, d)
            if name == "mz1500emu":
                case_dir_and_ini(exe, d)
                case_run_mzf(exe, d)
            case_errors(exe, d)
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    emu_test_proc.tmpdir_finish(tmp, ok)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
