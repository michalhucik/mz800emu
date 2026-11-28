#!/usr/bin/env python3
"""E2E regresní test: run(frames) a deadline zastaví přesně i při čekání u VRAM.

Chyba (mz800new od 82c6b404 do c6097ebd): procesor, který neustále čeká
u VRAM, zpracuje všechny události GDG včetně konce snímku uvnitř instrukce
(mzarch_main_insideop()). Per-event blok hlavní smyčky, kde je drain fronty
dbgapi a kontrola cíle run(frames) a deadline, se pak nespustí, dokud
nějaká událost nepřipadne mimo přístup do VRAM. Na MZ-1500 (od 82c6b404
čeká každý zápis do roviny PCG do konce okna řádku) to při startu bez
média (kód na 0C000h maže tři roviny PCG instrukcí LDIR, snímky 27 až 59)
dávalo
``run frames=50 delivered 58 frames`` (test mcp_cmthack_headless) a tady
run(frames=1) 10 až 11 snímků. Smyčky na MZ-700 a MZ-800 na c6097ebd
selhání nevyvolají, ač i tam LDIR u VRAM čeká (krok 0); jsou tu jako
kontrola, že vynucený per-event blok přesnost nezhorší.

Test sám ověřuje, že procesor u VRAM opravdu čeká (krok 0): bez toho by
kontrola přesnosti nic nedokazovala. Na MZ-800 je po startu a media_load_mzf
DMD 08h (režim MZ-700), grafická VRAM není namapovaná a 8000h vede do RAM,
LDIR tedy nečeká (zjistil externí posudek b593ac80, cdx-posudek v mutantu
cmthack-frames); proto se tam před spuštěním programu zapíše DMD = 00h
(io_write na port 0CEh).

Program v RAM (2000h): DI, OUT (0E4h),A (připojí VRAM), OUT na port
roviny, pak dokola LDIR od cílové adresy. MZ-1500: OUT (0E5h) s A = 1,
8 KB roviny PCG 1 na 0D000h (jako mazání PCG po startu); MZ-700: 4 KB VRAM
0D000h až 0DFFFh (OUT (0E4h) podruhé, bez účinku; 0E000h výš jsou porty);
MZ-800: 8 KB VRAM 8000h v režimu 800 (DMD 00h z io_write, OUT (0E4h)
podruhé). Pro každou nalezenou binárku (mz700emu-pal, mz700emu-ntsc,
mz800emu, mz1500emu):

  0  procesor u VRAM čeká: na MZ-800 hlásí get_periph_gdg regDMD 00h;
     ve 24 úsecích rozložených přes asi jeden snímek trvá LDIR (2010h,
     jedno opakování bez čekání 21 T) déle, než odpovídá počtu přenesených
     bajtů (úbytek BC) x 21 T. Úsek je 6000 taktů GDG (několik řádků, vždy
     obsahuje okno čekání); započte se jen úsek, na jehož začátku i konci
     je PC na LDIR. Musí vyjít aspoň jeden úsek a ve všech čekání > 0.
  1  20x run(frames=1) a 3x run(frames=7): actual_frames, stopped_by
     "frames" a přírůstek čítače snímků (get_periph_gdg total_screens)
     přesně podle požadavku; PC zůstává ve smyčce programu
  2  run s deadline {frames: 5}, wait_stop: důvod "deadline" a přírůstek
     čítače snímků přesně 5

Proces běží izolovaně (dočasný --cfg-dir a --work-dir, prázdné INI,
--no-save-ini); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (žádná binárka).
"""

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cmthack_headless import PipeEmu, TestFailure, check, _find_exe  # noqa: E402

#: (jméno binárky, cílová adresa, délka v bajtech, port a hodnota OUT před smyčkou)
_PLATFORMS = [
    ("mz700emu-pal", 0xD000, 0x1000, 0xE4, 0x00),
    ("mz700emu-ntsc", 0xD000, 0x1000, 0xE4, 0x00),
    ("mz800emu", 0x8000, 0x2000, 0xE4, 0x00),
    ("mz1500emu", 0xD000, 0x2000, 0xE5, 0x01),
]

#: Hodnota DMD zapsaná přes io_write na port 0CEh po media_load_mzf
#: (jen MZ-800: po startu je DMD 08h, režim MZ-700 bez grafické VRAM).
_DMD_BEFORE_RUN = {"mz800emu": 0x00}

#: Adresa programu (mimo CG-ROM 1000h až 1FFFh, kterou OUT (0E4h) v režimu
#: 800 připojí).
_EXEC = 0x2000

#: Adresa instrukce LDIR v programu a délka jednoho jejího opakování bez čekání (T).
_LDIR_PC = _EXEC + 0x10
_LDIR_REPEAT_T = 21

#: Počet vzorků čekání a jejich rozestup v taktech GDG (24 x 9973 je asi
#: jeden snímek PAL i NTSC, rozestup nesoudělný s délkou řádku).
_WAIT_SAMPLES = 24
_WAIT_STEP_TICKS = 9973

#: Délka úseku měření čekání v taktech GDG (5 až 6 řádků).
_WAIT_WINDOW_TICKS = 6000

#: Limit na jeden run (s); emulace běží v reálném čase.
_RUN_LIMIT_S = 20.0


def _program(dst, length, port, value):
    """Program: 2000h DI; OUT (0E4h),A; LD A,value; OUT (port),A;
    2007h LD HL,dst; LD DE,dst+1; LD BC,length-1; LDIR; JR 2007h."""
    d1 = dst + 1
    n = length - 1
    return bytes([0xF3, 0xD3, 0xE4,
                  0x3E, value, 0xD3, port,
                  0x21, dst & 0xFF, dst >> 8,
                  0x11, d1 & 0xFF, d1 >> 8,
                  0x01, n & 0xFF, n >> 8,
                  0xED, 0xB0,
                  0x18, 0xF3])


#: PC uvnitř smyčky programu (2007h až 2013h).
_LOOP_RANGE = range(_EXEC + 7, _EXEC + 20)


def _make_mzf(path, body):
    """MZF: atribut 01h, fstrt = fexec = _EXEC, tělo ``body``."""
    hdr = bytearray(128)
    hdr[0] = 0x01
    name = b"RUN VRAM WAIT\r"
    hdr[1:1 + len(name)] = name
    hdr[0x12:0x14] = len(body).to_bytes(2, "little")
    hdr[0x14:0x16] = _EXEC.to_bytes(2, "little")
    hdr[0x16:0x18] = _EXEC.to_bytes(2, "little")
    path.write_bytes(bytes(hdr) + body)


def _screens(emu):
    """Čítač snímků GDG (g_gdg.total_elapsed.screens)."""
    return emu.call("get_periph_gdg")["total_screens"]


def _run_exact(emu, frames):
    """run(frames) musí doběhnout přesně ``frames`` snímků."""
    s0 = _screens(emu)
    d = emu.call("run", {"frames": frames}, timeout=_RUN_LIMIT_S)
    s1 = _screens(emu)
    return (d.get("stopped_by") == "frames" and d.get("actual_frames") == frames
            and s1 - s0 == frames), (d.get("actual_frames"), d.get("stopped_by"), s1 - s0)


def _now(emu):
    """(takty GDG od startu, PC) ze state_observe."""
    st = emu.call("state_observe", {"windows": []})
    return st["time"]["ticks"], st["regs"]["PC"]


def _measure_wait(emu):
    """Čekací takty instrukce LDIR v úsecích: seznam (úsek v T - přeneseno x 21).

    Emulace musí stát. Pro každý vzorek dojede run_until_tstate na začátek
    úseku a pak o _WAIT_WINDOW_TICKS dál; započte se jen úsek, na jehož
    začátku i konci je PC na LDIR a BC mezitím ubylo (běžela jen opakování
    LDIR). Emulaci posune asi o jeden snímek.
    """
    div = emu.call("get_platform_info")["clocks"]["cpu_divider"]
    t0, _ = _now(emu)
    waits = []
    for k in range(_WAIT_SAMPLES):
        emu.call("run_until_tstate", {"target_ticks": t0 + 1000 + k * _WAIT_STEP_TICKS},
                 timeout=_RUN_LIMIT_S)
        before, pc = _now(emu)
        bc0 = emu.call("get_registers")["BC"]
        emu.call("run_until_tstate", {"target_ticks": before + _WAIT_WINDOW_TICKS},
                 timeout=_RUN_LIMIT_S)
        after, pc_after = _now(emu)
        moved = bc0 - emu.call("get_registers")["BC"]
        if pc == pc_after == _LDIR_PC and moved > 0:
            waits.append((after - before) // div - moved * _LDIR_REPEAT_T)
    return waits


def _soft(failed, cond, what):
    """check(), ale selhání jen zapíše do ``failed`` (další kroky proběhnou)."""
    try:
        check(cond, what)
    except TestFailure as exc:
        failed.append(str(exc))


def run_platform(exe, name, dst, length, port, value, tmp):
    """Kroky 0 až 2 pro jednu binárku; vrací seznam selhání."""
    failed = []
    mzf = tmp / "vramwait.mzf"
    _make_mzf(mzf, _program(dst, length, port, value))
    emu = PipeEmu(exe, tmp)
    try:
        # Start stroje (na MZ-1500 včetně mazání PCG) mimo měřený úsek.
        emu.call("run", {"frames": 150}, timeout=_RUN_LIMIT_S)
        emu.call("media_load_mzf", {"path": str(mzf)})
        dmd = _DMD_BEFORE_RUN.get(name)
        if dmd is not None:
            emu.call("io_write", {"port": 0xCE, "value": dmd})
            got = emu.call("get_periph_gdg").get("regDMD")
            _soft(failed, got == dmd, f"DMD = {dmd:02X}h before the run (regDMD {got})")
        emu.call("set_register", {"reg": "PC", "value": _EXEC})

        waits = _measure_wait(emu)
        _soft(failed, bool(waits) and all(w > 0 for w in waits),
              f"LDIR waits for VRAM ({sum(w > 0 for w in waits)} of {len(waits)} "
              f"windows with wait states, extra T: {waits})")

        bad = []
        for i, n in enumerate([1] * 20 + [7] * 3):
            ok, got = _run_exact(emu, n)
            if not ok:
                bad.append(f"#{i} run {n}: actual={got[0]} stopped_by={got[1]} screens+{got[2]}")
        _soft(failed, not bad, "run(frames) stops exactly while the CPU waits for VRAM"
              + ("" if not bad else " (" + "; ".join(bad[:5])
                 + (" ..." if len(bad) > 5 else "") + ")"))
        pc = emu.call("get_registers")["PC"]
        _soft(failed, pc in _LOOP_RANGE, f"CPU runs the VRAM loop (PC = {pc:04X}h)")

        s0 = _screens(emu)
        r = emu.call("run", {"deadline": {"frames": 5}})
        w = emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 10000},
                     timeout=_RUN_LIMIT_S)
        s1 = _screens(emu)
        reason = (w.get("record") or {}).get("reason")
        _soft(failed, w.get("done") and reason == "deadline" and s1 - s0 == 5,
              f"deadline frames=5 stops exactly (reason {reason}, screens +{s1 - s0})")
    finally:
        emu.close()
    return failed


def main():
    emu_test_proc.install(deadline_s=285)
    present = [(n, a, ln, p, v, _find_exe(n)) for n, a, ln, p, v in _PLATFORMS]
    present = [x for x in present if x[5] is not None]
    if not present:
        print("SKIP: no emulator binaries found")
        return 77
    failures = []
    with tempfile.TemporaryDirectory(prefix="mz_run_vramwait_") as td:
        for name, dst, length, port, value, exe in present:
            print(f"== {name} (LDIR {length} bytes to {dst:04X}h, "
                  f"OUT ({port:02X}h) = {value:02X}h) ==")
            tmp = Path(td) / name
            tmp.mkdir()
            try:
                failures += [f"{name}: {f}" for f in run_platform(exe, name, dst, length, port, value, tmp)]
            except TestFailure as exc:
                # Bez odpovědi emulátoru (FAIL kontroly vypisuje check()).
                print(f"  FAIL: {exc}")
                failures.append(f"{name}: {exc}")
    if failures:
        print("FAILED:")
        for f in failures:
            print(f"  {f}")
        return 1
    print("ALL PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
