#!/usr/bin/env python3
"""E2E test: breakpoint na obsazené adrese a adresy v hex (MCP pipe).

Ověřuje přes MCP:

  1  `bp_add` vrací `enabled`, `conflict_id` a `addr_hex`; druhý `bp_add`
     na téže adrese uspěje, nový breakpoint je vypnutý, `conflict_id` je
     id prvního a odpověď nese `warning`,
  2  `bp_create_with_init` s `enabled: true` na obsazené adrese uspěje
     (dřív selhal a vypnutý breakpoint přesto zůstal), vrátí `enabled:
     false`, `conflict_id` a `warning`,
  3  `bp_create_with_init` typu MEM_W na adrese obsazené PC_EXEC
     breakpointem zůstane zapnutý (MEM_W adresu v mapě PC nesdílí), s i bez
     `enabled` v `fields`,
  4  `bp_list` nese u každé položky `addr_hex`, `run_until_addr` v odpovědi
     také,
  5  vypnutý duplicitní breakpoint nezastaví místo prvního: program na
     adrese s oběma breakpointy zastaví jen první (hits 1 / 0).

Proces běží izolovaně (dočasný ``--cfg-dir``, INI bez načítání uložených
BP, ``--no-save-ini``); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL.
"""

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_cmt_snapshot import PipeEmu, TestFailure, _find_exe, check  # noqa: E402

#: Adresa, na kterou se breakpointy skládají.
ADDR = 0x3000
#: Program na ADDR: DI; JR ADDR (smyčka přes ADDR; první průchod přeskočí
#: skip_bp_at_pc po rozběhu z pauzy, zastaví druhý).
PROG_HEX = "F3" "18FD"
#: Hodnota `type` pro MEM_W (en_BPT_TYPE, breakpoints.h).
TYPE_MEM_W = 2


def _bp(emu, bp_id):
    """Vrátí položku bp_list s daným id (jinak TestFailure)."""
    for b in emu.call("bp_list").get("breakpoints", []):
        if b.get("id") == bp_id:
            return b
    raise TestFailure(f"breakpoint id={bp_id} missing in bp_list")


def run(emu):
    """Projde body 1 až 5 nad jedním procesem emulátoru."""
    emu.call("pause")
    hexaddr = "0x%04X" % ADDR

    print("1: bp_add twice on the same address")
    r1 = emu.call("bp_add", {"addr": ADDR})
    id1 = r1.get("id")
    check(r1.get("enabled") is True, f"first bp_add enabled=true ({r1})")
    check(r1.get("conflict_id") == 0, "first bp_add conflict_id=0")
    check(r1.get("addr_hex") == hexaddr, f"first bp_add addr_hex={hexaddr}")
    check("warning" not in r1, "first bp_add has no warning")
    r2 = emu.call("bp_add", {"addr": ADDR})
    id2 = r2.get("id")
    check(id2 != id1, "second bp_add got a new id")
    check(r2.get("enabled") is False, f"second bp_add enabled=false ({r2})")
    check(r2.get("conflict_id") == id1, "second bp_add conflict_id = first id")
    check(hexaddr in (r2.get("warning") or ""), "second bp_add warning names the address")
    check(_bp(emu, id2).get("enabled") is False, "bp_list: duplicate is disabled")

    print("2: bp_create_with_init enabled=true on an occupied address")
    r3 = emu.call("bp_create_with_init", {"addr": ADDR, "fields": ["addr", "enabled"],
                                          "enabled": True})
    id3 = r3.get("id")
    check(r3.get("created") is True, f"create succeeded ({r3})")
    check(r3.get("enabled") is False, "create: enabled=false")
    check(r3.get("conflict_id") == id1, "create: conflict_id = first id")
    check(r3.get("addr_hex") == hexaddr, "create: addr_hex")
    check(bool(r3.get("warning")), "create: warning present")
    check(_bp(emu, id3).get("enabled") is False, "bp_list: created duplicate is disabled")

    print("3: MEM_W on an address occupied by PC_EXEC stays enabled")
    r4 = emu.call("bp_create_with_init", {"addr": ADDR, "fields": ["addr", "type"],
                                          "type": TYPE_MEM_W})
    check(r4.get("enabled") is True, f"MEM_W without 'enabled' field: enabled=true ({r4})")
    check(r4.get("conflict_id") == 0, "MEM_W: conflict_id=0")
    check(_bp(emu, r4.get("id")).get("enabled") is True, "bp_list: MEM_W enabled")
    r5 = emu.call("bp_create_with_init", {"addr": ADDR, "fields": ["addr", "type", "enabled"],
                                          "type": TYPE_MEM_W, "enabled": True})
    check(r5.get("enabled") is True, f"MEM_W with enabled=true: enabled=true ({r5})")
    check(_bp(emu, r5.get("id")).get("enabled") is True, "bp_list: second MEM_W enabled")
    # MEM_W na adrese programu by zastavil při zápisu; program na ADDR nezapisuje,
    # ale pro bod 5 je odebereme, ať test nezávisí na tom, co program dělá.
    emu.call("bp_remove", {"id": r4.get("id")})
    emu.call("bp_remove", {"id": r5.get("id")})

    print("4: addr_hex in bp_list and run_until_addr")
    items = emu.call("bp_list").get("breakpoints", [])
    check(items and all(b.get("addr_hex") == "0x%04X" % b.get("addr") for b in items),
          "bp_list: every item has addr_hex")
    rr = emu.call("run_until_addr", {"addr": 0x0000, "deadline": {"frames": 1}})
    check(rr.get("addr_hex") == "0x0000", f"run_until_addr addr_hex ({rr})")
    emu.call("pause")

    print("5: only the first breakpoint stops the program")
    emu.call("mem_write", {"addr": ADDR, "data_hex": PROG_HEX})
    emu.call("set_register", {"reg": "PC", "value": ADDR})
    rrun = emu.call("run", {"frames": 5})
    check(rrun.get("stopped_by") == "breakpoint", f"run stopped by breakpoint ({rrun})")
    check(_bp(emu, id1).get("hits") == 1, "first breakpoint hits=1")
    check(_bp(emu, id2).get("hits") == 0, "duplicate hits=0")


def main():
    emu_test_proc.install(deadline_s=120)
    exe = _find_exe()
    print(f"Using binary: {exe}")
    tmp = Path(tempfile.mkdtemp(prefix="mz_bp_dup_"))
    ok = False
    try:
        ini = tmp / "test.ini"
        ini.write_text("[BREAKPOINTS]\nauto_load = 0\nauto_save = 0\n", encoding="utf-8")
        cfg = tmp / "cfg"
        cfg.mkdir()
        emu = PipeEmu(exe, cfg, ini)
        try:
            run(emu)
            ok = True
        finally:
            emu.close()
    except TestFailure as e:
        print(f"FAIL: {e}")
    if ok:
        emu_test_proc.rmtree_retry(tmp)
        print("PASS")
        return 0
    print(f"Artifacts kept in {tmp}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
