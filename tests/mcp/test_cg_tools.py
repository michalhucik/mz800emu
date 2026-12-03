#!/usr/bin/env python3
"""E2E test čtecích nástrojů znakového generátoru přes MCP pipe (bez okna emulátoru).

Nástroje cg_chars_read, cg_sheet_png a cg_screen_map čte háček okna Character Generator na
vlákně UI; v --mcp-pipe --headless okno emulátoru není, nástroje stavu přesto fungují.
Pro každou dostupnou binárku (mz800emu, mz700emu-pal, mz1500emu) test připraví vlastní
obrazovku a generátor (jako test_cg_text_screen.py) a ověří:

  1  cg_chars_read: výchozí zdroj (MZ-800 cgram, jinak cgrom), bajty obou sad = region_read
     téhož regionu, body spočítané z bajtů, codes, bytes_bit_order bit7_left = bitově obrácené
     bajty, údaje `source`;
  2  cells a use_count proti obsahu VRAM, ascii display kódu 01h = 65;
  3  MZ-800: differs_from_cgrom jen u vlastních znaků; MZ-700: cgram chybí, pcg700_ram bez
     karty nedostupná, s kartou bajty RAM karty (first_code 80h) a pcg700_effective;
  4  zdroj "region" nad logickým prostorem (region_bit_order);
  5  cg_sheet_png: dekódovaný PNG = model z bajtů a tabulky barev, image_sha256, code_rows,
     path do dočasného adresáře, want_data false;
  6  cg_screen_map: code_rows, attr_rows a cells proti VRAM; obraz výřezu 320 x 200 (scale 1)
     bod po bodu proti snímku obrazovky (get_frame_screenshot_raw) i proti modelu;
  7  MZ-800 v režimu MZ-800 (DMD 00h): available false, reason, filtr used odmítnut;
  8  cg_chars_write (MZ-800 cgram a cgrom, MZ-700 a MZ-1500 cgrom): dva znaky (dots, bytes
     s bytes_bit_order), region_read a cg_chars_read = vstup, state_rev, expected_state_rev
     o 1 menší a chybná druhá položka nezapíšou nic, snímek obrazovky v pauze bez běhu ukazuje
     nový znak (refresh); MZ-700: cgram a pcg700_ram bez karty odmítnuty;
  9  za běhu running true a warning, v pauze bez warning;
  10 expected_state_rev u čtecího nástroje = chyba obecné kontroly dispatch;
  11 MZ-800: zápis v minulosti historie bez on_history_change odmítnut, nic se nezapsalo.

Před prvním nástrojem cg_* jde vždy příkaz fronty debuggeru (stroj musí být inicializovaný).
Proces běží izolovaně (dočasný --cfg-dir a --work-dir, --no-save-ini); zabíjí se jen vlastní
PID. Výstup anglicky.

Exit code: 0 = PASS, 1 = FAIL, 77 = SKIP (chybí všechny tři binárky).
"""

import base64
import hashlib
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emu_test_proc  # noqa: E402 - úklid spuštěných procesů
from test_gdg_cksw import PipeEmu, TestFailure, check, _find_exe  # noqa: E402
from test_mz1500_pcg_tools import _png_decode, _image_of, _expect_error  # noqa: E402
from test_cg_text_screen import (_CANVAS, _MAP, _OWN, _screen, _model, _regions,  # noqa: E402
                                 _region_write, _region_read, _park_cpu, _touch_screen,
                                 _load, _pcg_gen)

#: Adresa v logickém prostoru pro zdroj "region" (RAM na všech strojích, mimo smyčku procesoru).
_RAW_ADDR = 0x3000
#: Text varování za běhu.
_WARN = "the emulator is running"


def _rev(b):
    """Bajt s obráceným pořadím bitů."""
    return int(f"{b:08b}"[::-1], 2)


def _dots(row_bytes):
    """Body znaku zleva doprava z bajtů s levým bodem v bitu 0."""
    return ["".join("1" if b >> x & 1 else "0" for x in range(8)) for b in row_bytes]


def _rgb_table(emu):
    """RGB barev stroje 0 až 7 z tabulky barev displeje."""
    pal = emu.call("get_frame_framebuffer_info")["palette"]
    return [bytes(((pal[_MAP[c]] >> 16) & 0xFF, (pal[_MAP[c]] >> 8) & 0xFF, pal[_MAP[c]] & 0xFF)) for c in range(8)]


def _check_read_all(emu, gen, name):
    """Úkol 1: obě sady výchozího zdroje = generátor, body, bit7_left, source."""
    for s in (1, 2):
        d = emu.call("cg_chars_read", {"set": s, "want_cells": False})
        check(d["source"]["name"] == name, f"set {s}: default source is '{name}' ({d['source']['name']})")
        check(d["count"] == 256 and len(d["chars"]) == 256, f"set {s}: 256 characters ({d['count']})")
        bad = 0
        for c in d["chars"]:
            want = gen[(s - 1) * 0x800 + c["code"] * 8:(s - 1) * 0x800 + c["code"] * 8 + 8]
            if bytes.fromhex(c["bytes"]) != want or c["dots"] != _dots(want) or c["index"] != (s - 1) * 256 + c["code"]:
                bad += 1
        check(bad == 0, f"set {s}: bytes, dots and index of every character equal the region ({bad} differ)")
    d = emu.call("cg_chars_read", {"codes": [0x41, 0x00], "bytes_bit_order": "bit7_left", "want_cells": False})
    check([c["code"] for c in d["chars"]] == [0x41, 0x00], "codes keep the requested order")
    c = d["chars"][0]
    want = gen[0x41 * 8:0x41 * 8 + 8]
    check(bytes.fromhex(c["bytes"]) == bytes(_rev(b) for b in want) and c["dots"] == _dots(want),
          "bit7_left: bytes are bit-reversed, dots unchanged")
    check(d["bytes_bit_order"] == "bit7_left" and d["source"]["stored_bit_order"] == "bit0_left", "bit order fields")
    src = d["source"]
    check(src["sets"] == 2 and src["chars_per_set"] == 256 and src["first_code"] == 0 and src["bytes"] == 4096,
          f"source layout ({src})")
    check(src["screen_source"] == name, f"screen source is '{name}'")
    return d


def _check_use(emu, chr_, attr):
    """Úkol 2: use_count a cells proti VRAM; ascii display kódu 01h."""
    use = {}
    for i in range(1000):
        g = ((attr[i] & 0x80) << 1) | chr_[i]
        use.setdefault(g, []).append(i)
    bad = 0
    for s in (1, 2):
        d = emu.call("cg_chars_read", {"set": s, "want_bytes": False, "want_dots": False})
        for c in d["chars"]:
            cells = use.get(c["index"], [])
            if c["use_count"] != len(cells) or c["cells"] != cells:
                bad += 1
    check(bad == 0, f"use_count and cells of all 512 characters equal VRAM ({bad} differ)")
    d = emu.call("cg_chars_read", {"codes": [1], "want_cells": False})
    check(d["chars"][0]["ascii"] == 65 and d["chars"][0]["ascii_char"] == "A", "display code 01h is ASCII 65")
    u = emu.call("cg_chars_read", {"filter": "used", "want_bytes": False, "want_dots": False, "want_cells": False})
    n1 = len([g for g in use if g < 256])
    check(u["count"] == n1, f"filter used (set 1) returns {n1} characters ({u['count']})")


def _check_region(emu, reg):
    """Úkol 4: zdroj region nad logickým prostorem, region_bit_order."""
    pat = bytes((0x81, 0x42, 0x24, 0x18, 0x0F, 0xF0, 0x01, 0x80, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88))
    _region_write(emu, reg[("logical", 0)], _RAW_ADDR, pat)
    d = emu.call("cg_chars_read", {"source": "region", "region": "logical", "region_offset": _RAW_ADDR,
                                   "codes": [0, 1], "want_cells": False})
    s = d["source"]
    check(s["name"] == "region" and s["region"] == "logical" and s["region_offset"] == _RAW_ADDR
          and s["bus_base"] == _RAW_ADDR and s["bus_base_hex"] == f"0x{_RAW_ADDR:04X}", f"region source fields ({s})")
    check(d["chars"][0]["bytes"] == pat[:8].hex().upper() and d["chars"][1]["bytes"] == pat[8:].hex().upper(),
          "region characters equal the written bytes")
    check(d["chars"][0]["code_hex"] == "0x000" and d["chars"][0]["ascii"] is None
          and d["chars"][0]["differs_from_cgrom"] is None and d["chars"][0]["use_count"] is None,
          "region: three-digit code, no ASCII, unknown flags")
    d = emu.call("cg_chars_read", {"source": "region", "region": "logical", "region_offset": _RAW_ADDR,
                                   "region_bit_order": "bit7_left", "codes": [0], "want_cells": False})
    c = d["chars"][0]
    check(d["source"]["stored_bit_order"] == "bit7_left" and c["bytes"] == pat[:8].hex().upper()
          and c["dots"] == _dots(bytes(_rev(b) for b in pat[:8])), "region_bit_order bit7_left: same bytes, mirrored dots")


def _check_sheet(emu, gen, tmp, rgb):
    """Úkol 5: arch jedné sady proti modelu, SHA-256, code_rows, path, want_data false."""
    d = emu.call("cg_sheet_png", {"set": 1, "scale": 1, "sheet_width": 32, "ink": 7, "paper": 0})
    w, h, px = _image_of(d)
    check((w, h) == (256, 64) and d["sheet_cols"] == 32 and d["sheet_rows"] == 8, f"sheet size {w} x {h}")
    bad = 0
    for y in range(h):
        for x in range(w):
            code = (y // 8) * 32 + x // 8
            on = gen[code * 8 + (y & 7)] >> (x & 7) & 1
            want = rgb[7 if on else 0]
            o = (y * w + x) * 4
            if px[o:o + 3] != want or px[o + 3] != 255:
                bad += 1
    check(bad == 0, f"every sheet pixel equals the model ({bad} differ)")
    check(d["code_rows"][0].startswith("1:00 1:01 1:02") and d["code_rows"][7].endswith("1:FF")
          and len(d["code_rows"]) == 8, f"code_rows ({d['code_rows'][0][:20]})")
    out = tmp / "sheet.png"
    d2 = emu.call("cg_sheet_png", {"set": 1, "scale": 1, "path": str(out), "want_data": False, "want_codes": False})
    check("data_b64" not in d2 and "code_rows" not in d2, "want_data and want_codes false omit the fields")
    w2, h2, px2 = _png_decode(out.read_bytes())
    check(px2 == px and hashlib.sha256(px2).hexdigest() == d2["image_sha256"], "file at 'path' holds the same image")
    _expect_error(emu, "cg_sheet_png", {"ink": 2, "paper": 2}, "'ink' and 'paper' must differ")


def _check_screen(emu, name, chr_, attr, gen, rgb, palette=None):
    """Úkol 6: text, buňky a obraz mapy proti VRAM, snímku obrazovky a modelu."""
    d = emu.call("cg_screen_map", {"image": True, "scale": 1})
    check(d["available"] is True and d["mode"] == "text", f"screen map available ({d.get('reason')})")
    check(d["code_rows"][0] == " ".join(f"{c:02X}" for c in chr_[:40]), "code_rows row 0 equals VRAM")
    check(d["attr_rows"][24] == " ".join(f"{a:02X}" for a in attr[960:1000]), "attr_rows row 24 equals VRAM")
    w, h, px = _image_of(d["image"])
    check((w, h) == (320, 200), f"map image 320 x 200 ({w} x {h})")
    r = emu.call("get_frame_screenshot_raw")
    sw, bpp = r["width"], r["bytes_per_pixel"]
    shot = base64.b64decode(r["data_b64"])
    cx, cy = _CANVAS[name]
    bad_shot = bad_model = 0
    first = None
    for y in range(200):
        for x in range(320):
            o = (y * 320 + x) * 4
            mine = px[o:o + 3]
            so = ((cy + y) * sw + cx + 2 * x) * bpp
            if mine != shot[so:so + 3]:
                bad_shot += 1
                if first is None:
                    first = (x, y, mine.hex(), shot[so:so + 3].hex())
            if mine != rgb[_model(chr_, attr, gen, x, y, palette)]:
                bad_model += 1
    check(bad_shot == 0, f"{name}: map image equals the screenshot pixel by pixel ({bad_shot} differ; first {first})")
    check(bad_model == 0, f"{name}: map image equals the text rule ({bad_model} differ)")
    c = emu.call("cg_screen_map", {"col": 3, "row": 2, "cols": 1, "rows": 1, "format": "cells"})["cells"][0]
    i = 2 * 40 + 3
    check(c["cell"] == i and c["code"] == chr_[i] and c["attr"] == attr[i] and c["set"] == (attr[i] >> 7) + 1
          and c["addr"] == 0xD000 + i and c["attr_addr_hex"] == f"0x{0xD800 + i:04X}"
          and c["fg"] == (attr[i] >> 4) & 7 and c["bg"] == attr[i] & 7, f"cell record ({c})")
    pal = palette if palette is not None else tuple(range(8))
    check(c["fg_screen"] == pal[c["fg"]] and c["bg_screen"] == pal[c["bg"]],
          f"cell colours on the screen after the palette ({c['fg_screen']}, {c['bg_screen']})")
    _expect_error(emu, "cg_screen_map", {"col": 39, "cols": 2}, "the cell rectangle must lie within 40 x 25")
    return d


def _check_running(emu):
    """Úkoly 9 a 10: varování za běhu, bez něj v pauze; expected_state_rev odmítnut."""
    emu.call("run")
    d = emu.call("cg_chars_read", {"codes": [1], "want_cells": False})
    check(d["source"]["running"] is True and _WARN in d.get("warning", ""), "running: source.running and warning")
    emu.call("pause")
    d = emu.call("cg_chars_read", {"codes": [1], "want_cells": False})
    check(d["source"]["running"] is False and "warning" not in d, "paused: no warning")
    _expect_error(emu, "cg_chars_read", {"expected_state_rev": 1}, "expected_state_rev")


def _check_write(emu, reg, name, source, regkey, chr_, attr, gen, rgb, palette=None, screen=True):
    """Úkol 8: cg_chars_write do zdroje `source` (region `regkey`), vrátí nový obsah generátoru.

    Znak v buňce 0 obrazovky dostane nový vzor zadaný body, znak 0FEh sady 1 vzor zadaný bajty
    v pořadí bit7_left. Ověří region_read a cg_chars_read proti vstupu, state_rev,
    expected_state_rev o 1 menší (nic se nezapíše), chybnou druhou položku (nezapíše se ani
    první) a s `screen` snímek obrazovky po zápisu v pauze bez běhu (refresh).
    """
    g0 = ((attr[0] & 0x80) << 1) | chr_[0]
    s0, k0 = (g0 >> 8) + 1, g0 & 0xFF
    pat0 = bytes((0xFF, 0x81, 0xBD, 0xA5, 0xA5, 0xBD, 0x81, 0xFF))
    pat1 = bytes((0x01, 0x03, 0x07, 0x0F, 0x1F, 0x3F, 0x7F, 0xFF))
    chars = [{"set": s0, "code": k0, "dots": _dots(pat0)},
             {"set": 1, "code": 0xFE, "bytes": bytes(_rev(b) for b in pat1).hex()}]
    d = emu.call("cg_chars_write", {"source": source, "chars": chars, "bytes_bit_order": "bit7_left"})
    check(d["written"] == 2 and d["bytes"] == 16 and d["source"] == source and isinstance(d.get("state_rev"), int),
          f"{name} {source}: write response ({d})")
    new = bytearray(gen)
    new[g0 * 8:g0 * 8 + 8] = pat0
    new[0xFE * 8:0xFE * 8 + 8] = pat1
    new = bytes(new)
    mem = _region_read(emu, reg[regkey], 0, len(gen))
    check(mem == new, f"{name} {source}: region_read equals the written characters")
    r = emu.call("cg_chars_read", {"source": source, "codes": [0xFE], "want_cells": False})
    check(bytes.fromhex(r["chars"][0]["bytes"]) == pat1, f"{name} {source}: cg_chars_read equals the input")
    # podmínka revize o 1 menší: nic se nezapíše
    other = [{"set": 1, "code": 0xFE, "dots": _dots(bytes(8))}]
    _expect_error(emu, "cg_chars_write", {"source": source, "chars": other, "expected_state_rev": d["state_rev"] - 1},
                  "Precondition failed")
    check(_region_read(emu, reg[regkey], 0xFE * 8, 8) == pat1, f"{name} {source}: refused write changed nothing")
    # chybná druhá položka: nezapíše se ani první
    _expect_error(emu, "cg_chars_write", {"source": source, "chars": other + [{"code": 3, "dots": ["1"]}]},
                  "chars[1]: invalid dots")
    check(_region_read(emu, reg[regkey], 0xFE * 8, 8) == pat1, f"{name} {source}: invalid second item wrote nothing")
    if screen:
        # refresh v pauze: snímek obrazovky bez běhu ukazuje nový znak v buňce 0
        _check_screen(emu, name, chr_, attr, new, rgb, palette)
    return new


def _check_write_history(emu):
    """Úkol 11: zápis v minulosti historie bez on_history_change odmítne obecná kontrola dispatch."""
    emu.call("history_config", {"enabled": True})
    emu.call("run", {"frames": 5}, timeout=60)
    emu.call("pause")
    emu.call("step_back", {"count": 20, "timeout_ms": 20000}, timeout=40)
    h = emu.call("history_info")["history"]
    check(h.get("past") is True, f"the machine is in the past of the history ({h.get('past')})")
    before = emu.call("cg_chars_read", {"source": "cgrom", "codes": [0xFD], "want_cells": False})["chars"][0]["bytes"]
    _expect_error(emu, "cg_chars_write", {"source": "cgrom", "chars": [{"code": 0xFD, "dots": _dots(bytes(8))}]},
                  "the machine is in the past of the step-back history")
    after = emu.call("cg_chars_read", {"source": "cgrom", "codes": [0xFD], "want_cells": False})["chars"][0]["bytes"]
    check(before == after, "write in the past of the history changed nothing")
    emu.call("history_config", {"truncate_here": True})
    emu.call("history_config", {"enabled": False})


def _part_mz800(exe, tmp):
    print(f"\n=== {exe.name} ===")
    emu = PipeEmu(exe, tmp)
    try:
        emu.call("set_speed", {"mode": "max"})
        g = {}
        for _ in range(8):
            emu.call("run", {"frames": 25})
            emu.call("pause")
            reg = _regions(emu)
            g = emu.call("get_periph_gdg")
            cgram = _region_read(emu, reg[("cgram_700", 0)], 0, 4096)
            cgrom = _region_read(emu, reg[("cgrom", 0)], 0, 4096)
            if g.get("regDMD") == 0x08 and cgram == cgrom:
                break
        check(g.get("regDMD") == 0x08 and cgram == cgrom, "monitor runs in MZ-700 mode with CG-RAM = CG-ROM")
        _park_cpu(emu)
        gen = bytearray(cgrom)
        for s, k, pat in _OWN:
            gen[s * 0x800 + k * 8:s * 0x800 + k * 8 + 8] = bytes(pat)
        gen = bytes(gen)
        _region_write(emu, reg[("cgram_700", 0)], 0, gen)
        chr_, attr = _screen()
        _load(emu, reg, chr_, attr)
        _touch_screen(emu, reg)
        emu.call("run", {"frames": 3})
        emu.call("pause")
        rgb = _rgb_table(emu)
        _check_read_all(emu, gen, "cgram")
        d = emu.call("cg_chars_read", {"filter": "differs", "want_bytes": False, "want_dots": False, "want_cells": False})
        own = sorted(s * 256 + k for s, k, pat in _OWN if bytes(pat) != cgrom[s * 0x800 + k * 8:s * 0x800 + k * 8 + 8])
        check(sorted(c["index"] for c in d["chars"]) == [i for i in own if i < 256],
              f"set 1 differs_from_cgrom only at own characters ({[c['index'] for c in d['chars']]})")
        _check_use(emu, chr_, attr)
        _check_region(emu, reg)
        _check_sheet(emu, gen, tmp, rgb)
        _check_screen(emu, exe.stem, chr_, attr, gen, rgb)
        _check_running(emu)
        # úkoly 8 a 11: zápis do CG-RAM (obraz) a do CG-ROM (obraz kreslí CG-RAM)
        _check_write(emu, reg, exe.stem, "cgram", ("cgram_700", 0), chr_, attr, gen, rgb)
        _check_write(emu, reg, exe.stem, "cgrom", ("cgrom", 0), chr_, attr, cgrom, rgb, screen=False)
        _check_write_history(emu)
        # úkol 7: režim MZ-800 (DMD 00h zápisem na port 0CEh)
        _park_cpu(emu, bytes([0x3E, 0x00, 0xD3, 0xCE]))  # LD A,00h; OUT (0CEh),A
        emu.call("run", {"frames": 2})
        emu.call("pause")
        d = emu.call("cg_screen_map", {"image": True})
        check(d["available"] is False and d["reason"] == "mz800_graphics_mode" and d["dmd"] == 0 and "image" not in d,
              f"DMD 00h: no text screen ({d})")
        _expect_error(emu, "cg_chars_read", {"filter": "used"}, "filter 'used' is not available")
        d = emu.call("cg_chars_read", {"codes": [1], "want_cells": False})
        check(d["source"]["picture_mode"] is True and d["chars"][0]["use_count"] is None, "DMD 00h: use_count unknown")
    finally:
        emu.close()


def _part_mz700(exe, tmp):
    print(f"\n=== {exe.name} ===")
    emu = PipeEmu(exe, tmp)
    try:
        emu.call("set_speed", {"mode": "max"})
        emu.call("run", {"frames": 60})
        emu.call("pause")
        reg = _regions(emu)
        cgrom = _region_read(emu, reg[("cgrom", 0)], 0, 4096)
        _park_cpu(emu)
        chr_, attr = _screen()
        _load(emu, reg, chr_, attr)
        _touch_screen(emu, reg)
        emu.call("run", {"frames": 3})
        emu.call("pause")
        rgb = _rgb_table(emu)
        d = _check_read_all(emu, cgrom, "cgrom")
        check(d["source"]["pcg700_connected"] is False and d["chars"][0]["differs_from_cgrom"] is None,
              "MZ-700 without the card: pcg700_connected false, differs unknown")
        _check_use(emu, chr_, attr)
        _check_region(emu, reg)
        _check_sheet(emu, cgrom, tmp, rgb)
        _check_screen(emu, exe.stem, chr_, attr, cgrom, rgb)
        # úkol 8: zápis do CG-ROM změní obraz (dál platí nový obsah CG-ROM)
        cgrom = _check_write(emu, reg, exe.stem, "cgrom", ("cgrom", 0), chr_, attr, cgrom, rgb)
        _expect_error(emu, "cg_chars_write", {"source": "cgram", "chars": [{"code": 1, "dots": _dots(bytes(8))}]},
                      "this machine has no source 'cgram'")
        _expect_error(emu, "cg_chars_write", {"source": "pcg700_ram", "chars": [{"code": 0x80, "dots": _dots(bytes(8))}]},
                      "the PCG-700 is not connected")
        _expect_error(emu, "cg_chars_read", {"source": "cgram"}, "this machine has no source 'cgram'")
        _expect_error(emu, "cg_chars_read", {"source": "pcg700_ram"}, "the PCG-700 is not connected")
        # karta PCG-700: RAM karty jako zdroj (kódy 80h až 0FFh), efektivní generátor
        emu.call("periph_attach", {"kind": "pcg700"})
        reg = _regions(emu)
        dev = [v for k, v in reg.items() if k[0] == "device"][0]
        ram = bytes(((i * 73) ^ (i >> 3) * 29) & 0xFF for i in range(2048))
        _region_write(emu, dev, 0, ram)
        _park_cpu(emu, bytes([0x3E, 0x00, 0x32, 0x12, 0xE0]))  # LD A,00h; LD (0E012h),A
        _touch_screen(emu, reg)
        emu.call("run", {"frames": 3})
        emu.call("pause")
        for s in (1, 2):
            d = emu.call("cg_chars_read", {"source": "pcg700_ram", "set": s, "want_cells": False})
            src = d["source"]
            check(src["first_code"] == 128 and src["chars_per_set"] == 128 and d["chars"][0]["code"] == 128,
                  f"pcg700_ram layout ({src['first_code']}, {src['chars_per_set']})")
            bad = sum(1 for c in d["chars"]
                      if bytes.fromhex(c["bytes"]) != ram[(s - 1) * 0x400 + (c["code"] - 128) * 8:][:8])
            check(bad == 0, f"pcg700_ram set {s}: bytes equal the card RAM ({bad} differ)")
        eff = _pcg_gen(cgrom, ram)
        d = emu.call("cg_chars_read", {"source": "pcg700_effective", "want_cells": False, "want_dots": False})
        check(all(bytes.fromhex(c["bytes"]) == eff[c["code"] * 8:c["code"] * 8 + 8] for c in d["chars"]),
              "pcg700_effective equals CG-ROM with the card characters")
        check(d["source"]["pcg700_display"] is True and d["source"]["screen_source"] == "pcg700_effective",
              "card draws the screen: screen source pcg700_effective")
        _check_screen(emu, exe.stem, chr_, attr, eff, rgb)
        _check_running(emu)
    finally:
        emu.close()


def _part_mz1500(exe, tmp):
    print(f"\n=== {exe.name} ===")
    from test_mz1500_pcg_colors import _set_ports, PAL_ID, PAL_ROT  # noqa: E402 - jen pro MZ-1500
    emu = PipeEmu(exe, tmp)
    try:
        emu.call("set_speed", {"mode": "max"})
        emu.call("run", {"frames": 60})
        emu.call("pause")
        reg = _regions(emu)
        cgrom = _region_read(emu, reg[("cgrom", 0)], 0, 4096)
        _park_cpu(emu)
        _set_ports(emu, 0x00, PAL_ID)
        chr_, attr = _screen()
        _load(emu, reg, chr_, attr)
        _touch_screen(emu, reg)
        emu.call("run", {"frames": 3})
        emu.call("pause")
        rgb = _rgb_table(emu)
        _check_read_all(emu, cgrom, "cgrom")
        _check_use(emu, chr_, attr)
        _check_region(emu, reg)
        _check_sheet(emu, cgrom, tmp, rgb)
        d = _check_screen(emu, exe.stem, chr_, attr, cgrom, rgb, PAL_ID)
        check(d["pcg_layer_on"] is False, "PCG layer off")
        # jiná paleta 0F1h: obraz mapy, buňky a pole palette podle ní
        _set_ports(emu, 0x00, PAL_ROT)
        emu.call("run", {"frames": 3})
        emu.call("pause")
        d = _check_screen(emu, exe.stem, chr_, attr, cgrom, rgb, PAL_ROT)
        check(d.get("palette") == list(PAL_ROT), f"palette of the map ({d.get('palette')})")
        _set_ports(emu, 0x00, PAL_ID)
        emu.call("run", {"frames": 3})
        emu.call("pause")
        _check_running(emu)
        # úkol 8: zápis do CG-ROM změní obraz
        _check_write(emu, reg, exe.stem, "cgrom", ("cgrom", 0), chr_, attr, cgrom, rgb, PAL_ID)
    finally:
        emu.close()


def main():
    emu_test_proc.install(deadline_s=230)
    parts = ((_find_exe("mz800emu"), _part_mz800), (_find_exe("mz700emu-pal"), _part_mz700),
             (_find_exe("mz1500emu"), _part_mz1500))
    if all(exe is None for exe, _ in parts):
        print("SKIP: no emulator binary found")
        return 77
    tmp = Path(tempfile.mkdtemp(prefix="cg_tools_"))
    ok = False
    try:
        for exe, part in parts:
            if exe is None:
                print(f"\n=== {part.__name__}: binary not found, skipped ===")
                continue
            sub = tmp / exe.stem
            sub.mkdir()
            part(exe, sub)
        ok = True
    except TestFailure as e:
        print(f"FAIL: {e}")
    finally:
        emu_test_proc.tmpdir_finish(tmp, ok)
    print("\nPASS" if ok else "\nFAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
