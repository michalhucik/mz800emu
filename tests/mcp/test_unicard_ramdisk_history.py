#!/usr/bin/env python3
"""RAM disk karty Unicard a historie (krok zpět): výměna obrazu ukončí osu (E23c C2).

Výměna obrazu (MOUNT 4 na jiný obraz) zapíše celý dosavadní obraz na SD
(ramdisk_std_save_external()). Krok zpět přes tento zápis by stroj vrátil
do stavu, ve kterém overlay ještě drží starší obsah, a ten by se pak zapsal
přes novější obsah SD. Proto zápis ukončí osu historie (řez `unicard_sd`).

Posloupnost: zápis programu MZ do obrazu A (bajt v1), doběh odloženého
zápisu (A na SD = v1), druhý zápis v2 jen v paměti, MOUNT 4 obrazu B
(A na SD = v2 celým zápisem), několik snímků. Kontroly: výměna osu
ukončí (počet řezů vzroste), krok zpět skončí na začátku osy
(`history_begin`) a ne před výměnou, aktivní je dál obraz B, obraz A
na SD má v2. Po doběhu a ukončení procesu mají všechny soubory přesně
poslední obsah svého média.

Poznámka k ověření: na `dcfc229ae` test projde také. Příkaz MOUNT 4
posílá test přes MCP v pauze (zásah do stavu, řez `state_changed`, platí
první důvod) a firmware před výměnou zapíše `ramdisc.cfg` přes souborový
systém karty (řez `unicard_sd`); osa tedy končí i bez řezu v
ramdisk_std_save_external() (E23c C2), který chrání volající bez jiného
řezu. Důvod začátku osy proto test nekontroluje, jen pozorovatelný
kontrakt: krok zpět se před výměnu nedostane a obsah SD se nepřepíše.

Případy: hist37 (uc3-0.37, mz800emu) a hist26 (uc3-0.26, mz1500emu).
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP.
"""

import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import TestFailure, check  # noqa: E402
from test_step_back import step_back  # noqa: E402
from test_unicard_ramdisk_matrix import MEDIA, Matrix, digest_of, file_digest  # noqa: E402
from test_unicard_ramdisk_media import _find_exe  # noqa: E402

#: Případ -> (firmware, binárka).
CASES = {
    "hist37": ("uc3-0.37", "mz800emu"),
    "hist26": ("uc3-0.26", "mz1500emu"),
}


def hist(emu):
    """Objekt history z history_info."""
    return emu.call("history_info")["history"]


def file_is(m, name, value, what):
    """Soubor média `name` má přesně obsah s bajtem 0 = `value`."""
    got = file_digest(m.base / MEDIA[name][0])
    want = digest_of(name, value)
    check(got == want, f"{what}: {name} file {got[0]} B {got[1][:12]}, expected byte 0 {value:02X}h")


def run(m):
    """Scénář výměny obrazu s historií; vrátí počet kontrol."""
    emu = m.emu
    m.op_write()
    v1 = m.val["A"]
    emu.call("run", {"frames": 120}, timeout=60)
    file_is(m, "A", v1, "deferred write")
    m.op_write()
    v2 = m.val["A"]
    file_is(m, "A", v1, "second write still in memory")
    cuts = hist(emu).get("cuts", 0)
    m.op_mount_other()
    check(m.overlay == "B", "MOUNT 4 of image B")
    file_is(m, "A", v2, "swap wrote the whole image A")
    emu.call("run", {"frames": 10}, timeout=60)
    h = hist(emu)
    check(h.get("active"), f"history runs after the swap (reason {h.get('reason')})")
    check(h.get("cuts", 0) > cuts,
          f"the swap cuts the history (begin_reason {h.get('begin_reason')}, cuts {cuts} -> {h.get('cuts')})")
    r = step_back(emu, 1000000)
    check(r.get("stop_reason") == "history_begin",
          f"step back stops at the history begin after the swap ({r.get('stop_reason')})")
    m.verify()
    file_is(m, "A", v2, "after the step back")
    emu.call("run", {"frames": 120}, timeout=60)
    file_is(m, "A", v2, "after running on")
    m.stop()
    return 8


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    case = sys.argv[1] if len(sys.argv) > 1 else ""
    if case not in CASES:
        print("usage: test_unicard_ramdisk_history.py " + "|".join(CASES), file=sys.stderr)
        return 2
    fw, name = CASES[case]
    exe = _find_exe(name)
    if exe is None:
        print("SKIP: emulator binary not found")
        return 77
    os.environ["MZ800EMU_UNICARD_NET"] = "offline"
    m = None
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-rdhist-") as td:
            m = Matrix(exe.resolve(), Path(td), fw, True)
            try:
                m.emu.close()
                m.emu = None
                with open(m.ini, "a", encoding="utf-8") as f:
                    f.write("[REPLAY]\nhistory = ALWAYS\n")
                m.start()
                m.step = case
                checks = run(m)
            finally:
                if m.emu is not None:
                    m.emu.close()
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print(f"PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
