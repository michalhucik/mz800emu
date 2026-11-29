#!/usr/bin/env python3
"""Kontrola nových verzí při startu: výchozí perioda týdně a první kontrola za týden jen pro start s oknem, žádný dotaz při běhu bez obsluhy.

Nevyplněná perioda kontroly (``[VERSION_CHECK] check_period = UNKNOWN``, nové
INI nebo starší INI bez volby) se při startu s oknem bere jako týdně a jako
poslední kontrola se zapíše dnešek (obojí se uloží do INI), takže první
dotaz na server proběhne nejdřív za týden; okno nastavení kontroly se
neotevírá. Při běhu bez obsluhy (``--headless``, ``--mcp-pipe``,
``--no-version-check``) zůstane nevyplněná a kontrola se nespustí - testy
a skriptované běhy tak nikdy nepošlou dotaz na server. ``--no-version-check``
(i zastaralý alias ``--no-first-run-windows``) navíc nespustí kontrolu ani
podle periody uložené v INI.

Případy bez okna (běží vždy):

  1. ``--headless`` se starším INI (perioda nevyplněná, ``last_check`` = dnes):
     uložené INI má dál ``UNKNOWN``, v logu není ``VERSION_CHECK: Scan URL``
     ani hláška o výchozí periodě;
  2. ``--headless`` bez INI (první start): uložené INI ``UNKNOWN`` a
     ``last_check = 0``, bez ``Scan URL``;
  3. ``--mcp-pipe`` bez INI: totéž po ``shutdown``;
  4. ``--headless`` s ``check_period = NEVER``: hodnota z INI platí dál;
  5. ``--headless --no-version-check`` s ``check_period = WEEKLY`` a
     ``last_check = 0`` (bez volby by kontrola byla na řadě): bez ``Scan URL``,
     v logu hláška o vynechané kontrole, INI beze změny;
  6. totéž se zastaralým aliasem ``--no-first-run-windows``;
  7. ``--mcp-pipe --no-version-check`` s týmž INI: volbu pipe přijme, bez
     ``Scan URL``.

Případy s oknem (jen s ``MZ_GUI_TESTS=1``, otevřou okno, žádný vstup do něj):

  8. okno s ``--no-version-check`` a starším INI: bez hlášky o výchozí
     periodě a bez ``Scan URL``;
  9. okno bez volby se starším INI: v logu je
     ``VERSION_CHECK: check period not set, using the default (7 days)``,
     bez ``Scan URL`` (kontrola týdně není na řadě, ``last_check`` = dnes);
 10. okno bez volby a bez INI (první start): přes MCP TCP ``settings_get``
     ``check_period`` = týdně a ``last_check`` = dnešní den, v logu
     ``VERSION_CHECK: the first check runs in 7 days``, bez ``Scan URL``.
     Okna se po startu ukončí podle vlastního PID.

Pojistka proti síti: všechny běhy mají ``HTTPS_PROXY`` a ``HTTP_PROXY``
nastavené na nepoužívaný místní port (127.0.0.1:9), takže ani chyba
v emulátoru by nevedla na skutečný server. Případ 1 je zařazen první:
se starším INI (``last_check`` = dnes) chyba rozhodnutí změní uloženou
periodu bez pokusu o spojení a test skončí dřív, než by přišly na řadu
případy bez ``last_check``.

Spuštění: ``ctest -R mcp_version_check_first_run``, ručně ``python
tests/mcp/test_version_check_first_run.py``; binárku určí ``MZ_EMU_DIR``
(jinak kořen repa). Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import json
import os
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_snapshot_gdg_event import _find_exe  # noqa: E402

#: Řádek logu, kterým začíná každý pokus o kontrolu verzí (version_check_run_test()).
SCAN = "VERSION_CHECK: Scan URL"
#: Řádek logu po nastavení výchozí periody při startu s oknem.
DEFAULT_LINE = "VERSION_CHECK: check period not set, using the default (7 days)"
#: Řádek logu po zápisu dnešního dne jako poslední kontroly při prvním startu s oknem.
FIRST_CHECK_LINE = "VERSION_CHECK: the first check runs in 7 days"
#: Řádek logu, když --no-version-check (nebo alias) kontrolu při startu vynechá.
SKIPPED_LINE = "VERSION_CHECK: skipped at this start (--no-version-check)"
#: Řádek logu za version_check_init() (emulator_print_hint()).
INIT_DONE = "Tips:"
#: Nepoužívaný místní port jako proxy - pojistka, že žádný dotaz neodejde ven.
DEAD_PROXY = "http://127.0.0.1:9"


class TestFailure(Exception):
    """Selhání ověření."""


def check(cond, msg):
    """Vyhodí TestFailure s textem, když podmínka neplatí; jinak vypíše OK."""
    if not cond:
        raise TestFailure(msg)
    print(f"  OK: {msg}")


def env_no_net():
    """Prostředí potomka s proxy na nepoužívaný místní port."""
    env = dict(os.environ)
    for k in ("HTTPS_PROXY", "HTTP_PROXY", "https_proxy", "http_proxy"):
        env[k] = DEAD_PROXY
    return env


def unix_days():
    """Dnešní den od 1970-01-01 (stejně jako version_check_get_unix_days())."""
    return int(time.time() // 86400)


def parse_ini(path):
    """Soubor konfigurace jako {(sekce, klíč): text hodnoty} (první výskyt)."""
    out = {}
    sect = None
    for ln in path.read_text(encoding="utf-8", errors="replace").splitlines():
        ln = ln.strip()
        if ln.startswith("[") and ln.endswith("]"):
            sect = ln[1:-1]
            continue
        if "=" in ln and sect is not None:
            k, v = ln.split("=", 1)
            out.setdefault((sect, k.strip()), v.strip())
    return out


def write_old_ini(path, period="UNKNOWN", last_check=None):
    """Starší INI: jen sekce [VERSION_CHECK] s periodou a dnem poslední kontroly.

    Hodnoty UNSIGNED čte konfigurace vždy šestnáctkově (cfgmodule.c),
    proto ``0x`` a šestnáctkový zápis dne.

    @param last_check Den poslední kontroly; None = dnešní den.
    """
    day = unix_days() if last_check is None else last_check
    path.write_text(f"[VERSION_CHECK]\ncheck_period = {period}\nlast_check = 0x{day:08x}\n",
                    encoding="utf-8")


def log_text(path):
    """Obsah logu běhu."""
    return path.read_text(encoding="utf-8", errors="replace")


def run_headless(exe, cfg, log_path, extra=(), timeout=90):
    """Běh bez okna do konce procesu; program při konci uloží INI.

    @param extra Další volby příkazové řádky.
    @return návratový kód procesu; výstup je v log_path.
    """
    ini = cfg / "emu.ini"
    args = [str(exe), "--headless", f"--cfg-dir={cfg}", f"--work-dir={cfg}", f"--config={ini}",
            "--speed", "max", "--exit-after-frames", "3"] + list(extra)
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                                cwd=str(cfg), env=env_no_net())
        try:
            return proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            emu_test_proc.kill_proc(proc)
            raise TestFailure(f"emulator did not exit within {timeout} s")


def run_pipe(exe, cfg, log_path, extra=(), timeout=60):
    """Běh v režimu --mcp-pipe: hello, shutdown, konec procesu (INI se uloží).

    @param extra Další volby příkazové řádky.
    @return návratový kód procesu; stderr (log emulátoru) je v log_path.
    """
    ini = cfg / "emu.ini"
    args = [str(exe), "--mcp-pipe", f"--cfg-dir={cfg}", f"--work-dir={cfg}", f"--config={ini}"] + list(extra)
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        proc = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log,
                                text=True, bufsize=1, encoding="utf-8", cwd=str(cfg), env=env_no_net())
        try:
            deadline = time.monotonic() + timeout
            hello = False
            while time.monotonic() < deadline:
                line = proc.stdout.readline()
                if not line:
                    break
                line = line.strip()
                if line.startswith("{") and json.loads(line).get("type") == "hello":
                    hello = True
                    break
            if not hello:
                raise TestFailure("no hello from emulator in pipe mode")
            req = {"type": "request", "req_id": 1, "cmd": "shutdown", "data": {}}
            proc.stdin.write(json.dumps(req) + "\n")
            proc.stdin.flush()
            proc.stdout.read()
            return proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            emu_test_proc.kill_proc(proc)
            raise TestFailure(f"pipe emulator did not exit within {timeout} s")
        finally:
            if proc.poll() is None:
                emu_test_proc.kill_proc(proc)


def wait_init(proc, log_path, timeout):
    """Počká na dokončení inicializace emulátoru (řádek INIT_DONE v logu)."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if INIT_DONE in log_text(log_path):
            return
        if proc.poll() is not None:
            raise TestFailure(f"emulator exited during startup (exit code {proc.returncode})")
        time.sleep(0.2)
    raise TestFailure(f"emulator did not finish its startup within {timeout} s")


def run_window(exe, cfg, log_path, extra, timeout=30):
    """Start s oknem do dokončení inicializace, pak ukončení podle vlastního PID.

    Do okna se nic neposílá. INI se neukládá (--no-save-ini, proces končí kill).

    @return obsah logu.
    """
    ini = cfg / "emu.ini"
    args = [str(exe), "--no-save-ini", f"--cfg-dir={cfg}", f"--work-dir={cfg}",
            f"--config={ini}"] + extra
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                                cwd=str(cfg), env=env_no_net())
    try:
        wait_init(proc, log_path, timeout)
        time.sleep(1.0)  # případná kontrola by se ohlásila hned po inicializaci
    finally:
        emu_test_proc.kill_proc(proc)  # vlastní PID
    return log_text(log_path)


def mcp_settings(port, keys, timeout=20.0):
    """Přečte klíče konfigurace přes MCP TCP ``settings_get``.

    @param keys Klíče ve tvaru "MODULE/element".
    @return {klíč: text hodnoty}.
    """
    deadline = time.monotonic() + timeout
    sock = None
    while time.monotonic() < deadline:
        try:
            sock = socket.create_connection(("127.0.0.1", port), timeout=2.0)
            break
        except OSError:
            time.sleep(0.2)
    if sock is None:
        raise TestFailure(f"cannot connect to MCP TCP port {port}")
    out = {}
    try:
        sock.settimeout(timeout)
        f = sock.makefile("rw", buffering=1, encoding="utf-8", newline="\n")

        def read(pred):
            while True:
                line = f.readline()
                if not line:
                    return None
                line = line.strip()
                if not line.startswith("{"):
                    continue
                msg = json.loads(line)
                if pred(msg):
                    return msg

        if read(lambda m: m.get("type") == "hello") is None:
            raise TestFailure("no hello from emulator over MCP TCP")
        for rid, key in enumerate(keys, start=1):
            f.write(json.dumps({"type": "request", "req_id": rid, "cmd": "settings_get",
                                "data": {"key": key}}) + "\n")
            f.flush()
            resp = read(lambda m, r=rid: m.get("type") == "response" and m.get("req_id") == r)
            if resp is None or not resp.get("success"):
                raise TestFailure(f"settings_get {key} failed ({resp})")
            out[key] = str((resp.get("data") or {}).get("value"))
    finally:
        sock.close()
    return out


def run_window_mcp(exe, cfg, log_path, keys, timeout=30):
    """Start s oknem a MCP TCP serverem: po inicializaci přečte klíče konfigurace, pak ukončení podle PID.

    Do okna se nic neposílá. INI se neukládá (--no-save-ini, proces končí kill).

    @return (obsah logu, {klíč: hodnota}).
    """
    ini = cfg / "emu.ini"
    port = emu_test_proc.free_tcp_port()
    args = [str(exe), "--no-save-ini", f"--cfg-dir={cfg}", f"--work-dir={cfg}",
            f"--config={ini}", f"--mcp-tcp-port={port}"]
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        proc = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT,
                                cwd=str(cfg), env=env_no_net())
    try:
        wait_init(proc, log_path, timeout)
        values = mcp_settings(port, keys)
        time.sleep(1.0)  # případná kontrola by se ohlásila hned po inicializaci
    finally:
        emu_test_proc.kill_proc(proc)  # vlastní PID
    return log_text(log_path), values


def fresh_dir(tmp, name):
    """Nový adresář konfigurace běhu."""
    d = tmp / name
    d.mkdir(parents=True)
    return d


def case_headless_old_ini(exe, tmp):
    print("Case 1: --headless with an older INI (period not set) keeps the period unset")
    cfg = fresh_dir(tmp, "headless_old")
    write_old_ini(cfg / "emu.ini")
    log = cfg / "run.log"
    check(run_headless(exe, cfg, log) == 0, "exit code 0")
    ini = parse_ini(cfg / "emu.ini")
    check(ini.get(("VERSION_CHECK", "check_period")) == "UNKNOWN",
          f"saved check_period stays UNKNOWN ({ini.get(('VERSION_CHECK', 'check_period'))})")
    text = log_text(log)
    check(SCAN not in text, "no version check started")
    check(DEFAULT_LINE not in text, "the default period is not applied")


def case_headless_new_ini(exe, tmp):
    print("Case 2: --headless without an INI (first start) does not check")
    cfg = fresh_dir(tmp, "headless_new")
    log = cfg / "run.log"
    check(run_headless(exe, cfg, log) == 0, "exit code 0")
    ini = parse_ini(cfg / "emu.ini")
    check(ini.get(("VERSION_CHECK", "check_period")) == "UNKNOWN",
          f"saved check_period is UNKNOWN ({ini.get(('VERSION_CHECK', 'check_period'))})")
    last = ini.get(("VERSION_CHECK", "last_check"), "")
    check(last != "" and int(last, 0) == 0, f"saved last_check is 0 ({last})")
    check(SCAN not in log_text(log), "no version check started")


def case_pipe_new_ini(exe, tmp):
    print("Case 3: --mcp-pipe without an INI (first start) does not check")
    cfg = fresh_dir(tmp, "pipe_new")
    log = cfg / "run.log"
    check(run_pipe(exe, cfg, log) == 0, "exit code 0")
    ini = parse_ini(cfg / "emu.ini")
    check(ini.get(("VERSION_CHECK", "check_period")) == "UNKNOWN",
          f"saved check_period is UNKNOWN ({ini.get(('VERSION_CHECK', 'check_period'))})")
    check(SCAN not in log_text(log), "no version check started")


def case_headless_never(exe, tmp):
    print("Case 4: --headless keeps check_period = NEVER from the INI")
    cfg = fresh_dir(tmp, "headless_never")
    write_old_ini(cfg / "emu.ini", "NEVER")
    log = cfg / "run.log"
    check(run_headless(exe, cfg, log) == 0, "exit code 0")
    ini = parse_ini(cfg / "emu.ini")
    check(ini.get(("VERSION_CHECK", "check_period")) == "NEVER",
          f"saved check_period stays NEVER ({ini.get(('VERSION_CHECK', 'check_period'))})")
    check(SCAN not in log_text(log), "no version check started")


def case_no_check_option(exe, tmp, name, option, pipe=False):
    """Volba vynechá kontrolu i s periodou WEEKLY a last_check 0 (bez volby by byla na řadě)."""
    mode = "--mcp-pipe" if pipe else "--headless"
    cfg = fresh_dir(tmp, name)
    write_old_ini(cfg / "emu.ini", "WEEKLY", 0)
    log = cfg / "run.log"
    if pipe:
        rc = run_pipe(exe, cfg, log, [option])
    else:
        rc = run_headless(exe, cfg, log, [option])
    check(rc == 0, f"{mode} {option}: exit code 0")
    text = log_text(log)
    check(SCAN not in text, f"{mode} {option}: no version check started")
    check(SKIPPED_LINE in text, f"{mode} {option}: the check is reported as skipped")
    ini = parse_ini(cfg / "emu.ini")
    check(ini.get(("VERSION_CHECK", "check_period")) == "WEEKLY",
          f"{mode} {option}: saved check_period stays WEEKLY ({ini.get(('VERSION_CHECK', 'check_period'))})")
    last = ini.get(("VERSION_CHECK", "last_check"), "")
    check(last != "" and int(last, 0) == 0, f"{mode} {option}: saved last_check stays 0 ({last})")


def case_window_scripted(exe, tmp):
    print("Case 8 (window): --no-version-check with an older INI keeps the period unset")
    cfg = fresh_dir(tmp, "window_scripted")
    write_old_ini(cfg / "emu.ini")
    text = run_window(exe, cfg, cfg / "run.log", ["--no-version-check"])
    check(DEFAULT_LINE not in text, "the default period is not applied")
    check(SCAN not in text, "no version check started")


def case_window_default(exe, tmp):
    print("Case 9 (window): a start with a window and an older INI uses the weekly default")
    cfg = fresh_dir(tmp, "window_default")
    write_old_ini(cfg / "emu.ini")
    text = run_window(exe, cfg, cfg / "run.log", [])
    check(DEFAULT_LINE in text, "the weekly default period is applied")
    check(SCAN not in text, "no version check started (the last check is from today)")


def case_window_first_start(exe, tmp):
    print("Case 10 (window): the first start sets the last check to today and does not check")
    cfg = fresh_dir(tmp, "window_first")
    text, values = run_window_mcp(exe, cfg, cfg / "run.log",
                                  ["VERSION_CHECK/check_period", "VERSION_CHECK/last_check"])
    period = values["VERSION_CHECK/check_period"]
    check(period.upper() == "WEEKLY", f"check_period is WEEKLY ({period})")
    last = values["VERSION_CHECK/last_check"]
    check(int(last, 0) == unix_days(), f"last_check is today ({last}, today {unix_days()})")
    check(DEFAULT_LINE in text, "the weekly default period is applied")
    check(FIRST_CHECK_LINE in text, "the first check is postponed by a week")
    check(SCAN not in text, "no version check started")


def main():
    emu_test_proc.install(deadline_s=240)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_vcheck_"))
    ok = False
    try:
        case_headless_old_ini(exe, tmp)
        case_headless_new_ini(exe, tmp)
        case_pipe_new_ini(exe, tmp)
        case_headless_never(exe, tmp)
        print("Case 5: --headless --no-version-check skips a due check")
        case_no_check_option(exe, tmp, "headless_nocheck", "--no-version-check")
        print("Case 6: --headless --no-first-run-windows (deprecated alias) skips a due check")
        case_no_check_option(exe, tmp, "headless_alias", "--no-first-run-windows")
        print("Case 7: --mcp-pipe --no-version-check is accepted and skips a due check")
        case_no_check_option(exe, tmp, "pipe_nocheck", "--no-version-check", pipe=True)
        if os.environ.get("MZ_GUI_TESTS") == "1":
            case_window_scripted(exe, tmp)
            case_window_default(exe, tmp)
            case_window_first_start(exe, tmp)
        else:
            print("Cases 8 to 10 (window) skipped: set MZ_GUI_TESTS=1")
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    finally:
        emu_test_proc.tmpdir_finish(tmp, ok)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
