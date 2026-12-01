#!/usr/bin/env python3
"""E2E test breakpointů okna PCG Editor na skutečných zápisech procesoru (MZ-1500, MCP pipe).

Okno PCG Editor vytváří z kontextové nabídky dva druhy breakpointu zápisu (MEM_W) bez
změny jádra debuggeru:

  znak c   rozsah 0D000h + 8c až + 7, zóna PCG: zápis do kteréhokoli z 24 bajtů znaku
           (tři roviny sdílejí adresy sběrnice), jen když je v okně namapovaná rovina
  buňka i  adresa 0D400h + i s maskou 0F7FFh, zóna VRAM_FB: zápis do 0D400h + i
           i 0DC00h + i, jen když je na 0D000h VRAM

Literály parametrů jsou opsané z jednotkového testu modulu
(tests/devices/pcg1500/test_pcg1500_screen.c, test_bp_char a test_bp_cell); při změně
je třeba změnit oba testy. Test vytvoří oba breakpointy přes MCP bp_create_with_init
stejnými parametry jako okno (znak 04Ch, buňka 88) a ověří:

  1  rovina 2 v okně (OUT (0E5h) = 2), zápis na 0D263h: breakpoint znaku zasáhne
  2  VRAM v okně (OUT 0E6h, 0E3h), zápis na 0D263h: breakpoint znaku nezasáhne
  3  VRAM v okně, zápis na 0DC58h: breakpoint buňky zasáhne
  4  rovina v okně, zápis na 0D458h: breakpoint buňky nezasáhne
  5  VRAM v okně, zápis na hlavní adresu 0D458h (kód PCG buňky 88): breakpoint buňky zasáhne
  6  VRAM v okně, zápis do textu buňky 88 (0D058h): breakpoint buňky nezasáhne
  7  VRAM v okně, zápis do atributu buňky 88 (0D858h): breakpoint buňky nezasáhne
  8  zápis debuggeru (region_write) do roviny 2 na offset znaku 04Ch breakpoint nespustí

Každý případ je strojový kód v RAM (2000h). Proces běží izolovaně (dočasný --cfg-dir
a --work-dir, --no-save-ini); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz1500emu).
"""

import base64
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402

#: Adresa programu v RAM (vždy RAM, mimo okno 0D000h).
_CODE = 0x2000

#: Breakpoint znaku 04Ch (opis z test_pcg1500_screen.c, test_bp_char).
_BP_CHAR = {"type": "MEM_W", "addr": 0xD260, "addr_end": 0xD267, "addr_match_mode": "RANGE", "zone": "PCG"}
#: Breakpoint buňky 88 (opis z test_pcg1500_screen.c, test_bp_cell).
_BP_CELL = {"type": "MEM_W", "addr": 0xD458, "addr_mask": 0xF7FF, "addr_match_mode": "MASK", "zone": "VRAM_FB"}


def _create(emu, values):
    """Vytvoří breakpoint přes bp_create_with_init a vrátí jeho ID."""
    data = {"fields": list(values.keys())}
    data.update(values)
    res = emu.call("bp_create_with_init", data)
    check(res.get("created") is True and res.get("id", -1) >= 0, f"breakpoint created: {res}")
    return res["id"]


def _hits(emu, bp_id):
    """Počet zásahů breakpointu podle bp_list."""
    for bp in emu.call("bp_list").get("breakpoints") or []:
        if bp.get("id") == bp_id:
            return bp.get("hits")
    raise TestFailure(f"breakpoint {bp_id} not in bp_list")


def _program(map_ops, addr):
    """Strojový kód: DI; LD SP,3F00h; OUT podle map_ops; LD A,77h; LD (addr),A; OUT (0E6h),A; JR $.

    Vrací (bajty, adresa JR $).
    """
    c = bytearray([0xF3, 0x31, 0x00, 0x3F])
    for port, value in map_ops:
        c += bytes([0x3E, value & 0xFF, 0xD3, port])  # LD A,value; OUT (port),A
    c += bytes([0x3E, 0x77, 0x32, addr & 0xFF, addr >> 8])  # LD A,77h; LD (addr),A
    c += bytes([0xD3, 0xE6])  # OUT (0E6h),A: zrušit překryv
    end = _CODE + len(c)
    c += bytes([0x18, 0xFE])  # JR $
    return bytes(c), end


def _run(emu, map_ops, addr, what):
    """Spustí program a počká, až doběhne na konec nebo ho zastaví breakpoint."""
    code, end = _program(map_ops, addr)
    emu.call("mem_write", {"addr": _CODE, "data_hex": code.hex()})
    emu.call("set_register", {"reg": "PC", "value": _CODE})
    r = emu.call("run_until_addr", {"addr": end, "deadline": {"frames": 25}})
    emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 20000})
    pc = emu.call("get_registers")["PC"]
    print(f"  {what}: PC {pc:04X} (end {end:04X})")
    return pc == end


def run(exe):
    """Všechny případy. Vrací True = PASS."""
    print(f"\n=== {exe.name} ===")
    tmp = Path(tempfile.mkdtemp(prefix="mz1500_pcg_bp_"))
    emu = None
    ok = False
    fails = []

    def chk(cond, what):
        print(f"  {'PASS' if cond else 'FAIL'}: {what}")
        if not cond:
            fails.append(what)

    try:
        emu = PipeEmu(exe, tmp)
        emu.call("pause")
        emu.call("set_cpu_flags", {"iff1": False, "iff2": False})
        emu.call("set_speed", {"mode": "max"})
        bp_char = _create(emu, _BP_CHAR)
        bp_cell = _create(emu, _BP_CELL)

        plane2 = [(0xE6, 0), (0xE1, 0), (0xE5, 2)]   # rovina 2 v okně 0D000h až 0EFFFh
        vram = [(0xE6, 0), (0xE3, 0)]                 # VRAM na 0D000h

        print("case 1: plane 2 mapped, CPU writes 0D263h")
        _run(emu, plane2, 0xD263, "case 1")
        chk(_hits(emu, bp_char) == 1, "character breakpoint hit once")
        chk(_hits(emu, bp_cell) == 0, "cell breakpoint not hit")

        print("case 2: VRAM mapped, CPU writes 0D263h")
        chk(_run(emu, vram, 0xD263, "case 2"), "case 2 program ran to its end")
        chk(_hits(emu, bp_char) == 1, "character breakpoint not hit with VRAM in the window")

        print("case 3: VRAM mapped, CPU writes 0DC58h")
        _run(emu, vram, 0xDC58, "case 3")
        chk(_hits(emu, bp_cell) == 1, "cell breakpoint hit at 0DC58h (PCGHI of cell 88)")
        chk(_hits(emu, bp_char) == 1, "character breakpoint unchanged")

        print("case 4: plane 2 mapped, CPU writes 0D458h")
        chk(_run(emu, plane2, 0xD458, "case 4"), "case 4 program ran to its end")
        chk(_hits(emu, bp_cell) == 1, "cell breakpoint not hit with a PCG plane in the window")

        print("case 5: VRAM mapped, CPU writes 0D458h")
        _run(emu, vram, 0xD458, "case 5")
        chk(_hits(emu, bp_cell) == 2, "cell breakpoint hit at 0D458h (PCG code of cell 88)")

        print("case 6: VRAM mapped, CPU writes 0D058h")
        chk(_run(emu, vram, 0xD058, "case 6"), "case 6 program ran to its end")
        chk(_hits(emu, bp_cell) == 2, "cell breakpoint not hit by the text byte of cell 88")

        print("case 7: VRAM mapped, CPU writes 0D858h")
        chk(_run(emu, vram, 0xD858, "case 7"), "case 7 program ran to its end")
        chk(_hits(emu, bp_cell) == 2, "cell breakpoint not hit by the attribute byte of cell 88")
        chk(_hits(emu, bp_char) == 1, "character breakpoint unchanged by VRAM writes")

        print("case 8: debugger region_write into plane 2 at character 04Ch")
        reg = {(r["kind"], r.get("sub_id", 0)): r["id"] for r in emu.call("regions_list").get("regions") or []}
        check(("pcg_1500", 1) in reg, "PCG plane 2 region exists")
        emu.call("region_write", {"region_id": reg[("pcg_1500", 1)], "offset": 0x4C * 8 + 3,
                                  "data_b64": base64.b64encode(b"\x5a").decode()})
        chk(_hits(emu, bp_char) == 1, "region_write does not hit the character breakpoint")
        ok = not fails
        return ok
    except TestFailure as e:
        print(f"  FAIL: {e}")
        return False
    finally:
        if emu is not None:
            emu.close()
        emu_test_proc.tmpdir_finish(tmp, ok)


def main():
    emu_test_proc.install(deadline_s=110)
    exe = _find_exe("mz1500emu")
    if exe is None:
        print("SKIP: no mz1500emu binary found")
        return 77
    ok = run(exe)
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
