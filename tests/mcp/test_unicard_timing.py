#!/usr/bin/env python3
"""Čekací stavy karty Unicard a RTC firmwaru uc3 0.26 (MCP pipe).

Podle měření vývojáře firmwaru na kartě mk3b v MZ-800 PAL (mail 2026-12-08,
přílohy v emu-experiments ``archive/unicard-fw037/research/martin-2026-12-08/``):

  1  uc3 0.37 (mz800emu): přístup na 50h až 53h trvá v průměru o 29,5 (IN 50h),
     33,6 (IN 51h), 3,0 (OUT 50h) a 23,6 T (OUT 51h) déle než IN A,(n) / OUT (n),A
     bez zařízení (11 T); zrcadla 52h a 53h jako 50h a 51h. Přes 100 přístupů
     přesně (akumulátor desetin). Snapshot: akumulátor je ve stavu karty
     (7 přístupů IN 50h po načtení snapshotu trvá stejně jako před uložením).
  2  uc1 (mz800emu): beze změny (11 T).
  3  uc3 0.26 (mz1500emu, mz700emu-pal): 20,1 / 22,0 / 2,1 / 18,5 T; na MZ-700
     a MZ-1500 neměřeno, čísla z MZ-800.
  4  uc3 0.26: zápis na odposlouchávané porty (MZ-700 CEh CFh E0h-E6h F0h,
     MZ-1500 CCh CEh CFh E1h E3h-E6h F0h F1h, obojí D2h D3h D4h D7h s čitelnou
     SD) je delší: porty ze skupin CCh-CFh a E0h-E3h a D2h D3h D4h D7h +1 T, E4h-E6h +2 T, F0h-F3h 0
     (neměřeno, nemodeluje se). Bez karty a s porty mimo seznam beze změny.
  5  uc3 0.26 (mz1500emu, se záznamem vstupů kvůli emulovanému času): RTCSETD
     a RTCSETT bez kontroly, deset přechodů z tabulky měření (nastaveno ...:58,
     čteno po 3 až 4 s), přetečení roku 1999 -> 2095 a 1980 -> 2076, oříznutí
     BCD (den 45 -> 05, minuta 99 -> 19).
  6  Přehrání záznamu z bodu 5 v novém procesu: stejné výsledky (hodiny karty
     i délky přístupů) a stejný otisk stroje na konci.

Na mz800new ``9f1b0f16d`` selžou body 1, 3, 4 a 5. Výstup anglicky.
Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (žádná binárka).
"""

import base64
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402
from test_cmt_snapshot import PipeEmu, TestFailure, check  # noqa: E402
from test_gdg_cksw import _find_exe  # noqa: E402

#: Adresa programu a výstupu v RAM.
PROG = 0x3000
OUT = 0x4000
#: Nominální délka IN A,(n) a OUT (n),A.
IO_T = 11


def _start(exe, tmp, name, firmware, connected=True):
    """Emulátor s kartou (nebo bez ní) a dočasným kořenem SD."""
    d = tmp / name
    cfg = d / "cfg"
    cfg.mkdir(parents=True)
    sd = d / "sd"
    sd.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\n"
                   f"connected = {1 if connected else 0}\nfirmware = {firmware}\nsd_root = {sd}\n"
                   "runtime_check_on_connect = 0\nnet_cable = 0\n", encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini)
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    return emu, d


def _cycles(emu):
    return emu.call("get_raster_pos")["total_cycles"]


def _steps(emu, code_hex, n_pre=0):
    """Nahraje program (DI + instrukce), krokuje; vrátí T jednotlivých instrukcí za DI."""
    emu.call("mem_write", {"addr": PROG, "data_hex": "F3" + code_hex + "18FE"})
    emu.call("set_register", {"reg": "PC", "value": PROG})
    emu.call("step_into")
    out = []
    t0 = _cycles(emu)
    for _ in range(n_pre):
        emu.call("step_into")
        t1 = _cycles(emu)
        out.append(t1 - t0)
        t0 = t1
    return out


def _measure(emu, op_hex, n):
    """Součet T `n` stejných dvoubajtových instrukcí I/O (bez první instrukce DI)."""
    ts = _steps(emu, op_hex * n, n)
    return sum(ts)


def _io_ops(port):
    """(jméno, kód) čtení a zápisu na port: IN A,(n); OUT (n),A s A = 03h (STSR u 50h)."""
    return (f"IN {port:02X}h", f"DB{port:02X}"), (f"OUT {port:02X}h", f"D3{port:02X}")


def check_port_waits(emu, label, tenths):
    """Průměry přes 100 přístupů na 50h až 53h; `tenths` = (IN50, IN51, OUT50, OUT51) v desetinách T."""
    n = 100
    for port in (0x50, 0x51, 0x52, 0x53):
        rd, wr = _io_ops(port)
        for name, code in (rd, wr):
            if name.startswith("OUT"):
                # A = 03h (STSR na 50h, data na 51h): LD A,03h je mimo měřené kroky
                emu.call("set_register", {"reg": "AF", "value": 0x0300})
            idx = (port & 1) | (2 if name.startswith("OUT") else 0)
            got = _measure(emu, code, n) - n * IO_T
            want = tenths[idx] * n // 10
            check(got == want, f"{label}: {name} x{n} adds {want} T ({got})")


def part_037(exe, tmp):
    print("1 uc3 0.37: wait states on 50h-53h, accumulator in the snapshot")
    emu, d = _start(exe, tmp, "u037", "uc3-0.37")
    try:
        check_port_waits(emu, "1 uc3-0.37", (295, 336, 30, 236))
        # akumulátor v snapshotu: 5 x IN 50h (zlomek 5), snapshot, 7 x IN 50h
        _measure(emu, "DB50", 5)
        snap = d / "acc.mzs"
        emu.call("snapshot_save", {"path": str(snap), "description": "unicard wait acc"})
        a = _steps(emu, "DB50" * 7, 7)
        emu.call("snapshot_load", {"path": str(snap)})
        emu.call("pause")
        b = _steps(emu, "DB50" * 7, 7)
        check(a == b and sum(a) == 7 * IO_T + 7 * 29 + 4,
              f"1 after a snapshot load the accesses take the same time ({a} / {b})")
    finally:
        emu.close()


def part_uc1(exe, tmp):
    print("2 uc1: no wait states (not measured, unchanged)")
    emu, _ = _start(exe, tmp, "uc1", "uc1-rev60")
    try:
        for name, code in (("IN 50h", "DB50"), ("OUT 51h", "D351")):
            got = _measure(emu, code, 20) - 20 * IO_T
            check(got == 0, f"2 uc1: {name} x20 adds no T ({got})")
    finally:
        emu.close()


def part_026_ports(exe, tmp, label):
    print(f"3 uc3 0.26 ({label}): wait states on 50h-53h")
    emu, _ = _start(exe, tmp, f"u026{label}", "uc3-0.26")
    try:
        check_port_waits(emu, f"3 uc3-0.26 {label}", (201, 220, 21, 185))
    finally:
        emu.close()


#: Prodloužení zápisů v 0.26 podle stroje (port -> T), ostatní porty 0.
SNOOP = {
    700: {0xCE: 1, 0xCF: 1, 0xE0: 1, 0xE1: 1, 0xE2: 1, 0xE3: 1, 0xE4: 2, 0xE5: 2, 0xE6: 2,
          0xF0: 0, 0xD2: 1, 0xD3: 1, 0xD4: 1, 0xD7: 1, 0xCC: 0, 0xE7: 0, 0xD0: 0, 0xA0: 0},
    1500: {0xCC: 1, 0xCE: 1, 0xCF: 1, 0xE1: 1, 0xE3: 1, 0xE4: 2, 0xE5: 2, 0xE6: 2, 0xF0: 0,
           0xF1: 0, 0xD2: 1, 0xD3: 1, 0xD4: 1, 0xD7: 1, 0xE0: 0, 0xE2: 0, 0xD0: 0, 0xA0: 0},
}


def part_026_snoop(exe, tmp, label, platform):
    print(f"4 uc3 0.26 ({label}): snooped writes")
    for connected in (True, False):
        emu, _ = _start(exe, tmp, f"snoop{label}{int(connected)}", "uc3-0.26", connected)
        try:
            emu.call("set_register", {"reg": "AF", "value": 0})
            for port, extra in SNOOP[platform].items():
                got = _measure(emu, f"D3{port:02X}", 1) - IO_T
                want = extra if connected else 0
                card = "card" if connected else "no card"
                check(got == want, f"4 {label} {card}: OUT ({port:02X}h),A adds {want} T ({got})")
        finally:
            emu.close()


#: Případy RTC: (datum D,M,Y-1980), (čas H,M,S), povolené výsledky (D,M,Y-1980,H,M,S) po 3 nebo 4 s.
def _after(d, mo, y, h, mi, secs):
    return [(d, mo, y, h, mi, s) for s in secs]


RTC_CASES = [
    ("31.12.2025 23:59:58", (31, 12, 45), (23, 59, 58), _after(1, 1, 46, 0, 0, (1, 2))),
    ("31.02. -> 01.03.", (31, 2, 45), (23, 59, 58), _after(1, 3, 45, 0, 0, (1, 2))),
    ("32.01. -> 33.01.", (32, 1, 45), (23, 59, 58), _after(33, 1, 45, 0, 0, (1, 2))),
    ("00.01. -> 01.01.", (0, 1, 45), (23, 59, 58), _after(1, 1, 45, 0, 0, (1, 2))),
    ("31.13. -> 01.14.", (31, 13, 45), (23, 59, 58), _after(1, 14, 45, 0, 0, (1, 2))),
    ("31.00. -> 01.01.", (31, 0, 45), (23, 59, 58), _after(1, 1, 45, 0, 0, (1, 2))),
    ("31.12.2099 -> 01.01.2000", (31, 12, 119), (23, 59, 58), _after(1, 1, 20, 0, 0, (1, 2))),
    ("24:59:58 -> 25:00:01", (15, 6, 45), (24, 59, 58), _after(15, 6, 45, 25, 0, (1, 2))),
    ("23:60:58 -> 23:61:01", (15, 6, 45), (23, 60, 58), _after(15, 6, 45, 23, 61, (1, 2))),
    ("23:59:60 -> 23:59:63", (15, 6, 45), (23, 59, 60), _after(15, 6, 45, 23, 59, (63, 64))),
    ("1999 -> 2095", (15, 6, 19), (12, 0, 0), _after(15, 6, 115, 12, 0, (3, 4))),
    ("1980 -> 2076", (15, 6, 0), (12, 0, 0), _after(15, 6, 96, 12, 0, (3, 4))),
    ("day 45 -> 05, minute 99 -> 19", (45, 6, 45), (12, 99, 0), _after(5, 6, 45, 12, 19, (3, 4))),
]


def _rtc_program():
    """Pro každý případ: RTCSETD, RTCSETT, čekání asi 3,3 s, RTCGETD a RTCGETT na OUT + 6 * i."""
    def out(port, v):
        return f"3E{v:02X}D3{port:02X}"

    code = "F3"
    for i, (_, dt, tm, _) in enumerate(RTC_CASES):
        code += out(0x50, 0x60) + "".join(out(0x51, b) for b in dt)
        code += out(0x50, 0x61) + "".join(out(0x51, b) for b in tm)
        # LD E,7; L1: LD BC,0; L2: DEC BC; LD A,B; OR C; JR NZ,L2; DEC E; JR NZ,L1 (7 * 65536 * 26 T)
        code += "1E07" "010000" "0B" "78" "B1" "20FB" "1D" "20F5"
        a = OUT + 6 * i
        code += out(0x50, 0x62)
        for k in range(3):
            code += "DB51" + f"32{(a + k) & 0xFF:02X}{(a + k) >> 8:02X}"
        code += out(0x50, 0x63)
        for k in range(3, 6):
            code += "DB51" + f"32{(a + k) & 0xFF:02X}{(a + k) >> 8:02X}"
    # značka konce
    code += f"3E5A32{(OUT + 0xF0) & 0xFF:02X}{(OUT + 0xF0) >> 8:02X}" "18FE"
    return code


def part_026_rtc(exe, tmp):
    print("5 uc3 0.26 (mz1500emu): RTC without checks, ten transitions")
    emu, d = _start(exe, tmp, "rtc", "uc3-0.26")
    try:
        emu.call("mem_write", {"addr": OUT, "data_hex": "00" * 0x100})
        emu.call("mem_write", {"addr": PROG, "data_hex": _rtc_program()})
        emu.call("set_register", {"reg": "PC", "value": PROG})
        st = emu.call("replay_record_start", {"path": str(d / "rtc.mzr"), "description": "unicard rtc"})
        check(st.get("mode") == "recording", "5 recording started (emulated clock)")
        for _ in range(60):
            emu.call("run", {"frames": 250}, timeout=120)
            if base64.b64decode(emu.call("mem_read", {"addr": OUT + 0xF0, "len": 1})["data_b64"])[0] == 0x5A:
                break
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"5 recording saved ({st.get('outcome_message')})")
        data = base64.b64decode(emu.call("mem_read", {"addr": OUT, "len": 6 * len(RTC_CASES)})["data_b64"])
        h_rec = emu.call("machine_hash", {})["sha256"]
        for i, (name, _, _, allowed) in enumerate(RTC_CASES):
            got = tuple(data[6 * i:6 * i + 6])
            check(got in allowed, f"5 {name}: {got} in {allowed}")
    finally:
        emu.close()

    print("6 uc3 0.26 (mz1500emu): playing the recording gives the same clock and machine hash")
    emu, _ = _start(exe, tmp, "rtcplay", "uc3-0.26")
    try:
        play_run = emu.call("get_state")["run_seq"] + 1
        st = emu.call("replay_play", {"path": str(d / "rtc.mzr")})
        check(st.get("mode") == "playing", "6 playback started")
        for _ in range(8):
            w = emu.call("wait_stop", {"run_seq": play_run, "timeout_ms": 20000}, timeout=30)
            if w.get("done"):
                break
        reason = (w.get("record") or {}).get("reason")
        st = emu.call("replay_status")
        check(w.get("done") is True and reason == "replay_end" and st.get("deviated") is False,
              f"6 playback ended without deviation ({reason}, {st.get('outcome_message')})")
        data2 = base64.b64decode(emu.call("mem_read", {"addr": OUT, "len": 6 * len(RTC_CASES)})["data_b64"])
        check(data2 == data, "6 the card clock and the program results match the recording")
        check(emu.call("machine_hash", {})["sha256"] == h_rec, "6 machine hash at the end matches the recording")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    emu_test_proc.install(deadline_s=280)
    ran = 0
    with tempfile.TemporaryDirectory(prefix="mz-uc-timing-") as td:
        tmp = Path(td)
        try:
            exe = _find_exe("mz800emu")
            if exe:
                ran += 1
                part_037(exe, tmp)
                part_uc1(exe, tmp)
            exe = _find_exe("mz1500emu")
            if exe:
                ran += 1
                part_026_ports(exe, tmp, "mz1500")
                part_026_snoop(exe, tmp, "mz1500", 1500)
                part_026_rtc(exe, tmp)
            exe = _find_exe("mz700emu-pal")
            if exe:
                ran += 1
                part_026_ports(exe, tmp, "mz700")
                part_026_snoop(exe, tmp, "mz700", 700)
        except TestFailure as e:
            print(f"FAIL: {e}")
            return 1
    if not ran:
        print("SKIP: no emulator binary found")
        return 77
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
