#!/usr/bin/env python3
"""Fronta vzdálených kláves karty Unicard (RKEY 9Ch) přes MCP `unicard_rkey`.

Na kartě uc3 0.37 frontu plní shell karty (`KEY hh ...`, `KEY CLR`;
USARTshell.c rkey_shell() v `2feaff1`), program na MZ čte jeden kód na příkaz
RKEY (zápis 9Ch na 50h, čtení 51h, prázdná fronta = 00h). Fronta má 64 kódů,
kódy, které se nevejdou, se nepřijmou, reset MZ frontu vyprázdní.

Program v RAM od 3000h čte RKEY ve smyčce a nenulové kódy ukládá od 4000h:

  A. uc3-0.37 (mz800emu): vložení v pauze na hranici snímku, program kódy
     přečte v pořadí; 70 kódů v pauze = přijato 64, stav fronty
     (`unicard_rkey_status`, bez `state_rev` a beze změny revize; `unicard_rkey`
     bez kódů i bez `clear` se odmítne), `clear`; vložení za běhu; reset MZ
     frontu vyprázdní; chybné parametry.
  B. Záznam vstupů: vložení v pauze na hranici i za běhu je v `inputs.jsonl`
     jako událost `dbg` `unicard_rkey`, vložení v pauze mezi hranicemi snímku
     se odmítne, dotaz na stav projde i tam a v záznamu není; přehrání v novém
     procesu (kopie SD) s dotazy na stav za běhu skončí `replay_end` bez
     odchýlení a se stejným stavem (registry, RAM).
  C. uc1-rev60 (fronta není) a odpojená karta: srozumitelná chyba (i u stavu).
  D. Historie kroku zpět: v minulosti osy dotaz na stav projde bez
     `on_history_change`, vložení se bez něj odmítne.

Na kódu bez nástroje (`3316417e`) selže už první volání `unicard_rkey`
(neznámý příkaz), na `cbd483a0` (dotaz bez kódů byl zásah) selže první
`unicard_rkey_status` (neznámý příkaz). Proces běží izolovaně (vlastní INI, `--no-save-ini`,
dočasný kořen SD), zabíjí se jen vlastní PID. Výstup anglicky.
Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import json
import shutil
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402

#: Adresa programu a bufferu přečtených kódů.
PROG = 0x3000
BUF = 0x4000
#: DI; LD SP,2FF0h; LD HL,4000h; L: LD A,9Ch; OUT (50h),A; IN A,(51h); OR A;
#: JR Z,L; LD (HL),A; INC HL; JR L
CODE = "F3" "31F02F" "210040" "3E9C" "D350" "DB51" "B7" "28F7" "77" "23" "18F3"
#: Interval hashů záznamu (snímky).
HASH_INTERVAL = 5
#: Nejdelší čekání na konec přehrávání [ms].
WAIT_MS = 20000


def _ini(tmp, name, sd, fw="uc3-0.37", connected=1):
    """INI s kartou (firmware `fw`) nad kořenem SD `sd`."""
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\n"
                   f"connected = {connected}\nfirmware = {fw}\nsd_root = {sd}\n"
                   "runtime_check_on_connect = 0\n", encoding="utf-8")
    return cfg, ini


def _start(emu):
    """Reset, 100 snímků, program do RAM, prázdný buffer, PC na program."""
    emu.call("pause")
    emu.call("set_speed", {"mode": "max"})
    emu.call("reset")
    emu.call("run", {"frames": 100}, timeout=60)
    emu.call("mem_write", {"addr": BUF, "data_hex": "00" * 0x100})
    emu.call("mem_write", {"addr": PROG, "data_hex": CODE})
    emu.call("set_register", {"reg": "PC", "value": PROG})


def _buf(emu, n):
    """Prvních `n` bajtů bufferu přečtených kódů."""
    return base64.b64decode(emu.call("mem_read", {"addr": BUF, "len": n})["data_b64"])


def _hl(emu):
    """Registr HL programu (ukazatel za poslední uložený kód)."""
    return int(emu.call("get_registers")["HL"])


def _err(emu, data, cmd="unicard_rkey"):
    """Volání `cmd`, které musí selhat; vrátí text chyby."""
    try:
        emu.call(cmd, data)
    except TestFailure as e:
        return str(e)
    raise TestFailure(f"{cmd} {data} should fail")


def _rev(emu):
    """Aktuální revize stavu stroje (get_state)."""
    return emu.call("get_state")["state_rev"]


def _status(emu):
    """Stav fronty čtením; odpověď nesmí nést `state_rev` a revize se nesmí změnit."""
    r0 = _rev(emu)
    r = emu.call("unicard_rkey_status", {})
    check("state_rev" not in r and r.get("requested") == 0 and r.get("added") == 0
          and r.get("cleared") is False, f"unicard_rkey_status is a read ({r})")
    check(_rev(emu) == r0, "unicard_rkey_status keeps state_rev")
    return r


def _state(emu):
    """Stav pro porovnání: registry a SHA-256 paměti po 16 KB."""
    regs = emu.call("get_registers")
    ram = [emu.call("mem_read", {"addr": a, "len": 0x4000, "want_data": False}).get("sha256")
           for a in range(0, 0x10000, 0x4000)]
    return {"regs": regs, "ram": ram}


def part_a(exe, tmp):
    """Vložení, pořadí, plná fronta, clear, za běhu, reset, chybné parametry."""
    cfg, ini = _ini(tmp, "a", tmp / "sd-a")
    emu = PipeEmu(exe, cfg, ini)
    try:
        _start(emu)
        r = emu.call("unicard_rkey", {"codes": [0x41, 0x42, 0x0D]})
        check(r.get("added") == 3 and r.get("queued") == 3 and r.get("capacity") == 64
              and r.get("requested") == 3 and r.get("cleared") is False,
              f"A: three codes inserted in a pause at a frame boundary ({r})")
        check("state_rev" in r, "A: the answer carries state_rev")
        emu.call("run", {"frames": 2})
        check(_buf(emu, 4) == bytes([0x41, 0x42, 0x0D, 0x00]), f"A: the program read 41h 42h 0Dh ({_buf(emu, 4).hex()})")
        check(_hl(emu) == BUF + 3, "A: exactly three codes read")

        # Plná fronta: program stojí (pauza), z 70 kódů fronta přijme 64.
        many = list(range(0x80, 0x80 + 70))
        r = emu.call("unicard_rkey", {"codes": many})
        check(r.get("added") == 64 and r.get("queued") == 64, f"A: 64 of 70 codes taken ({r})")
        r = _status(emu)
        check(r.get("queued") == 64 and r.get("capacity") == 64, f"A: the queue state ({r})")
        e = _err(emu, {})
        check("Invalid parameters" in e, f"A: unicard_rkey without codes and clear refused ({e})")
        e = _err(emu, {"codes": [], "clear": False})
        check("Invalid parameters" in e, f"A: unicard_rkey with no codes refused ({e})")
        emu.call("run", {"frames": 2})
        check(_buf(emu, 3 + 65)[3:] == bytes(range(0x80, 0x80 + 64)) + b"\x00",
              "A: the program read the 64 queued codes in order")
        check(_hl(emu) == BUF + 3 + 64, "A: no more codes than 64")

        # clear: KEY CLR a pak kód (v pauze program frontu nečte).
        emu.call("unicard_rkey", {"codes": [1, 2, 3, 4, 5]})
        r = emu.call("unicard_rkey", {"codes": [0x0D], "clear": True})
        check(r.get("cleared") is True and r.get("added") == 1 and r.get("queued") == 1,
              f"A: clear empties the queue before the codes ({r})")
        emu.call("run", {"frames": 2})
        check(_buf(emu, 3 + 64 + 2)[3 + 64:] == bytes([0x0D, 0x00]), "A: after clear only 0Dh was read")

        # Za běhu: vložení se převezme na hranici snímku, program ho přečte.
        seq = emu.call("get_state")["run_seq"] + 1
        emu.call("run", {})
        r = emu.call("unicard_rkey", {"codes": [0x31, 0x32]})
        check(r.get("added") == 2, f"A: codes inserted while running ({r})")
        emu.call("pause", {"if_run_seq": seq})
        emu.call("run", {"frames": 2})
        check(_buf(emu, 3 + 64 + 3)[3 + 64 + 1:] == bytes([0x31, 0x32]), "A: the program read codes inserted while running")

        # Reset MZ frontu vyprázdní.
        emu.call("unicard_rkey", {"codes": [7, 8, 9]})
        emu.call("reset")
        r = _status(emu)
        check(r.get("queued") == 0, f"A: a reset of the MZ empties the queue ({r})")

        # Chybné parametry: nic se nevloží.
        for bad in ({"codes": [256]}, {"codes": [-1]}, {"codes": "41"}, {"codes": [1.5]},
                    {"clear": 1}, {"codes": list(range(256)) + [0]}):
            e = _err(emu, bad)
            check("Invalid parameters" in e, f"A: invalid {bad} refused ({e})")
        r = _status(emu)
        check(r.get("queued") == 0, "A: refused calls inserted nothing")
    finally:
        emu.close()


def part_b(exe, tmp):
    """Záznam s vložením (pauza na hranici, za běhu) a přehrání v novém procesu."""
    sd_rec = tmp / "sd-b-rec"
    cfg, ini = _ini(tmp, "b-rec", sd_rec)
    rec = tmp / "rkey.mzr"
    emu = PipeEmu(exe, cfg, ini)
    try:
        _start(emu)
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": HASH_INTERVAL,
                                              "description": "unicard rkey"})
        check(st.get("mode") == "recording", "B: recording started")
        emu.call("run", {"frames": 7})
        _status(emu)
        emu.call("unicard_rkey", {"codes": [0x51, 0x52, 0x53]})
        check(_status(emu).get("queued") == 3, "B: the state query sees the inserted codes")
        emu.call("run", {"frames": 5})
        # Pauza mezi hranicemi snímku: záznam vložení odmítne, dotaz na stav ne.
        emu.call("step_into")
        e = _err(emu, {"codes": [0x99]})
        check("frame" in e and "boundar" in e, f"B: insertion in a pause between frame boundaries refused ({e})")
        _status(emu)
        emu.call("run", {"frames": 3})
        seq = emu.call("get_state")["run_seq"] + 1
        emu.call("run", {})
        emu.call("unicard_rkey", {"codes": [0x61, 0x62], "clear": True})
        emu.call("pause", {"if_run_seq": seq})
        emu.call("run", {"frames": 6})
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"B: recording saved ({st.get('outcome_message')})")
        want = _state(emu)
        got = _buf(emu, 6)
        check(got == bytes([0x51, 0x52, 0x53, 0x61, 0x62, 0x00]), f"B: the program read all codes ({got.hex()})")
    finally:
        emu.close()

    with zipfile.ZipFile(rec) as z:
        events = [json.loads(l) for l in z.read("inputs.jsonl").decode().splitlines() if l.strip()]
    rk = [e for e in events if e.get("k") == "dbg" and e.get("cmd") == "unicard_rkey"]
    check(len(rk) == 2, f"B: two unicard_rkey events in inputs.jsonl ({rk})")
    check(not [e for e in events if "rkey_status" in json.dumps(e)],
          "B: the state queries are not in inputs.jsonl")
    check(rk and rk[0].get("at") == "p" and rk[0].get("args") == {"clear": 0, "data": "515253"},
          f"B: the pause insertion is an event 'p' with the codes ({rk[:1]})")
    check(len(rk) == 2 and rk[1].get("at") == "d" and rk[1].get("args") == {"clear": 1, "data": "6162"},
          f"B: the insertion while running is an event 'd' with clear ({rk[1:]})")

    sd_play = tmp / "sd-b-play"
    shutil.copytree(sd_rec, sd_play)
    cfg, ini = _ini(tmp, "b-play", sd_play)
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        play_run = emu.call("get_state")["run_seq"] + 1
        st = emu.call("replay_play", {"path": str(rec)})
        check(st.get("mode") == "playing", "B: playback started")
        # Dotaz na stav během přehrávání přehrávání neodchýlí.
        for _ in range(3):
            emu.call("unicard_rkey_status", {})
        w = emu.call("wait_stop", {"run_seq": play_run, "timeout_ms": WAIT_MS}, timeout=WAIT_MS / 1000 + 10)
        reason = (w.get("record") or {}).get("reason")
        st = emu.call("replay_status")
        check(w.get("done") is True and reason == "replay_end",
              f"B: playback ended ({reason}: {st.get('outcome_message')})")
        check(st.get("outcome") == "ended" and st.get("deviated") is False,
              f"B: no desync, no deviation ({st.get('outcome')}, {st.get('outcome_message')})")
        check(_state(emu) == want, "B: state after playback equals the state at the end of the recording")
    finally:
        emu.close()


def part_c(exe, tmp):
    """Firmware bez fronty a odpojená karta: chyba."""
    cfg, ini = _ini(tmp, "c-uc1", tmp / "sd-c-uc1", fw="uc1-rev60")
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        e = _err(emu, {"codes": [0x41]})
        check("no remote key queue" in e, f"C: uc1-rev60 has no queue ({e})")
        e = _err(emu, {}, cmd="unicard_rkey_status")
        check("no remote key queue" in e, f"C: uc1-rev60 state query ({e})")
    finally:
        emu.close()
    cfg, ini = _ini(tmp, "c-off", tmp / "sd-c-off", connected=0)
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        e = _err(emu, {"codes": [0x41]})
        check("not connected" in e, f"C: a disconnected card refuses ({e})")
        e = _err(emu, {}, cmd="unicard_rkey_status")
        check("not connected" in e, f"C: a disconnected card, state query ({e})")
    finally:
        emu.close()


def part_d(exe, tmp):
    """Historie kroku zpět: v minulosti osy je dotaz na stav čtení, vložení zásah."""
    cfg, ini = _ini(tmp, "d", tmp / "sd-d")
    with open(ini, "a", encoding="utf-8") as f:
        f.write("[REPLAY]\nhistory = ALWAYS\n")
    emu = PipeEmu(exe, cfg, ini)
    try:
        _start(emu)
        emu.call("unicard_rkey", {"codes": [0x41]})
        emu.call("run", {"frames": 10})
        for _ in range(5):
            emu.call("step_into")
        r = emu.call("step_back", {"count": 2, "timeout_ms": 20000}, timeout=40)
        check(r.get("done") is True, f"D: step_back finished ({r})")
        _status(emu)
        e = _err(emu, {"codes": [0x42]})
        check("past" in e, f"D: an insertion in the past of the history needs on_history_change ({e})")
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-rkey-") as td:
            tmp = Path(td)
            print("A: queue")
            part_a(exe, tmp)
            print("B: replay")
            part_b(exe, tmp)
            print("C: errors")
            part_c(exe, tmp)
            print("D: step-back history")
            part_d(exe, tmp)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
