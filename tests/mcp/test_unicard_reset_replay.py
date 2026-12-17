#!/usr/bin/env python3
"""Reset MZ z karty Unicard (uc3-0.37) za běhu a shoda při přehrání záznamu vstupů.

Karta s firmwarem 0.37 umí stáhnout signál /RESET: příkaz BOOT 07h a sekvence
GDGSYNC 0Bh s hodnotami 55h, AAh, FFh, 00h v horním bajtu adresy (registr B
u OUT (C),A). Reset je důsledek emulace, ne vstup uživatele: do záznamu se
nezapisuje a při přehrání ho vyvolá tatáž instrukce.

Pro každý ze dvou programů (BOOT po smyčce asi 20 snímků, GDGSYNC FFh po stejné
smyčce):

  1. záznam přes MCP pipe (karta připojená, firmware uc3-0.37, dočasný kořen SD):
     program v RAM od 3000h, záznam 60 snímků; po záznamu musí být PC mimo
     program (reset proběhl) a v souboru žádná událost ``reset``,
  2. přehrání v novém procesu s kartou nad **jiným kořenem SD** (kopie obsahu SD
     ze záznamu): konec ``replay_end``, bez odchýlení a bez rozjetí hashů, stav
     (registry, RAM, VRAM) shodný se stavem na konci záznamu,
  3. disk IDE8 vložený před přehráním je po konci chráněný proti zápisu. Program
     puštěný znovu kartu vyvolá k resetu a ochrana zůstane; reset od uživatele ji zruší.

Totéž pro reset z UI s firmwarem uc3-0.37 (s volbou ``boot_srom`` se manažer
po resetu zavede přes zavaděč SROM ze SD přehrávání, bez ní je na Quick Disku
zavaděč karty), uc1-rev60 (zavaděč na Quick Disku) a uc3-0.37 s Quick Diskem
karty (`qd.cfg`, E4b: obraz se při resetu vloží znovu). Programy i reset
s kartou 0.37 běží s oběma hodnotami ``boot_srom`` (E18). Na kódu E18 bez
zachování zavaděče v unicard_host_qd_attach() selže krok 2 programu BOOT
s ``boot_srom = 0`` (reset modulu znovu vložil zavaděč z kořene SD
přehrávání, rozjetí ``periph``).

Na kódu bez resetu z karty selže krok 1 (PC zůstane ve smyčce programu). Na kódu,
kde hash stavu Quick Disku nesl cestu zavaděče Unicard na hostiteli, selže krok 2
u uc1: reset znovu vloží zavaděč z kořene SD přehrávání a hash se rozjede.
Proces běží izolovaně (vlastní INI, ``--no-save-ini``), zabíjí se jen vlastní PID.
Výstup anglicky. Exit code: 0 = PASS, 1 = FAIL.
"""

import json
import shutil
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402,F401 - úklid spuštěných procesů
from gide_programs import make_image, slot  # noqa: E402
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402

#: Smyčka 65536 x (DEC HL, LD A,H, OR L, JR NZ) před příkazem karty.
DELAY = "210000" "2B" "7C" "B5" "20FB"
PROGRAMS = {
    #: LD A,07h; OUT (50h),A; JR $
    "boot": DELAY + "3E07" "D350" "18FE",
    #: LD BC,5550h; LD A,0Bh; OUT (C),A; LD B,0AAh; OUT (C),A; LD B,0FFh;
    #: OUT (C),A; LD B,0; OUT (C),A; JR $
    "gdgsync": DELAY + "015055" "3E0B" "ED79" "06AA" "ED79" "06FF" "ED79" "0600" "ED79" "18FE",
}
#: Adresa programu (RAM v režimu MZ-800 po resetu).
ADDR = 0x3000
#: Interval hashů záznamu (snímky).
HASH_INTERVAL = 5
#: Nejdelší čekání na konec přehrávání [ms].
WAIT_MS = 20000


def _ini(tmp, name, sd, fw="uc3-0.37", boot_srom=0):
    """INI s připojenou kartou (firmware `fw`, volba zavaděče SROM) nad kořenem SD `sd`."""
    cfg = tmp / name
    cfg.mkdir()
    ini = cfg / "test.ini"
    ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n[UNICARD]\n"
                   f"connected = 1\nfirmware = {fw}\nsd_root = {sd}\n"
                   f"runtime_check_on_connect = 0\nboot_srom = {boot_srom}\n", encoding="utf-8")
    return cfg, ini


def _state(emu):
    """Stav pro porovnání: registry, SHA-256 paměti po 16 KB a VRAM."""
    regs = emu.call("get_registers")
    ram = [emu.call("mem_read", {"addr": a, "len": 0x4000, "want_data": False}).get("sha256")
           for a in range(0, 0x10000, 0x4000)]
    fh = emu.call("frame_hash")
    return {"regs": regs, "ram": ram, "vram": fh.get("vram_sha256")}


def record(exe, tmp, name, code, rec, boot_srom=0):
    """Záznam s programem; vrátí stav na konci."""
    cfg, ini = _ini(tmp, f"rec-{name}", tmp / f"sd-rec-{name}", boot_srom=boot_srom)
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        emu.call("reset")
        emu.call("run", {"frames": 100})
        emu.call("mem_write", {"addr": ADDR, "data_hex": code})
        emu.call("set_register", {"reg": "PC", "value": ADDR})
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": HASH_INTERVAL,
                                              "description": f"unicard {name}"})
        check(st.get("mode") == "recording", f"{name}: recording started")
        emu.call("run", {"frames": 60}, timeout=60)
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"{name}: recording saved ({st.get('outcome_message')})")
        state = _state(emu)
        pc = int(state["regs"]["PC"])
        check(not (ADDR <= pc < ADDR + len(code) // 2),
              f"{name}: the card reset the machine (PC {pc:04X}h is outside the program)")
        return state
    finally:
        emu.close()


def record_ui_reset(exe, tmp, name, rec, fw, boot_srom=0):
    """Záznam s resetem z UI (MCP reset, zapíše se jako událost); vrátí stav na konci."""
    cfg, ini = _ini(tmp, f"rec-{name}", tmp / f"sd-rec-{name}", fw, boot_srom)
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        emu.call("reset")
        emu.call("run", {"frames": 50})
        st = emu.call("replay_record_start", {"path": str(rec), "hash_interval": HASH_INTERVAL,
                                              "description": f"unicard {name}"})
        check(st.get("mode") == "recording", f"{name}: recording started")
        emu.call("run", {"frames": 10})
        emu.call("reset")
        emu.call("run", {"frames": 30})
        st = emu.call("replay_record_stop")
        check(st.get("outcome") == "recorded", f"{name}: recording saved ({st.get('outcome_message')})")
        with zipfile.ZipFile(rec) as z:
            events = [json.loads(l) for l in z.read("inputs.jsonl").decode().splitlines() if l.strip()]
        check(any(e.get("k") == "reset" for e in events), f"{name}: the UI reset is in the recording")
        return _state(emu)
    finally:
        emu.close()


def no_reset_event(name, rec):
    """Reset z karty není vstup: v záznamu žádná událost reset."""
    with zipfile.ZipFile(rec) as z:
        events = [json.loads(l) for l in z.read("inputs.jsonl").decode().splitlines() if l.strip()]
    kinds = sorted({e.get("k") for e in events})
    check(not any(e.get("k") == "reset" for e in events), f"{name}: no reset event in the recording ({kinds})")


def card_reset_keeps_protection(emu, name, code):
    """Krok 3: reset z karty po konci přehrávání ochranu disku nezruší, reset od uživatele ano."""
    check(slot(emu, "ide8")["ro_until_reset"] is True, f"{name}: the disk is protected after the playback")
    emu.call("pause")
    emu.call("mem_write", {"addr": ADDR, "data_hex": code})
    emu.call("set_register", {"reg": "PC", "value": ADDR})
    emu.call("run", {"frames": 60}, timeout=60)
    pc = int(emu.call("get_registers")["PC"])
    check(not (ADDR <= pc < ADDR + len(code) // 2), f"{name}: the card reset the machine again (PC {pc:04X}h)")
    check(slot(emu, "ide8")["ro_until_reset"] is True, f"{name}: the reset made by the card keeps the protection")
    emu.call("reset")
    check(slot(emu, "ide8")["ro_until_reset"] is False, f"{name}: the reset made by the user ends it")


def play(exe, tmp, name, rec, want, fw="uc3-0.37", boot_srom=0, code=None):
    """Přehrání v novém procesu s kopií SD v jiném adresáři; stav musí být shodný se záznamem.

    S programem `code` navíc krok 3 (card_reset_keeps_protection()).
    """
    sd = tmp / f"sd-play-{name}"
    shutil.copytree(tmp / f"sd-rec-{name}", sd)
    cfg, ini = _ini(tmp, f"play-{name}", sd, fw, boot_srom)
    emu = PipeEmu(exe, cfg, ini)
    try:
        emu.call("pause")
        emu.call("set_speed", {"mode": "max"})
        if code:
            make_image(tmp / f"{name}.img", 1)
            emu.call("media_insert", {"slot": "ide8", "path": (tmp / f"{name}.img").as_posix()})
        play_run = emu.call("get_state")["run_seq"] + 1
        st = emu.call("replay_play", {"path": str(rec)})
        check(st.get("mode") == "playing", f"{name}: playback started")
        w = emu.call("wait_stop", {"run_seq": play_run, "timeout_ms": WAIT_MS}, timeout=WAIT_MS / 1000 + 10)
        reason = (w.get("record") or {}).get("reason")
        st = emu.call("replay_status")
        check(w.get("done") is True and reason == "replay_end",
              f"{name}: playback ended ({reason}: {st.get('outcome_message')})")
        check(st.get("outcome") == "ended" and st.get("deviated") is False,
              f"{name}: no desync, no deviation ({st.get('outcome')}, {st.get('outcome_message')})")
        check(_state(emu) == want, f"{name}: state after playback equals the state at the end of the recording")
        if code:
            card_reset_keeps_protection(emu, name, code)
    finally:
        emu.close()


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    exe = _find_exe()
    try:
        with tempfile.TemporaryDirectory(prefix="mz-uc-reset-") as td:
            tmp = Path(td)
            # 0.37 s oběma hodnotami volby boot_srom (E18): 0 = zavaděč na
            # Quick Disku (jako uc1), 1 = zavaděč SROM
            for boot in (0, 1):
                for prog, code in PROGRAMS.items():
                    name = f"{prog}-s{boot}"
                    print(f"Program {prog} (boot_srom = {boot})")
                    rec = tmp / f"{name}.mzr"
                    want = record(exe, tmp, name, code, rec, boot)
                    no_reset_event(name, rec)
                    play(exe, tmp, name, rec, want, boot_srom=boot, code=code)
            # Reset z UI s kartou: 0.37 s boot_srom zavádí manažer přes SROM
            # ze SD přehrávání, bez něj (a uc1) se znovu vloží zavaděč Quick
            # Disku z kořene SD přehrávání.
            for fw, boot in (("uc3-0.37", 0), ("uc3-0.37", 1), ("uc1-rev60", 0)):
                name = "ui-" + fw.replace(".", "") + f"-s{boot}"
                print(f"UI reset ({fw}, boot_srom = {boot})")
                rec = tmp / f"{name}.mzr"
                want = record_ui_reset(exe, tmp, name, rec, fw, boot)
                play(exe, tmp, name, rec, want, fw, boot)
            # 0.37 s Quick Diskem karty (qd.cfg, E4b): reset vloží obraz znovu
            # z kořene SD přehrávání, jméno v otisku zůstane to ze záznamu.
            for boot in (0, 1):
                name = f"ui-uc3-037-qd-s{boot}"
                print(f"UI reset (uc3-0.37, card Quick Disk, boot_srom = {boot})")
                sd = tmp / f"sd-rec-{name}"
                (sd / "unicard").mkdir(parents=True)
                (sd / "Q.MZQ").write_bytes(bytes(82958))
                (sd / "unicard" / "qd.cfg").write_bytes(b"/Q.MZQ")
                rec = tmp / f"{name}.mzr"
                want = record_ui_reset(exe, tmp, name, rec, "uc3-0.37", boot)
                play(exe, tmp, name, rec, want, "uc3-0.37", boot)
    except TestFailure as e:
        print(f"FAIL: {e}")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
