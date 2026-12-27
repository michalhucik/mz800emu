#!/usr/bin/env python3
"""Test doplnění licencí do balíku ``tools/package_licenses.py``.

``make dist-licenses`` a ``tools/macos_app.py`` skriptem přidávají do balíku licence
kódu přeloženého přímo do programů a soupis ``licenses/README.txt``. Test
skript pouští nad dočasnou kopií ``ui_resources`` a ověřuje:

  1. Balík s písmy a certifikáty dostane licence všech částí vloženého kódu,
     text MPL k certifikátům a soupis; soupis uvádí i složky knihoven, které
     v ``licenses/`` už byly, a každá cesta v něm v balíku existuje.
  2. Balík bez certifikátů (Linux) text MPL nedostane.
  3. Písmo bez řádku v RESOURCES je chyba se jménem souboru.
  4. Chybějící text licence písma je chyba se jménem souboru.
  5. Každé písmo ve složkách písem repozitáře má řádek v RESOURCES a každý
     soubor s licencí z EMBEDDED, DATA a RESOURCES v repozitáři je.
  6. Příkazová řádka: kód 0, 1 při chybějící licenci, 2 při špatném použití.
  7. Recept ``dist-licenses`` v Makefile skript volá až po sběru licencí knihoven
     a ``tools/macos_app.py`` až po licencích knihoven.

Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import package_licenses  # noqa: E402


def make_package(tmp, certs=True):
    """Založí v tmp kostru balíku: ui_resources z repozitáře, LICENSE a volitelně certifikáty."""
    root = Path(tmp) / "package"
    shutil.copytree(ROOT / "ui_resources" / "imgui", root / "ui_resources" / "imgui")
    shutil.copy(ROOT / "LICENSE", root)
    if certs:
        (root / "certs").mkdir()
        (root / "certs" / "cacert.pem").write_text("certificates")
    return root


def readme_paths(root):
    """Cesty uvedené v soupisu (řádky odsazené o šest mezer)."""
    text = (root / "licenses" / "README.txt").read_text(encoding="utf-8")
    return [line.strip() for line in text.splitlines() if line.startswith("      ")]


class Package(unittest.TestCase):
    def test_full_package(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = make_package(tmp)
            (root / "licenses" / "sdl3").mkdir(parents=True)
            (root / "licenses" / "sdl3" / "LICENSE.txt").write_text("zlib")
            count = package_licenses.package(root)
            self.assertEqual(count, len(package_licenses.EMBEDDED) + len(package_licenses.DATA))
            for _, source, folder in package_licenses.EMBEDDED:
                copy = root / "licenses" / folder / Path(source).name
                self.assertEqual(copy.read_bytes(), (ROOT / source).read_bytes(), source)
            self.assertIn("Mozilla Public License Version 2.0",
                          (root / "licenses" / "cacert" / "MPL-2.0.txt").read_text(encoding="utf-8"))
            text = (root / "licenses" / "README.txt").read_text(encoding="utf-8")
            libraries = text.split("Bundled libraries")[1].split("Fonts and images")[0]
            self.assertEqual([line.strip() for line in libraries.splitlines() if line.startswith("  ")],
                             ["licenses/sdl3/"])               # vložený kód mezi knihovnami není
            self.assertIn("Dear ImGui (MIT)\n      licenses/imgui/", text)
            self.assertIn("GNU General Public License", text)
            paths = readme_paths(root)
            self.assertGreaterEqual(len(paths), count + len(package_licenses.RESOURCES))
            for path in paths:
                self.assertTrue((root / path).exists(), path)

    def test_without_certificates(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = make_package(tmp, certs=False)
            self.assertEqual(package_licenses.package(root), len(package_licenses.EMBEDDED))
            self.assertFalse((root / "licenses" / "cacert").exists())
            self.assertNotIn("cacert", (root / "licenses" / "README.txt").read_text(encoding="utf-8"))

    def test_unknown_font(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = make_package(tmp)
            (root / "ui_resources" / "imgui" / "fonts" / "Stranger-Bold.ttf").write_bytes(b"font")
            with self.assertRaises(package_licenses.Missing) as error:
                package_licenses.package(root)
            self.assertIn("Stranger-Bold.ttf", str(error.exception))
            self.assertFalse((root / "licenses").exists())

    def test_missing_font_license(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = make_package(tmp)
            (root / "ui_resources" / "imgui" / "fonts" / "NotoSansJP-OFL.txt").unlink()
            with self.assertRaises(package_licenses.Missing) as error:
                package_licenses.package(root)
            self.assertIn("NotoSansJP-OFL.txt", str(error.exception))

    def test_missing_repository_license(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = make_package(tmp)
            with self.assertRaises(package_licenses.Missing) as error:
                package_licenses.package(root, Path(tmp) / "empty")
            self.assertIn("src/libs/imgui/LICENSE.txt", str(error.exception))


class Repository(unittest.TestCase):
    def test_license_files_exist(self):
        sources = [source for _, source, _ in package_licenses.EMBEDDED]
        sources += [source for _, _, source, _ in package_licenses.DATA]
        sources += [notice for _, _, notice, _ in package_licenses.RESOURCES]
        for source in sources:
            self.assertTrue((ROOT / source).is_file(), source)

    def test_fonts_listed(self):
        package_licenses.check_resources(ROOT)
        listed = sorted(name for _, _, _, names in package_licenses.RESOURCES for name in names)
        found = sorted(p.name for folder in package_licenses.FONT_DIRS for p in (ROOT / folder).glob("*.ttf"))
        self.assertEqual(listed, found)

    def test_license_texts(self):
        fonts = ROOT / "ui_resources" / "imgui" / "fonts"
        self.assertIn("Apache License", (fonts / "DroidSans-LICENSE.txt").read_text(encoding="utf-8"))
        self.assertIn("SIL OPEN FONT LICENSE Version 1.1", (fonts / "NotoSansJP-OFL.txt").read_text(encoding="utf-8"))
        self.assertIn("Apache License", (ROOT / "src/libs/imwidgets/LICENSE").read_text(encoding="utf-8"))


class CommandLine(unittest.TestCase):
    def run_script(self, *args):
        return subprocess.run([sys.executable, str(ROOT / "tools" / "package_licenses.py"), *args],
                              capture_output=True, text=True)

    def test_codes(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = make_package(tmp)
            done = self.run_script(str(root))
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            self.assertIn("licenses/README.txt", done.stdout)
            (root / "ui_resources" / "imgui" / "images" / "flags" / "LICENSE.txt").unlink()
            failed = self.run_script(str(root))
            self.assertEqual(failed.returncode, 1)
            self.assertIn("flags/LICENSE.txt", failed.stderr)
            self.assertEqual(self.run_script().returncode, 2)
            self.assertEqual(self.run_script(str(root / "nowhere")).returncode, 2)


class Callers(unittest.TestCase):
    def test_makefile_order(self):
        text = (ROOT / "Makefile").read_text(encoding="utf-8")
        recipe = text[text.index("\ndist-licenses:\n"):text.index("\ndist-release:\n")]
        collect = recipe.index('bash tools/collect-licenses.sh "$(DIST_DIR)"')
        package = recipe.index('python3 tools/package_licenses.py "$(DIST_DIR)"')
        self.assertLess(collect, package)
        self.assertNotIn("package_licenses.py", text[text.index("\ndist: "):text.index("\ndist-licenses:\n")])

    def test_macos_app_order(self):
        text = (ROOT / "tools" / "macos_app.py").read_text(encoding="utf-8")
        self.assertLess(text.index("library_notices(bundled.values())"), text.index("package_licenses.package(resources)"))


if __name__ == "__main__":
    unittest.main(verbosity=2)
