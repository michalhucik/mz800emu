#!/usr/bin/env python3
"""E2E test: krok zpět (`step_back`) při přehrávání záznamu vstupů (MCP pipe).

Krok zpět je přesná inverze `step_into`. Pro každý sdílený program
(``tt_programs.py``) se pořídí záznam, při přehrávání se z několika poloh
udělá řada kroků vpřed (zápis čísla kroku, času, PC a otisku stroje)
a stejný počet kroků zpět. Ověřuje:

  1  invariant: po každém kroku zpět se číslo kroku, čas, PC i otisk stroje
     shodují se stavem před odpovídajícím krokem vpřed (i přes hranici
     snímku a checkpointu),
  2  krok zpět bez předchozího krokování vpřed (po `run(frames)`), i hned za
     koncem snímku (instrukce s dorovnáním času uvnitř, např. čekání u VRAM),
  3  `count` > 1 a `count` větší než vzdálenost od začátku osy
     (`history_begin`, stav na začátku osy),
  4  krok zpět na začátku osy: `history_begin`, `moved` false,
  5  krok z první instrukce obsluhy přerušení: přistání na začátku přerušené
     instrukce, příznak `int_ack` (program halt_im2),
  6  uživatelský breakpoint v cestě dojíždění nezastaví a nezvýší počet zásahů,
  7  jedna operace = jeden záznam zastavení s důvodem `step_back`,
  8  po krocích zpět přehrávání pokračuje do konce bez rozjetí,
  9  mimo přehrávání s vypnutým režimem historie `history_begin` s důvodem
     `disabled` (osu historie testuje `test_history.py`; tady je `[REPLAY]
     history = OFF`, aby se testovalo jen přehrávání `.mzr`),
  10 neplatné parametry (neznámý mode, count u mode over, count 0) se odmítnou,
  11 obraz: po krocích zpět doprostřed snímku a dokončení snímku je obraz
     stejný jako bez nich (program midframe mění paletu během snímku;
     načtení checkpointu nesmí rozpracovaný snímek překreslit z VRAM),
  12 50 příkazů `step_back` poslaných bez čekání na odpověď (program loop):
     každý skončí krokem zpět nebo chybou busy, konečné číslo kroku
     odpovídá součtu úspěšných.

Proces běží izolovaně (dočasný ``--cfg-dir``/``--work-dir``, vlastní INI,
``--no-save-ini``); zabíjí se jen vlastní PID. Výstup anglicky.

Volitelný argument: jméno binárky v kořeni repozitáře (``mz700emu-pal``,
``mz1500emu``, ...); bez něj mz800emu (nebo proměnná MZ_EMU). Programy jsou
v RAM od 3000h, takže běží na všech platformách; bod 11 (paleta) jen na MZ-800.

Exit code: 0 = PASS, 1 = FAIL.
"""

import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import tt_programs  # noqa: E402
from test_cmt_snapshot import PipeEmu, TestFailure, _REPO_ROOT, _find_exe, check  # noqa: E402
from test_replay import _ini  # noqa: E402

#: Délka záznamu, interval checkpointů a hashů (snímky).
FRAMES = 60
CKPT = 10
#: Kroků vpřed a zpět v jedné poloze.
STEPS = 120
WAIT_MS = 20000


def point(emu):
    """Stav hranice: (číslo kroku, čas, PC, otisk stroje)."""
    t = emu.call("state_observe", {"windows": []})["time"]
    pc = int(emu.call("get_registers")["PC"])
    mh = emu.call("machine_hash", {})["sha256"]
    return int(t["step"]), int(t["ticks"]), pc, mh


def step_back(emu, count=1):
    """step_back s kontrolou dokončení."""
    r = emu.call("step_back", {"count": count, "timeout_ms": 20000}, timeout=40)
    check(r.get("done") is True, f"step_back count={count} finished (done)")
    return r


def call_err(emu, cmd, data):
    """Příkaz musí selhat; vrátí text chyby."""
    emu.rid += 1
    req = {"type": "request", "req_id": emu.rid, "cmd": cmd, "data": data}
    emu.proc.stdin.write(json.dumps(req) + "\n")
    emu.proc.stdin.flush()
    resp = emu._read(40, lambda m: m.get("type") == "response" and m.get("req_id") == emu.rid)
    check(resp is not None and resp.get("success") is False,
          f"{cmd} {data} fails ({resp.get('error') if resp else 'no response'})")
    return resp.get("error", "")


def wait(emu, st):
    if "run_seq" in st:
        emu.call("wait_stop", {"timeout_ms": WAIT_MS, "run_seq": st["run_seq"]}, timeout=WAIT_MS / 1000 + 10)


def stop_records(emu):
    h = emu.call("get_stop_history", {})
    return h.get("records") or h.get("history") or []


def record(emu, tmp, prog):
    """Záznam programu; vrátí cestu k .mzr."""
    rec = tmp / f"{prog['name']}.mzr"
    emu.call("pause")
    tt_programs.load(emu, prog)
    emu.call("replay_record_start", {"path": str(rec), "hash_interval": CKPT,
                                     "checkpoint_interval": CKPT, "checkpoint_count": 100})
    emu.call("run", {"frames": FRAMES}, timeout=120)
    st = emu.call("replay_record_stop", timeout=60)
    check(st.get("outcome") == "recorded", f"{prog['name']}: recording saved")
    return rec


def play(emu, rec):
    st = emu.call("replay_play", {"path": str(rec), "pause_after_load": True,
                                  "checkpoint_interval": CKPT, "checkpoint_count": 100})
    check(st.get("mode") == "playing", "playback loaded")


def invariant(emu, prog, frame):
    """Bod 1: STEPS kroků vpřed a zpět ze snímku `frame`."""
    wait(emu, emu.call("replay_seek", {"frame": frame}))
    fwd = []
    for _ in range(STEPS):
        fwd.append(point(emu))
        emu.call("step_into")
    end = point(emu)
    bad = 0
    for i in range(STEPS - 1, -1, -1):
        r = step_back(emu)
        cur = point(emu)
        if cur != fwd[i] or r.get("stop_reason") != "step_back" or r.get("steps_done") != 1:
            bad += 1
            if bad <= 3:
                print(f"    mismatch at step {i}: got {cur[:3]} reason {r.get('stop_reason')}, "
                      f"expected {fwd[i][:3]}")
    check(bad == 0, f"1 {prog['name']} from frame {frame}: {STEPS} steps back retrace {STEPS} steps forward")
    return fwd, end


def scenarios(emu, tmp):
    # 9: mimo přehrávání
    emu.call("pause")
    r = step_back(emu)
    check(r.get("stop_reason") == "history_begin" and r.get("history_reason") == "disabled"
          and r.get("moved") is False, "9 without playback, history off: history_begin / disabled")
    # 10: neplatné parametry
    call_err(emu, "step_back", {"mode": "sideways"})
    call_err(emu, "step_back", {"mode": "over", "count": 2})
    call_err(emu, "step_back", {"count": 0})

    for prog in tt_programs.ALL:
        rec = record(emu, tmp, prog)
        play(emu, rec)
        # 1 (tři polohy, z toho jedna těsně za checkpointem a jedna přes hranici snímku)
        for frame in (CKPT * 2, CKPT * 3 + 1, CKPT * 4 + 7):
            fwd, end = invariant(emu, prog, frame)

        # 3: count > 1 (fwd z poslední polohy: stav před krokem i)
        for _ in range(STEPS):
            emu.call("step_into")
        r = step_back(emu, 10)
        check(point(emu) == fwd[STEPS - 10] and r.get("steps_done") == 10,
              f"3 {prog['name']}: step_back count=10 lands 10 steps back")

        # 2: bez krokování vpřed, po run(frames)
        wait(emu, emu.call("replay_seek", {"frame": CKPT * 2}))
        emu.call("run", {"frames": 3})
        here = point(emu)
        r = step_back(emu, 5)
        back = point(emu)
        for _ in range(5):
            emu.call("step_into")
        check(point(emu) == here and back[0] == here[0] - 5,
              f"2 {prog['name']}: step back after run(frames), then 5 steps forward return")

        # 2b: krok zpět o 1 hned po run(frames=1): konec snímku často padne do
        # instrukce s přístupem na sběrnici (dorovnání času uvnitř instrukce);
        # krok zpět a krok vpřed musí vrátit přesně stav po run
        bad = 0
        for _ in range(10):
            emu.call("run", {"frames": 1})
            here = point(emu)
            r = step_back(emu)
            emu.call("step_into")
            if r.get("stop_reason") != "step_back" or point(emu) != here:
                bad += 1
        check(bad == 0, f"2b {prog['name']}: step back right after run(frames=1) and a step forward return "
                        f"({bad} of 10 differ)")

        # 7: jedna operace = jeden záznam zastavení
        n0 = len(stop_records(emu))
        last0 = (stop_records(emu) or [{}])[-1].get("run_seq")
        step_back(emu)
        recs = stop_records(emu)
        new = [x for x in recs if last0 is None or x.get("run_seq", 0) > last0]
        check(len(new) == 1 and new[0].get("reason") == "step_back",
              f"7 {prog['name']}: one stop record with reason step_back ({[x.get('reason') for x in new]}, was {n0})")

        # 12: 50 příkazů step_back bez čekání na odpověď; každý skončí krokem
        # zpět nebo chybou busy, konečné číslo kroku odpovídá úspěšným
        if prog["name"] == "loop":
            wait(emu, emu.call("replay_seek", {"frame": CKPT * 3 + 2}))
            start = point(emu)[0]
            ids = []
            for _ in range(50):
                emu.rid += 1
                ids.append(emu.rid)
                req = {"type": "request", "req_id": emu.rid, "cmd": "step_back",
                       "data": {"count": 1, "timeout_ms": 20000}}
                emu.proc.stdin.write(json.dumps(req) + "\n")
            emu.proc.stdin.flush()
            done, busy, other = 0, 0, []
            for rid in ids:
                resp = emu._read(60, lambda m, rid=rid: m.get("type") == "response" and m.get("req_id") == rid)
                if resp is None:
                    other.append("no response")
                elif resp.get("success") and (resp.get("data") or {}).get("stop_reason") == "step_back":
                    done += int(resp["data"].get("steps_done", 0))
                elif not resp.get("success") and "busy" in str(resp.get("error", "")):
                    busy += 1
                else:
                    other.append(resp.get("error") or (resp.get("data") or {}).get("stop_reason"))
            check(not other and point(emu)[0] == start - done,
                  f"12 {prog['name']}: 50 step_back without waiting: {done} steps back, {busy} busy, "
                  f"final step matches ({other[:3]})")

        # 6: breakpoint v cestě
        wait(emu, emu.call("replay_seek", {"frame": CKPT * 3 + 5}))
        bp = emu.call("bp_add", {"addr": prog["pc"]})
        for _ in range(40):
            emu.call("step_into")
        r = step_back(emu, 30)
        check(r.get("stop_reason") == "step_back" and r.get("steps_done") == 30,
              f"6 {prog['name']}: breakpoint on the path does not stop step back")
        emu.call("bp_remove", {"id": bp["id"]})

        # 4 a 3: začátek osy
        wait(emu, emu.call("replay_seek", {"frame": 0}))
        begin = emu.call("history_info")["history"]["begin_step"]
        for _ in range(3):
            emu.call("step_into")
        r = step_back(emu, 50)
        check(r.get("stop_reason") == "history_begin" and r.get("steps_done") == 3
              and point(emu)[0] == begin, f"3 {prog['name']}: count past the start stops at the start")
        r = step_back(emu)
        check(r.get("stop_reason") == "history_begin" and r.get("moved") is False,
              f"4 {prog['name']}: at the start of the history: history_begin, not moved")

        # 5: přerušení (halt_im2): krok zpět z první instrukce obsluhy
        if prog["name"] == "halt_im2":
            wait(emu, emu.call("replay_seek", {"frame": CKPT * 2}))
            for _ in range(5000):
                before = point(emu)
                emu.call("step_into")
                if int(emu.call("get_registers")["PC"]) == 0x3434:
                    break
            else:
                raise TestFailure("5: interrupt service routine not reached")
            r = step_back(emu)
            check(point(emu) == before and "int_ack" in r.get("flags", []),
                  "5 step back from the first ISR instruction lands before the interrupted step, flag int_ack")

        # 8: přehrávání pokračuje do konce bez rozjetí
        wait(emu, emu.call("replay_seek", {"frame": FRAMES - 1}))
        st = emu.call("replay_status")
        check(st.get("mode") == "playing" and not st.get("desync_parts"),
              f"8 {prog['name']}: playback continues after steps back without desync")
        emu.call("replay_play_stop")


def image_scenario(emu, tmp):
    """Bod 11: obraz dokončeného snímku po krocích zpět doprostřed snímku."""
    prog = tt_programs.MIDFRAME
    rec = record(emu, tmp, prog)
    play(emu, rec)
    for frame, frac in ((CKPT * 2 + 3, 0.3), (CKPT * 3 + 5, 0.7), (CKPT * 4 + 1, 0.5)):
        emu.call("set_speed", {"mode": "max"})
        wait(emu, emu.call("replay_seek", {"frame": frame}))
        t = int(emu.call("state_observe", {"windows": []})["time"]["ticks"])
        emu.call("run_until_tstate", {"target_ticks": t + int(354432 * frac), "timeout_ms": 10000}, timeout=30)
        # Výchozí bod krokem vpřed: krok zpět přistává jako Step Into (pomocné
        # instruction_addr v hashi periph je po zastavení v bráně před
        # instrukcí jiné než po kroku, devdoc/timetravel.md).
        emu.call("step_into")
        here = point(emu)
        # A: dokončení snímku přímo (normální rychlost: prezentace snímku nezávisí na rychlosti hostitele)
        emu.call("set_speed", {"mode": "normal"})
        emu.call("run", {"frames": 1})
        img_a = emu.call("frame_hash").get("image_sha256")
        # B: zpět na totéž místo jedním krokem zpět přes celý zbytek snímku a dokončení snímku znovu
        emu.call("set_speed", {"mode": "max"})
        r = step_back(emu, point(emu)[0] - here[0])
        got = point(emu)
        if got != here:
            print(f"    11 frame {frame}: expected {here[:3]}, got {got[:3]} (hash same: {got[3] == here[3]}), "
                  f"reason {r.get('stop_reason')}, steps {r.get('steps_done')}, cost {r.get('cost')}")
        check(got == here, f"11 frame {frame}: step back returns to the same boundary in the frame")
        emu.call("set_speed", {"mode": "normal"})
        emu.call("run", {"frames": 1})
        img_b = emu.call("frame_hash").get("image_sha256")
        check(img_a == img_b, f"11 frame {frame} at {frac}: the completed frame after steps back equals the "
                              "frame without them")
    emu.call("set_speed", {"mode": "max"})
    emu.call("replay_play_stop")


def main():
    emu_test_proc.install(deadline_s=850)
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        cfg, ini = _ini(tmp, "proc")
        # jen přehrávání .mzr: osa historie (výchozí s debuggerem) vypnutá
        with open(ini, "a", encoding="utf-8") as f:
            f.write("[REPLAY]\nhistory = OFF\n")
        exe = _find_exe()
        name = sys.argv[1] if len(sys.argv) > 1 else "mz800emu"
        if len(sys.argv) > 1:
            exe = next((p for p in (_REPO_ROOT / f"{name}.exe", _REPO_ROOT / name) if p.is_file()), None)
            if exe is None:
                print(f"FAIL: binary {name} not found")
                return 1
        emu = PipeEmu(exe, cfg, ini)
        try:
            emu.call("set_speed", {"mode": "max"})
            scenarios(emu, tmp)
            if name == "mz800emu":
                image_scenario(emu, tmp)
        except TestFailure as e:
            print(f"FAIL: {e}")
            return 1
        finally:
            emu.close()
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
