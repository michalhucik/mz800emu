#!/usr/bin/env python3
"""Export CDL při ukončení: běh bez sběru nepřepíše dřívější export (MCP pipe).

Volba ``cdl_export_on_exit`` je ve výchozím stavu zapnutá. Emulátor proto
exportoval i po běhu, ve kterém se nic nesbíralo, a samými nulami přepsal
data z dřívějšího běhu. Na původním kódu selže bod 2.

  1  běh se sběrem, zastavení sběru, ukončení: export vznikne a má data
  2  další běh bez sběru nad stejným adresářem: všechny soubory exportu
     (i meta.json) zůstanou bajtově stejné; také v automatickém běhu
     s ``--cdl-save-on-exit on``, který vynechaný export ohlásí na stdout
  3  běh bez sběru v prázdném adresáři: nevznikne nic
  4  ruční ``cdl_export`` bez sběru soubory zapíše jako dosud

Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import TestFailure, check, _find_exe  # noqa: E402
from test_qd_virtual_rom import Pipe  # noqa: E402


def session(exe, d, record=False, export=None):
    """Jeden běh emulátoru s pracovním adresářem d, ukončený příkazem shutdown."""
    d.mkdir(exist_ok=True)
    emu = Pipe(exe, d, [])
    try:
        emu.call("pause")
        if record:
            emu.call("cdl_start")
        emu.run(20)
        if record:
            emu.call("cdl_stop")
            emu.run(2)
        if export:
            emu.call("cdl_export", {"path": str(export)})
    finally:
        emu.close()


def files(d):
    """Obsah souborů exportu podle jména."""
    folder = d / "cdl-export"
    return {f.name: f.read_bytes() for f in sorted(folder.iterdir())} if folder.is_dir() else {}


def check_same(first, now, label):
    """Export se běhu bez sběru nezměnil."""
    changed = sorted(n for n in set(first) | set(now) if first.get(n) != now.get(n))
    check(not changed, f"2 a run without recording ({label}) keeps the export ({len(changed)} files changed)")


def run(exe, tmp):
    a = tmp / "a"
    session(exe, a, record=True)
    first = files(a)
    check("cdl-export.json" in first and any(any(v) for n, v in first.items() if n.endswith(".cdl")),
          f"1 the run with recording exports its data on exit ({len(first)} files)")

    session(exe, a)
    check_same(first, files(a), "default")
    p = subprocess.run([str(exe), "--headless", "--no-version-check", "--no-save-ini", f"--cfg-dir={a}",
                        f"--work-dir={a}", "--cdl-save-on-exit", "on", "--timeout-frames", "20"],
                       stdin=subprocess.DEVNULL, capture_output=True, text=True, encoding="utf-8",
                       errors="replace", timeout=60)
    check("export on exit skipped" in p.stdout, f"2 the automated run says it skipped the export (exit code {p.returncode})")
    check_same(first, files(a), "--cdl-save-on-exit on")

    b = tmp / "b"
    session(exe, b)
    check(not files(b), f"3 a run without recording creates no export ({len(files(b))} files)")

    c = tmp / "c"
    session(exe, c, export=c / "manual" / "snap.json")
    made = list((c / "manual").glob("*.cdl")) if (c / "manual").is_dir() else []
    check((c / "manual" / "snap.json").is_file() and made, f"4 cdl_export still writes an empty recording ({len(made)} regions)")


def main():
    emu_test_proc.install(deadline_s=280)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_cdl_exit_"))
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
