#!/usr/bin/env python3
"""Doplní do balíku licence vloženého cizího kódu a soupis licencí.

Volá ho ``make dist-licenses`` (po sběru licencí knihoven DLL) a ``tools/macos_app.py``
(pro složku Resources každé aplikace). Do kořene balíku přidá:

    licenses/<část>/...     texty licencí kódu přeloženého přímo do programů
                            (EMBEDDED) a souborů přibalených mimo ui_resources
                            (DATA; jen když soubor v balíku je)
    licenses/README.txt     soupis: vložený kód, přibalené knihovny (složky,
                            které v licenses/ už jsou) a písma s obrázky

Licence písem a obrázků leží v ui_resources/ a balík tu složku kopíruje celou;
soupis na ně jen odkazuje (RESOURCES). Skript kontroluje, že každý takový
soubor s licencí v balíku je a že ve složce písem není písmo bez řádku
v RESOURCES: nové písmo bez zapsané licence cíl dist-licenses zastaví.

Použití:

    python3 tools/package_licenses.py <kořen balíku>

Výstup anglicky. Návratový kód: 0 = hotovo, 1 = chybí licence (zpráva na
stderr), 2 = špatné použití.
"""

import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

#: Vložený cizí kód: (popis do soupisu, soubor s licencí v repozitáři, složka v licenses/).
EMBEDDED = (
    ("Dear ImGui (MIT)", "src/libs/imgui/LICENSE.txt", "imgui"),
    ("ImGuiFileDialog (MIT)", "src/libs/igfd/LICENSE", "ImGuiFileDialog"),
    ("dirent for Windows, part of ImGuiFileDialog (MIT)", "src/libs/igfd/dirent/LICENSE", "dirent"),
    ("stb_image, stb_image_resize2, stb_image_write (MIT or public domain)", "src/libs/igfd/stb/LICENSE", "stb"),
    ("ImWidgets (Apache License 2.0)", "src/libs/imwidgets/LICENSE", "ImWidgets"),
    ("IconFontCppHeaders (zlib)", "src/ui-imgui/overlay/res/IconFontCppHeaders-licence.txt", "IconFontCppHeaders"),
)

#: Přibalené soubory mimo ui_resources: (popis, soubor v balíku, soubor s licencí v repozitáři, složka
#: v licenses/). Licence se přidá, jen když soubor v balíku je (certifikáty balík pro Linux nemá).
DATA = (
    ("CA certificates certs/cacert.pem, extracted from Mozilla by the curl project (Mozilla Public License 2.0)",
     "certs/cacert.pem", "tools/licenses/MPL-2.0.txt", "cacert"),
)

#: Složka písem v balíku; každé písmo v ní musí mít řádek v RESOURCES.
FONT_DIRS = ("ui_resources/imgui/fonts", "ui_resources/imgui/symbols")

#: Písma a obrázky z ui_resources/: (popis, licence, soubor s licencí v balíku, soubory, kterých se týká).
RESOURCES = (
    ("Inter font", "SIL Open Font License 1.1", "ui_resources/imgui/fonts/Inter-LICENSE.txt",
     ("Inter-Regular.ttf", "Inter-SemiBold.ttf")),
    ("JetBrains Mono font", "SIL Open Font License 1.1", "ui_resources/imgui/fonts/JetBrainsMono-OFL.txt",
     ("JetBrainsMono-Regular.ttf",)),
    ("Lucide icons", "ISC", "ui_resources/imgui/fonts/lucide-LICENSE.txt", ("lucide.ttf",)),
    ("Noto Sans CJK JP font", "SIL Open Font License 1.1", "ui_resources/imgui/fonts/NotoSansJP-OFL.txt",
     ("NotoSansJP-Regular.ttf",)),
    ("Droid Sans font", "Apache License 2.0", "ui_resources/imgui/fonts/DroidSans-LICENSE.txt",
     ("DroidSans.ttf",)),
    ("mzglyphs font (Sharp MZ characters), part of the emulator", "GNU General Public License version 3",
     "LICENSE", ("mzglyphs.ttf",)),
    ("Language flags from flagcdn.com (Flagpedia.net)", "public domain",
     "ui_resources/imgui/images/flags/LICENSE.txt", ()),
)

README_HEAD = """The Sharp MZ emulators in this package (mz800emu, mz700emu-pal, mz700emu-ntsc,
mz1500emu) are free software, licensed under the GNU General Public License
version 3. The full text is in the file LICENSE.

The package also contains third-party software and data. Each part keeps its
own license; the texts are in the places listed below.
"""


class Missing(Exception):
    """Chybí licence nebo soubor, bez kterého balík nesmí vzniknout."""


def add_embedded(root, repo=ROOT):
    """Zkopíruje do balíku licence vloženého kódu a přibalených dat.

    @param root Kořen balíku (u aplikace pro macOS složka Resources).
    @param repo Kořen repozitáře se soubory licencí.
    @return Seznam (popis, složka v balíku) přidaných částí.
    @exception Missing Když soubor s licencí v repozitáři chybí.
    """
    parts = [(title, source, folder) for title, source, folder in EMBEDDED]
    parts += [(title, source, folder) for title, packed, source, folder in DATA if (root / packed).is_file()]
    missing = [source for _, source, _ in parts if not (repo / source).is_file()]
    if missing:
        raise Missing("license files missing in the repository: " + ", ".join(missing))
    rows = []
    for title, source, folder in parts:
        target = root / "licenses" / folder
        target.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(repo / source, target / Path(source).name)
        rows.append((title, f"licenses/{folder}/"))
    return rows


def check_resources(root):
    """Ověří licence písem a obrázků v balíku.

    @param root Kořen balíku se složkou ui_resources.
    @exception Missing Když soubor s licencí z RESOURCES v balíku chybí, nebo když je ve složce písem
                       písmo, které žádný řádek RESOURCES neuvádí.
    """
    problems = [f"{title}: {notice} is missing" for title, _, notice, _ in RESOURCES
                if not (root / notice).is_file()]
    known = {name for _, _, _, names in RESOURCES for name in names}
    for folder in FONT_DIRS:
        for font in sorted((root / folder).glob("*")):
            if font.suffix.lower() in (".ttf", ".otf") and font.name not in known:
                problems.append(f"{folder}/{font.name} has no entry in RESOURCES of tools/package_licenses.py")
    if problems:
        raise Missing("; ".join(problems))


def write_readme(root, embedded):
    """Zapíše soupis licenses/README.txt.

    Přibalené knihovny pozná podle složek, které v licenses/ jsou navíc proti vloženému kódu (ve Windows je
    založil tools/collect-licenses.sh, v macOS tools/macos_app.py).

    @param root     Kořen balíku.
    @param embedded Výsledek add_embedded().
    """
    own = {where.split("/")[1] for _, where in embedded}
    licenses = root / "licenses"
    libraries = sorted(p.name for p in licenses.iterdir() if p.is_dir() and p.name not in own)
    lines = [README_HEAD, "Code built into the programs and bundled data:", ""]
    lines += [f"  {title}\n      {where}" for title, where in embedded]
    if libraries:
        lines += ["", "Bundled libraries (one folder for each package they come from):", ""]
        lines += [f"  licenses/{name}/" for name in libraries]
    lines += ["", "Fonts and images in ui_resources/:", ""]
    lines += [f"  {title} ({kind})\n      {notice}" for title, kind, notice, _ in RESOURCES]
    (licenses / "README.txt").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def package(root, repo=ROOT):
    """Doplní licence do balíku a vrátí počet přidaných částí vloženého kódu a dat.

    @param root Kořen balíku.
    @param repo Kořen repozitáře se soubory licencí.
    @exception Missing Viz add_embedded() a check_resources().
    """
    root = Path(root)
    check_resources(root)
    embedded = add_embedded(root, repo)
    write_readme(root, embedded)
    return len(embedded)


def main(argv):
    """Zpracuje příkazovou řádku; vrátí návratový kód."""
    if len(argv) != 2:
        print("Usage: package_licenses.py <package dir>", file=sys.stderr)
        return 2
    root = Path(argv[1])
    if not root.is_dir():
        print(f"Error: package directory {root} not found", file=sys.stderr)
        return 2
    try:
        count = package(root)
    except Missing as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    print(f"Licenses: {count} parts of built-in code and data, list in licenses/README.txt")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
