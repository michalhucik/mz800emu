#!/usr/bin/env python3
"""E2E test: disky karty GIDE přes snapshot, záznam vstupů a historii kroků zpět (mz800emu).

Čísla navazují na test_gide.py:

  10  snapshot uživatele: tentýž disk pokračuje, vyměněný obraz a jiný disk
      zůstanou odpojené a beze změny, snapshot bez karty ji odpojí; v INI po
      ukončení zůstane volba uživatele, výslovné odpojení po něm se uloží,
  11  záznam a přehrání v jiném profilu: otisky stejné po celou dobu, původní
      obraz i disk toho profilu beze změny,
  12  návrat přehrávání před zápis na disk: stejný otisk i obsah disku jako
      poprvé; v historii živého běhu je zápis na disk řezem,
  13  po konci přehrávání (Stop za běhu, konec záznamu a pokračování z pauzy)
      zapisuje program dál, disk uživatele je ale chráněný proti zápisu:
      soubor i INI beze změny, ochranu zruší až ``media_insert`` (reset ověřuje
      test_replay_end_media.py),
  14  při záznamu a přehrávání se zásahy do karty odmítnou a nic nezmění,
  15  zásahy přes MCP končí osu historie: krok zpět nevrátí rozdělaný zápis
      nad nově vložený disk,
  16  program píše na master a čte slave: dva soubory se stejným obsahem se
      přehrají bez rozdílu, tentýž soubor v obou slotech záznam odmítne,
      dokud nejsou oba disky jen pro čtení,
  17  přehrání záznamu bez karty odpojí připojenou kartu a výsledek to řekne;
      emu_periph_attach ji vrátí i s diskem, podruhé není co hlásit.

Každý proces běží izolovaně (dočasný ``--cfg-dir``, vlastní INI), obrazy jsou
v dočasném adresáři; zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import base64
import os
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from gide_programs import (  # noqa: E402
    CMD_READ, CMD_WRITE, COUNTER, LBA0, LBA1, RBUF, ST_READY, WBUF, image_bytes, image_sector, make_image,
    mem_read, mem_write, prog_split, prog_writer, put, read_ports, read_sector, refused, run_prog, run_rest,
    sector, setting, slot, start_prog, write_sector)
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402
from test_history import hist, replay_back  # noqa: E402
from test_replay_media import _ini_values, sha  # noqa: E402
from test_step_back import point, step_back  # noqa: E402

#: Délka záznamů ve snímcích.
FRAMES = 60
#: Nejdelší čekání na konec přehrávání [ms].
WAIT_MS = 20000
#: Klíče INI karty.
KEYS = [("GIDE", k) for k in ("connected", "base", "hdd0_filepath", "hdd0_readonly", "hdd1_filepath",
                              "hdd1_readonly")]


def profile(tmp, name, gide="", history="OFF"):
    """Nový profil: adresář a INI s obsahem sekce [GIDE]; vrátí (cfg, ini)."""
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[REPLAY]\nhistory = " + history + "\n[GIDE]\n" + gide,
                   encoding="utf-8")
    return cfg, ini


def with_disk(path):
    """Sekce [GIDE] připojené karty s diskem ``path``."""
    return f"connected = 1\nhdd0_filepath = {path.as_posix()}\n"


def start(exe, prof, save_ini=False):
    """Spustí emulátor v pauze a na plnou rychlost."""
    emu = PipeEmu(exe, *prof, save_ini=save_ini)
    emu.call("set_speed", {"mode": "max"})
    emu.call("run", {"frames": 3})
    emu.call("pause")
    return emu


def saved(ini):
    """Klíče karty v INI po ukončení (cesta s dopřednými lomítky)."""
    return tuple(v.replace("\\", "/") if v else v for v in _ini_values(ini, KEYS))


def wait_until(cond, what, limit=20.0):
    """Čeká na podmínku; po ``limit`` sekundách test selže."""
    end = time.time() + limit
    while not cond():
        if time.time() > end:
            raise TestFailure(f"timeout: {what}")
        time.sleep(0.02)


def counter(emu):
    """Kolikátý průchod programu prog_writer() běží (mod 256)."""
    return mem_read(emu, COUNTER, 1)[0]


# ---- 10: snapshot -----------------------------------------------------------

def t10_snapshot(exe, d):
    """Snapshot uživatele a INI po ukončení."""
    a, b = make_image(d / "s_a.img", 1), make_image(d / "s_b.img", 2)
    big = make_image(d / "s_větší disk.img", 3, 2016)
    no_card, card = str(d / "no_card.mzs"), str(d / "card.mzs")
    prof = profile(d, "snap")
    emu = start(exe, prof, save_ini=True)
    try:
        emu.call("snapshot_save", {"path": no_card})
        emu.call("periph_attach", {"kind": "gide"})
        # dočasné obrazy vznikají v adresáři testu: bez toho by kontrola v refuse_all() nic nehlídala
        emu.call("media_insert", {"slot": "gide0", "bytes_b64": base64.b64encode(image_bytes(9)).decode()})
        check(len(b64_temps(Path(os.environ["TEMP"]))) == 1, "14 a temporary image is in the test's own directory")
        emu.call("media_insert", {"slot": "gide0", "path": str(a)})
        run_prog(emu, prog_split(0x80, 4, CMD_READ, 100))
        emu.call("snapshot_save", {"path": card})

        read_sector(emu, 0x80, LBA0, 9)
        emu.call("snapshot_load", {"path": card})
        st, _ = run_rest(emu)
        check(slot(emu, "gide0")["inserted"] and st == ST_READY and mem_read(emu, RBUF, 512) == sector(1, 4),
              "10 the same disk: the transfer goes on from the snapshot")

        for other, what in ((b, "another image"), (big, "a disk of another size")):
            emu.call("media_insert", {"slot": "gide0", "path": str(other)})
            before = sha(other)
            emu.call("snapshot_load", {"path": card})
            s = slot(emu, "gide0")
            check(not s["inserted"] and Path(s["path"]) == other, f"10 {what}: not inserted, the path stays ({s})")
            write_sector(emu, 0x80, LBA0, 5, b"\x77" * 512)
            check(sha(other) == before, f"10 {what}: the program cannot write to it")
            emu.call("media_insert", {"slot": "gide0", "path": str(other)})
            st, _ = write_sector(emu, 0x80, LBA0, 5, b"\x77" * 512)
            check(slot(emu, "gide0")["inserted"] and st == ST_READY and image_sector(other, 5) == b"\x77" * 512,
                  f"10 {what}: inserting the same path again attaches it")

        emu.call("snapshot_load", {"path": no_card})
        check(read_ports(emu, 0x8F)[0] == 0x8F and setting(emu, "connected")[1] == "false"
              and not slot(emu, "gide0")["inserted"], "10 a snapshot without the card disconnects it")
        check(Path(slot(emu, "gide0")["path"]) == big, "10 the path of the disk stays")
    finally:
        emu.close()
    got = saved(prof[1])
    # base je v INI šestnáctkově s předponou 0x
    check(got[0] == "1" and int(got[1], 0) == 0x80 and got[2] == big.as_posix() and got[3] == "0",
          f"10 the INI keeps the user's card and disk ({got})")

    emu = start(exe, prof, save_ini=True)
    try:
        check(slot(emu, "gide0")["inserted"], "10 the next start opens the disk from the INI")
        emu.call("snapshot_load", {"path": no_card})
        r = emu.call("periph_detach", {"kind": "gide"})
        check(r.get("changed") is False and setting(emu, "connected")[1] == "false",
              "10 detaching a card disconnected by the snapshot changes nothing now")
    finally:
        emu.close()
    check(saved(prof[1])[0] == "0", f"10 but the user's choice goes to the INI ({saved(prof[1])})")

    emu = start(exe, prof, save_ini=True)
    try:
        emu.call("periph_attach", {"kind": "gide"})
        emu.call("snapshot_load", {"path": no_card})
        check(emu.call("periph_attach", {"kind": "gide"}).get("changed") is True
              and slot(emu, "gide0")["inserted"], "10 attaching after the snapshot opens the disk from the INI")
        emu.call("snapshot_load", {"path": no_card})
        put(emu, "connected", "0")
        put(emu, "base", "90")
        check(setting(emu, "connected") == ("false", "false"), "10 GIDE/connected = 0 after the snapshot")
    finally:
        emu.close()
    got = saved(prof[1])
    check(got[0] == "0" and int(got[1], 0) == 0x90, f"10 settings_set after a snapshot goes to the INI ({got})")

    # karta je v INI odpojená na 90h, připojí ji snapshot na 80h; potvrzení uživatele se týká jen připojení
    emu = start(exe, prof, save_ini=True)
    try:
        emu.call("snapshot_load", {"path": card})
        check(setting(emu, "connected")[1] == "true" and setting(emu, "base")[1] == "0x80",
              "10 a snapshot with the card connects it on its own port base")
        check(emu.call("periph_attach", {"kind": "gide"}).get("changed") is False, "10 the card is already connected")
    finally:
        emu.close()
    got = saved(prof[1])
    check(got[0] == "1" and int(got[1], 0) == 0x90, f"10 the INI: connected by the user, the user's port base ({got})")


# ---- 11 až 14: záznam vstupů ------------------------------------------------

def make_record(exe, d):
    """Záznam programu, který pořád zapisuje sektor 5 disku A; vrátí (záznam, obraz A)."""
    home = d / "rec_home"
    home.mkdir()
    a = make_image(home / "a.img", 4)
    rec = d / "writer.mzr"
    emu = start(exe, profile(d, "rec", with_disk(a)))
    try:
        mem_write(emu, WBUF, sector(0x33, 0))
        start_prog(emu, prog_writer(0x80, 5))
        emu.call("replay_record_start", {"path": str(rec), "hash_interval": 1})
        refuse_all(emu, a, "14 recording", "record")
        emu.call("run", {"frames": FRAMES}, timeout=60)
        st = emu.call("replay_record_stop", timeout=60)
        check(st.get("outcome") == "recorded", f"11 recording saved ({st.get('outcome')})")
        n = counter(emu)  # záznam končí kdekoli v průchodu, poslední zápis může být ten předchozí
        check(n > 5 and image_sector(a, 5)[0] in (n, n - 1), "11 the recorded program wrote to the disk")
    finally:
        emu.close()
    return rec, a


def b64_temps(emu_tmp):
    """Dočasné soubory obrazů z ``bytes_b64`` (předpona MCP_DISPATCH_TEMP_PREFIX v dispatch.h)."""
    return sorted(p.name for p in emu_tmp.glob("mcp-media-*"))


def refuse_all(emu, path, what, text):
    """Bod 14: všechny zásahy do karty se odmítnou, nic nezmění a nenechají dočasný soubor."""
    temps = Path(os.environ["TEMP"])
    raw = base64.b64encode(image_bytes(9)).decode()
    before = (emu.call("media_state")["slots"], [setting(emu, k) for _, k in KEYS])
    for cmd, data in (
            ("periph_attach", {"kind": "gide"}), ("periph_detach", {"kind": "gide"}),
            ("media_insert", {"slot": "gide0", "path": str(path)}), ("media_insert", {"slot": "gide1", "path": str(path)}),
            ("media_insert", {"slot": "gide0", "bytes_b64": raw}), ("media_insert", {"slot": "gide1", "bytes_b64": raw}),
            ("media_eject", {"slot": "gide0"}),
            ("settings_set", {"key": "GIDE/connected", "value": "0"}), ("settings_set", {"key": "GIDE/base", "value": "90"}),
            ("settings_set", {"key": "GIDE/hdd0_filepath", "value": ""}),
            ("settings_set", {"key": "GIDE/hdd1_filepath", "value": str(path)}),
            ("settings_set", {"key": "GIDE/hdd0_readonly", "value": "1"}),
            ("settings_set", {"key": "GIDE/hdd1_readonly", "value": "1"})):
        refused(emu, cmd, data, f"{what}: {cmd} {data.get('key') or data.get('slot') or data['kind']}", text)
    after = (emu.call("media_state")["slots"], [setting(emu, k) for _, k in KEYS])
    check(after == before, f"{what}: nothing changed")
    check(b64_temps(temps) == [], f"{what}: no temporary image is left ({b64_temps(temps)})")


def play_to_end(emu, rec, what):
    """Přehraje záznam do konce; otisk se porovnává v každém snímku."""
    run = emu.call("get_state")["run_seq"] + 1
    emu.call("replay_play", {"path": str(rec)})
    w = emu.call("wait_stop", {"run_seq": run, "timeout_ms": WAIT_MS}, timeout=40)
    st = emu.call("replay_status")
    check((w.get("record") or {}).get("reason") == "replay_end" and st.get("outcome") == "ended"
          and st.get("outcome_frame") == FRAMES and st.get("deviated") is False and not st.get("desync_parts"),
          f"{what}: the same hashes to the end ({st.get('outcome')}: {st.get('outcome_message')})")


def t11_play_elsewhere(exe, d, rec, a):
    """Přehrání v jiném profilu, bez karty i s vlastním diskem; vrátí vlastní disk."""
    b = make_image(d / "own.img", 5)
    before = (sha(a), sha(b))
    for name, lines in (("bare", ""), ("owndisk", with_disk(b))):
        emu = start(exe, profile(d, name, lines))
        try:
            play_to_end(emu, rec, f"11 {name}")
        finally:
            emu.close()
        check((sha(a), sha(b)) == before, f"11 {name}: the recorded image and the own disk are unchanged")
    return b


def state_and_disk(emu):
    """Otisk stroje a SHA-256 otevřeného obrazu (při přehrávání dočasná kopie).

    Část ``media`` se vynechává: obsahuje počítadlo zápisů procesu, které se
    s návratem zpět nevrací (machine_hash.c).
    """
    p = emu.call("machine_hash", {})["parts"]
    return {k: v for k, v in p.items() if k != "media"}, sha(Path(slot(emu, "gide0")["path"]))


def goto(emu, frame):
    """Přehrávání na začátek snímku ``frame``."""
    r = emu.call("replay_goto", {"frame": frame, "frame_ticks": 0, "timeout_ms": WAIT_MS}, timeout=40)
    check(r.get("reached") is True, f"12 playback reached frame {frame}")


def t12_rewind(exe, d, rec, a):
    """Návrat v přehrávání a odmítnuté zásahy (bod 14)."""
    emu = start(exe, profile(d, "rewind"))
    try:
        emu.call("replay_play", {"path": str(rec), "pause_after_load": True, "checkpoint_interval": 10,
                                 "checkpoint_count": 10})
        # replay_goto bere číslo snímku od startu stroje, záznam začal podle zátěže počítače kdekoli
        begin = emu.call("get_periph_gdg")["total_screens"]
        refuse_all(emu, a, "14 playback", "replay")
        goto(emu, begin + 10)
        early = state_and_disk(emu)
        goto(emu, begin + 35)
        late = state_and_disk(emu)
        check(early[1] != late[1], "12 the disk content differs between the two frames")
        st = emu.call("replay_rewind")
        if "run_seq" in st:
            emu.call("wait_stop", {"run_seq": st["run_seq"], "timeout_ms": WAIT_MS}, timeout=40)
        goto(emu, begin + 10)
        check(state_and_disk(emu) == early, "12 back before the disk write: the same machine and disk")
        goto(emu, begin + 35)
        check(state_and_disk(emu) == late, "12 the second pass gives the same machine and disk")
        check(emu.call("replay_status").get("deviated") is False, "14 the refused commands did not deviate the playback")
        emu.call("replay_play_stop")
    finally:
        emu.close()


def user_disk_safe(emu, b, before, what):
    """Bod 13: program po konci přehrávání zapisuje dál, disk uživatele se nezmění."""
    n = counter(emu)
    emu.call("run", {"frames": 5})
    emu.call("pause")
    check(counter(emu) != n, f"13 {what}: the program goes on writing")
    check(sha(b) == before, f"13 {what}: the user's disk is unchanged")
    s = slot(emu, "gide0")
    check(s["inserted"] and s["path"] == b.as_posix() and s["ro"] is True and s["ro_until_reset"] is True
          and s["ro_requested"] is False, f"13 {what}: media_state ({s})")


def t13_end(exe, d, rec, b):
    """Konec přehrávání nad profilem se zapisovatelným diskem B."""
    prof = profile(d, "end", with_disk(b))
    ref = start(exe, prof, save_ini=True)
    ref.close()
    want, before = saved(prof[1]), sha(b)
    emu = start(exe, prof, save_ini=True)
    try:
        emu.call("set_speed", {"mode": "normal"})
        emu.call("replay_play", {"path": str(rec)})
        wait_until(lambda: emu.call("replay_status").get("frame", 0) >= 5, "playback runs")
        emu.call("replay_play_stop")
        n = counter(emu)
        wait_until(lambda: counter(emu) != n, "the program runs after Stop")
        check(sha(b) == before, "13 Stop while running: the program writes, the user's disk is unchanged")
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        user_disk_safe(emu, b, before, "Stop while running")
        emu.call("media_insert", {"slot": "gide0", "path": b.as_posix()})
        emu.call("run", {"frames": 5})
        check(slot(emu, "gide0")["inserted"] and sha(b) != before and image_sector(b, 5)[1:] == sector(0x33, 0)[1:],
              "13 media_insert of the same path: the write goes through")

        before = sha(b)
        play_to_end(emu, rec, "13")
        check(sha(b) == before, "13 the playback itself did not touch the user's disk")
        user_disk_safe(emu, b, before, "resumed after the end")
    finally:
        emu.close()
    check(saved(prof[1]) == want and want[2] == b.as_posix(), f"13 the INI is unchanged ({saved(prof[1])})")


# ---- 16: jeden soubor v obou slotech ----------------------------------------

def record_both(emu, rec, what):
    """Nahraje program, který píše sektor 5 masteru a čte ho ze slave, a hned ho přehraje."""
    mem_write(emu, WBUF, sector(0x33, 0))
    start_prog(emu, prog_writer(0x80, 5, LBA1))
    emu.call("replay_record_start", {"path": str(rec), "hash_interval": 1})
    emu.call("run", {"frames": FRAMES}, timeout=60)
    st = emu.call("replay_record_stop", timeout=60)
    check(st.get("outcome") == "recorded", f"16 {what}: recording saved ({st.get('outcome')})")
    play_to_end(emu, rec, f"16 {what}")


def t16_same_file(exe, d):
    """Záznam se dvěma disky: různé soubory, tentýž soubor, tentýž soubor jen pro čtení."""
    home = d / "same"
    home.mkdir()
    a, b = make_image(home / "a.img", 8), make_image(home / "b.img", 8)
    both = with_disk(a) + "hdd1_filepath = {}\nhdd1_readonly = {}\n"
    emu = start(exe, profile(d, "two", both.format(b.as_posix(), 1)))
    try:
        record_both(emu, home / "two.mzr", "two files with the same contents")
        check(sha(a) != sha(b), "16 two files: the recorded program wrote to the master only")
    finally:
        emu.close()

    for name, ro in (("same_ro", 1), ("same_auto", 0)):
        emu = start(exe, profile(d, name, both.format(a.as_posix(), ro)))
        try:
            s = slot(emu, "gide1")
            check(s["ro"] is True and s["ro_requested"] is (ro == 1), f"16 {name}: the slave is read-only ({s})")
            start_prog(emu, prog_writer(0x80, 5, LBA1))
            before, rec = emu.call("machine_hash", {})["parts"], home / f"{name}.mzr"
            refused(emu, "replay_record_start", {"path": str(rec), "hash_interval": 1},
                    f"16 {name}: one file in both slots", "GIDE disks 0 and 1 use the same image file")
            check(emu.call("machine_hash", {})["parts"] == before and not rec.exists(),
                  f"16 {name}: the refused start changed nothing")
            n = counter(emu)
            emu.call("run", {"frames": 3})
            check(counter(emu) != n and mem_read(emu, RBUF, 1)[0] in (counter(emu), counter(emu) - 1),
                  f"16 {name}: without a recording the slave reads what the master wrote")
            emu.call("pause")
            put(emu, "hdd0_readonly", "1")
            put(emu, "hdd1_readonly", "1")
            record_both(emu, rec, f"{name}, both disks read-only")
        finally:
            emu.close()


# ---- 17: záznam bez karty -----------------------------------------------------

CARD_GONE = "the replay disconnected the GIDE card"


def t17_without_card(exe, d):
    """Záznam pořízený bez karty, přehraný s kartou a diskem."""
    img, rec = make_image(d / "nocard.img", 3), d / "nocard.mzr"
    emu = start(exe, profile(d, "nocard", ""))
    try:
        emu.call("replay_record_start", {"path": str(rec), "hash_interval": 1})
        emu.call("run", {"frames": FRAMES}, timeout=60)
        emu.call("replay_record_stop", timeout=60)
        play_to_end(emu, rec, "17 no card")
        msg = emu.call("replay_status")["outcome_message"]
        check("GIDE" not in msg, f"17 no card: nothing to report ({msg})")
    finally:
        emu.close()
    emu = start(exe, profile(d, "hascard", with_disk(img)))
    try:
        play_to_end(emu, rec, "17 connected card")
        msg = emu.call("replay_status")["outcome_message"]
        check(CARD_GONE in msg and "write-protected" not in msg, f"17 connected card: reported ({msg})")
        emu.call("periph_attach", {"kind": "gide"})
        s = slot(emu, "gide0")
        check(s["inserted"] is True and Path(s["path"]) == img, f"17 the connected card has its disk again ({s})")
    finally:
        emu.close()


# ---- 12 a 15: historie živého běhu ------------------------------------------

def t15_history(exe, d):
    """Řezy osy historie: zápis programu a zásahy přes MCP."""
    a, b = make_image(d / "h_a.img", 6), make_image(d / "h_b.img", 7)
    emu = start(exe, profile(d, "hist", with_disk(a), history="ALWAYS"))
    try:
        # krok zpět přes čtení sektoru: karta je součástí stavu
        start_prog(emu, prog_split(0x80, 4, CMD_READ, 100))
        since = point(emu)[0]
        emu.call("run", {"frames": 2})
        replay_back(emu, since, "12 reading a sector")
        emu.call("history_config", {"truncate_here": True})  # zpátky z minulosti do živého běhu

        write_sector(emu, 0x80, LBA0, 5, b"\x55" * 512)
        check(image_sector(a, 5) == b"\x55" * 512 and hist(emu)["begin_reason"] == "media_written",
              f"12 the program's disk write cuts the history ({hist(emu)['begin_reason']})")
        emu.call("run", {"frames": 2})
        check(step_back(emu, 3 * 70000).get("stop_reason") == "history_begin", "12 no step back over the disk write")
        emu.call("history_config", {"truncate_here": True})

        # rozdělaný zápis, výměna disku, krok zpět co nejdál, dokončení zápisu
        mem_write(emu, WBUF, b"\xEE" * 512)
        run_prog(emu, prog_split(0x80, 6, CMD_WRITE, 100))
        check(image_sector(a, 6) == sector(6, 6), "15 the sector write is pending")
        emu.call("media_insert", {"slot": "gide0", "path": str(b)})
        check(hist(emu)["begin_reason"] == "device_changed", "15 inserting a disk cuts the history")
        before = (sha(a), sha(b))
        emu.call("run", {"frames": 1})
        r = step_back(emu, 3 * 70000)
        check(r.get("stop_reason") == "history_begin", f"15 the step back ends at the new disk ({r.get('stop_reason')})")
        emu.call("history_config", {"truncate_here": True})
        run_rest(emu)
        check((sha(a), sha(b)) == before, "15 the pending write reached neither the new disk nor the old one")

        for cmd, data, want in (
                ("media_eject", {"slot": "gide0"}, "device_changed"),
                ("periph_detach", {"kind": "gide"}, "device_changed"),
                ("periph_attach", {"kind": "gide"}, "device_changed"),
                ("settings_set", {"key": "GIDE/base", "value": "90"}, "settings_changed"),
                ("settings_set", {"key": "GIDE/hdd0_filepath", "value": str(b)}, "settings_changed")):
            emu.call("run", {"frames": 1})
            cuts = hist(emu)["cuts"]
            emu.call(cmd, data)
            h = hist(emu)
            check(h["cuts"] > cuts and h["begin_reason"] == want, f"15 {cmd} {data} cuts ({h['begin_reason']})")

        # obraz se pod rukama zkrátil: volba platí, disk se zavře a osa končí i při chybě
        with open(b, "r+b") as f:
            f.truncate(512)
        emu.call("run", {"frames": 1})
        cuts = hist(emu)["cuts"]
        refused(emu, "settings_set", {"key": "GIDE/hdd0_readonly", "value": "1"}, "15 read-only of a broken image", "size")
        h, s = hist(emu), slot(emu, "gide0")
        check(h["cuts"] > cuts and h["begin_reason"] == "device_changed" and not s["inserted"] and s["ro_requested"],
              f"15 the closed disk cuts the history also with an error ({h['begin_reason']}, {s})")
    finally:
        emu.close()


def main():
    """Spustí scénáře, každý ve vlastním procesu emulátoru."""
    emu_test_proc.install(deadline_s=280)
    exe = _find_exe()
    tmp = Path(tempfile.mkdtemp(prefix="mz_gide_state_"))
    (tmp / "temp").mkdir()
    for var in ("TEMP", "TMP", "TMPDIR"):  # dočasné soubory emulátoru mimo souběžné testy
        os.environ[var] = str(tmp / "temp")
    try:
        t10_snapshot(exe, tmp)
        rec, a = make_record(exe, tmp)
        b = t11_play_elsewhere(exe, tmp, rec, a)
        t12_rewind(exe, tmp, rec, a)
        t13_end(exe, tmp, rec, b)
        t15_history(exe, tmp)
        t16_same_file(exe, tmp)
        t17_without_card(exe, tmp)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    finally:
        emu_test_proc.rmtree_retry(tmp)
    print("PASS: GIDE disks in snapshots, input replays and the step-back history")
    return 0


if __name__ == "__main__":
    sys.exit(main())
