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
  4. Testovací háčky: recept ``dist`` konfiguruje s ``-DMZ_TEST_HOOKS=OFF``,
     CMake volba ``MZ_TEST_HOOKS`` definuje ``MZ800EMU_TEST_HOOKS`` a zdroje
     čtou ``MZ800EMU_TEST_SAVE_FAULT`` / ``MZ800EMU_TEST_EXIT_DIALOG`` jen
     uvnitř ``#ifdef MZ800EMU_TEST_HOOKS``.
  5. Všechny proměnné prostředí ``MZ800EMU_*`` čtené v ``src/`` mimo
     seznam ``_ENV_KEPT_IN_DIST`` (diagnostika, volby sítě karty) se čtou
     jen ve větvi překládané s ``MZ800EMU_TEST_HOOKS``.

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


def _under_test_hooks(src, pos):
    """True = pozice @p pos ve zdroji C leží ve větvi, která se překládá jen s MZ800EMU_TEST_HOOKS.

    Prochází direktivy preprocesoru před pozicí (zásobník #if / #ifdef /
    #ifndef, #else, #endif) a hledá otevřenou větev ``#ifdef
    MZ800EMU_TEST_HOOKS``, větev ``#else`` k ``#ifndef MZ800EMU_TEST_HOOKS``
    nebo větev ``#if`` s podmínkou spojenou jen ``&&``, jejíž jeden člen je
    ``defined(MZ800EMU_TEST_HOOKS)``.
    """
    stack = []
    for line in src[:pos].splitlines():
        d = line.strip()
        if d.startswith("#if"):
            stack.append([d.split(None, 1)[0], d.split(None, 1)[1].strip() if " " in d else "", False])
        elif d.startswith("#else") or d.startswith("#elif"):
            if stack:
                stack[-1][2] = True
        elif d.startswith("#endif"):
            if stack:
                stack.pop()
    for kind, cond, in_else in stack:
        if cond == "MZ800EMU_TEST_HOOKS":
            if (kind == "#ifdef" and not in_else) or (kind == "#ifndef" and in_else):
                return True
        if kind == "#if" and not in_else and "||" not in cond:
            terms = [t.strip() for t in cond.split("&&")]
            if "defined(MZ800EMU_TEST_HOOKS)" in terms:
                return True
    return False


#: Proměnné prostředí čtené ve zdrojích, které zůstávají i v distribuci
#: (diagnostika nebo volby pro uživatele; nemění emulaci, ukládání ani
#: nevolí za uživatele). Každá další proměnná MZ800EMU_* musí být pod
#: MZ800EMU_TEST_HOOKS.
_ENV_KEPT_IN_DIST = {
    "MZ800EMU_CFG_THREAD_AUDIT",    # záznam přístupů ke konfiguraci do souboru
    "MZ800EMU_NONINTERACTIVE",      # režim bez dialogů při fatální chybě
    "MZ800EMU_FATAL_LOG",           # cesta záznamu fatálních chyb
    "MZ800EMU_FATAL_SELFTEST",      # zkouška režimu (jen se zapnutým MZ800EMU_NONINTERACTIVE)
    "MZ800EMU_UNICARD_NET",         # režim sítě karty (offline)
    "MZ800EMU_UNICARD_NET_HOSTS",   # tabulka jmen pro offline režim
    "MZ800EMU_UNICARD_NET_RATE",    # omezení rychlosti sítě karty
}


def test_all_env_hooks():
    """Každá proměnná MZ800EMU_* čtená ve zdrojích je buď v _ENV_KEPT_IN_DIST, nebo pod háčky.

    Hledá řetězce ``"MZ800EMU_..."`` v src/ (i v #define jména proměnné)
    a čtení přes getenv: přímý řetězec v getenv musí ležet ve větvi
    MZ800EMU_TEST_HOOKS; jméno z #define se kontroluje u každého getenv
    toho makra.
    """
    print("dist: every MZ800EMU_* environment variable outside the kept list is a test hook")
    found = set()
    sources = {}
    for path in sorted((_REPO_ROOT / "src").rglob("*")):
        if path.suffix not in (".c", ".cpp", ".h", ".hpp") or "libs/imgui" in path.as_posix():
            continue
        sources[path.relative_to(_REPO_ROOT).as_posix()] = path.read_text(encoding="utf-8", errors="replace")
    for rel, src in sources.items():
        for mm in re.finditer(r'getenv\s*\(\s*"(MZ800EMU_[A-Z0-9_]+)"', src):
            name = mm.group(1)
            found.add(name)
            if name in _ENV_KEPT_IN_DIST:
                continue
            check(_under_test_hooks(src, mm.start()),
                  f"{rel}: {name} is read only when MZ800EMU_TEST_HOOKS is defined")
        for mm in re.finditer(r'#define\s+([A-Z0-9_]+)\s+"(MZ800EMU_[A-Z0-9_]+)"', src):
            macro, name = mm.group(1), mm.group(2)
            found.add(name)
            if name in _ENV_KEPT_IN_DIST or _under_test_hooks(src, mm.start()):
                continue
            # jméno v hlavičce: každé čtení přes makro musí být pod háčky
            reads = [(r, m2.start()) for r, s2 in sources.items()
                     for m2 in re.finditer(r"getenv\s*\(\s*" + macro + r"\b", s2)]
            check(bool(reads) and all(_under_test_hooks(sources[r], p) for r, p in reads),
                  f"{rel}: {name} (macro {macro}) is read only when MZ800EMU_TEST_HOOKS is defined")
    for name in ("MZ800EMU_TEST_STALL_MCP_CMD", "MZ800EMU_TEST_STALL_MS", "MZ800EMU_TEST_CFG_SAVE_MCP_CMD",
                 "MZ800EMU_TEST_DRAIN_LINGER_MS",
                 "MZ800EMU_TEST_CG_WINDOW_NO_GUI", "MZ800EMU_TEST_PCG_WINDOW_NO_GUI",
                 "MZ800EMU_REPLAY_UNICARD_NET_LIMIT", "MZ800EMU_REPLAY_UNICARD_NET_LOAD_LIMIT"):
        check(name in found, f"the scan sees {name}")


def test_test_hooks():
    """Distribuce bez testovacích háčků z proměnných prostředí.

    Háčky (MZ800EMU_TEST_SAVE_FAULT, MZ800EMU_TEST_EXIT_DIALOG) jsou jen
    v buildu s volbou CMake MZ_TEST_HOOKS; recept dist ji vypíná, zdroje
    čtou proměnné jen ve větvi překládané s MZ800EMU_TEST_HOOKS.
    """
    print("dist: environment-driven test hooks")
    text = (_REPO_ROOT / "Makefile").read_text(encoding="utf-8")
    # Hodnota proměnné včetně pokračovacích řádků (končí zpětným lomítkem).
    flags = ""
    lines = text.splitlines()
    for i, line in enumerate(lines):
        if re.match(r"DIST_CONFIGURE_FLAGS\s*:=", line):
            flags = line
            while flags.endswith("\\") and i + 1 < len(lines):
                i += 1
                flags += "\n" + lines[i]
            break
    check("-DMZ_TEST_HOOKS=OFF" in flags, "DIST_CONFIGURE_FLAGS passes -DMZ_TEST_HOOKS=OFF")
    check("-DMZ_TEST_HOOKS=ON" not in text, "Makefile never forces MZ_TEST_HOOKS=ON")
    dist = re.search(r"^dist:.*?(?=^# -{5})", text, re.M | re.S)
    body = dist.group(0) if dist else ""
    check("$(MZ_CMAKE) $(DIST_CONFIGURE_FLAGS)" in body, "dist configures with DIST_CONFIGURE_FLAGS")
    cm = (_REPO_ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    check(re.search(r"^option\(MZ_TEST_HOOKS\b", cm, re.M) is not None, "CMake option MZ_TEST_HOOKS exists")
    check(re.search(r"if\(MZ_TEST_HOOKS\)\s*\n\s*add_compile_definitions\(MZ800EMU_TEST_HOOKS\)", cm)
          is not None, "MZ_TEST_HOOKS defines MZ800EMU_TEST_HOOKS")
    for rel, macro in (("src/libs/generic_driver/generic_driver.c", "GENERIC_DRIVER_SAVE_FAULT_ENV"),
                       ("src/ui-imgui/devices/media_exit_dialog.cpp", "MEDIA_EXIT_DIALOG_TEST_ENV")):
        src = (_REPO_ROOT / rel).read_text(encoding="utf-8")
        reads = [mm.start() for mm in re.finditer(r"getenv\s*\(\s*" + macro + r"\b", src)]
        check(bool(reads), f"{rel}: reads the variable {macro}")
        check(all(_under_test_hooks(src, p) for p in reads),
              f"{rel}: {macro} is read only when MZ800EMU_TEST_HOOKS is defined")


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
    test_test_hooks()
    test_all_env_hooks()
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
