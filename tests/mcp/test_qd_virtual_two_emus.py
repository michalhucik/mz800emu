#!/usr/bin/env python3
"""E2E test: dva emulátory ukládají na virtuální Quick Disk do stejného adresáře (MCP pipe).

Rozpracovaný soubor měl dřív pevné jméno qd_temp.tmp: ve Windows druhý
emulátor skončil s QD:Hard err a po dokončení prvního uložení zůstal na disku
i jeho soubor se smíchanými daty. Nově má každé uložení vlastní dočasný
soubor a přerušené uložení po sobě nic nenechá:

  1  první emulátor zastaví uprostřed QS (dočasný soubor existuje), druhý
     uloží jiný soubor celý, první pak dokončí svůj; oba soubory mají svůj
     obsah, druhý monitor skončil s OK! a v adresáři nic nezbylo
  2  uložení přerušené vysunutím disku: v adresáři nezůstane dočasný soubor
     ani neúplný MZF
  3  (jen Windows) jméno se znakem, který systém nedovolí: v adresáři po
     opakovaných pokusech ROM nic nezůstane a monitor ohlásí chybu

Soubory vyrábí test sám. Procesy izolované (dočasný --cfg-dir a --work-dir,
--no-save-ini); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí mz800emu).
"""

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import TestFailure, check, _find_exe  # noqa: E402
from test_qd_virtual_rom import Pipe, show  # noqa: E402

#: Adresa a délka ukládaných dat.
_ADDR = 0x3000
_SIZE = 0x1000
#: Nejvyšší počet snímků čekání na začátek nebo konec uložení.
_MAX_FRAMES = 3000


def names(vdir):
    """Jména souborů v adresáři disku (seřazená)."""
    return sorted(p.name for p in vdir.iterdir())


def start(exe, d, vdir):
    """Spustí emulátor s virtuálním diskem a vstoupí do monitoru MZ-800."""
    d.mkdir()
    emu = Pipe(exe, d, ["--qd", str(vdir)])
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    emu.call("reset")
    emu.run(300)
    emu.call("input_send_key", {"key": "M"})
    emu.run(50)
    return emu


def qs_begin(emu, name, data):
    """Zapíše data do paměti a zadá QS; uložení začne až dalším během."""
    emu.call("mem_write", {"addr": _ADDR, "data_hex": data.hex()})
    emu.type("QS\r", 60)
    emu.type(f"{name}\r", 30)
    emu.type(f"{_ADDR:04X}\r", 30)
    emu.type(f"{_ADDR + len(data) - 1:04X}\r", 30)
    emu.type(f"{_ADDR:04X}\r", 1)


def run_until(emu, cond, what):
    """Pouští emulátor po jednom snímku, dokud neplatí podmínka (jinak TestFailure)."""
    for _ in range(_MAX_FRAMES):
        if cond():
            return
        emu.run(1)
    raise TestFailure(f"timeout: {what}")


def qs_result(emu, label, ok):
    """Monitor po uložení ukazuje OK! (ok = True), nebo chybu Quick Disku "... err" (ok = False)."""
    lines = emu.screen()
    show(label, lines)
    text = "\n".join(lines)
    check(("OK!" in text, " err" in text) == (ok, not ok),
          f"{label}: the monitor reports {'OK' if ok else 'an error'}")


def main():
    emu_test_proc.install(deadline_s=280)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: mz800emu not found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="mz_qd_two_"))
    ok = False
    emus = []
    try:
        vdir = tmp / "vqd"
        vdir.mkdir()
        data_a = bytes((i * 7 + (i >> 8)) & 0xFF for i in range(_SIZE))
        data_b = bytes((i * 13 + 5 + (i >> 8)) & 0xFF for i in range(_SIZE))
        a = start(exe, tmp / "a", vdir)
        emus.append(a)
        b = start(exe, tmp / "b", vdir)
        emus.append(b)

        # 1: A uprostřed uložení, B uloží celý soubor, A dokončí
        qs_begin(a, "AAA", data_a)
        run_until(a, lambda: any(n.endswith(".tmp") for n in names(vdir)), "A starts to save")
        a.run(2)
        print(f"  A is in the middle of the save: {names(vdir)}")
        check("AAA.mzf" not in names(vdir), "A has not finished yet")
        qs_begin(b, "BBB", data_b)
        run_until(b, lambda: "BBB.mzf" in names(vdir), "B finishes the save")
        b.run(600)
        run_until(a, lambda: "AAA.mzf" in names(vdir), "A finishes the save")
        a.run(600)
        # A: výsledek monitoru se nekontroluje. Když během ukládání přibude
        # v adresáři jiný soubor (BBB.mzf), ROM ohlásí QD:Hard err, i když je
        # AAA.mzf v pořádku (docs/cz/devices/qdisk.md).
        show("A", a.screen())
        qs_result(b, "B", True)
        for name, data in (("AAA", data_a), ("BBB", data_b)):
            mzf = (vdir / f"{name}.mzf").read_bytes()
            check(mzf[1:1 + len(name)] == name.encode() and mzf[128:] == data,
                  f"{name}.mzf holds its own name and data ({len(mzf)} B)")
        check(names(vdir) == ["AAA.mzf", "BBB.mzf"], f"nothing else is left ({names(vdir)})")

        # 2: přerušené uložení
        qs_begin(a, "CCC", data_a)
        run_until(a, lambda: any(n.endswith(".tmp") for n in names(vdir)), "A starts to save CCC")
        a.run(2)
        check("CCC.mzf" not in names(vdir), "the save of CCC is in progress")
        a.call("media_eject", {"slot": "qd"})
        check(names(vdir) == ["AAA.mzf", "BBB.mzf"],
              f"an interrupted save leaves nothing ({names(vdir)})")

        # 3: jméno, které Windows nedovolí (v Linuxu je platné)
        if sys.platform == "win32":
            a = start(exe, tmp / "c", vdir)
            emus.append(a)
            qs_begin(a, "D?D", data_b[:256])
            a.run(1500)
            qs_result(a, "A: QS D?D", False)
            check(names(vdir) == ["AAA.mzf", "BBB.mzf"],
                  f"a name the system does not allow leaves nothing ({names(vdir)})")
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    finally:
        for emu in emus:
            emu.close()
    emu_test_proc.tmpdir_finish(tmp, ok)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
