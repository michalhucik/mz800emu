#!/usr/bin/env python3
"""Test sběru licencí přibalených knihoven ``tools/collect-licenses.sh``.

``make dist-licenses`` ve Windows přikládá k balíku licence knihoven DLL z balíků
MSYS2, které je nainstalovaly. Test skript pouští nad dočasným stromem
s náhradním pacmanem (skript bash, proměnná ``PACMAN``) a ověřuje:

  1. Licence se zkopírují i s podsložkami (gettext-runtime má text LGPL
     knihovny libintl až v ``intl/COPYING.LIB``); jméno složky je jméno
     ze ``share/licenses``, ne jméno balíku (``SDL3_image`` u balíku
     ``sdl3-image``); balík dvou knihoven se zpracuje jednou; soubory
     balíku mimo ``share/licenses`` a soubory jiné sady (``/mingw64``)
     se nekopírují; výstup pacmanu s konci řádků CR LF nevadí.
  2. Staré licence z předchozího běhu se smažou.
  3. Knihovna, kterou žádný balík nevlastní, je chyba s jejím jménem.
  4. Balík bez souborů licencí je chyba se jménem balíku i knihovny.
  5. Balík bez knihoven DLL projde a složku licencí nezaloží.
  6. Chybějící složka balíku a špatný počet argumentů vrací kód 2.
  7. Skript volá recept ``dist-licenses`` v Makefile, recept ``dist`` ne
     (sběr licencí trvá); ``dist-release`` pouští oba za sebou.

Skript se spouští v bash z MSYS2 (ve Windows) nebo systémovém; bash
z System32 (WSL) se nepoužije. Bez bash test skončí kódem 77 (SKIP).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

_REPO_ROOT = Path(__file__).resolve().parent.parent.parent
_SCRIPT = _REPO_ROOT / "tools" / "collect-licenses.sh"

#: Náhradní pacman: -Qqo <cesta> vypíše vlastníka podle jména souboru,
#: -Qql <balík> seznam jeho souborů; data bere ze složky FAKE_DB.
_FAKE_PACMAN = r"""#!/usr/bin/env bash
case "$1" in
    -Qqo) f="$FAKE_DB/owner/$(basename "$2")"; [[ -f "$f" ]] || exit 1; cat "$f" ;;
    -Qql) f="$FAKE_DB/files/$2"; [[ -f "$f" ]] || exit 1; cat "$f" ;;
    *) exit 2 ;;
esac
"""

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


class Tree:
    """Dočasný kořen MSYS2 se sadou ucrt64, databází náhradního pacmanu a složkou balíku."""

    def __init__(self, tmp):
        self.root = tmp / "msys"
        self.toolchain = self.root / "ucrt64"
        self.db = tmp / "db"
        self.dist = tmp / "dist"
        self.pacman = tmp / "pacman.sh"
        for folder in (self.toolchain / "bin", self.db / "owner", self.db / "files", self.dist):
            folder.mkdir(parents=True)
        self.pacman.write_text(_FAKE_PACMAN, encoding="utf-8", newline="\n")

    def package(self, name, dlls, licenses, extra=(), newline="\n"):
        """Zapíše balík: knihovny do balíku i do databáze, licence do share/licenses."""
        lines = [f"/ucrt64/bin/{dll}" for dll in dlls] + list(extra)
        for dll in dlls:
            (self.dist / dll).write_bytes(b"dll")
            (self.db / "owner" / dll).write_text(name + newline, encoding="utf-8", newline="")
        folders = set()
        for rel, text in licenses.items():
            path = self.toolchain / "share" / "licenses" / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8")
            parent = Path(rel).parent
            while str(parent) != ".":
                folders.add(parent.as_posix())
                parent = parent.parent
            lines.append(f"/ucrt64/share/licenses/{rel}")
        lines += ["/ucrt64/share/licenses/"] + [f"/ucrt64/share/licenses/{f}/" for f in sorted(folders)]
        (self.db / "files" / name).write_text(newline.join(lines) + newline, encoding="utf-8", newline="")

    def run(self, *args):
        """Spustí skript; bez argumentů nad tímto stromem. Vrátí (kód, stdout, stderr)."""
        args = args or (self.dist.as_posix(), self.toolchain.as_posix())
        env = dict(os.environ, PACMAN=self.pacman.as_posix(), FAKE_DB=self.db.as_posix())
        p = subprocess.run([_BASH, _SCRIPT.as_posix(), *args], capture_output=True, text=True, timeout=60, env=env)
        return p.returncode, p.stdout, p.stderr

    def licenses(self):
        """Zkopírované licence jako slovník cesta -> text."""
        base = self.dist / "licenses"
        return {p.relative_to(base).as_posix(): p.read_text(encoding="utf-8") for p in base.rglob("*") if p.is_file()}


def test_copy(tmp):
    print("licenses are copied with their subfolders")
    tree = Tree(tmp / "copy")
    tree.package("mingw-w64-ucrt-x86_64-gettext-runtime", ["libintl-8.dll"],
                 {"gettext-runtime/COPYING": "see intl", "gettext-runtime/intl/COPYING.LIB": "LGPL text"},
                 extra=["/ucrt64/bin/", "/ucrt64/share/doc/gettext/COPYING", "/mingw64/share/licenses/other/COPYING"])
    tree.package("mingw-w64-ucrt-x86_64-sdl3-image", ["SDL3_image.dll"], {"SDL3_image/LICENSE.txt": "zlib"})
    tree.package("mingw-w64-ucrt-x86_64-glib2", ["libglib-2.0-0.dll", "libgio-2.0-0.dll"],
                 {"glib2/COPYING": "LGPL 2.1"}, newline="\r\n")
    (tree.root / "mingw64" / "share" / "licenses" / "other").mkdir(parents=True)
    (tree.root / "mingw64" / "share" / "licenses" / "other" / "COPYING").write_text("other")
    (tree.dist / "mz800emu.exe").write_bytes(b"exe")
    (tree.dist / "licenses" / "old").mkdir(parents=True)
    (tree.dist / "licenses" / "old" / "LICENSE").write_text("stale")
    code, out, err = tree.run()
    check(code == 0, f"exit code 0 (got {code}: {err.strip()})")
    check(tree.licenses() == {"gettext-runtime/COPYING": "see intl", "gettext-runtime/intl/COPYING.LIB": "LGPL text",
                              "SDL3_image/LICENSE.txt": "zlib", "glib2/COPYING": "LGPL 2.1"},
          f"exactly the license files of the three packages ({sorted(tree.licenses())})")
    check(out.count("glib2") == 1, "a package of two libraries is processed once")
    check("3 package(s)" in out, "the summary counts three packages")


def test_unowned(tmp):
    print("a library without a package is an error")
    tree = Tree(tmp / "unowned")
    tree.package("mingw-w64-ucrt-x86_64-zlib", ["zlib1.dll"], {"zlib/LICENSE": "zlib"})
    (tree.dist / "private.dll").write_bytes(b"dll")
    code, _, err = tree.run()
    check(code == 1, f"exit code 1 (got {code})")
    check("private.dll" in err, "the library is named")
    check(tree.licenses() == {"zlib/LICENSE": "zlib"}, "the other library still has its license")


def test_no_license(tmp):
    print("a package without license files is an error")
    tree = Tree(tmp / "nolicense")
    tree.package("mingw-w64-ucrt-x86_64-bare", ["bare.dll"], {}, extra=["/ucrt64/share/doc/bare/README"])
    code, _, err = tree.run()
    check(code == 1, f"exit code 1 (got {code})")
    check("mingw-w64-ucrt-x86_64-bare" in err and "bare.dll" in err, "the package and the library are named")

    # soubor je v seznamu balíku, ale na disku chybí
    tree = Tree(tmp / "lost")
    tree.package("mingw-w64-ucrt-x86_64-lost", ["lost.dll"], {"lost/LICENSE": "x"})
    (tree.toolchain / "share" / "licenses" / "lost" / "LICENSE").unlink()
    code, _, err = tree.run()
    check(code == 1 and "mingw-w64-ucrt-x86_64-lost" in err, "a listed license file missing on the disk is an error")


def test_empty_and_usage(tmp):
    print("no libraries, wrong arguments")
    tree = Tree(tmp / "empty")
    (tree.dist / "mz800emu").write_bytes(b"bin")
    code, out, _ = tree.run()
    check(code == 0 and "0 package(s)" in out, f"a package without DLLs passes (got {code})")
    check(not (tree.dist / "licenses").exists(), "no licenses folder is created")
    code, _, _ = tree.run((tmp / "missing").as_posix(), tree.toolchain.as_posix())
    check(code == 2, f"a missing distribution directory returns 2 (got {code})")
    code, _, err = tree.run(tree.dist.as_posix())
    check(code == 2 and "Usage" in err, f"one argument returns 2 with the usage (got {code})")


def test_makefile():
    print("Makefile: the dist-licenses recipe")
    text = (_REPO_ROOT / "Makefile").read_text(encoding="utf-8")
    start = text.find("\ndist-licenses:\n")
    recipe = text[start:text.find("\ndist-release:\n")]
    check(start > 0 and 'bash tools/collect-licenses.sh "$(DIST_DIR)" "$(MZ_TOOLCHAIN_DIR)"' in recipe,
          "dist-licenses calls collect-licenses.sh")
    dist = text[text.find("\ndist: "):start]
    check("tools/collect-dlls.sh" in dist and "collect-licenses.sh" not in dist,
          "the dist recipe collects the DLLs but not their licenses")
    release = text[text.find("\ndist-release:\n"):]
    check(0 < release.find("$(MAKE) dist\n") < release.find("$(MAKE) dist-licenses\n"),
          "dist-release runs dist and then dist-licenses")


def main():
    if _BASH is None:
        print("SKIP: bash not found")
        return 77
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        test_copy(tmp)
        test_unowned(tmp)
        test_no_license(tmp)
        test_empty_and_usage(tmp)
    test_makefile()
    if _failures:
        print(f"\nFAILED: {len(_failures)} check(s)")
        return 1
    print("\nAll checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
