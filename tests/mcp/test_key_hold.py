#!/usr/bin/env python3
"""E2E test: klávesa držená z MCP přes zastavení, historii a krok zpět (MCP pipe).

První zastavení na adrese nebo breakpointu založí osu historie, zásah
v pauze uprostřed snímku ji přeruší a založí novou. Klávesa držená přes
`input_press_key` při tom musí zůstat ve virtuální matici, kterou mění
`input_release_key`. Dřív ji osa převzala mezi klávesy okna VKBD: puštění
neplatilo a stisk zadaný v pauze se ztratil (mzdos, požadavek 0032).

Každý případ má vlastní proces (osa historie začíná až prvním zastavením)
a běží souběžně s ostatními. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import shutil
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_step_back import step_back  # noqa: E402

#: Program: DI, NOP, NOP, JR na první NOP (zastavení přijde uprostřed snímku).
PROG = 0x3000
PROG_HEX = "F3" + "0000" + "18FC"
#: Adresa zastavení uvnitř smyčky.
STOP = 0x3002


def cr(emu, matrix="effective"):
    """True = klávesa CR (sloupec 0, bit 0) je v dané matici stisknutá."""
    return not emu.call("get_input_keyboard_state")[matrix][0] & 1


def frames(emu, n):
    """Běh na n snímků."""
    emu.call("run", {"frames": n}, timeout=60)


def press(emu):
    emu.call("input_press_key", {"key": "CR"})


def release(emu, key="CR"):
    emu.call("input_release_key", {"key": key})


def run_to(emu):
    """Doběhne na STOP; zastavení založí osu historie."""
    r = emu.call("run_until_addr", {"addr": STOP})
    w = emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 5000}, timeout=15)
    check(w.get("done") is True, "stopped at the address")


def active(emu):
    check(emu.call("history_info")["history"]["active"], "the history runs (the test covers what it should)")


def case_run_to(emu):
    press(emu)
    run_to(emu)
    active(emu)
    check(cr(emu), "key stays pressed at the stop")
    frames(emu, 3)
    check(cr(emu), "key stays pressed after the stop")
    release(emu)
    frames(emu, 3)
    check(not cr(emu), "release after run_until_addr releases the key")


def case_breakpoint_release_all(emu):
    press(emu)
    bp = emu.call("bp_add", {"addr": STOP})
    r = emu.call("run")
    emu.call("wait_stop", {"run_seq": r["run_seq"], "timeout_ms": 5000}, timeout=15)
    emu.call("bp_remove", {"id": bp["id"]})
    active(emu)
    release(emu, "")
    check(not cr(emu), "release all after a breakpoint works at once")
    frames(emu, 3)
    check(not cr(emu), "release all after a breakpoint stays")


def case_press_in_pause(emu):
    run_to(emu)
    active(emu)
    press(emu)
    check(cr(emu), "press in a pause inside a frame is not lost")
    frames(emu, 3)
    check(cr(emu), "key pressed in a pause stays pressed")
    emu.call("run_until_addr", {"addr": STOP})
    emu.call("wait_stop", {"timeout_ms": 5000}, timeout=15)
    emu.call("mem_write", {"addr": 0x4000, "data_hex": "55"})
    check(cr(emu), "a memory write in the pause keeps the key")
    release(emu)
    frames(emu, 3)
    check(not cr(emu), "release in a pause inside a frame works")


def case_step_back(emu):
    press(emu)
    run_to(emu)
    frames(emu, 5)
    step_back(emu, 50)
    check(cr(emu), "key is pressed in the past")
    frames(emu, 10)
    check(not emu.call("history_info")["history"]["past"], "the run continues live")
    check(cr(emu), "key is still held after the return from the past")
    release(emu)
    frames(emu, 3)
    check(not cr(emu), "release after the return from the past works")
    # puštění přímo v minulosti: zásah osu zkrátí a pokračuje živě
    press(emu)
    frames(emu, 5)
    step_back(emu, 50)
    emu.call("input_release_key", {"key": "CR", "on_history_change": "truncate"})
    frames(emu, 3)
    check(not cr(emu), "release in the past works")
    # zápis do paměti v minulosti: řez osy klávesu nepustí a nezasekne
    press(emu)
    frames(emu, 5)
    step_back(emu, 50)
    emu.call("mem_write", {"addr": 0x4000, "data_hex": "55", "on_history_change": "truncate"})
    check(cr(emu), "a memory write in the past keeps the held key")
    release(emu)
    frames(emu, 3)
    check(not cr(emu), "release after a memory write in the past works")


def case_send_keys_interrupted(emu):
    bp = emu.call("bp_add", {"addr": STOP})
    emu.call("input_send_keys", {"text": "\r\r"}, timeout=30)
    emu.call("bp_remove", {"id": bp["id"]})
    active(emu)
    frames(emu, 10)
    check(not cr(emu), "send_keys interrupted by a breakpoint leaves no key pressed")


def case_recording(emu, tmp):
    press(emu)
    run_to(emu)
    frames(emu, 2)
    emu.call("replay_record_start", {"path": str(tmp / "k.mzr"), "hash_interval": 5})
    frames(emu, 3)
    check(cr(emu), "key stays pressed in an input recording")
    release(emu)
    frames(emu, 3)
    check(not cr(emu), "release in an input recording works")
    emu.call("replay_record_stop")
    frames(emu, 3)
    check(not cr(emu) and not cr(emu, "real_matrix"), "nothing is pressed after the recording")


CASES = [case_run_to, case_breakpoint_release_all, case_press_in_pause, case_step_back,
         case_send_keys_interrupted, case_recording]


def run_case(exe, tmp, case):
    """Jeden případ ve vlastním procesu; vrátí text chyby nebo None."""
    cfg = tmp / case.__name__
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n", encoding="utf-8")
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("mem_write", {"addr": PROG, "data_hex": PROG_HEX})
        emu.call("set_register", {"reg": "PC", "value": PROG})
        if case is case_recording:
            case(emu, cfg)
        else:
            case(emu)
    except TestFailure as e:
        return str(e)
    finally:
        emu.close()
    return None


def main():
    exe = _find_exe()
    tmp = Path(tempfile.mkdtemp(prefix="mz_key_hold_"))
    with ThreadPoolExecutor(3) as pool:
        errors = list(pool.map(lambda c: run_case(exe, tmp, c), CASES))
    for case, err in zip(CASES, errors):
        print(f"{'FAIL' if err else 'ok'}: {case.__name__}{': ' + err if err else ''}")
    if any(errors):
        print(f"Artifacts kept in {tmp}")
        return 1
    shutil.rmtree(tmp, ignore_errors=True)
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
