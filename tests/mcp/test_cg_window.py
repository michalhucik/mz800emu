#!/usr/bin/env python3
"""E2E test ovládání okna Character Generator přes MCP (příkazy cg_window_*, MCP pipe).

Okno Character Generator potřebuje emulátor s oknem. Test běží v MCP pipe (bez okna), proto
má dvě části:

  T1   bez okna: cg_window_get, cg_window_set a cg_window_action vrátí chybu "needs the
       emulator window" rychle (do 5 s), čtecí nástroj cg_chars_read funguje
  T2   až T9 s testovací výjimkou MZ800EMU_TEST_CG_WINDOW_NO_GUI=1 (proměnná jen po dobu
       startu procesu): tělo okna běží bez kreslení, takže celý řetězec dispatch -> vlákno
       UI -> lepidlo okna -> tělo jde ověřit bez okna:
  T2   výchozí stav okna (zavřené, zdroj CG-RAM na MZ-800)
  T3   set zdroje, pohledu a výběru a čtení zpět; výběr mimo arch = chyba a stav beze změny
  T4   flip_h a undo nad znakem CG-RAM (bajty přes region_read, zrcadlení spočítané v testu);
       akce otevře zavřené okno; zápis z MCP nezmění "poslední akci uživatele" (get_state)
  T5   restore_from_cgrom everything vrátí CG-RAM na obsah CG-ROM
  T6   export archu do PNG = cg_sheet_png se stejnými volbami, každý bod; existující soubor
       bez force = chyba, s force projde; save_as_rom = obsah CG-ROM
  T6b  save_characters (binární data, levý bod v bitu 7) a load_characters jinam = shodné znaky;
       arch PNG tam a zpět; volba jen pro binární data u PNG a chybějící soubor = chyba
  T7   chybná akce (rotace obdélníku) nezmění stav okna ani paměť
  T8   v minulosti historie kroku zpět akce, která zapisuje (i load_characters), odmítnuta
       a paměť beze změny; save_characters projde
  T9   MZ-700 s kartou PCG-700: inverze znaku zdroje pcg700_ram (paměť karty přes region_read)

Proces běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini, dočasné soubory jen
v dočasném adresáři); zabíjí se jen vlastní PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí binárka mz800emu).
"""

import os
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402
from test_mz1500_pcg_tools import _call_raw, _expect_error, _image_of, _png_decode  # noqa: E402
from test_cg_text_screen import _regions, _region_read, _region_write, _park_cpu  # noqa: E402

#: Proměnná prostředí testovací výjimky (tělo okna bez okna emulátoru).
_NO_GUI_ENV = "MZ800EMU_TEST_CG_WINDOW_NO_GUI"
#: Chyba bez okna emulátoru.
_NO_GUI_TEXT = ("the Character Generator window needs the emulator window; it is not available "
                "with --headless or --mcp-pipe")
#: Kód znaku sady 1 pro úpravy; zrcadlení ho musí změnit (ověřuje se v testu proti CG-ROM).
_CODE = 0x02


def _err(r):
    return r.get("error") or ""


def _rev(b):
    """Bajt s obráceným pořadím bitů."""
    return int(f"{b:08b}"[::-1], 2)


def _start(exe, tmp, no_gui):
    """Spustí emulátor; s `no_gui` nastaví testovací výjimku jen po dobu startu procesu."""
    if no_gui:
        os.environ[_NO_GUI_ENV] = "1"
    else:
        os.environ.pop(_NO_GUI_ENV, None)
    try:
        return PipeEmu(exe, tmp)
    finally:
        os.environ.pop(_NO_GUI_ENV, None)


def run_no_gui(exe, tmp):
    """T1: bez testovací výjimky nástroje okna vrátí chybu bez okna, čtecí nástroj funguje."""
    print(f"\n=== {exe.name} without the emulator window ===")
    emu = _start(exe, tmp, False)
    try:
        emu.call("get_state")
        for cmd, data in (("cg_window_get", {}), ("cg_window_set", {"view": "screen"}),
                          ("cg_window_action", {"action": "undo"})):
            t0 = time.monotonic()
            r = _call_raw(emu, cmd, data)
            dt = time.monotonic() - t0
            check(not r.get("success") and _NO_GUI_TEXT in _err(r), f"T1 {cmd} fails without the window ({_err(r)})")
            check(dt < 5.0, f"T1 {cmd} answers within 5 s ({dt * 1000:.0f} ms)")
        d = emu.call("cg_chars_read", {"codes": [_CODE], "want_cells": False})
        check(len(d["chars"]) == 1, "T1 cg_chars_read works without the window")
    finally:
        emu.close()


def _setup_mz800(emu):
    """Monitor v režimu MZ-700 s CG-RAM = CG-ROM, procesor ve smyčce; vrátí (regiony, CG-ROM)."""
    emu.call("set_speed", {"mode": "max"})
    g, cgram, cgrom = {}, b"", b"x"
    for _ in range(8):
        emu.call("run", {"frames": 25})
        emu.call("pause")
        reg = _regions(emu)
        g = emu.call("get_periph_gdg")
        cgram = _region_read(emu, reg[("cgram_700", 0)], 0, 4096)
        cgrom = _region_read(emu, reg[("cgrom", 0)], 0, 4096)
        if g.get("regDMD") == 0x08 and cgram == cgrom:
            break
    check(g.get("regDMD") == 0x08 and cgram == cgrom, "setup: monitor runs in MZ-700 mode with CG-RAM = CG-ROM")
    _park_cpu(emu)
    return reg, cgrom


def run_window(exe, tmp):
    """T2 až T8 s testovací výjimkou na MZ-800."""
    print(f"\n=== {exe.name} with {_NO_GUI_ENV}=1 ===")
    emu = _start(exe, tmp, True)
    try:
        reg, cgrom = _setup_mz800(emu)
        cgram_id = reg[("cgram_700", 0)]

        def cgram():
            return _region_read(emu, cgram_id, 0, 4096)

        # T2 výchozí stav
        st = emu.call("cg_window_get")
        check(st["open"] is False and st["machine"] == "mz800" and st["source"] == "cgram"
              and st["source_writable"] is True and st["dialog"] == "",
              f"T2 default state ({ {k: st.get(k) for k in ('open', 'machine', 'source', 'source_writable', 'dialog')} })")

        # T3 nastavení a čtení zpět; chybný výběr nenastaví nic
        st = emu.call("cg_window_set", {"source": "cgram", "view": "canvas", "select_set": 1, "select_code": _CODE,
                                        "sheet_width": 32, "sets_place": "stacked", "ink": 7, "paper": 0, "grid": False})
        check(st["open"] is False and st["view"] == "canvas" and st["selection"]["first"]["code"] == _CODE
              and st["selection"]["first"]["set"] == 1 and st["selection"]["chars"] == 1
              and st["sheet"]["width"] == 32 and st["sheet"]["cols"] == 32 and st["sheet"]["rows"] == 16,
              f"T3 set and read back ({st['view']}, {st['selection']}, {st['sheet']})")
        _expect_error(emu, "cg_window_set", {"view": "screen", "sel_col": 0, "sel_row": 16},
                      "the selection must lie within the sheet (32 x 16 positions)")
        st2 = emu.call("cg_window_get")
        check(st2 == st, "T3 a wrong selection sets nothing (not even the view)")

        # T4 flip_h a undo; akce otevře okno; poslední akce uživatele beze změny
        lua_before = emu.call("get_state").get("last_user_action")
        off = _CODE * 8
        want = bytes(_rev(b) for b in cgrom[off:off + 8])
        check(want != cgrom[off:off + 8], "T4 the test character is not symmetric")
        d = emu.call("cg_window_action", {"action": "flip_h"})
        now = cgram()
        check(d["changed"] == 1 and d["opened"] is True and d["state"]["open"] is True,
              f"T4 flip_h changes one character and opens the window ({d['changed']}, {d['opened']})")
        check(now[off:off + 8] == want and now[:off] == cgrom[:off] and now[off + 8:] == cgrom[off + 8:],
              "T4 flip_h mirrored exactly the selected character in CG-RAM")
        check(emu.call("get_state").get("last_user_action") == lua_before,
              "T4 the write from MCP does not change last_user_action")
        check(d["state"]["undo"] >= 1 and d["state"]["undo_label"] != "", f"T4 undo step ({d['state']['undo_label']})")
        d = emu.call("cg_window_action", {"action": "undo"})
        check(d["changed"] == 1 and d["state"]["redo"] == 1 and cgram() == cgrom, "T4 undo restores CG-RAM")

        # T5 restore_from_cgrom everything
        emu.call("cg_window_action", {"action": "invert", "sel_col": 0, "sel_row": 0, "sel_cols": 4, "sel_rows": 2})
        check(cgram() != cgrom, "T5 invert changed CG-RAM")
        d = emu.call("cg_window_action", {"action": "restore_from_cgrom", "scope": "everything"})
        check(cgram() == cgrom and d["changed"] == 8, f"T5 restore_from_cgrom everything ({d['changed']})")

        # T6 export PNG = cg_sheet_png se stejnými volbami
        png = tmp / "sheet.png"
        d = emu.call("cg_window_action", {"action": "export", "what": "sheet", "path": str(png), "scale": 1, "grid": False})
        check(png.exists() and d["bytes"] == png.stat().st_size and (d["width"], d["height"]) == (256, 128),
              f"T6 export writes the PNG ({d.get('width')} x {d.get('height')}, {d.get('bytes')} B)")
        w, h, px = _png_decode(png.read_bytes())
        ref = emu.call("cg_sheet_png", {"scale": 1, "sheet_width": 32, "sets_place": "stacked", "ink": 7, "paper": 0,
                                        "grid": False})
        w2, h2, px2 = _image_of(ref)
        bad = sum(1 for i in range(0, min(len(px), len(px2)), 4) if px[i:i + 4] != px2[i:i + 4])
        check((w, h) == (w2, h2) and len(px) == len(px2) and bad == 0,
              f"T6 export equals cg_sheet_png with the same options ({w} x {h} vs {w2} x {h2}, {bad} pixels differ)")
        _expect_error(emu, "cg_window_action", {"action": "export", "path": str(png)},
                      f"the file '{png}' exists; pass force: true to overwrite it")
        d = emu.call("cg_window_action", {"action": "export", "path": str(png), "force": True})
        check(d["bytes"] == png.stat().st_size, "T6 export with force overwrites the file")
        rom = tmp / "cg.rom"
        d = emu.call("cg_window_action", {"action": "save_as_rom", "path": str(rom)})
        check(rom.read_bytes() == cgrom and d["bytes"] == 4096, f"T6 save_as_rom writes the CG-ROM ({d['bytes']} B)")

        # T6b save_characters + load_characters jinam = shodné znaky; PNG tam a zpět
        chars_bin = tmp / "chars.bin"
        d = emu.call("cg_window_action", {"action": "save_characters", "path": str(chars_bin), "from_set": 1,
                                          "from_code": _CODE, "count": 2, "file_bit_order": "bit7_left"})
        data = chars_bin.read_bytes()
        check(d["bytes"] == 16 and d["chars"] == 2 and d["format"] == "binary" and d["file_bit_order"] == "bit7_left"
              and data == bytes(_rev(b) for b in cgrom[off:off + 16]),
              f"T6b save_characters writes two characters with the left dot in bit 7 ({d['bytes']} B)")
        dst = (256 + 0x40) * 8
        d = emu.call("cg_window_action", {"action": "load_characters", "path": str(chars_bin), "to_set": 2,
                                          "to_code": 0x40, "file_bit_order": "bit7_left"})
        now = cgram()
        check(d["chars"] == 2 and now[dst:dst + 16] == cgrom[off:off + 16]
              and now[:dst] == cgrom[:dst] and now[dst + 16:] == cgrom[dst + 16:],
              f"T6b load_characters elsewhere gives the same characters ({d['chars']}, changed {d['changed']})")
        chars_png = tmp / "chars.png"
        emu.call("cg_window_action", {"action": "undo"})
        check(cgram() == cgrom, "T6b undo removes the loaded characters")
        d = emu.call("cg_window_action", {"action": "save_characters", "path": str(chars_png), "format": "png"})
        check(d["format"] == "png" and d["chars"] == 512 and "file_bit_order" not in d, "T6b save_characters as a PNG sheet")
        emu.call("cg_window_action", {"action": "invert", "sel_col": 0, "sel_row": 0, "sel_cols": 2, "sel_rows": 1})
        _expect_error(emu, "cg_window_action", {"action": "load_characters", "path": str(chars_png), "count": 2},
                      "the file is a PNG image; 'count' applies only to binary data")
        d = emu.call("cg_window_action", {"action": "load_characters", "path": str(chars_png)})
        check(cgram() == cgrom and d["changed"] == 2 and d["format"] == "png",
              f"T6b load_characters of the PNG sheet restores the saved state ({d['changed']})")
        _expect_error(emu, "cg_window_action", {"action": "load_characters", "path": str(tmp / "missing.bin")},
                      f"cannot read the file '{tmp / 'missing.bin'}'")

        # T7 chybná akce nezmění stav okna ani paměť
        before = emu.call("cg_window_get")
        _expect_error(emu, "cg_window_action", {"action": "rotate", "sel_col": 5, "sel_row": 1, "sel_cols": 2, "sel_rows": 1},
                      "rotation needs a square selection")
        check(emu.call("cg_window_get") == before and cgram() == cgrom, "T7 a failed action changes nothing")

        # T7b zdroj a výběr v jednom set; zápis do CG-ROM a revert_cgrom; copy_to_cgram everything; akce za běhu
        cgrom_id = reg[("cgrom", 0)]
        inv = bytes(b ^ 0xFF for b in cgrom[off:off + 8])
        st = emu.call("cg_window_set", {"source": "cgrom", "select_set": 1, "select_code": _CODE})
        check(st["source"] == "cgrom" and st["selection"]["first"]["code"] == _CODE
              and st["selection"]["first"]["set"] == 1 and st["selection"]["chars"] == 1,
              f"T7b source and selection in one set ({st['source']}, {st['selection']})")
        d = emu.call("cg_window_action", {"action": "invert"})
        rom_now = _region_read(emu, cgrom_id, 0, 4096)
        check(d["changed"] == 1 and rom_now[off:off + 8] == inv and rom_now[:off] == cgrom[:off]
              and rom_now[off + 8:] == cgrom[off + 8:] and cgram() == cgrom,
              "T7b invert on the source cgrom changed exactly the selected character of the CG-ROM")
        d = emu.call("cg_window_action", {"action": "revert_cgrom", "scope": "everything"})
        check(d["changed"] == 1 and _region_read(emu, cgrom_id, 0, 4096) == cgrom,
              f"T7b revert_cgrom everything returns the installed CG-ROM ({d['changed']})")
        emu.call("cg_window_set", {"source": "cgram"})
        emu.call("cg_window_action", {"action": "invert", "sel_col": 0, "sel_row": 0, "sel_cols": 2, "sel_rows": 1})
        check(cgram() != cgrom, "T7b invert changed CG-RAM")
        d = emu.call("cg_window_action", {"action": "copy_to_cgram", "scope": "everything"})
        check(cgram() == cgrom and d["changed"] == 2, f"T7b copy_to_cgram everything from the source cgram ({d['changed']})")
        emu.call("run")
        d = emu.call("cg_window_action", {"action": "invert", "select_set": 1, "select_code": _CODE})
        emu.call("pause")
        now = cgram()
        check(d["changed"] == 1 and now[off:off + 8] == inv, "T7b an action while the emulation runs writes the character")
        emu.call("cg_window_action", {"action": "undo"})
        check(cgram() == cgrom, "T7b undo after the run restores CG-RAM")

        # T8 v minulosti historie akce, která zapisuje, odmítnuta
        emu.call("history_config", {"enabled": True})
        emu.call("run", {"frames": 5}, timeout=60)
        emu.call("pause")
        emu.call("step_back", {"count": 20, "timeout_ms": 20000}, timeout=40)
        hist = emu.call("history_info")["history"]
        check(hist.get("past") is True, f"T8 the machine is in the past of the history ({hist.get('past')})")
        now = cgram()
        _expect_error(emu, "cg_window_action", {"action": "invert", "select_code": _CODE},
                      "the machine is in the past of the step-back history: this action writes to the machine")
        _expect_error(emu, "cg_window_action", {"action": "load_characters", "path": str(chars_bin), "to_code": 0x40},
                      "the machine is in the past of the step-back history: this action writes to the machine")
        check(cgram() == now, "T8 the refused actions wrote nothing")
        d = emu.call("cg_window_action", {"action": "save_characters", "path": str(chars_bin), "force": True})
        check(d["bytes"] == 4096, "T8 save_characters works in the past of the history")
        emu.call("history_config", {"truncate_here": True})
        emu.call("history_config", {"enabled": False})
    finally:
        emu.close()


def run_pcg700(exe, tmp):
    """T9: MZ-700 s kartou PCG-700, akce nad zdrojem pcg700_ram."""
    print(f"\n=== {exe.name} with {_NO_GUI_ENV}=1, PCG-700 ===")
    emu = _start(exe, tmp, True)
    try:
        emu.call("set_speed", {"mode": "max"})
        emu.call("run", {"frames": 60})
        emu.call("pause")
        _park_cpu(emu)
        emu.call("periph_attach", {"kind": "pcg700"})
        reg = _regions(emu)
        dev = [v for k, v in reg.items() if k[0] == "device"][0]
        ram = bytes(((i * 73) ^ (i >> 3) * 29) & 0xFF for i in range(2048))
        _region_write(emu, dev, 0, ram)
        st = emu.call("cg_window_set", {"source": "pcg700_ram", "select_set": 2, "select_code": 0x81})
        check(st["source"] == "pcg700_ram" and st["selection"]["first"]["code"] == 0x81
              and st["selection"]["first"]["set"] == 2, f"T9 source pcg700_ram selected ({st['selection']})")
        d = emu.call("cg_window_action", {"action": "invert"})
        off = 0x400 + (0x81 - 0x80) * 8
        want = bytearray(ram)
        want[off:off + 8] = bytes(b ^ 0xFF for b in ram[off:off + 8])
        check(d["changed"] == 1 and _region_read(emu, dev, 0, 2048) == bytes(want),
              "T9 invert changed exactly the selected character in the card RAM")
        emu.call("cg_window_action", {"action": "undo"})
        check(_region_read(emu, dev, 0, 2048) == ram, "T9 undo restores the card RAM")
    finally:
        emu.close()


def run_mz1500(exe, tmp):
    """T10: MZ-1500, okno nad CG-ROM: inverze znaku a revert_cgrom."""
    print(f"\n=== {exe.name} with {_NO_GUI_ENV}=1 ===")
    emu = _start(exe, tmp, True)
    try:
        emu.call("set_speed", {"mode": "max"})
        emu.call("run", {"frames": 60})
        emu.call("pause")
        _park_cpu(emu)
        reg = _regions(emu)
        rom_id = reg[("cgrom", 0)]
        cgrom = _region_read(emu, rom_id, 0, 4096)
        st = emu.call("cg_window_set", {"select_set": 1, "select_code": _CODE})
        check(st["machine"] == "mz1500" and st["source"] == "cgrom" and st["source_writable"] is True,
              f"T10 MZ-1500 window shows the CG-ROM ({st['machine']}, {st['source']})")
        off = _CODE * 8
        d = emu.call("cg_window_action", {"action": "invert"})
        now = _region_read(emu, rom_id, 0, 4096)
        check(d["changed"] == 1 and now[off:off + 8] == bytes(b ^ 0xFF for b in cgrom[off:off + 8])
              and now[:off] == cgrom[:off] and now[off + 8:] == cgrom[off + 8:],
              "T10 invert changed exactly the selected character of the CG-ROM")
        d = emu.call("cg_window_action", {"action": "revert_cgrom", "scope": "selection"})
        check(d["changed"] == 1 and _region_read(emu, rom_id, 0, 4096) == cgrom,
              f"T10 revert_cgrom of the selection returns the installed CG-ROM ({d['changed']})")
    finally:
        emu.close()


def _hooks_missing():
    """True = binárka je sestavená bez testovacích háčků (MZ_TEST_HOOKS=OFF, ctest předá 0)."""
    return os.environ.get("MZ800EMU_TEST_HOOKS_BUILT", "1") == "0"


def main():
    emu_test_proc.install(deadline_s=170)
    exe = _find_exe("mz800emu")
    if exe is None:
        print("SKIP: no mz800emu binary found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="cg_window_"))
    ok = False
    skipped = _hooks_missing()
    try:
        for name, fn, e in (("nogui", run_no_gui, exe), ("window", run_window, exe),
                            ("pcg700", run_pcg700, _find_exe("mz700emu-pal")),
                            ("mz1500", run_mz1500, _find_exe("mz1500emu"))):
            if skipped and name != "nogui":
                print(f"\n=== {name}: SKIP, built without test hooks (MZ_TEST_HOOKS=OFF) ===")
                continue
            if e is None:
                print(f"\n=== {name}: binary not found, skipped ===")
                continue
            sub = tmp / name
            sub.mkdir()
            fn(e, sub)
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    finally:
        emu_test_proc.tmpdir_finish(tmp, ok)
    if ok and skipped:
        print("\nSKIP: built without test hooks (MZ_TEST_HOOKS=OFF), only the part without the exception ran")
        return 77
    print("\nRESULT:", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
