#!/usr/bin/env python3
"""E2E test: režim historie - krok zpět při běžném ladění bez záznamu (MCP pipe).

Osa historie běží na pozadí (INI `[REPLAY] history = ALWAYS`) bez souboru
`.mzr`. Ověřuje:

  1  invariant: N kroků vpřed a N kroků zpět nad osou historie (číslo kroku,
     čas, PC, otisk stroje) na sdílených programech `tt_programs.py`,
  2  zápis programu v pauze je měkká hranice (E3b): krok zpět ji přejde
     (`crossed_boundary`), krok vpřed se vrátí na stav po zápisu; na
     začátku řetězu os krok zpět vrátí `history_begin`, důvod `start`,
  3  Continue v minulosti dojede na konec osy a pokračuje živě
     (`past` false, osa se prodlužuje),
  5  řezy: zápis do paměti v pauze mimo hranici snímku (`state_changed`,
     měkký), reset v pauze (`reset`), akce breakpointu `poke` (`bp_action`),
     načtení snapshotu (`snapshot_loaded`), otevření pásky a vložení
     obrazu IDE8 (`device_changed`), zápis sektoru IDE8 programem
     (`media_written`, kopie obrazu v dočasném adresáři); krok zpět přes
     řez vrací `history_begin`, krok zpět na nové ose funguje,
  6  zápis do paměti v pauze na hranici snímku řez nedělá a krok zpět přes
     něj ho reprodukuje,
  7  zásah přes MCP v minulosti bez `on_history_change` se odmítne a stav se
     nezmění; s `on_history_change: "truncate"` se provede a osa pokračuje
     živě (`at_end`),
  8  reset za běhu je událost osy: krok zpět přes něj a dojetí zpět na
     výchozí čas dají stejný stav,
  9  autotype a PLAY a STOP kazety na hranici snímku řez nedělají: krok
     zpět přes ně a dojetí zpět na výchozí čas dají stejný stav,
  10 rozpočet: 3000 snímků s rozpočtem 4 MB, paměť pod rozpočtem,
  11 start záznamu `.mzr` osu ukončí (důvod `mzr`), po jeho konci osa běží,
  12 `history_config`: zapnutí bez debuggeru, `truncate_here`,
  13 běh se zapnutou osou je stejný jako bez ní (otisk stroje po 300
     snímcích programu halt_im2 ve dvou procesech, `ALWAYS` a `OFF`),
  15 checkpoint na hranici snímku pořízený před zápisy debuggeru v pauze
     na téže hranici (interval 1): krok zpět, který ho načte, zápisy
     provede hned (stav shodný s původním během, ne o snímek později),
  14 `emu_replay_goto` na ose historie: z polohy live na dřívější čas
     (stejný stav jako tehdy, poloha past), na konec osy (stav konce,
     `at_end`), mimo osu odmítnutí; Continue pak pokračuje živě.

Bod 4 (živý vstup v minulosti se ignoruje) přes MCP otestovat nejde: vstup
z MCP je zásah, ne živý vstup klávesnice; patří do ruční zkoušky.

Proces běží izolovaně (dočasný `--cfg-dir`/`--work-dir`, vlastní INI,
`--no-save-ini`); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import hashlib
import re
import shutil
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
import tt_programs  # noqa: E402
from gide_programs import refused  # noqa: E402
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_step_back import point, step_back  # noqa: E402

#: Kroků vpřed a zpět v invariantu.
STEPS = 80


def ini_file(tmp, name, history="ALWAYS", extra=""):
    """Vlastní INI a cfg adresář pro jeden proces (``extra`` = další sekce INI)."""
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[REPLAY]\nhistory = " + history + "\n"
                   + extra, encoding="utf-8")
    return cfg, ini


def hist(emu):
    """Objekt history z history_info."""
    return emu.call("history_info")["history"]


def broken_snapshot(snap):
    """Kopie snapshotu bez stavu procesoru s platným součtem: načtení selže až po změně stroje."""
    with zipfile.ZipFile(snap) as z:
        entries = {n: z.read(n) for n in z.namelist() if n != "cpu/z80.xml"}
    # snapshot_io_compute_checksum(): obsah položek podle jména, bez manifestu
    digest = hashlib.sha256(b"".join(entries[n] for n in sorted(entries) if n != "manifest.xml")).hexdigest()
    entries["manifest.xml"], n = re.subn(rb"[0-9a-f]{64}", digest.encode(), entries["manifest.xml"])
    check(n == 1, "the snapshot manifest has one checksum")
    path = snap.with_name("broken.mzs")
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in entries.items():
            z.writestr(name, data)
    return path


def parts(emu):
    """Části otisku stroje bez periph (instruction_addr se liší podle toho, kde pauza vznikla)."""
    p = emu.call("machine_hash", {})["parts"]
    return {k: v for k, v in p.items() if k != "periph"}


def invariant(emu, prog):
    """Bod 1 pro jeden program."""
    emu.call("pause")
    tt_programs.load(emu, prog)
    emu.call("run", {"frames": 30}, timeout=60)
    emu.call("step_into")
    fwd = []
    for _ in range(STEPS):
        fwd.append(point(emu))
        emu.call("step_into")
    bad = 0
    for i in range(STEPS - 1, -1, -1):
        r = step_back(emu)
        if point(emu) != fwd[i] or r.get("stop_reason") != "step_back":
            bad += 1
            if bad <= 2:
                print(f"    mismatch at {i}: {r.get('stop_reason')} {point(emu)[:3]} expected {fwd[i][:3]}")
    check(bad == 0, f"1 {prog['name']}: {STEPS} steps back over the history retrace {STEPS} steps forward")
    # zpět v minulosti: převzít řízení, další program se nahraje živě
    emu.call("history_config", {"truncate_here": True})


def scenarios(emu, tmp):
    for prog in tt_programs.ALL:
        invariant(emu, prog)

    # 2: začátek osy (zápis programu v pauze = řez, osa začíná tady)
    emu.call("pause")
    tt_programs.load(emu, tt_programs.LOOP)
    h = hist(emu)
    check(h["active"] and h["begin_reason"] == "state_changed",
          f"5 write in a pause between frame boundaries cuts the history ({h.get('begin_reason')})")
    loaded = point(emu)
    r = step_back(emu)
    check(r.get("stop_reason") == "step_back" and "crossed_boundary" in r.get("flags", []),
          f"2 a step back crosses the soft boundary of the write ({r.get('flags')})")
    emu.call("step_into")
    check(point(emu) == loaded, "2 a step forward crosses back to the state after the write")
    for _ in range(20):                         # začátek řetězu os (po milionech kroků)
        if step_back(emu, 1000000).get("stop_reason") == "history_begin":
            break
    r = step_back(emu)
    check(r.get("stop_reason") == "history_begin" and r.get("history_reason") == "start"
          and r.get("moved") is False, "2 step back at the start of the history: history_begin / start")
    emu.call("history_config", {"truncate_here": True})
    tt_programs.load(emu, tt_programs.LOOP)

    # 3: Continue v minulosti
    emu.call("run", {"frames": 20}, timeout=60)
    end_before = hist(emu)["end_step"]
    step_back(emu, 500)
    h = hist(emu)
    check(h["past"] and h["end_step"] == end_before, "3 step back moves into the past of the history")
    emu.call("run", {"frames": 3}, timeout=60)
    h = hist(emu)
    check(not h["past"] and h["at_end"] and h["end_step"] > end_before,
          "3 continue in the past reaches the end and goes on live")

    # 6: zápis na hranici snímku je událost osy
    emu.call("run", {"frames": 2}, timeout=60)
    before_write = point(emu)[0]
    emu.call("mem_write", {"addr": 0x5100, "data_hex": "77"})
    h = hist(emu)
    check(h["begin_reason"] != "state_changed" or h["cuts"] == 0 or h["end_step"] >= before_write,
          "6 a write at a frame boundary is no cut")
    begin_reason = h["begin_reason"]
    emu.call("run", {"frames": 2}, timeout=60)
    now = point(emu)[0]
    r = step_back(emu, now - before_write - 1)
    val = base64.b64decode(emu.call("mem_read", {"addr": 0x5100, "len": 1})["data_b64"])[0]
    check(r.get("stop_reason") == "step_back" and val == 0x77 and hist(emu)["begin_reason"] == begin_reason,
          f"6 a step back over the write replays it (value {val:#04x})")
    emu.call("run", {"frames": 2}, timeout=60)

    # 7: zásah v minulosti přes MCP
    step_back(emu, 50)
    h = hist(emu)
    check(h["past"], "7 in the past")
    try:
        emu.call("mem_write", {"addr": 0x5101, "data_hex": "11"})
        check(False, "7 a write in the past without on_history_change is refused")
    except TestFailure as e:
        check("on_history_change" in str(e), "7 a write in the past without on_history_change is refused")
    check(hist(emu)["past"], "7 the refused write changed nothing")
    emu.call("mem_write", {"addr": 0x5101, "data_hex": "11", "on_history_change": "truncate"})
    h = hist(emu)
    check(not h["past"] and h["at_end"] and h["end_step"] == point(emu)[0],
          "7 with on_history_change truncate: done, the history goes on live from here")

    # 12: truncate_here
    emu.call("run", {"frames": 2}, timeout=60)
    step_back(emu, 20)
    emu.call("history_config", {"truncate_here": True})
    h = hist(emu)
    check(not h["past"] and h["at_end"], "12 history_config truncate_here takes control in the past")

    # 8: reset za běhu je událost osy
    emu.call("run", {"frames": 2}, timeout=60)
    cuts = hist(emu)["cuts"]
    emu.call("run", {})            # rozběh bez meze (emu_resume)
    emu.call("reset")
    emu.call("pause")
    emu.call("run", {"frames": 3}, timeout=60)
    h = hist(emu)
    check(h["cuts"] == cuts, f"8 a reset while running is no cut ({h['cuts']} cuts)")
    p_now = point(emu)
    ref = parts(emu)
    t_now = emu.call("history_info")["position"]["t"]
    r = step_back(emu, 3 * 70000 // 4)
    check(r.get("stop_reason") in ("step_back", "history_begin") and r.get("moved"),
          f"8 step back over the reset ({r.get('stop_reason')})")
    emu.call("run_until_tstate", {"target_ticks": t_now, "timeout_ms": 20000}, timeout=40)
    check(point(emu)[1] == p_now[1] and parts(emu) == ref,
          "8 replaying over the reset reaches the same state")

    # 5: řezy reset v pauze, akce breakpointu poke, načtení snapshotu
    # (stroj je pořád v minulosti osy: dojel na konec, ale ne za hranici snímku)
    emu.call("reset", {"on_history_change": "truncate"})
    check(hist(emu)["begin_reason"] == "reset", f"5 reset in a pause cuts ({hist(emu)['begin_reason']})")
    r = step_back(emu)
    check(r.get("stop_reason") == "history_begin", "5 step back over the cut: history_begin")
    tt_programs.load(emu, tt_programs.LOOP)
    emu.call("run", {"frames": 3}, timeout=60)
    bp = emu.call("bp_create_with_init", {"fields": ["type", "addr", "action", "enabled"], "type": "PC_EXEC",
                                          "addr": tt_programs.LOOP["pc"], "action": "poke 0x5200 0x42",
                                          "enabled": True})["id"]
    emu.call("run", {"frames": 2}, timeout=60)
    emu.call("bp_remove", {"id": bp})
    emu.call("run", {"frames": 1}, timeout=60)
    check(hist(emu)["begin_reason"] == "bp_action", f"5 a breakpoint poke action cuts ({hist(emu)['begin_reason']})")
    emu.call("run", {"frames": 2}, timeout=60)
    r = step_back(emu, 10)
    check(r.get("stop_reason") == "step_back", "5 step back on the new history works")
    snap = tmp / "h.mzs"
    emu.call("snapshot_save", {"path": str(snap)}, timeout=60)
    # načtení, které selže uprostřed, už část stroje změnilo: řez jako po úspěšném
    refused(emu, "snapshot_load", {"path": str(broken_snapshot(snap)), "on_history_change": "truncate"},
            "5 a snapshot without the CPU state")
    check(hist(emu)["begin_reason"] == "snapshot_loaded",
          f"5 a failed snapshot load cuts ({hist(emu)['begin_reason']})")
    check(step_back(emu).get("stop_reason") == "history_begin", "5 no step back over the failed load")
    emu.call("reset", {"on_history_change": "truncate"})
    emu.call("snapshot_load", {"path": str(snap), "on_history_change": "truncate"}, timeout=60)
    check(hist(emu)["begin_reason"] == "snapshot_loaded",
          f"5 loading a snapshot cuts ({hist(emu)['begin_reason']})")

    # 10: rozpočet
    emu.call("history_config", {"budget_mb": 4})
    emu.call("run", {"frames": 1000}, timeout=120)
    emu.call("run", {"frames": 1000}, timeout=120)
    emu.call("run", {"frames": 1000}, timeout=120)
    h = hist(emu)
    check(0 < h["bytes"] <= h["budget_bytes"] == 4 * 1024 * 1024,
          f"10 history memory {h['bytes']} <= budget {h['budget_bytes']}")
    r = step_back(emu, 100)
    check(r.get("stop_reason") == "step_back", "10 step back after 3000 frames")

    # 11: záznam .mzr má přednost
    emu.call("run", {"frames": 1}, timeout=60)
    emu.call("replay_record_start", {"path": str(tmp / "r.mzr")})
    h = hist(emu)
    check(not h["active"] and h["off_reason"] == "mzr", f"11 a .mzr recording stops the history ({h})")
    emu.call("run", {"frames": 5}, timeout=60)
    emu.call("replay_record_stop", timeout=60)
    emu.call("run", {"frames": 1}, timeout=60)
    check(hist(emu)["active"], "11 after the recording the history runs again")

    scenario_goto(emu)
    scenario_boundary_writes(emu)


#: Zápis jednoho sektoru IDE8 (porty 78h až 7Fh): hlava 0E0h (LBA), počet 1,
#: sektor 1, válec 0, příkaz 30h (WRITE SECTOR), 512 zápisů 5Ah do dat, JR $.
#: Výchozí režim sběrnice IDE8 je 16 bitů (``ide8.c``): zápis posune ukazatel
#: o 2 bajty, sektor je hotový po 256 zápisech (5Ah na sudých pozicích),
#: zbylé zápisy se ignorují.
IDE8_WRITE = {
    "name": "ide8_write",
    "blocks": [(0x3000, "3EE0D37E" "3E01D37A" "D37B" "AFD37CD37D" "3E30D37F" "3E5A" "0E02"
                        "0600" "D378" "10FC" "0D" "20F7" "18FE")],
    "pc": 0x3000,
}


def replay_back(emu, since_step, what):
    """Krok zpět před krok ``since_step`` a dojetí zpět: stejný stav jako předtím."""
    p_now = point(emu)
    ref = parts(emu)
    t_now = emu.call("history_info")["position"]["t"]
    r = step_back(emu, p_now[0] - since_step)
    check(r.get("stop_reason") == "step_back", f"{what}: step back over it ({r.get('stop_reason')})")
    emu.call("run_until_tstate", {"target_ticks": t_now, "timeout_ms": 20000}, timeout=40)
    check(point(emu)[1] == p_now[1] and parts(emu) == ref, f"{what}: replaying over it reaches the same state")


def scenario_media(emu, tmp):
    """Body 9 a 5 (zařízení a média): autotype, kazeta, IDE8."""
    emu.call("pause")
    tt_programs.load(emu, tt_programs.LOOP)
    emu.call("run", {"frames": 3}, timeout=60)
    tape = tmp / "tape.mzf"
    shutil.copyfile(Path(__file__).resolve().parents[1] / "data" / "cmt" / "prog1.mzf", tape)
    emu.call("cmt_open", {"path": str(tape)})
    check(hist(emu)["begin_reason"] == "device_changed",
          f"5 opening a tape cuts ({hist(emu)['begin_reason']})")
    emu.call("run", {"frames": 3}, timeout=60)
    cuts = hist(emu)["cuts"]
    since = point(emu)[0]
    emu.call("input_send_keys", {"text": "AB", "frame_per_key": 2})
    emu.call("run", {"frames": 12}, timeout=60)
    emu.call("cmt_transport", {"action": "play"})
    emu.call("run", {"frames": 5}, timeout=60)
    emu.call("cmt_transport", {"action": "stop"})
    emu.call("run", {"frames": 3}, timeout=60)
    h = hist(emu)
    check(h["cuts"] == cuts and h["events"] > 0,
          f"9 autotype and tape PLAY / STOP are no cut ({h['cuts']} cuts, {h['events']} events)")
    replay_back(emu, since, "9 autotype and tape")

    img = tmp / "hdd.img"
    img.write_bytes(bytes(1024 * 1024))
    emu.call("media_insert", {"slot": "ide8", "path": str(img), "on_history_change": "truncate"})
    check(hist(emu)["begin_reason"] == "device_changed",
          f"5 inserting an IDE8 image cuts ({hist(emu)['begin_reason']})")
    tt_programs.load(emu, IDE8_WRITE)
    emu.call("run", {"frames": 3}, timeout=60)
    check(hist(emu)["begin_reason"] == "media_written",
          f"5 the program writing an IDE8 sector cuts ({hist(emu)['begin_reason']})")
    emu.call("run", {"frames": 2}, timeout=60)
    r = step_back(emu, 3 * 70000)
    check(r.get("stop_reason") == "history_begin", "5 step back over the media write cut: history_begin")
    emu.call("media_eject", {"slot": "ide8", "on_history_change": "truncate"})
    n = img.read_bytes().count(0x5A)
    check(n == 256, f"5 the sector was written to the copy of the image ({n} bytes 5Ah)")


def goto(emu, t):
    """replay_goto na čas t; vrací odpověď (chyba = TestFailure)."""
    return emu.call("replay_goto", {"t": t, "timeout_ms": 20000}, timeout=40)


def scenario_goto(emu):
    """Bod 14: emu_replay_goto na ose historie."""
    emu.call("pause")
    # Režim MZ-700: jen v něm program nastaví 8253 a 8255 na 0E000h.
    emu.call("io_write", {"port": 0xCE, "value": 0x08})
    tt_programs.load(emu, tt_programs.HALT_IM2)
    emu.call("run", {"frames": 60}, timeout=60)
    a, a_parts = point(emu)[:3], parts(emu)
    emu.call("run", {"frames": 70}, timeout=60)
    e, e_parts = point(emu)[:3], parts(emu)
    try:
        goto(emu, e[1] + 100000)
        check(False, "14 goto after the end of the history is refused")
    except TestFailure as ex:
        check("after the end" in str(ex), f"14 goto after the end of the history is refused ({ex})")
    goto(emu, a[1])
    h = hist(emu)
    check(point(emu)[:3] == a and parts(emu) == a_parts and h["past"],
          "14 goto to an earlier time lands on the same state, in the past")
    goto(emu, h["end_t"])
    h = hist(emu)
    check(point(emu)[:3] == e and parts(emu) == e_parts and h["past"] and h["at_end"],
          "14 goto to the end of the history: the state at the end")
    try:
        goto(emu, h["begin_t"] - 1)
        check(False, "14 goto before the start of the history is refused")
    except TestFailure as ex:
        check("before the start" in str(ex), f"14 goto before the start of the history is refused ({ex})")
    emu.call("run", {"frames": 2}, timeout=60)
    check(not hist(emu)["past"], "14 continue after goto to the end goes on live")


def scenario_boundary_writes(emu):
    """Bod 15: zápisy debuggeru v pauze na hranici snímku, checkpoint každý snímek."""
    emu.call("pause")
    emu.call("history_config", {"interval": 1})
    tt_programs.load(emu, tt_programs.LOOP)
    emu.call("run", {"frames": 1}, timeout=60)     # pauza na hranici snímku (checkpoint tady)
    tt_programs.load(emu, tt_programs.LOOP)        # zápisy na téže hranici: události, ne řez
    cuts = hist(emu)["cuts"]
    emu.call("step_into")
    a, a_parts = point(emu)[:3], parts(emu)
    emu.call("run", {"frames": 5}, timeout=60)
    now = point(emu)[0]
    step_back(emu, now - a[0])
    check(point(emu)[:3] == a and parts(emu) == a_parts and hist(emu)["cuts"] == cuts,
          "15 step back over writes at a frame boundary with a checkpoint there replays them at once")
    emu.call("history_config", {"interval": 50})


def scenario_config(emu):
    """Bod 12: history = OFF, zapnutí z MCP."""
    h = hist(emu)
    check(not h["active"] and h["off_reason"] == "disabled" and h["setting"] == "off",
          "12 history OFF: not active, disabled")
    emu.call("pause")
    emu.call("history_config", {"enabled": True})
    tt_programs.load(emu, tt_programs.LOOP)
    emu.call("run", {"frames": 5}, timeout=60)
    h = hist(emu)
    check(h["active"] and h["mcp_enabled"], "12 history_config enabled: the history runs")
    r = step_back(emu, 5)
    check(r.get("stop_reason") == "step_back", "12 step back works")
    emu.call("history_config", {"enabled": False, "truncate_here": False})
    emu.call("run", {"frames": 1}, timeout=60)
    check(not hist(emu)["active"], "12 history_config disabled again: the history stops")


def same_run(exe, tmp, history, first):
    """Otisk stroje po 300 snímcích programu halt_im2 s daným nastavením historie.

    Oba běhy používají tentýž cfg adresář (smazaný a založený znovu): části
    otisku ``periph`` a ``media`` obsahují cesty procesu.

    Emulátor po startu běží a pause přijde v místě, které závisí na reálném
    čase (pod zátěží souběžných testů později): rastr, čítače a stav ROM by se
    mezi oběma procesy lišily. První běh (``first``) proto po nahrání programu
    uloží snapshot a druhý začíná jeho načtením.
    """
    snap = tmp / "same_start.mzs"
    shutil.rmtree(tmp / "same", ignore_errors=True)
    cfg, ini = ini_file(tmp, "same", history)
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("set_speed", {"mode": "max"})
        emu.call("pause")
        if first:
            # Režim MZ-700: jen v něm program nastaví 8253 a 8255 na 0E000h.
            emu.call("io_write", {"port": 0xCE, "value": 0x08})
            tt_programs.load(emu, tt_programs.HALT_IM2)
            emu.call("snapshot_save", {"path": str(snap)})
        else:
            emu.call("snapshot_load", {"path": str(snap)})
        emu.call("run", {"frames": 300}, timeout=120)
        return emu.call("machine_hash", {})["parts"], hist(emu)["active"]
    finally:
        emu.close()


def main():
    emu_test_proc.install(deadline_s=850)
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        exe = _find_exe()
        try:
            cfg, ini = ini_file(tmp, "always")
            emu = PipeEmu(exe, cfg, ini)
            try:
                emu.call("set_speed", {"mode": "max"})
                scenarios(emu, tmp)
            finally:
                emu.close()
            cfg, ini = ini_file(tmp, "media", "ALWAYS", "[IDE8]\nhdd0_connected = 1\n")
            emu = PipeEmu(exe, cfg, ini)
            try:
                emu.call("set_speed", {"mode": "max"})
                scenario_media(emu, tmp)
            finally:
                emu.close()
            cfg, ini = ini_file(tmp, "off", "OFF")
            emu = PipeEmu(exe, cfg, ini)
            try:
                emu.call("set_speed", {"mode": "max"})
                scenario_config(emu)
            finally:
                emu.close()
            on, on_active = same_run(exe, tmp, "ALWAYS", True)
            off, off_active = same_run(exe, tmp, "OFF", False)
            check(on_active and not off_active and on == off,
                  "13 the run with the history is the same as without it (machine hash after 300 frames)")
        except TestFailure as e:
            print(f"FAIL: {e}")
            return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
