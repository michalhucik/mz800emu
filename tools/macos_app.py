#!/usr/bin/env python3
"""Sestaví z výstupu `make dist` aplikace pro macOS a zabalí je do ZIPu. Volá ho `make portable-mac`.

Program přeložený obyčejným překladem potřebuje knihovny z Homebrew a nejde na něj pustit soubor z Finderu ani
Docku. Výsledná složka má tuto stavbu, každý ze čtyř emulátorů je samostatná aplikace:

    mz800emu-X.Y.Z-macos-<arch>/
        mz800emu.app  mz1500emu.app  mz700emu-pal.app  mz700emu-ntsc.app
        docs/  mcp-server/  LICENSE  README-macOS.txt

    <program>.app/Contents/Info.plist       jméno, verze, typy souborů
    <program>.app/Contents/MacOS/<program>  program
    <program>.app/Contents/Frameworks/      přibalené knihovny
    <program>.app/Contents/Resources/       ui_resources, locale, certs, licenses (se soupisem README.txt), LICENSE, ikona

Program v aplikaci hledá zdroje ve složce Resources a nastavení ukládá do
~/Library/Application Support/<program> (src/libs/sdlapp/sdlapp_paths.c). Dokumentace a obal MCP leží vedle aplikací:
skript mcp-server/mcpinit.sh vedle sebe zapisuje a zápis do aplikace by porušil její podpis.

Skript používá jen nástroje systému a Xcode Command Line Tools: otool, install_name_tool, codesign, sips, iconutil
a ditto. Aplikace jsou podepsané jen místně (ad hoc), bez účtu vývojáře Apple. Staženou aplikaci proto macOS napoprvé
zablokuje, návod je v přiloženém README-macOS.txt.

Na konci se zkontroluje, že všechny odkazy na knihovny míří do systému nebo do Frameworks a že podpis platí.
Postup je převzatý z programů mzdisk a TapeMZ. Funkce bez nástrojů macOS (verze, Info.plist, ikona z ICO) jdou
volat na všech systémech, testuje je tests/tools/test_macos_app.py.
"""
from pathlib import Path
import platform
import plistlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

import package_licenses

ROOT = Path(__file__).resolve().parent.parent
#: Společný začátek identifikátorů aplikací a typů souborů.
BUNDLE_PREFIX = "io.github.michalhucik"
#: Typy souborů deklarují všechny čtyři aplikace stejně, proto nesou jméno jedné z nich.
TYPE_PREFIX = BUNDLE_PREFIX + ".mz800emu"
FRAMEWORKS = "@executable_path/../Frameworks/"
#: Knihovny, které má každý macOS, se nepřibalují.
SYSTEM = ("/usr/lib/", "/System/")
#: Program, jméno v systému, ikona v src/windows_rc a doména překladů.
PROGRAMS = (
    ("mz800emu", "MZ-800 Emulator", "mz800emu.ico", "mz800emu"),
    ("mz1500emu", "MZ-1500 Emulator", "mz1500emu.ico", "mz1500emu"),
    ("mz700emu-pal", "MZ-700 Emulator (PAL)", "mz700emu.ico", "mz700emu"),
    ("mz700emu-ntsc", "MZ-700 Emulator (NTSC)", "mz700emu.ico", "mz700emu"),
)
#: Přípona a popis souborů, které jde otevřít dvojklikem a puštěním na ikonu. Seznam odpovídá
#: open_files_kind() v src/app/open_files.c; WAV má vlastní typ v systému (WAVE).
DOCUMENTS = (
    ("dsk", "Sharp MZ floppy disk image"),
    ("mzq", "Sharp MZ Quick Disk image (MZQ)"),
    ("qdf", "Sharp MZ Quick Disk image (QDF)"),
    ("qd", "Sharp MZ Quick Disk image (QD)"),
    ("mzf", "Sharp MZ program"),
    ("tmz", "TapeMZ tape image"),
    ("tzx", "TZX tape image"),
    ("mzt", "Sharp MZ tape image"),
    ("m12", "Sharp MZ program, M12"),
    ("tap", "ZX Spectrum tape image"),
    ("lep", "Sharp MZ tape pulse recording (LEP)"),
    ("l16", "Sharp MZ tape pulse recording (L16)"),
    ("mzs", "Sharp MZ emulator snapshot"),
    ("mzr", "Sharp MZ emulator input recording"),
)
WAVE = "com.microsoft.waveform-audio"
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
#: Soubory s licencí v kořeni balíku Homebrew: obvyklá jména a jména podle identifikátoru SPDX, která mají
#: balíky podle REUSE (GLib a json-glib mají jen LGPL-2.1-or-later.txt).
NOTICES = re.compile(r"(?:LICEN[CS]E|COPYING|COPYRIGHT|NOTICE)(?:[._-].*)?"
                     r"|(?:[AL]?GPL|MIT|BSD|Apache|MPL|ISC|Zlib|curl|Unlicense|CC0|BSL|OFL|Unicode|Python)"
                     r"(?:-[A-Za-z0-9.+-]+)?\.(?:txt|md)", re.I)
#: Velikosti ikony. Zdroj má na šířku 300 bodů, větší velikosti by byly jen zvětšenina.
ICON_SIZES = ((16, 1), (16, 2), (32, 1), (32, 2), (128, 1), (128, 2), (256, 1))

README = """Sharp MZ emulators {version} for macOS ({arch})

Requires macOS {minos} or newer.

    mz800emu.app        Sharp MZ-800
    mz1500emu.app       Sharp MZ-1500
    mz700emu-pal.app    Sharp MZ-700 (Europe)
    mz700emu-ntsc.app   Sharp MZ-700 (Japan)
    docs/               manuals (English in docs/en, Czech in docs/cz)
    mcp-server/         MCP server for AI agents, see mcp-server/README.md

First start
-----------
The applications are not signed with an Apple developer certificate, so macOS
blocks them after download:

1. Move the applications to the Applications folder and open one. macOS
   refuses.
2. Open System Settings > Privacy & Security, scroll down and click
   "Open Anyway" next to the application. Confirm.

Or remove the download mark from the whole folder in Terminal:

    xattr -dr com.apple.quarantine <folder with the applications>

This is needed only once for each application.

Settings and files
------------------
Each emulator keeps its settings, breakpoints, RAM disk backups and, by
default, screenshots and recordings in

    ~/Library/Application Support/<application name>/

for example ~/Library/Application Support/mz800emu/. In Finder use
Go > Go to Folder. Nothing is written into the applications themselves.

Opening files
-------------
Drop a DSK, MZQ, QDF, QD, MZF, TMZ, TZX, MZT, M12, TAP, WAV, LEP, L16, MZS
or MZR file onto the window or the icon in Finder or the Dock, or use Open With.

https://github.com/michalhucik/mz800emu
"""


def read_version(header_text):
    """Vrátí verzi emulátoru z textu src/emulator/cfgmain.h."""
    found = re.search(r'#define\s+CFGMAIN_EMULATOR_VERSION_NUM_STRING\s+"([0-9][A-Za-z0-9.-]*)"', header_text)
    if not found:
        raise ValueError("Emulator version not found in cfgmain.h")
    return found[1]


def ico_png(data):
    """Vrátí největší obrázek PNG uložený v souboru ICO (podle šířky v adresáři souboru).

    Ikony emulátorů mají jediný obrázek ve formátu PNG. Obrázky BMP se nepřevádějí."""
    if len(data) < 6 or struct.unpack("<HH", data[:4]) != (0, 1):
        raise ValueError("Not an ICO file")
    best = None
    for index in range(struct.unpack("<H", data[4:6])[0]):
        entry = data[6 + 16 * index:22 + 16 * index]
        if len(entry) < 16:
            raise ValueError("Truncated ICO directory")
        width, _, _, _, _, _, size, offset = struct.unpack("<BBBBHHII", entry)
        image = data[offset:offset + size]
        if image[:8] == PNG_SIGNATURE and len(image) == size and (best is None or (width or 256) > best[0]):
            best = (width or 256, image)
    if best is None:
        raise ValueError("No PNG image in the ICO file")
    return best[1]


def png_chunks(data):
    """Rozdělí PNG na dvojice (typ, data), kontrolní součty neověřuje."""
    if data[:8] != PNG_SIGNATURE:
        raise ValueError("Not a PNG image")
    chunks = []
    pos = 8
    while pos + 8 <= len(data):
        size, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + size]
        if len(body) != size:
            raise ValueError("Truncated PNG image")
        chunks.append((kind, body))
        pos += 12 + size
        if kind == b"IEND":
            return chunks
    raise ValueError("Truncated PNG image")


def png_chunk(kind, body):
    """Sestaví jeden blok PNG."""
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def square_png(data):
    """Doplní obrázek PNG průhlednými okraji na čtverec, obraz zůstane uprostřed.

    Ikona macOS musí být čtvercová a ikony emulátorů jsou na šířku. Umí jen formát těchto ikon:
    8 bitů na kanál, RGBA, bez prokládání; jiný je chyba. Čtvercový obrázek vrátí beze změny."""
    chunks = png_chunks(data)
    if not chunks or chunks[0][0] != b"IHDR" or len(chunks[0][1]) != 13:
        raise ValueError("PNG image without a header")
    width, height, depth, color, compression, filtering, interlace = struct.unpack(">IIBBBBB", chunks[0][1])
    if (depth, color, compression, filtering, interlace) != (8, 6, 0, 0, 0) or not width or not height:
        raise ValueError("Unsupported PNG image, expected 8-bit RGBA without interlacing")
    if width == height:
        return data

    stride = width * 4
    try:
        raw = zlib.decompress(b"".join(body for kind, body in chunks if kind == b"IDAT"))
    except zlib.error as error:
        raise ValueError(f"Damaged PNG image: {error}") from error
    if len(raw) != height * (stride + 1):
        raise ValueError("Damaged PNG image")
    rows = []
    previous = bytearray(stride)
    for y in range(height):
        kind = raw[y * (stride + 1)]
        row = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            left = row[x - 4] if x >= 4 else 0
            up = previous[x]
            corner = previous[x - 4] if x >= 4 else 0
            if kind == 1:
                row[x] = (row[x] + left) & 255
            elif kind == 2:
                row[x] = (row[x] + up) & 255
            elif kind == 3:
                row[x] = (row[x] + (left + up) // 2) & 255
            elif kind == 4:
                estimate = left + up - corner
                near = min((abs(estimate - left), 0, left), (abs(estimate - up), 1, up),
                           (abs(estimate - corner), 2, corner))[2]
                row[x] = (row[x] + near) & 255
            elif kind:
                raise ValueError("Damaged PNG image")
        rows.append(bytes(row))
        previous = row

    side = max(width, height)
    left = bytes(4 * ((side - width) // 2))
    right = bytes(4 * (side - width - (side - width) // 2))
    top = (side - height) // 2
    empty = b"\0" + bytes(side * 4)
    out = empty * top + b"".join(b"\0" + left + row + right for row in rows) + empty * (side - height - top)
    header = struct.pack(">IIBBBBB", side, side, 8, 6, 0, 0, 0)
    # bloky před obrazem (barevný prostor, gama) zůstávají, aby se nezměnily barvy
    kept = [(kind, body) for kind, body in chunks[1:] if kind in (b"sRGB", b"gAMA", b"cHRM", b"iCCP")]
    return PNG_SIGNATURE + png_chunk(b"IHDR", header) + b"".join(png_chunk(kind, body) for kind, body in kept) \
        + png_chunk(b"IDAT", zlib.compress(out, 9)) + png_chunk(b"IEND", b"")


def info_plist(program, title, version, minos, languages):
    """Obsah Info.plist. Verze aplikace smí mít jen čísla, přípona jako -dev se vynechá."""
    number = re.match(r"\d+(?:\.\d+)*", version)[0]
    types = [(f"{TYPE_PREFIX}.{ext}", ext, text) for ext, text in DOCUMENTS]
    documents = [{"CFBundleTypeName": text, "CFBundleTypeRole": "Editor", "LSHandlerRank": "Alternate",
                  "LSItemContentTypes": [uti], "CFBundleTypeExtensions": [ext]} for uti, ext, text in types]
    documents.append({"CFBundleTypeName": "Tape recording", "CFBundleTypeRole": "Viewer",
                      "LSHandlerRank": "Alternate", "LSItemContentTypes": [WAVE]})
    return {
        "CFBundleDevelopmentRegion": "en",
        "CFBundleDisplayName": title,
        "CFBundleDocumentTypes": documents,
        "CFBundleExecutable": program,
        "CFBundleIconFile": program,
        "CFBundleIdentifier": f"{BUNDLE_PREFIX}.{program}",
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleLocalizations": ["en", *languages],
        "CFBundleName": program,
        "CFBundlePackageType": "APPL",
        "CFBundleShortVersionString": number,
        "CFBundleVersion": number,
        "LSApplicationCategoryType": "public.app-category.utilities",
        "LSMinimumSystemVersion": minos,
        "NSHighResolutionCapable": True,
        "NSPrincipalClass": "NSApplication",
        "UTImportedTypeDeclarations": [
            {"UTTypeIdentifier": uti, "UTTypeDescription": text, "UTTypeConformsTo": ["public.data"],
             "UTTypeTagSpecification": {"public.filename-extension": [ext]}} for uti, ext, text in types],
    }


def run(*cmd):
    """Spustí příkaz a vrátí jeho výstup, při chybě vyvolá ValueError s textem chyby."""
    cmd = [str(part) for part in cmd]
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode:
        raise ValueError(f"{' '.join(cmd)} failed:\n{result.stdout}{result.stderr}")
    return result.stdout


def libraries(path):
    """Odkazy na knihovny v souboru Mach-O bez vlastního jména knihovny."""
    refs = re.findall(r"^\t(\S.*?) \(compatibility version", run("otool", "-L", path), re.M)
    own = run("otool", "-D", path).splitlines()[1:] if Path(path).suffix == ".dylib" else []
    return [ref for ref in refs if ref not in own]


def load_commands(path):
    """Vrátí cesty rpath a nejnižší verzi macOS jako dvojici čísel."""
    out = run("otool", "-l", path)
    rpaths = re.findall(r"cmd LC_RPATH\n\s*cmdsize \d+\n\s*path (.+?) \(offset", out)
    found = re.search(r"^\s*minos (\d+)\.(\d+)", out, re.M) or \
        re.search(r"LC_VERSION_MIN_MACOSX\n.*\n\s*version (\d+)\.(\d+)", out)
    return rpaths, tuple(map(int, found.groups())) if found else (0, 0)


def locate(ref, source, rpaths):
    """Najde skutečný soubor odkazu z knihovny nebo programu source."""
    here = str(Path(source).resolve().parent)

    def expand(text):
        """Dosadí složku zdrojového souboru, program sám leží mimo aplikaci."""
        return Path(text.replace("@loader_path", here).replace("@executable_path", here))

    if ref.startswith("@rpath/"):
        places = [expand(p) / ref[len("@rpath/"):] for p in [*rpaths, here]]
    else:
        places = [expand(ref)]
    for place in places:
        if place.is_file():
            return place.resolve()
    raise ValueError(f"Library {ref} needed by {source} not found")


def bundle_libraries(program, source, frameworks):
    """Přibalí nesystémové knihovny a přepíše odkazy na ně.

    program je kopie v aplikaci, source původní soubor, od kterého se knihovny hledají.
    Vrátí slovník soubor v aplikaci -> původní soubor."""
    frameworks.mkdir()
    done = {}
    queue = [(program, source)]
    while queue:
        target, origin = queue.pop()
        rpaths, _ = load_commands(origin)
        changes = []
        for ref in libraries(origin):
            if ref.startswith(SYSTEM):
                continue
            real = locate(ref, origin, rpaths)
            copy = frameworks / Path(ref).name
            if copy not in done:
                done[copy] = real
                shutil.copy(real, copy)
                copy.chmod(0o755)
                queue.append((copy, real))
            elif done[copy] != real:
                raise ValueError(f"Two different libraries named {copy.name}: {done[copy]} and {real}")
            changes += ["-change", ref, FRAMEWORKS + copy.name]
        for rpath in dict.fromkeys(rpaths):
            changes += ["-delete_rpath", rpath]
        if target != program:
            changes += ["-id", FRAMEWORKS + target.name]
        if changes:
            # Úprava zneplatní podpis, na konci se podepíše všechno znovu.
            run("install_name_tool", *changes, target)
    return done


#: Licence, které v balíku Homebrew chybí: Homebrew instaluje jen soubory z kořene
#: zdrojů a licence přibalené knihovny bývá hlouběji (gettext má v kořeni GPL 3
#: programů, text LGPL knihovny libintl je až v gettext-runtime/intl). Složka má
#: podsložku pojmenovanou podle balíku, její obsah se přidá k licencím z balíku.
EXTRA_NOTICES = ROOT / "tools" / "macos_licenses"


def library_notices(sources, extra=EXTRA_NOTICES):
    """Najde licence přibalených knihoven v jejich balících Homebrew.

    K souborům z balíku přidá soubory ze složky extra/<balík> i s podsložkami
    (viz EXTRA_NOTICES). Vrátí slovník cesta v Resources -> soubor. Knihovna
    bez nalezené licence je chyba."""
    files = {}
    missing = []
    for source in sources:
        parts = source.parts
        if "Cellar" not in parts or len(parts) < parts.index("Cellar") + 4:
            missing.append(str(source))
            continue
        keg = Path(*parts[:parts.index("Cellar") + 3])
        found = [p for p in sorted(keg.iterdir()) if p.is_file() and NOTICES.fullmatch(p.name)]
        if not found:
            # balíky podle REUSE (GLib, json-glib) mají licence jen ve složce LICENSES nebo v dokumentaci
            for place in ("LICENSES", "share/licenses", "share/doc"):
                found += [p for p in sorted((keg / place).rglob("*")) if p.is_file()
                          and (place == "LICENSES" or NOTICES.fullmatch(p.name))]
        if not found:
            listing = ", ".join(sorted(p.name + ("/" if p.is_dir() else "") for p in keg.iterdir()))
            missing.append(f"{source} (keg has: {listing})")
        for notice in found:
            files[f"licenses/{keg.parent.name}/{notice.name}"] = notice
        added = extra / keg.parent.name
        if added.is_dir():
            for notice in sorted(p for p in added.rglob("*") if p.is_file()):
                files[f"licenses/{keg.parent.name}/{notice.relative_to(added).as_posix()}"] = notice
    if missing:
        raise ValueError("Missing library notices: " + ", ".join(missing))
    return files


def make_icon(ico, out):
    """Z obrázku PNG v souboru ICO vyrobí ikonu .icns; obrázek na šířku doplní na čtverec."""
    with tempfile.TemporaryDirectory() as tmp:
        logo = Path(tmp) / "logo.png"
        logo.write_bytes(square_png(ico_png(Path(ico).read_bytes())))
        folder = Path(tmp) / "app.iconset"
        folder.mkdir()
        for size, scale in ICON_SIZES:
            name = f"icon_{size}x{size}{'@2x' if scale == 2 else ''}.png"
            run("sips", "-z", size * scale, size * scale, logo, "--out", folder / name)
        run("iconutil", "-c", "icns", folder, "-o", out)


def verify(app, files):
    """Ověří, že aplikace nepotřebuje nic mimo systém a že podpis platí."""
    frameworks = app / "Contents" / "Frameworks"
    for path in files:
        for ref in libraries(path):
            inside = ref.startswith(FRAMEWORKS) and (frameworks / ref[len(FRAMEWORKS):]).is_file()
            if not inside and not ref.startswith(SYSTEM):
                raise ValueError(f"{path} still depends on {ref}")
        if load_commands(path)[0]:
            raise ValueError(f"{path} still has an rpath")
    run("codesign", "--verify", "--deep", "--strict", app)


def build_app(dist, folder, program, title, icon, domain, version):
    """Sestaví jednu aplikaci. Vrátí (nejnižší verze macOS, jména přibalených knihoven)."""
    app = folder / f"{program}.app"
    contents = app / "Contents"
    resources = contents / "Resources"
    (contents / "MacOS").mkdir(parents=True)
    resources.mkdir()

    source = dist / program
    if not source.is_file():
        raise ValueError(f"Program {source} not found, run make dist first")
    binary = contents / "MacOS" / program
    shutil.copy(source, binary)
    binary.chmod(0o755)
    bundled = bundle_libraries(binary, source, contents / "Frameworks")

    shutil.copytree(dist / "ui_resources", resources / "ui_resources")
    languages = []
    for catalog in sorted((dist / "locale").glob(f"*/LC_MESSAGES/{domain}.mo")):
        target = resources / catalog.relative_to(dist)
        target.parent.mkdir(parents=True)
        shutil.copy(catalog, target)
        languages.append(catalog.parts[-3])
    if not languages:
        raise ValueError(f"No {domain}.mo catalog in {dist / 'locale'}")
    # certifikáty pro kontrolu nové verze: přibalený curl je mimo Homebrew nemá odkud vzít
    (resources / "certs").mkdir()
    shutil.copy(ROOT / "docs" / "certs" / "cacert.pem", resources / "certs")
    shutil.copy(dist / "LICENSE", resources)
    for target, notice in library_notices(bundled.values()).items():
        path = resources / target
        path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(notice, path)
    # až po licencích knihoven: soupis vypisuje složky, které v licenses/ najde
    try:
        package_licenses.package(resources)
    except package_licenses.Missing as error:
        raise ValueError(f"Missing licenses: {error}") from error
    make_icon(ROOT / "src" / "windows_rc" / icon, resources / f"{program}.icns")

    code = [binary, *sorted(bundled)]
    minos = max(load_commands(path)[1] for path in code)
    with (contents / "Info.plist").open("wb") as stream:
        plistlib.dump(info_plist(program, title, version, "{}.{}".format(*minos), languages), stream)

    for path in [*sorted(bundled), app]:        # nejdřív knihovny, pak celek
        run("codesign", "--force", "--sign", "-", path)
    verify(app, code)
    return minos, sorted(path.name for path in bundled)


def build(dist, out):
    """Sestaví složku a ZIP ve složce out, předchozí výsledek stejného jména nahradí."""
    version = read_version((ROOT / "src" / "emulator" / "cfgmain.h").read_text(encoding="utf-8"))
    arch = platform.machine()
    name = f"mz800emu-{version}-macos-{arch}"
    folder = out / name
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)

    minos = (0, 0)
    for program, title, icon, domain in PROGRAMS:
        app_minos, names = build_app(dist, folder, program, title, icon, domain, version)
        minos = max(minos, app_minos)
        print(f"Bundled libraries of {program}: " + ", ".join(names))

    shutil.copytree(dist / "docs", folder / "docs")
    shutil.copytree(dist / "mcp-server", folder / "mcp-server")
    shutil.copy(dist / "LICENSE", folder)
    required = "{}.{}".format(*minos)
    (folder / "README-macOS.txt").write_text(README.format(version=version, arch=arch, minos=required),
                                             encoding="utf-8")

    archive = folder.with_name(name + ".zip")
    archive.unlink(missing_ok=True)
    run("ditto", "-c", "-k", "--keepParent", folder, archive)       # zachová práva a podpis
    print(f"Requires macOS {required} or newer ({arch})")
    print(f"=== Done: {archive} ===")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("Usage: macos_app.py <dist dir> <output dir>")
    if sys.platform != "darwin":
        sys.exit("The applications can be built only on macOS")
    try:
        build(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
    except (OSError, ValueError) as error:
        sys.exit(f"Packaging failed: {error}")
