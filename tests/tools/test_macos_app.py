#!/usr/bin/env python3
"""Test čistých funkcí stavby aplikací pro macOS (``tools/macos_app.py``).

Nástroje macOS (otool, codesign, sips, iconutil, ditto) test nevolá, běží
proto na všech systémech. Stavbu samotnou ověřuje úloha ``macos`` v
``.github/workflows/build.yml``. Test ověřuje:

  1. ``read_version``: verze z ``src/emulator/cfgmain.h`` skutečného zdroje
     i z pokusných textů; chybějící definice je chyba.
  2. ``ico_png``: ikony všech programů v ``src/windows_rc`` obsahují obrázek
     PNG; soubor s víc obrázky vrátí největší PNG; soubor jen s BMP,
     useknutý nebo cizí soubor je chyba. ``square_png``: obrázek na šířku
     i na výšku doplní průhlednými okraji na čtverec a body obrazu zachová
     (všech pět filtrů řádku PNG), čtverec vrátí beze změny, jiný formát
     je chyba; ikony programů převede na čtverec.
  3. ``info_plist``: jméno programu, identifikátor, verze bez přípony, jazyky,
     typy souborů; výsledek jde uložit jako plist.
  4. Typy souborů v ``DOCUMENTS`` a WAV odpovídají příponám, které otevírá
     ``open_files_kind()`` v ``src/app/open_files.c``.
  5. ``PROGRAMS`` odpovídá ``MZ_EMU_TARGETS`` v Makefile, ikony existují
     a domény překladů jsou v ``I18N_DOMAINS``.
  6. Makefile má cíl ``portable-mac`` nad ``dist`` a volá skript.

Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""
from pathlib import Path
import plistlib
import re
import struct
import sys
import tempfile
import unittest
import zlib

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import macos_app  # noqa: E402

PNG = b"\x89PNG\r\n\x1a\n"


def ico(images):
    """Sestaví soubor ICO z dvojic (šířka, data obrázku)."""
    head = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    body = b""
    for width, data in images:
        head += struct.pack("<BBBBHHII", width % 256, width % 256, 0, 0, 1, 32, len(data), offset + len(body))
        body += data
    return head + body


class Version(unittest.TestCase):
    def test_source(self):
        text = (ROOT / "src" / "emulator" / "cfgmain.h").read_text(encoding="utf-8")
        self.assertRegex(macos_app.read_version(text), r"^\d+\.\d+\.\d+")

    def test_text(self):
        self.assertEqual("2.0.9", macos_app.read_version('#define CFGMAIN_EMULATOR_VERSION_NUM_STRING "2.0.9"\n'))
        self.assertEqual("3.1.0-dev",
                         macos_app.read_version('x\n#define  CFGMAIN_EMULATOR_VERSION_NUM_STRING\t"3.1.0-dev"\n'))

    def test_missing(self):
        for text in ("", '#define CFGMAIN_EMULATOR_VERSION_NUM_STRING ""', '#define OTHER "1.0"'):
            with self.assertRaises(ValueError):
                macos_app.read_version(text)


def paeth(left, up, corner):
    """Odhad filtru 4 podle specifikace PNG."""
    estimate = left + up - corner
    pa, pb, pc = abs(estimate - left), abs(estimate - up), abs(estimate - corner)
    return left if pa <= pb and pa <= pc else up if pb <= pc else corner


def make_png(width, height, pixel, filters=(0,), color=6, depth=8, interlace=0):
    """Sestaví PNG RGBA; pixel(x, y) vrací čtyři bajty, řádek y má filtr filters[y % len(filters)]."""
    raw = b""
    previous = bytes(width * 4)
    for y in range(height):
        row = b"".join(bytes(pixel(x, y)) for x in range(width))
        kind = filters[y % len(filters)]
        out = bytearray()
        for x in range(len(row)):
            left = row[x - 4] if x >= 4 else 0
            up = previous[x]
            corner = previous[x - 4] if x >= 4 else 0
            guess = (0, left, up, (left + up) // 2, paeth(left, up, corner))[kind]
            out.append((row[x] - guess) & 255)
        raw += bytes([kind]) + bytes(out)
        previous = row
    header = struct.pack(">IIBBBBB", width, height, depth, color, 0, 0, interlace)
    return PNG + macos_app.png_chunk(b"IHDR", header) + macos_app.png_chunk(b"gAMA", struct.pack(">I", 45455)) \
        + macos_app.png_chunk(b"IDAT", zlib.compress(raw)) + macos_app.png_chunk(b"IEND", b"")


def pixels(png):
    """Rozměry a body PNG ze square_png() (všechny řádky s filtrem 0) jako slovník (x, y) -> bajty."""
    chunks = dict(macos_app.png_chunks(png))
    width, height = struct.unpack(">II", chunks[b"IHDR"][:8])
    raw = zlib.decompress(chunks[b"IDAT"])
    out = {}
    for y in range(height):
        row = raw[y * (width * 4 + 1):(y + 1) * (width * 4 + 1)]
        assert row[0] == 0
        for x in range(width):
            out[(x, y)] = row[1 + 4 * x:5 + 4 * x]
    return width, height, out


class Icon(unittest.TestCase):
    def test_sources(self):
        for program, _, icon, _ in macos_app.PROGRAMS:
            png = macos_app.ico_png((ROOT / "src" / "windows_rc" / icon).read_bytes())
            self.assertEqual(PNG, png[:8], program)
            width, height = struct.unpack(">II", png[16:24])
            square = macos_app.square_png(png)
            side, side2, body = pixels(square)
            self.assertEqual((max(width, height), max(width, height)), (side, side2), program)
            self.assertGreaterEqual(side, 256, program)
            # rohy jsou průhledné okraje, uprostřed je obraz
            self.assertEqual(bytes(4), body[(0, 0)], program)
            self.assertEqual(bytes(4), body[(side - 1, side - 1)], program)
            self.assertTrue(any(body[(x, side // 2)][3] for x in range(side)), program)

    def test_square_wide_and_tall(self):
        def pixel(x, y):
            return (x * 37 + 11) & 255, (y * 53 + 7) & 255, (x * y + 3) & 255, 255 - ((x + y) & 127)

        for width, height in ((7, 3), (3, 7), (6, 5), (1, 4)):
            for filters in ((0,), (1,), (2,), (3,), (4,), (0, 1, 2, 3, 4), (4, 3, 2, 1)):
                side, side2, body = pixels(macos_app.square_png(make_png(width, height, pixel, filters)))
                name = f"{width}x{height} filters {filters}"
                self.assertEqual((max(width, height), max(width, height)), (side, side2), name)
                dx, dy = (side - width) // 2, (side - height) // 2
                for y in range(side):
                    for x in range(side):
                        inside = dx <= x < dx + width and dy <= y < dy + height
                        want = bytes(pixel(x - dx, y - dy)) if inside else bytes(4)
                        self.assertEqual(want, body[(x, y)], f"{name} at {x},{y}")

    def test_square_kept(self):
        png = make_png(5, 5, lambda x, y: (x, y, 0, 255), (3,))
        self.assertEqual(png, macos_app.square_png(png))
        chunks = [kind for kind, _ in macos_app.png_chunks(macos_app.square_png(make_png(4, 2, lambda x, y: (1, 2, 3, 4))))]
        self.assertEqual([b"IHDR", b"gAMA", b"IDAT", b"IEND"], chunks)

    def test_square_errors(self):
        good = make_png(4, 2, lambda x, y: (1, 2, 3, 4))
        bad = [b"", b"GIF89a", good[:-12], good[:40],
               make_png(4, 2, lambda x, y: (1, 2, 3, 4), color=2),
               make_png(4, 2, lambda x, y: (1, 2, 3, 4), depth=16),
               make_png(4, 2, lambda x, y: (1, 2, 3, 4), interlace=1),
               make_png(4, 2, lambda x, y: (1, 2, 3, 4)).replace(b"IDAT", b"IDAT", 1)[:60] + good[-12:]]
        for data in bad:
            with self.assertRaises(ValueError):
                macos_app.square_png(data)

    def test_largest_png(self):
        small, large, bmp = PNG + b"small", PNG + b"large!", b"\x28\x00\x00\x00bitmap"
        self.assertEqual(large, macos_app.ico_png(ico([(48, small), (256, large), (128, bmp)])))
        self.assertEqual(large, macos_app.ico_png(ico([(256, large), (48, small)])))

    def test_errors(self):
        bmp = b"\x28\x00\x00\x00bitmap"
        whole = ico([(256, PNG + b"data")])
        for data in (b"", b"MZ\x00\x00\x00\x00", ico([(32, bmp)]), ico([]), whole[:-2], whole[:10]):
            with self.assertRaises(ValueError):
                macos_app.ico_png(data)


class Notices(unittest.TestCase):
    def test_names(self):
        for name in ("LICENSE", "LICENSE.txt", "License.md", "COPYING", "COPYING.LIB", "COPYRIGHT", "NOTICE",
                     "LICENCE", "LGPL-2.1-or-later.txt", "GPL-3.0-only.txt", "MIT.txt", "Zlib.txt",
                     "BSD-3-Clause.txt", "Apache-2.0.txt", "curl.txt"):
            self.assertTrue(macos_app.NOTICES.fullmatch(name), name)
        for name in ("README.md", "NEWS", "INSTALL_RECEIPT.json", "sbom.spdx.json", "ChangeLog", "AUTHORS",
                     "TODO.txt", "MITIGATIONS.txt", "lib", "share"):
            self.assertFalse(macos_app.NOTICES.fullmatch(name), name)

    def test_keg_and_extra_files(self):
        """Licence z kořene balíku, ze složky LICENSES a přidané soubory i s podsložkami."""
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            cellar = tmp / "opt" / "homebrew" / "Cellar"
            for path, text in (("gettext/1.0/COPYING", "GPL 3"), ("gettext/1.0/README", "readme"),
                               ("gettext/1.0/lib/libintl.8.dylib", "lib"),
                               ("glib/2.90.2/LICENSES/LGPL-2.1-or-later.txt", "LGPL"),
                               ("glib/2.90.2/NEWS", "news"), ("glib/2.90.2/lib/libglib-2.0.0.dylib", "lib")):
                (cellar / path).parent.mkdir(parents=True, exist_ok=True)
                (cellar / path).write_text(text)
            extra = tmp / "extra"
            (extra / "gettext" / "gettext-runtime" / "intl").mkdir(parents=True)
            (extra / "gettext" / "gettext-runtime" / "intl" / "COPYING.LIB").write_text("LGPL 2.1")
            (extra / "unused" / "x").mkdir(parents=True)
            (extra / "unused" / "x" / "LICENSE").write_text("unused")
            sources = [cellar / "gettext/1.0/lib/libintl.8.dylib", cellar / "glib/2.90.2/lib/libglib-2.0.0.dylib"]
            files = macos_app.library_notices(sources, extra)
            self.assertEqual({k: v.read_text() for k, v in files.items()},
                             {"licenses/gettext/COPYING": "GPL 3",
                              "licenses/gettext/gettext-runtime/intl/COPYING.LIB": "LGPL 2.1",
                              "licenses/glib/LGPL-2.1-or-later.txt": "LGPL"})
            (cellar / "bare/1.0/lib").mkdir(parents=True)
            with self.assertRaises(ValueError) as error:
                macos_app.library_notices([cellar / "bare/1.0/lib/libbare.dylib"], extra)
            self.assertIn("libbare.dylib", str(error.exception))

    def test_gettext_lgpl(self):
        """Balík gettext v Homebrew má jen GPL 3; text LGPL knihovny libintl přikládá repozitář."""
        folder = macos_app.EXTRA_NOTICES / "gettext" / "gettext-runtime"
        text = (folder / "intl" / "COPYING.LIB").read_text(encoding="utf-8")
        self.assertIn("GNU LESSER GENERAL PUBLIC LICENSE", text.splitlines()[0])
        self.assertIn("Version 2.1", text.splitlines()[1])
        self.assertIn("intl/COPYING.LIB", (folder / "COPYING").read_text(encoding="utf-8"))


class Plist(unittest.TestCase):
    def test_content(self):
        info = macos_app.info_plist("mz700emu-pal", "MZ-700 Emulator (PAL)", "2.1.0-dev", "26.0", ["cs", "de"])
        self.assertEqual("mz700emu-pal", info["CFBundleExecutable"])
        self.assertEqual("mz700emu-pal", info["CFBundleIconFile"])
        self.assertEqual("io.github.michalhucik.mz700emu-pal", info["CFBundleIdentifier"])
        self.assertEqual("MZ-700 Emulator (PAL)", info["CFBundleDisplayName"])
        self.assertEqual("2.1.0", info["CFBundleShortVersionString"])
        self.assertEqual("2.1.0", info["CFBundleVersion"])
        self.assertEqual("26.0", info["LSMinimumSystemVersion"])
        self.assertEqual(["en", "cs", "de"], info["CFBundleLocalizations"])
        self.assertTrue(info["NSHighResolutionCapable"])
        self.assertEqual(info, plistlib.loads(plistlib.dumps(info)))

    def test_types_shared(self):
        # všechny aplikace deklarují tytéž typy souborů, liší se jen identifikátor aplikace
        infos = [macos_app.info_plist(p, t, "2.0.8", "26.0", []) for p, t, _, _ in macos_app.PROGRAMS]
        for info in infos[1:]:
            self.assertEqual(infos[0]["UTImportedTypeDeclarations"], info["UTImportedTypeDeclarations"])
            self.assertEqual(infos[0]["CFBundleDocumentTypes"], info["CFBundleDocumentTypes"])
        self.assertEqual(len(infos), len({info["CFBundleIdentifier"] for info in infos}))
        declared = {d["UTTypeIdentifier"] for d in infos[0]["UTImportedTypeDeclarations"]}
        used = {uti for d in infos[0]["CFBundleDocumentTypes"] for uti in d["LSItemContentTypes"]}
        self.assertEqual(declared | {macos_app.WAVE}, used)


class Sources(unittest.TestCase):
    def test_extensions(self):
        text = (ROOT / "src" / "app" / "open_files.c").read_text(encoding="utf-8")
        opened = set(re.findall(r'\{\s*"\.([a-z0-9]+)",\s*OPEN_FILE_[A-Z]+\s*\}', text))
        self.assertIn("dsk", opened)
        packaged = {ext for ext, _ in macos_app.DOCUMENTS} | {"wav", "wave"}
        self.assertEqual(opened, packaged)

    def test_programs(self):
        makefile = (ROOT / "Makefile").read_text(encoding="utf-8")
        targets = re.search(r"^MZ_EMU_TARGETS\s*:=\s*(.+)$", makefile, re.M)[1].split()
        domains = re.search(r"^I18N_DOMAINS\s*:=\s*(.+)$", makefile, re.M)[1].split()
        self.assertEqual(sorted(targets), sorted(p for p, _, _, _ in macos_app.PROGRAMS))
        for program, _, icon, domain in macos_app.PROGRAMS:
            self.assertTrue((ROOT / "src" / "windows_rc" / icon).is_file(), program)
            self.assertIn(domain, domains, program)

    def test_makefile_target(self):
        makefile = (ROOT / "Makefile").read_text(encoding="utf-8")
        self.assertRegex(makefile, r"(?m)^portable-mac: dist\n\t.*python3 tools/macos_app\.py \$\(DIST_DIR\) \$\(PORTABLE_DIR\)$")


if __name__ == "__main__":
    unittest.main(verbosity=2)
