#!/usr/bin/env python3
"""Moduly firmwaru karty Unicard se nesmí prolínat (devdoc/unicard/firmware-moduly.md).

Kontroluje zdrojáky v src/ (bez sestavení):

  1. soubor modulu fw/<a>/ neodkazuje na jiný modul (adresář fw/<b>/,
     symboly s předponou <b>_ nebo popisovač g_unicard_fw_<b>),
  2. mimo adresář fw/ a registr (unicard_fw_registry.c) se moduly
     neuvádějí jménem adresáře ani identifikátorem z popisovače,
  3. registr má pro každý modul podmínku UNICARD_FW_DISABLE_<ID>
     (volba CMake MZ_UNICARD_FW_<ID>, cmake/UnicardFw.cmake),
  4. každý modul má popisovač g_unicard_fw_<modul> s identifikátorem .id.

Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
SRC = REPO / "src"
UNICARD = SRC / "emulator" / "hw-generic" / "unicard"
FW = UNICARD / "fw"
REGISTRY = UNICARD / "unicard_fw_registry.c"
EXTS = {".c", ".h", ".cpp", ".hpp", ".inc"}


def source_files(root):
    """Všechny zdrojáky pod adresářem."""
    return [p for p in root.rglob("*") if p.is_file() and p.suffix in EXTS]


def main():
    failures = []
    modules = sorted(d.name for d in FW.iterdir() if d.is_dir())
    if len(modules) < 1:
        print("FAIL: no firmware module in src/emulator/hw-generic/unicard/fw/")
        return 1

    ids = {}
    for mod in modules:
        desc = FW / mod / f"{mod}.c"
        text = desc.read_text(encoding="utf-8") if desc.is_file() else ""
        m = re.search(r"const st_UNICARD_FW_DESC g_unicard_fw_" + re.escape(mod) + r"\s*=\s*\{.*?\.id\s*=\s*\"([^\"]+)\"",
                      text, re.S)
        if not m:
            failures.append(f"module {mod}: no descriptor g_unicard_fw_{mod} with .id in {desc.relative_to(REPO)}")
            continue
        ids[mod] = m.group(1)
    print(f"  modules: {', '.join(f'{m} ({ids.get(m, "?")})' for m in modules)}")

    # 1. Moduly se navzájem neuvádějí.
    for mod in modules:
        others = [o for o in modules if o != mod]
        for f in source_files(FW / mod):
            text = f.read_text(encoding="utf-8", errors="replace")
            for o in others:
                for pat in (f"fw/{o}/", f"{o}_", f"g_unicard_fw_{o}", f"{o.upper()}_"):
                    if pat in text:
                        failures.append(f"{f.relative_to(REPO)}: refers to module {o} ({pat!r})")

    # 2. Mimo fw/ a registr se moduly neuvádějí.
    for f in source_files(SRC):
        if FW in f.parents or f == REGISTRY:
            continue
        text = f.read_text(encoding="utf-8", errors="replace")
        for mod in modules:
            pats = [f"fw/{mod}/", f"g_unicard_fw_{mod}", f"{mod}_"]
            if mod in ids:
                pats.append(f"\"{ids[mod]}\"")
            for pat in pats:
                if pat in text:
                    failures.append(f"{f.relative_to(REPO)}: names firmware module {mod} ({pat!r}) outside fw/ and the registry")

    # 3. a 4. Registr: každý modul s podmínkou vypnutí.
    reg = REGISTRY.read_text(encoding="utf-8")
    for mod in modules:
        guard = f"UNICARD_FW_DISABLE_{mod.upper()}"
        if reg.count(guard) < 2 or f"&g_unicard_fw_{mod}" not in reg:
            failures.append(f"{REGISTRY.relative_to(REPO)}: module {mod} needs its table row and include under #ifndef {guard}")

    for msg in failures:
        print(f"  FAIL: {msg}")
    if failures:
        print(f"FAIL: {len(failures)} problem(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
