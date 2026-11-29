#!/usr/bin/env python3
"""Konfigurační soubor, který emulátor sám uložil, se načte bez varování (celý kořen konfigurace).

Čtení konfigurace hlásí odmítnuté hodnoty řádkem ``WARNING: config file ...``
(``cfgmodule_parse()``). Dřívější vady, které tato varování odhalila:

  * prvky BOOL vázané na proměnnou typu ``bool`` (``[BP_VARS] auto_save``,
    ``[BOOKMARKS] bookmarks_auto_save``, ``[WATCH_PANEL] auto_save``,
    ``auto_load``, ``highlight_changes``): knihovna je četla jako ``int``,
    takže se uložila i sousední pole (257, 65793, -201326335, 32768001)
    a při dalším čtení se hodnota zahodila; nastavení 0 tak platilo jen
    jeden běh;
  * ``[UNICARD] managed_fdc`` registrovaný bez mezí: hodnota ze souboru
    se nikdy nepoužila (volba Managed FDC se po restartu nevrátila).

Spouští binárky s ``--headless --exit-after-frames`` v izolovaném prostředí
(dočasný ``--cfg-dir`` / ``--work-dir`` / ``--config``, cwd = dočasná
složka) a BEZ ``--no-save-ini``, aby program soubor při konci uložil.
Běh bez okna registruje stejné sekce jako běh s oknem (ověřeno porovnáním
seznamu sekcí 2026-11-25).

Případy (pro mz800emu a, pokud jsou, mz700emu-pal, mz700emu-ntsc, mz1500emu):
  1. prázdný soubor -> uložený soubor; druhý běh s ním: kód 0, žádné
     varování konfigurace (čtení odmítne každou hodnotu BOOL jinou než 0
     a 1 a každé číslo UNSIGNED mimo meze);
  2. starý soubor s nesmyslnými čísly z dřívějšího ukládání: program
     nespadne, každá z pěti hodnot dá jedno varování, uloží se 1 (výchozí);
     další běh bez varování;
  3. hodnoty 0 a managed_fdc = 0x02 přežijí dva běhy (dřív se 0 po prvním
     uložení změnila na 256 a pak na 1, managed_fdc na 0x01); totéž pro
     ``[EMULATOR] development_mode`` s hodnotami 1 a 0.

Kontrola zdrojů (před běhy, jednou): žádný prvek BOOL není vázaný přes
``cfgelement_set_handlers()`` (čtení a zápis jako ``int``) na proměnnou, která
je ve zdrojích deklarovaná jen jako ``bool``. Taková vazba se při běhu bez
okna neprojeví, pokud jsou sousední bajty nulové: ``[EMULATOR]
development_mode`` (``st_EMULATOR``) by se s otevřeným oknem ImGui Demo
(pole ``show_demo_window`` hned za ním) uložil jako 257 a další start by ho
zahodil. Kontrola je heuristická: páruje volání
``x = cfgmodule_register_new_element(..., CFGENTYPE_BOOL, ...)`` s následujícím
``cfgelement_set_handlers(x, (void *) &...)`` v témže souboru a typ hledá podle
jména pole v deklaracích (jména deklarovaná i jiným typem než ``bool`` přeskočí).

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu). Výstup anglicky.
"""

import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_snapshot_gdg_event import _find_exe  # noqa: E402

#: Binárky kromě mz800emu, které test zkusí, pokud existují.
OTHER = ("mz700emu-pal", "mz700emu-ntsc", "mz1500emu")

#: Klíče z dřívější vady s hodnotami, které program dřív sám ukládal (2.0.7 i ui-redesign fd45b71f).
OLD_GARBAGE = (
    ("BP_VARS", "auto_save", "257"),
    ("BOOKMARKS", "bookmarks_auto_save", "257"),
    ("WATCH_PANEL", "auto_save", "65793"),
    ("WATCH_PANEL", "auto_load", "-201326335"),
    ("WATCH_PANEL", "highlight_changes", "32768001"),
)


class TestFailure(Exception):
    """Selhání ověření."""


def check(cond, msg):
    """Vyhodí TestFailure s textem, když podmínka neplatí; jinak vypíše OK."""
    if not cond:
        raise TestFailure(msg)
    print(f"  OK: {msg}")


def run(exe, cfg_dir, log_path, timeout=90):
    """Jeden běh bez okna do konce procesu; program při konci uloží konfiguraci.

    @return návratový kód procesu; výstup (stdout i stderr) je v log_path.
    """
    ini = cfg_dir / "emu.ini"
    args = [str(exe), "--headless", "--no-version-check", f"--cfg-dir={cfg_dir}",
            f"--work-dir={cfg_dir.parent}", f"--config={ini}", "--speed", "max",
            "--exit-after-frames", "3"]
    with open(log_path, "w", encoding="utf-8", errors="replace") as log:
        proc = subprocess.Popen(args, stdout=log, stderr=subprocess.STDOUT, cwd=str(cfg_dir.parent))
        try:
            return proc.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            emu_test_proc.kill_proc(proc)
            raise TestFailure(f"{exe.name}: emulator did not exit within {timeout} s")


def warnings(log_path):
    """Řádky varování o odmítnutých hodnotách konfigurace."""
    text = log_path.read_text(encoding="utf-8", errors="replace")
    return [ln for ln in text.splitlines() if ln.startswith("WARNING: config file")]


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


def write_ini(path, entries):
    """Zapíše soubor konfigurace ze seznamu (sekce, klíč, hodnota)."""
    sections = {}
    for s, k, v in entries:
        sections.setdefault(s, []).append(f"{k} = {v}")
    path.write_text("".join(f"[{s}]\n" + "\n".join(lines) + "\n" for s, lines in sections.items()),
                    encoding="utf-8")


def fresh_dir(tmp, name):
    """Nový pracovní adresář běhu se složkou cfg."""
    d = tmp / name
    (d / "cfg").mkdir(parents=True)
    return d / "cfg"


def case_saved_file_reads_clean(exe, tmp):
    print(f"Case 1 ({exe.stem}): a file the program saved reads back without warnings")
    cfg = fresh_dir(tmp, f"{exe.stem}_clean")
    check(run(exe, cfg, cfg.parent / "run1.log") == 0, f"{exe.stem}: first run exit code 0")
    ini = parse_ini(cfg / "emu.ini")
    check(len(ini) > 100, f"{exe.stem}: the saved file has the whole configuration ({len(ini)} keys)")
    code = run(exe, cfg, cfg.parent / "run2.log")
    w = warnings(cfg.parent / "run2.log")
    check(code == 0, f"{exe.stem}: second run exit code 0 ({code})")
    check(not w, f"{exe.stem}: no configuration warning when reading the saved file {w}")


def case_old_garbage(exe, tmp):
    print(f"Case 2 ({exe.stem}): values saved wrongly by older versions are replaced once")
    cfg = fresh_dir(tmp, f"{exe.stem}_old")
    write_ini(cfg / "emu.ini", OLD_GARBAGE)
    code = run(exe, cfg, cfg.parent / "run1.log")
    w = warnings(cfg.parent / "run1.log")
    check(code == 0, f"{exe.stem}: exit code 0 with the old file ({code})")
    for s, k, v in OLD_GARBAGE:
        hits = [x for x in w if f"[{s}] {k} = '{v}'" in x]
        check(len(hits) == 1, f"{exe.stem}: one warning for [{s}] {k} = {v} ({len(hits)})")
    check(len(w) == len(OLD_GARBAGE), f"{exe.stem}: no other warning ({len(w)})")
    ini = parse_ini(cfg / "emu.ini")
    for s, k, _ in OLD_GARBAGE:
        check(ini.get((s, k)) == "1", f"{exe.stem}: [{s}] {k} saved as the default 1 ({ini.get((s, k))})")
    code = run(exe, cfg, cfg.parent / "run2.log")
    w = warnings(cfg.parent / "run2.log")
    check(code == 0 and not w, f"{exe.stem}: the next run reads the file without warnings {w}")


def case_values_survive(exe, tmp):
    print(f"Case 3 ({exe.stem}): values 0, managed_fdc 0x02 and development_mode 1 / 0 survive two runs")
    entries = [(s, k, "0") for s, k, _ in OLD_GARBAGE] + [("BP_VARS", "auto_load", "0"),
                                                           ("BOOKMARKS", "bookmarks_auto_load", "0")]
    unicard = exe.stem == "mz800emu"
    if unicard:
        entries.append(("UNICARD", "managed_fdc", "0x02"))
    for dev in ("1", "0"):
        cfg = fresh_dir(tmp, f"{exe.stem}_keep_dev{dev}")
        run_entries = entries + [("EMULATOR", "development_mode", dev)]
        write_ini(cfg / "emu.ini", run_entries)
        for i in (1, 2):
            log = cfg.parent / f"run{i}.log"
            code = run(exe, cfg, log)
            w = warnings(log)
            check(code == 0 and not w, f"{exe.stem}: run {i} exit code 0 without warnings ({code}, {w})")
            ini = parse_ini(cfg / "emu.ini")
            for s, k, v in run_entries:
                check(ini.get((s, k)) == v, f"{exe.stem}: run {i} saved [{s}] {k} = {v} ({ini.get((s, k))})")


#: Registrace prvku konfigurace s typem: proměnná, klíč, typ.
_REG = re.compile(r'(\w+)\s*=\s*cfgmodule_register_new_element\s*\(\s*\w+\s*,\s*"([^"]+)"\s*,\s*(CFGENTYPE_\w+)')
#: Vazba prvku na proměnnou jako int: prvek, výraz proměnné.
_SET = re.compile(r'cfgelement_set_handlers\s*\(\s*(\w+)\s*,\s*\(\s*void\s*\*\s*\)\s*&\s*([\w.\->\[\]]+)')
#: Deklarace proměnné nebo pole struktury: typ, jméno.
_DECL = re.compile(r'^\s*(?:static\s+|extern\s+|volatile\s+|const\s+)*'
                   r'(bool|_Bool|gboolean|int|unsigned(?:\s+int)?|long|char|float|double|en_\w+|\w+_t)'
                   r'\s+(\w+)\s*(?:\[[^\]]*\])?\s*(?:[;=,:]|/)', re.M)


def case_no_bool_bound_as_int():
    print("Source check: no BOOL element is bound as int to a variable declared only as bool")
    root = Path(__file__).resolve().parents[2] / "src"
    if not root.is_dir():
        check(False, f"source directory {root} exists")
    files = [p for p in root.rglob("*") if p.suffix in (".c", ".cpp", ".h", ".hpp")
             and p.relative_to(root).parts[0] != "libs"]
    decl = {}
    texts = {}
    for p in files:
        t = p.read_text(encoding="utf-8", errors="replace")
        texts[p] = t
        for m in _DECL.finditer(t):
            decl.setdefault(m.group(2), set()).add(m.group(1))
    checked = 0
    bad = []
    for p, t in texts.items():
        if p.suffix not in (".c", ".cpp"):
            continue
        events = sorted([(m.start(), "R", m) for m in _REG.finditer(t)] + [(m.start(), "S", m) for m in _SET.finditer(t)],
                        key=lambda e: e[0])
        last = {}
        for pos, kind, m in events:
            if kind == "R":
                last[m.group(1)] = (m.group(2), m.group(3))
                continue
            reg = last.get(m.group(1))
            if not reg or reg[1] != "CFGENTYPE_BOOL":
                continue
            checked += 1
            name = re.split(r"\.|->", re.sub(r"\[[^\]]*\]", "", m.group(2)))[-1]
            types = decl.get(name, set())
            if types and types <= {"bool", "_Bool"}:
                line = t.count("\n", 0, pos) + 1
                bad.append(f"{p.relative_to(root.parent)}:{line} key {reg[0]} -> {m.group(2)} (bool)")
    check(checked > 20, f"BOOL elements bound with cfgelement_set_handlers() found ({checked})")
    check(not bad, f"bool variables use cfgelement_bind_bool() {bad}")


def main():
    emu_test_proc.install(deadline_s=280)
    exe = _find_exe("mz800emu")
    if not exe:
        print("SKIP: mz800emu binary not found")
        return 77
    exes = [exe] + [e for e in (_find_exe(n) for n in OTHER) if e]
    print("Using binaries: " + ", ".join(str(e) for e in exes))
    tmp = Path(tempfile.mkdtemp(prefix="mz_cfg_roundtrip_"))
    ok = False
    t0 = time.monotonic()
    try:
        case_no_bool_bound_as_int()
        for e in exes:
            case_saved_file_reads_clean(e, tmp)
            case_old_garbage(e, tmp)
            case_values_survive(e, tmp)
        ok = True
    except TestFailure as err:
        print(f"FAIL: {err}")
    print(f"Time {time.monotonic() - t0:.1f} s")
    if ok:
        emu_test_proc.rmtree_retry(tmp)
        print("PASS")
    else:
        print(f"Artifacts kept in {tmp}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
