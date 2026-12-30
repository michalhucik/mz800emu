#!/usr/bin/env python3
"""E2E test: snapshot s rozjetou páskou ze starší verze dočte ROM na stejném místě signálu (MCP pipe).

Starší verze (mz800new do převodu kazety na krystal, např. 8a31236b) měla
pozici pásky v taktech jmenovitého GDGCLK_BASE a snapshot bez
<tape>/<ticks_hz>. Data v tests/data/cmt-legacy/ vyrobila binárka té verze
(nástroj emu-experiments exact-clock2/tools/gen_cmt_legacy_snapshots.py):
ROM @RHEAD + @RDATA (stub jako test_cmt_record.py, CMT hack vypnutý) čte
MZF 1024 B na 7000h, na snímku 625 (uprostřed těla) snapshot v PLAY
a v pauze uživatele. Pásky:

  unicmt         MZT s hlavičkou CMTSPEED 470/494/240/278 µs (pulzy v µs,
                 blok emulátor sestaví při otevření),
  custom-config  MZF, tytéž pulzy jako výchozí vlastní pulzy před otevřením,
  v120           TMZ z TapeMZ 1.2.0 (profil MZ800EMU-CMT, TIMEBASE
                 17 734 475; starší verze hrála data souboru),
  mzf            MZF s výchozí pevnou rychlostí 1:1.

Každý snapshot se načte ve STOP (odvozený z pauzy: state 0, paused 0,
pozice ticks_in_block zůstane; tak ho zapisuje i starší verze), v pauze
a v PLAY; ve STOP se pak pustí PLAY, v pauze se zruší pauza. Úspěch = ROM
vrátí 55h a všech 1024 bajtů v RAM sedí. Totéž pro snapshoty nového
formátu (s <ticks_hz>), které uloží testovaná binárka. Cesta pásky ve
snapshotu se přepíše na dočasnou kopii.

Případ "userpause": verze 2.0.7 až 2.0.9 rozlišovaly pauzu uživatele
a stojící motor a do snapshotu v pauze uživatele zapisovaly elementy
<user_paused> a <motor_off>. Snapshot nového formátu v pauze se o ně
doplní (obě 1: pauza uživatele, motor mezitím zastavený programem); po
načtení páska stojí a jediné zrušení pauzy ji rozjede (dřív by dál čekala
na motor a ROM by nedočetla).

Případ "Uložit jako TMZ" (saveas, data saved.tmz a saveas-*.mzs): proces
otevře review.mzf, uloží ho přes cmt_save jako TMZ (páska zůstane vložená)
a načte starý snapshot, který starší verze pořídila čtením téhož TMZ
(stejná cesta a počet bloků = loader použije vloženou pásku); pak tentýž
TMZ otevře znovu a snapshot načte podruhé. Oba výsledky musí být stejné
a ROM musí dočíst (dřív po uložení zůstal blokům původ z importu MZF).

Exit code: 0 = PASS, 1 = FAIL. Výstup anglicky. Zabíjí se jen vlastní PID.
"""

import re
import shutil
import sys
import tempfile
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import test_cmt_record as t  # noqa: E402

DATA = HERE.parent / "data" / "cmt-legacy"
BODY = bytes((i * 73 + 21) % 256 for i in range(1024))
BODY_ADDR = 0x7000
MARK = 625
PULSES = [470, 494, 240, 278]
CASES = (("unicmt", "review.mzt"), ("custom-config", "review.mzf"), ("v120", "v120.tmz"), ("mzf", "review.mzf"))


def patch_snapshot(src, dst, fn):
    """Kopie snapshotu s devices/cmt.xml upraveným fn(text), bez kontrolního součtu manifestu."""
    with zipfile.ZipFile(src) as zin, zipfile.ZipFile(dst, "w", zipfile.ZIP_DEFLATED) as zout:
        for item in zin.infolist():
            data = zin.read(item.filename)
            if item.filename == "devices/cmt.xml":
                data = fn(data.decode("utf-8")).encode("utf-8")
            elif item.filename == "manifest.xml":
                data = re.sub(r"\s*<checksum[^>]*>.*?</checksum>", "", data.decode("utf-8"), flags=re.S).encode("utf-8")
            zout.writestr(item.filename, data)


def set_elem(text, name, value):
    """Nahradí hodnotu prvního elementu name (musí existovat)."""
    out, n = re.subn(r"(<%s(?:\s[^>]*)?>)[^<]*(</%s>)" % (name, name),
                     lambda m: f"{m.group(1)}{value}{m.group(2)}", text, count=1)
    if n != 1:
        raise t.TestFailure(f"element {name} not found in devices/cmt.xml")
    return out


def prepare(src, dst, tape, mode):
    """Kopie snapshotu s cestou pásky tape; mode "stop" = STOP s pozicí z pauzy."""
    def fn(xml):
        xml = set_elem(xml, "last_filename", str(tape))
        if mode == "stop":
            xml = set_elem(xml, "state", 0)
            xml = set_elem(xml, "paused", 0)
            xml = re.sub(r"\s*<user_paused[^>]*>[^<]*</user_paused>", "", xml)
            xml = re.sub(r"\s*<motor_off[^>]*>[^<]*</motor_off>", "", xml)
        elif mode == "userpause":
            xml, n = re.subn(r"(<paused(?:\s[^>]*)?>[^<]*</paused>)",
                             lambda m: m.group(1) + "<user_paused>1</user_paused><motor_off>1</motor_off>", xml, count=1)
            if n != 1:
                raise t.TestFailure("element paused not found in devices/cmt.xml")
        return xml
    patch_snapshot(src, dst, fn)


def resume(exe, snap, mode, work, label):
    """Načte snapshot v novém procesu, rozjede pásku podle mode a nechá ROM dočíst."""
    emu = t.PipeEmu(exe, work / ("cfg-" + label))
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        emu.call("snapshot_load", {"path": str(snap)})
        pos = emu.call("cmt_tape_list").get("block_position_s")
        if mode == "userpause":
            st = emu.call("get_periph_cmt")
            t.check(st.get("state") == "play" and st.get("paused") is True and st.get("motor_on") is False,
                    f"{label}: the tape stands after the snapshot ({st.get('state')}, {st.get('paused')}, {st.get('motor_on')})")
        if mode in ("pause", "userpause"):
            emu.call("cmt_transport", {"action": "pause", "pause": 0})
        elif mode == "stop":
            emu.call("cmt_transport", {"action": "play"})
        result, frames = emu.run_until(t._LOAD_RESULT, 2400)
        ok = (result == 0x55) and (emu.ram(BODY_ADDR, len(BODY)) == BODY)
        t.check(ok, f"{label}: ROM finished after the snapshot (position {pos} s, result {result:02X}h, "
                    f"{frames} frames, body {'ok' if ok else 'differs'})")
    finally:
        emu.close()


def make_new(exe, tape, label, work):
    """Uloží snapshoty nového formátu (PLAY a pauza) testovanou binárkou; vrátí cesty."""
    snaps = {}
    for mode in ("play", "pause"):
        emu = t.PipeEmu(exe, work / f"gen-{label}-{mode}")
        try:
            emu.call("set_speed", {"mode": "max"})
            emu.call("run", {"frames": 350})
            if label == "custom-config":
                emu.call("cmt_set_property", {"property": "custom_pulses", "pulses_us": PULSES})
            emu.call("cmt_open", {"path": str(tape)})
            emu.call("cmt_tape_seek", {"block_id": 0})
            emu.poke(t._HEAD_ADDR, bytes(128))
            emu.poke(t._STUB_ADDR, t._LOAD_STUB)
            emu.poke(t._LOAD_RESULT, b"\x00")
            emu.call("set_register", {"reg": "PC", "value": t._STUB_ADDR})
            emu.call("cmt_transport", {"action": "play"})
            emu.call("run", {"frames": MARK}, timeout=60)
            if mode == "pause":
                emu.call("cmt_transport", {"action": "pause", "pause": 1})
            snaps[mode] = work / f"new-{label}-{mode}.mzs"
            emu.call("snapshot_save", {"path": str(snaps[mode])})
        finally:
            emu.close()
    with zipfile.ZipFile(snaps["play"]) as z:
        t.check("<ticks_hz" in z.read("devices/cmt.xml").decode("utf-8"), f"{label}: new snapshot has ticks_hz")
    return snaps


def save_as(exe, work):
    """Případ saveas: dvě obnovy v tomtéž procesu, s páskou vloženou po cmt_save a po novém otevření."""
    failures = 0
    saved = work / "saved.tmz"
    emu = t.PipeEmu(exe, work / "cfg-saveas")
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        for mode in ("play", "pause"):
            for step in ("inserted after cmt_save", "reopened"):
                if step == "reopened":
                    emu.call("cmt_open", {"path": str(saved)})
                else:
                    emu.call("cmt_open", {"path": str(work / "review.mzf")})
                    emu.call("cmt_save", {"path": str(saved)})
                    t.check(saved.read_bytes() == (DATA / "saved.tmz").read_bytes(),
                            "saveas: cmt_save gives the same TMZ as the test data")
                dst = work / f"old-saveas-{mode}-{step[:8]}.mzs"
                prepare(DATA / f"saveas-{mode}.mzs", dst, saved, mode)
                emu.call("snapshot_load", {"path": str(dst)})
                pos = emu.call("cmt_tape_list").get("block_position_s")
                if mode == "pause":
                    emu.call("cmt_transport", {"action": "pause", "pause": 0})
                result, frames = emu.run_until(t._LOAD_RESULT, 2400)
                ok = (result == 0x55) and (emu.ram(BODY_ADDR, len(BODY)) == BODY)
                try:
                    t.check(ok, f"saveas old {mode}, tape {step}: ROM finished (position {pos} s, result "
                                f"{result:02X}h, {frames} frames, body {'ok' if ok else 'differs'})")
                except t.TestFailure:
                    failures += 1
    finally:
        emu.close()
    return failures


def main():
    exe = t._find_exe("mz800emu")
    if exe is None:
        print("FAIL: mz800emu binary not found")
        return 1
    failures = 0
    with tempfile.TemporaryDirectory(prefix="mz_cmt_snap_legacy_") as td:
        work = Path(td)
        for name in ("review.mzf", "review.mzt", "v120.tmz"):
            shutil.copy(DATA / name, work / name)
        for label, tape_name in CASES:
            tape = work / tape_name
            sources = {"old": {m: DATA / f"{label}-{m}.mzs" for m in ("play", "pause")},
                       "new": None}
            try:
                sources["new"] = make_new(exe, tape, label, work)
            except t.TestFailure as e:
                print(f"  FAIL: {label}: new snapshot: {e}")
                failures += 1
            for fmt in ("old", "new"):
                if not sources[fmt]:
                    continue
                for mode in ("stop", "pause", "play"):
                    src = sources[fmt]["pause" if mode == "stop" else mode]
                    dst = work / f"{fmt}-{label}-{mode}-patched.mzs"
                    prepare(src, dst, tape, mode)
                    try:
                        resume(exe, dst, mode, work, f"{label} {fmt} {mode}")
                    except t.TestFailure:
                        failures += 1
            if label == "mzf" and sources["new"]:
                dst = work / "new-mzf-userpause-patched.mzs"
                prepare(sources["new"]["pause"], dst, tape, "userpause")
                try:
                    resume(exe, dst, "userpause", work, "mzf new userpause")
                except t.TestFailure:
                    failures += 1
        try:
            failures += save_as(exe, work)
        except t.TestFailure:
            failures += 1
    print("ALL PASS" if not failures else f"FAILED: {failures}")
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
