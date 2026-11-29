#!/usr/bin/env python3
"""E2E test: volby příkazové řádky s cestou se znaky mimo kódovou stránku ANSI (krok S33).

Na Windows je argv z ``main()`` v kódové stránce ANSI (CRT ho rozloží
z ``GetCommandLineA()``; znak bez obrazu ve stránce je ``?``, některé dostanou
náhradu best fit - změřeno sondou S33). ``sdlapp_options_init()`` bere
argumenty v UTF-8 z ``g_win32_get_command_line()``. Do kroku S33 se argument,
který byl po převodu celý v ASCII (např. ``C:/.../????-?``), s UTF-8 neshodoval
a nahrazení celého argv se zahodilo: INI z ``--cfg-dir`` / ``--config`` se
nenačetlo ani neuložilo (změřeno v kroku S32), stejně ``--run-mzf``,
``--replay`` a ``--imgui-ini``.

Složky (v kódové stránce 1250, česká Windows):
  ``файл-テ``      obraz v ANSI celý v ASCII (``????-?``) - dřív selhalo;
  ``файл-テープ``  "ー" dá best fit 97h, argument tedy není celý v ASCII -
                   fungovalo i dřív (hlídá, že to platí dál).

Pro každou složku a dvě prostředí (bez ``LANG`` / ``LC_*`` jako z Průzkumníka,
a ``LANG`` = ``LC_ALL`` = ``cs_CZ.UTF-8`` jako shell MSYS2):

  A  MCP pipe s ``--cfg-dir``, ``--work-dir`` a ``--config`` ve složce: hodnota
     z INI se použije (``settings_get CMT/dir_order`` = ``time``) a po
     ``settings_set`` + ``shutdown`` je v INI uložená (``name``);
  B  headless ``--run-mzf <složka>/prog.mzf --exit-on-pc 1203h``: MZF se spustil
     (kód 0, spouštěč ``--exit-on-pc``, ``inputs.run_mzf`` = cesta v UTF-8);
  C  headless ``--replay <složka>/rec.mzr --replay-verify``: záznam
     (pořízený v ASCII složce a zkopírovaný) se přehrál (kód 0, ``replay_end``);
  D  jen s ``MZ_GUI_TESTS=1`` (otevře okno, do okna se nic neposílá):
     GUI s ``--imgui-ini=<složka>/ui.ini``: ImGui soubor zapíše (sekce
     ``[Window]``, do 40 s), pak se proces ukončí podle PID; bez proměnné
     se D vypíše jako SKIP.

Proces běží izolovaně (dočasné adresáře, ``--no-save-ini`` kromě A); zabíjí
se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import PipeEmu  # noqa: E402
from test_run_mzf_state import TestFailure  # noqa: E402

_REPO_ROOT = Path(__file__).resolve().parent.parent.parent

#: Proměnné locale, které se pro běh odstraní nebo nastaví.
_LOCALE_VARS = ("LANG", "LANGUAGE", "LC_ALL", "LC_CTYPE", "LC_MESSAGES")

#: Prostředí běhů: jméno a proměnné navíc.
_ENVS = [("no LANG, no LC_*", {}),
         ("LANG=LC_ALL=cs_CZ.UTF-8", {"LANG": "cs_CZ.UTF-8", "LC_ALL": "cs_CZ.UTF-8"})]

#: Složky s cestami (viz docstring).
_DIRS = ["файл-テ", "файл-テープ"]

#: Program MZF na 1200h: 3x NOP, JR $ (--exit-on-pc 1203h).
_PROG = bytes.fromhex("000000" "18FE")


def _find_exe(name):
    """Najde binárku v kořeni repa (s příponou .exe i bez), jinak None."""
    for c in (_REPO_ROOT / (name + ".exe"), _REPO_ROOT / name):
        if c.is_file():
            return c
    return None


def _env(extra):
    """Prostředí podprocesu: bez proměnných locale, plus ``extra``."""
    env = {k: v for k, v in os.environ.items() if k not in _LOCALE_VARS and not k.startswith("LC_")}
    env.update(extra)
    return env


def _make_mzf(path):
    """MZF typ 01h, jméno S33ARGS, načtení i start 1200h."""
    hdr = bytearray(128)
    hdr[0] = 0x01
    name = b"S33ARGS\r"
    hdr[1:1 + len(name)] = name
    hdr[0x12:0x14] = len(_PROG).to_bytes(2, "little")
    hdr[0x14:0x16] = (0x1200).to_bytes(2, "little")
    hdr[0x16:0x18] = (0x1200).to_bytes(2, "little")
    path.write_bytes(bytes(hdr) + _PROG)


def _ascii_cfg(base, name):
    """ASCII konfigurační adresář s INI bez automatických breakpointů."""
    cfg = base / name
    cfg.mkdir()
    ini = cfg / "emu.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n", encoding="utf-8")
    return cfg, ini


def _batch(exe, base, name, args, env, timeout=90):
    """Běh bez MCP do konce procesu (ASCII --cfg-dir); vrátí (kód, result.json, log)."""
    d = base / name
    d.mkdir()
    cfg, ini = _ascii_cfg(d, "cfg")
    res = d / "result.json"
    cmd = [str(exe), "--no-save-ini", "--no-version-check", f"--cfg-dir={cfg}", f"--work-dir={d}",
           f"--config={ini}", f"--result-json={res}"] + [str(a) for a in args]
    log = d / "emu.log"
    with open(log, "w", encoding="utf-8", errors="replace") as f:
        proc = subprocess.Popen(cmd, stdout=f, stderr=subprocess.STDOUT, cwd=str(d), env=env)
        try:
            code = proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            emu_test_proc.kill_proc(proc)
            raise TestFailure(f"{name}: emulator did not exit within {timeout} s")
    result = json.loads(res.read_text(encoding="utf-8")) if res.is_file() else None
    return code, result, log.read_text(encoding="utf-8", errors="replace")


def _log_tail(text):
    """Řádky logu s chybou (pro výpis při selhání)."""
    keys = ("rror", "an't", "annot", "not found", "nvalid")
    return " | ".join(ln.strip() for ln in text.splitlines() if any(k in ln for k in keys))[:400]


def _record(exe, base):
    """Záznam vstupů v ASCII složce (MCP pipe); vrátí cestu k .mzr."""
    cfg, ini = _ascii_cfg(base, "rec")
    rec = cfg / "rec.mzr"
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": 10, "description": "s33"})
        if st.get("mode") != "recording":
            raise TestFailure(f"recording did not start ({st})")
        r = emu.call("run", {"frames": 40})
        emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 20000}, timeout=30.0)
        st = emu.call("replay_record_stop")
        if st.get("outcome") != "recorded":
            raise TestFailure(f"recording was not saved ({st.get('outcome_message')})")
    finally:
        emu.close()
    return rec


def _part_a(exe, d, env, failed, title):
    """A: INI v --cfg-dir / --config ve složce: čte i ukládá."""
    cfg = d / "cfg"
    cfg.mkdir()
    ini = cfg / "emu.ini"
    ini.write_text("[CMT]\ndir_order = time\n[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n", encoding="utf-8")
    saved = dict(os.environ)
    os.environ.clear()
    os.environ.update(env)
    try:
        emu = PipeEmu(exe, cfg, ini, save_ini=True)
    finally:
        os.environ.clear()
        os.environ.update(saved)
    try:
        got = emu.call("settings_get", {"key": "CMT/dir_order"}).get("value")
        ok = got == "time"
        print(f"  A settings_get CMT/dir_order = {got!r}: {'ok' if ok else 'FAIL'}")
        if not ok:
            failed.append(f"{title} A: the value from the INI was not used ({got!r})")
        emu.call("settings_set", {"key": "CMT/dir_order", "value": "name"})
    except TestFailure as e:
        failed.append(f"{title} A: {e}")
    finally:
        emu.close()
    text = ini.read_text(encoding="utf-8", errors="replace")
    sec = text.split("[CMT]", 1)[1].split("\n[", 1)[0] if "[CMT]" in text else ""
    order = [ln.split("=", 1)[1].strip() for ln in sec.splitlines() if ln.split("=", 1)[0].strip() == "dir_order"]
    ok = order == ["name"]
    print(f"  A INI after exit: dir_order {order}: {'ok' if ok else 'FAIL'}")
    if not ok:
        failed.append(f"{title} A: the INI was not saved on exit (dir_order {order})")


def _part_b(exe, base, d, env, failed, title):
    """B: --run-mzf ve složce: program se spustil."""
    mzf = d / "prog.mzf"
    _make_mzf(mzf)
    code, res, log = _batch(exe, base, "b", ["--headless", "--speed", "max", "--run-mzf", mzf,
                                             "--exit-on-pc", "1203h", "--timeout-frames", "200"], env)
    trig = (res or {}).get("trigger") or {}
    run_mzf = ((res or {}).get("inputs") or {}).get("run_mzf")
    ok = code == 0 and trig.get("option") == "--exit-on-pc" and run_mzf is not None and Path(run_mzf) == mzf
    print(f"  B --run-mzf: exit code {code}, trigger {trig.get('option')}, inputs.run_mzf {run_mzf!r}: "
          f"{'ok' if ok else 'FAIL'}")
    if not ok:
        failed.append(f"{title} B: --run-mzf (exit code {code}, run_mzf {run_mzf!r}; {_log_tail(log)})")


def _part_c(exe, base, d, rec, env, failed, title):
    """C: --replay ve složce: záznam se přehrál."""
    mzr = d / "rec.mzr"
    shutil.copy2(rec, mzr)
    code, res, log = _batch(exe, base, "c", ["--headless", "--replay", mzr, "--replay-verify"], env)
    reason = (res or {}).get("reason")
    ok = code == 0 and reason == "replay_end"
    print(f"  C --replay: exit code {code}, reason {reason}: {'ok' if ok else 'FAIL'}")
    if not ok:
        failed.append(f"{title} C: --replay (exit code {code}, reason {reason}; {_log_tail(log)})")


def _part_d(exe, base, d, env, failed, title):
    """D: --imgui-ini ve složce (GUI, jen s MZ_GUI_TESTS=1)."""
    if os.environ.get("MZ_GUI_TESTS") != "1":
        print("  D --imgui-ini: SKIP (set MZ_GUI_TESTS=1, opens a window)")
        return
    ui = d / "ui.ini"
    w = base / "d"
    w.mkdir()
    cfg, ini = _ascii_cfg(w, "cfg")
    cmd = [str(exe), "--no-save-ini", "--no-version-check", f"--cfg-dir={cfg}", f"--work-dir={w}",
           f"--config={ini}", f"--imgui-ini={ui}"]
    # GUI po --exit-after-frames jen pozastaví emulaci a běží dál; ImGui soubor
    # zapíše sám (po změně nastavení oken, IniSavingRate 5 s). Čeká se na soubor,
    # pak se ukončí vlastní PID.
    log = w / "emu.log"
    with open(log, "w", encoding="utf-8", errors="replace") as f:
        proc = subprocess.Popen(cmd, stdout=f, stderr=subprocess.STDOUT, cwd=str(w), env=env)
        try:
            deadline = time.monotonic() + 40.0
            while time.monotonic() < deadline and not ui.is_file() and proc.poll() is None:
                time.sleep(0.5)
            time.sleep(0.5)
        finally:
            emu_test_proc.kill_proc(proc)
    text = ui.read_text(encoding="utf-8", errors="replace") if ui.is_file() else ""
    ok = "[Window]" in text
    print(f"  D --imgui-ini: file {ui.is_file()} ({len(text)} chars): {'ok' if ok else 'FAIL'}")
    if not ok:
        written = sorted(p.name for p in w.rglob("*imgui*.ini")) + sorted(p.name for p in base.glob("*/ui.ini"))
        failed.append(f"{title} D: --imgui-ini (file {ui.is_file()}, other ImGui files {written}; "
                      f"{_log_tail(log.read_text(encoding='utf-8', errors='replace'))})")


def run(exe, tmp):
    """Všechny části pro obě složky a obě prostředí; selhání sbírá, aby byl vidět každý."""
    rec = _record(exe, tmp)
    failed = []
    i = 0
    for env_title, extra in _ENVS:
        env = _env(extra)
        for name in _DIRS:
            title = f"{env_title}, folder {name}"
            print(title)
            base = tmp / f"run{i}"
            base.mkdir()
            i += 1
            d = base / name
            d.mkdir()
            for part in (lambda: _part_a(exe, d, env, failed, title),
                         lambda: _part_b(exe, base, d, env, failed, title),
                         lambda: _part_c(exe, base, d, rec, env, failed, title),
                         lambda: _part_d(exe, base, d, env, failed, title)):
                try:
                    part()
                except TestFailure as e:
                    failed.append(f"{title}: {e}")
    if failed:
        raise TestFailure(f"{len(failed)} check(s) failed: {'; '.join(failed)}")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    emu_test_proc.install(deadline_s=290)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_utf8_args_"))
    ok = False
    try:
        run(exe, tmp)
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    if ok:
        emu_test_proc.rmtree_retry(tmp)
        print("PASS")
        return 0
    print(f"Artifacts kept in {tmp}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
