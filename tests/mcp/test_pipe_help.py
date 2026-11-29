#!/usr/bin/env python3
"""E2E test: ``--mcp-pipe --help`` vypíše volby režimu pipe, ne hlavního programu.

Režim pipe přijímá jen volby z tabulky ``g_pipe_known_options``
(``src/emulator/mcp/main_pipe.c``); ostatní volby hlavního programu odmítne.
Dřív ``main()`` vyřídil ``--help`` dřív, než přepnul na pipe, a vypsal
tabulku hlavního programu - nápověda tak uváděla volby, které pipe odmítne.

Test porovnává jména voleb ve výpisech:

  1. ``--help`` (hlavní program) obsahuje volby jen hlavního programu
     (``--run-mzf``, ``--exit-after-frames``, ``--mcp-tcp-port``);
  2. ``--mcp-pipe --help`` i ``--help --mcp-pipe`` skončí kódem 0, obsahují
     volby pipe (``--mcp-pipe``, ``--cfg-dir``, ``--config``, ``--cmt``,
     ``--fdd``), neobsahují volby jen hlavního programu a jejich volby jsou
     podmnožinou voleb hlavního programu;
  3. ``--mcp-pipe --version`` dál skončí kódem 0 a nevypíše nápovědu.

Proces se nespouští s oknem: ``--help`` i ``--version`` skončí před
inicializací. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (binárka nenalezena).
"""

import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cli_cmt import _REPO_ROOT  # noqa: E402
from test_media_insert_ini import _find_exe  # noqa: E402

#: Volby, které má jen hlavní program (pipe je odmítne).
MAIN_ONLY = ("--run-mzf", "--exit-after-frames", "--mcp-tcp-port", "--record-frames")
#: Volby, které režim pipe přijímá.
PIPE_OPTIONS = ("--help", "--version", "--mcp-pipe", "--headless", "--cfg-dir", "--config", "--cmt", "--fdd")

_OPT_RE = re.compile(r"^\s+(--[a-z0-9-]+)")


def _run(exe, args):
    """Spustí binárku s volbami; vrátí (návratový kód nebo 'killed', výstup)."""
    p = subprocess.Popen([str(exe), *args], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, cwd=str(_REPO_ROOT))
    try:
        out, _ = p.communicate(timeout=30)
        rc = p.returncode
    except subprocess.TimeoutExpired:
        p.kill()  # vlastní PID
        out, _ = p.communicate()
        rc = "killed"
    return rc, out.decode("utf-8", errors="replace")


def _options(text):
    """Jména voleb na začátcích řádků výpisu nápovědy (v pořadí, bez opakování)."""
    names = []
    for line in text.splitlines():
        m = _OPT_RE.match(line)
        if m and m.group(1) not in names:
            names.append(m.group(1))
    return names


def run(exe):
    """Provede kontroly; vrátí seznam selhání (prázdný = PASS)."""
    failed = []

    rc, out = _run(exe, ["--help"])
    main_opts = _options(out)
    missing = [o for o in MAIN_ONLY + PIPE_OPTIONS if o not in main_opts]
    ok = (rc == 0) and not missing
    print(f"  --help: exit code {rc}, {len(main_opts)} options, missing {missing}: {'ok' if ok else 'FAIL'}")
    if not ok:
        failed.append("--help: exit code or option list")

    for args in (["--mcp-pipe", "--help"], ["--help", "--mcp-pipe"]):
        name = " ".join(args)
        rc, out = _run(exe, args)
        opts = _options(out)
        missing = [o for o in PIPE_OPTIONS if o not in opts]
        foreign = [o for o in MAIN_ONLY if o in opts]
        not_in_main = [o for o in opts if o not in main_opts]
        ok = (rc == 0) and opts and not missing and not foreign and not not_in_main and (len(opts) < len(main_opts))
        print(f"  {name}: exit code {rc}, {len(opts)} options, missing {missing}, "
              f"main-only options listed {foreign}, not in the main list {not_in_main}: {'ok' if ok else 'FAIL'}")
        if not ok:
            failed.append(f"{name}: the help is not the option list of the pipe mode")

    rc, out = _run(exe, ["--mcp-pipe", "--version"])
    ok = (rc == 0) and ("--run-mzf" not in out)
    print(f"  --mcp-pipe --version: exit code {rc}: {'ok' if ok else 'FAIL'}")
    if not ok:
        failed.append("--mcp-pipe --version: exit code")
    return failed


def main():
    emu_test_proc.install(deadline_s=100)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu binary not found")
        return 77
    failed = run(exe)
    if failed:
        print(f"FAIL: {len(failed)} check(s) failed: {'; '.join(failed)}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
