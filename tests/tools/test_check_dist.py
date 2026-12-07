#!/usr/bin/env python3
"""Test kontroly distribuce ``tools/check_dist.sh`` a seznamu domén v Makefile.

``make dist`` kopíruje katalogy gettext podle domény (src/i18n.h:
mz<arch>emu), ne podle jména binárky; obě varianty MZ-700 sdílí
``mz700emu.mo``. Dřívější pravidlo hledalo ``mz700emu-pal.mo`` a
``mz700emu-ntsc.mo`` a katalogy MZ-700 tiše vynechalo. Test ověřuje:

  1. Makefile: ``I18N_DOMAINS`` obsahuje právě domény všech ``.po``
     v ``src/locale/*/LC_MESSAGES/``, ``I18N_LANGS`` právě jazyky
     s katalogy, pro každou doménu a jazyk existuje ``.po``; recept
     ``dist`` kopíruje ``LICENSE`` a volá obě kontroly skriptu.
  2. ``catalogs``: úplné zdroje -> 0; chybějící ``.po`` i ``.mo``
     jedné domény a jazyka -> 1 a obě cesty ve výpisu.
  3. ``package``: úplný balík -> 0 (binárka i s příponou .exe);
     katalog se jménem binárky místo domény (stará chyba) -> 1,
     chybějící i nečekaný katalog ve výpisu; jiný obsah katalogu,
     chybějící nebo jiná ``LICENSE``, chybějící binárka -> 1.

Skript se spouští v bash z MSYS2 (ve Windows) nebo systémovém; bash
z System32 (WSL) se nepoužije. Bez bash test skončí kódem 77 (SKIP).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

_REPO_ROOT = Path(__file__).resolve().parent.parent.parent
_SCRIPT = _REPO_ROOT / "tools" / "check_dist.sh"

DOMAINS = ["mz700emu", "mz800emu", "mz1500emu"]
LANGS = ["cs", "de"]
BINARIES = ["mz800emu", "mz1500emu", "mz700emu-pal", "mz700emu-ntsc"]

_failures = []


def check(cond, what):
    """Vyhodnotí jednu kontrolu, vypíše PASS/FAIL a zapamatuje selhání."""
    print(f"  {'PASS' if cond else 'FAIL'}: {what}")
    if not cond:
        _failures.append(what)


def _find_bash():
    """Najde bash (přednost má MZ_BASH); bash z System32 (WSL) odmítne."""
    env = os.environ.get("MZ_BASH")
    if env and Path(env).is_file():
        return env
    found = shutil.which("bash")
    if found and "system32" in found.lower():
        return None
    return found


_BASH = _find_bash()


def run(*args):
    """Spustí check_dist.sh s argumenty; vrátí (kód, stderr)."""
    p = subprocess.run([_BASH, _SCRIPT.as_posix(), *args],
                       capture_output=True, text=True, timeout=60)
    return p.returncode, p.stderr


def make_locale(root):
    """Vytvoří zdrojový strom katalogů: každá doména a jazyk má .po i .mo."""
    for lang in LANGS:
        d = root / lang / "LC_MESSAGES"
        d.mkdir(parents=True)
        for dom in DOMAINS:
            (d / f"{dom}.po").write_text(f"po {dom} {lang}\n")
            (d / f"{dom}.mo").write_bytes(f"mo {dom} {lang}".encode())


def make_dist(root, locale, license_file):
    """Vytvoří úplný balík odpovídající zdrojům (jedna binárka s .exe)."""
    root.mkdir()
    for i, b in enumerate(BINARIES):
        (root / (b + ".exe" if i == 0 else b)).write_bytes(b"bin")
    shutil.copyfile(license_file, root / "LICENSE")
    for lang in LANGS:
        d = root / "locale" / lang / "LC_MESSAGES"
        d.mkdir(parents=True)
        for dom in DOMAINS:
            shutil.copyfile(locale / lang / "LC_MESSAGES" / f"{dom}.mo", d / f"{dom}.mo")


def package_args(dist, locale, license_file):
    return ["package", dist.as_posix(), locale.as_posix(), " ".join(DOMAINS),
            " ".join(LANGS), " ".join(BINARIES), license_file.as_posix()]


def test_makefile():
    print("Makefile: domain and language lists")
    text = (_REPO_ROOT / "Makefile").read_text(encoding="utf-8")
    m = re.search(r"^I18N_DOMAINS\s*:=\s*(.+)$", text, re.M)
    check(m is not None, "I18N_DOMAINS defined")
    domains = set(m.group(1).split()) if m else set()
    m = re.search(r"^I18N_LANGS\s*:=\s*(.+)$", text, re.M)
    langs = set(m.group(1).split()) if m else set()
    locale = _REPO_ROOT / "src" / "locale"
    po_domains = {p.stem for p in locale.glob("*/LC_MESSAGES/*.po")}
    po_langs = {p.parent.parent.name for p in locale.glob("*/LC_MESSAGES/*.po")}
    check(domains == po_domains,
          f"I18N_DOMAINS {sorted(domains)} == domains of .po files {sorted(po_domains)}")
    check(langs == po_langs,
          f"I18N_LANGS {sorted(langs)} == languages of .po files {sorted(po_langs)}")
    missing = [f"{l}/{d}.po" for d in domains for l in langs
               if not (locale / l / "LC_MESSAGES" / f"{d}.po").is_file()]
    check(not missing, f"every domain has a .po in every language (missing: {missing})")
    # Recept končí oddílem Clean (ifeq/endif uvnitř receptu jsou v 1. sloupci).
    dist = re.search(r"^dist:.*?(?=^# -{5})", text, re.M | re.S)
    body = dist.group(0) if dist else ""
    check("cp -f LICENSE $(DIST_DIR)/LICENSE" in body, "dist copies LICENSE")
    check("check_dist.sh catalogs" in body, "dist checks catalog sources")
    check("check_dist.sh package" in body, "dist checks the package")
    check("mz700emu-pal.mo" not in body and "$${target}.mo" not in body,
          "dist does not look for catalogs by binary name")


def test_catalogs(tmp):
    print("check_dist.sh catalogs")
    loc = tmp / "locale"
    make_locale(loc)
    rc, err = run("catalogs", loc.as_posix(), " ".join(DOMAINS), " ".join(LANGS))
    check(rc == 0, f"complete sources -> 0 (rc={rc}, {err.strip()!r})")
    (loc / "cs" / "LC_MESSAGES" / "mz700emu.po").unlink()
    (loc / "cs" / "LC_MESSAGES" / "mz700emu.mo").unlink()
    rc, err = run("catalogs", loc.as_posix(), " ".join(DOMAINS), " ".join(LANGS))
    check(rc == 1, f"missing cs mz700emu -> 1 (rc={rc})")
    check("cs/LC_MESSAGES/mz700emu.po" in err and "cs/LC_MESSAGES/mz700emu.mo" in err,
          f"both missing paths reported ({err.strip()!r})")
    rc, _ = run("catalogs", loc.as_posix(), "", " ".join(LANGS))
    check(rc == 1, "empty domain list -> 1")
    rc, _ = run("catalogs", loc.as_posix())
    check(rc == 2, "wrong usage -> 2")


def test_package(tmp):
    print("check_dist.sh package")
    loc = tmp / "locale"
    make_locale(loc)
    lic = tmp / "LICENSE"
    lic.write_text("GPL text\n")

    dist = tmp / "ok"
    make_dist(dist, loc, lic)
    rc, err = run(*package_args(dist, loc, lic))
    check(rc == 0, f"complete package -> 0 (rc={rc}, {err.strip()!r})")

    # Stará chyba: katalog podle jména binárky místo domény.
    dist = tmp / "binname"
    make_dist(dist, loc, lic)
    d = dist / "locale" / "cs" / "LC_MESSAGES"
    (d / "mz700emu.mo").rename(d / "mz700emu-pal.mo")
    rc, err = run(*package_args(dist, loc, lic))
    check(rc == 1, f"catalog named after the binary -> 1 (rc={rc})")
    check("missing catalog" in err and "cs/LC_MESSAGES/mz700emu.mo" in err,
          "missing domain catalog reported")
    check("unexpected catalog" in err and "mz700emu-pal.mo" in err,
          "unexpected catalog reported")

    dist = tmp / "content"
    make_dist(dist, loc, lic)
    (dist / "locale" / "de" / "LC_MESSAGES" / "mz1500emu.mo").write_bytes(b"other")
    rc, err = run(*package_args(dist, loc, lic))
    check(rc == 1 and "differs" in err, f"different catalog content -> 1 (rc={rc})")

    dist = tmp / "nolicense"
    make_dist(dist, loc, lic)
    (dist / "LICENSE").unlink()
    rc, err = run(*package_args(dist, loc, lic))
    check(rc == 1 and "LICENSE" in err, f"missing LICENSE -> 1 (rc={rc})")

    dist = tmp / "otherlicense"
    make_dist(dist, loc, lic)
    (dist / "LICENSE").write_text("other\n")
    rc, err = run(*package_args(dist, loc, lic))
    check(rc == 1 and "LICENSE" in err, f"different LICENSE -> 1 (rc={rc})")

    dist = tmp / "nobinary"
    make_dist(dist, loc, lic)
    (dist / "mz700emu-ntsc").unlink()
    rc, err = run(*package_args(dist, loc, lic))
    check(rc == 1 and "mz700emu-ntsc" in err, f"missing binary -> 1 (rc={rc})")


def main():
    test_makefile()
    if _BASH is None:
        print("SKIP: bash not found (check_dist.sh not run)")
        return 1 if _failures else 77
    with tempfile.TemporaryDirectory(prefix="mz_check_dist_") as t:
        tmp = Path(t)
        (tmp / "c").mkdir()
        (tmp / "p").mkdir()
        test_catalogs(tmp / "c")
        test_package(tmp / "p")
    if _failures:
        print(f"FAILED: {len(_failures)} check(s)")
        return 1
    print("ALL PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
