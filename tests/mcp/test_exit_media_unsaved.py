#!/usr/bin/env python3
"""E2E test: ukončení bez GUI s neuloženým obrazem diskety (rc-save E2b).

Úklid při konci emulace naposledy zkusí uložit obrazy FDD a Quick Disku
(media_exit_at_exit()); uvolnění zařízení pak už neukládá. Když uložení
selže, proces vypíše na stderr médium, důvod a buď cestu k úplné kopii
aktuálního obrazu, nebo výslovně, že nová data uložit nejde, a skončí
kódem 5 (AUTOMATION_EXIT_MEDIA_UNSAVED) místo 0; už přidělený nenulový kód
zůstává. ``result.json`` dostane ``exit_code`` 5 a pole ``unsaved_media``.

Změna bez programu jako v ``test_media_discard_unsaved.py``: DSK s chybnou
délkou stopy v hlavičce, emulátor ji při vložení opraví v kopii v paměti
(režim cached) a tu pak ukládá. Chyba uložení je vložená proměnnou prostředí
``MZ800EMU_TEST_SAVE_FAULT`` (generic_driver), profil (``--cfg-dir``) je
v dočasném adresáři případu, takže náhradní kopie jdou do ``<cfg>/rescue``.

Případy:

  1  headless ``--exit-after-frames`` a ``orig_write`` (originál selže
     uprostřed při každém pokusu): kód 5, stderr nese cestu ke kopii, kopie
     = opravený obraz, originál bez zkrácení; ``result.json`` exit_code 5,
     důvod ``frames``, ``unsaved_media`` s ``data`` ``rescued``;
  2  headless ``--exit-after-frames`` a ``rescue_write`` (kopie vedle obrazu
     i náhradní kopie v profilu selžou): kód 5, stderr "cannot be saved and
     is lost", žádná kopie, originál bajtově beze změny, ``data`` ``lost``;
  3  headless ``--exit-after-frames`` bez chyby: kód 0, obraz uložený,
     žádná kopie, ``result.json`` bez ``unsaved_media``;
  4  headless ``--timeout-frames`` (kód 2) a ``orig_write``: kód 2 zůstává
     (konkrétnější), ``result.json`` exit_code 2 a ``unsaved_media``;
  5  headless s MCP TCP a automatizační volbou: kód 5;
  6  ``--mcp-pipe`` a příkaz ``shutdown`` s ``orig_write``: kód 5 na
     ukončeném procesu (převod kódu na konci main_pipe.c), kopie v logu;
  7  ``--mcp-pipe`` a EOF na stdin s ``rescue_write``: kód 5, "lost";
  8  ``--mcp-pipe``, ``shutdown``, ``rescue_write:1`` a obraz jen pro čtení:
     kopie vedle obrazu selže, náhradní vznikne v ``<cfg>/rescue`` a stderr
     ukáže právě ji;
  9  ``--mcp-pipe`` a ``shutdown`` bez chyby: kód 0, obraz uložený.

Proces nesmí čekat na UI: každý běh má krátký časový limit. Zabíjí se jen
vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena nebo build bez testovacích háčků).
"""

import json
import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_media_discard_unsaved import make_dirty_dsk, set_ro, _TSIZE0  # noqa: E402
from test_media_insert_ini import _find_exe, _INI_HEAD  # noqa: E402

#: Proměnná prostředí testovacího vložení chyby (generic_driver_test_save_fault()).
_ENV = "MZ800EMU_TEST_SAVE_FAULT"
#: Kód procesu při neuloženém médiu (AUTOMATION_EXIT_MEDIA_UNSAVED).
_CODE_UNSAVED = 5
#: Limit jednoho běhu; ukončení nesmí čekat na UI.
_RUN_TIMEOUT = 60


def repaired(orig):
    """Obsah obrazu po opravě hlavičky emulátorem (to, co se ukládá)."""
    data = bytearray(orig)
    data[_TSIZE0] = (data[_TSIZE0] - 1) & 0xFF
    return bytes(data)


def norm(path):
    """Cesta s lomítky (emulátor skládá kořen profilu a jméno kopie různými oddělovači)."""
    return str(path).replace(chr(92), "/")


def expect(cond, msg, fails):
    """Zapíše selhání, když podmínka neplatí."""
    if not cond:
        fails.append(msg)
        print(f"  FAIL: {msg}")


class Case:
    """Adresář případu: obraz ``a.dsk``, profil ``cfg`` a INI."""

    def __init__(self, tmp, name):
        self.dir = tmp / name
        self.dir.mkdir()
        self.cfg = self.dir / "cfg"
        self.cfg.mkdir()
        self.ini = self.cfg / "mz800emu.ini"
        self.ini.write_text(_INI_HEAD, encoding="utf-8")
        self.img = self.dir / "a.dsk"
        self.orig = make_dirty_dsk(self.img)
        self.log = self.dir / "emu.log"

    def base_args(self, exe):
        """Společné volby: headless, bez INI, profil a pracovní adresář případu."""
        return [str(exe), "--headless", "--no-save-ini", "--no-version-check",
                f"--cfg-dir={self.cfg}", f"--work-dir={self.dir}", f"--config={self.ini}"]

    def rescues(self):
        """Obnovovací kopie vedle obrazu i v náhradním adresáři profilu."""
        return sorted(self.dir.glob("a.rescue-*.dsk")) + sorted((self.cfg / "rescue").glob("a.rescue-*.dsk"))

    def log_text(self):
        """Celý log procesu (stdout a stderr)."""
        return self.log.read_text(encoding="utf-8", errors="replace")


def env_with(fault):
    """Prostředí procesu s vložením chyby (None = bez)."""
    env = dict(os.environ)
    env.pop(_ENV, None)
    if fault:
        env[_ENV] = fault
    return env


def run_headless(exe, case, fault, extra):
    """Headless běh do konce procesu; vrátí (kód, result.json nebo None, sekundy)."""
    args = case.base_args(exe) + ["--speed", "max", "--fdd0", str(case.img),
                                  "--result-json", "result.json"] + list(extra)
    t0 = time.monotonic()
    with open(case.log, "w", encoding="utf-8", errors="replace") as log:
        proc = subprocess.Popen(args, stdout=log, stderr=subprocess.STDOUT, cwd=str(case.dir),
                                env=env_with(fault))
        try:
            code = proc.wait(timeout=_RUN_TIMEOUT)
        except subprocess.TimeoutExpired:
            emu_test_proc.kill_proc(proc)
            raise RuntimeError(f"{case.dir.name}: the emulator did not exit within {_RUN_TIMEOUT} s")
    res = case.dir / "result.json"
    result = json.loads(res.read_text(encoding="utf-8")) if res.is_file() else None
    return code, result, time.monotonic() - t0


class Pipe:
    """Emulátor v režimu MCP pipe se stderr do logu případu (PipeEmu ho zahazuje)."""

    def __init__(self, exe, case, fault):
        args = [str(exe), "--mcp-pipe"] + case.base_args(exe)[1:]
        self.logf = open(case.log, "w", encoding="utf-8", errors="replace")
        self.proc = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=self.logf, text=True, bufsize=1, encoding="utf-8",
                                     cwd=str(case.dir), env=env_with(fault))
        self.q = queue.Queue()
        threading.Thread(target=self._pump, daemon=True).start()
        self.rid = 0
        if not self._read(20.0, lambda m: m.get("type") == "hello"):
            self.kill()
            raise RuntimeError(f"no hello from the emulator (exit code: {self.proc.poll()})")

    def _pump(self):
        for line in iter(self.proc.stdout.readline, ""):
            self.q.put(line.strip())
        self.q.put(None)

    def _read(self, timeout, pred):
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                line = self.q.get(timeout=max(0.05, deadline - time.time()))
            except queue.Empty:
                return None
            if line is None:
                return None
            if not line.startswith("{"):
                continue
            msg = json.loads(line)
            if pred(msg):
                return msg
        return None

    def call(self, cmd, data=None, timeout=30.0):
        """Request a odpověď (i neúspěšná)."""
        self.rid += 1
        rid = self.rid
        self.proc.stdin.write(json.dumps({"type": "request", "req_id": rid, "cmd": cmd, "data": data or {}}) + "\n")
        self.proc.stdin.flush()
        resp = self._read(timeout, lambda m: m.get("type") == "response" and m.get("req_id") == rid)
        if resp is None:
            raise RuntimeError(f"no response to {cmd} (exit code: {self.proc.poll()})")
        return resp

    def wait(self):
        """Počká na konec procesu (krátký limit, jinak zabije vlastní PID)."""
        try:
            code = self.proc.wait(timeout=_RUN_TIMEOUT)
        except subprocess.TimeoutExpired:
            self.kill()
            raise RuntimeError(f"the emulator did not exit within {_RUN_TIMEOUT} s")
        finally:
            self.logf.close()
        return code

    def kill(self):
        """Zabije vlastní proces (jen PID tohoto procesu)."""
        if self.proc.poll() is None:
            emu_test_proc.kill_proc(self.proc)
        try:
            self.logf.close()
        except Exception:  # noqa: BLE001 - úklid
            pass


def check_rescued(case, log, fails, where="beside"):
    """Kopie aktuálního obrazu existuje, je v logu a originál není zkrácený."""
    found = case.rescues()
    expect(len(found) == 1, f"one rescue copy: {found}", fails)
    if not found:
        return None
    rc = found[0]
    if where == "profile":
        expect(rc.parent == case.cfg / "rescue", f"the copy is in the profile rescue directory: {rc}", fails)
    expect(rc.read_bytes() == repaired(case.orig), "the rescue copy equals the memory image", fails)
    expect(f"the complete current image was saved to '{norm(rc)}'" in norm(log),
           f"stderr names the rescue copy {rc.name}", fails)
    expect(len(case.img.read_bytes()) == len(case.orig), "the image file keeps its length", fails)
    expect("FDD 0" in log, "stderr names the drive", fails)
    return rc


def check_lost(case, log, fails):
    """Žádná kopie, originál beze změny, výslovné hlášení ztráty."""
    expect(case.rescues() == [], f"no rescue copy: {case.rescues()}", fails)
    expect(case.img.read_bytes() == case.orig, "the image file is unchanged", fails)
    expect("FDD 0: the new data cannot be saved and is lost" in log, "stderr says the new data is lost", fails)
    expect("the complete current image was saved" not in log, "stderr does not claim a saved copy", fails)


def check_saved(case, log, fails):
    """Obraz uložený, žádná kopie, žádné hlášení neuloženého média."""
    expect(case.img.read_bytes() == repaired(case.orig), "the image file has the repaired header", fails)
    expect(case.rescues() == [], "no rescue copy", fails)
    expect("with unsaved changes" not in log, "no unsaved media report", fails)


def case_frames_rescued(exe, tmp, fails):
    print("Case 1: headless --exit-after-frames, the image write fails, the copy is kept")
    case = Case(tmp, "1-frames-rescued")
    code, res, secs = run_headless(exe, case, "orig_write", ["--exit-after-frames", "5"])
    log = case.log_text()
    expect(code == _CODE_UNSAVED, f"exit code {_CODE_UNSAVED} ({code})", fails)
    rc = check_rescued(case, log, fails)
    expect(res is not None and res["exit_code"] == _CODE_UNSAVED and res["reason"] == "frames",
           f"result.json exit_code 5, reason frames ({res and (res['exit_code'], res['reason'])})", fails)
    um = (res or {}).get("unsaved_media") or []
    expect(len(um) == 1 and um[0]["medium"] == "FDD 0" and um[0]["kind"] == "fdd" and um[0]["data"] == "rescued"
           and rc is not None and norm(um[0]["rescue_copy"]) == norm(rc) and Path(um[0]["path"]).name == "a.dsk",
           f"result.json unsaved_media ({um})", fails)
    expect(any("unsaved" in w for w in (res or {}).get("warnings") or []), "result.json warning", fails)
    expect(f"exit code {_CODE_UNSAVED}" in log, "stderr summary with the exit code", fails)
    print(f"  ({secs:.1f} s)")


def case_frames_lost(exe, tmp, fails):
    print("Case 2: headless --exit-after-frames, both rescue copies fail")
    case = Case(tmp, "2-frames-lost")
    code, res, _ = run_headless(exe, case, "rescue_write", ["--exit-after-frames", "5"])
    log = case.log_text()
    expect(code == _CODE_UNSAVED, f"exit code {_CODE_UNSAVED} ({code})", fails)
    check_lost(case, log, fails)
    um = (res or {}).get("unsaved_media") or []
    expect(len(um) == 1 and um[0]["data"] == "lost" and um[0]["rescue_copy"] is None,
           f"result.json unsaved_media lost ({um})", fails)


def case_frames_ok(exe, tmp, fails):
    print("Case 3: headless --exit-after-frames without a fault keeps exit code 0")
    case = Case(tmp, "3-frames-ok")
    code, res, _ = run_headless(exe, case, None, ["--exit-after-frames", "5"])
    expect(code == 0, f"exit code 0 ({code})", fails)
    check_saved(case, case.log_text(), fails)
    expect(res is not None and res["exit_code"] == 0 and "unsaved_media" not in res,
           f"result.json exit_code 0 without unsaved_media ({res and res.get('exit_code')})", fails)


def case_timeout_keeps_code(exe, tmp, fails):
    print("Case 4: headless --timeout-frames keeps its more specific exit code 2")
    case = Case(tmp, "4-timeout")
    code, res, _ = run_headless(exe, case, "orig_write", ["--timeout-frames", "5"])
    expect(code == 2, f"exit code 2 ({code})", fails)
    check_rescued(case, case.log_text(), fails)
    um = (res or {}).get("unsaved_media") or []
    expect(res is not None and res["exit_code"] == 2 and res["reason"] == "timeout" and len(um) == 1,
           f"result.json exit_code 2 with unsaved_media ({res and res.get('exit_code')}, {um})", fails)


def case_tcp(exe, tmp, fails):
    print("Case 5: headless with MCP TCP and an automation option")
    case = Case(tmp, "5-tcp")
    port = emu_test_proc.free_tcp_port()
    code, res, _ = run_headless(exe, case, "orig_write", [f"--mcp-tcp-port={port}", "--exit-after-frames", "5"])
    expect(code == _CODE_UNSAVED, f"exit code {_CODE_UNSAVED} ({code})", fails)
    check_rescued(case, case.log_text(), fails)


def pipe_case(exe, tmp, name, fault, end, fails, readonly=False):
    """Pipe: vložit obraz, případně ho chránit, ukončit (`shutdown` nebo EOF); vrátí (kód, případ, log)."""
    case = Case(tmp, name)
    emu = Pipe(exe, case, fault)
    try:
        r = emu.call("media_insert", {"slot": "fdc0_fd0", "path": str(case.img)})
        expect(r.get("success"), f"media_insert: {r.get('error')}", fails)
        if readonly:
            set_ro(case.img, True)
        if end == "shutdown":
            r = emu.call("shutdown", timeout=10.0)
            expect(r.get("success"), "shutdown accepted", fails)
        else:
            emu.proc.stdin.close()
        code = emu.wait()
    finally:
        emu.kill()
        if readonly:
            set_ro(case.img, False)
    return code, case, case.log_text()


def case_pipe_shutdown(exe, tmp, fails):
    print("Case 6: --mcp-pipe shutdown, the image write fails")
    code, case, log = pipe_case(exe, tmp, "6-pipe-shutdown", "orig_write", "shutdown", fails)
    expect(code == _CODE_UNSAVED, f"exit code {_CODE_UNSAVED} of the ended process ({code})", fails)
    check_rescued(case, log, fails)


def case_pipe_eof(exe, tmp, fails):
    print("Case 7: --mcp-pipe EOF on stdin, both rescue copies fail")
    code, case, log = pipe_case(exe, tmp, "7-pipe-eof", "rescue_write", "eof", fails)
    expect(code == _CODE_UNSAVED, f"exit code {_CODE_UNSAVED} ({code})", fails)
    check_lost(case, log, fails)


def case_pipe_fallback(exe, tmp, fails):
    print("Case 8: --mcp-pipe, the copy beside the image fails, the profile copy is kept")
    code, case, log = pipe_case(exe, tmp, "8-pipe-fallback", "rescue_write:1", "shutdown", fails, readonly=True)
    expect(code == _CODE_UNSAVED, f"exit code {_CODE_UNSAVED} ({code})", fails)
    check_rescued(case, log, fails, where="profile")
    expect(case.img.read_bytes() == case.orig, "the read-only image is unchanged", fails)


def case_pipe_ok(exe, tmp, fails):
    print("Case 9: --mcp-pipe shutdown without a fault keeps exit code 0")
    code, case, log = pipe_case(exe, tmp, "9-pipe-ok", None, "shutdown", fails)
    expect(code == 0, f"exit code 0 ({code})", fails)
    check_saved(case, log, fails)



def _hooks_missing():
    """True = binárka je bez testovacích háčků (MZ800EMU_TEST_HOOKS_BUILT=0 z CMake, volba MZ_TEST_HOOKS OFF)."""
    return os.environ.get("MZ800EMU_TEST_HOOKS_BUILT", "1") == "0"

def main():
    if _hooks_missing():
        print("SKIP: built without test hooks (MZ_TEST_HOOKS=OFF)")
        return 77
    emu_test_proc.install(deadline_s=280)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    fails = []
    tmp = Path(tempfile.mkdtemp(prefix="mz-exit-unsaved-"))
    for fn in (case_frames_rescued, case_frames_lost, case_frames_ok, case_timeout_keeps_code, case_tcp,
               case_pipe_shutdown, case_pipe_eof, case_pipe_fallback, case_pipe_ok):
        n = len(fails)
        try:
            fn(exe, tmp, fails)
        except RuntimeError as e:
            fails.append(f"{fn.__name__}: {e}")
            print(f"  FAIL: {e}")
        if len(fails) > n:
            # konec logu pro diagnózu
            logs = sorted(tmp.glob("*/emu.log"), key=lambda p: p.stat().st_mtime)
            if logs:
                print(logs[-1].read_text(encoding="utf-8", errors="replace")[-1500:])
    if fails:
        print(f"FAIL: {len(fails)} check(s); artifacts kept in {tmp}")
        return 1
    shutil.rmtree(tmp, ignore_errors=True)
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
